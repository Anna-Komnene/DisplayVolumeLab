// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// The window never opens an audio stream. Routing requires a button press.
import AppKit
import SwiftUI
import CoreAudio
import Foundation
import notify

struct AppText {
    static let appName = "Display Volume"
    var chinese = Locale.preferredLanguages.first?.hasPrefix("zh") ?? false
    func callAsFunction(_ zh: String, _ en: String) -> String { chinese ? zh : en }

    func describe(_ error: Error) -> String {
        if let issue = error as? InstallationIssue {
            switch issue {
            case .previousVersion:
                return self("重启 Mac 以完成 Display Volume 更新。", "Restart your Mac to finish updating Display Volume.")
            case .notReady:
                return self("显示器音频尚未就绪。请重新检测，仍未就绪时请重启 Mac。",
                            "Display audio isn’t ready. Check again. If it’s still unavailable, restart your Mac.")
            }
        }
        let reason = error.localizedDescription
        // Older helpers return Chinese diagnostics. Keep actionable failures
        // visible without sending people to internal component names.
        if reason.contains("无法连接音频转发") || reason.contains("重启 Mac") || reason.contains("重新安装") {
            return self("请在安装后重启 Mac。仍无法连接时，请重新安装。",
                        "Restart your Mac after installing. If it still won’t connect, reinstall the app.")
        }
        if reason.contains("虚拟输出") || reason.contains("转发服务") {
            return self("显示器音频尚未就绪，请重新检测。", "Display audio isn’t ready. Check again.")
        }
        if !chinese && reason.unicodeScalars.contains(where: { (0x4e00...0x9fff).contains($0.value) }) {
            if reason.contains("播放") { return "Pause playback, then retry." }
            if reason.contains("无法保存") { return "Couldn’t save settings. Try again." }
            if reason.contains("提示音") { return "Output switched. Alert sounds still use the previous device." }
            return "Check the display connection and sound output, then try again."
        }
        return reason.replacingOccurrences(of: "刷新", with: "重新检测")
    }
}

private enum InstallationIssue: Error {
    case previousVersion, notReady
}

private struct SettingsError: LocalizedError {
    var message: String
    var errorDescription: String? { message }
    init(_ message: String) { self.message = message }
}

private enum Control {
    // Reuse display identifiers only for this run of the settings app.
    static let windowKey = UUID().uuidString.replacingOccurrences(of: "-", with: "")

    // Drain stdout and stderr in parallel, even when a hardware service is slow.
    static func read(_ handle: FileHandle) async -> Data {
        await withCheckedContinuation { continuation in
            DispatchQueue.global(qos: .userInitiated).async {
                continuation.resume(returning: handle.readDataToEndOfFile())
            }
        }
    }

    static func run(_ arguments: [String]) async throws -> Data {
        guard let executable = Bundle.main.executableURL?.deletingLastPathComponent()
            .appendingPathComponent("displayctl"),
            FileManager.default.isExecutableFile(atPath: executable.path) else {
            throw SettingsError("应用缺少必要文件，请重新安装。")
        }
        let proc = Process()
        let output = Pipe(), errors = Pipe()
        proc.executableURL = executable
        proc.arguments = ["--window", windowKey] + arguments
        proc.standardInput = FileHandle.nullDevice
        proc.standardOutput = output
        proc.standardError = errors
        try proc.run()
        // Only terminate our own one-shot client if the audio service stops replying.
        DispatchQueue.global().asyncAfter(deadline: .now() + 15) { [weak proc] in
            if let proc, proc.isRunning { proc.terminate() }
        }
        async let stdout = read(output.fileHandleForReading)
        async let stderr = read(errors.fileHandleForReading)
        let (data, details) = await (stdout, stderr)
        proc.waitUntilExit()
        if proc.terminationReason != .exit {
            throw SettingsError("无法完成操作，请重新检测。")
        }
        guard proc.terminationStatus == 0 else {
            let message = String(decoding: details, as: UTF8.self)
                .trimmingCharacters(in: .whitespacesAndNewlines)
            throw SettingsError(message.isEmpty ? "无法连接，请检查显示器连接并重试。" : message)
        }
        return data
    }

