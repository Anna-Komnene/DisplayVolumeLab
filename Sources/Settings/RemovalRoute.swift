// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Invoked only for interactive removal. No observers, persistent preferences,
// volume changes or playback. All HAL IDs belong to this user process.
import Foundation
import CoreAudio
import AudioToolbox

enum RemovalRoute {
    enum Failure: LocalizedError {
        case busy, changed, manual
        var errorDescription: String? {
            let zh = Locale.preferredLanguages.first?.hasPrefix("zh") == true
            switch self {
            case .busy:
                return zh ? "请先停止播放。如果仍无法移除，请退出正在使用 Display Volume 的应用。"
                          : "Stop playback. If necessary, quit apps using Display Volume."
            case .changed:
                return zh ? "声音输出或当前用户已变化，请重新确认。"
                          : "The audio output or active user changed. Confirm again."
            case .manual:
                return zh ? "请在「系统设置 → 声音」中将声音和提示音切换到其他设备后重试。"
                          : "In System Settings → Sound, switch audio and alerts to another device and try again."
            }
        }
    }

    struct Destination: Equatable, Sendable {
        let id: UInt32
        let uid: Data // Preserve HAL's byte-exact identity.
        let name: String
        let builtIn: Bool
        let acceptsAlerts: Bool
        let source: UInt32 // The headphone jack and internal speakers can share a UID.
    }

    struct Roles: Equatable, Sendable {
        var main: UInt32
        var alerts: UInt32
    }

    struct Plan: Sendable {
        fileprivate let original: Roles
        fileprivate let virtual: UInt32
        fileprivate let session: RouteSession?
        fileprivate let destination: Destination?
        var destinationName: String? { destination?.name }
        var moveAlerts: Bool { original.alerts == virtual }
        var alertsOnly: Bool { moveAlerts && original.main != virtual }
        fileprivate var final: Roles {
            guard let id = destination?.id else { return original }
            return Roles(main: original.main == virtual ? id : original.main,
                         alerts: moveAlerts ? id : original.alerts)
        }
    }

    static func plan() throws -> Plan { try IO().plan() }
    static func apply(_ plan: Plan) throws { try IO().apply(plan) }
    static func rollback(_ plan: Plan) { IO().rollback(plan) }

    // Only offer known physical outputs with an adjustable level. A fixed
    // HDMI output could bypass all software attenuation on the next sound.
    private static func destinations() -> [Destination] {
        let devices = HAL.devices()
        return devices.compactMap { id, uid in
            let transport = HAL.uint(id, kAudioDevicePropertyTransportType)
            guard [kAudioDeviceTransportTypeBuiltIn, kAudioDeviceTransportTypeBluetooth,
                   kAudioDeviceTransportTypeBluetoothLE, kAudioDeviceTransportTypeUSB,
                   kAudioDeviceTransportTypeThunderbolt].contains(transport),
                  DisplayMatch.unique(id, uid: uid, among: devices),
                  DisplayMatch.sameUID(uid, HAL.resolvedUID(id)),
                  uid != OutputRoute.virtualUID, HAL.usable(id),
                  let name = HAL.string(id, kAudioObjectPropertyName), !name.isEmpty,
                  HAL.volume(id) != nil else { return nil }
            func writable(_ property: UInt32, _ channel: UInt32 = 0) -> Bool {
                var address = AudioObjectPropertyAddress(mSelector: property, mScope: HAL.output, mElement: channel)
                var value: DarwinBoolean = false
                return AudioObjectIsPropertySettable(id, &address, &value) == noErr && value.boolValue
            }
            guard writable(kAudioHardwareServiceDeviceProperty_VirtualMainVolume) ||
                  writable(kAudioDevicePropertyVolumeScalar) ||
                  (writable(kAudioDevicePropertyVolumeScalar, 1) && writable(kAudioDevicePropertyVolumeScalar, 2))
            else { return nil }
            return Destination(id: id, uid: Data(uid.utf8), name: name,
                               builtIn: transport == kAudioDeviceTransportTypeBuiltIn,
                               acceptsAlerts: HAL.uint(id, kAudioDevicePropertyDeviceCanBeDefaultSystemDevice,
                                                       output: true) == 1,
                               source: HAL.uint(id, kAudioDevicePropertyDataSource, output: true))
        }
    }

    // Remove only the roles still using our virtual output. Recheck the
    // exact selection after authorization, not a freshly ranked fallback.
    struct IO {
        var foreground: () -> Bool = HAL.foreground
        var lookup: () -> UInt32? = { HAL.lookup(OutputRoute.virtualUID) }
        var uid: (UInt32) -> String? = HAL.resolvedUID
        var stopped: (UInt32) -> Bool = HAL.stopped
        var session: (UInt32) -> RouteSession? = HAL.session
        var previous: (RouteSession) -> RouteHistory? = RouteHistory.load
        var candidates: () -> [Destination] = RemovalRoute.destinations
        var change = RouteChange()

