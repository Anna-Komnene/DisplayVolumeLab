// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Local settings format. Never use device object numbers as durable keys.
#pragma once
#include "Preferences.h"
#include <algorithm>
#include <optional>

namespace setup {
inline constexpr UInt32 manual = 0, onConnect = 1, builtInOnly = 2;
inline constexpr size_t maxProfiles = 64;
inline bool options(UInt64 mode, UInt64 policy, UInt64 cap) {
    return allowedMode(mode) && policy <= builtInOnly && cap >= 1 && cap <= 100;
}
inline const char *bufferStatus(bool fallback, bool failed, bool busy, UInt32 applied,
                                UInt32 input, UInt32 output) {
    if (failed)
        return " · 缓冲调整未生效，使用设备实际值";
    if (busy)
        return " · 其他应用占用，暂不调整缓冲";
    if (!fallback)
        return "";
    if (applied == 256 && input == 256 && output == 256)
        return " · 已回退到 256 帧";
    return " · 等待确认实际缓冲";
}
inline bool unit(float f) { return f >= 0 && f <= 1; }
struct Profile {
    Preference binding{};
    UInt32 policy = onConnect, protect = 1, cap = 100;
    float left = .25f, right = .25f, leftRatio = 1, rightRatio = 1;
    UInt32 muted = 0;
    UInt32 ultra = 0;
    bool valid() const {
        if (binding.format != Preference::current || !decode({
                reinterpret_cast<const unsigned char *>(&binding), sizeof binding}).configured())
            return false;
        return options(binding.mode, policy, cap) && binding.autoSwitch == (policy != manual) &&
               ultra <= 1 && protect <= 1 && muted <= 1 && unit(left) && unit(right) && unit(leftRatio) && unit(rightRatio) &&
               std::max(leftRatio, rightRatio) == 1 && std::max(left, right) <= float(cap) / 100;
    }
    void limit(UInt32 value) {
        cap = value;
        const float maximum = float(cap) / 100;
        if (std::max(left, right) > maximum) {
            left = maximum * leftRatio;
            right = maximum * rightRatio;
        }
    }
};
inline constexpr size_t oldSize = offsetof(Profile, ultra);
static_assert(std::is_trivially_copyable_v<Profile> && std::is_standard_layout_v<Profile>);
static_assert(oldSize == 1068 && sizeof(Profile) == 1072);
struct ProfileHeader {
    static constexpr UInt32 previous = 0x444c0601, current = 0x444c0602;
    UInt32 format = current, count = 0;
};
inline constexpr size_t maxFileBytes = sizeof(ProfileHeader) + sizeof(Profile) * maxProfiles;
struct Profiles {
    // The first entry is the last explicit choice. Temporary reconnection of
    // a different saved screen must not overwrite this choice on disk.
    std::vector<Profile> entries;
    const Profile *lookup(std::string_view uid) const {
        for (const auto &entry : entries)
            if (uid == entry.binding.uid)
                return &entry;
        return nullptr;
    }
    bool select(const Profile &p) {
        if (!p.valid())
            return false;
        auto found = std::find_if(entries.begin(), entries.end(), [&](const Profile &existing) {
            return !std::strcmp(p.binding.uid, existing.binding.uid);
        });
        if (found == entries.end() && entries.size() >= maxProfiles)
            return false;
        Profile copy = p;
        if (found != entries.end())
            entries.erase(found);
        entries.insert(entries.begin(), copy);
        return true;
    }
    static Profiles migrate(const Preference &old) {
        Profiles store;
        if (old.configured()) {
            Profile p;
            p.binding = old;
            p.policy = old.autoSwitch ? onConnect : manual;
            store.select(p);
        }
        return store;
    }
    static std::optional<Profiles> parse(std::span<const unsigned char> data) {
        ProfileHeader h;
        if (data.size() < sizeof h)
            return {};
        std::memcpy(&h, data.data(), sizeof h);
        const bool legacy = h.format == ProfileHeader::previous;
        const size_t stride = legacy ? oldSize : sizeof(Profile);
        if ((!legacy && h.format != ProfileHeader::current) || !h.count || h.count > maxProfiles ||
            data.size() != sizeof h + h.count * stride)
            return {};
        Profiles result;
        for (size_t i = 0; i < h.count; ++i) {
            Profile p;
            std::memcpy(&p, data.data() + sizeof h + i * stride, stride);
            if (!p.valid() || result.lookup(p.binding.uid))
                return {};
            result.entries.push_back(p);
        }
        return result;
    }
    std::vector<unsigned char> encode() const {
        if (entries.empty() || entries.size() > maxProfiles)
            return {};
        // Keep the original byte format (including for rollback) until an
        // owner explicitly opts a display into continuous prewarming.
        const bool extended = std::any_of(entries.begin(), entries.end(), [](const auto &p) {
            return p.ultra != 0;
        });
        const size_t stride = extended ? sizeof(Profile) : oldSize;
        ProfileHeader h{extended ? ProfileHeader::current : ProfileHeader::previous, UInt32(entries.size())};
        std::vector<unsigned char> data(sizeof h + entries.size() * stride);
        std::memcpy(data.data(), &h, sizeof h);
        for (size_t i = 0; i < entries.size(); ++i)
            std::memcpy(data.data() + sizeof h + i * stride, &entries[i], stride);
        return parse(data) ? data : std::vector<unsigned char>{};
    }

    struct Selection {
        size_t index = 0;
        AudioDeviceID monitor = 0, target = 0;
    };
    // Resolve identity on the *full* list first, so a native/unknown duplicate
    // cannot make an ambiguous UID look unique. A saved but ineligible screen
    // may still need a control-list listener, never a stream or a route grant.
    template<class Eligible>
    Selection selectOutput(std::span<const mi::Candidate> devices, size_t active, Eligible eligible) const {
        if (entries.empty())
            return {};
        auto probe = [&](size_t index) {
            const auto id = saved(devices, entries[index].binding);
            return Selection{index, id, id && eligible(id) ? id : 0};
        };
        if (active && active < entries.size()) {
            auto live = probe(active);
            if (live.target)
                return live;
        }
        auto primary = probe(0);
        if (primary.target)
            return primary;
        Selection fallback;
        for (size_t i = 1; i < entries.size(); ++i) {
            if (i == active || entries[i].policy == manual)
                continue;
            auto option = probe(i);
            if (!option.target)
                continue;
            if (fallback.target)
                return primary;
            fallback = option;
        }
        return fallback.target ? fallback : primary;
    }

    // Never displace a live display for a newly plugged one. If the preferred
    // screen is absent, only an unambiguous automatic profile is eligible.
    size_t choose(std::span<const mi::Candidate> devices, size_t active) const {
        return selectOutput(devices, active, [](AudioDeviceID) { return true; }).index;
    }
};
template <size_t N> inline std::string hex(const std::array<unsigned char, N> &bytes) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(2 * N);
    for (auto b : bytes) {
        result.push_back(digits[b >> 4]);
        result.push_back(digits[b & 15]);
    }
    return result;
}
inline std::string deviceKey(std::string_view uid, const Challenge &session) {
    return hex(fingerprint(uid, session));
}
} // namespace setup