    static func list() async throws -> Snapshot {
        let data = try await run(["list"])
        guard let result = try? JSONDecoder().decode(Snapshot.self, from: data) else {
            throw SettingsError("无法读取设备信息。请确认应用和驱动的版本一致。")
        }
        return result
    }
}


protocol SetupIO: Sendable {
    func list() async throws -> Snapshot
    func needsDriverRestart() async -> Bool
    func save(_ key: String, _ preset: DisplayPreset) async throws
    func wake() async
    func current() async -> OutputRoute
    func activate(key: String, challenge: String, relayID: UInt32, expected: OutputRoute) async throws
    func restore(expected: OutputRoute) async throws
}

private struct SystemIO: SetupIO {
    func list() async throws -> Snapshot { try await Control.list() }
    func needsDriverRestart() async -> Bool {
        await Task.detached { OutputRoute.needsDriverRestart() }.value
    }
    func save(_ key: String, _ preset: DisplayPreset) async throws {
        _ = try await Control.run(preset.arguments(for: key))
    }
    func wake() async { _ = try? await Control.run(["wake"]) }
    func current() async -> OutputRoute { await Task.detached { OutputRoute.read(challenge: Control.windowKey) }.value }
    func activate(key: String, challenge: String, relayID: UInt32, expected: OutputRoute) async throws {
        try await Task.detached(priority: .userInitiated) {
            try OutputRoute.activate(key: key, challenge: challenge, relayID: relayID, expectedOutput: expected.currentID,
                                     expectedUID: expected.currentUID, expectedProtected: expected.headphones)
        }.value
    }
    func restore(expected: OutputRoute) async throws {
        try await Task.detached(priority: .userInitiated) { try OutputRoute.restore(expected: expected) }.value
    }
}

// All changes of output originate in proceed() or restore(). An editor can
// automatically save *only* the already-selected physical target.
@MainActor
final class SetupModel: ObservableObject {
    private let io: any SetupIO
    let text: AppText
    private let editDelay: Duration
    private let retryDelay: Duration
    private let live: Bool
    private static let introKey = "DisplayVolumeLab.hasEnabledSystemVolume"
    private(set) var needsIntroduction: Bool
    private let volumeObserver = VolumeObserver()
    private var levelTask: Task<Void, Never>?
    private var levelPending = false
    private var routeRevision: UInt64 = 0
    private var checkBaseline: (volume: Float, muted: Bool)?

    init(io: (any SetupIO)? = nil, text: AppText = AppText(),
         editDelay: Duration = .milliseconds(450), retryDelay: Duration = .seconds(3),
         needsIntroduction: Bool? = nil) {
        live = io == nil
        self.needsIntroduction = needsIntroduction ?? (io == nil && !UserDefaults.standard.bool(forKey: Self.introKey))
        self.io = io ?? SystemIO()
        self.text = text
        self.editDelay = editDelay
        self.retryDelay = retryDelay
    }