        private var roles: Roles { Roles(main: change.read(.main), alerts: change.read(.alerts)) }

        private func source() throws -> UInt32 {
            guard foreground(), let id = lookup() else { throw Failure.changed }
            if id != 0 {
                guard uid(id) == OutputRoute.virtualUID else { throw Failure.changed }
                guard stopped(id) else { throw Failure.busy }
            }
            return id
        }

        func plan() throws -> Plan {
            guard OutputRoute.operation.try() else { throw Failure.busy }
            defer { OutputRoute.operation.unlock() }
            let id = try source()
            let before = roles
            guard before.main != 0, before.alerts != 0,
                  let mainUID = uid(before.main), let alertsUID = uid(before.alerts),
                  (mainUID == OutputRoute.virtualUID) == (before.main == id),
                  (alertsUID == OutputRoute.virtualUID) == (before.alerts == id) else { throw Failure.changed }
            let alerts = before.alerts == id
            if before.main != id && !alerts {
                return Plan(original: before, virtual: id, session: nil, destination: nil)
            }
            guard let active = session(id) else { throw Failure.manual }
            let outputs = candidates().filter { !alerts || $0.acceptsAlerts }
            let saved = previous(active).flatMap { history -> Destination? in
                guard history.epoch == active.epoch else { return nil }
                return outputs.first { $0.uid == Data(history.uid.utf8) }
            }
            let builtIn = outputs.filter { $0.builtIn }
            // For alerts alone, prefer the user's current adjustable output.
            let current = outputs.first { $0.id == before.main }
            guard let target = current ?? saved ?? (builtIn.count == 1 ? builtIn.first : nil),
                  target.id != id else { throw Failure.manual }
            return Plan(original: before, virtual: id, session: active, destination: target)
        }

        private func verify(_ plan: Plan) throws -> Roles {
            guard try source() == plan.virtual else { throw Failure.changed }
            if let destination = plan.destination {
                guard session(plan.virtual) == plan.session, candidates().contains(destination) else {
                    throw Failure.changed
                }
            }
            return roles
        }

        private func set(_ role: RouteChange.Role, to id: UInt32, from old: UInt32) throws {
            guard change.read(role) == old, change.write(role, id) else { throw Failure.changed }
            for _ in 0..<40 {
                let value = change.read(role)
                if value == id { return }
                guard value == 0 || value == old else { throw Failure.changed }
                change.pause()
            }
            guard change.read(role) == id else { throw Failure.changed }
        }

        func apply(_ plan: Plan) throws {
            guard OutputRoute.operation.try() else { throw Failure.busy }
            defer { OutputRoute.operation.unlock() }
            guard try verify(plan) == plan.original else { throw Failure.changed }
            guard let target = plan.destination else { return }
            var moved = plan.original
            do {
                if plan.original.main == plan.virtual {
                    try set(.main, to: target.id, from: plan.virtual)
                    moved.main = target.id
                }
                if plan.moveAlerts {
                    let current = try verify(plan)
                    guard current.main == moved.main else { throw Failure.changed }
                    // macOS may already have followed the main role.
                    if current.alerts == plan.virtual {
                        try set(.alerts, to: target.id, from: plan.virtual)
                    } else if current.alerts != target.id || plan.alertsOnly {
                        throw Failure.changed
                    }
                    moved.alerts = target.id
                }
                guard try verify(plan) == plan.final else { throw Failure.changed }
            } catch {
                restore(plan, ifStill: moved)
                throw error
            }
        }

        // A failed file transaction must not take audio away from a new
        // playback session, a replugged device or an intervening user choice.
        private func restore(_ plan: Plan, ifStill expected: Roles) {
            guard expected != plan.original, let target = plan.destination,
                  (try? verify(plan)) == expected, stopped(target.id) else { return }
            do {
                if expected.main != plan.original.main {
                    try set(.main, to: plan.virtual, from: target.id)
                }
                if expected.alerts != plan.original.alerts,
                   try verify(plan) == Roles(main: plan.original.main, alerts: target.id),
                   stopped(target.id) {
                    try set(.alerts, to: plan.virtual, from: target.id)
                }
            } catch { return }
        }

        func rollback(_ plan: Plan) {
            guard OutputRoute.operation.try() else { return }
            defer { OutputRoute.operation.unlock() }
            restore(plan, ifStill: plan.final)
        }
    }
}
