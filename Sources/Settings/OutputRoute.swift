// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// User-initiated routing only. These synchronous helpers belong on a worker
// thread. They never write a level, mute flag, stream format or buffer size.
import Foundation
import CoreAudio
import AudioToolbox
import CryptoKit
import Darwin

private struct RouteError: LocalizedError {
    let errorDescription: String?
    init(_ message: String) { errorDescription = message }
}

// A short-lived opaque identifier from displayctl. Only the local HAL
// enumeration supplies an AudioDeviceID for this process.
struct DisplayMatch {
    let key: Data
    let challenge: SymmetricKey

    private static func bytes(_ text: String, count: Int) -> Data? {
        guard text.utf8.count == count * 2, text.utf8.allSatisfy({
            (48...57).contains($0) || (65...70).contains($0) || (97...102).contains($0)
        }) else { return nil }
        var data = Data()
        var start = text.startIndex
        while start < text.endIndex {
            let end = text.index(start, offsetBy: 2)
            guard let byte = UInt8(text[start..<end], radix: 16) else { return nil }
            data.append(byte)
            start = end
        }
        return data
    }

    init?(key: String, challenge: String) {
        guard let digest = Self.bytes(key, count: 32), let salt = Self.bytes(challenge, count: 16) else { return nil }
        self.key = digest
        self.challenge = SymmetricKey(data: salt)
    }

    static func validUID(_ uid: String) -> Bool {
        (1...1023).contains(uid.utf8.count) && !uid.utf8.contains(0)
    }

    // HAL UIDs are opaque. Swift String equality treats canonically equivalent
    // Unicode spellings as equal, while displayctl uses the exact UTF-8 bytes.
    static func sameUID(_ a: String?, _ b: String?) -> Bool {
        guard let a, let b, validUID(a) else { return false }
        return a.utf8.elementsEqual(b.utf8)
    }

    static func unique(_ id: UInt32, uid: String, among devices: [(id: UInt32, uid: String)]) -> Bool {
        let matches = devices.filter { sameUID($0.uid, uid) }
        return id != 0 && matches.count == 1 && matches[0].id == id
    }

    // Mirrors WindowIdentity::selectionKey. The resulting key can only be
    // associated with a unique device in a snapshot from this window.
    static func selectionKey(uid: String, challenge: String) -> String? {
        guard validUID(uid), uid != OutputRoute.virtualUID,
              let salt = bytes(challenge, count: 16) else { return nil }
        let digest = HMAC<SHA256>.authenticationCode(for: Data(uid.utf8), using: SymmetricKey(data: salt))
        return digest.map { String(format: "%02x", $0) }.joined()
    }

    func resolve(_ displays: [(id: UInt32, uid: String)]) -> (id: UInt32, uid: String)? {
        let matches = displays.filter {
            $0.id != 0 && Self.validUID($0.uid) &&
            HMAC<SHA256>.isValidAuthenticationCode(key, authenticating: Data($0.uid.utf8), using: challenge)
        }
        return matches.count == 1 ? matches[0] : nil
    }
}

// The relay's object number is meaningful only when checking the driver's
// status. A new attach or target change invalidates the previous undo record.
struct RouteSession: Equatable {
    static let driverVersion: Substring = "1.0.0"
    let relayID: UInt32
    let epoch: UInt64
    static func mismatchedVersion(_ status: String) -> Bool {
        let versions = status.split(separator: ",").filter { $0.hasPrefix("version=") }
        guard versions.count == 1 else { return false }
        let version = versions[0].dropFirst("version=".count)
        return !version.isEmpty && version != driverVersion
    }
    init?(_ status: String) {
        let fields = status.split(separator: ",")
        func value(_ prefix: String) -> Substring? {
            let items = fields.filter { $0.hasPrefix(prefix) }
            return items.count == 1 ? items[0].dropFirst(prefix.count) : nil
        }
        guard value("version=") == Self.driverVersion, value("published=") == "yes", value("available=") == "yes",
              let target = value("targetID="), let relayID = UInt32(target), relayID != 0,
              let generation = value("routeEpoch="), let epoch = UInt64(generation), epoch != 0 else { return nil }
        self.relayID = relayID
        self.epoch = epoch
    }
}