    struct SwitchRequest: Equatable {
        enum Kind { case introduction, external, display, disable, restoreDisplay }
        let kind: Kind
        let outputID: UInt32
        let outputUID: Data
        let previousUID: Data?
        let epoch: UInt64?
        let direct: Bool
        let from: String
        let source: String?
        let key: String
        let title: String
        let preset: DisplayPreset
    }
    @Published var switchRequest: SwitchRequest?
    @Published var plan: SetupPlan?
    @Published var route: OutputRoute? {
        didSet {
            routeRevision &+= 1
            if oldValue?.epoch != route?.epoch || oldValue?.relayID != route?.relayID ||
                oldValue?.currentID != route?.currentID {
                stopCheck()
                verified = false
            } else if let baseline = checkBaseline, let route, let value = route.volume,
                      abs(value - baseline.volume) > 0.001 || baseline.muted != route.muted {
                stopCheck()
                verified = true
            }
            guard observed else { return }
            let virtual = route?.isActive == true
            volumeObserver.observe(route?.currentID, virtual: virtual) { [weak self] in
                if virtual { self?.volumeChanged() } else { self?.scheduleReload() }
            }
        }
    }
    @Published var busy = false
    @Published private(set) var committing = false
    @Published var error: String?
    @Published var note = ""
    @Published var verified = false
    @Published var checking = false
    private var observed = false
    private var healthToken: Int32 = -1
    deinit {
        if healthToken >= 0 { _ = notify_cancel(healthToken) }
    }
    private var reloadRequested = false
    private var debounce: Task<Void, Never>?
    private var pendingSave: Task<Void, Never>?
    private var keyTask: Task<Void, Never>?

    private func verifiedSession(_ r: OutputRoute, _ s: Snapshot) -> Bool {
        r.isActive && r.epoch != nil && r.relayID == s.relayID && s.relayID != 0 && s.driverReady
    }
    var active: Bool { route?.isActive == true && outputDisplay?.key == plan?.selected && plan?.ready == true }
    var outputWarning: String? {
        guard let p = plan, route?.isActive == true, let code = p.snapshot.outputError, code != 0 else { return nil }
        return text("显示器暂时无法播放声音。\n请检查连接，或切换到其他扬声器。",
                    "The display can’t play sound right now.\nCheck the connection or switch speakers.")
    }
    var saveWarning: String? {
        guard plan?.snapshot.volumeSaveFailed == true else { return nil }
        return text("这次的音量没能保存。下次连接时，音量可能会不同。",
                    "Couldn’t save the volume. It may be different next time you connect.")
    }
    var changingDisplay: Bool { route?.isActive == true && plan?.changesTarget == true }
    var canSaveOnly: Bool { !busy && switchRequest == nil && route?.currentUID != nil && !changingDisplay && plan?.canSave == true }
    var pendingEdit: Bool { plan?.edited == true && plan?.changesTarget == false }
    var needsConfirmation: Bool { committing || plan?.hasEdits == true }
    var closeTitle: String {
        committing ? text("正在应用设置", "Applying Settings") :
            text("仍有未保存的设置", "Unsaved Settings")
    }
    var closeDetail: String {
        committing ? text("请等待操作完成后再退出。", "Wait for the operation to finish before quitting.") :
            text("可以返回等待保存，或放弃未保存的修改。", "Return to finish saving, or discard unsaved changes.")
    }
    var discardTitle: String { text("放弃修改并退出", "Discard Changes and Quit") }
    @discardableResult
    func discardForQuit() -> Bool {
        guard !committing else { return false }
        cancelSave()
        plan = plan.map { SetupPlan($0.snapshot) }
        return true
    }
    var chosenName: String {
        guard let p = plan else { return "" }
        return p.device?.label(in: p.snapshot, unnamed: text("未命名显示器", "Unnamed display")) ?? ""
    }
    // The output shown in the main window is independent of the display
    // being edited in Settings. Never infer identity from a device name.
    var outputDisplay: Snapshot.Device? {
        guard let snapshot = plan?.snapshot, let route, route.currentUID != nil else { return nil }
        if route.isActive { return verifiedSession(route, snapshot) ? snapshot.saved : nil }
        return snapshot.uniqueDisplay(key: route.currentDisplayKey)
    }
    var canRestore: Bool {
        guard let r = route, outputDisplay != nil, r.isActive, r.canRestore,
              r.currentUID == OutputRoute.virtualUID, r.restoreUID != nil, r.epoch != nil else { return false }
        if let key = r.restoreDisplayKey { return plan?.snapshot.uniqueDisplay(key: key) != nil }
        return true
    }
    enum VolumeControl: Equatable {
        case off, on, enabled, native, unknown, unavailable
    }
    var volumeControl: VolumeControl? {
        guard let d = outputDisplay, let p = plan, let r = route else { return nil }
        if d.supportsSystemVolume { return .native }
        guard d.fixedVolume else { return .unknown }
        guard p.snapshot.eligible.contains(d) else { return .unavailable }
        if !r.isActive { return .off }
        return canRestore && r.restoreDisplayKey == d.key ? .on : .enabled
    }
    var canContinue: Bool {
        guard let plan, let route else { return false }
        return canContinue(with: plan, from: route)
    }
    private func canContinue(with p: SetupPlan, from r: OutputRoute) -> Bool {
        guard !busy, switchRequest == nil, p.device != nil, r.currentID != 0, r.currentUID != nil else { return false }
        if r.isActive {
            guard let outputDisplay else { return false }
            if outputDisplay.key == p.selected { return canRestore }
        }
        return p.changed ? p.canSave : p.snapshot.saved != nil
    }

