// SPDX-License-Identifier: LicenseRef-MITNC-1.1
import Foundation

struct DisplayPreset: Equatable, Sendable {
    var mode = 128
    var policy = 1
    let protect = true
    var cap = 100
    var ultra = false

    func arguments(for key: String) -> [String] {
        ["apply-key", key, String(mode), String(policy), protect ? "1" : "0", String(cap), ultra ? "1" : "0"]
    }

    var valid: Bool {
        [0, 128, 256].contains(mode) && (0...2).contains(policy) && (1...100).contains(cap)
    }
}

struct Snapshot: Codable, Sendable {
    struct Device: Codable, Equatable, Identifiable, Sendable {
        let id: UInt32
        let name: String
        let transport: String
        let compatible: Bool
        let selected: Bool
        let reason: String
        let key: String
        var policy = 1
        var protect = true
        var cap = 100
        var mode = 0
        var remembered = false
        var volume = 0.0
        var muted = false
        var ultra: Bool? // Older displayctl snapshots lack the field.
        var nativeVolume: Bool?
        var volumeSupport: String?

        var preset: DisplayPreset {
            DisplayPreset(mode: remembered ? mode : 128, policy: policy,
                          cap: cap, ultra: ultra ?? false)
        }

        // Missing capability information never counts as a fixed-volume output.
        var supportsSystemVolume: Bool {
            nativeVolume == true && volumeSupport == "native"
        }
        var fixedVolume: Bool {
            nativeVolume == false && volumeSupport == "fixed"
        }

        // AudioObjectIDs belong to a process. A new displayctl invocation can
        // report a different one, or recycle an ID for a same-name display.
        func matches(_ other: Device) -> Bool {
            !key.isEmpty && key == other.key && name == other.name && transport == other.transport &&
                compatible && other.compatible && fixedVolume && other.fixedVolume && id != 0 && other.id != 0
        }

        func label(in snapshot: Snapshot, unnamed: String) -> String {
            let duplicates = snapshot.devices.filter { $0.name == name && $0.transport == transport }
            let title = name.isEmpty ? unnamed : name
            let sameName = snapshot.devices.filter { $0.name == name }
            guard sameName.count > 1 else { return title }
            // Window keys keep the suffix stable across CLI restarts and
            // enumeration order changes. Never expose a process-local ID.
            let base = sameName.count == duplicates.count ? title : "\(title) · \(transport)"
            let ordered = duplicates.sorted { $0.key < $1.key }
            if ordered.count > 1, let index = ordered.firstIndex(of: self) {
                return "\(base) (\(index + 1))"
            }
            return base
        }
    }
    let devices: [Device]
    let mode: Int
    let status: String
    let configured: Bool
    let autoSwitch: Bool
    let driverReady: Bool
    let playing: Bool
    var relayID: UInt32 = 0
    var challenge = ""
    var preferencesUnavailable: Bool?
    var volumeSaveFailed: Bool?
    var outputError: Int?

    func uniqueDisplay(key: String?) -> Device? {
        guard let key, !key.isEmpty else { return nil }
        let matches = devices.filter { $0.key == key }
        return matches.count == 1 && matches[0].id != 0 ? matches[0] : nil
    }

    // The suffix distinguishes displays, not HDMI port numbers. Use the
    // same order for each group of look-alikes in the window and picker.
    var displayOrder: [Device] {
        devices.sorted {
            if $0.name != $1.name { return $0.name.localizedStandardCompare($1.name) == .orderedAscending }
            return ($0.transport, $0.key) < ($1.transport, $1.key)
        }
    }

    var eligible: [Device] {
        guard preferencesUnavailable != true else { return [] }
        let counts = Dictionary(grouping: devices, by: \.key)
        return devices.filter {
            $0.compatible && $0.fixedVolume && $0.id != 0 && !$0.key.isEmpty && counts[$0.key]?.count == 1 &&
                $0.preset.valid && (0...1).contains($0.volume)
        }
    }
    var saved: Device? {
        let targets = eligible.filter(\.selected)
        return configured && targets.count == 1 ? targets.first : nil
    }
    var canResolveTarget: Bool {
        relayID != 0 && challenge.utf8.count == 32 && challenge.allSatisfy { $0.isHexDigit }
    }
}

struct SetupPlan: Sendable {
    let snapshot: Snapshot
    var selected: String {
        didSet { if !selected.isEmpty { requiresSelection = false } }
    }
    private var requiresSelection = false
    private var edits: [String: DisplayPreset] = [:]

    init(_ state: Snapshot, keeping draft: SetupPlan? = nil, committedKey: String? = nil) {
        snapshot = state
        let choices = state.eligible
        selected = state.saved?.key ?? (!state.configured && choices.count == 1 ? choices[0].key : "")
        guard let old = draft else { return }
        // Restore only the edits whose source preset is still current. Volume
        // and mute can change during playback and aren't part of a draft.
        for candidate in choices {
            guard let edit = old.edits[candidate.key],
                  old.unchanged(candidate, in: old.snapshot) else { continue }
            edits[candidate.key] = edit
        }
        // A verified save can change the selected target and its preset.
        // Leave other displays' matching drafts pending until their own save.
        if let committedKey, committedKey == old.selected, old.saved(in: state) {
            edits[committedKey] = nil
            return
        }
        // Never silently preselect a replacement on a second automatic refresh.
        if old.requiresSelection {
            selected = ""
            requiresSelection = true
            return
        }
        if old.changed {
            guard let candidate = old.device, old.unchanged(candidate, in: state),
                  old.sameSettings(as: state) else {
                selected = ""
                requiresSelection = true
                return
            }
            selected = old.selected
        }
    }
    var device: Snapshot.Device? { snapshot.eligible.first { $0.key == selected } }
    var preset: DisplayPreset {
        get { edits[selected] ?? device?.preset ?? DisplayPreset() }
        set {
            guard let device else { return }
            edits[selected] = newValue == device.preset ? nil : newValue
        }
    }
    var changesTarget: Bool { device != nil && snapshot.saved?.key != selected }
    var edited: Bool { device != nil && device?.preset != preset }
    var hasEdits: Bool { !edits.isEmpty }
    var changed: Bool { changesTarget || edited }
    var canSave: Bool { changed && !snapshot.playing && preset.valid }
    var ready: Bool { snapshot.driverReady && snapshot.saved?.key == selected && device != nil }

    private func unchanged(_ device: Snapshot.Device, in state: Snapshot) -> Bool {
        state.eligible.contains {
            device.matches($0) && device.preset == $0.preset && device.remembered == $0.remembered
        }
    }
    private func sameSettings(as fresh: Snapshot) -> Bool {
        fresh.configured == snapshot.configured && fresh.saved?.key == snapshot.saved?.key &&
            fresh.mode == snapshot.mode && fresh.autoSwitch == snapshot.autoSwitch &&
            fresh.saved?.preset == snapshot.saved?.preset
    }
    func mayApply(to fresh: Snapshot) -> Bool {
        guard let device, changed, preset.valid, !fresh.playing, sameSettings(as: fresh) else { return false }
        return unchanged(device, in: fresh)
    }
    func saved(in fresh: Snapshot) -> Bool {
        guard let device, let current = fresh.saved else { return false }
        return device.matches(current) && current.preset == preset && fresh.mode == preset.mode &&
            fresh.autoSwitch == (preset.policy != 0)
    }
}
