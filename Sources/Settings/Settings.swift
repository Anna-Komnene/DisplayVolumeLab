// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// The window never opens an audio stream. Routing requires a button press.
import AppKit
import SwiftUI
import CoreAudio
import Foundation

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
    func activate(key: String, challenge: String, relayID: UInt32) async throws
    func restore() async throws
}

private struct SystemIO: SetupIO {
    func list() async throws -> Snapshot { try await Control.list() }
    func save(_ key: String, _ preset: DisplayPreset) async throws {
        _ = try await Control.run(preset.arguments(for: key))
    }
    func wake() async { _ = try? await Control.run(["wake"]) }
    func current() async -> OutputRoute { await Task.detached { OutputRoute.read() }.value }
    func activate(key: String, challenge: String, relayID: UInt32) async throws {
        try await Task.detached(priority: .userInitiated) {
            try OutputRoute.activate(key: key, challenge: challenge, relayID: relayID)
        }.value
    }
    func restore() async throws {
        try await Task.detached(priority: .userInitiated) { try OutputRoute.restore() }.value
    }
}

// The UI follows changes to the device list and output route while its window
// is open. The optional key check has a short, cancellable observation window.
@MainActor
final class SetupModel: ObservableObject {
    private let io: any SetupIO
    init(io: (any SetupIO)? = nil) { self.io = io ?? SystemIO() }
    struct SwitchRequest: Equatable {
        let source: String?
        let key: String
        let title: String
        let preset: DisplayPreset
    }
    @Published var switchRequest: SwitchRequest?
    @Published var askRestore = false
    @Published var showAdvanced = false
    @Published var plan: SetupPlan?
    @Published var route: OutputRoute?
    @Published var busy = false
    @Published var error: String?
    @Published var note = ""
    @Published var verified = false
    @Published var checking = false
    private var observed = false
    private var reloadRequested = false
    private var debounce: Task<Void, Never>?
    private var keyTask: Task<Void, Never>?
    private var generation = 0

    var active: Bool { route?.isActive == true && plan?.ready == true && plan?.changed == false }
    var changingDisplay: Bool { route?.isActive == true && plan?.changesTarget == true }
    var canSaveOnly: Bool { !busy && !changingDisplay && plan?.canSave == true }
    var action: String {
        if changingDisplay { return "更换显示器…" }
        if plan?.snapshot.configured == false { return "启用显示器音量" }
        if plan?.changed == true {
            if route?.isActive == true { return "保存设置" }
            return "保存并切换输出"
        }
        if active { return "完成" }
        if plan?.snapshot.saved != nil && plan?.snapshot.driverReady == false { return "重新检测" }
        return "切换到显示器"
    }
    var canContinue: Bool {
        guard !busy, let p = plan, p.device != nil else { return false }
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
        busy = false
        if reloadRequested {
            reloadRequested = false
            scheduleReload()
        }
    }
    private func readRoute() async -> OutputRoute {
        await io.current()
    }
    func reload(automatic: Bool = false) async {
        if busy { reloadRequested = true; return }
        busy = true
        defer { finish() }
        if !automatic || plan == nil { error = nil; note = "" }
        do {
            let state = try await io.list()
            let newRoute = await readRoute()
            if state.saved?.key != plan?.snapshot.saved?.key || !sameOutput(newRoute) {
                stopCheck()
                verified = false
                if !newRoute.isActive { note = "" }
            }
            let next = SetupPlan(state, keeping: plan)
            if plan?.changed == true && next.device == nil && !state.eligible.isEmpty {
                note = "设备或预设已变化，请重新选择显示器。"
            }
            plan = next
            route = newRoute
            if let p = plan, p.snapshot.playing && p.changed { note = "" }
        } catch {
            stopCheck()
            plan = nil
            route = nil
            self.error = error.localizedDescription
        }
    }
    func edit(_ body: (inout SetupPlan) -> Void) {
        guard !busy, var next = plan else { return }
        body(&next)
        plan = next
        stopCheck()
        verified = false
        error = nil
        note = ""
    }
    private func sameOutput(_ current: OutputRoute) -> Bool {
        route?.currentID == current.currentID && route?.isActive == current.isActive &&
            route?.currentName == current.currentName
    }

