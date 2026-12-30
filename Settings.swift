// SPDX-License-Identifier: Apache-2.0
// Display Volume Lab 0.5. The settings window does not open an audio stream.
// Only an explicit Save runs the bundled client's apply command.
import AppKit
import Foundation

private struct Snapshot: Decodable, Sendable {
    struct Device: Decodable, Sendable {
        let id: UInt32
        let name: String
        let transport: String
        let compatible: Bool
        let selected: Bool
    }
    let devices: [Device]
    let mode: Int
    let status: String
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

@MainActor private final class Settings: NSObject, NSApplicationDelegate {
    private var window: NSWindow!
    private let outputs = NSPopUpButton(frame: .zero, pullsDown: false)
    private let modes = [0, 256, 128]
    private let buffer = NSSegmentedControl(labels: ["系统默认", "256 帧 · 均衡", "128 帧 · 低延迟"],
                                             trackingMode: .selectOne, target: nil, action: nil)
    private let timing = NSTextField(wrappingLabelWithString: " ")
    private let status = NSTextField(wrappingLabelWithString: "正在检查音频服务…")
    private let feedback = NSTextField(labelWithString: "")
    private let save = NSButton(title: "保存设置", target: nil, action: nil)
    private let refresh = NSButton(title: "刷新", target: nil, action: nil)
    private let progress = NSProgressIndicator()
    private var snapshot: Snapshot?
    private var busy = false

    private var device: Snapshot.Device? {
        guard let snapshot, let item = outputs.selectedItem,
              let id = UInt32(exactly: item.tag), id != 0 else { return nil }
        return snapshot.devices.first { $0.id == id && $0.compatible }
    }
    private var mode: Int? {
        modes.indices.contains(buffer.selectedSegment) ? modes[buffer.selectedSegment] : nil
    }
    private var changed: Bool {
        guard let snapshot, let device, let mode else { return false }
        return !device.selected || mode != snapshot.mode
    }

    func applicationDidFinishLaunching(_ notification: Notification) {
        makeMenu()
        makeWindow()
        window.center()
        window.makeKeyAndOrderFront(nil)
        NSApp.activate(ignoringOtherApps: true)
        reload()
    }

    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { true }

