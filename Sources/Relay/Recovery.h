// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
namespace link04 {
// Control queue only. Retry the requested size on a future device start,
// never in the middle of playback. Remember failures per display in RAM.
template <size_t Capacity>
class BufferRecovery {
    static_assert(Capacity > 0);
    struct Entry {
        std::string uid;
        uint64_t last = 0;
        uint64_t cooldown = 0;
    };
    std::array<Entry, Capacity> entries{};
    static constexpr uint64_t minute = 60000;

  public:
    bool useFallback(std::string_view uid, unsigned mode, uint64_t now) const {
        if (mode != 128 || uid.empty())
            return false;
        for (const auto &e : entries)
            if (e.uid == uid)
                return now - e.last < e.cooldown;
        return false;
    }
    void underrun(std::string_view uid, uint64_t now) {
        if (uid.empty())
            return;
        auto *slot = &entries.front();
        for (auto &e : entries) {
            if (e.uid == uid) {
                const auto age = now - e.last;
                if (age < e.cooldown)
                    return; // One strike per failed 128-frame attempt.
                e.cooldown = age >= 15 * minute ? minute :
                             e.cooldown < 4 * minute ? e.cooldown * 2 : 5 * minute;
                e.last = now;
                return;
            }
            if (e.uid.empty() || (!slot->uid.empty() && e.last < slot->last))
                slot = &e;
        }
        *slot = {std::string(uid), now, minute};
    }
};

// One retry per session, and only after a continuous run of complete
// callbacks at the larger quantum. A further underrun latches the guard.
// This releases the extra queue reserve. It never reduces a 256-frame fallback.
struct ReserveRecovery {
    uint64_t underruns = 0, lastRead = 0;
    unsigned good = 0;
    bool attempted = false;
    bool observe(uint64_t current, uint64_t read, bool guarded, bool ready, unsigned width,
                 unsigned block, unsigned applied) {
        bool consistent = !attempted && guarded && ready && applied == 256 && width == 256 &&
                          block == 256 && read > lastRead && current == underruns;
        lastRead = read;
        underruns = current;
        good = consistent ? good + 1 : 0;
        if (good < 25)
            return false;
        attempted = true;
        return true;
    }
};
}
