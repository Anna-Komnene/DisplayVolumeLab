// SPDX-License-Identifier: LicenseRef-MITNC-1.1
import AppKit
import SwiftUI

private struct Panel<Content: View>: View {
    @Environment(\.colorSchemeContrast) private var contrast
    @ViewBuilder var content: Content

    var body: some View {
        VStack(spacing: 0) {
            Group(subviews: content) { rows in
                ForEach(rows) { row in
                    if row.id != rows.first?.id { Divider().padding(.leading, 50) }
                    row
                }
            }
        }
        .padding(.vertical, 2)
        .background(.primary.opacity(0.032), in: .rect(cornerRadius: 13))
        .overlay {
            RoundedRectangle(cornerRadius: 13)
                .strokeBorder(.primary.opacity(contrast == .increased ? 0.55 : 0.1))
                .allowsHitTesting(false)
        }
    }
}

private struct Row<Control: View>: View {
    let glyph: String
    let title: String
    let detail: String?
    let control: Control
    init(_ glyph: String, _ title: String, detail: String? = nil, @ViewBuilder control: () -> Control) {
        self.glyph = glyph
        self.title = title
        self.detail = detail
        self.control = control()
    }

    var body: some View {
        HStack(spacing: 11) {
            Image(systemName: glyph).font(.system(size: 18)).frame(width: 25).accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 3) {
                Text(title).lineLimit(2).truncationMode(.middle).help(title)
                if let detail {
                    Text(detail)
                        .font(.callout)
                        .foregroundStyle(.primary.opacity(0.8))
                        .fixedSize(horizontal: false, vertical: true)
                }
            }
            Spacer(minLength: 4)
            control.layoutPriority(1)
        }
        .frame(minHeight: 39).padding(.vertical, detail == nil ? 4 : 9).padding(.horizontal, 14)
        .contentShape(.rect)
        .accessibilityElement(children: .contain)
    }
}

private struct Status: View {
    let text: String
    let symbol: String
    let color: Color
    init(_ text: String, _ symbol: String, _ color: Color = .primary) {
        self.text = text
        self.symbol = symbol
        self.color = color
    }

    var body: some View {
        Label {
            Text(text).foregroundStyle(.primary)
        } icon: {
            Image(systemName: symbol).foregroundStyle(color)
        }.labelStyle(.titleAndIcon)
    }
}

private struct CheckAgain: View {
    @ObservedObject var model: SetupModel
    var device = ""
    var body: some View {
        let label = model.text("重新检测", "Check Again")
        Button(label) { Task { await model.reload() } }
            .accessibilityLabel(device.isEmpty ? label : "\(label) \(device)")
            .disabled(model.busy)
    }
}

private struct SoundSettings: View {
    let t: AppText
    var body: some View {
        Button(t("打开声音设置…", "Open Sound Settings…")) {
            if let url = URL(string: "x-apple.systempreferences:com.apple.Sound-Settings.extension") {
                NSWorkspace.shared.open(url)
            }
        }
    }
}

private struct ReadFailure: View {
    @ObservedObject var model: SetupModel
    var body: some View {
        HStack(spacing: 14) {
            if model.error == nil && model.route == nil {
                ProgressView().controlSize(.small)
                Text(model.text("正在检测显示器…", "Checking displays…"))
            } else {
                Status(model.error ?? model.text("无法确认当前输出", "Can’t identify the output"),
                       "exclamationmark.triangle.fill", .orange)
                    .fixedSize(horizontal: false, vertical: true)
                Spacer()
                CheckAgain(model: model)
            }
        }.padding(14).frame(minHeight: 52)
    }
}

struct SetupView: View {
    @ObservedObject var model: SetupModel
    @Environment(\.openSettings) private var openSettings
    private var t: AppText { model.text }
    private var label: String { t("系统音量调节", "System volume control") }
    private var current: some View {
        Status(t("当前输出", "Current output"), "speaker.wave.2.fill", .accentColor)
    }
    private var native: some View {
        Status(t("macOS 已支持", "Built into macOS"), "checkmark.circle")
    }

