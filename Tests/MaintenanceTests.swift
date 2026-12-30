// SPDX-License-Identifier: LicenseRef-MITNC-1.1
import Foundation

@main struct MaintenanceTests {
    static func main() throws {
        let sample = #"{"tag_name":"v0.10.0","draft":false,"prerelease":false,"html_url":"file:///invalid"}"#
        let newer = try ReleaseCheck.newer(Data(sample.utf8), than: "0.7.0")
        precondition(newer == "0.10.0")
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
        precondition(!Removal.script.contains("rm ") && !Removal.script.contains("killall") &&
                     !Removal.script.contains("/State") && !Removal.script.contains("sudo"))
        let parser = Process()
        parser.executableURL = URL(fileURLWithPath: "/bin/sh")
        parser.arguments = ["-n", "-c", Removal.script]
        try parser.run()
        parser.waitUntilExit()
        precondition(parser.terminationStatus == 0)
        print("PASS release parsing, stable versions, fixed removal paths and shell syntax (no execution).")
    }
}