struct RouteHistory: Codable, Equatable {
    let uid: String
    let followed: Bool
    let epoch: UInt64
    private static let domain = "local.displayvolumelab.Settings" as CFString
    private static let key = "DisplayVolumeLab.previousOutput" as CFString

    static func decode(_ data: Data, for session: RouteSession) -> Self? {
        guard let value = try? JSONDecoder().decode(Self.self, from: data),
              value.epoch == session.epoch, DisplayMatch.validUID(value.uid),
              value.uid != OutputRoute.virtualUID else { return nil }
        return value
    }

    static func load(for session: RouteSession) -> Self? {
        guard let data = CFPreferencesCopyValue(key, domain, kCFPreferencesCurrentUser,
                                                kCFPreferencesAnyHost) as? Data else { return nil }
        return decode(data, for: session)
    }

    static func store(_ value: Self?) throws {
        // Same domain and JSON schema as DisplayWatch, in the foreground
        // user's preferences. A raw UID is never passed to another process.
        let data = try value.map { try JSONEncoder().encode($0) as CFData }
        CFPreferencesSetValue(key, data, domain, kCFPreferencesCurrentUser, kCFPreferencesAnyHost)
        guard CFPreferencesSynchronize(domain, kCFPreferencesCurrentUser, kCFPreferencesAnyHost) else {
            throw RouteError("输出已切换，但无法同步恢复记录。请在系统声音设置中确认。")
        }
    }
}

struct OutputRoute: Sendable {
    let isActive: Bool
    let canRestore: Bool
    let currentName: String
    let restoreName: String
    let volume: Float?
    let muted: Bool
    var currentID: UInt32 = 0
    var headphones: Bool = false
    // Raw UIDs stay local. Only the per-window display keys can be matched
    // against displayctl output, never its process-local device numbers.
    var currentUID: String? = nil
    var restoreUID: String? = nil
    var currentDisplayKey: String? = nil
    var restoreDisplayKey: String? = nil
    var epoch: UInt64? = nil
    // Both this value and Snapshot.relayID originate in RelayService.
    // Neither can be passed to local HAL calls.
    var relayID: UInt32? = nil

    static let virtualUID = "local.displayvolumelab.Audio.Device"
    static let operation = NSLock()

    static func needsDriverRestart() -> Bool {
        guard let id = HAL.lookup(virtualUID), id != 0,
              HAL.resolvedUID(id) == virtualUID,
              let status = HAL.string(id, 0x73746174) else { return false }
        return RouteSession.mismatchedVersion(status)
    }

    static func read(challenge: String = "") -> Self {
        let current = HAL.role(.main)
        let currentUID = HAL.resolvedUID(current)
        let active = currentUID == virtualUID
        let session = active ? HAL.session(current) : nil
        let history = session.flatMap { RouteHistory.load(for: $0) }
        let previous = history.map { HAL.resolve($0.uid) } ?? 0
        let restore = previous != 0 && previous != current && HAL.usable(previous) &&
            DisplayMatch.sameUID(HAL.string(previous, kAudioDevicePropertyDeviceUID), history?.uid)
        let restoreUID = restore ? history?.uid : nil
        let level = active ? HAL.volume(current) : nil
        return Self(isActive: active, canRestore: restore,
                    currentName: HAL.string(current, kAudioObjectPropertyName) ?? "未知输出",
                    restoreName: restore ? HAL.string(previous, kAudioObjectPropertyName) ?? "原输出" : "",
                    volume: level, muted: active && HAL.uint(current, kAudioDevicePropertyMute, output: true) == 1,
                    currentID: currentUID == nil ? 0 : current, headphones: !active && HAL.protectedOutput(current),
                    currentUID: currentUID, restoreUID: restoreUID,
                    currentDisplayKey: HAL.displayKey(current, uid: currentUID, challenge: challenge),
                    restoreDisplayKey: HAL.displayKey(previous, uid: restoreUID, challenge: challenge),
                    epoch: session?.epoch, relayID: session?.relayID)
    }

