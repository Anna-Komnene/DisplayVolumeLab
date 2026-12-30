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
        let scenes = ["start","ready","choose","empty","format","error","missing","playing",
                      "switch","advanced","muted","long","ultra","ultra-edit","phones","native","unknown",
                      "advanced-new","twins","no-history","pending"]
        for file in scenes + scenes.map({ $0 + "-en" }) + ["start-dark","ready-dark","ultra-dark","phones-dark"] {
            let name = String(file.replacingOccurrences(of: "-en", with: "").replacingOccurrences(of: "-dark", with: ""))
            let configured = ["ready","missing","playing","switch","advanced","muted","no-history","pending"].contains(name)
                || name.hasPrefix("ultra")
            let active = configured && name != "missing"
            let first = Snapshot.Device(id: 22, name: name == "long" ? String(repeating: "Studio Monitor ", count: 16) : "Mi Monitor", transport: "HDMI",
                                        compatible: !["format","native","unknown"].contains(name),
                                        selected: configured && active,
                                        reason: name == "format" ? "请将采样率设为 48,000 Hz。" : "",
                                        key: "display-a", cap: active ? 80 : 100, mode: active ? 128 : 0,
                                        remembered: active, volume: 0.45, muted: name == "muted",
                                        ultra: name == "ultra", nativeVolume: name == "native",
                                        volumeSupport: ["native","unknown"].contains(name) ? name : "fixed")
            let second = Snapshot.Device(id: 25, name: name == "twins" ? "Mi Monitor" : "Studio Monitor",
                                         transport: "HDMI", compatible: true, selected: false, reason: "",
                                         key: "display-b", policy: 2, cap: 70, mode: 256, remembered: true,
                                         volume: 0.35, muted: true, nativeVolume: false, volumeSupport: "fixed")
            let state = Snapshot(devices: name == "empty" ? [] : ["choose","twins","switch"].contains(name) ? [first,second] : [first],
                                 mode: active ? 128 : 0, status: "",
                                 configured: configured, autoSwitch: true, driverReady: active,
                                 playing: ["playing","pending"].contains(name))
            let t = AppText(chinese: !file.hasSuffix("-en"))
            let model = SetupModel(text: t)
            if name == "error" {
                model.error = t("无法连接音频转发服务。请确认已完整安装 Display Volume Lab。", "Cannot connect. Reinstall Display Volume Lab.")
            } else {
                var plan = SetupPlan(state)
                if ["playing","pending"].contains(name) { plan.preset.cap = 55 }
                if name == "switch" { plan.selected = second.key }
                if name == "ultra-edit" { plan.preset.ultra = true }
                model.plan = plan
                model.showAdvanced = name.hasPrefix("advanced") || name.hasPrefix("ultra") || name == "pending"
                let original = name == "phones" ? "AirPods Pro" : t("Mac 扬声器", "Mac speakers")
                model.route = OutputRoute(isActive: active, canRestore: active && name != "no-history",
                                          currentName: active ? "Display Volume Lab" : original,
                                          restoreName: original, volume: active ? 0.45 : nil, muted: name == "muted",
                                          currentID: 123, headphones: name == "phones")
            }
            let root = NSHostingView(rootView: SetupView(model: model).environment(\.appearsActive, true))
            let win = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 372, height: 420),
                               styleMask: .borderless, backing: .buffered, defer: false)
            win.appearance = NSAppearance(named: file.hasSuffix("dark") ? .darkAqua : .aqua)
            win.contentView = root
            let size = root.fittingSize
            win.setContentSize(size)
            root.layoutSubtreeIfNeeded()
            precondition(size.width == 372 && size.height < 530 && size.height > 190, "Unexpected size on \(file): \(size)")
            guard let rep = root.bitmapImageRepForCachingDisplay(in: root.bounds) else { fatalError() }
            root.cacheDisplay(in: root.bounds, to: rep)
            let png = rep.representation(using: .png, properties: [:])!
            try png.write(to: folder.appendingPathComponent(file + ".png"))
            print(file, size, model.action, model.canContinue)
        }
    }
}
#endif
