// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#include "Standby.h"
#include <cassert>
#include <cstdio>
using link04::Standby;
int main() {
    Standby s;
    assert(!s.hold(1, true, false) && !s.hold(1, false, true) && s.hold(1, true, true));
    s.routeSelected(100);
    s.routeSelected(200);
    assert(s.hold(3099, true, false) && !s.hold(3100, true, false));
    assert(!s.hold(200, false, false));
    s.play(5000, 512, 512);
    s.play(5200, 12000, 1024);
    s.stop(5500, 24000);
    s.stop(5600, 24000);
    assert(s.until == 6300);
    s.play(7100, 24000, 0);
    s.stop(8100, 72000);
    assert(s.until == 12600);
    s.play(11000, 72512, 512);
    s.stop(12000, 120000);
    assert(s.until == 27000 && !s.hold(12001, false, true));
    s.play(28000, 120000, 0);
    s.stop(30000, 216000);
    assert(s.until == 42000);
    s.play(43000, 216000, 0);
    s.stop(51000, 600000);
    assert(s.until == 66000);
    assert(!s.hold(66000, true, false) && s.hold(99999, true, true));
    s = {};
    assert(!s.hold(51001, true, false));
    std::puts("PASS 0.7.0 standby deadlines, short sounds, repeated playback, prewarm and route loss.");
}