    // Cmd-S only calls this entry point. On an active virtual output, selecting
    // another physical display would redirect audio even without a HAL write.
    func saveOnly() async {
        guard canSaveOnly else { return }
        await proceed(switchNow: false)
    }

    func proceed(switchNow: Bool = true, confirmed: SwitchRequest? = nil) async {
        guard canContinue, let p = plan, let d = p.device, switchNow || canSaveOnly else { return }
        let request = SwitchRequest(source: p.snapshot.saved?.key, key: d.key,
                                    title: d.label(in: p.snapshot), preset: p.preset)
        if let confirmed {
            guard changingDisplay && confirmed == request else {
                error = "显示器或设置已变化，请重新确认。"
                return
            }
        } else if changingDisplay {
            switchRequest = request
            return
        }
        if active { NSApp.terminate(nil); return }
        if !p.changed && !p.snapshot.driverReady {
            busy = true
            await io.wake()
            try? await Task.sleep(for: .milliseconds(400))
            busy = false
            await reload()
            return
        }
        stopCheck()
        busy = true
        error = nil
        note = ""
        defer { finish() }
        var written = false
        do {
            let latest = try await io.list()
            guard p.changed ? p.mayApply(to: latest) : p.saved(in: latest) else {
                plan = SetupPlan(latest, keeping: p)
                throw SettingsError(latest.playing && p.changed
                    ? "请先停止播放，再点刷新。部分应用暂停后仍会占用音频。"
                    : "设备或设置已经变化，请重新确认。")
            }
            if p.changed {
                // The active output may have changed while the picker was open.
                guard sameOutput(await readRoute()) else {
                    throw SettingsError("系统输出已变化，请确认后再保存。")
                }
                try await io.save(d.key, p.preset)
                written = true
            }
            // A save can briefly restart the relay. Verify the current preset
            // before resolving the target in this process or reporting success.
            var fresh = try await io.list()
            for _ in 0..<8 {
                if p.saved(in: fresh) && (!switchNow || fresh.driverReady && fresh.canResolveTarget) { break }
                try await Task.sleep(for: .milliseconds(250))
                fresh = try await io.list()
            }
            plan = SetupPlan(fresh)
            guard p.saved(in: fresh) else {
                throw SettingsError("无法确认显示器预设。请检查连接并刷新。")
            }
            if !switchNow {
                let current = await readRoute()
                note = sameOutput(current) ? "已保存，当前系统输出保持不变。" : "已保存。系统输出已变化，请检查。"
                route = current
                return
            }
            guard fresh.driverReady, fresh.canResolveTarget else {
                throw SettingsError("驱动或显示器尚未就绪。请检查连接，首次安装后可重启 Mac 再试。")
            }
            let beforeSwitch = await readRoute()
            guard sameOutput(beforeSwitch) else {
                throw SettingsError("系统输出已变化，请确认后再切换。")
            }
            if !beforeSwitch.isActive {
                try await io.activate(key: d.key, challenge: fresh.challenge, relayID: fresh.relayID)
            }
            route = await readRoute()
            guard route?.isActive == true else { throw SettingsError("请刷新并核对系统输出。") }
            verified = false
            note = "输出已就绪。关闭窗口后仍可使用。"
        } catch {
            route = await readRoute()
            self.error = (written ? "设置已保存。" : "") + error.localizedDescription
        }
    }
    func restore() async {
        guard !busy, route?.canRestore == true else { return }
        stopCheck()
        busy = true
        error = nil
        note = ""
        defer { finish() }
        do {
            try await io.restore()
            verified = false
            note = "已切回原输出，显示器设置已保留。"
        } catch { self.error = error.localizedDescription }
        route = await readRoute()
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
            let start = await readRoute()
            guard !Task.isCancelled else { return }
            guard start.isActive, let baseline = start.volume else {
                error = "暂时无法读取软件音量。请刷新后再试。"
                return
            }
            route = start
            for _ in 0..<100 {
                try? await Task.sleep(for: .milliseconds(150))
                if Task.isCancelled { return }
                let next = await readRoute()
                guard !Task.isCancelled else { return }
                route = next
                guard next.isActive else { return }
                if let volume = next.volume, abs(volume - baseline) > 0.001 || next.muted != start.muted {
                    verified = true
                    return
                }
            }
            note = "未检测到变化。请确认系统输出，再试一次。"
        }
    }
}

