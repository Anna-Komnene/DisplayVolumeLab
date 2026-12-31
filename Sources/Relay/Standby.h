// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#pragma once
#include <cstdint>

namespace link04 {
// Per-route, control queue only. No user history, timers or sample inspection.
// Count frames instead of wall time so a slow device wake cannot turn a tiny
// notification into a long listening session. All timestamps are in ms.
struct Standby {
    bool playing = false, repeated = false;
    uint64_t first = 0, until = 0, slowUntil = 0;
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
    void stop(uint64_t now, uint64_t written, uint32_t callbackUS = 0) {
        if (!playing)
            return;
        playing = false;
        const uint64_t frames = written > first ? written - first : 0;
        // Even the same HDMI sink can alternate fast and slow starts.
        // Retain a recent slow wake across idle closes on this route only.
        if (frames && callbackUS >= 50000)
            slowUntil = now + 60000;
        const bool slowWake = frames && now < slowUntil;
        const uint64_t alert = slowWake ? (repeated ? 3000 : 2000) : 800;
        const uint64_t grace = frames < 36000 ? alert :
                               repeated || frames >= 384000 ? 15000 :
                               frames >= 96000 ? 12000 : 4500;
        until = now + grace;
    }
    void close(bool drained) {
        auto history = drained ? slowUntil : 0;
        *this = {};
        slowUntil = history;
    }
    bool hold(uint64_t now, bool selected, bool ultra) const {
        return selected && (ultra || now < until);
    }
};
} // namespace link04
