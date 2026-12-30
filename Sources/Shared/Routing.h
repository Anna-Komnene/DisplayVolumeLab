// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Pure policy and transaction logic for the one-shot user session agent.
#pragma once
#include <CoreAudio/CoreAudio.h>
#include <cstdint>
#include <string>

namespace routing {
enum class Output { unknown, speaker, target, accessory };

inline Output classify(UInt32 transport, UInt32 terminal, UInt32 source, bool isTarget) {
    switch (transport) {
    case kAudioDeviceTransportTypeHDMI:
    case kAudioDeviceTransportTypeDisplayPort:
        return isTarget ? Output::target : Output::accessory;
    case kAudioDeviceTransportTypeBuiltIn:
        // A headphone jack can share the built-in transport, or even a device ID,
        // with the internal speaker. Do not guess from a localized display name.
        if (terminal == kAudioStreamTerminalTypeHeadphones || source == 'hdpn' || source == 'hdph')
            return Output::accessory;
        if ((terminal == kAudioStreamTerminalTypeSpeaker || source == 'ispk') &&
            (!source || source == 'ispk') && (!terminal || terminal == kAudioStreamTerminalTypeSpeaker))
            return Output::speaker;
        return Output::unknown;
    case kAudioDeviceTransportTypeBluetooth:
    case kAudioDeviceTransportTypeBluetoothLE:
    case kAudioDeviceTransportTypeUSB:
    case kAudioDeviceTransportTypeAirPlay:
    case kAudioDeviceTransportTypeThunderbolt:
        return Output::accessory;
    default:
        return Output::unknown;
    }
}

struct Grant {
    uint64_t policy = 0;
    bool protect = true;
    bool allows(Output output) const {
        if (policy == 2)
            return output == Output::speaker;
        // Even a legacy profile with protection disabled cannot take audio
        // from headphones, another screen, or an unclassified output.
        return policy == 1 && (output == Output::speaker || output == Output::target);
    }
};

struct Route {
    AudioDeviceID main = 0, alerts = 0;
    std::string uid;
    Output kind = Output::unknown;
    bool operator==(const Route &) const = default;
};

// A grant has already been consumed. A competing user choice wins, including
// when it arrives while we wait for a delayed default-device notification.
template <class Read, class Set, class Remember>
int move(const Route &before, AudioDeviceID output, Grant grant, Read read, Set set, Remember remember) {
    if (!output || !before.main || !before.alerts || before.main == output ||
        before.uid.empty() || !grant.allows(before.kind))
        return 0;
    if (read() != before || !set(false))
        return 3;
    auto after = read();
    if (after.main != output)
        return 3;
    bool follow = before.main == before.alerts;
    bool attempted = follow && after.alerts == before.alerts;
    if (attempted)
        set(true);
    after = read();
    if (after.main != output)
        return 3;
    if (!remember(follow && after.alerts == output))
        return 5;
    return attempted && after.alerts == before.alerts ? 4 : 0;
}

// Match OutputRoute.swift's JSON Data in the settings app's preferences.
// The UID never enters an argument, diagnostic, notification or XPC payload.
inline std::string history(const std::string &uid, bool followed, uint64_t epoch) {
    std::string json = R"({"uid":")";
    for (unsigned char c : uid) {
        if (c < 0x20) {
            constexpr char hex[] = "0123456789abcdef";
            json += "\\u00";
            json += hex[c >> 4];
            json += hex[c & 15];
        } else {
            if (c == '"' || c == '\\')
                json += '\\';
            json += char(c);
        }
    }
    json += R"(","followed":)";
    json += followed ? "true" : "false";
    return json + R"(,"epoch":)" + std::to_string(epoch) + "}";
}
} // namespace routing