    static func activate(key: String, challenge: String, relayID: UInt32, expectedOutput: UInt32,
                         expectedUID: String?, expectedProtected: Bool) throws {
        operation.lock()
        defer { operation.unlock() }
        let before = HAL.role(.main)
        let alerts = HAL.role(.alerts)
        guard HAL.foreground(), before != 0, alerts != 0, relayID != 0,
              expectedOutput == before, HAL.protectedOutput(before) == expectedProtected,
              let match = DisplayMatch(key: key, challenge: challenge),
              let target = match.resolve(HAL.displays()), HAL.fixedDisplay(target.id),
              let previous = HAL.resolvedUID(before), DisplayMatch.sameUID(previous, expectedUID) else {
            throw RouteError("无法确认显示器或当前输出，请刷新后再试。")
        }
        // Device publication may briefly lag a successful save.
        var virtual: UInt32 = 0
        var attached: RouteSession?
        for _ in 0..<40 {
            if Task.isCancelled { throw CancellationError() }
            let id = HAL.resolve(virtualUID)
            if let session = HAL.session(id), session.relayID == relayID {
                virtual = id
                attached = session
                break
            }
            Thread.sleep(forTimeInterval: 0.05)
        }
        guard let session = attached, virtual != target.id else {
            throw RouteError("虚拟输出尚未就绪。请检查显示器连接和驱动状态，再点刷新。")
        }
        func valid() -> Bool {
            DisplayMatch.sameUID(HAL.resolvedUID(before), previous) && HAL.resolve(virtualUID) == virtual &&
                HAL.resolve(target.uid) == target.id && match.resolve(HAL.displays())?.id == target.id &&
                HAL.uint(target.id, kAudioDevicePropertyDeviceIsAlive) == 1 && HAL.fixedDisplay(target.id) &&
                HAL.session(virtual) == session && HAL.foreground()
        }
        guard valid(), HAL.role(.main) == before else { throw RouteError("系统输出已变化，请重新确认。") }
        if before == virtual { return }
        guard previous != virtualUID else { throw RouteError("音频设备正在重载，请稍后刷新。") }
        // The built-in speaker and headphone jack can share an ID and UID.
        // A plug event during publication must invalidate an earlier choice.
        let change = RouteChange(sourceUnchanged: { HAL.protectedOutput(before) == expectedProtected })
        try change.move(from: before, to: virtual, follow: alerts == before, valid: valid) { followed in
            try RouteHistory.store(RouteHistory(uid: previous, followed: followed, epoch: session.epoch))
        }
    }

    static func safeToRemove() -> Bool {
        guard operation.try() else { return false }
        defer { operation.unlock() }
        let main = HAL.role(.main), alerts = HAL.role(.alerts)
        guard HAL.foreground(), let id = HAL.lookup(virtualUID),
              main != 0, alerts != 0, main != id, alerts != id else { return false }
        return id == 0 || HAL.stopped(id)
    }

    func matchesRestore(current: UInt32, session: RouteSession, history: RouteHistory) -> Bool {
        isActive && canRestore && currentID == current && current != 0 && currentUID == Self.virtualUID &&
            relayID == session.relayID && epoch == session.epoch && history.epoch == session.epoch &&
            DisplayMatch.sameUID(history.uid, restoreUID) && history.uid != Self.virtualUID
    }

    static func restore(expected: OutputRoute) throws {
        operation.lock()
        defer { operation.unlock() }
        let current = HAL.role(.main)
        guard HAL.foreground(), current != 0, HAL.resolve(virtualUID) == current,
              let session = HAL.session(current), let previous = RouteHistory.load(for: session),
              expected.matchesRestore(current: current, session: session, history: previous) else {
            throw RouteError("当前没有可恢复的输出。请在系统声音设置中选择设备。")
        }
        let old = HAL.resolve(previous.uid)
        guard old != current, HAL.usable(old) else {
            throw RouteError("原输出已断开，请重新连接或在系统声音设置中选择其他设备。")
        }
        try RouteChange().move(from: current, to: old, follow: previous.followed, valid: {
            // Enumerate once more before each write, never for a volume update.
            // Duplicate hardware UIDs make even a successful HAL translation ambiguous.
            guard DisplayMatch.unique(old, uid: previous.uid, among: HAL.devices()),
                  HAL.resolvedUID(current) == virtualUID, HAL.session(current) == session,
                  HAL.usable(old), DisplayMatch.sameUID(HAL.resolvedUID(old), previous.uid),
                  let history = RouteHistory.load(for: session), history == previous else { return false }
            return expected.matchesRestore(current: current, session: session, history: history) && HAL.foreground()
        }) { _ in
            try RouteHistory.store(nil)
        }
    }
}