    // HAL callbacks only refresh the route. Do not run displayctl or
    // interrupt an edit for every step of the system volume slider.
    func volumeChanged() {
        levelPending = true
        guard !busy, levelTask == nil else { return }
        levelTask = Task { [weak self] in
            guard let self else { return }
            defer { self.levelTask = nil }
            while self.levelPending && !self.busy {
                self.levelPending = false
                guard let original = self.route, original.isActive else { return }
                let revision = self.routeRevision
                let latest = await self.io.current()
                if self.busy { self.levelPending = true; return }
                guard revision == self.routeRevision else { continue }
                guard self.sameOutput(latest), original.epoch == latest.epoch,
                      original.relayID == latest.relayID else {
                    self.scheduleReload()
                    return
                }
                self.route = latest
            }
        }
    }
    func start() {
        guard !observed else { return }
        observed = true
        // This notification carries no data or authority. Re-read the
        // current state through the same path as a HAL device change.
        _ = notify_register_dispatch("local.displayvolumelab.health", &healthToken, .main) { [weak self] _ in
            Task { @MainActor in self?.scheduleReload() }
        }
        for key in [kAudioHardwarePropertyDevices, kAudioHardwarePropertyDefaultOutputDevice] {
            var address = AudioObjectPropertyAddress(mSelector: key, mScope: kAudioObjectPropertyScopeGlobal,
                                                     mElement: kAudioObjectPropertyElementMain)
            AudioObjectAddPropertyListenerBlock(AudioObjectID(kAudioObjectSystemObject), &address,
                                                DispatchQueue.main) { [weak self] _, _ in
                Task { @MainActor in
                    if key == kAudioHardwarePropertyDevices {
                        self?.volumeObserver.observe(nil) {}
                    }
                    self?.scheduleReload()
                }
            }
        }
        Task { await reload() }
    }
    func scheduleReload() {
        debounce?.cancel()
        debounce = Task {
            try? await Task.sleep(for: .milliseconds(320))
            if !Task.isCancelled { await reload(automatic: true) }
        }
    }
    private func finish() {
        committing = false
        busy = false
        if levelPending { volumeChanged() }
        if reloadRequested {
            reloadRequested = false
            scheduleReload()
        }
    }
    private func sameOutput(_ current: OutputRoute) -> Bool {
        DisplayMatch.sameUID(route?.currentUID, current.currentUID) &&
            route?.currentID == current.currentID && route?.isActive == current.isActive &&
            route?.currentDisplayKey == current.currentDisplayKey &&
            route?.currentName == current.currentName && route?.headphones == current.headphones
    }
    private func readSnapshot() async throws -> Snapshot {
        let state = try await io.list()
        guard state.preferencesUnavailable != true else {
            // An unreadable store can look like first use. Keep the last good
            // drafts, but require a successful refresh before any new action.
            cancelSave()
            stopCheck()
            verified = false
            switchRequest = nil
            route = nil
            throw SettingsError(text("暂时读不到你的设置。\n原来的设置已保留，请稍后再试。",
                                     "Couldn’t read your settings.\nThey’re safe. Try again in a moment."))
        }
        return state
    }
    func reload(automatic: Bool = false) async {
        if busy || switchRequest != nil { reloadRequested = true; return }
        busy = true
        defer { finish() }
        if !automatic || route == nil { error = nil; note = "" }
        do {
            var state = try await readSnapshot()
            // A list request already wakes a parked HAL. Give it one bounded
            // retry on launch or manual refresh, never on each volume step.
            let checkInstall = !automatic || route == nil
            if checkInstall && !state.driverReady && !state.eligible.isEmpty {
                try await Task.sleep(for: .milliseconds(250))
                state = try await readSnapshot()
            }
            if (checkInstall || plan?.snapshot.saved?.key != state.saved?.key) && !state.eligible.isEmpty {
                if await io.needsDriverRestart() { throw InstallationIssue.previousVersion }
                if !state.driverReady { throw InstallationIssue.notReady }
            }
            let newRoute = await io.current()
            if state.saved?.key != plan?.snapshot.saved?.key || !sameOutput(newRoute) || (state.outputError ?? 0) != 0 {
                stopCheck()
                verified = false
                note = ""
            }
            let next = SetupPlan(state, keeping: plan)
            if plan?.changed == true && next.device == nil && !state.eligible.isEmpty {
                note = text("设备或设置已变化，请重新选择显示器。", "The display or its settings changed. Choose again.")
            }
            plan = next
            route = newRoute
            if !pendingEdit {
                cancelSave()
            } else if pendingSave == nil && error == nil {
                // A failed refresh cancelled the timer. Do not pretend to
                // be saving or retry a failed write without a user action.
                error = text("修改还没保存。请在设置里点「重试」。",
                             "Changes haven’t been saved. Click Retry in Settings.")
            }
        } catch {
            stopCheck()
            cancelSave()
            // Preserve edits, but do not let the last known route authorize a write.
            route = nil
            self.error = text.describe(error)
        }
    }
    func edit(_ body: (inout SetupPlan) -> Void) {
        guard !busy, switchRequest == nil, route?.currentUID != nil, var next = plan else { return }
        body(&next)
        cancelSave()
        plan = next
        stopCheck()
        verified = false
        error = nil
        note = ""
        if pendingEdit { scheduleSave() }
    }
    func cancelSave() {
        pendingSave?.cancel()
        pendingSave = nil
    }

