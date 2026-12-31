// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Compile with -D SETUP_PREVIEW. Use only simulated devices and offscreen
// windows. Never start the app, install listeners or talk to audio services.
#if SETUP_PREVIEW
import AppKit
import SwiftUI

@main @MainActor
struct RenderSetup {
    static func main() throws {
        guard CommandLine.arguments.count == 3 else { fatalError("Expected icon PNG and output directory") }
        let folder = URL(fileURLWithPath: CommandLine.arguments[2], isDirectory: true)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        _ = NSApplication.shared
        NSApp.setActivationPolicy(.prohibited)
        NSApp.applicationIconImage = NSImage(contentsOfFile: CommandLine.arguments[1])
        let scenes = ["start","ready","choose","empty","format","error","missing","playing",
                      "switch","advanced","muted","long","ultra","ultra-edit","phones","native","unknown",
                      "advanced-new","twins","no-history","pending","direct","direct-on","failed","mixed",
                      "retry","multiple","mute-settings","settings-picker","many","wider","invalid-output"]
        for name in scenes {
            for english in [false, true] {
                for dark in [false, true] {
                    let t = AppText(chinese: !english)
                    let model = fixture(name, t)
                    let settings = ["advanced","advanced-new","ultra","ultra-edit","pending","retry",
                                    "mute-settings","settings-picker"].contains(name)
                    let width: CGFloat = settings ? (english ? 460 : 420) : (name == "wider" ? 568 : 398)
                    let file = name + (english ? "-en" : "") + (dark ? "-dark" : "")
                    let content = Group {
                        if settings { DisplaySettingsView(model: model) }
                        else { SetupView(model: model).frame(width: width) }
                    }
                    .font(name == "wider" ? .system(size: 19) : .body)
                    .environment(\.locale, Locale(identifier: english ? "en" : "zh-Hans"))
                    .environment(\.appearsActive, true)
                    .environment(\.colorScheme, dark ? .dark : .light)
                    if settings {
                        let host = NSHostingController(rootView: content)
                        let proposed = host.sizeThatFits(in: CGSize(width: 900, height: 480))
                        precondition(proposed.width == width, "Settings expanded on \(file): \(proposed)")
                    }
                    let root = NSHostingView(rootView: content)
                    let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: width, height: 300),
                                          styleMask: [.titled, .closable, .miniaturizable, .resizable],
                                          backing: .buffered, defer: false)
                    window.appearance = NSAppearance(named: name == "wider" ? (dark ? .accessibilityHighContrastDarkAqua : .accessibilityHighContrastAqua) : (dark ? .darkAqua : .aqua))
                    window.title = settings ? t("设置", "Settings") : AppText.appName
                    window.titlebarAppearsTransparent = true
                    window.contentView = root
                    let size = root.fittingSize
                    window.setContentSize(size)
                    let frame = root.superview!
                    frame.layoutSubtreeIfNeeded()
                    precondition(size.width == width && size.height <= 480 && size.height > 65,
                                 "Unexpected size on \(file): \(size)")
                    if ["native","direct","direct-on","ready","start"].contains(name) {
                        precondition((120...175).contains(size.height) || name == "ready" && size.height < 240,
                                     "Unexpected row count on \(file): \(size)")
                    }
                    guard let rep = frame.bitmapImageRepForCachingDisplay(in: frame.bounds) else { fatalError() }
                    frame.cacheDisplay(in: frame.bounds, to: rep)
                    try rep.representation(using: .png, properties: [:])!.write(to: folder.appendingPathComponent(file + ".png"))
                    print(file, size)
                }
            }
        }

        for kind in [SetupModel.SwitchRequest.Kind.introduction, .external, .display, .disable, .restoreDisplay] {
            for chinese in [false, true] {
                let request = SetupModel.SwitchRequest(kind: kind, outputID: 1, outputUID: Data(), previousUID: nil,
                    epoch: nil, direct: kind == .introduction, from: "Mi Monitor", source: nil,
                    key: "A", title: "Studio Monitor", preset: DisplayPreset())
                let alert = request.alert(AppText(chinese: chinese))
                precondition(alert.window.defaultButtonCell == nil && alert.buttons[0].keyEquivalent.isEmpty)
                precondition(alert.buttons[1].keyEquivalent == "\u{1b}")
            }
        }
        print("PASS 10 confirmations without a default Return action and with Escape to cancel")
        cancelSheet()
    }

    // Exercise the real SwiftUI → AppKit sheet bridge entirely offscreen.
    // The only response sent in this fixture is cancellation.
    static func cancelSheet() {
        let model = fixture("phones", AppText(chinese: true))
        let view = NSHostingView(rootView: SetupView(model: model))
        let window = NSWindow(contentRect: NSRect(x: -10000, y: -10000, width: 398, height: 126),
                              styleMask: [.titled, .closable, .resizable], backing: .buffered, defer: false)
        window.contentView = view
        window.setContentSize(view.fittingSize)
        view.layoutSubtreeIfNeeded()
        precondition(view.fittingSize.width == 398 && (120...175).contains(view.fittingSize.height))
        model.switchRequest = SetupModel.SwitchRequest(kind: .external, outputID: 123, outputUID: Data(),
            previousUID: nil, epoch: nil, direct: false, from: "AirPods Pro", source: nil,
            key: "display-a", title: "Mi Monitor", preset: DisplayPreset())
        for _ in 0..<40 where window.attachedSheet == nil {
            view.layoutSubtreeIfNeeded()
            RunLoop.main.run(until: Date().addingTimeInterval(0.025))
        }
        guard let sheet = window.attachedSheet else { preconditionFailure("Missing confirmation sheet") }
        precondition(sheet.defaultButtonCell == nil, "Return must not approve a switch")
        window.endSheet(sheet, returnCode: .alertSecondButtonReturn)
        for _ in 0..<40 where model.switchRequest != nil {
            RunLoop.main.run(until: Date().addingTimeInterval(0.025))
        }
        precondition(model.switchRequest == nil && model.route?.headphones == true && !model.committing)
        print("PASS SwiftUI sheet presentation, no default Return action, cancel leaves headphones selected")
    }

    static func fixture(_ name: String, _ t: AppText) -> SetupModel {
        let configured = ["ready","missing","playing","switch","advanced","muted","no-history","pending",
                          "direct-on","failed","retry","multiple","mute-settings","settings-picker"].contains(name)
            || name.hasPrefix("ultra")
        let active = configured && name != "missing"
        let direct = ["direct","direct-on","format","native","unknown","wider"].contains(name)
        let long = ["long","wider"].contains(name)
        let muted = ["muted","mute-settings"].contains(name)
        let first = Snapshot.Device(id: 22, name: long ? String(repeating: "Studio Monitor ", count: 12) + "West" : "Mi Monitor",
                                    transport: "HDMI", compatible: !["format","native","unknown"].contains(name),
                                    selected: active, reason: name == "format" ? "请将采样率设为 48,000 Hz。" : "",
                                    key: "display-a", cap: active ? 80 : 100, mode: active ? 128 : 0,
                                    remembered: active, volume: 0.45, muted: muted,
                                    ultra: name == "ultra", nativeVolume: name == "native",
                                    volumeSupport: ["native","unknown"].contains(name) ? name : "fixed")
        var devices = name == "empty" ? [] : [first]
        if ["twins","switch","choose","mixed","multiple","many","settings-picker"].contains(name) {
            for i in 1...(name == "many" ? 12 : 1) {
                let native = name == "mixed"
                let title = name == "twins" ? "Mi Monitor" : name == "many" ? "Studio \(i)" : t("书房显示器", "Studio Monitor")
                devices.append(Snapshot.Device(id: UInt32(i + 24), name: title, transport: "HDMI",
                                              compatible: !native, selected: false, reason: "",
                                              key: "display-\(i)", policy: 2, cap: 70, mode: 256, remembered: true,
                                              volume: 0.35, muted: true, nativeVolume: native,
                                              volumeSupport: native ? "native" : "fixed"))
            }
        }
        let state = Snapshot(devices: devices, mode: active ? 128 : 0, status: "",
                             configured: configured, autoSwitch: true, driverReady: active,
                             playing: ["playing","pending"].contains(name), relayID: 21,
                             outputError: name == "failed" ? -50 : 0)
        let model = SetupModel(text: t, needsIntroduction: false)
        if name == "error" {
            model.error = t("无法读取设置，请稍后再试。", "Can’t read settings. Try again in a moment.")
            return model
        }
        var plan = SetupPlan(state)
        if ["playing","pending","retry"].contains(name) { plan.preset.cap = 55 }
        if name == "retry" { model.error = t("无法保存设置。", "Couldn’t save settings.") }
        if ["switch","settings-picker"].contains(name) { plan.selected = devices[1].key }
        if name == "ultra-edit" { plan.preset.ultra = true }
        model.plan = plan
        let original = direct ? first.name : name == "phones" ? "AirPods Pro" : t("Mac 扬声器", "Mac speakers")
        let restore = active && name != "no-history"
        model.route = OutputRoute(isActive: active, canRestore: restore,
                                  currentName: active ? "Display Volume Lab" : original,
                                  restoreName: restore ? original : "", volume: active ? 0.45 : nil, muted: muted,
                                  currentID: 123, headphones: name == "phones",
                                  currentUID: active ? OutputRoute.virtualUID : name == "invalid-output" ? nil : "device-1",
                                  restoreUID: restore ? "device-1" : nil,
                                  currentDisplayKey: direct && !active ? first.key : nil,
                                  restoreDisplayKey: direct && restore ? first.key : nil,
                                  epoch: active ? 1 : nil, relayID: active ? 21 : nil)
        return model
    }
}
#endif