    private func makeMenu() {
        let bar = NSMenu()
        let application = NSMenu()
        application.addItem(withTitle: "关于显示器音量", action: #selector(NSApplication.orderFrontStandardAboutPanel(_:)), keyEquivalent: "")
        application.addItem(.separator())
        application.addItem(withTitle: "隐藏显示器音量", action: #selector(NSApplication.hide(_:)), keyEquivalent: "h")
        application.addItem(withTitle: "退出显示器音量", action: #selector(NSApplication.terminate(_:)), keyEquivalent: "q")
        bar.addItem(withTitle: "显示器音量", action: nil, keyEquivalent: "").submenu = application
        let file = NSMenu(title: "文件")
        file.addItem(withTitle: "刷新设备", action: #selector(reload), keyEquivalent: "r").target = self
        file.addItem(withTitle: "保存设置", action: #selector(apply), keyEquivalent: "s").target = self
        file.addItem(.separator())
        file.addItem(withTitle: "关闭窗口", action: #selector(NSWindow.performClose(_:)), keyEquivalent: "w")
        bar.addItem(withTitle: "文件", action: nil, keyEquivalent: "").submenu = file
        NSApp.mainMenu = bar
    }

    private func makeWindow() {
        let width: CGFloat = 432
        let stack = NSStackView()
        stack.orientation = .vertical
        stack.alignment = .leading
        stack.spacing = 8
        stack.translatesAutoresizingMaskIntoConstraints = false
        func row(_ view: NSView, after: CGFloat = 8) {
            stack.addArrangedSubview(view)
            view.widthAnchor.constraint(equalToConstant: width).isActive = true
            stack.setCustomSpacing(after, after: view)
        }
        func label(_ text: String, _ size: CGFloat = 13, _ weight: NSFont.Weight = .medium) -> NSTextField {
            let field = NSTextField(wrappingLabelWithString: text)
            field.font = .systemFont(ofSize: size, weight: weight)
            field.preferredMaxLayoutWidth = width
            return field
        }
        func rule() -> NSBox {
            let line = NSBox()
            line.boxType = .separator
            return line
        }
        let symbol = NSImageView()
        symbol.image = NSImage(systemSymbolName: "hifispeaker.2.fill", accessibilityDescription: nil)
        symbol.symbolConfiguration = .init(pointSize: 24, weight: .medium)
        symbol.contentTintColor = .controlAccentColor
        let title = label("显示器音量", 20, .semibold)
        let header = NSStackView(views: [symbol, title, NSView(), refresh])
        header.alignment = .centerY
        refresh.bezelStyle = .rounded
        refresh.image = NSImage(systemSymbolName: "arrow.clockwise", accessibilityDescription: nil)
        refresh.imagePosition = .imageLeading
        refresh.target = self
        refresh.action = #selector(reload)
        refresh.toolTip = "重新读取音频输出和保存的设置（⌘R）"
        row(header, after: 16)

        let statusTitle = label("当前状态")
        row(statusTitle, after: 4)
        status.isSelectable = true
        status.font = .systemFont(ofSize: 12)
        status.textColor = .secondaryLabelColor
        status.preferredMaxLayoutWidth = width
        status.maximumNumberOfLines = 3
        status.lineBreakMode = .byTruncatingTail
        status.heightAnchor.constraint(equalToConstant: 52).isActive = true
        row(status, after: 12)
        row(rule(), after: 16)
        row(label("音频输出"))
        outputs.autoenablesItems = false
        outputs.setAccessibilityLabel("显示器音频输出")
        outputs.controlSize = .large
        outputs.target = self
        outputs.action = #selector(edited)
        outputs.cell?.lineBreakMode = .byTruncatingMiddle
        outputs.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        row(outputs, after: 18)

        row(label("音频缓冲"))
        buffer.setAccessibilityLabel("音频缓冲大小")
        buffer.controlSize = .large
        buffer.segmentDistribution = .fillEqually
        buffer.target = self
        buffer.action = #selector(edited)
        row(buffer, after: 8)
        timing.font = .systemFont(ofSize: 12)
        timing.textColor = .secondaryLabelColor
        timing.preferredMaxLayoutWidth = width
        row(timing, after: 4)
        let hint = label("重新连接所选显示器时自动切换输出，断开后转发服务退出。自定义缓冲会影响同一设备上的其他音频应用。", 12, .regular)
        hint.textColor = .secondaryLabelColor
        row(hint, after: 18)
        row(rule(), after: 12)
        save.target = self
        save.action = #selector(apply)
        save.bezelStyle = .rounded
        save.keyEquivalent = "\r"
        save.controlSize = .large
        progress.style = .spinning
        progress.controlSize = .small
        progress.isDisplayedWhenStopped = false
        progress.isIndeterminate = true
        feedback.font = .systemFont(ofSize: 12)
        feedback.lineBreakMode = .byTruncatingTail
        feedback.setContentCompressionResistancePriority(.defaultLow, for: .horizontal)
        let footer = NSStackView(views: [progress, feedback, NSView(), save])
        footer.alignment = .centerY
        row(footer, after: 0)

        render(nil)
        stack.layoutSubtreeIfNeeded()
        let margin: CGFloat = 24
        let frame = NSRect(x: 0, y: 0, width: width + margin * 2, height: ceil(stack.fittingSize.height) + 40)
        window = NSWindow(contentRect: frame, styleMask: [.titled, .closable, .miniaturizable],
                          backing: .buffered, defer: false)
        window.title = "Display Volume Lab"
        window.isReleasedWhenClosed = false
        guard let root = window.contentView else { return }
        root.addSubview(stack)
        NSLayoutConstraint.activate([
            stack.topAnchor.constraint(equalTo: root.topAnchor, constant: 18),
            stack.leadingAnchor.constraint(equalTo: root.leadingAnchor, constant: margin),
            stack.trailingAnchor.constraint(equalTo: root.trailingAnchor, constant: -margin),
            stack.bottomAnchor.constraint(lessThanOrEqualTo: root.bottomAnchor, constant: -18)
        ])
    }

    private func render(_ next: Snapshot?) {
        snapshot = next
        outputs.removeAllItems()
        outputs.addItem(withTitle: next == nil ? "正在读取设备…" : "选择一台显示器")
        outputs.lastItem?.isEnabled = false
        for d in next?.devices ?? [] where d.id != 0 {
            let duplicate = next?.devices.filter { $0.name == d.name && $0.transport == d.transport }.count ?? 0
            let suffix = duplicate > 1 ? " · #\(d.id)" : ""
            let unavailable = d.compatible ? "" : " · 不兼容"
            let name = d.name.isEmpty ? "未命名显示器" : d.name
            let item = NSMenuItem(title: "\(name)  ·  \(d.transport)\(suffix)\(unavailable)",
                                  action: nil, keyEquivalent: "")
            item.tag = Int(d.id)
            item.isEnabled = d.compatible
            outputs.menu?.addItem(item)
        }
        if let selected = next?.devices.first(where: { $0.compatible && $0.selected && $0.id != 0 }) {
            outputs.selectItem(withTag: Int(selected.id))
        } else {
            outputs.selectItem(at: 0)
        }
        buffer.selectedSegment = modes.firstIndex(of: next?.mode ?? 0) ?? -1
        if let next {
            status.stringValue = next.status.isEmpty ? "未收到状态信息" : next.status
            status.toolTip = status.stringValue
            if !next.devices.contains(where: { $0.compatible && $0.id != 0 }) {
                outputs.item(at: 0)?.title = "未找到兼容的 HDMI 或 DisplayPort 输出"
                outputs.selectItem(at: 0)
            }
        }
        updateControls()
    }

    private func updateControls() {
        refresh.isEnabled = !busy
        outputs.isEnabled = !busy && snapshot?.devices.contains(where: { $0.compatible && $0.id != 0 }) == true
        buffer.isEnabled = !busy && device != nil
        save.isEnabled = !busy && changed
        if busy { progress.startAnimation(nil) } else { progress.stopAnimation(nil) }
        switch mode {
        case 128: timing.stringValue = "48 kHz 下每块约 2.67 毫秒，出现欠载会退至 256 帧。"
        case 256: timing.stringValue = "48 kHz 下每块约 5.33 毫秒，兼顾延迟和稳定性。"
        case 0: timing.stringValue = "由 macOS 和音频设备决定块长。"
        default: timing.stringValue = "请重新选择一种缓冲模式。"
        }
    }

    private func note(_ message: String, error: Bool = false) {
        feedback.stringValue = message
        feedback.textColor = error ? .systemRed : .secondaryLabelColor
        feedback.toolTip = message
    }

    @objc private func edited() {
        updateControls()
        note(changed ? "有未保存的更改" : "")
    }

    @objc private func reload() {
        guard !busy else { return }
        busy = true
        updateControls()
        note("正在刷新…")
        Task { await loadSnapshot(saved: false) }
    }

    private func loadSnapshot(saved: Bool) async {
        defer { busy = false; updateControls() }
        do {
            let current = try await Control.list()
            render(current)
            note(saved ? "已保存" : "")
        } catch {
            render(nil)
            outputs.item(at: 0)?.title = "暂时无法读取设备"
            status.stringValue = error.localizedDescription
            status.toolTip = error.localizedDescription
            note(saved ? "已提交，请刷新核对结果" : "读取失败，请重试", error: true)
        }
    }

    @objc private func apply() {
        guard !busy, changed, let device, let mode else { return }
        busy = true
        updateControls()
        note("正在保存…")
        Task {
            do {
                // Never apply a stale menu selection to a different display after a hot-plug.
                let current = try await Control.list()
                guard current.devices.contains(where: {
                    $0.id == device.id && $0.name == device.name && $0.transport == device.transport && $0.compatible
                }) else {
                    render(current)
                    throw SettingsError("显示器连接已变化。请重新选择当前输出。")
                }
                _ = try await Control.run(["apply", String(device.id), String(mode)])
                await loadSnapshot(saved: true)
            } catch {
                busy = false
                updateControls()
                note("保存失败", error: true)
                let alert = NSAlert()
                alert.alertStyle = .warning
                alert.messageText = "无法保存音频设置"
                alert.informativeText = error.localizedDescription
                alert.addButton(withTitle: "好")
                _ = await alert.beginSheetModal(for: window)
            }
        }
    }
}

MainActor.assumeIsolated {
    let application = NSApplication.shared
    let settings = Settings()
    application.setActivationPolicy(.regular)
    application.delegate = settings
    withExtendedLifetime(settings) { application.run() }
}
