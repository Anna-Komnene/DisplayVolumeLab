// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// In-memory fixtures only. Never change the actual system roles or device state.
import Foundation

private final class Fixture {
    typealias Destination = RemovalRoute.Destination
    typealias Role = RouteChange.Role
    var foreground = true
    var lookup: UInt32? = 1
    var main: UInt32 = 1
    var alerts: UInt32 = 1
    var busy = Set<UInt32>()
    var writes: [String] = []
    var rejectAlerts = false
    var session = RouteSession("version=1.0.0,published=yes,available=yes,targetID=25,routeEpoch=55")
    var history: RouteHistory? = RouteHistory(uid: "headset", followed: true, epoch: 55)
    var outputs: [Destination] = [device(2, "speaker", builtIn: true), device(3, "headset")]
    var afterMain: (Fixture) -> Void = { _ in }
    static func device(_ id: UInt32, _ uid: String, builtIn: Bool = false,
                       acceptsAlerts: Bool = true, source: UInt32 = 1) -> Destination {
        Destination(id: id, uid: Data(uid.utf8), name: uid, builtIn: builtIn,
                    acceptsAlerts: acceptsAlerts, source: source)
    }

    var io: RemovalRoute.IO {
        let change = RouteChange(read: { $0 == .main ? self.main : self.alerts },
                                 write: { role, id in
            if role == .alerts && self.rejectAlerts { return false }
            self.writes.append((role == .main ? "main" : "alerts") + String(id))
            if role == .main {
                self.main = id
                self.afterMain(self)
            } else { self.alerts = id }
            return true
        }, pause: {})
        return RemovalRoute.IO(foreground: { self.foreground }, lookup: { self.lookup },
            uid: { $0 == 1 ? OutputRoute.virtualUID : "device-\($0)" }, stopped: { !self.busy.contains($0) },
            session: { $0 == 1 ? self.session : nil }, previous: { _ in self.history },
            candidates: { self.outputs }, change: change)
    }
}

@main private enum RemovalRouteTests {
    static func rejects(_ failure: RemovalRoute.Failure, _ action: () throws -> Void) {
        do { try action(); fatalError("Should have refused a stale or unsafe audio change") }
        catch let actual as RemovalRoute.Failure { precondition(actual == failure) }
        catch { fatalError("Unexpected error \(error)") }
    }

    static func main() throws {
        let linked = Fixture()
        let next = try linked.io.plan()
        precondition(next.destinationName == "headset" && next.moveAlerts && !next.alertsOnly)
        precondition(linked.writes.isEmpty)
        try linked.io.apply(next)
        precondition(linked.writes == ["main3", "alerts3"])
        linked.io.rollback(next)
        precondition(linked.writes == ["main3", "alerts3", "main1", "alerts1"])
        let coupled = Fixture()
        coupled.afterMain = { $0.alerts = $0.main }
        try coupled.io.apply(next)
        coupled.io.rollback(next)
        precondition(coupled.writes == ["main3", "main1"])

        // No change to independently selected audio or alert outputs.
        let separate = Fixture()
        separate.alerts = 8
        let audio = try separate.io.plan()
        precondition(!audio.moveAlerts && !audio.alertsOnly)
        try separate.io.apply(audio)
        separate.io.rollback(audio)
        precondition(separate.alerts == 8 && separate.writes == ["main3", "main1"])
        let system = Fixture()
        system.main = 2
        let alerts = try system.io.plan()
        precondition(alerts.alertsOnly && alerts.destinationName == "speaker")
        try system.io.apply(alerts)
        system.io.rollback(alerts)
        precondition(system.main == 2 && system.writes == ["alerts2", "alerts1"])
        for virtual: UInt32 in [0, 1] {
            let noChange = Fixture()
            noChange.main = 4
            noChange.alerts = 5
            noChange.lookup = virtual
            let noOp = try noChange.io.plan()
            precondition(noOp.destinationName == nil)
            try noChange.io.apply(noOp)
            noChange.io.rollback(noOp)
            precondition(noChange.writes.isEmpty)
        }

        // No trusted history. Only a unique, usable built-in output is proposed.
        let fallback = Fixture()
        for record in [nil, RouteHistory(uid: "headset", followed: true, epoch: 34),
                       RouteHistory(uid: "unplugged", followed: true, epoch: 55)] {
            fallback.history = record
            let selected = try fallback.io.plan()
            precondition(selected.destinationName == "speaker")
        }
        fallback.outputs.append(Fixture.device(4, "headphones", builtIn: true))
        rejects(.manual) { _ = try fallback.io.plan() }
        fallback.outputs = [Fixture.device(2, "speaker", builtIn: true, acceptsAlerts: false)]
        rejects(.manual) { _ = try fallback.io.plan() }
        fallback.outputs = []
        rejects(.manual) { _ = try fallback.io.plan() }

        let playing = Fixture()
        playing.busy = [1]
        rejects(.busy) { _ = try playing.io.plan() }
        let missing = Fixture()
        missing.lookup = 0 // Competing HAL resolution still names the virtual device.
        rejects(.changed) { _ = try missing.io.plan() }
        let changed: [(Fixture) -> Void] = [
            { $0.foreground = false }, { $0.lookup = nil }, { $0.lookup = 28 },
            { $0.main = 7 }, { $0.alerts = 8 }, { $0.session = nil },
            { $0.session = RouteSession("version=1.0.0,published=yes,available=yes,targetID=25,routeEpoch=56") },
            { $0.outputs.removeLast() },
            { $0.outputs[1] = Fixture.device(3, "headset", source: 2) },
            { $0.outputs[1] = Fixture.device(3, "replacement") },
            { $0.outputs[1] = Fixture.device(9, "headset") }
        ]
        for alter in changed {
            let fixture = Fixture()
            let plan = try fixture.io.plan()
            alter(fixture)
            rejects(.changed) { try fixture.io.apply(plan) }
            precondition(fixture.writes.isEmpty)
            let restore = Fixture()
            try restore.io.apply(next)
            alter(restore)
            restore.io.rollback(next)
            precondition(restore.writes == ["main3", "alerts3"])
        }

        let late = Fixture()
        let pending = try late.io.plan()
        late.busy = [1]
        rejects(.busy) { try late.io.apply(pending) }
        precondition(late.writes.isEmpty)
        let resumed = Fixture()
        try resumed.io.apply(next)
        resumed.busy = [3]
        resumed.io.rollback(next)
        precondition(resumed.writes == ["main3", "alerts3"])

        let manual = Fixture()
        manual.afterMain = { $0.alerts = 9 }
        rejects(.changed) { try manual.io.apply(next) }
        precondition(manual.alerts == 9 && manual.writes == ["main3"])
        let rejected = Fixture()
        rejected.rejectAlerts = true
        rejects(.changed) { try rejected.io.apply(next) }
        precondition(rejected.writes == ["main3", "main1"])
        let started = Fixture()
        started.afterMain = { $0.busy = [1] }
        rejects(.busy) { try started.io.apply(next) }
        precondition(started.writes == ["main3"])
        print("PASS removal output and alert routing, shared jack, foreground, replay, stale session and rollback.")
    }
}