    // Keep waiting only while there is a draft on the same target. Limit
    // retries during long playback. Never retry a failed write on a timer.
    private func scheduleSave(attempt: Int = 0) {
        cancelSave()
        guard attempt < 21 else {
            error = text("请停止播放后重试，修改尚未保存。", "Stop playback and retry to save your edits.")
            return
        }
        let delay = attempt == 0 ? editDelay : retryDelay
        pendingSave = Task { [weak self] in
            try? await Task.sleep(for: delay)
            guard !Task.isCancelled, let self, self.pendingEdit, self.route != nil else { return }
            self.pendingSave = nil
            if self.busy || self.switchRequest != nil {
                self.scheduleSave(attempt: attempt)
                return
            }
            await self.proceed(switchNow: false, autosave: attempt)
        }
    }

    // Cmd-S has no permission to route audio. Changing the physical target of
    // an active virtual output would redirect sound even without a HAL write.
    func saveOnly() async {
        guard canSaveOnly else { return }
        await proceed(switchNow: false)
    }
    func retrySave() async {
        guard !busy, pendingEdit else { return }
        if route == nil { await reload() }
        guard pendingEdit, route != nil else { return }
        await proceed(switchNow: false, autosave: 0)
    }

    // A delayed button or switch event must not act on a newer output.
    func connect(_ device: Snapshot.Device, from original: OutputRoute) async {
        guard !busy, switchRequest == nil, sameOutput(original), route?.epoch == original.epoch,
              plan?.snapshot.eligible.contains(where: { $0.matches(device) }) == true,
              !(original.isActive && outputDisplay?.key == device.key) else { return }
        await proceed(choosing: device.key)
    }

