// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#pragma once
#include <cstdint>

namespace link04 {
// Per-route, control queue only. No user history, timers or sample inspection.
// Count frames instead of wall time so a slow device wake cannot turn a tiny
// notification into a long listening session. All timestamps are in ms.
struct Standby {
    bool playing = false, repeated = false;
    uint64_t first = 0, until = 0;
    static constexpr uint64_t routeGrace = 3000;
    void routeSelected(uint64_t now) {
        if (!playing && !until)
            until = now + routeGrace;
    }
    void play(uint64_t now, uint64_t written, uint64_t queued) {
        if (playing)
            return;
        repeated = until > now;
        playing = true;
        first = written > queued ? written - queued : 0;
        until = 0;
    }
    void stop(uint64_t now, uint64_t written) {
        if (!playing)
            return;
        playing = false;
        const uint64_t frames = written > first ? written - first : 0;
        const uint64_t grace = frames < 36000 ? 800 :
                               repeated || frames >= 384000 ? 15000 :
                               frames >= 96000 ? 12000 : 4500;
        until = now + grace;
    }
    bool hold(uint64_t now, bool selected, bool ultra) const {
        return selected && (ultra || now < until);
    }
};
} // namespace link04
