// SPDX-License-Identifier: LicenseRef-MITNC-1.1
import Foundation

struct Snapshot: Codable, Sendable {
    struct Device: Codable, Equatable, Identifiable, Sendable {
        let id: UInt32
        let name: String
        let transport: String
        let compatible: Bool
        let selected: Bool
        let reason: String
        func matches(_ other: Device) -> Bool {
            id == other.id && id != 0 && name == other.name && transport == other.transport &&
            compatible && other.compatible
        }
    }
    let devices: [Device]
    let mode: Int
    let status: String
    let configured: Bool
    let autoSwitch: Bool
    let driverReady: Bool
    let playing: Bool

    var eligible: [Device] { devices.filter { $0.compatible && $0.id != 0 } }
    var saved: Device? { configured ? eligible.first(where: { $0.selected }) : nil }
}

struct SetupPlan: Sendable {
    let snapshot: Snapshot
    var selected: UInt32
    var mode: Int
    var autoSwitch: Bool

    init(_ state: Snapshot, keeping draft: SetupPlan? = nil) {
        snapshot = state
        mode = state.mode
        autoSwitch = state.autoSwitch
        let choices = state.eligible
        selected = state.saved?.id ?? (!state.configured && choices.count == 1 ? choices[0].id : 0)
        // A refresh can preserve a user's edits, but must never transfer a draft
        // to a new same-name output or overwrite a concurrent settings change.
        if let old = draft, old.changed, old.sameSettings(as: state) {
            guard let candidate = old.device, choices.contains(where: { candidate.matches($0) }) else {
                selected = 0
                return
            }
            selected = old.selected
            mode = old.mode
            autoSwitch = old.autoSwitch
        }
    }
    var device: Snapshot.Device? { snapshot.eligible.first { $0.id == selected } }
    var changed: Bool {
        device != nil && (!snapshot.configured || snapshot.saved?.id != selected ||
                          mode != snapshot.mode || autoSwitch != snapshot.autoSwitch)
    }
    var canSave: Bool { changed && !snapshot.playing && [0, 128, 256].contains(mode) }
    var ready: Bool { snapshot.driverReady && snapshot.saved?.id == selected && device != nil }
    func sameSettings(as fresh: Snapshot) -> Bool {
        fresh.configured == snapshot.configured && fresh.saved?.id == snapshot.saved?.id &&
        fresh.mode == snapshot.mode && fresh.autoSwitch == snapshot.autoSwitch
    }
    func mayApply(to fresh: Snapshot) -> Bool {
        guard let selectedDevice = device, canSave, !fresh.playing, sameSettings(as: fresh) else { return false }
        return fresh.eligible.contains { selectedDevice.matches($0) }
    }
    func saved(in fresh: Snapshot) -> Bool {
        guard let d = device, let active = fresh.saved else { return false }
        return active.matches(d) && fresh.mode == mode && fresh.autoSwitch == autoSwitch
    }
}