struct Panel<Content: View>: View {
    var compact = false
    @ViewBuilder let content: () -> Content
    var body: some View {
        VStack(alignment: .leading, spacing: compact ? 7 : 10, content: content)
            .padding(.horizontal, 15)
            .padding(.vertical, compact ? 11 : 15)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(Color(nsColor: .controlBackgroundColor).opacity(0.83), in: .rect(cornerRadius: 15))
            .overlay(RoundedRectangle(cornerRadius: 15).stroke(.primary.opacity(0.09)))
    }
}

struct SetupView: View {
    @ObservedObject var model: SetupModel
    private var first: Bool { model.plan?.snapshot.configured == false }
    private var pending: Bool { model.plan == nil && model.error == nil }
    private var header: String {
        if model.changingDisplay { return "更换输出显示器" }
        if model.active { return "显示器音量已启用" }
        if first { return "用音量键控制显示器" }
        if model.plan?.snapshot.saved == nil && model.plan?.snapshot.configured == true { return "等待显示器连接" }
        return "显示器音量"
    }
    var body: some View {
        VStack(alignment: .leading, spacing: 13) {
            HStack(spacing: 12) {
                #if SETUP_PREVIEW
                if let icon = NSImage(contentsOfFile: CommandLine.arguments[1]) {
                    Image(nsImage: icon).resizable().frame(width: 52, height: 52)
                }
                #else
                Image(nsImage: NSApp.applicationIconImage).resizable().frame(width: 52, height: 52)
                #endif
                VStack(alignment: .leading, spacing: 4) {
                    Text(header).font(.system(size: 21, weight: .semibold))
                    Text(model.route.map { "当前系统输出  ·  " + $0.currentName } ?? "检查设备与音频服务")
                        .font(.callout).foregroundStyle(.secondary).lineLimit(1).truncationMode(.middle)
                }
                Spacer()
                if model.busy { ProgressView().controlSize(.small) }
                Button { Task { await model.reload() } } label: {
                    Image(systemName: "arrow.clockwise").frame(width: 18, height: 18)
                }
                .buttonStyle(.bordered).controlSize(.large).disabled(model.busy)
                .keyboardShortcut("r").help("刷新设备与音频状态 (⌘R)").accessibilityLabel("刷新")
            }
            if let plan = model.plan {
                ViewThatFits(in: .vertical) {
                    content(plan).fixedSize(horizontal: false, vertical: true)
                    ScrollView { content(plan).padding(.trailing, 10) }.frame(height: 444)
                }.frame(maxHeight: 458)
            } else if pending {
                Panel { HStack { ProgressView().controlSize(.small); Text("正在查找显示器…") } }
            } else {
                Panel {
                    Label("音频服务未就绪", systemImage: "exclamationmark.triangle.fill")
                        .font(.headline).foregroundStyle(.orange)
                    Text("请确认已安装同一版本的设置应用、驱动和转发服务。首次安装后，保存工作并重启 Mac，再点右上角刷新。")
                        .fixedSize(horizontal: false, vertical: true)
                }
            }
            if let error = model.error {
                Text(error).foregroundStyle(.red).textSelection(.enabled).fixedSize(horizontal: false, vertical: true)
            } else if !model.note.isEmpty {
                Text(model.note).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            }
            divider
            HStack(spacing: 10) {
                Button("系统声音设置") {
                    if let url = URL(string: "x-apple.systempreferences:com.apple.Sound-Settings.extension") {
                        NSWorkspace.shared.open(url)
                    }
                }.buttonStyle(.link)
                Spacer()
                if model.canSaveOnly && model.route?.isActive == false {
                    Button("仅保存") { Task { await model.saveOnly() } }
                        .disabled(model.busy).help("保留当前输出，只保存以后的接入方式")
                }
                if model.route?.canRestore == true {
                    Button("恢复原输出") { model.askRestore = true }.disabled(model.busy)
                }
                if model.plan == nil {
                    Button("重新检测") { Task { await model.reload() } }.disabled(model.busy)
                        .keyboardShortcut(.defaultAction)
                } else if model.plan?.snapshot.eligible.isEmpty == true {
                    Button("打开音频 MIDI 设置") { openMIDI() }
                } else {
                    Button(model.action) {
                        Task {
                            if model.canSaveOnly && model.route?.isActive == true { await model.saveOnly() }
                            else { await model.proceed() }
                        }
                    }
                        .buttonStyle(.borderedProminent).disabled(!model.canContinue)
                        .keyboardShortcut(.defaultAction)
                }
            }
            .controlSize(.large)
        }
        .padding(21).frame(width: 580, alignment: .topLeading)
        .background(Color(nsColor: .windowBackgroundColor))
        .fixedSize(horizontal: false, vertical: true)
        .alert("切回“" + (model.route?.restoreName ?? "原输出") + "”？", isPresented: $model.askRestore) {
            Button("取消", role: .cancel) {}
            Button("切回原输出") { Task { await model.restore() } }
        } message: {
            Text("请先暂停播放，确认原设备音量合适。若不希望下次接入时自动切换，请先将接管策略设为「手动」并保存。")
        }
        .alert("更换正在使用的显示器？", isPresented: Binding(
            get: { model.switchRequest != nil },
            set: { if !$0 { model.switchRequest = nil } }
        ), presenting: model.switchRequest) { request in
            Button("取消", role: .cancel) {}
            Button("保存并更换") { Task { await model.proceed(confirmed: request) } }
        } message: { request in
            Text("接下来的声音将从“\(request.title)”播放。请暂停播放并调低这台显示器的硬件音量。")
        }
    }
    private func content(_ plan: SetupPlan) -> some View {
        VStack(alignment: .leading, spacing: 12) {
            settings(plan).disabled(model.busy)
            if model.active, let route = model.route { check(route) }
            else { guidance(plan).font(.callout) }
        }
    }
    private var divider: some View { Divider().opacity(0.78) }
    private func openMIDI() {
        if let url = NSWorkspace.shared.urlForApplication(withBundleIdentifier: "com.apple.audio.AudioMIDISetup") {
            NSWorkspace.shared.open(url)
        } else { model.error = "请从「应用程序 → 实用工具」打开音频 MIDI 设置。" }
    }
    private func setting<T>(_ path: WritableKeyPath<DisplayPreset, T>) -> Binding<T> {
        Binding(get: { (model.plan?.preset ?? DisplayPreset())[keyPath: path] },
                set: { value in model.edit { $0.preset[keyPath: path] = value } })
    }

