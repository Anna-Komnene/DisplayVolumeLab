// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#pragma once
#include "Profiles.h"
#include <charconv>

namespace setup {
// The app can outlive several relay processes. Keep the selection stable for
// the lifetime of the window, but look up presets with the current relay's
// session. Neither key authorizes a write or replaces the live UID check.
struct WindowIdentity {
    Challenge relay;
    Challenge window;

    WindowIdentity(Challenge session, std::optional<Challenge> app)
        : relay(session), window(app.value_or(session)) {}

    static std::optional<Challenge> parse(std::string_view text) {
        Challenge value{};
        if (text.size() != 2 * value.size())
            return {};
        auto p = text.data();
        for (auto &byte : value) {
            auto result = std::from_chars(p, p + 2, byte, 16);
            if (result.ec != std::errc{} || result.ptr != p + 2)
                return {};
            p += 2;
        }
        return value;
    }

    std::string presetKey(std::string_view uid) const { return deviceKey(uid, relay); }
    std::string selectionKey(std::string_view uid) const { return deviceKey(uid, window); }
    AudioDeviceID resolveSelection(std::span<const mi::Candidate> devices, std::string_view key) const {
        return unique(devices, [&](std::string_view uid) { return selectionKey(uid) == key; });
    }
};
} // namespace setup
