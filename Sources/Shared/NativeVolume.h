// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Read-only capability discovery for physical outputs. Control thread only.
#pragma once
#include <CoreAudio/CoreAudio.h>
#include <AudioToolbox/AudioHardwareService.h>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace mi {
// Only fixed is a positive indication that software attenuation is needed.
enum class VolumeSupport { native, fixed, unknown };

namespace volume_detail {
using Address = AudioObjectPropertyAddress;
inline constexpr auto global = kAudioObjectPropertyScopeGlobal;
inline constexpr auto output = kAudioObjectPropertyScopeOutput;
inline constexpr UInt32 mainElement = kAudioObjectPropertyElementMain;

struct HAL {
    bool has(AudioObjectID id, Address a) const { return AudioObjectHasProperty(id, &a); }
    bool writable(AudioObjectID id, Address a, Boolean &value) const {
        return AudioObjectIsPropertySettable(id, &a, &value) == noErr;
    }
    bool size(AudioObjectID id, Address a, UInt32 &bytes) const {
        return AudioObjectGetPropertyDataSize(id, &a, 0, nullptr, &bytes) == noErr;
    }
    bool read(AudioObjectID id, Address a, UInt32 bytes, void *data) const {
        UInt32 actual = bytes;
        return AudioObjectGetPropertyData(id, &a, 0, nullptr, &actual, data) == noErr && actual == bytes;
    }
};

// Stream configuration is a variable-sized AudioBufferList. Bound both the
// allocation and the number of per-channel HAL queries, including split PCM.
template <class Reader>
UInt32 outputChannels(AudioDeviceID device, const Reader &hal) {
    constexpr UInt32 limit = 64;
    constexpr auto start = offsetof(AudioBufferList, mBuffers);
    alignas(AudioBufferList) std::array<std::byte, start + limit * sizeof(AudioBuffer)> data{};
    Address a{kAudioDevicePropertyStreamConfiguration, output, mainElement};
    UInt32 bytes = 0, count = 0, channels = 0;
    if (!hal.size(device, a, bytes) || bytes < start || bytes > data.size() ||
        !hal.read(device, a, bytes, data.data()))
        return 0;
    std::memcpy(&count, data.data(), sizeof(count));
    if (count > limit || bytes != start + count * sizeof(AudioBuffer))
        return 0;
    for (UInt32 i = 0; i < count; ++i) {
        AudioBuffer buffer{};
        std::memcpy(&buffer, data.data() + start + i * sizeof(AudioBuffer), sizeof(buffer));
        if (!buffer.mNumberChannels || buffer.mNumberChannels > limit - channels)
            return 0;
        channels += buffer.mNumberChannels;
    }
    return channels;
}

inline bool validLevel(UInt32 key, Float32 level) {
    if (key == kAudioDevicePropertyVolumeDecibels || key == kAudioLevelControlPropertyDecibelValue)
        return std::isfinite(level) || level == -INFINITY; // Silence may be reported as −∞ dB.
    return level >= 0 && level <= 1;
}

template <class Reader>
VolumeSupport inspect(AudioDeviceID device, const Reader &hal) {
    using enum VolumeSupport;
    auto read = [&](AudioObjectID id, UInt32 key, auto &value) {
        return hal.read(id, {key, global, mainElement}, sizeof(value), &value);
    };
    UInt32 alive = 0;
    if (!device || !read(device, kAudioDevicePropertyDeviceIsAlive, alive) || alive != 1)
        return unknown;
    const UInt32 channels = outputChannels(device, hal);
    if (!channels)
        return unknown;

    // An absent selector or a read-only level is normal on fixed HDMI.
    // A failed query on an advertised selector cannot establish that it is fixed.
    bool incomplete = false;
    auto adjustable = [&](AudioObjectID id, Address address) {
        if (!hal.has(id, address))
            return false;
        Boolean writable = false;
        if (!hal.writable(id, address, writable)) {
            incomplete = true;
            return false;
        }
        if (!writable)
            return false;
        Float32 level = 0;
        if (!hal.read(id, address, sizeof(level), &level) || !validLevel(address.mSelector, level)) {
            incomplete = true;
            return false;
        }
        return true;
    };
    auto channelVolume = [&](UInt32 element) {
        return adjustable(device, {kAudioDevicePropertyVolumeScalar, output, element}) ||
               adjustable(device, {kAudioDevicePropertyVolumeDecibels, output, element});
    };
    if (channelVolume(mainElement) ||
        adjustable(device, {kAudioHardwareServiceDeviceProperty_VirtualMainVolume, output, mainElement}))
        return native;
    for (UInt32 channel = 1; channel <= channels; ++channel)
        if (channelVolume(channel))
            return native;

    // The preferred stereo pair may use non-contiguous device element numbers.
    Address pair{kAudioDevicePropertyPreferredChannelsForStereo, output, mainElement};
    if (hal.has(device, pair)) {
        std::array<UInt32, 2> elements{};
        if (!hal.read(device, pair, sizeof(elements), elements.data())) {
            incomplete = true;
        } else {
            for (auto element : elements) {
                if (element == kAudioObjectPropertyElementWildcard)
                    incomplete = true;
                else if (element > channels && channelVolume(element))
                    return native;
            }
        }
    }

    // HAL may expose the underlying output level only as an AudioControl.
    // Mute, balance, LFE, input gain and codec controls do not adjust output volume.
    Address list{kAudioObjectPropertyControlList, global, mainElement};
    if (!hal.has(device, list))
        list.mScope = output;
    std::array<AudioObjectID, 256> controls{};
    UInt32 bytes = 0;
    if (!hal.size(device, list, bytes) || bytes > sizeof(controls) || bytes % sizeof(AudioObjectID) ||
        (bytes && !hal.read(device, list, bytes, controls.data())))
        return unknown;
    for (UInt32 i = 0; i < bytes / sizeof(AudioObjectID); ++i) {
        AudioObjectID id = controls[i];
        UInt32 kind = 0, scope = 0;
        if (!id || !read(id, kAudioObjectPropertyClass, kind) || !kind) {
            incomplete = true;
            continue;
        }
        const Address scalar{kAudioLevelControlPropertyScalarValue, global, mainElement};
        const Address db{kAudioLevelControlPropertyDecibelValue, global, mainElement};
        if (kind != kAudioVolumeControlClassID) {
            if (kind == kAudioLFEVolumeControlClassID || (!hal.has(id, scalar) && !hal.has(id, db)))
                continue;
            // Driver-specific subclasses can expose the level only on the control.
            UInt32 base = 0;
            if (!read(id, kAudioObjectPropertyBaseClass, base))
                incomplete = true;
            if (base != kAudioVolumeControlClassID)
                continue;
        }
        if (!read(id, kAudioControlPropertyScope, scope)) {
            incomplete = true;
            continue;
        }
        if (scope != output)
            continue;
        if (adjustable(id, scalar) || adjustable(id, db))
            return native;
        if (!hal.has(id, scalar) && !hal.has(id, db))
            incomplete = true;
    }
    return incomplete ? unknown : fixed;
}
} // namespace volume_detail

inline VolumeSupport volumeSupport(AudioDeviceID id) {
    return volume_detail::inspect(id, volume_detail::HAL{});
}
} // namespace mi
