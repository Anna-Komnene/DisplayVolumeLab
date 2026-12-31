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
    s.play(0, 0, 0);
    s.stop(300, 14400, 49999);
    assert(s.until == 1100);
    s.play(2000, 14400, 0);
    s.stop(2300, 28800, 50000);
    assert(s.until == 4300 && !s.hold(3800, false, false));
    s.stop(2700, 28800, 210000);
    assert(s.until == 4300); // Polling must not renew the hold.
    s.play(3800, 28800, 0);
    s.stop(4100, 43200, 210000);
    assert(s.until == 7100 && !s.hold(7100, true, false));
    s.play(7200, 43200, 0);
    s.stop(7300, 43200, 210000);
    assert(s.until == 8100);
    s.close(true);
    assert(!s.hold(7400, true, false));
    s.play(9000, 43200, 0);
    s.stop(9300, 57600, 6000);
    assert(s.until == 11300);
    s.close(true);
    s.play(63800, 57600, 0);
    s.stop(64100, 72000, 13000);
    assert(s.until == 64900); // Expired on the same route.
    s.play(66000, 72000, 0);
    s.stop(66300, 86400, 180000);
    s.close(false);
    s.play(67000, 86400, 0);
    s.stop(67300, 100800, 8000);
    assert(s.until == 68100); // No history on a different route.
    std::puts("PASS standby deadlines, short sounds, repeated playback, prewarm and route loss.");
}