    var body: some View {
        ViewThatFits(in: .vertical) {
            content.fixedSize(horizontal: false, vertical: true)
            ScrollView { content }
                .frame(height: 480)
        }
        .frame(minWidth: 398, idealWidth: 398, maxWidth: .infinity, maxHeight: 480)
        .fixedSize(horizontal: false, vertical: true)
        .background(ConfirmationSheet(model: model))
    }

    private var content: some View {
        VStack(alignment: .leading, spacing: 12) {
            Panel {
                if let p = model.plan, let route = model.route, route.currentUID != nil {
                    devices(p, route)
                } else {
                    ReadFailure(model: model)
                }
            }
            if model.route?.currentUID != nil {
                if let error = model.error {
                    Feedback(model: model, message: error, retrySave: model.pendingEdit)
                } else if let warning = model.saveWarning {
                    Feedback(model: model, message: warning)
                } else if model.pendingEdit && model.plan?.snapshot.playing == true {
                    Status(t("待保存，暂停播放后会重试。", "Pending. Saving will resume when audio stops."), "clock")
                } else if model.committing {
                    ProgressView(t("正在应用…", "Applying…")).controlSize(.small)
                }
            }
        }
        .controlSize(.regular)
        .padding(.horizontal, 16).padding(.top, 11).padding(.bottom, 16)
        .disabled(model.busy || model.switchRequest != nil)
    }

    @ViewBuilder private func devices(_ plan: SetupPlan, _ route: OutputRoute) -> some View {
        let state = plan.snapshot
        let output = model.outputDisplay
        let previous = state.uniqueDisplay(key: route.restoreDisplayKey)
        if route.isActive && output == nil {
            Row("speaker.slash", t("无法确认当前输出", "Can’t identify the output")) {
                CheckAgain(model: model)
            }
            openSound
        } else {
            if route.isActive && model.canRestore && model.volumeControl != .on {
                let name = previous.map { title($0, state) } ?? route.restoreName
                Row(previous == nil ? outputSymbol(name) : "display", name) {
                    Button(t("切回", "Switch Back")) { Task { await model.restore(from: route) } }
                        .accessibilityLabel(t("切回 \(name)", "Switch back to \(name)"))
                }
            } else if output == nil && !state.devices.isEmpty {
                Row(outputSymbol(route.currentName), route.currentName) { current }
            }
            if let d = output {
                let name = title(d, state)
                displayRow(d, state) {
                    if model.outputWarning != nil {
                        Status(t("无法播放", "Can’t play audio"), "exclamationmark.triangle.fill", .orange)
                    } else if route.isActive && route.muted {
                        Status(t("已静音", "Muted"), "speaker.slash.fill", .accentColor)
                    } else {
                        current
                    }
                }
                if let control = model.volumeControl, model.outputWarning == nil || control == .on {
                    Row("slider.horizontal.3", label) {
                        switch control {
                        case .on, .off:
                            if control == .off && blocked(d, plan) {
                                playback(name)
                            } else {
                                Toggle(label, isOn: Binding(get: { model.volumeControl == .on }, set: { on in
                                    // Reflect the verified route, never an optimistic local flag.
                                    guard on != (control == .on) else { return }
                                    Task {
                                        if on { await model.connect(d, from: route) }
                                        else { await model.restore(from: route) }
                                    }
                                })).toggleStyle(.switch).labelsHidden()
                                    .accessibilityLabel("\(name) · \(label)")
                            }
                        case .enabled:
                            Status(t("已启用", "Enabled"), "checkmark.circle.fill", .green)
                        case .native: native
                        case .unknown, .unavailable: unavailable(d, state)
                        }
                    }
                }
            }
            if state.devices.isEmpty {
                Row("display", t("未连接显示器", "No display connected")) { CheckAgain(model: model) }
            }
            // Index is only the identity of a row within this snapshot.
            // The button captures and rechecks the device key, never the index.
            let ordered = state.displayOrder
            ForEach(ordered.indices, id: \.self) { index in
                let d = ordered[index]
                if d != output && !(model.canRestore && d == previous) {
                    displayRow(d, state) {
                        if d.supportsSystemVolume { native }
                        else if !state.eligible.contains(d) { unavailable(d, state) }
                        else if blocked(d, plan) { playback(title(d, state)) }
                        else { connect(d, state, route) }
                    }
                }
            }
            if route.isActive && !model.canRestore {
                openSound
            } else if model.outputWarning != nil {
                HStack { Spacer(); CheckAgain(model: model) }
                    .padding(.vertical, 9).padding(.horizontal, 14)
            }
        }
    }

