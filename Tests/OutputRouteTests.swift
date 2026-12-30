// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// In-memory routing fixtures. No Core Audio calls or preferences are used.
import Foundation

private final class Fixture {
    var followed: Bool?
    var main: UInt32 = 1
    var alerts: UInt32 = 1
    var moved = false
    var writes = [RouteChange.Role]()
    var accepted = true
    var valid = true
    var pending = false
    var afterWrite: (Fixture) -> Void = { _ in }

    func apply(follow: Bool = true) -> Bool {
        let transaction = RouteChange(read: { role in
            role == .main ? self.main : self.alerts
        }, write: { role, id in
            self.writes.append(role)
            guard self.accepted else { return false }
            if role == .main {
                if !self.pending { self.main = id }
                self.afterWrite(self)
            } else {
                self.alerts = id
            }
            return true
        }, pause: {
            if self.pending { self.main = 2 }
        })
        do {
            try transaction.move(from: 1, to: 2, follow: follow, valid: { self.valid },
                                 afterMain: { self.moved = true; self.followed = $0 })
            return true
        } catch {
            return false
        }
    }
}

@main private enum OutputRouteTests {
    static func main() {
        let normal = Fixture()
        precondition(normal.apply() && normal.main == 2 && normal.alerts == 2 && normal.moved)
        let distinct = Fixture()
        distinct.alerts = 3
        precondition(distinct.apply() && distinct.alerts == 3 && distinct.writes == [.main])
        let restore = Fixture()
        precondition(restore.apply(follow: false) && restore.alerts == 1)
        let coupled = Fixture()
        coupled.afterWrite = { $0.alerts = 2 }
        precondition(coupled.apply() && coupled.writes == [.main])
        let manual = Fixture()
        manual.afterWrite = { $0.alerts = 3 }
        precondition(manual.apply() && manual.alerts == 3 && manual.writes == [.main])
        let changedBefore = Fixture()
        changedBefore.main = 4
        precondition(!changedBefore.apply() && changedBefore.writes.isEmpty)
        let changedDuring = Fixture()
        changedDuring.afterWrite = { $0.main = 4 }
        precondition(!changedDuring.apply() && !changedDuring.moved && changedDuring.writes == [.main])
        let offline = Fixture()
        offline.valid = false
        precondition(!offline.apply() && offline.writes.isEmpty)
        let rejected = Fixture()
        rejected.accepted = false
        precondition(!rejected.apply() && !rejected.moved && rejected.writes == [.main])
        let deferred = Fixture()
        deferred.pending = true
        precondition(deferred.apply() && deferred.moved && deferred.alerts == 2)
        let partial = Fixture()
        partial.afterWrite = { $0.accepted = false }
        precondition(!partial.apply() && partial.moved && partial.main == 2 && partial.alerts == 1)
        precondition(normal.followed == true && coupled.followed == true)
        precondition(distinct.followed == false && manual.followed == false && partial.followed == false)
        let expired = Fixture()
        expired.afterWrite = { $0.valid = false }
        precondition(!expired.apply() && !expired.moved && expired.writes == [.main])
        print("PASS 12 simulated route changes, independent alerts, device removal, races and failure handling.")

        // A name shared by two displays is irrelevant. The selected device can
        // have a different local number after a restart or in another process.
        let challenge = "000102030405060708090a0b0c0d0e0f"
        let key = "17695db69ba8fcfa754396bf42b35e9df24d585ed78bff2b668ab2c585f93164"
        let match = DisplayMatch(key: key, challenge: challenge)!
        let a = "fixture:displayA", b = "fixture:displayB"
        precondition(match.resolve([(42, a), (9, b)])?.id == 42)
        precondition(match.resolve([(42, b), (9, a)])?.id == 9)
        precondition(match.resolve([(42, a), (9, a)]) == nil)
        precondition(match.resolve([(42, b)]) == nil)
        precondition(match.resolve([(0, a)]) == nil)
        precondition(DisplayMatch(key: key, challenge: String(repeating: "0", count: 32))!
            .resolve([(9, a)]) == nil)
        precondition(DisplayMatch(key: key + "1", challenge: challenge) == nil)
        precondition(DisplayMatch(key: key, challenge: "+" + challenge.dropFirst()) == nil)
        let unicode = DisplayMatch(key: "f3e49ee3dac44950bd5ddc7413f538612ad4d4100d98a241e209ab8569368744",
                                   challenge: challenge)!
        precondition(unicode.resolve([(12, "样例屏幕")])?.id == 12)
        let status = "published=yes,available=yes,version=0.7.0,targetID=91,routeEpoch="
        precondition(RouteSession(status.replacingOccurrences(of: "0.7.0", with: "0.6.2") + "17") == nil)
        let first = RouteSession(status + "17")!
        let second = RouteSession(status + "18")!
        precondition(first.relayID == 91 && first.epoch == 17)
        precondition(RouteSession(status + "0") == nil)
        precondition(RouteSession(status + "17,targetID=91") == nil)
        precondition(RouteSession(status.replacingOccurrences(of: "yes", with: "no") + "17") == nil)
        // Same fixture as RoutePolicyTests.cpp: an automatically saved UID,
        // including JSON escapes, is reversible only for the current attach.
        let history = Data(#"{"uid":"screen\"\\\u000a","followed":true,"epoch":17}"#.utf8)
        let saved = RouteHistory.decode(history, for: first)
        precondition(saved == RouteHistory(uid: "screen\"\\\n", followed: true, epoch: 17))
        precondition(RouteHistory.decode(history, for: second) == nil)
        let new = RouteHistory(uid: "fixture:headphones", followed: false, epoch: 18)
        let fresh = try! JSONEncoder().encode(new)
        precondition(RouteHistory.decode(fresh, for: second) == new)
        precondition(RouteHistory.decode(fresh, for: first) == nil)
        for uid in ["", "a\0b", OutputRoute.virtualUID] {
            let bad = try! JSONEncoder().encode(RouteHistory(uid: uid, followed: true, epoch: 18))
            precondition(RouteHistory.decode(bad, for: second) == nil)
        }
        let legacy = Data(#"{"uid":"fixture:old","followed":true}"#.utf8)
        precondition(RouteHistory.decode(legacy, for: first) == nil)
        print("PASS cross-process display identity, duplicate UIDs and session-bound undo after reconnect.")
    }
}
