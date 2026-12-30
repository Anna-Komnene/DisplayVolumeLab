// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// User-initiated routing only. These synchronous helpers belong on a worker
// thread. They never write a level, mute flag, stream format or buffer size.
import Foundation
import CoreAudio
import AudioToolbox

private struct RouteError: LocalizedError {
    let errorDescription: String?
    init(_ message: String) { errorDescription = message }
}

struct OutputRoute: Sendable {
    let isActive: Bool
    let canRestore: Bool
    let currentName: String
    let restoreName: String
    let volume: Float?
    let muted: Bool

    private static let virtualUID = "local.displayvolumelab.Audio.Device"
    private static let previousKey = "DisplayVolumeLab.previousOutput"
    private static let operation = NSLock()

    private struct Previous: Codable {
        let uid: String
        let followed: Bool

        static func load() -> Previous? {
            guard let data = UserDefaults.standard.data(forKey: previousKey),
                  let value = try? JSONDecoder().decode(Self.self, from: data),
                  !value.uid.isEmpty, value.uid != virtualUID else { return nil }
            return value
        }
    }

    static func read() -> Self {
        let current = HAL.role(.main)
        let active = current != 0 && HAL.resolve(virtualUID) == current
        let previous = active ? Previous.load().map { HAL.resolve($0.uid) } ?? 0 : 0
        let restore = previous != current && HAL.usable(previous)
        let level = active ? HAL.volume(current) : nil
        return Self(isActive: active, canRestore: restore,
                    currentName: HAL.string(current, kAudioObjectPropertyName) ?? "未知输出",
                    restoreName: restore ? HAL.string(previous, kAudioObjectPropertyName) ?? "原输出" : "",
                    volume: level, muted: active && HAL.uint(current, kAudioDevicePropertyMute, output: true) == 1)
    }

    static func activate(target: UInt32) throws {
        operation.lock()
        defer { operation.unlock() }
        let before = HAL.role(.main)
        let alerts = HAL.role(.alerts)
        let screenUID = HAL.string(target, kAudioDevicePropertyDeviceUID)
        guard before != 0, alerts != 0, let screenUID, !screenUID.isEmpty,
              let previous = HAL.string(before, kAudioDevicePropertyDeviceUID), !previous.isEmpty else {
            throw RouteError("无法确认当前输出，请刷新后再试。")
        }
        // Device publication may briefly lag a successful save.
        var virtual: UInt32 = 0
        for _ in 0..<40 {
            if Task.isCancelled { throw CancellationError() }
            let id = HAL.resolve(virtualUID)
            if HAL.published(id, target: target) { virtual = id; break }
            Thread.sleep(forTimeInterval: 0.05)
        }
        guard virtual != 0, HAL.resolve(screenUID) == target else {
            throw RouteError("虚拟输出尚未就绪。请检查显示器连接和驱动状态，再点刷新。")
        }
        guard HAL.role(.main) == before else { throw RouteError("系统输出已变化，请重新确认。") }
        if before == virtual { return }
        guard previous != virtualUID else { throw RouteError("音频设备正在重载，请稍后刷新。") }
        let history = try JSONEncoder().encode(Previous(uid: previous, followed: alerts == before))
        try RouteChange().move(from: before, to: virtual, follow: alerts == before, valid: {
            HAL.resolve(previous) == before && HAL.resolve(virtualUID) == virtual &&
                HAL.resolve(screenUID) == target && HAL.published(virtual, target: target)
        }, afterMain: {
            // A UID stays in this user's preferences, never in diagnostics.
            UserDefaults.standard.set(history, forKey: previousKey)
        })
    }

    static func restore() throws {
        operation.lock()
        defer { operation.unlock() }
        let current = HAL.role(.main)
        guard current != 0, HAL.resolve(virtualUID) == current, let previous = Previous.load() else {
            throw RouteError("当前没有可恢复的输出。请在系统声音设置中选择设备。")
        }
        let old = HAL.resolve(previous.uid)
        guard old != current, HAL.usable(old) else {
            throw RouteError("原输出已断开，请重新连接或在系统声音设置中选择其他设备。")
        }
        try RouteChange().move(from: current, to: old, follow: previous.followed, valid: {
            HAL.resolve(virtualUID) == current && HAL.resolve(previous.uid) == old && HAL.usable(old)
        })
        UserDefaults.standard.removeObject(forKey: previousKey)
    }
}

// The fixture replaces only these role operations. No real devices or user
// preferences are involved in transaction tests.
struct RouteChange {
    enum Role { case main, alerts }
    var read: (Role) -> UInt32 = HAL.role
    var write: (Role, UInt32) -> Bool = HAL.set
    var pause: () -> Void = { Thread.sleep(forTimeInterval: 0.01) }

    func move(from: UInt32, to: UInt32, follow: Bool,
              valid: () -> Bool, afterMain: () -> Void = {}) throws {
        func change(_ role: Role) -> Bool {
            guard valid(), !Task.isCancelled,
                  role == .main || read(.main) == to,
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
        afterMain()
        // The system may already have moved alerts. Never override a third
        // device chosen independently, including during the main-role change.
        if follow && read(.alerts) == from && !change(.alerts) && read(.alerts) == from {
            throw RouteError("主输出已切换，提示音仍使用原设备。请在系统声音设置中检查。")
        }
        guard valid(), read(.main) == to else {
            throw RouteError("切换时设备发生变化，请刷新后检查系统输出。")
        }
    }
}

private enum HAL {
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

    static func resolve(_ uid: String) -> UInt32 {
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
        return code == noErr && size == MemoryLayout<UInt32>.size ? id : 0
    }

    static func usable(_ id: UInt32) -> Bool {
        uint(id, kAudioDevicePropertyDeviceIsAlive) == 1 &&
            uint(id, kAudioDevicePropertyDeviceCanBeDefaultDevice, output: true) == 1
    }

    static func published(_ id: UInt32, target: UInt32) -> Bool {
        let transport = uint(target, kAudioDevicePropertyTransportType)
        guard target != 0, id != target, usable(id),
              transport == kAudioDeviceTransportTypeHDMI || transport == kAudioDeviceTransportTypeDisplayPort,
              uint(target, kAudioDevicePropertyDeviceIsAlive) == 1,
              let status = string(id, 0x73746174) else { return false } // 'stat'
        let fields = status.split(separator: ",")
        return fields.contains("published=yes") && fields.contains("available=yes") &&
            fields.contains(Substring("targetID=\(target)"))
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