// The fixture replaces only these role operations. No real devices or user
// preferences are involved in transaction tests.
struct RouteChange {
    enum Role { case main, alerts }
    var read: (Role) -> UInt32 = HAL.role
    var write: (Role, UInt32) -> Bool = HAL.set
    var pause: () -> Void = { Thread.sleep(forTimeInterval: 0.01) }
    var sourceUnchanged: () -> Bool = { true }

    func move(from: UInt32, to: UInt32, follow: Bool,
              valid: () -> Bool, afterMain: (Bool) throws -> Void = { _ in }) throws {
        func change(_ role: Role) -> Bool {
            guard valid(), !Task.isCancelled,
                  role == .main ? sourceUnchanged() : read(.main) == to,
                  read(role) == from, write(role, to) else { return false }
            for _ in 0..<50 {
                let value = read(role)
                if value == to { return true }
                if value != 0 && value != from { return false }
                pause()
            }
            return read(role) == to
        }
        guard from != 0, to != 0, from != to, change(.main) else {
            throw RouteError("无法确认输出切换，请在系统声音设置中检查当前设备。")
        }
        // The system may already have moved alerts. Never override a third
        // device chosen independently, including during the main-role change.
        let failed = follow && read(.alerts) == from && !change(.alerts) && read(.alerts) == from
        guard valid(), read(.main) == to else {
            throw RouteError("切换时设备发生变化，请刷新后检查系统输出。")
        }
        try afterMain(follow && read(.alerts) == to)
        if failed {
            throw RouteError("主输出已切换，提示音仍使用原设备。请在系统声音设置中检查。")
        }
    }
}

enum HAL {
    static let system = AudioObjectID(kAudioObjectSystemObject)
    static let output = kAudioObjectPropertyScopeOutput
    static let global = kAudioObjectPropertyScopeGlobal

    private static func read<T>(_ id: UInt32, _ key: UInt32, _ initial: T,
                                scope: UInt32 = global, channel: UInt32 = 0) -> T? {
        guard id != 0 else { return nil }
        var address = AudioObjectPropertyAddress(mSelector: key, mScope: scope, mElement: channel)
        var value = initial
        var size = UInt32(MemoryLayout<T>.size)
        let code = withUnsafeMutableBytes(of: &value) { bytes in
            AudioObjectGetPropertyData(id, &address, 0, nil, &size, bytes.baseAddress!)
        }
        return code == noErr && size == MemoryLayout<T>.size ? value : nil
    }

    static func uint(_ id: UInt32, _ key: UInt32, output: Bool = false) -> UInt32 {
        read(id, key, UInt32.zero, scope: output ? HAL.output : global) ?? 0
    }

    static func string(_ id: UInt32, _ key: UInt32) -> String? {
        guard let pointer = read(id, key, Optional<Unmanaged<CFString>>.none) ?? nil else { return nil }
        return pointer.takeRetainedValue() as String
    }

    static func volume(_ id: UInt32) -> Float? {
        if let value = read(id, kAudioHardwareServiceDeviceProperty_VirtualMainVolume, Float.zero, scope: output),
           (0...1).contains(value) { return value }
        let values = (1...2).compactMap { channel in
            read(id, kAudioDevicePropertyVolumeScalar, Float.zero, scope: output, channel: UInt32(channel))
        }
        return values.filter { (0...1).contains($0) }.max()
    }

    static func fixedDisplay(_ id: UInt32) -> Bool {
        #if DVL_VOLUME_CHECK
        return DVLFixedDisplay(id)
        #else
        return false // Standalone fixtures cannot take over a real output.
        #endif
    }

    static func protectedOutput(_ id: UInt32) -> Bool {
        #if DVL_VOLUME_CHECK
        return DVLProtectedOutput(id)
        #else
        return true
        #endif
    }

    static func stopped(_ id: UInt32) -> Bool {
        read(id, kAudioDevicePropertyDeviceIsRunningSomewhere, UInt32.zero) == 0
    }

