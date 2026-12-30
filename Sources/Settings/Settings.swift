// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// The window never opens an audio stream. Routing requires a button press.
import AppKit
import SwiftUI
import CoreAudio
import Foundation

struct AppText {
    var chinese = Locale.preferredLanguages.first?.hasPrefix("zh") ?? false
    func callAsFunction(_ zh: String, _ en: String) -> String { chinese ? zh : en }

    func describe(_ error: Error) -> String {
        let reason = error.localizedDescription
        // The relay and older routing helpers can return Chinese diagnostics.
        if !chinese && reason.unicodeScalars.contains(where: { (0x4e00...0x9fff).contains($0.value) }) {
            return "Check the display connection and sound output, then retry. Restart your Mac after installing."
        }
        return reason
    }
}

private struct SettingsError: LocalizedError {
    var message: String
    var errorDescription: String? { message }
    init(_ message: String) { self.message = message }
}

private enum Control {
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
            throw SettingsError("应用内缺少 displayctl。请重新安装完整的设置应用。")
        }
        let proc = Process()
        let output = Pipe(), errors = Pipe()
        proc.executableURL = executable
        proc.arguments = arguments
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
            throw SettingsError("音频服务未能完成请求。请刷新后核对设置。")
        }
        guard proc.terminationStatus == 0 else {
            let message = String(decoding: details, as: UTF8.self)
                .trimmingCharacters(in: .whitespacesAndNewlines)
            throw SettingsError(message.isEmpty ? "无法访问音频服务。请检查驱动和显示器连接。" : message)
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
    func save(_ key: String, _ preset: DisplayPreset) async throws
    func wake() async
    func current() async -> OutputRoute
    func activate(key: String, challenge: String, relayID: UInt32, expectedOutput: UInt32) async throws
    func restore() async throws
}

