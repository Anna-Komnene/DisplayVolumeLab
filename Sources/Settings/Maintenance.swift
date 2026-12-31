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
    static func newer(_ data: Data, than current: String, candidate: Bool = false) throws -> String? {
        let release = try JSONDecoder().decode(Release.self, from: data)
        let version = String(release.tag_name.dropFirst())
        guard !release.draft, !release.prerelease, release.tag_name.first == "v",
              let remote = components(version), let local = components(current) else {
            throw URLError(.cannotParseResponse)
        }
        return local.lexicographicallyPrecedes(remote) || (candidate && local == remote) ? version : nil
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
        return try newer(data, than: version, candidate: Bundle.main.object(forInfoDictionaryKey: "DVLReleaseChannel") != nil)
    }
}

struct MaintenanceCommands: Commands {
    let canUninstall: Bool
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
            Button(t("卸载 Display Volume…", "Uninstall Display Volume…")) {
                activity.busy = true
                Task { @MainActor in
                    defer { activity.busy = false }
                    await uninstall()
                }
            }.disabled(activity.busy || !canUninstall)
            Divider()
        }
    }

    @MainActor @discardableResult
    private func tell(_ title: String, _ detail: String, action: String? = nil, destructive: Bool = false) -> Bool {
        let dialog = NSAlert()
        dialog.messageText = title
        dialog.informativeText = detail
        if let action {
            let confirm = dialog.addButton(withTitle: action)
            confirm.hasDestructiveAction = destructive
            let cancel = dialog.addButton(withTitle: t("取消", "Cancel"))
            cancel.keyEquivalent = "\u{1b}"
            if destructive {
                dialog.layout()
                confirm.keyEquivalent = ""
                dialog.window.defaultButtonCell = nil
            }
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
                tell(t("暂无更新", "No updates available"), "Display Volume " + version)
            }
        } catch {
            if tell(t("暂时无法检查更新", "Couldn’t check for updates"),
                    t("可以在 GitHub 查看公开版本。", "View releases on GitHub."), action: visit) {
                NSWorkspace.shared.open(ReleaseCheck.page)
            }
        }
    }

    @MainActor private func uninstall() async {
        if RemovalUI.present(.menu) {
            NSApplication.shared.terminate(nil)
        }
    }
}