    // Cosmetic only. USB devices and unknown transports may be protected
    // too. Never assume a protected output is a pair of headphones.
    private func outputSymbol(_ name: String) -> String {
        if name.localizedCaseInsensitiveContains("AirPods Pro") { return "airpodspro" }
        if name.localizedCaseInsensitiveContains("headphones") || name.contains("耳机") { return "headphones" }
        return "speaker.wave.2"
    }

    private var openSound: some View {
        HStack { Spacer(); SoundSettings(t: t) }.padding(.vertical, 9).padding(.horizontal, 14)
    }

    private func title(_ d: Snapshot.Device, _ state: Snapshot) -> String {
        d.label(in: state, unnamed: t("未命名显示器", "Unnamed display"))
    }

    @ViewBuilder private func displayRow<V: View>(_ d: Snapshot.Device, _ state: Snapshot,
                                                   @ViewBuilder action: () -> V) -> some View {
        let name = title(d, state)
        let row = Row("display", name, control: action)
        if state.eligible.contains(d) {
            let settings = t("\(name) 设置…", "Settings for \(name)…")
            row.contextMenu {
                Button(settings) { edit(d) }
            }.accessibilityAction(named: Text(settings)) { edit(d) }
        } else { row }
    }

    private func edit(_ d: Snapshot.Device) {
        guard !model.busy, model.plan?.snapshot.eligible.contains(where: { $0.matches(d) }) == true else { return }
        if model.plan?.selected != d.key { model.edit { $0.selected = d.key } }
        openSettings()
    }

    private func connect(_ d: Snapshot.Device, _ state: Snapshot, _ route: OutputRoute) -> some View {
        let name = title(d, state)
        let title = route.headphones ? t("切换到外放…", "Use Speakers…") :
            route.isActive || route.currentDisplayKey != nil ? t("切换…", "Switch…") : t("切换", "Switch")
        return Button(title) { Task { await model.connect(d, from: route) } }
            .accessibilityLabel(route.headphones ? t("切换到 \(name) 外放…", "Use \(name) speakers…") :
                t("切换到 \(name)", "Switch to \(name)"))
    }

    private func blocked(_ d: Snapshot.Device, _ p: SetupPlan) -> Bool {
        p.snapshot.playing && (p.snapshot.saved?.key != d.key || p.selected == d.key && p.edited)
    }

    private func playback(_ name: String) -> some View {
        HStack {
            Text(t("请先暂停播放", "Pause audio first"))
            CheckAgain(model: model, device: name)
        }
    }

    private func unavailable(_ d: Snapshot.Device, _ state: Snapshot) -> some View {
        let format = d.reason.contains("48,000") || d.reason.contains("双声道")
        let status = format ? t("格式不支持", "Unsupported format") :
            d.fixedVolume ? t("暂不可用", "Unavailable") : t("无法确认", "Unknown")
        let detail = format ? t("在「音频 MIDI 设置」中选择 48,000 Hz 双声道输出。",
                                "Select 48,000 Hz stereo in Audio MIDI Setup.") :
            t(d.reason, "Check the display connection and try again.")
        return HStack {
            Text(status).help(detail).accessibilityHint(detail)
            CheckAgain(model: model, device: title(d, state))
        }
    }
}

private struct Feedback: View {
    @ObservedObject var model: SetupModel
    let message: String
    var retrySave = false
    var body: some View {
        HStack {
            Status(message, "exclamationmark.triangle.fill", .orange)
                .fixedSize(horizontal: false, vertical: true)
            Spacer()
            if retrySave {
                Button(model.text("重试", "Retry")) { Task { await model.retrySave() } }
            } else {
                CheckAgain(model: model)
            }
        }
    }
}

