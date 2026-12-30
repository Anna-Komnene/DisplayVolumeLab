// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// SetupModel integration without an application, audio device or preferences.
// Deliberately call reload() rather than installing hardware listeners via start().
import Foundation

private actor FakeSetup: SetupIO {
    enum Fault: Error { case routeDenied }
    enum Mode { case normal, denyOnce, ignore, changeOutput, waitForDriver, failSaveOnce, headphones, slow }
    private var mode: Mode
    private var ids: [UInt32]
    private var saved: String?
    private var presets = [String: DisplayPreset]()
    private var keySuffix = ""
    private var outputID: UInt32 = 41
    private var sequence: UInt32 = 0
    private var active = false
    private var previous = "Speakers"
    private var level: Float = 0.25
    private var nextLevel: Float?
    private var events: [String] = []
    private var driverReady = false
    private var canUse: Bool
    private var playing: Bool
    private var support = "fixed"

    init(_ ids: [UInt32] = [42], compatible: Bool = true, playing: Bool = false,
         mode: Mode = .normal) {
        self.ids = ids
        self.mode = mode
        if mode == .waitForDriver { saved = ids.first.map { String($0) } }
        if mode == .headphones { previous = "AirPods Pro" }
        self.canUse = compatible
        self.playing = playing
    }

    func list() async throws -> Snapshot {
        sequence += 1
        let devices = ids.map { id in
            let key = String(id) + keySuffix
            let preset = presets[key] ?? DisplayPreset()
            return Snapshot.Device(id: id, name: "Screen", transport: "HDMI", compatible: canUse,
                                   selected: key == saved, reason: canUse ? "" : "Unsupported format",
                                   key: key, policy: preset.policy, protect: preset.protect,
                                   cap: preset.cap, mode: preset.mode, remembered: presets[key] != nil,
                                   volume: 0.25, ultra: preset.ultra, nativeVolume: support == "native",
                                   volumeSupport: support)
        }
        let current = saved.flatMap { presets[$0] } ?? DisplayPreset()
        return Snapshot(devices: devices, mode: current.mode, status: "", configured: saved != nil,
                        autoSwitch: current.policy != 0, driverReady: driverReady, playing: playing,
                        relayID: sequence + 100, challenge: String(format: "%032x", sequence))
    }

    func save(_ key: String, _ preset: DisplayPreset) async throws {
        events.append("save \(key) \(preset.mode) \(preset.policy) \(preset.protect) \(preset.cap)" +
                      (preset.ultra ? " ultra" : ""))
        if mode == .failSaveOnce { mode = .normal; throw Fault.routeDenied }
        if mode == .slow { try await Task.sleep(for: .milliseconds(90)) }
        saved = key
        presets[key] = preset
        driverReady = true
        if mode == .changeOutput { previous = "Headphones" }
    }
    func wake() async { events.append("wake"); driverReady = true }
    func current() async -> OutputRoute {
        let route = OutputRoute(isActive: active, canRestore: active,
                                currentName: active ? "Display Volume Lab" : previous,
                                restoreName: active ? previous : "", volume: active ? level : nil, muted: false,
                                currentID: active ? 808 : outputID, headphones: !active && mode == .headphones)
        if let nextLevel { level = nextLevel; self.nextLevel = nil }
        return route
    }

    func activate(key: String, challenge: String, relayID: UInt32, expectedOutput: UInt32) async throws {
        precondition(expectedOutput == outputID)
        precondition(key == saved && relayID == sequence + 100 && challenge == String(format: "%032x", sequence))
        events.append("activate \(key)")
        if mode == .denyOnce {
            mode = .normal
            throw Fault.routeDenied
        }
        if mode != .ignore { active = true }
    }
    func restore() async throws { events.append("restore"); active = false }
    func hotPlug(_ newIDs: [UInt32]) { ids = newIDs }
    func replaceWithLookAlike() { keySuffix = "-replacement" }
    func sameNameOutput() { outputID += 1 }
    func playback(_ playing: Bool) { self.playing = playing }
    func capability(_ support: String) { self.support = support }
    func disconnectPrevious() { previous = "Another output" }
    func failNextSave() { mode = .failSaveOnce }
    func slowWrites() { mode = .slow }
    func changePreset() { if let key = saved { presets[key]?.cap = 31 } }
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
        await service.expect(["save 42 128 1 true 100", "activate 42"])
        precondition(model.active && model.route?.canRestore == true && model.error == nil)
        await service.nextKeyPress()
        model.checkKeys()
        for _ in 0..<100 where model.checking { try? await Task.sleep(for: .milliseconds(20)) }
        precondition(model.verified && !model.checking && model.route?.volume == 0.375)
        await service.expect([])
        await model.proceed()
        await service.expect(["restore"])
        precondition(!model.active && !model.verified && model.route?.currentName == "Speakers")
        precondition(model.plan?.ready == true && model.plan?.changed == false)
        await model.proceed()
        await service.expect(["activate 42"])
        precondition(model.active)

        let auto = FakeSetup()
        let prefs = SetupModel(io: auto)
        await prefs.reload()
        prefs.edit { $0.preset.mode = 128; $0.preset.policy = 0 }
        await prefs.reload(automatic: true)
        await prefs.saveOnly()
        await auto.expect(["save 42 128 0 true 100"])
        precondition(!prefs.active && prefs.plan?.ready == true && prefs.plan?.preset.policy == 0)
        prefs.edit { $0.preset.policy = 1 }
        await prefs.saveOnly()
        await auto.expect(["save 42 128 1 true 100"])
        precondition(!prefs.active && prefs.plan?.preset.policy == 1)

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
        await parked.expect(["wake", "activate 42"])
        precondition(waking.plan?.ready == true && waking.active)

        let denied = FakeSetup(mode: .denyOnce)
        let retry = SetupModel(io: denied)
        await retry.reload()
        await retry.proceed()
        await denied.expect(["save 42 128 1 true 100", "activate 42"])
        precondition(!retry.active && !retry.busy && retry.error != nil && retry.plan?.ready == true)
        await retry.proceed()
        await denied.expect(["activate 42"])
        precondition(retry.active && retry.error == nil)

        let ignored = FakeSetup(mode: .ignore)
        let verify = SetupModel(io: ignored)
        await verify.reload()
        await verify.proceed()
        await ignored.expect(["save 42 128 1 true 100", "activate 42"])
        precondition(!verify.active && verify.error != nil)

        let changed = FakeSetup(mode: .changeOutput)
        let concurrent = SetupModel(io: changed)
        await concurrent.reload()
        await concurrent.proceed()
        await changed.expect(["save 42 128 1 true 100"])
        precondition(concurrent.error != nil && concurrent.route?.currentName == "Headphones")
        let collision = FakeSetup()
        let reuse = SetupModel(io: collision)
        await reuse.reload()
        await collision.replaceWithLookAlike()
        await reuse.proceed()
        await collision.expect([])
        precondition(reuse.error != nil && !reuse.active)

        let renamedOutput = FakeSetup()
        let sources = SetupModel(io: renamedOutput)
        await sources.reload()
        await renamedOutput.sameNameOutput()
        await sources.saveOnly()
        await renamedOutput.expect([])
        precondition(sources.error != nil)

        let dual = FakeSetup([42, 77])
        let switcher = SetupModel(io: dual)
        await switcher.reload()
        switcher.edit {
            $0.selected = "42"
            $0.preset = DisplayPreset(mode: 256, policy: 2, cap: 65)
        }
        await switcher.saveOnly()
        await dual.expect(["save 42 256 2 true 65"])
        precondition(!switcher.active)
        // Cmd-S and the save-only entry cannot route audio on a clean plan.
        await switcher.saveOnly()
        await dual.expect([])
        await switcher.proceed()
        await dual.expect(["activate 42"])
        switcher.edit { $0.preset.cap = 50 }
        await switcher.saveOnly()
        await dual.expect(["save 42 256 2 true 50"])
        precondition(switcher.active)
        switcher.edit { $0.preset.ultra = true }
        await switcher.reload(automatic: true)
        precondition(switcher.canSaveOnly && switcher.plan?.preset.ultra == true)
        await switcher.saveOnly()
        await dual.expect(["save 42 256 2 true 50 ultra"])
        precondition(switcher.active && switcher.plan?.preset.ultra == true)
        switcher.edit { $0.selected = "77" }
        precondition(switcher.changingDisplay && !switcher.canSaveOnly)
        precondition(switcher.plan?.preset == DisplayPreset())
        await switcher.saveOnly()
        await switcher.proceed(switchNow: false)
        await switcher.proceed()
        await dual.expect([])
        let request = switcher.switchRequest!
        switcher.switchRequest = nil
        switcher.edit { $0.preset.cap = 72 }
        await switcher.proceed(confirmed: request)
        await dual.expect([])
        precondition(switcher.error != nil)
        await switcher.proceed()
        let accepted = switcher.switchRequest!
        switcher.switchRequest = nil
        await switcher.proceed(confirmed: accepted)
        await dual.expect(["save 77 128 1 true 72"])
        precondition(switcher.active && switcher.plan?.selected == "77")
        switcher.edit { $0.selected = "42" }
        precondition(switcher.plan?.preset == DisplayPreset(mode: 256, policy: 2, cap: 50, ultra: true))
        switcher.edit { $0.selected = "77" }
        switcher.edit { $0.preset.ultra = true }
        await switcher.saveOnly()
        await dual.expect(["save 77 128 1 true 72 ultra"])
        switcher.edit { $0.preset.ultra = false }
        await switcher.saveOnly()
        await dual.expect(["save 77 128 1 true 72"])
        precondition(switcher.active && switcher.plan?.preset.ultra == false)
        // A visible accessory requires an explicit switch. Even as capability
        // support changes, an automatic refresh must never activate anything.
        let accessory = FakeSetup(mode: .headphones)
        let phones = SetupModel(io: accessory, text: AppText(chinese: false))
        await phones.reload()
        precondition(phones.action == "Switch to Screen")
        await phones.reload(automatic: true)
        await accessory.expect([])
        await phones.proceed()
        await accessory.expect(["save 42 128 1 true 100", "activate 42"])
        precondition(phones.action == "Switch back to AirPods Pro")
        await accessory.disconnectPrevious()
        await phones.proceed()
        await accessory.expect([])
        precondition(phones.active && phones.error != nil)

        for support in ["native","unknown","invalid"] {
            let capability = FakeSetup()
            let blocked = SetupModel(io: capability)
            await blocked.reload()
            await capability.capability(support)
            await blocked.proceed()
            await blocked.reload()
            precondition(!blocked.canContinue)
            await blocked.proceed()
            await capability.expect([])
        }

        // Use a shorter timer in the fixture only. Edits to new targets are
        // drafts until the explicit button press; edits to the selected
        // target coalesce and retry if playback was already active.
        let writes = FakeSetup([42, 77])
        let editor = SetupModel(io: writes, editDelay: .milliseconds(20), retryDelay: .milliseconds(40))
        await editor.reload()
        editor.edit { $0.selected = "42"; $0.preset.cap = 80 }
        try? await Task.sleep(for: .milliseconds(65))
        await writes.expect([])
        await editor.proceed()
        await writes.expect(["save 42 128 1 true 80", "activate 42"])
        for cap in 55...65 { editor.edit { $0.preset.cap = cap } }
        for _ in 0..<100 where editor.pendingEdit { try? await Task.sleep(for: .milliseconds(10)) }
        await writes.expect(["save 42 128 1 true 65"])
        precondition(!editor.pendingEdit && editor.active)
        await writes.playback(true)
        editor.edit { $0.preset.ultra = true }
        for _ in 0..<100 where editor.plan?.snapshot.playing != true { try? await Task.sleep(for: .milliseconds(10)) }
        precondition(editor.pendingEdit && editor.active)
        await writes.expect([])
        await writes.playback(false)
        for _ in 0..<100 where editor.pendingEdit { try? await Task.sleep(for: .milliseconds(10)) }
        await writes.expect(["save 42 128 1 true 65 ultra"])
        precondition(!editor.pendingEdit && editor.error == nil)
        await writes.failNextSave()
        editor.edit { $0.preset.cap = 77 }
        for _ in 0..<100 where editor.error == nil { try? await Task.sleep(for: .milliseconds(10)) }
        try? await Task.sleep(for: .milliseconds(75))
        await writes.expect(["save 42 128 1 true 77 ultra"])
        precondition(editor.pendingEdit && editor.error != nil && editor.plan?.preset.cap == 77)
        await editor.retrySave()
        await writes.expect(["save 42 128 1 true 77 ultra"])
        precondition(!editor.pendingEdit && editor.error == nil)
        editor.edit { $0.preset.cap = 50 }
        editor.edit { $0.selected = "77" }
        editor.edit { $0.preset.ultra = true }
        try? await Task.sleep(for: .milliseconds(75))
        await writes.expect([])
        precondition(editor.changingDisplay)
        editor.edit { $0.selected = "42" }
        await writes.changePreset()
        for _ in 0..<100 where editor.error == nil { try? await Task.sleep(for: .milliseconds(10)) }
        precondition(editor.error != nil && editor.plan?.device == nil)
        await writes.expect([])
        let close = FakeSetup()
        let window = SetupModel(io: close, editDelay: .milliseconds(40))
        await window.reload()
        precondition(!window.needsConfirmation)
        await window.proceed()
        await close.expect(["save 42 128 1 true 100", "activate 42"])
        precondition(!window.needsConfirmation)
        window.edit { $0.preset.cap = 79 }
        precondition(window.needsConfirmation && !window.committing)
        precondition(window.discardForQuit() && !window.needsConfirmation)
        try? await Task.sleep(for: .milliseconds(85))
        await close.expect([])
        await close.slowWrites()
        window.edit { $0.preset.cap = 57 }
        for _ in 0..<100 where !window.committing { try? await Task.sleep(for: .milliseconds(5)) }
        precondition(window.needsConfirmation && window.committing && !window.discardForQuit())
        for _ in 0..<100 where window.committing { try? await Task.sleep(for: .milliseconds(10)) }
        await close.expect(["save 42 128 1 true 57"])
        precondition(!window.needsConfirmation)
        print("PASS explicit discard before debounce and quit protection during a write")
        print("PASS one-click activation/restore, headphone and native-volume safety, deferred edits and retry")
        print("PASS save-only safety, explicit target consent and per-display recall")
        print("PASS simulated first run, save only, reconnect preference, blocked devices, route failure, retry, restore and volume key.")
    }
}
