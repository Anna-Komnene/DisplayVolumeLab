// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// DisplayVolumeLab adaptation of the original Mi Monitor HDMI matcher.
// Match only explicit display transports, exact names and an optional local UID.
// The caller runs discovery on a control thread. This code never starts I/O.
#pragma once
#include "AudioLimits.h"
#include "TargetConfig.h"
#include <CoreAudio/CoreAudio.h>
#include <CoreFoundation/CoreFoundation.h>
#include <cmath>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace mi {
template <typename T>
inline bool read(AudioObjectID obj, AudioObjectPropertySelector key, T &value,
                 AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal) {
    if (obj == kAudioObjectUnknown)
        return false;
    AudioObjectPropertyAddress address{key, scope, kAudioObjectPropertyElementMain};
    UInt32 size = sizeof(T);
    return AudioObjectGetPropertyData(obj, &address, 0, nullptr, &size, &value) == noErr && size == sizeof(T);
}

struct Candidate {
    AudioDeviceID id = kAudioObjectUnknown;
    UInt32 transport = 0;
    std::string name;
    std::string uid;
};

inline bool supportedBuffer(AudioDeviceID device) {
    UInt32 frames = 0;
    return read(device, kAudioDevicePropertyBufferFrameSize, frames) && supportedOutputFrames(frames);
}

inline bool allowedTransport(UInt32 actual, Transport selected) {
    return (actual == kAudioDeviceTransportTypeHDMI &&
            (selected == Transport::HDMI || selected == Transport::Either)) ||
           (actual == kAudioDeviceTransportTypeDisplayPort &&
            (selected == Transport::DisplayPort || selected == Transport::Either));
}

inline bool matches(const Candidate &device, Target target = kTarget) {
    return device.id != kAudioObjectUnknown && allowedTransport(device.transport, target.transport) &&
           !target.name.empty() && device.name == target.name &&
           (target.uid.empty() || device.uid == target.uid);
}

// Identity comes before format eligibility. In particular, never route to a
// different same-name screen just because one of the pair is temporarily offline.
inline AudioDeviceID uniqueMatch(std::span<const Candidate> devices, Target target = kTarget) {
    AudioDeviceID result = kAudioObjectUnknown;
    for (const auto &device : devices) {
        if (!matches(device, target))
            continue;
        if (result != kAudioObjectUnknown)
            return kAudioObjectUnknown;
        result = device.id;
    }
    return result;
}

// Failed or truncated reads cannot produce a partial name/UID match.
inline std::string stringProperty(AudioDeviceID id, AudioObjectPropertySelector key) {
    CFStringRef s = nullptr;
    if (!read(id, key, s) || !s)
        return {};
    std::string text;
    const CFIndex length = CFStringGetLength(s);
    if (length > 0 && length <= 4096) {
        const CFIndex cap = CFStringGetMaximumSizeForEncoding(length, kCFStringEncodingUTF8);
        if (cap > 0 && cap <= 16384) {
            text.resize(static_cast<size_t>(cap));
            CFIndex used = 0;
            const auto copied = CFStringGetBytes(s, CFRangeMake(0, length), kCFStringEncodingUTF8, 0, false,
                                                 reinterpret_cast<UInt8 *>(text.data()), cap, &used);
            text.resize(copied == length && used > 0 && used <= cap ? static_cast<size_t>(used) : 0);
        }
    }
    CFRelease(s);
    return text;
}

inline Candidate identify(AudioDeviceID id, bool includeUID) {
    Candidate device;
    device.id = id;
    if (!read(id, kAudioDevicePropertyTransportType, device.transport) ||
        !allowedTransport(device.transport, Transport::Either))
        return {};
    device.name = stringProperty(id, kAudioObjectPropertyName);
    if (includeUID || !kTarget.uid.empty())
        device.uid = stringProperty(id, kAudioDevicePropertyDeviceUID);
    return device;
}

inline std::vector<Candidate> displayDevices(bool includeUID = false) {
    AudioObjectPropertyAddress devices{kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal,
                                       kAudioObjectPropertyElementMain};
    UInt32 n = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &devices, 0, nullptr, &n) != noErr || !n ||
        n % sizeof(AudioDeviceID) != 0 || n > 65536)
        return {};
    std::vector<AudioDeviceID> ids(n / sizeof(AudioDeviceID));
    const UInt32 capacity = n;
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &devices, 0, nullptr, &n, ids.data()) != noErr ||
        n > capacity || n % sizeof(AudioDeviceID) != 0)
        return {};
    ids.resize(n / sizeof(AudioDeviceID));
    std::vector<Candidate> result;
    for (auto id : ids) {
        auto device = identify(id, includeUID);
        if (device.id != kAudioObjectUnknown)
            result.push_back(std::move(device));
    }
    return result;
}

inline bool correctModel(AudioDeviceID id) {
    return matches(identify(id, false));
}
inline AudioDeviceID find() {
    return uniqueMatch(displayDevices());
}

inline bool stereoFormat(const AudioStreamBasicDescription &fmt) {
    const bool split = (fmt.mFormatFlags & kAudioFormatFlagIsNonInterleaved) != 0;
    return fmt.mFormatID == kAudioFormatLinearPCM && (fmt.mFormatFlags & kAudioFormatFlagIsFloat) &&
           !(fmt.mFormatFlags & (kAudioFormatFlagIsBigEndian | kAudioFormatFlagIsSignedInteger)) &&
           fmt.mBitsPerChannel == 32 && fmt.mChannelsPerFrame == 2 && fmt.mBytesPerFrame == (split ? 4U : 8U) &&
           std::abs(fmt.mSampleRate - 48000.) < 1.;
}

inline bool supportsStereo(AudioDeviceID id) {
    AudioObjectPropertyAddress streams{kAudioDevicePropertyStreams, kAudioDevicePropertyScopeOutput,
                                       kAudioObjectPropertyElementMain};
    UInt32 bytes = 0;
    if (id == kAudioObjectUnknown ||
        AudioObjectGetPropertyDataSize(id, &streams, 0, nullptr, &bytes) != noErr ||
        bytes != sizeof(AudioStreamID))
        return false;
    AudioStreamID stream = 0;
    AudioStreamBasicDescription fmt{};
    return read(id, kAudioDevicePropertyStreams, stream, kAudioDevicePropertyScopeOutput) &&
           read(stream, kAudioStreamPropertyVirtualFormat, fmt) && stereoFormat(fmt);
}
} // namespace mi
