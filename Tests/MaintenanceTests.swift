// SPDX-License-Identifier: LicenseRef-MITNC-1.1
import Foundation

@main struct MaintenanceTests {
    // Run only the transaction with unprivileged fixtures. No system paths,
    // launchd domains, real notifications, AppleScript or audio devices.
    static func transaction(_ mode: String, expected: Int32) throws {
        let fm = FileManager.default
        let root = fm.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        let base = root.appendingPathComponent("Test Support")
        try fm.createDirectory(at: base, withIntermediateDirectories: true)
        defer { try? fm.removeItem(at: root) }
        let trash = mode.hasPrefix("trash")
        let clear = mode.hasSuffix("clear")
        let files = ["Driver", "Route", "Install", "Relay", "Test Support/RelayService",
                     "Test Support/DisplayWatch", "Test Support/measure05", "Test Support/bench05"]
                    + (trash ? [] : ["Test App"])
        let jobs = ["Route.job", "Relay.job"] + (trash ? [] : ["Install.job"])
        let profiles = ["Test Support/State/profiles-v1", "Test Support/State/target"]
        let untouched = ["Test Support/PreviousBackup", "Test Support/State/OTHER", "Fake Trash App"]
        try fm.createDirectory(at: base.appendingPathComponent("State"), withIntermediateDirectories: true)
        for item in files + jobs + profiles + untouched {
            try Data(item.utf8).write(to: root.appendingPathComponent(item))
        }
        let fixtures = #"""
        set -eu
        PATH=/nonexistent
        app='Test App' drv=Driver base='Test Support' route=Route observer=Install relay=Relay uid=501 key=test
        case "$mode" in trash*) trash=1 ;; *) trash=0 ;; esac
        case "$mode" in *clear) clear=1 ;; *) clear=0 ;; esac
        unlock() { :; }
        forget_package() { :; }
        verify_install() { if [ "$mode" = updated ]; then exit 12; fi; }
        sleep() { :; }
        mktemp() { /usr/bin/mktemp "$@"; }
        rmdir() { /bin/rmdir "$@"; }
        stat() { if [ "$mode" = switched ]; then echo 502; else echo 501; fi; }
        launchctl() {
            name=${2##*.}
            case "$1" in
                print) [ -f "$name.job" ] ;;
                bootout) /bin/mv "$name.job" "$name.stopped" ;;
                bootstrap)
                    if [ ! -e "$3.retry" ]; then : > "$3.retry"; return 1; fi
                    [ -f "$3" ] && /bin/mv "$3.stopped" "$3.job" ;;
                *) exit 60 ;;
            esac
        }
        notifyutil() {
            [ ! -e Route.job ] && [ -e Relay.job ] || return 1
            if [ "$1" = -p ]; then return 0; fi
            case "$mode" in
                busy) echo "test 2" ;;
                timeout) echo "test 0" ;;
                invalid) echo "other 1" ;;
                *) echo "test 1" ;;
            esac
        }
        mv() {
            if [ "$mode" = fail ] && [ "$1" = "$app" ]; then return 42; fi
            if [ "$mode" = trash-fail-clear ] && [ "$1" = "$base/State/target" ]; then return 42; fi
            /bin/mv "$@"
        }
        """#
        let runner = Process()
        runner.executableURL = URL(fileURLWithPath: "/bin/sh")
        runner.arguments = ["-c", fixtures + "\n" + Removal.transaction]
        runner.environment = ["mode": mode]
        runner.currentDirectoryURL = root
        try runner.run()
        runner.waitUntilExit()
        precondition(runner.terminationStatus == expected, "Unexpected result for \(mode)")
        let contents = try fm.contentsOfDirectory(at: base, includingPropertiesForKeys: nil)
        let backups = contents.filter { $0.lastPathComponent.hasPrefix("Uninstalled.") }
        precondition(backups.isEmpty)
        for item in files + jobs {
            let location = root.appendingPathComponent(item)
            precondition(fm.fileExists(atPath: location.path) == (expected != 0))
            if expected != 0 {
                let restored = try Data(contentsOf: location)
                precondition(restored == Data(item.utf8))
            }
        }
        for item in profiles {
            precondition(fm.fileExists(atPath: root.appendingPathComponent(item).path) == (!clear || expected != 0))
        }
        for item in untouched {
            let data = try Data(contentsOf: root.appendingPathComponent(item))
            precondition(data == Data(item.utf8))
        }
        precondition(fm.fileExists(atPath: base.appendingPathComponent("State").path))
    }

    static func main() throws {
        let sample = #"{"tag_name":"v0.10.0","draft":false,"prerelease":false,"html_url":"file:///invalid"}"#
        let newer = try ReleaseCheck.newer(Data(sample.utf8), than: "0.7.0")
        precondition(newer == "0.10.0")
        let stable = try ReleaseCheck.newer(Data(sample.utf8), than: "0.10.0", candidate: true)
        precondition(stable == "0.10.0")
        for current in ["0.10.0", "1.0.0"] {
            let checked = try ReleaseCheck.newer(Data(sample.utf8), than: current)
            precondition(checked == nil)
        }
        for text in ["0.0", "0.7.0-rc", "0.7.0/../", "0.7.00", "0.7.１", "0.+7.0", "0..0", "1000000.0.0"] {
            precondition(ReleaseCheck.components(text) == nil)
        }
        for invalid in [sample.replacingOccurrences(of: "false", with: "true"),
                        sample.replacingOccurrences(of: "v0.10.0", with: "main")] {
            do {
                _ = try ReleaseCheck.newer(Data(invalid.utf8), than: "0.7.0")
                fatalError("Unexpected release accepted")
            } catch {}
        }
        precondition(Removal.script.contains("app='/Applications/Display Volume.app'") &&
                     Removal.script.contains("local.displayvolumelab.Settings"))
        precondition(!Removal.script.contains("killall") && !Removal.script.contains("sudo") &&
                     !Removal.script.contains(".Trash") && Removal.script.contains("verify_install"))
        let parser = Process()
        parser.executableURL = URL(fileURLWithPath: "/bin/sh")
        parser.arguments = ["-n", "-c", Removal.script]
        try parser.run()
        parser.waitUntilExit()
        precondition(parser.terminationStatus == 0)
        for mode in ["busy", "timeout", "invalid", "switched"] {
            try transaction(mode, expected: 11)
        }
        try transaction("fail", expected: 42)
        try transaction("updated", expected: 12)
        try transaction("trash-fail-clear", expected: 42)
        try transaction("trash", expected: 0)
        try transaction("trash-clear", expected: 0)
        try transaction("ok-clear", expected: 0)
        try transaction("ok", expected: 0)
        print("PASS release parsing, removal preflight, post-authorization checks and rollback in temporary fixtures.")
    }
}