    private func section(_ text: String, _ icon: String) -> some View {
        HStack(spacing: 8) {
            Image(systemName: icon).foregroundStyle(Color.accentColor)
                .frame(width: 17).accessibilityHidden(true)
            Text(text).font(.headline)
        }
    }

    @ViewBuilder private func settings(_ plan: SetupPlan) -> some View {
        let snap = plan.snapshot
        Panel(compact: model.showAdvanced) {
            HStack {
                section("目标显示器", "display")
                Spacer()
                if plan.device != nil {
                    Label("48 kHz · 双声道", systemImage: "checkmark.circle.fill")
                        .foregroundStyle(.green).font(.callout)
                }
            }
            if snap.devices.isEmpty {
                Text("未检测到 HDMI 或 DisplayPort 音频输出。请接好线缆，并确认显示器支持播放声音。")
                    .fixedSize(horizontal: false, vertical: true)
            } else {
                Picker("选择显示器", selection: Binding(get: { model.plan?.selected ?? "" },
                    set: { key in model.edit { $0.selected = key } })) {
                    Text(snap.eligible.isEmpty ? "没有兼容的输出" : "请选择一台显示器").tag("")
                    ForEach(snap.devices) { d in
                        let selectable = snap.eligible.contains(d)
                        Text(d.label(in: snap) + (selectable ? "" : "（不可用）"))
                            .tag(selectable ? d.key : "disabled-\(d.id)").disabled(!selectable)
                    }
                }.labelsHidden().controlSize(.large).frame(maxWidth: .infinity, alignment: .leading)
                    .help(plan.device?.label(in: snap) ?? "选择显示器")
                    .accessibilityLabel("显示器音频输出").disabled(snap.eligible.isEmpty)
                if let issue = snap.devices.first(where: { !snap.eligible.contains($0) }) {
                    let reason = issue.reason.isEmpty ? "无法确认设备身份，请重新连接后刷新。" : issue.reason
                    Text(issue.label(in: snap) + " · " + reason)
                        .font(.callout).foregroundStyle(.secondary).lineLimit(3)
                }
            }
            if let device = plan.device {
                HStack(spacing: 6) {
                    Image(systemName: device.remembered ? (device.muted ? "speaker.slash" : "speaker.wave.2") : "bookmark")
                        .accessibilityHidden(true)
                    if device.remembered {
                        Text("记忆音量 \(Int((device.volume * 100).rounded()))%  ·  \(device.muted ? "已静音" : "未静音")")
                            .monospacedDigit()
                    } else {
                        Text("首次保存后会单独记住这台显示器的音量和静音状态。")
                    }
                }.font(.callout).foregroundStyle(.secondary)
                divider
                HStack(spacing: 12) {
                    section("音量上限", "speaker.wave.2")
                    Slider(value: Binding(get: { Double(model.plan?.preset.cap ?? 100) },
                        set: { value in model.edit { $0.preset.cap = Int(value.rounded()) } }), in: 1...100)
                        .accessibilityLabel("软件音量上限")
                        .accessibilityValue("\(plan.preset.cap)%")
                    Text("\(plan.preset.cap)%").monospacedDigit().fontWeight(.medium)
                        .frame(width: 44, alignment: .trailing)
                    Stepper("微调音量上限", value: setting(\.cap), in: 1...100)
                        .labelsHidden().accessibilityValue("\(plan.preset.cap)%")
                }.help("只限制这台 Mac 发往目标显示器的软件音量。可用右侧按钮按 1% 微调。")
            }
        }
        if plan.device != nil {
            Panel(compact: model.showAdvanced) {
                HStack(spacing: 14) {
                    section("接管策略", "arrow.triangle.swap")
                    Picker("接管策略", selection: setting(\.policy)) {
                        Text("手动").tag(0)
                        Text("接入即切").tag(1)
                        Text("仅内置扬声器").tag(2)
                    }.pickerStyle(.segmented).labelsHidden().accessibilityLabel("接管策略")
                }
                HStack(spacing: 12) {
                    section("耳机保护", "headphones")
                    Text(policyHint(plan.preset)).font(.callout)
                        .foregroundStyle(plan.preset.policy == 1 && !plan.preset.protect ? Color.orange : Color.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                    Spacer(minLength: 0)
                    Toggle("耳机保护", isOn: setting(\.protect)).toggleStyle(.switch).labelsHidden()
                        .accessibilityHint("接入即切时保留耳机等外接音频输出。")
                }
                divider
                DisclosureGroup(isExpanded: $model.showAdvanced) {
                    audioModes(plan).padding(.top, 6)
                } label: {
                    HStack {
                        Text("高级设置").font(.headline)
                        Spacer()
                        let startup = plan.preset.ultra ? "超低延迟" : "智能保活"
                        let buffer = plan.preset.mode == 0 ? "系统默认缓冲" : "\(plan.preset.mode) 帧缓冲"
                        Text("\(startup) · \(buffer)")
                            .foregroundStyle(.secondary).font(.callout)
                    }
                }
            }
        }
    }
    private func policyHint(_ preset: DisplayPreset) -> String {
        switch preset.policy {
        case 0: return "不会自动切换。耳机保护仅用于「接入即切」。"
        case 2: return "只有正使用 Mac 内置扬声器时才会自动切换。"
        default: return preset.protect ? "接屏时保留耳机、USB 和蓝牙等外接输出。" :
            "即使正在用耳机，接屏时也可能转为外放。"
        }
    }
    private func audioModes(_ plan: SetupPlan) -> some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(spacing: 14) {
                Text("启动方式").fontWeight(.medium)
                Picker("启动方式", selection: setting(\.ultra)) {
                    Text("智能保活").tag(false)
                    Text("超低延迟").tag(true)
                }.pickerStyle(.segmented).labelsHidden().accessibilityLabel("启动方式")
            }
            Text(plan.preset.ultra
                ? "本屏虚拟输出为系统默认时，音频链路持续就绪，会增加耗电。"
                : "停止播放后最多保活 15 秒，减少再次播放时的等待。")
                .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            HStack(spacing: 14) {
                Text("音频缓冲").fontWeight(.medium)
                Picker("音频缓冲", selection: setting(\.mode)) {
                    Text("系统默认").tag(0)
                    Text("均衡 · 256 帧").tag(256)
                    Text("低延迟 · 128 帧").tag(128)
                }.pickerStyle(.segmented).labelsHidden().accessibilityLabel("音频缓冲")
            }
            Group {
                switch plan.preset.mode {
                case 128: Text("出现欠载会尝试退回 256 帧。可能影响共用设备的其他应用。")
                case 256: Text("适合遇到卡顿或爆音时使用。可能影响共用设备的其他应用。")
                default: Text("初次使用建议保留系统默认。需要降低延迟时可选 128 帧。")
                }
            }.font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
        }
    }
    @ViewBuilder private func guidance(_ p: SetupPlan) -> some View {
        let snap = p.snapshot
        if snap.eligible.isEmpty {
            Label("在「音频 MIDI 设置」中检查输出格式，需支持 48,000 Hz 双声道。更改后请刷新。",
                  systemImage: "info.circle").foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
        } else if snap.playing && p.changed {
            Label("请先停止播放再刷新。若应用暂停后仍占用音频，请退出该应用再保存。",
                  systemImage: "pause.circle").foregroundStyle(.orange).fixedSize(horizontal: false, vertical: true)
        } else if p.device == nil {
            Label(first ? "请选择要用音量键控制的显示器。" : "请接回已保存的显示器，或手动选择新的输出。",
                  systemImage: "info.circle").foregroundStyle(.secondary)
        } else if !snap.driverReady && snap.saved != nil && !p.changed {
            Label("设置已保存，正在等待驱动。可重新检测，首次安装后可能需要重启 Mac。",
                  systemImage: "clock").foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
        } else if model.changingDisplay {
            Label("确认更换后，声音会转到所选显示器。请先调低新显示器的硬件音量。",
                  systemImage: "speaker.wave.2").foregroundStyle(.orange).fixedSize(horizontal: false, vertical: true)
        } else if model.route?.isActive == true {
            Label("保存后继续使用显示器音量。", systemImage: "checkmark.circle").foregroundStyle(.secondary)
        } else {
            Label("启用前请调低显示器音量。启用后，系统声音和跟随它的提示音都会切到显示器。",
                  systemImage: "speaker.wave.2").foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
        }
    }
    private func check(_ r: OutputRoute) -> some View {
        Panel(compact: model.showAdvanced) {
            HStack {
                Label(model.verified ? "检测到音量变化" : "系统音量", systemImage: model.verified
                      ? "checkmark.circle.fill" : (r.muted ? "speaker.slash.fill" : "speaker.wave.2.fill"))
                    .font(.headline).foregroundStyle(model.verified ? Color.green : Color.primary)
                if let level = r.volume {
                    ProgressView(value: Double(r.muted ? 0 : min(1, max(0, level))))
                        .accessibilityLabel("软件音量")
                } else { Spacer() }
                if r.muted { Text("已静音") }
                else if let v = r.volume { Text("\(Int((v * 100).rounded()))%").monospacedDigit() }
                Button(model.checking ? "停止检查" : "检查音量键") {
                    if model.checking { model.stopCheck() } else { model.checkKeys() }
                }.disabled(model.busy)
            }
            Text(model.checking ? "请在 15 秒内按一下音量减小键或静音键。检查不会播放声音。" :
                    (model.verified ? "系统已响应。实际出声请用常用的播放器确认。" :
                        model.plan?.snapshot.status ?? ""))
                .font(.callout).foregroundStyle(.secondary).lineLimit(2)
        }
    }
}

#if !SETUP_PREVIEW
final class WindowDelegate: NSObject, NSApplicationDelegate {
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }
}
@main
struct DisplayVolumeApp: App {
    @NSApplicationDelegateAdaptor(WindowDelegate.self) var delegate
    @StateObject private var model = SetupModel()
    var body: some Scene {
        Window("Display Volume Lab", id: "settings") {
            SetupView(model: model)
                .onAppear { model.start() }
                .onDisappear { model.stopCheck() }
                .onReceive(NotificationCenter.default.publisher(for: NSApplication.didBecomeActiveNotification)) { _ in
                    if model.plan != nil { model.scheduleReload() }
                }
        }
        .windowResizability(.contentSize)
        .commands {
            CommandGroup(replacing: .newItem) {
                Button("保存设置") { Task { await model.saveOnly() } }
                    .disabled(!model.canSaveOnly)
                    .keyboardShortcut("s")
            }
        }
    }
}
#endif
