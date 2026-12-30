// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Pure automatic-routing fixtures. No devices, preferences or service calls.
#include "Routing.h"
#include <cassert>
#include <cstdio>

namespace {
using routing::Grant;
using routing::Output;
using routing::Route;
using routing::classify;
struct Fixture {
    Route before{1, 1, "fixture:source", Output::speaker};
    Route current = before;
    unsigned writes = 0, saves = 0;
    bool manualMain = false, manualAlert = false, rejectAlert = false, failed = false, followed = false;
    int route(Grant policy = {1, true}) {
        return routing::move(before, 7, policy, [&] { return current; },
                             [&](bool alert) {
                                 ++writes;
                                 if (failed)
                                     return false;
                                 if (alert) {
                                     if (rejectAlert)
                                         return false;
                                     current.alerts = 7;
                                 } else {
                                     current.main = manualMain ? 4 : 7;
                                     if (manualAlert)
                                         current.alerts = 5;
                                 }
                                 return true;
                             },
                             [&](bool moved) {
                                 ++saves;
                                 followed = moved;
                                 return true;
                             });
    }
};
} // namespace

int main() {
    constexpr auto builtin = kAudioDeviceTransportTypeBuiltIn;
    constexpr auto speaker = kAudioStreamTerminalTypeSpeaker;
    constexpr auto headphones = kAudioStreamTerminalTypeHeadphones;
    Grant manual{}, guarded{1, true}, all{1, false}, speakers{2, false}, invalid{77, false};
    assert(classify(builtin, speaker, 0, false) == Output::speaker);
    assert(classify(builtin, 0, 'ispk', false) == Output::speaker);
    assert(classify(builtin, speaker, 'hdpn', false) == Output::accessory);
    assert(classify(builtin, headphones, 'ispk', false) == Output::accessory);
    assert(classify(builtin, 0, 0, false) == Output::unknown);
    assert(classify(builtin, speaker, 'line', false) == Output::unknown);
    for (auto transport : {kAudioDeviceTransportTypeBluetooth, kAudioDeviceTransportTypeBluetoothLE,
                           kAudioDeviceTransportTypeUSB, kAudioDeviceTransportTypeAirPlay}) {
        auto category = classify(transport, speaker, 0, false);
        assert(!guarded.allows(category) && !all.allows(category) && !speakers.allows(category));
    }
    for (auto transport : {kAudioDeviceTransportTypeHDMI, kAudioDeviceTransportTypeDisplayPort}) {
        auto direct = classify(transport, 0, 0, true);
        assert(!manual.allows(direct) && guarded.allows(direct) && !speakers.allows(direct));
        assert(!guarded.allows(classify(transport, 0, 0, false)));
        assert(!all.allows(classify(transport, 0, 0, false)));
    }
    assert(!all.allows(Output::unknown) && !invalid.allows(Output::speaker));
    assert(speakers.allows(Output::speaker) && !guarded.allows(Output::accessory));

    Fixture automatic;
    assert(!automatic.route() && automatic.writes == 2 && automatic.saves == 1 && automatic.followed);
    Fixture duplicate;
    assert(!duplicate.route(manual) && !duplicate.writes && !duplicate.saves);
    Fixture separate;
    separate.current.alerts = separate.before.alerts = 6;
    assert(!separate.route() && separate.current.alerts == 6 && separate.writes == 1 && !separate.followed);
    Fixture switched;
    switched.current.uid = "fixture:different";
    assert(switched.route() == 3 && !switched.writes && !switched.saves);
    Fixture jack;
    jack.current.kind = Output::accessory;
    assert(jack.route() == 3 && !jack.writes);
    Fixture race;
    race.manualMain = true;
    assert(race.route() == 3 && race.current.main == 4 && !race.saves);
    Fixture alerts;
    alerts.manualAlert = true;
    assert(!alerts.route() && alerts.current.alerts == 5 && alerts.saves == 1 && !alerts.followed);
    Fixture failure;
    failure.failed = true;
    assert(failure.route() == 3 && !failure.saves);
    Fixture partial;
    partial.rejectAlert = true;
    assert(partial.route() == 4 && partial.saves == 1 && !partial.followed);
    assert(routing::history("screen\"\\\n", true, 17) ==
           R"({"uid":"screen\"\\\u000a","followed":true,"epoch":17})");
    std::puts("PASS automatic routing policy, protected devices, one-shot grants, alert races and undo data.");
}
