// SPDX-License-Identifier: LicenseRef-MITNC-1.1
import AudioToolbox
import CoreAudio
import Dispatch

// Watch levels on the virtual output and source changes on other outputs. The
// callback requests a fresh reading; notifications never supply a level.
@MainActor
final class VolumeObserver {
    typealias Change = @MainActor @Sendable () -> Void
    typealias Subscribe = (AudioDeviceID, AudioObjectPropertyAddress, @escaping Change) -> (() -> Void)?

    private final class Listener {
        let detach: () -> Void
        init(_ detach: @escaping () -> Void) { self.detach = detach }
        deinit { detach() }
    }

    private let subscribe: Subscribe
    private let fallbackInterval: Duration
    private var device: AudioDeviceID?
    private var watchingVolume = false
    private var listeners: [Listener] = []
    private var onChange: (@MainActor () -> Void)?
    private var pending: Task<Void, Never>?
    private var fallback: Task<Void, Never>?
    private var generation = 0

    init(subscribe: @escaping Subscribe = VolumeObserver.listen, fallbackInterval: Duration = .seconds(1)) {
        self.subscribe = subscribe
        self.fallbackInterval = fallbackInterval
    }

    deinit {
        pending?.cancel()
        fallback?.cancel()
    }

    func observe(_ id: AudioDeviceID?, virtual: Bool = true, onChange: @escaping @MainActor () -> Void) {
        let next = id == kAudioObjectUnknown ? nil : id
        self.onChange = next == nil ? nil : onChange
        guard next != device || virtual != watchingVolume else { return }
        watchingVolume = virtual
        generation += 1
        device = next
        pending?.cancel()
        pending = nil
        fallback?.cancel()
        fallback = nil
        listeners.removeAll()
        guard let next else { return }

        // One adjustment can notify the main control and both channels.
        // Keep the first deadline so dragging a slider updates continuously.
        let changed: Change = { [weak self, generation] in
            guard let self, self.generation == generation, self.pending == nil else { return }
            self.pending = Task { [weak self] in
                do { try await Task.sleep(for: .milliseconds(40)) } catch { return }
                guard let self, self.generation == generation else { return }
                self.pending = nil
                self.onChange?()
            }
        }
        func watch(_ selector: AudioObjectPropertySelector, _ element: UInt32 = kAudioObjectPropertyElementMain) -> Bool {
            let address = AudioObjectPropertyAddress(mSelector: selector, mScope: kAudioObjectPropertyScopeOutput,
                                                     mElement: element)
            guard let detach = subscribe(next, address, changed) else { return false }
            listeners.append(Listener(detach))
            return true
        }
        if !virtual {
            // A built-in headphone jack can share the speaker UID. Other
            // transports may not offer this property and need no polling.
            _ = watch(kAudioDevicePropertyDataSource)
            return
        }
        let mute = watch(kAudioDevicePropertyMute)
        let main = watch(kAudioDevicePropertyVolumeScalar)
        let virtual = watch(kAudioHardwareServiceDeviceProperty_VirtualMainVolume)
        let left = watch(kAudioDevicePropertyVolumeScalar, 1)
        let right = watch(kAudioDevicePropertyVolumeScalar, 2)
        // Close the gap between the first route read and listener registration.
        changed()
        if !mute || !(main || virtual || (left && right)) {
            fallback = Task { [fallbackInterval] in
                while !Task.isCancelled {
                    do { try await Task.sleep(for: fallbackInterval) } catch { return }
                    changed()
                }
            }
        }
    }

    private nonisolated static func listen(_ id: AudioDeviceID, _ property: AudioObjectPropertyAddress,
                                           _ changed: @escaping Change) -> (() -> Void)? {
        var address = property
        // Retain one ObjC block. Bridging a Swift closure separately at add
        // and remove can supply Core Audio with two different identities.
        typealias Block = @convention(block) (UInt32, UnsafePointer<AudioObjectPropertyAddress>) -> Void
        typealias Register = @convention(c) (AudioObjectID, UnsafePointer<AudioObjectPropertyAddress>,
                                             DispatchQueue?, @escaping Block) -> OSStatus
        let add: Register = AudioObjectAddPropertyListenerBlock
        let remove: Register = AudioObjectRemovePropertyListenerBlock
        let listener: Block = { _, _ in
            Task { @MainActor in changed() }
        }
        guard AudioObjectHasProperty(id, &address),
              add(id, &address, .main, listener) == noErr else { return nil }
        return {
            _ = remove(id, &address, .main, listener)
        }
    }
}