    static func resolve(_ uid: String) -> UInt32 { lookup(uid) ?? 0 }

    static func resolvedUID(_ id: UInt32) -> String? {
        guard id != 0, let uid = string(id, kAudioDevicePropertyDeviceUID),
              DisplayMatch.validUID(uid), resolve(uid) == id else { return nil }
        return uid
    }

    static func displayKey(_ id: UInt32, uid: String?, challenge: String) -> String? {
        guard let uid, uid != OutputRoute.virtualUID, !challenge.isEmpty, displayTransport(id) else { return nil }
        return DisplayMatch.selectionKey(uid: uid, challenge: challenge)
    }

    static func displayTransport(_ id: UInt32) -> Bool {
        let transport = uint(id, kAudioDevicePropertyTransportType)
        return transport == kAudioDeviceTransportTypeHDMI || transport == kAudioDeviceTransportTypeDisplayPort
    }

    static func lookup(_ uid: String) -> UInt32? {
        var address = AudioObjectPropertyAddress(mSelector: kAudioHardwarePropertyTranslateUIDToDevice,
                                                 mScope: global, mElement: 0)
        var id: UInt32 = 0
        var size = UInt32(MemoryLayout.size(ofValue: id))
        let string = uid as CFString
        let code = withExtendedLifetime(string) {
            var pointer = Unmanaged.passUnretained(string)
            return AudioObjectGetPropertyData(system, &address, UInt32(MemoryLayout.size(ofValue: pointer)),
                                              &pointer, &size, &id)
        }
        return code == noErr && size == MemoryLayout<UInt32>.size ? id : nil
    }

    static func usable(_ id: UInt32) -> Bool {
        uint(id, kAudioDevicePropertyDeviceIsAlive) == 1 &&
            uint(id, kAudioDevicePropertyDeviceCanBeDefaultDevice, output: true) == 1
    }

    static func foreground() -> Bool {
        var info = stat()
        return geteuid() >= 500 && geteuid() == getuid() && stat("/dev/console", &info) == 0 &&
            info.st_uid == geteuid()
    }

    static func session(_ id: UInt32) -> RouteSession? {
        guard usable(id), let status = string(id, 0x73746174) else { return nil }
        return RouteSession(status)
    }

    static func displays() -> [(id: UInt32, uid: String)] { devices(displaysOnly: true) }

    static func devices(displaysOnly: Bool = false) -> [(id: UInt32, uid: String)] {
        var key = AudioObjectPropertyAddress(mSelector: kAudioHardwarePropertyDevices,
                                             mScope: global, mElement: 0)
        var size: UInt32 = 0
        let stride = UInt32(MemoryLayout<AudioDeviceID>.stride)
        guard AudioObjectGetPropertyDataSize(system, &key, 0, nil, &size) == noErr,
              size > 0, size <= 65536, size % stride == 0 else { return [] }
        var ids = [AudioDeviceID](repeating: 0, count: Int(size / stride))
        let capacity = size
        let code = ids.withUnsafeMutableBytes {
            AudioObjectGetPropertyData(system, &key, 0, nil, &size, $0.baseAddress!)
        }
        guard code == noErr, size <= capacity, size % stride == 0 else { return [] }
        return ids.prefix(Int(size / stride)).compactMap { id in
            guard !displaysOnly || displayTransport(id),
                  let uid = string(id, kAudioDevicePropertyDeviceUID) else { return nil }
            return (id, uid)
        }
    }

    private static func key(_ role: RouteChange.Role) -> UInt32 {
        role == .main ? kAudioHardwarePropertyDefaultOutputDevice : kAudioHardwarePropertyDefaultSystemOutputDevice
    }

    static func role(_ role: RouteChange.Role) -> UInt32 { uint(system, key(role)) }

    static func set(_ role: RouteChange.Role, _ id: UInt32) -> Bool {
        var address = AudioObjectPropertyAddress(mSelector: key(role), mScope: global, mElement: 0)
        var destination = id
        return AudioObjectSetPropertyData(system, &address, 0, nil,
                                          UInt32(MemoryLayout<UInt32>.size), &destination) == noErr
    }
}