    func respond(to request: SwitchRequest, accepting: Bool) async {
        guard request == switchRequest else { return }
        switchRequest = nil
        defer {
            if reloadRequested && !busy {
                reloadRequested = false
                scheduleReload()
            }
        }
        guard accepting else { return }
        switch request.kind {
        case .disable, .restoreDisplay: await restore(confirmed: request)
        default: await proceed(confirmed: request, choosing: request.key)
        }
    }

    private func request(_ kind: SwitchRequest.Kind, _ p: SetupPlan, _ r: OutputRoute,
                         title: String) -> SwitchRequest {
        let from = outputDisplay?.label(in: p.snapshot, unnamed: text("显示器", "Display")) ?? r.currentName
        return SwitchRequest(kind: kind, outputID: r.currentID, outputUID: Data((r.currentUID ?? "").utf8),
                             previousUID: r.restoreUID.map { Data($0.utf8) }, epoch: r.epoch,
                             direct: r.currentDisplayKey == p.selected, from: from,
                             source: p.snapshot.saved?.key, key: p.selected, title: title, preset: p.preset)
    }
    private func authorized(_ required: SwitchRequest?, confirmed: SwitchRequest?) -> Bool {
        if confirmed == required { return true }
        if confirmed == nil { switchRequest = required }
        else { error = text("输出或设置已变化，请重新确认。", "Output or settings changed. Check again.") }
        return false
    }

