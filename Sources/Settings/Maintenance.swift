// SPDX-License-Identifier: LicenseRef-MITNC-1.1
import AppKit
import SwiftUI

// Only version numbers enter the UI. A server response can never choose a
// download URL, an executable or arguments for a privileged process.
enum ReleaseCheck {
    static let page = URL(string: "https://github.com/Anna-Komnene/DisplayVolumeLab/releases/latest")!
    private static let api = URL(string: "https://api.github.com/repos/Anna-Komnene/DisplayVolumeLab/releases/latest")!
    struct Release: Decodable {
        let tag_name: String
        let draft: Bool
        let prerelease: Bool
    }
    static func components(_ name: String) -> [Int]? {
        let values = name.split(separator: ".", omittingEmptySubsequences: false)
        guard values.count == 3, values.allSatisfy({ (1...6).contains($0.utf8.count) &&
            $0.utf8.allSatisfy { (48...57).contains($0) } && ($0.count == 1 || $0.first != "0")
        }) else { return nil }
        return values.compactMap { Int($0) }
    }
    static func newer(_ data: Data, than current: String) throws -> String? {
        let release = try JSONDecoder().decode(Release.self, from: data)
        let version = String(release.tag_name.dropFirst())
        guard !release.draft, !release.prerelease, release.tag_name.first == "v",
              let remote = components(version), let local = components(current) else {
            throw URLError(.cannotParseResponse)
        }
        return local.lexicographicallyPrecedes(remote) ? version : nil
    }
    static func check(_ version: String) async throws -> String? {
        var request = URLRequest(url: api, timeoutInterval: 10)
        request.setValue("DisplayVolumeLab", forHTTPHeaderField: "User-Agent")
        let session = URLSession(configuration: .ephemeral)
        defer { session.invalidateAndCancel() }
        let (bytes, response) = try await session.bytes(for: request)
        guard let http = response as? HTTPURLResponse, http.statusCode == 200, http.url == api,
              http.expectedContentLength <= 512 * 1024 else { throw URLError(.badServerResponse) }
        var data = Data()
        for try await byte in bytes {
            guard data.count < 512 * 1024 else { throw URLError(.dataLengthExceedsMaximum) }
            data.append(byte)
        }
        return try newer(data, than: version)
    }
}

