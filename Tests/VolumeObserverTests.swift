// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// No Core Audio access. Keep removed callbacks to simulate late deliveries.
import AudioToolbox
import CoreAudio

@main
enum VolumeObserverTests {
    @MainActor static func main() async throws {
        var listeners: [VolumeObserver.Change] = []
        var removed: [Int] = []
        var events: [Int] = []
        var observer: VolumeObserver? = VolumeObserver(subscribe: { id, address, callback in
            precondition(id != 0 && address.mScope == kAudioObjectPropertyScopeOutput)
            switch address.mSelector {
            case kAudioDevicePropertyDataSource:
                precondition(id == 6 && address.mElement == 0)
            case kAudioDevicePropertyMute:
                precondition(address.mElement == 0)
                if id == 4 { return nil } // Missing mute listener.
            case kAudioHardwareServiceDeviceProperty_VirtualMainVolume:
                precondition(address.mElement == 0)
                if id == 3 || id == 5 { return nil }
            case kAudioDevicePropertyVolumeScalar:
                precondition(address.mElement <= 2)
                if id == 3 && address.mElement == 0 { return nil } // Stereo channels only.
                if id == 5 && address.mElement != 1 { return nil } // No right channel.
            default: preconditionFailure("Unexpected control")
            }
            let token = listeners.count
            listeners.append(callback)
            return {
                precondition(!removed.contains(token))
                removed.append(token)
            }
        }, fallbackInterval: .milliseconds(30))

        observer?.observe(0) { preconditionFailure() }
        observer?.observe(1) { preconditionFailure() }
        observer?.observe(1) { events.append(1) }
        precondition(listeners.count == 5 && removed.isEmpty)
        for notify in listeners { notify() }
        try await Task.sleep(for: .milliseconds(160))
        precondition(events == [1]) // Coalesced, no fallback polling.

        listeners[0]() // Pending callback must not follow a device change.
        observer?.observe(2) { preconditionFailure() }
        observer?.observe(1) { events.append(2) }
        precondition(listeners.count == 15 && removed.sorted() == Array(0..<10))
        try await Task.sleep(for: .milliseconds(100))
        precondition(events == [1, 2]) // Fresh reading on attachment.
        listeners[0]() // Same ID, old subscription.
        listeners[9]()
        try await Task.sleep(for: .milliseconds(100))
        precondition(events == [1, 2])
        listeners[10]()
        try await Task.sleep(for: .milliseconds(100))
        precondition(events == [1, 2, 2])
        observer?.observe(nil) { preconditionFailure() }
        precondition(removed.count == 15)

        observer?.observe(3) { events.append(3) }
        try await Task.sleep(for: .milliseconds(160))
        precondition(events == [1, 2, 2, 3] && listeners.count == 18)
        for id: UInt32 in [4, 5] {
            observer?.observe(id) { events.append(Int(id)) }
            for _ in 0..<50 where events.filter({ $0 == Int(id) }).count < 2 {
                try await Task.sleep(for: .milliseconds(20))
            }
            precondition(events.suffix(2) == [Int(id), Int(id)])
        }
        observer?.observe(6, virtual: false) { events.append(6) }
        try await Task.sleep(for: .milliseconds(100))
        precondition(events.last != 6)
        listeners.last!()
        try await Task.sleep(for: .milliseconds(110))
        precondition(events.filter { $0 == 6 }.count == 1)
        observer = nil
        precondition(removed.count == listeners.count)
        let before = events
        for notify in listeners { notify() }
        try await Task.sleep(for: .milliseconds(120))
        precondition(events == before)
        print("Volume observer tests passed")
    }
}