    func proceed(switchNow: Bool = true, confirmed: SwitchRequest? = nil,
                 autosave: Int? = nil, choosing: String? = nil) async {
        guard !busy, switchRequest == nil, var p = plan,
              let r = route, r.currentID != 0, r.currentUID != nil else { return }
        // Keep a proposed switch local until it is accepted. Cancelling the
        // sheet leaves both the Settings selection and its save timer intact.
        if let choosing {
            guard switchNow else { return }
            p.selected = choosing
        }
        guard let d = p.device else { return }
        if autosave != nil {
            guard !switchNow, pendingEdit, p.preset.valid else { return }
        } else if switchNow ? !canContinue(with: p, from: r) : !canSaveOnly { return }
        if switchNow {
            if r.isActive && outputDisplay?.key == p.selected {
                await restore(confirmed: confirmed)
                return
            }
            let kind: SwitchRequest.Kind?
            if r.headphones { kind = .external }
            else if (r.isActive && p.changesTarget) || (r.currentDisplayKey != nil && r.currentDisplayKey != d.key) { kind = .display }
            else { kind = needsIntroduction ? .introduction : nil }
            let name = d.label(in: p.snapshot, unnamed: text("未命名显示器", "Unnamed display"))
            guard authorized(kind.map { request($0, p, r, title: name) }, confirmed: confirmed) else { return }
        }
        cancelSave()
        stopCheck()
        busy = true
        committing = true
        error = nil
        note = ""
        defer { finish() }
        var written = false
        do {
            let latest = try await readSnapshot()
            if let autosave, latest.playing {
                route = await io.current()
                plan = SetupPlan(latest, keeping: p)
                guard pendingEdit, plan?.selected == d.key else {
                    throw SettingsError(text("设置已变化，请重新选择。", "Settings changed. Choose the display again."))
                }
                scheduleSave(attempt: autosave + 1)
                return
            }
            guard p.changed ? p.mayApply(to: latest) : p.saved(in: latest) else {
                plan = SetupPlan(latest, keeping: p)
                throw SettingsError(latest.playing && p.changed ?
                    text("请先停止播放，再重新检测。", "Stop playback, then check again.") :
                    text("设备或设置已经变化，请重新确认。", "The display or its settings changed. Check again."))
            }
            let now = await io.current()
            guard sameOutput(now), r.epoch == now.epoch,
                  !now.isActive || verifiedSession(now, latest) else {
                throw SettingsError(text("系统输出已变化，请重新确认。", "Sound output changed. Check again."))
            }
            if p.changed {
                try await io.save(d.key, p.preset)
                written = true
            } else if !latest.driverReady {
                await io.wake()
            }
            // A save can briefly restart the relay. Resolve the selected
            // display again before switching or acknowledging a save.
            var fresh = try await readSnapshot()
            let waitForRoute = switchNow || r.isActive
            for _ in 0..<8 {
                if p.saved(in: fresh) && (!waitForRoute || fresh.driverReady && fresh.canResolveTarget) { break }
                try await Task.sleep(for: .milliseconds(250))
                fresh = try await readSnapshot()
            }
            guard p.saved(in: fresh) else {
                plan = SetupPlan(fresh, keeping: p)
                throw SettingsError(text("无法确认设置，请检查连接后重试。", "Check your display connection and retry."))
            }
            plan = SetupPlan(fresh, keeping: p, committedKey: d.key)
            if !switchNow {
                let current = await io.current()
                note = sameOutput(current) ? text("设置已保存", "Settings saved") :
                    text("已保存。系统输出已变化，请检查。", "Saved. Check the new sound output.")
                route = current
                return
            }
            // A first-time save may have just published an older, still-loaded driver.
            if await io.needsDriverRestart() { throw InstallationIssue.previousVersion }
            guard fresh.driverReady, fresh.canResolveTarget else { throw InstallationIssue.notReady }
            let before = await io.current()
            guard sameOutput(before) else {
                throw SettingsError(text("系统输出已变化，请确认后再切换。", "Sound output changed. Check before switching."))
            }
            if !before.isActive {
                try await io.activate(key: d.key, challenge: fresh.challenge, relayID: fresh.relayID, expected: before)
            }
            route = await io.current()
            guard active else {
                throw SettingsError(text("无法确认切换，请检查系统声音输出。", "Check your sound output and retry."))
            }
            if needsIntroduction {
                needsIntroduction = false
                if live { UserDefaults.standard.set(true, forKey: Self.introKey) }
            }
            verified = false
        } catch {
            if error is InstallationIssue {
                route = nil
            } else if route != nil { route = await io.current() }
            self.error = (written ? text("设置已写入。", "Settings written. ") : "") + text.describe(error)
        }
    }
    func restore(from original: OutputRoute? = nil, confirmed: SwitchRequest? = nil) async {
        guard !busy, switchRequest == nil, canRestore, let p = plan, let r = route else { return }
        if let original {
            guard sameOutput(original), original.epoch == r.epoch,
                  DisplayMatch.sameUID(original.restoreUID, r.restoreUID) else { return }
        }
        let kind: SwitchRequest.Kind? = volumeControl == .on ? .disable :
            (r.restoreDisplayKey != nil ? .restoreDisplay : nil)
        let name = p.snapshot.uniqueDisplay(key: r.restoreDisplayKey)?
            .label(in: p.snapshot, unnamed: text("未命名显示器", "Unnamed display")) ?? r.restoreName
        guard authorized(kind.map { request($0, p, r, title: name) }, confirmed: confirmed) else { return }
        stopCheck()
        busy = true
        committing = true
        error = nil
        note = ""
        defer { finish() }
        do {
            let latest = await io.current()
            guard sameOutput(latest), latest.canRestore, r.restoreName == latest.restoreName,
                  DisplayMatch.sameUID(r.restoreUID, latest.restoreUID), r.epoch == latest.epoch,
                  r.relayID == latest.relayID, r.restoreDisplayKey == latest.restoreDisplayKey else {
                throw SettingsError(text("原输出已变化，请重新确认。", "Previous output changed. Check again."))
            }
            try await io.restore(expected: r)
            verified = false
        } catch { self.error = text.describe(error) }
        route = await io.current()
        if error == nil && !DisplayMatch.sameUID(route?.currentUID, r.restoreUID) {
            error = text("无法确认当前输出，请重新检测。", "Couldn’t verify sound output. Check again.")
        }
    }
    func stopCheck() {
        keyTask?.cancel()
        keyTask = nil
        checkBaseline = nil
        checking = false
    }
    // Observe the same source as the window. A second polling loop could
    // overwrite a more recent mute or route update with an older reading.
    func checkKeys() {
        guard active, !busy, outputWarning == nil, error == nil else { return }
        stopCheck()
        verified = false
        note = ""
        guard let route, let value = route.volume else {
            error = text("暂时无法读取音量，请重试。", "Volume unavailable. Try again.")
            return
        }
        checkBaseline = (value, route.muted)
        checking = true
        keyTask = Task { [weak self] in
            do { try await Task.sleep(for: .seconds(15)) } catch { return }
            guard let self else { return }
            self.stopCheck()
            self.note = self.text("未检测到音量变化，请重试。", "No change detected. Try again.")
        }
    }
}

