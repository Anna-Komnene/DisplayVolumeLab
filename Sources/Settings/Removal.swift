// SPDX-License-Identifier: LicenseRef-MITNC-1.1
import AppKit
import notify

enum RemovalOrigin: Sendable {
    case menu
    #if DVL_WATCH
    case trash(Int32, Int32)
    #endif

    var inTrash: Bool {
        if case .menu = self { return false }
        return true
    }
    func valid(locked: Bool = false) -> Bool {
        switch self {
        case .menu: return Bundle.main.bundlePath == "/Applications/Display Volume.app"
        #if DVL_WATCH
        case .trash(let app, let binary): return DVLInTrash(app, binary, locked)
        #endif
        }
    }
}

enum Removal {
    // Literal paths only. Never run a script from an app resource, a writable
    // directory or a release response as root. Never follow the app into Trash.
    static let script = #"""
    set -eu
    PATH=/usr/bin:/bin:/usr/sbin:/sbin
    export PATH
    umask 077
    app='/Applications/Display Volume.app'
    drv='/Library/Audio/Plug-Ins/HAL/DisplayVolumeLab.driver'
    base='/Library/Application Support/DisplayVolumeLab'
    route='/Library/LaunchAgents/local.displayvolumelab.Route.plist'
    observer='/Library/LaunchAgents/local.displayvolumelab.Install.plist'
    relay='/Library/LaunchDaemons/local.displayvolumelab.Relay.plist'
    lock='/private/var/run/local.displayvolumelab.maintenance'
    [ "$(id -u)" = 0 ]
    trash=$3
    clear=$4
    generation=$5
    uid=$(stat -f %u /dev/console)
    [ "$uid" -ge 500 ] && [ "$uid" = "$1" ] || exit 11
    key=$2
    mkdir -m 700 "$lock" || exit 12
    unlock() {
        /bin/unlink "$lock/uninstall" 2>/dev/null || :
        rmdir "$lock" 2>/dev/null || :
    }
    trap unlock EXIT
    : > "$lock/uninstall"
    for item in "$drv" "$base" "$route" "$observer" "$relay" "$base/RelayService" "$base/DisplayWatch" "$base/measure05" "$base/bench05"; do
        [ ! -L "$item" ] && [ "$(stat -f %u "$item")" = 0 ] || exit 10
    done
    forget_package() {
        pkgutil --forget local.displayvolumelab.pkg >/dev/null 2>&1 || :
    }
    verify_install() {
        [ "$(stat -f '%d:%i' "$base/DisplayWatch")" = "$generation" ] || exit 12
        if [ "$trash" = 1 ]; then
            [ ! -e "$app" ] && [ ! -L "$app" ] || exit 12
        else
            [ ! -L "$app" ] && [ "$(stat -f '%u:%i' "$app")" = "0:$expectedApp" ] || exit 12
        fi
    }
    expectedApp=$6
    verify_install
    if [ "$trash" = 0 ]; then
        [ "$(plutil -extract CFBundleIdentifier raw -o - "$app/Contents/Info.plist")" = local.displayvolumelab.Settings ]
        codesign --verify --strict -R '=identifier "local.displayvolumelab.Settings"' "$app"
    fi
    codesign --verify --strict -R '=identifier "local.displayvolumelab.Audio.AudioServerPlugIn"' "$drv"
    [ "$(plutil -extract CFBundleIdentifier raw -o - "$drv/Contents/Info.plist")" = local.displayvolumelab.Audio.AudioServerPlugIn ]
    [ "$(plutil -extract Label raw -o - "$route")" = local.displayvolumelab.Route ]
    [ "$(plutil -extract Label raw -o - "$observer")" = local.displayvolumelab.Install ]
    [ "$(plutil -extract Label raw -o - "$relay")" = local.displayvolumelab.Relay ]
    if [ "$clear" = 1 ]; then
        [ -d "$base/State" ] && [ ! -L "$base/State" ] || exit 10
        [ "$(stat -f %Su "$base/State")" = _coreaudiod ] || exit 10
    fi
    """# + "\n" + transaction

    // The tests run only this part with temporary paths and fake jobs.
    static let transaction = #"""
    routeJob="gui/$uid/local.displayvolumelab.Route"
    observerJob="gui/$uid/local.displayvolumelab.Install"
    relayJob=system/local.displayvolumelab.Relay
    stoppedRoute=0
    stoppedRelay=0
    stoppedObserver=0
    dest=$(mktemp -d "$base/Uninstalled.XXXXXXXX")
    transfer() {
        for item in "$route" "$observer" "$relay" "$base/RelayService" "$base/DisplayWatch" "$base/measure05" "$base/bench05" "$drv" "$app" "$base/State/profiles-v1" "$base/State/target"; do
            case "$item" in
                "$drv") backup="$dest/Audio.driver.backup" ;;
                "$app") [ "$trash" = 0 ] || continue; backup="$dest/Settings.app.backup" ;;
                "$base/State/"*)
                    [ "$clear" = 1 ] || continue
                    if [ "$1" = backup ]; then
                        [ -e "$item" ] || continue
                        [ -f "$item" ] && [ ! -L "$item" ] || exit 10
                    fi
                    backup="$dest/${item##*/}" ;;
                *) backup="$dest/${item##*/}" ;;
            esac
            if [ "$1" = backup ]; then
                mv "$item" "$backup"
            elif [ -e "$backup" ] && [ ! -e "$item" ] && [ ! -L "$item" ]; then
                mv -n "$backup" "$item"
            fi
        done
    }
    restart_job() {
        for delay in 0 0.25 0.5 1; do
            sleep "$delay"
            launchctl bootstrap "$1" "$2" && return
        done
        result=1
    }
    rollback() {
        result=$?
        set +e
        transfer restore
        [ "$stoppedRelay" = 0 ] || restart_job system "$relay"
        [ "$stoppedRoute" = 0 ] || restart_job "gui/$uid" "$route"
        [ "$stoppedObserver" = 0 ] || restart_job "gui/$uid" "$observer"
        rmdir "$dest" 2>/dev/null
        unlock
        exit "$result"
    }
    trap rollback EXIT
    trap 'exit 1' HUP INT TERM
    stop_job() {
        launchctl bootout "$1" || ! launchctl print "$1" >/dev/null 2>&1
        count=0
        while launchctl print "$1" >/dev/null 2>&1; do
            count=$((count+1))
            [ "$count" -le 30 ] || exit 1
            sleep 0.1
        done
    }
    if launchctl print "$routeJob" >/dev/null 2>&1; then
        stoppedRoute=1
        stop_job "$routeJob"
    fi
    if [ "$trash" = 0 ] && launchctl print "$observerJob" >/dev/null 2>&1; then
        stoppedObserver=1
        stop_job "$observerJob"
    fi
    # Authorization can take minutes. Ask the original app to recheck its
    # session and audio use now, while automatic switching is suspended.
    notifyutil -p "$key" || exit 11
    count=0
    while :; do
        answer=$(notifyutil -q -g "$key") || exit 11
        case "$answer" in
            1|"$key 1") break ;;
            0|"$key 0") count=$((count+1)) ;;
            *) exit 11 ;;
        esac
        [ "$count" -le 100 ] || exit 11
        sleep 0.1
    done
    [ "$(stat -f %u /dev/console)" = "$uid" ] || exit 11
    verify_install
    if launchctl print "$relayJob" >/dev/null 2>&1; then
        stoppedRelay=1
        stop_job "$relayJob"
    fi
    verify_install
    transfer backup
    trap - EXIT HUP INT TERM
    trap unlock EXIT
    # Only this transaction's private staging directory. Leave old backups,
    # unknown files, other users' Trash and unrelated preferences untouched.
    case "$dest" in
        "$base"/Uninstalled.????????) [ -d "$dest" ] && [ ! -L "$dest" ] || exit 13 ;;
        *) exit 13 ;;
    esac
    /bin/rm -rf "$dest" || exit 13
    if [ "$clear" = 1 ]; then rmdir "$base/State" 2>/dev/null || :; fi
    forget_package
    unlock
    trap - EXIT
    """#

    // Restricted to the serial responder queue. No role changes on cancel.
    final class Approval: @unchecked Sendable {
        let queue = DispatchQueue(label: "local.displayvolumelab.remove", qos: .userInitiated)
        var closed = false, applied = false
        var reason: String?
        func answer(_ token: Int32, origin: RemovalOrigin, plan: RemovalRoute.Plan) {
            guard !closed, !applied else { return }
            do {
                guard origin.valid(locked: true) else { throw RemovalRoute.Failure.changed }
                try RemovalRoute.apply(plan)
                applied = true
                guard origin.valid(locked: true), OutputRoute.safeToRemove() else {
                    throw RemovalRoute.Failure.changed
                }
                _ = notify_set_state(token, 1)
            } catch {
                reason = error.localizedDescription
                _ = notify_set_state(token, 2)
            }
        }
    }

    struct Outcome {
        let code: Int
        var reason: String? = nil
    }
    @MainActor static func run(_ origin: RemovalOrigin, plan: RemovalRoute.Plan, clear: Bool) -> Outcome {
        let key = "local.displayvolumelab.remove." + UUID().uuidString
        var watcher = stat(), app = stat()
        guard origin.valid(),
              lstat("/Library/Application Support/DisplayVolumeLab/DisplayWatch", &watcher) == 0,
              origin.inTrash || lstat("/Applications/Display Volume.app", &app) == 0 else {
            return Outcome(code: 12)
        }
        var token: Int32 = -1
        let approval = Approval()
        guard notify_register_dispatch(key, &token, approval.queue, { token in
            approval.answer(token, origin: origin, plan: plan)
        }) == NOTIFY_STATUS_OK else { return Outcome(code: 1) }
        defer { _ = notify_cancel(token) }
        let options = "\(origin.inTrash ? 1 : 0) \(clear ? 1 : 0) \(watcher.st_dev):\(watcher.st_ino) \(app.st_ino)"
        let command = "set -- \(getuid()) \(key) \(options)\n" + script
        let literal = command.replacingOccurrences(of: "\\", with: "\\\\")
                            .replacingOccurrences(of: "\"", with: "\\\"")
        let prompt = RemovalUI.t("移除 Display Volume 音频驱动和后台服务。", "Remove the Display Volume audio driver and background services.")
        guard let action = NSAppleScript(source: "do shell script \"\(literal)\" with prompt \"\(prompt)\" with administrator privileges") else {
            return Outcome(code: 1)
        }
        var error: NSDictionary?
        _ = action.executeAndReturnError(&error)
        let code = error.map { $0[NSAppleScript.errorNumber] as? Int ?? 1 } ?? 0
        return approval.queue.sync {
            approval.closed = true
            if approval.applied && code != 0 && code != 13 {
                RemovalRoute.rollback(plan)
            }
            return Outcome(code: code, reason: approval.reason)
        }
    }
}

@MainActor enum RemovalUI {
    static func t(_ zh: String, _ en: String) -> String {
        Locale.preferredLanguages.first?.hasPrefix("zh") == true ? zh : en
    }
    static func message(_ plan: RemovalRoute.Plan) -> String {
        var lines = [String]()
        if let name = plan.destinationName {
            if plan.alertsOnly {
                lines.append(t("提示音将改由「\(name)」播放。", "Alerts will play through \(name)."))
            } else if plan.moveAlerts {
                lines.append(t("声音和提示音将切换到「\(name)」。", "Audio and alerts will switch to \(name)."))
            } else {
                lines.append(t("声音将切换到「\(name)」。", "Audio will switch to \(name)."))
            }
        }
        lines.append(t("将为这台 Mac 的所有用户移除驱动和后台服务。",
                       "The driver and background services will be removed for all users of this Mac."))
        return lines.joined(separator: "\n")
    }

    private static func show(_ alert: NSAlert, _ origin: RemovalOrigin) -> Bool {
        guard origin.valid() else { return false }
        #if DVL_WATCH
        var watch: DispatchSourceFileSystemObject?
        if case let .trash(fd, _) = origin {
            watch = DispatchSource.makeFileSystemObjectSource(fileDescriptor: fd,
                          eventMask: [.rename, .delete, .revoke], queue: .main)
            watch?.setEventHandler {
                if !origin.valid() && NSApp.modalWindow === alert.window { NSApp.abortModal() }
            }
            watch?.resume()
            alert.window.level = .floating
            NSApp.activate()
        }
        defer { watch?.cancel() }
        #endif
        return alert.runModal() == .alertFirstButtonReturn && origin.valid()
    }

    static func present(_ origin: RemovalOrigin) -> Bool {
        while origin.valid() {
            let plan: RemovalRoute.Plan
            do {
                plan = try RemovalRoute.plan()
            } catch {
                let alert = NSAlert()
                alert.messageText = t("暂时无法移除 Display Volume", "Can’t remove Display Volume yet")
                alert.informativeText = error.localizedDescription
                alert.addButton(withTitle: t("重试", "Try Again"))
                alert.addButton(withTitle: t("取消", "Cancel")).keyEquivalent = "\u{1b}"
                guard show(alert, origin) else { return false }
                continue
            }
            let alert = NSAlert()
            alert.messageText = origin.inTrash
                ? t("同时移除 Display Volume 的音频驱动？", "Remove the Display Volume audio driver too?")
                : t("卸载 Display Volume？", "Uninstall Display Volume?")
            alert.informativeText = message(plan)
            let clear = NSButton(checkboxWithTitle: t("同时删除已保存的显示器设置", "Also delete saved display settings"),
                                 target: nil, action: nil)
            clear.sizeToFit()
            alert.accessoryView = clear
            let confirm = alert.addButton(withTitle: origin.inTrash ? t("移除", "Remove") : t("卸载", "Uninstall"))
            confirm.hasDestructiveAction = true
            alert.addButton(withTitle: t("取消", "Cancel")).keyEquivalent = "\u{1b}"
            alert.layout()
            confirm.keyEquivalent = ""
            alert.window.defaultButtonCell = nil
            guard show(alert, origin) else { return false }
            let outcome = Removal.run(origin, plan: plan, clear: clear.state == .on)
            switch outcome.code {
            case -128: return false
            case 0, 13:
                try? RouteHistory.store(nil)
                if !origin.inTrash || outcome.code == 13 {
                    let done = NSAlert()
                    done.messageText = t("已移除 Display Volume", "Display Volume removed")
                    done.informativeText = outcome.code == 13
                        ? t("未能清理临时备份。", "Temporary backup files could not be removed.")
                        : t("如果声音设置中仍显示此设备，请重启 Mac。", "If the device is still listed in Sound settings, restart your Mac.")
                    done.runModal()
                }
                return true
            default:
                let error = NSAlert()
                error.messageText = t("未能完成移除", "Couldn’t finish removing Display Volume")
                error.informativeText = outcome.reason ?? (outcome.code == 12
                    ? t("安装状态已变化。请等待安装完成。", "The installation changed. Wait for it to finish.")
                    : t("请重试。若仍未成功，请重新安装后再卸载。", "Try again. If needed, reinstall and try again."))
                error.addButton(withTitle: t("重试", "Try Again"))
                error.addButton(withTitle: t("取消", "Cancel")).keyEquivalent = "\u{1b}"
                if !show(error, origin) { return false }
            }
        }
        return false
    }
}

#if DVL_WATCH
// Called on DisplayWatch's initial thread only after a verified move.
@_cdecl("DVLConfirmRemoval")
func confirmRemoval(_ app: Int32, _ binary: Int32) -> Int32 {
    MainActor.assumeIsolated {
        autoreleasepool {
            let agent = NSApplication.shared
            agent.setActivationPolicy(.accessory)
            return RemovalUI.present(.trash(app, binary)) ? 1 : 0
        }
    }
}
#endif
