// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// In-memory routing fixtures. No Core Audio calls or preferences are used.
private final class Fixture {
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
                                 afterMain: { self.moved = true })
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
        print("PASS 11 simulated route changes, independent alerts, device removal, races and failure handling.")
    }
}
