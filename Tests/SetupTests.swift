// SPDX-License-Identifier: LicenseRef-MITNC-1.1
import Foundation

@main
enum Test {
    static func main() throws {
        func display(_ id: UInt32, _ selected: Bool = false, _ compatible: Bool = true,
                     _ name: String = "Example", key: String? = nil, policy: Int = 1,
                     mode: Int = 0) -> Snapshot.Device {
            .init(id: id, name: name, transport: "HDMI", compatible: compatible, selected: selected, reason: "",
                  key: key ?? "screen-\(id)", policy: policy, mode: mode, remembered: selected,
                  nativeVolume: false, volumeSupport: "fixed")
        }
        func state(_ devices: [Snapshot.Device], saved: Bool = false, playing: Bool = false,
                   ready: Bool = true, auto: Bool = true) -> Snapshot {
            Snapshot(devices: devices, mode: devices.first(where: \.selected)?.mode ?? 0,
                     status: "", configured: saved, autoSwitch: auto,
                     driverReady: ready, playing: playing)
        }
        let old = display(11, true)
        let other = display(22)
        let off = state([])
        precondition(!SetupPlan(off).canSave)
        precondition(!SetupPlan(state([display(55, false, false)])).canSave)
        precondition(SetupPlan(state([display(0)])).selected.isEmpty)
        let fresh = SetupPlan(state([other]))
        precondition(fresh.preset == DisplayPreset() && fresh.preset.mode == 128 && !fresh.edited)
        precondition(fresh.preset.arguments(for: "key") == ["apply-key", "key", "128", "1", "1", "100", "0"])
        var native = display(79)
        native.nativeVolume = true
        native.volumeSupport = "native"
        var unknown = other
        unknown.volumeSupport = "unknown"
        var legacy = display(23)
        legacy.nativeVolume = nil
        legacy.volumeSupport = nil
        let unsupported = state([native, unknown, legacy])
        precondition(unsupported.eligible.isEmpty && !fresh.mayApply(to: unsupported))
        precondition(SetupPlan(state([native, other])).selected == other.key)
        let initial = state([old], ready: false)
        let decoded = try JSONDecoder().decode(Snapshot.self, from: JSONEncoder().encode(initial))
        let first = SetupPlan(decoded)
        // Older snapshots omit ultra entirely. Distinguish that from an
        // incorrectly typed field and keep the buffer independent of startup.
        precondition(decoded.devices[0].ultra == nil && !first.preset.ultra)
        precondition(first.preset.arguments(for: "key") == ["apply-key", "key", "0", "1", "1", "100", "0"])
        var boot = old
        boot.ultra = true
        let savedBoot = state([boot], saved: true)
        let roundTrip = try JSONDecoder().decode(Snapshot.self, from: JSONEncoder().encode(savedBoot))
        var startup = SetupPlan(roundTrip)
        precondition(startup.preset.ultra && !startup.changed && startup.preset.mode == 0)
        precondition(startup.preset.arguments(for: "key") == ["apply-key", "key", "0", "1", "1", "100", "1"])
        startup.preset.mode = 256
        precondition(startup.preset.ultra && startup.canSave)
        startup.preset.mode = 0
        startup.preset.ultra = false
        precondition(startup.canSave && !startup.saved(in: savedBoot))
        precondition(startup.saved(in: state([old], saved: true)))
        precondition(!startup.mayApply(to: state([old], saved: true)))
        var invalid = try JSONSerialization.jsonObject(with: JSONEncoder().encode(boot)) as! [String: Any]
        invalid["ultra"] = "false"
        let invalidData = try JSONSerialization.data(withJSONObject: invalid)
        precondition((try? JSONDecoder().decode(Snapshot.Device.self, from: invalidData)) == nil)
        precondition(first.canSave && first.selected == old.key && !first.ready)
        precondition(first.mayApply(to: initial))
        precondition(!first.mayApply(to: state([old], playing: true)))
        precondition(!first.mayApply(to: state([display(11, false, true, "Other")])))
        precondition(!first.mayApply(to: state([other])))
        precondition(!first.mayApply(to: state([old], saved: true)))
        let multiple = state([old, other])
        var pick = SetupPlan(multiple)
        precondition(pick.selected.isEmpty && !pick.canSave)
        pick.selected = other.key
        pick.preset.policy = 0
        precondition(pick.canSave && !pick.saved(in: multiple))
        let kept = SetupPlan(multiple, keeping: pick)
        precondition(kept.preset.policy == 0 && kept.selected == other.key)
        precondition(SetupPlan(initial, keeping: pick).selected.isEmpty)
        let done = state([display(22, true, policy: 0, mode: 128)], saved: true, auto: false)
        precondition(pick.saved(in: done))
        var configured = SetupPlan(done)
        precondition(configured.ready && !configured.canSave)
        configured.preset.mode = 256
        precondition(configured.canSave)
        configured.preset.mode = 1024
        precondition(!configured.canSave)
        let absent = SetupPlan(state([other], saved: true))
        precondition(absent.selected.isEmpty && !absent.canSave && !absent.ready)
        precondition(first.preset == DisplayPreset(mode: 0, policy: 1, cap: 100))
        let replacement = state([display(11, true, key: "new-screen")])
        precondition(!first.mayApply(to: replacement))
        var changedScreen = SetupPlan(replacement, keeping: first)
        precondition(changedScreen.selected.isEmpty)
        changedScreen = SetupPlan(replacement, keeping: changedScreen)
        precondition(changedScreen.selected.isEmpty && !changedScreen.canSave)
        changedScreen.selected = "new-screen"
        precondition(SetupPlan(replacement, keeping: changedScreen).canSave)
        precondition(first.mayApply(to: state([display(52, true, key: old.key)])))
        precondition(!SetupPlan(state([display(11, key: "")])).canSave)
        precondition(SetupPlan(state([display(11), display(22, key: old.key)])).snapshot.eligible.isEmpty)

        var profiled = display(22, false, policy: 2)
        profiled.remembered = true
        profiled.mode = 128
        profiled.cap = 59
        profiled.protect = false
        precondition(profiled.preset.protect)
        profiled.muted = true
        profiled.ultra = true
        profiled.volume = 0.43
        let profiles = state([old, profiled], saved: true)
        var custom = SetupPlan(profiles)
        custom.preset.cap = 20
        custom.selected = profiled.key
        precondition(custom.changesTarget && custom.preset == profiled.preset)
        precondition(custom.device?.muted == true && custom.device?.volume == 0.43)
        custom.preset.cap = 70
        custom = SetupPlan(profiles, keeping: custom)
        precondition(custom.preset.cap == 70)
        custom.selected = old.key
        precondition(custom.preset.cap == 20 && !custom.preset.ultra && !custom.changesTarget)
        custom.selected = profiled.key
        precondition(custom.preset.cap == 70 && custom.preset.policy == 2 && custom.preset.ultra)
        profiled.cap = 35
        let conflict = state([old, profiled], saved: true)
        precondition(!custom.mayApply(to: conflict))
        precondition(SetupPlan(conflict, keeping: custom).selected.isEmpty)
        for cap in [-1, 0, 1, 100, 101] {
            custom.preset.cap = cap
            precondition(custom.canSave == (1...100).contains(cap))
        }
        custom.preset.cap = 50
        for policy in [-1, 0, 1, 2, 3] {
            custom.preset.policy = policy
            precondition(custom.canSave == (0...2).contains(policy))
        }
        var routing = profiles
        routing.relayID = 87
        routing.challenge = "0123456789abcdef0123456789abcdef"
        precondition(routing.canResolveTarget)
        routing.challenge = "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx"
        precondition(!routing.canResolveTarget)
        routing.challenge = "1234"
        precondition(!routing.canResolveTarget)
        print("PASS per-display presets, startup mode, legacy JSON, policy, volume limits and key validation")
        print("PASS first run, device identity, saved settings, routing consent, hot-plug races and active audio")
    }
}
