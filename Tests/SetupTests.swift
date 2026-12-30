// SPDX-License-Identifier: LicenseRef-MITNC-1.1
import Foundation

@main
enum Test {
    static func main() throws {
        func display(_ id: UInt32, _ selected: Bool = false, _ compatible: Bool = true,
                     _ name: String = "Example") -> Snapshot.Device {
            .init(id: id, name: name, transport: "HDMI", compatible: compatible, selected: selected, reason: "")
        }
        func state(_ devices: [Snapshot.Device], saved: Bool = false, playing: Bool = false,
                   ready: Bool = true, auto: Bool = true) -> Snapshot {
            Snapshot(devices: devices, mode: 0, status: "", configured: saved, autoSwitch: auto,
                     driverReady: ready, playing: playing)
        }
        let old = display(11, true)
        let other = display(22)
        let off = state([])
        precondition(!SetupPlan(off).canSave)
        precondition(!SetupPlan(state([display(55, false, false)])).canSave)
        precondition(SetupPlan(state([display(0)])).selected == 0)
        let initial = state([old], ready: false)
        let decoded = try JSONDecoder().decode(Snapshot.self, from: JSONEncoder().encode(initial))
        let first = SetupPlan(decoded)
        precondition(first.canSave && first.selected == 11 && !first.ready)
        precondition(first.mayApply(to: initial))
        precondition(!first.mayApply(to: state([old], playing: true)))
        precondition(!first.mayApply(to: state([display(11, false, true, "Other")])))
        precondition(!first.mayApply(to: state([other])))
        precondition(!first.mayApply(to: state([old], saved: true)))
        let multiple = state([old, other])
        var pick = SetupPlan(multiple)
        precondition(pick.selected == 0 && !pick.canSave)
        pick.selected = 22
        pick.autoSwitch = false
        precondition(pick.canSave && !pick.saved(in: multiple))
        let kept = SetupPlan(multiple, keeping: pick)
        precondition(!kept.autoSwitch && kept.selected == 22)
        precondition(SetupPlan(initial, keeping: pick).selected == 0)
        let done = state([display(22, true)], saved: true, auto: false)
        precondition(pick.saved(in: done))
        var configured = SetupPlan(done)
        precondition(configured.ready && !configured.canSave)
        configured.mode = 128
        precondition(configured.canSave)
        configured.mode = 1024
        precondition(!configured.canSave)
        let absent = SetupPlan(state([other], saved: true))
        precondition(absent.selected == 0 && !absent.canSave && !absent.ready)
        print("PASS first run, device identity, saved settings, routing consent, hot-plug races and active audio")
    }
}
