// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#pragma once
#include <cstdint>
namespace link04 {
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