struct DisplaySettingsView: View {
    @ObservedObject var model: SetupModel
    @Environment(\.dismiss) private var dismiss
    private var t: AppText { model.text }

    var body: some View {
        VStack(alignment: .leading, spacing: 14) {
            if let p = model.plan, model.route?.currentUID != nil {
                let state = p.snapshot
                if state.eligible.isEmpty {
                    Panel {
                        Row("display", t("没有可设置的显示器", "No display to configure")) { CheckAgain(model: model) }
                    }
                } else {
                    if state.eligible.count == 1, p.device != nil {
                        Text(model.chosenName).font(.headline).lineLimit(2).truncationMode(.middle)
                            .help(model.chosenName).accessibilityAddTraits(.isHeader)
                    } else {
                        Picker(t("显示器", "Display"), selection: Binding(
                            get: { model.plan?.selected ?? "" }, set: { key in model.edit { $0.selected = key } }
                        )) {
                            if p.device == nil {
                                Text(t("选择显示器", "Choose a display")).tag("")
                            }
                            ForEach(state.displayOrder.filter(state.eligible.contains), id: \.key) { d in
                                Text(d.label(in: state, unnamed: t("未命名显示器", "Unnamed display")))
                                    .lineLimit(1).truncationMode(.middle).tag(d.key)
                            }
                        }.help(model.chosenName)
                    }
                    if p.device != nil { options(p) }
                }
                if let message = model.error ?? model.saveWarning ?? model.outputWarning {
                    Feedback(model: model, message: message, retrySave: model.pendingEdit)
                } else if p.edited {
                    if p.changesTarget {
                        Text(t("切换到这台显示器时保存。", "Changes will be saved when you switch to this display."))
                    } else if p.snapshot.playing {
                        Status(t("待保存，暂停播放后会重试。", "Pending. Saving will resume when audio stops."), "clock")
                    } else {
                        ProgressView(t("正在保存…", "Saving…")).controlSize(.small)
                    }
                } else if !model.note.isEmpty {
                    Text(model.note)
                }
            } else {
                ReadFailure(model: model)
            }
            HStack {
                Spacer()
                Button(t("完成", "Done")) { dismiss() }.keyboardShortcut(.cancelAction)
            }
        }
        .disabled(model.busy || model.switchRequest != nil)
        .padding(20)
        .frame(width: t.chinese ? 420 : 460)
        .fixedSize(horizontal: false, vertical: true)
        .onDisappear { model.stopCheck() }
    }

    private func setting<T>(_ field: WritableKeyPath<DisplayPreset, T>) -> Binding<T> {
        Binding(get: { (model.plan?.preset ?? DisplayPreset())[keyPath: field] },
                set: { value in model.edit { $0.preset[keyPath: field] = value } })
    }

    private func options(_ p: SetupPlan) -> some View {
        let policy = t("接上显示器时", "When connected")
        let cap = t("音量上限", "Volume limit")
        let ultra = t("超低延迟", "Ultra-low latency")
        let cost = t("开启后可能会增加功耗。", "May increase power use when enabled.")
        return Panel {
            Row("cable.connector", policy) {
                Picker(policy, selection: setting(\.policy)) {
                    Text(t("自动切换", "Switch automatically")).tag(1)
                    Text(t("仅从 Mac 扬声器切换", "From Mac speakers only")).tag(2)
                    Text(t("不自动切换", "Don’t switch automatically")).tag(0)
                }.labelsHidden().fixedSize()
            }
            Row("speaker.wave.2", cap) {
                Slider(value: Binding(get: { Double(model.plan?.preset.cap ?? 100) },
                                      set: { value in model.edit { $0.preset.cap = Int(value.rounded()) } }),
                       in: 1...100)
                    .accessibilityLabel(cap).accessibilityValue("\(p.preset.cap)%")
                    .frame(minWidth: 120, idealWidth: 150, maxWidth: 170)
                Text("\(p.preset.cap)%").monospacedDigit().frame(width: 42, alignment: .trailing)
                    .accessibilityHidden(true)
            }
            Row("play.circle", ultra, detail: cost) {
                Toggle(ultra, isOn: setting(\.ultra)).toggleStyle(.switch).labelsHidden()
                    .accessibilityHint(cost)
            }
            if model.active, model.outputWarning == nil, let route = model.route {
                Row(route.muted ? "speaker.slash" : "speaker.wave.2", level(route)) {
                    Button(model.checking ? t("停止检查", "Stop") : t("检查音量调节", "Check Volume Control")) {
                        if model.checking { model.stopCheck() } else { model.checkKeys() }
                    }.disabled(model.error != nil)
                }
            }
        }
    }

