// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// SetupModel integration without an application, audio device or preferences.
// Deliberately call reload() rather than installing hardware listeners via start().
import Foundation

private actor FakeSetup: SetupIO {
    enum Fault: Error { case routeDenied }
    enum Mode { case normal, denyOnce, ignore, changeOutput, waitForDriver }
    private var mode: Mode
    private var ids: [UInt32]
    private var saved: UInt32?
    private var block = 0
    private var autoSwitch = true
    private var active = false
    private var previous = "Speakers"
    private var level: Float = 0.25
    private var nextLevel: Float?
    private var events: [String] = []
    private var driverReady = false
    private var canUse: Bool
    private var playing: Bool

    init(_ ids: [UInt32] = [42], compatible: Bool = true, playing: Bool = false,
         mode: Mode = .normal) {
        self.ids = ids
        self.mode = mode
        if mode == .waitForDriver { saved = ids.first }
        self.canUse = compatible
        self.playing = playing
    }

    func list() async throws -> Snapshot {
        let devices = ids.map {
            Snapshot.Device(id: $0, name: "Screen", transport: "HDMI", compatible: canUse,
                            selected: $0 == saved, reason: canUse ? "" : "Unsupported format")
        }
        return Snapshot(devices: devices, mode: block, status: "", configured: saved != nil,
                        autoSwitch: autoSwitch, driverReady: driverReady, playing: playing)
    }

    func save(_ id: UInt32, _ mode: Int, _ auto: Bool) async throws {
        events.append("save \(id) \(mode) \(auto)")
        saved = id
        block = mode
        autoSwitch = auto
        driverReady = true
        if self.mode == .changeOutput { previous = "Headphones" }
    }
    func wake() async { events.append("wake"); driverReady = true }
    func current() async -> OutputRoute {
        let route = OutputRoute(isActive: active, canRestore: active,
                                currentName: active ? "Display Volume Lab" : previous,
                                restoreName: active ? previous : "", volume: active ? level : nil, muted: false)
        if let nextLevel { level = nextLevel; self.nextLevel = nil }
        return route
    }

    func activate(_ id: UInt32) async throws {
        events.append("activate \(id)")
        if mode == .denyOnce {
            mode = .normal
            throw Fault.routeDenied
        }
        if mode != .ignore { active = true }
    }
    func restore() async throws { events.append("restore"); active = false }
    func hotPlug(_ newIDs: [UInt32]) { ids = newIDs }
    func nextKeyPress() { nextLevel = 0.375 }

    func expect(_ expected: [String], line: UInt = #line) {
        precondition(events == expected, "Unexpected operations at line \(line) — \(events)")
        events.removeAll()
    }
}

@main private enum FlowTests {
    @MainActor static func main() async {
        let service = FakeSetup()
        let model = SetupModel(io: service)
        await model.reload()
        await model.reload(automatic: true)
        model.checkKeys()
        await model.restore()
        await service.expect([])
        precondition(model.canContinue && !model.active && !model.checking)
        await model.proceed()
        await service.expect(["save 42 0 true", "activate 42"])
        precondition(model.active && model.route?.canRestore == true && model.error == nil)
        await service.nextKeyPress()
        model.checkKeys()
        for _ in 0..<100 where model.checking { try? await Task.sleep(for: .milliseconds(20)) }
        precondition(model.verified && !model.checking && model.route?.volume == 0.375)
        await service.expect([])
        await model.restore()
        await service.expect(["restore"])
        precondition(!model.active && !model.verified && model.route?.currentName == "Speakers")
        precondition(model.plan?.ready == true && model.plan?.changed == false)
        await model.proceed()
        await service.expect(["activate 42"])
        precondition(model.active)

        let auto = FakeSetup()
        let prefs = SetupModel(io: auto)
        await prefs.reload()
        prefs.edit { $0.mode = 128; $0.autoSwitch = false }
        await prefs.reload(automatic: true)
        await prefs.proceed(switchNow: false)
        await auto.expect(["save 42 128 false"])
        precondition(!prefs.active && prefs.plan?.ready == true && prefs.plan?.autoSwitch == false)
        prefs.edit { $0.autoSwitch = true }
        await prefs.proceed(switchNow: false)
        await auto.expect(["save 42 128 true"])
        precondition(!prefs.active && prefs.plan?.autoSwitch == true)

        for blocked in [FakeSetup([]), FakeSetup([0]), FakeSetup([23, 24]),
                        FakeSetup(compatible: false), FakeSetup(playing: true)] {
            let screen = SetupModel(io: blocked)
            await screen.reload()
            precondition(!screen.canContinue)
            await screen.proceed()
            await blocked.expect([])
        }
        let replaced = FakeSetup()
        let stale = SetupModel(io: replaced)
        await stale.reload()
        await replaced.hotPlug([43])
        await stale.proceed()
        await replaced.expect([])
        precondition(stale.error != nil && !stale.active)

        let parked = FakeSetup(mode: .waitForDriver)
        let waking = SetupModel(io: parked)
        await waking.reload()
        precondition(waking.canContinue && waking.plan?.ready == false)
        await waking.proceed()
        await parked.expect(["wake"])
        precondition(waking.plan?.ready == true && !waking.active)

        let denied = FakeSetup(mode: .denyOnce)
        let retry = SetupModel(io: denied)
        await retry.reload()
        await retry.proceed()
        await denied.expect(["save 42 0 true", "activate 42"])
        precondition(!retry.active && !retry.busy && retry.error != nil && retry.plan?.ready == true)
        await retry.proceed()
        await denied.expect(["activate 42"])
        precondition(retry.active && retry.error == nil)

        let ignored = FakeSetup(mode: .ignore)
        let verify = SetupModel(io: ignored)
        await verify.reload()
        await verify.proceed()
        await ignored.expect(["save 42 0 true", "activate 42"])
        precondition(!verify.active && verify.error != nil)

        let changed = FakeSetup(mode: .changeOutput)
        let concurrent = SetupModel(io: changed)
        await concurrent.reload()
        await concurrent.proceed()
        await changed.expect(["save 42 0 true"])
        precondition(concurrent.error != nil && concurrent.route?.currentName == "Headphones")
        print("PASS simulated first run, save only, reconnect preference, blocked devices, route failure, retry, restore and volume key.")
    }
}