enum Removal {
    // Literal paths only. Never run a script from an app resource, a writable
    // directory or a release response as root. Leave profiles and old backups.
    static let script = #"""
    set -eu
    PATH=/usr/bin:/bin:/usr/sbin:/sbin
    export PATH
    umask 077
    app='/Applications/Display Volume Lab.app'
    drv='/Library/Audio/Plug-Ins/HAL/DisplayVolumeLab.driver'
    base='/Library/Application Support/DisplayVolumeLab'
    route='/Library/LaunchAgents/local.displayvolumelab.Route.plist'
    relay='/Library/LaunchDaemons/local.displayvolumelab.Relay.plist'
    [ "$(id -u)" = 0 ]
    for item in "$app" "$drv" "$base" "$route" "$relay" "$base/RelayService" "$base/DisplayWatch" "$base/measure05" "$base/bench05"; do
        [ ! -L "$item" ] && [ "$(stat -f %u "$item")" = 0 ] || exit 10
    done
    [ "$(plutil -extract CFBundleIdentifier raw -o - "$app/Contents/Info.plist")" = local.displayvolumelab.Settings ]
    [ "$(plutil -extract CFBundleIdentifier raw -o - "$drv/Contents/Info.plist")" = local.displayvolumelab.Audio.AudioServerPlugIn ]
    [ "$(plutil -extract Label raw -o - "$route")" = local.displayvolumelab.Route ]
    [ "$(plutil -extract Label raw -o - "$relay")" = local.displayvolumelab.Relay ]
    uid=$(stat -f %u /dev/console)
    [ "$uid" -ge 500 ]
    dest=$(mktemp -d "$base/Uninstalled.XXXXXXXX")
    stop_job() {
        if launchctl print "$1" >/dev/null 2>&1; then
            launchctl bootout "$1" || ! launchctl print "$1" >/dev/null 2>&1
        fi
    }
    stop_job "gui/$uid/local.displayvolumelab.Route"
    stop_job system/local.displayvolumelab.Relay
    mv "$route" "$relay" "$base/RelayService" "$base/DisplayWatch" "$base/measure05" "$base/bench05" "$dest/"
    mv "$drv" "$dest/Audio.driver.backup"
    mv "$app" "$dest/Settings.app.backup"
    """#
    static var source: String {
        let literal = script.replacingOccurrences(of: "\\", with: "\\\\")
                            .replacingOccurrences(of: "\"", with: "\\\"")
        return "do shell script \"" + literal + "\" with administrator privileges"
    }
}

struct MaintenanceCommands: Commands {
    @MainActor private final class Activity: ObservableObject {
        @Published var busy = false
    }
    @StateObject private var activity = Activity()
    private func t(_ zh: String, _ en: String) -> String {
        Locale.preferredLanguages.first?.hasPrefix("zh") == true ? zh : en
    }

    var body: some Commands {
        CommandGroup(after: .appInfo) {
            Button(t("检查更新…", "Check for Updates…")) {
                activity.busy = true
                Task { @MainActor in
                    defer { activity.busy = false }
                    await update()
                }
            }.disabled(activity.busy)
        }
        CommandGroup(before: .appTermination) {
            Button(t("卸载显示器音量…", "Uninstall Display Volume Lab…")) {
                activity.busy = true
                Task { @MainActor in
                    defer { activity.busy = false }
                    await uninstall()
                }
            }.disabled(activity.busy)
            Divider()
        }
    }

    @MainActor @discardableResult
    private func tell(_ title: String, _ detail: String, action: String? = nil, destructive: Bool = false) -> Bool {
        let dialog = NSAlert()
        dialog.messageText = title
        dialog.informativeText = detail
        if let action {
            dialog.addButton(withTitle: action).hasDestructiveAction = destructive
            let cancel = dialog.addButton(withTitle: t("取消", "Cancel"))
            if destructive { dialog.window.defaultButtonCell = cancel.cell as? NSButtonCell }
        } else { dialog.addButton(withTitle: t("好", "OK")) }
        return dialog.runModal() == .alertFirstButtonReturn
    }

    @MainActor private func update() async {
        let version = Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? ""
        let visit = t("打开发布页", "View Releases")
        do {
            if let next = try await ReleaseCheck.check(version) {
                if tell(t("有新版本 ", "Update available ") + next, t("当前版本 ", "Installed version ") + version, action: visit) {
                    NSWorkspace.shared.open(ReleaseCheck.page)
                }
            } else {
                tell(t("暂无更新", "No updates available"), "Display Volume Lab " + version)
            }
        } catch {
            if tell(t("暂时无法检查更新", "Couldn’t check for updates"),
                    t("可以在 GitHub 查看公开版本。", "View releases on GitHub."), action: visit) {
                NSWorkspace.shared.open(ReleaseCheck.page)
            }
        }
    }

    @MainActor private func uninstall() async {
        guard tell(t("卸载显示器音量？", "Uninstall Display Volume Lab?"),
                   t("这会移除所有用户的应用、驱动和后台服务，保留本地设置与备份。完成后请手动重启 Mac。",
                     "This removes the app, driver and services for everyone. Local settings and backups are kept. Restart your Mac afterwards."),
                   action: t("卸载", "Uninstall"), destructive: true) else { return }
        guard await Task.detached(operation: { OutputRoute.safeToRemove() }).value else {
            tell(t("请先切换输出", "Switch outputs first"),
                 t("请将声音和提示音切到其他设备，停止播放，稍后重试。",
                   "Move audio and alerts to another device, stop playback and try again."))
            return
        }
        var error: NSDictionary?
        let script = NSAppleScript(source: Removal.source)
        _ = script?.executeAndReturnError(&error)
        guard script != nil, error == nil else {
            if error?[NSAppleScript.errorNumber] as? Int != -128 {
                tell(t("未能完成卸载", "Uninstall incomplete"),
                     t("请检查管理员权限和安装路径。必要时可重装后重试。",
                       "Check administrator access and install paths. Reinstall if needed and retry."))
            }
            return
        }
        tell(t("已卸载", "Uninstalled"),
             t("请保存工作并重启 Mac，完成驱动卸载。", "Save your work and restart your Mac to unload the driver."))
        NSApplication.shared.terminate(nil)
    }
}