#if !SETUP_PREVIEW
final class WindowDelegate: NSObject, NSApplicationDelegate {
    weak var model: SetupModel?
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        guard let model, model.needsConfirmation else { return .terminateNow }
        let alert = NSAlert()
        alert.messageText = model.closeTitle
        alert.informativeText = model.closeDetail
        alert.addButton(withTitle: model.text("返回", "Go Back"))
        if !model.committing { alert.addButton(withTitle: model.discardTitle).hasDestructiveAction = true }
        return alert.runModal() == .alertSecondButtonReturn && model.discardForQuit() ? .terminateNow : .terminateCancel
    }
}

@main
struct DisplayVolumeApp: App {
    @NSApplicationDelegateAdaptor(WindowDelegate.self) var delegate
    @StateObject private var model = SetupModel()
    var body: some Scene {
        Window(Text(verbatim: AppText.appName), id: "main") {
            SetupView(model: model)
                .onAppear { delegate.model = model; model.start() }
                .onDisappear { model.stopCheck() }
                .dismissalConfirmationDialog(model.closeTitle, shouldPresent: model.needsConfirmation) {
                    if !model.committing {
                        Button(model.discardTitle, role: .destructive) {
                            if model.discardForQuit() { NSApp.terminate(nil) }
                        }
                    }
                    Button(model.text("返回", "Go Back"), role: .cancel) {}
                } message: {
                    Text(model.closeDetail)
                }
                .onReceive(NotificationCenter.default.publisher(for: NSApplication.didBecomeActiveNotification)) { _ in
                    if model.plan != nil { model.scheduleReload() }
                }
        }
        .windowResizability(.contentSize)
        .commands {
            CommandGroup(replacing: .appInfo) {
                Button(model.text("关于 Display Volume", "About Display Volume")) {
                    let info = Bundle.main.infoDictionary
                    if let version = info?["CFBundleShortVersionString"] as? String,
                       let channel = info?["DVLReleaseChannel"] as? String {
                        NSApp.orderFrontStandardAboutPanel(options: [.applicationVersion: "\(version) \(channel)"])
                    } else {
                        NSApp.orderFrontStandardAboutPanel(nil)
                    }
                }
            }
            CommandGroup(replacing: .newItem) {
                Button(model.text("重新检测", "Check Again")) { Task { await model.reload() } }
                    .disabled(model.busy).keyboardShortcut("r")
                Button(model.text("保存设置", "Save Settings")) { Task { await model.saveOnly() } }
                    .disabled(!model.canSaveOnly).keyboardShortcut("s")
            }
            MaintenanceCommands(canUninstall: !model.busy && !model.needsConfirmation && model.switchRequest == nil)
        }
        Settings {
            DisplaySettingsView(model: model)
                .onAppear { delegate.model = model; model.start() }
        }
        .windowResizability(.contentSize)
    }
}
#endif