private struct SystemIO: SetupIO {
    func list() async throws -> Snapshot { try await Control.list() }
    func save(_ key: String, _ preset: DisplayPreset) async throws {
        _ = try await Control.run(preset.arguments(for: key))
    }
    func wake() async { _ = try? await Control.run(["wake"]) }
    func current() async -> OutputRoute { await Task.detached { OutputRoute.read() }.value }
    func activate(key: String, challenge: String, relayID: UInt32, expectedOutput: UInt32) async throws {
        try await Task.detached(priority: .userInitiated) {
            try OutputRoute.activate(key: key, challenge: challenge, relayID: relayID, expectedOutput: expectedOutput)
        }.value
    }
    func restore() async throws {
        try await Task.detached(priority: .userInitiated) { try OutputRoute.restore() }.value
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
    init(io: (any SetupIO)? = nil, text: AppText = AppText(),
         editDelay: Duration = .milliseconds(450), retryDelay: Duration = .seconds(3)) {
        self.io = io ?? SystemIO()
        self.text = text
        self.editDelay = editDelay
        self.retryDelay = retryDelay
    }

    struct SwitchRequest: Equatable {
        let source: String?
        let key: String
        let title: String
        let preset: DisplayPreset
    }
    @Published var switchRequest: SwitchRequest?
    @Published var showAdvanced = false
    @Published var plan: SetupPlan?
    @Published var route: OutputRoute?
    @Published var busy = false
    @Published private(set) var committing = false
    @Published var error: String?
    @Published var note = ""
    @Published var verified = false
    @Published var checking = false
    private var observed = false
    private var reloadRequested = false
    private var debounce: Task<Void, Never>?
    private var pendingSave: Task<Void, Never>?
    private var keyTask: Task<Void, Never>?
    private var generation = 0

    var active: Bool { route?.isActive == true && plan?.ready == true }
    var changingDisplay: Bool { route?.isActive == true && plan?.changesTarget == true }
    var canSaveOnly: Bool { !busy && route != nil && !changingDisplay && plan?.canSave == true }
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
    var action: String {
        if active, let r = route {
            return r.canRestore ? text("切回\(r.restoreName)", "Switch back to \(r.restoreName)") :
                text("打开声音设置", "Open Sound Settings")
        }
        guard let p = plan else { return text("重试", "Retry") }
        if p.device == nil || route == nil || (p.snapshot.playing && p.changed) {
            return text("重新检测", "Check Again")
        }
        if changingDisplay || route?.headphones == true {
            return text("切换到 \(chosenName)", "Switch to \(chosenName)")
        }
        return text("启用音量键", "Enable Volume Keys")
    }
    var canContinue: Bool {
        guard !busy, let p = plan, p.device != nil, let route, route.currentID != 0 else { return false }
        if active { return route.canRestore }
        return p.changed ? p.canSave : p.snapshot.saved != nil
    }
    func start() {
        guard !observed else { return }
        observed = true
        for key in [kAudioHardwarePropertyDevices, kAudioHardwarePropertyDefaultOutputDevice] {
            var address = AudioObjectPropertyAddress(mSelector: key, mScope: kAudioObjectPropertyScopeGlobal,
                                                     mElement: kAudioObjectPropertyElementMain)
            AudioObjectAddPropertyListenerBlock(AudioObjectID(kAudioObjectSystemObject), &address,
                                                DispatchQueue.main) { [weak self] _, _ in
                Task { @MainActor in self?.scheduleReload() }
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
        if reloadRequested {
            reloadRequested = false
            scheduleReload()
        }
    }
    private func sameOutput(_ current: OutputRoute) -> Bool {
        route?.currentID == current.currentID && route?.isActive == current.isActive &&
            route?.currentName == current.currentName && route?.headphones == current.headphones
    }
    func reload(automatic: Bool = false) async {
        if busy { reloadRequested = true; return }
        busy = true
        defer { finish() }
        if !automatic || route == nil { error = nil; note = "" }
        do {
            let state = try await io.list()
            let newRoute = await io.current()
            if state.saved?.key != plan?.snapshot.saved?.key || !sameOutput(newRoute) {
                stopCheck()
                verified = false
                note = ""
            }
            let next = SetupPlan(state, keeping: plan)
            if plan?.changed == true && next.device == nil && !state.eligible.isEmpty {
                note = text("设备或设置已变化，请重新选择显示器。", "The display or its settings changed. Choose again.")
            }
            if next.device == nil { showAdvanced = false }
            plan = next
            route = newRoute
            if !pendingEdit { cancelSave() }
        } catch {
            stopCheck()
            cancelSave()
            // Preserve edits, but do not let the last known route authorize a write.
            route = nil
            self.error = text.describe(error)
        }
    }
    func edit(_ body: (inout SetupPlan) -> Void) {
        guard !busy, var next = plan else { return }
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
            if self.busy {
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

    func proceed(switchNow: Bool = true, confirmed: SwitchRequest? = nil, autosave: Int? = nil) async {
        guard !busy, let p = plan, let d = p.device, let r = route, r.currentID != 0 else { return }
        if autosave != nil {
            guard !switchNow, pendingEdit, p.preset.valid else { return }
        } else if switchNow ? !canContinue : !canSaveOnly { return }
        let request = SwitchRequest(source: p.snapshot.saved?.key, key: d.key,
                                    title: chosenName, preset: p.preset)
        if let confirmed {
            guard changingDisplay && confirmed == request else {
                error = text("显示器或设置已变化，请重新确认。", "The display or its settings changed. Check again.")
                return
            }
        } else if changingDisplay {
            switchRequest = request
            return
        }
        if switchNow && active {
            await restore()
            return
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
            let latest = try await io.list()
            if let autosave, latest.playing {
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
            guard sameOutput(await io.current()) else {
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
            var fresh = try await io.list()
            let waitForRoute = switchNow || r.isActive
            for _ in 0..<8 {
                if p.saved(in: fresh) && (!waitForRoute || fresh.driverReady && fresh.canResolveTarget) { break }
                try await Task.sleep(for: .milliseconds(250))
                fresh = try await io.list()
            }
            guard p.saved(in: fresh) else {
                plan = SetupPlan(fresh, keeping: p)
                throw SettingsError(text("无法确认设置，请检查连接后重试。", "Check your display connection and retry."))
            }
            plan = SetupPlan(fresh)
            if !switchNow {
                let current = await io.current()
                note = sameOutput(current) ? text("设置已保存", "Settings saved") :
                    text("已保存。系统输出已变化，请检查。", "Saved. Check the new sound output.")
                route = current
                return
            }
            guard fresh.driverReady, fresh.canResolveTarget else {
                throw SettingsError(text("请检查连接。首次安装后请重启 Mac。", "Check the connection. Restart your Mac after installing."))
            }
            let before = await io.current()
            guard sameOutput(before) else {
                throw SettingsError(text("系统输出已变化，请确认后再切换。", "Sound output changed. Check before switching."))
            }
            if !before.isActive {
                try await io.activate(key: d.key, challenge: fresh.challenge, relayID: fresh.relayID, expectedOutput: before.currentID)
            }
            route = await io.current()
            guard route?.isActive == true else {
                throw SettingsError(text("无法确认切换，请检查系统声音输出。", "Check your sound output and retry."))
            }
            verified = false
        } catch {
            route = await io.current()
            self.error = (written ? text("设置已写入。", "Settings written. ") : "") + text.describe(error)
        }
    }
    func restore() async {
        guard !busy, route?.canRestore == true else { return }
        stopCheck()
        busy = true
        committing = true
        error = nil
        note = ""
        defer { finish() }
        do {
            let latest = await io.current()
            guard sameOutput(latest), latest.canRestore, route?.restoreName == latest.restoreName else {
                throw SettingsError(text("原输出已变化，请重新确认。", "Previous output changed. Check again."))
            }
            try await io.restore()
            verified = false
        } catch { self.error = text.describe(error) }
        route = await io.current()
    }
    func stopCheck() {
        generation += 1
        keyTask?.cancel()
        keyTask = nil
        checking = false
    }
    func checkKeys() {
        guard active, !busy else { return }
        stopCheck()
        let ticket = generation
        checking = true
        verified = false
        error = nil
        note = ""
        keyTask = Task {
            defer { if generation == ticket { checking = false } }
            let start = await io.current()
            guard !Task.isCancelled else { return }
            guard start.isActive, let baseline = start.volume else {
                error = text("暂时无法读取音量，请重试。", "Volume unavailable. Try again.")
                return
            }
            route = start
            for _ in 0..<100 {
                try? await Task.sleep(for: .milliseconds(150))
                if Task.isCancelled { return }
                let next = await io.current()
                guard !Task.isCancelled else { return }
                route = next
                guard next.isActive else { return }
                if let volume = next.volume, abs(volume - baseline) > 0.001 || next.muted != start.muted {
                    verified = true
                    return
                }
            }
            note = text("未检测到音量变化，请重试。", "No change detected. Try again.")
        }
    }
}

private struct Monitor: View {
    var connected: Bool
    var active: Bool
    var headphones: Bool

    // A small, resolution-independent display with a waveform drawn in points.
    var body: some View {
        ZStack {
            Path { path in
                path.move(to: .init(x: 52, y: 65))
                for point in [CGPoint(x: 72, y: 65), .init(x: 74, y: 78), .init(x: 83, y: 81),
                              .init(x: 83, y: 83), .init(x: 41, y: 83), .init(x: 41, y: 81),
                              .init(x: 50, y: 78)] { path.addLine(to: point) }
                path.closeSubpath()
            }
            .fill(LinearGradient(colors: [.init(white: 0.35), .init(white: 0.83), .init(white: 0.58)],
                                 startPoint: .init(x: 0.5, y: 0.1), endPoint: .bottom))
            .shadow(color: .black.opacity(0.18), radius: 2, y: 1)
            RoundedRectangle(cornerRadius: 8)
                .fill(Color(red: 0.13, green: 0.15, blue: 0.2))
                .stroke(.gray, lineWidth: 0.7)
                .frame(width: 116, height: 68)
                .overlay(screen)
                .offset(y: -8)
        }
        .frame(width: 124, height: 88)
        .saturation(connected ? 1 : 0)
        .opacity(connected ? 1 : 0.48)
        .overlay(alignment: .bottomTrailing) {
            if active || headphones {
                Image(systemName: active ? "checkmark" : "headphones")
                    .font(.system(size: 14, weight: .bold)).foregroundStyle(.white)
                    .frame(width: 28, height: 28)
                    .background(active ? Color(red: 0.06, green: 0.58, blue: 0.32) : .blue, in: Circle())
                    .padding(3).background(Color(nsColor: .windowBackgroundColor), in: Circle())
                    .padding(.bottom, 4)
            }
        }
        .accessibilityHidden(true)
    }

    private var screen: some View {
        ZStack {
            LinearGradient(colors: [Color(red: 0.25, green: 0.2, blue: 0.65),
                                    .init(red: 0.33, green: 0.45, blue: 1),
                                    .init(red: 0.25, green: 0.91, blue: 0.91)],
                           startPoint: .topLeading, endPoint: .bottomTrailing)
            Path { p in
                p.move(to: .init(x: 0, y: 4))
                p.addCurve(to: .init(x: 108, y: 2), control1: .init(x: 35, y: 15), control2: .init(x: 43, y: 70))
                p.addLine(to: .init(x: 108, y: 0))
                p.addLine(to: .zero)
            }.fill(.white.opacity(0.13))
            Path { p in
                p.move(to: .init(x: 0, y: 13))
                p.addCurve(to: .init(x: 108, y: 14), control1: .init(x: 48, y: 62), control2: .init(x: 69, y: 3))
                p.addLine(to: .init(x: 108, y: 60))
                p.addLine(to: .init(x: 0, y: 60))
            }.fill(LinearGradient(colors: [.init(red: 0.71, green: 0.58, blue: 1), .indigo, .blue],
                                  startPoint: .topLeading, endPoint: .bottomTrailing))
            Path { p in
                p.move(to: .init(x: 0, y: 47))
                p.addCurve(to: .init(x: 108, y: 34), control1: .init(x: 47, y: 68), control2: .init(x: 62, y: 25))
                p.addLine(to: .init(x: 108, y: 60))
                p.addLine(to: .init(x: 0, y: 60))
            }.fill(.indigo.opacity(0.55))
            HStack(spacing: 2.5) {
                ForEach([7, 19, 10, 31, 20, 13, 6], id: \.self) { height in
                    Capsule().fill(.white).frame(width: 3.5, height: CGFloat(height))
                }
            }
        }.frame(width: 108, height: 60).clipShape(.rect(cornerRadius: 5))
    }
}

private struct ActionStyle: ButtonStyle {
    let quiet: Bool
    @Environment(\.isEnabled) private var enabled
    @Environment(\.colorScheme) private var scheme
    func makeBody(configuration: Configuration) -> some View {
        let ink = Color.primary.opacity(scheme == .dark ? 0.11 : 0.065)
        configuration.label
            .font(.system(size: 14, weight: .semibold))
            .lineLimit(1).truncationMode(.middle)
            .padding(.horizontal, 12)
            .frame(maxWidth: .infinity, minHeight: 40)
            .foregroundStyle(quiet ? Color.primary : .white)
            .background(quiet ? ink : Color(red: 0.025, green: 0.395, blue: 0.9), in: .rect(cornerRadius: 11))
            .contentShape(.rect(cornerRadius: 11))
            .brightness(configuration.isPressed ? -0.08 : 0)
            .opacity(enabled ? 1 : 0.6)
    }
}

struct SetupView: View {
    @ObservedObject var model: SetupModel
    private var t: AppText { model.text }
    private var snapshot: Snapshot? { model.plan?.snapshot }
    private var choices: [Snapshot.Device] { snapshot?.eligible ?? [] }
    private var native: Bool {
        guard let devices = snapshot?.devices, !devices.isEmpty else { return false }
        return devices.allSatisfy { $0.nativeVolume == true && $0.volumeSupport == "native" }
    }
    private var headphones: Bool { model.route?.headphones == true && model.plan?.device != nil }
    private var advanced: Bool { model.showAdvanced && model.plan?.device != nil }
    private var showPicker: Bool { !choices.isEmpty && (choices.count > 1 || model.plan?.device == nil) }
    private var title: String {
        guard let state = snapshot else {
            return model.error == nil ? t("正在检测显示器…", "Checking displays…") : t("暂时无法连接", "Connection unavailable")
        }
        if state.devices.isEmpty { return t("等待显示器连接", "Waiting for a display") }
        if !model.chosenName.isEmpty { return model.chosenName }
        if state.devices.count == 1, let name = state.devices.first?.name, !name.isEmpty { return name }
        return native ? t("已支持音量键", "Volume keys supported") : t("请选择显示器", "Choose a display")
    }

    private var status: String {
        if let error = model.error { return error }
        guard let p = model.plan else { return t("正在检查声音输出。", "Checking sound output.") }
        let state = p.snapshot
        if state.devices.isEmpty {
            return state.configured ? t("已保留你的设置。\n接回显示器后会自动检测。", "Your settings are saved.\nReconnect the display to continue.") :
                t("请连接带声音输出的显示器。\n通过 HDMI 或 DisplayPort 接入即可。", "Connect a display with audio output\nusing HDMI or DisplayPort.")
        }
        if native {
            return t("macOS 可以直接调节这台显示器的音量。\n在声音设置中选中它即可。", "macOS already supports volume keys.\nSelect the display in Sound Settings.")
        }
        if choices.isEmpty {
            if let d = state.devices.first, d.fixedVolume, !d.reason.isEmpty {
                if d.reason.contains("48,000") || d.reason.contains("双声道") {
                    return t("请在「音频 MIDI 设置」中选择\n48,000 Hz 双声道输出，再重新检测。", "In Audio MIDI Setup, select 48,000 Hz\nstereo output, then check again.")
                }
                if t.chinese && !d.reason.contains("帧") { return d.reason }
            }
            return t("无法确认这台显示器能否使用音量键。\n请检查连接后重新检测。", "Display volume support is unclear.\nCheck the connection and try again.")
        }
        guard p.device != nil else {
            if !model.note.isEmpty { return model.note }
            return state.configured ?
                t("原显示器未连接。\n请选择要使用的显示器，或接回原设备。", "The saved display is unavailable.\nChoose another display or reconnect it.") :
                t("请选择要使用音量键的显示器。\n每台显示器的设置会单独保存。", "Choose a display for the volume keys.\nEach display has its own settings.")
        }
        guard let route = model.route, route.currentID != 0 else {
            return t("无法确认当前输出，请重新检测。", "Check your current sound output and retry.")
        }
        if model.active {
            let hint: String
            switch p.preset.policy {
            case 0: hint = t("下次接入时由你手动启用。", "Enable manually on reconnect.")
            case 2: hint = t("接入时仅从 Mac 扬声器自动切换。", "Auto-switches only from Mac speakers.")
            default: hint = t("下次接入会自动启用，耳机优先。", "Auto-connect is on. Headphones take priority.")
            }
            let primary = route.muted ? t("已静音。按静音键恢复声音。", "Muted. Press Mute to hear sound.") :
                t("已启用。可用音量键或滚轮调节。", "Use the volume keys or wheel to adjust.")
            return primary + "\n" + hint
        }
        if state.playing && p.changed {
            return t("音频正在使用中。\n请停止播放，再重新检测。", "Audio is in use.\nStop playback and check again.")
        }
        if headphones {
            let output = String(route.currentName.prefix(35))
            return t("正在使用 \(output)。\n切换后显示器会外放，请先调低音量。", "Currently using \(output).\nLower the display volume before switching.")
        }
        if model.changingDisplay {
            return t("声音将切换到所选显示器。\n请先调低新显示器的音量。", "Sound will move to this display.\nLower its volume before switching.")
        }
        let source = route.currentName.count > 24 ? t("当前输出", "your current output") : route.currentName
        return t("声音将从\(source)切到显示器。\n首次使用前，请先调低显示器音量。",
                 "Sound will move from \(source) to the display.\nLower the display volume before switching.")
    }

    var body: some View {
        VStack(spacing: 0) {
            header
            if advanced, let p = model.plan {
                options(p)
            } else {
                main
            }
        }
        .frame(width: 372)
        .background(Color(nsColor: .windowBackgroundColor))
        .fixedSize()
        .alert(t("切换显示器？", "Switch displays?"), isPresented: Binding(
            get: { model.switchRequest != nil }, set: { if !$0 { model.switchRequest = nil } }
        ), presenting: model.switchRequest) { request in
            Button(t("切换", "Switch")) { Task { await model.proceed(confirmed: request) } }
            Button(t("取消", "Cancel"), role: .cancel) { }
        } message: { request in
            Text(t("声音会立即切到 \(request.title)。请先调低显示器音量。",
                   "Sound will move to \(request.title). Lower its volume before switching."))
        }
    }

    private var header: some View {
        ZStack(alignment: .trailing) {
            Text(advanced ? model.chosenName : t("显示器音量", "Display Volume"))
                .font(.system(size: 13, weight: .semibold))
                .lineLimit(1).truncationMode(.middle)
                .padding(.horizontal, 80)
                .frame(maxWidth: .infinity)
                .help(advanced ? model.chosenName : "Display Volume Lab")
            if model.plan?.device != nil {
                let label = advanced ? t("完成", "Done") : t("设置", "Settings")
                Button {
                    model.showAdvanced.toggle()
                    if !model.showAdvanced {
                        model.stopCheck()
                        if model.pendingEdit && model.error == nil { Task { await model.retrySave() } }
                    }
                } label: {
                    Image(systemName: advanced ? "checkmark" : "gearshape")
                        .font(.system(size: advanced ? 16 : 17, weight: advanced ? .semibold : .regular))
                        .foregroundStyle(advanced ? Color.accentColor : .secondary)
                        .frame(width: 34, height: 34).contentShape(.rect)
                }
                .buttonStyle(.plain).padding(.trailing, 9)
                .help(label).accessibilityLabel(label)
                .keyboardShortcut(advanced ? .escape : ",", modifiers: advanced ? [] : .command)
                .disabled(model.busy)
            }
        }.frame(height: 46)
    }

    private var main: some View {
        VStack(spacing: 0) {
            Monitor(connected: !choices.isEmpty || native, active: model.active, headphones: headphones)
                .padding(.top, 2).padding(.bottom, 12)
            if showPicker, let state = snapshot {
                Menu {
                    ForEach(choices, id: \.key) { choice in
                        let name = choice.label(in: state, unnamed: t("未命名显示器", "Unnamed display"))
                        Button { model.edit { $0.selected = choice.key } } label: {
                            if model.plan?.selected == choice.key { Label(name, systemImage: "checkmark") }
                            else { Text(name) }
                        }
                    }
                } label: {
                    HStack(spacing: 8) {
                        Text(title).font(.system(size: 18, weight: .semibold)).lineLimit(1).truncationMode(.middle)
                        Image(systemName: "chevron.up.chevron.down").font(.system(size: 11, weight: .semibold))
                    }
                }
                .menuStyle(.borderlessButton).menuIndicator(.hidden)
                .fixedSize(horizontal: false, vertical: true)
                .padding(.horizontal, 12).frame(height: 33)
                .background(.primary.opacity(0.06), in: .rect(cornerRadius: 9))
                .disabled(model.busy)
                .accessibilityLabel(t("选择显示器", "Choose display")).accessibilityValue(title)
            } else {
                Text(title).font(.system(size: 22, weight: .semibold)).lineLimit(1).truncationMode(.middle)
                    .frame(height: 33).help(title).accessibilityAddTraits(.isHeader)
            }
            Text(status)
                .font(.system(size: 13)).lineSpacing(4).multilineTextAlignment(.center)
                .foregroundStyle(model.error == nil ? Color.secondary : .primary)
                .fixedSize(horizontal: false, vertical: true).frame(minHeight: 42)
                .padding(.top, 5)
            action.padding(.top, 18)
        }.padding(.horizontal, 25).padding(.bottom, 24)
    }

    @ViewBuilder private var action: some View {
        if native || (model.active && model.route?.canRestore == false) {
            Button(t("打开声音设置", "Open Sound Settings")) {
                if let url = URL(string: "x-apple.systempreferences:com.apple.Sound-Settings.extension") {
                    NSWorkspace.shared.open(url)
                }
            }.buttonStyle(ActionStyle(quiet: true))
        } else if model.canContinue || model.busy && model.plan?.device != nil {
            Button(model.action) { Task { await model.proceed() } }
                .buttonStyle(ActionStyle(quiet: headphones || model.active))
                .disabled(model.busy).help(model.action)
        } else if snapshot == nil && model.error == nil {
            ProgressView().controlSize(.small).frame(height: 40)
        } else if model.error != nil || model.plan?.device != nil || !showPicker && snapshot?.devices.isEmpty == false {
            Button(t("重新检测", "Check Again")) { Task { await model.reload() } }
                .buttonStyle(ActionStyle(quiet: true)).disabled(model.busy)
        }
    }

    private func setting<T>(_ field: WritableKeyPath<DisplayPreset, T>) -> Binding<T> {
        Binding(get: { (model.plan?.preset ?? DisplayPreset())[keyPath: field] },
                set: { value in model.edit { $0.preset[keyPath: field] = value } })
    }

    private func options(_ p: SetupPlan) -> some View {
        VStack(alignment: .leading, spacing: 13) {
            HStack {
                Text(t("接入时", "On connect"))
                Spacer()
                Picker(t("接入时", "On connect"), selection: setting(\.policy)) {
                    Text(t("手动启用", "Manual")).tag(0)
                    Text(t("自动启用", "Automatic")).tag(1)
                    Text(t("仅从 Mac 扬声器切换", "From Mac speakers only")).tag(2)
                }.labelsHidden().fixedSize()
            }
            if p.preset.policy == 1 {
                Label(t("使用耳机时保持原输出。", "Headphones keep priority."), systemImage: "headphones")
                    .font(.callout).foregroundStyle(.secondary)
            }
            Divider()
            HStack {
                VStack(alignment: .leading, spacing: 4) {
                    Text(t("超低延迟", "Ultra-low latency"))
                    Text(t("保持输出就绪，待机会更耗电。", "Keeps audio ready. Uses more power at idle."))
                        .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                }
                Spacer(minLength: 6)
                Toggle(t("超低延迟", "Ultra-low latency"), isOn: setting(\.ultra)).labelsHidden().tint(.blue)
            }
            Divider()
            VStack(spacing: 4) {
                HStack {
                    Text(t("音量上限", "Volume limit"))
                    Spacer()
                    Text("\(p.preset.cap)%").monospacedDigit().foregroundStyle(.secondary)
                }
                Slider(value: Binding(get: { Double(model.plan?.preset.cap ?? 100) },
                                      set: { value in model.edit { $0.preset.cap = Int(value.rounded()) } }),
                       in: 1...100)
                    .accessibilityLabel(t("音量上限", "Volume limit")).accessibilityValue("\(p.preset.cap)%")
            }
            if model.active, let route = model.route {
                Divider()
                HStack {
                    if model.checking {
                        Text(t("请按音量减小键或静音键", "Press Volume Down or Mute")).font(.callout)
                    } else if model.verified {
                        Label(t("检测到音量变化", "Volume changed"), systemImage: "checkmark.circle.fill")
                    } else if route.muted {
                        Label(t("已静音", "Muted"), systemImage: "speaker.slash.fill")
                    } else if let value = route.volume {
                        Label("\(Int((value * 100).rounded()))%", systemImage: "speaker.wave.2.fill").monospacedDigit()
                    }
                    Spacer()
                    Button(model.checking ? t("停止检查", "Stop") : t("检查音量键", "Check Volume Keys")) {
                        if model.checking { model.stopCheck() } else { model.checkKeys() }
                    }
                }
            } else if let device = p.device, device.remembered {
                let level = device.muted ? t("已静音", "Muted") : "\(Int((device.volume * 100).rounded()))%"
                Text(t("上次音量  \(level)", "Last volume  \(level)")).foregroundStyle(.secondary)
            }
            statusLine(p)
        }.toggleStyle(.switch).controlSize(.regular)
            .padding(.horizontal, 25).padding(.top, 8).padding(.bottom, 19).disabled(model.busy)
    }
    private func statusLine(_ p: SetupPlan) -> some View {
        HStack {
            Group {
                if let error = model.error {
                    Text(error)
                } else if p.changesTarget {
                    Text(t("启用此显示器时保存设置。", "Settings save when you enable this display."))
                } else if p.edited {
                    Text(p.snapshot.playing ? t("修改待保存。停止播放后会重试。", "Pending. Will retry after playback stops.") :
                         t("正在保存…", "Saving…"))
                } else if !model.note.isEmpty {
                    Text(model.note)
                } else {
                    Text(t("更改会自动保存。", "Changes save automatically."))
                }
            }.font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            if model.error != nil && model.pendingEdit {
                Spacer()
                Button(t("重试", "Retry")) { Task { await model.retrySave() } }
            }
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
        Window("Display Volume Lab", id: "settings") {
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
        .windowStyle(.hiddenTitleBar)
        .windowResizability(.contentSize)
        .commands {
            CommandGroup(replacing: .newItem) {
                Button(model.text("重新检测", "Check Again")) { Task { await model.reload() } }
                    .disabled(model.busy).keyboardShortcut("r")
                Button(model.text("保存设置", "Save Settings")) { Task { await model.saveOnly() } }
                    .disabled(!model.canSaveOnly).keyboardShortcut("s")
            }
            MaintenanceCommands()
        }
    }
}
#endif
