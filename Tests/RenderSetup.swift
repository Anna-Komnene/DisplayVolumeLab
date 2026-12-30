// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Compile with -D SETUP_PREVIEW. Fixture-only UI snapshots on a Mac with a
// screen. The normal app entry point, device observers and XPC never run.
#if SETUP_PREVIEW
import AppKit
import SwiftUI
@main
struct RenderSetup {
    @MainActor static func main() throws {
        guard CommandLine.arguments.count == 3 else { fatalError("Expected icon PNG and output directory") }
        let folder = URL(fileURLWithPath: CommandLine.arguments[2], isDirectory: true)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        _ = NSApplication.shared
        NSApp.setActivationPolicy(.prohibited)
        for name in ["start","ready","choose","empty","format","error","missing","playing","ready-dark"] {
            let configured = ["ready","ready-dark","missing","playing"].contains(name)
            let active = name.hasPrefix("ready") || name == "playing"
            let first = Snapshot.Device(id: 22, name: "Studio Monitor", transport: "HDMI",
                                        compatible: name != "format", selected: configured && active,
                                        reason: name == "format" ? "请将采样率设为 48,000 Hz。" : "")
            let second = Snapshot.Device(id: 25, name: "Desk Display", transport: "DisplayPort",
                                         compatible: true, selected: false, reason: "")
            let state = Snapshot(devices: name == "empty" ? [] : name == "choose" ? [first,second] : [first],
                                 mode: active ? 128 : 0, status: "驱动已连接 · 48 kHz 双声道 · 待机",
                                 configured: configured, autoSwitch: true, driverReady: active,
                                 playing: name == "playing")
            let model = SetupModel()
            if name == "error" {
                model.error = "无法连接音频转发服务。请确认已完整安装 Display Volume Lab。"
            } else {
                model.plan = SetupPlan(state)
                if name == "playing" { model.edit { $0.mode = 256 } }
                model.route = OutputRoute(isActive: active, canRestore: active,
                                          currentName: active ? "Display Volume Lab" : "Mac 扬声器",
                                          restoreName: "Mac 扬声器", volume: active ? 0.45 : nil, muted: false)
            }
            let root = NSHostingView(rootView: SetupView(model: model))
            let win = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 556, height: 620),
                               styleMask: .borderless, backing: .buffered, defer: false)
            win.appearance = NSAppearance(named: name.hasSuffix("dark") ? .darkAqua : .aqua)
            win.contentView = root
            let size = root.fittingSize
            win.setContentSize(size)
            root.layoutSubtreeIfNeeded()
            precondition(size.width == 556 && size.height < 760 && size.height > 190)
            guard let rep = root.bitmapImageRepForCachingDisplay(in: root.bounds) else { fatalError() }
            root.cacheDisplay(in: root.bounds, to: rep)
            let png = rep.representation(using: .png, properties: [:])!
            try png.write(to: folder.appendingPathComponent(name + ".png"))
            print(name, size, model.action, model.canContinue)
        }
    }
}
#endif
