// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Setup and control-queue helpers. Never called from an audio callback.
#pragma once
#include "MiTarget.h"
#include <CommonCrypto/CommonHMAC.h>
#include <xpc/xpc.h>
#include <array>
#include <cstddef>
#include <cstring>
#include <cstdlib>
#include <type_traits>

namespace setup {
inline bool allowedMode(UInt64 n) { return n == 0 || n == 128 || n == 256; }

struct Preference {
    static constexpr UInt32 legacy = 0x444c0401, current = 0x444c0502;
    UInt32 format = current, mode = 0;
    char uid[1024]{};
    UInt32 autoSwitch = 1;
    bool configured() const { return uid[0] != 0; }
};
static_assert(std::is_trivially_copyable_v<Preference>);
static_assert(offsetof(Preference, autoSwitch) == 1032 && sizeof(Preference) == 1036);

// Older files consist solely of the version, frame preference and zero-padded
// UID. Keep the previous automatic behavior, without changing the file on read.
inline Preference decode(std::span<const unsigned char> bytes) {
    constexpr auto legacySize = offsetof(Preference, autoSwitch);
    if (bytes.size() != legacySize && bytes.size() != sizeof(Preference))
        return {};
    Preference p;
    std::memcpy(&p, bytes.data(), bytes.size());
    if (p.format != (bytes.size() == legacySize ? Preference::legacy : Preference::current) ||
        !allowedMode(p.mode) || p.autoSwitch > 1 || !p.configured() || p.uid[sizeof(p.uid) - 1])
        return {};
    // Refuse partially overwritten or ambiguous identifiers.
    for (auto i = std::strlen(p.uid) + 1; i < sizeof(p.uid); ++i)
        if (p.uid[i])
            return {};
    p.format = Preference::current;
    return p;
}
inline bool validUID(std::string_view uid) {
    return !uid.empty() && uid.size() < sizeof(Preference::uid) && uid.find('\0') == std::string_view::npos;
}

// A local Core Audio object number may differ in another process. Compare
// identities with a fresh challenge per message, never serializing the UID
// into XPC, CLI arguments, the JSON snapshot or logs. This is a lookup key,
// not an authorization mechanism. Caller identity is checked separately.
using Challenge = std::array<unsigned char, 16>;
using Fingerprint = std::array<unsigned char, 32>;
inline Fingerprint fingerprint(std::string_view uid, const Challenge &salt) {
    Fingerprint result{};
    CCHmac(kCCHmacAlgSHA256, salt.data(), salt.size(), uid.data(), uid.size(), result.data());
    return result;
}
inline void describe(xpc_object_t message, std::string_view uid) {
    Challenge salt{};
    arc4random_buf(salt.data(), salt.size());
    auto digest = fingerprint(uid, salt);
    xpc_dictionary_set_data(message, "challenge", salt.data(), salt.size());
    xpc_dictionary_set_data(message, "displayKey", digest.data(), digest.size());
}

template <class Match> inline AudioDeviceID unique(std::span<const mi::Candidate> devices, Match accept) {
    AudioDeviceID result = 0;
    for (const auto &d : devices) {
        if (!d.id || !validUID(d.uid) || !accept(d.uid))
            continue;
        if (result)
            return 0;
        result = d.id;
    }
    return result;
}
inline AudioDeviceID resolve(std::span<const mi::Candidate> devices, xpc_object_t message) {
    size_t saltSize = 0, keySize = 0;
    const auto *salt = xpc_dictionary_get_data(message, "challenge", &saltSize);
    const auto *digest = xpc_dictionary_get_data(message, "displayKey", &keySize);
    Challenge challenge{};
    Fingerprint key{};
    if (!salt || saltSize != challenge.size() || !digest || keySize != key.size())
        return 0;
    std::memcpy(challenge.data(), salt, saltSize);
    std::memcpy(key.data(), digest, keySize);
    return unique(devices, [&](std::string_view uid) { return fingerprint(uid, challenge) == key; });
}
inline AudioDeviceID saved(std::span<const mi::Candidate> devices, const Preference &p) {
    if (!p.configured())
        return 0;
    return unique(devices, [&](std::string_view uid) { return uid == p.uid; });
}
inline bool mayRoute(const Preference &p, AudioDeviceID current, AudioDeviceID justSaved) {
    // The setup UI owns the initial switch. Automatic switching only applies
    // to subsequent connections, even when the driver attaches after Save.
    return p.configured() && p.autoSwitch && current && current != justSaved;
}
} // namespace setup