    private func level(_ route: OutputRoute) -> String {
        if model.checking { return t("请调节系统音量", "Adjust system volume") }
        let value = route.muted ? t("已静音", "Muted") :
            route.volume.map { "\(Int(($0 * 100).rounded()))%" } ?? t("音量未知", "Unknown volume")
        return model.verified ? t("已检测到变化 · \(value)", "Volume changed · \(value)") : value
    }
}

// NSAlert lets us leave Return unassigned for an unexpected jump in volume.
// Sheet presentation keeps the alert attached to the window that initiated it.
private struct ConfirmationSheet: NSViewRepresentable {
    @ObservedObject var model: SetupModel
    final class Coordinator { var alert: NSAlert? }
    func makeCoordinator() -> Coordinator { Coordinator() }
    func makeNSView(context: Context) -> NSView { NSView() }

    func updateNSView(_ view: NSView, context: Context) {
        let coordinator = context.coordinator
        guard let request = model.switchRequest else {
            if let sheet = coordinator.alert?.window { sheet.sheetParent?.endSheet(sheet, returnCode: .cancel) }
            return
        }
        guard coordinator.alert == nil, let window = view.window else { return }
        let alert = request.alert(model.text)
        coordinator.alert = alert
        let focus = window.firstResponder
        alert.beginSheetModal(for: window) { response in
            coordinator.alert = nil
            if let focus { window.makeFirstResponder(focus) }
            Task { await model.respond(to: request, accepting: response == .alertFirstButtonReturn) }
        }
    }
}

extension SetupModel.SwitchRequest {
    @MainActor func alert(_ t: AppText) -> NSAlert {
        let alert = NSAlert()
        let action: String
        let lower = t("请先用显示器上的按键或遥控器调低音量。",
                      "First, turn down the volume using the display’s buttons or remote.")
        alert.informativeText = lower
        switch kind {
        case .introduction:
            alert.messageText = direct ? t("为 \(title) 启用系统音量调节？", "Enable system volume control for \(title)?") :
                t("将声音从 \(from) 切换到 \(title)？", "Switch sound from \(from) to \(title)?")
            action = direct ? t("启用", "Enable") : t("切换", "Switch")
        case .external:
            alert.messageText = t("从 \(from) 切换到 \(title) 外放？", "Play through \(title) instead of \(from)?")
            action = t("切换到外放", "Use Speakers")
        case .display, .restoreDisplay:
            alert.messageText = t("将声音从 \(from) 切换到 \(title)？", "Switch sound from \(from) to \(title)?")
            action = t("切换", "Switch")
        case .disable:
            alert.messageText = t("关闭 \(from) 的系统音量调节？", "Turn off system volume control for \(from)?")
            alert.informativeText = t("声音可能会突然变大。请先调低显示器音量。",
                                      "Sound may get much louder. Turn down the display volume first.")
            action = t("关闭", "Turn Off")
        }
        let confirm = alert.addButton(withTitle: action)
        let cancel = alert.addButton(withTitle: t("取消", "Cancel"))
        alert.layout()
        confirm.keyEquivalent = ""
        cancel.keyEquivalent = "\u{1b}"
        alert.window.defaultButtonCell = nil
        return alert
    }
}
