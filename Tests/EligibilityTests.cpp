// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#include "Profiles.h"
#include "NativeVolume.h"
#include <cassert>
#include <cstdio>

int main() {
    using enum mi::VolumeSupport;
    const mi::Candidate a{1, kAudioDeviceTransportTypeHDMI, "TV", "A"};
    const mi::Candidate b{2, kAudioDeviceTransportTypeDisplayPort, "TV", "B"};
    const mi::Candidate c{3, kAudioDeviceTransportTypeHDMI, "TV", "C"};
    setup::Profiles saved;
    for (auto &screen : {c, b, a}) {
        setup::Profile p;
        std::strcpy(p.binding.uid, screen.uid.c_str());
        assert(saved.select(p));
    }
    const auto original = saved.encode();
    auto pick = [&](mi::VolumeSupport ca, mi::VolumeSupport cb, mi::VolumeSupport cc, size_t active = 0) {
        return saved.selectOutput(std::array{a, b, c}, active, [&](auto id) {
            return (id == 1 ? ca : id == 2 ? cb : cc) == fixed;
        });
    };
    assert(pick(fixed, fixed, fixed).target == a.id);
    assert(pick(fixed, fixed, fixed, 1).target == b.id);
    assert(pick(native, fixed, unknown).target == b.id);
    assert(pick(unknown, native, fixed, 1).target == c.id);
    assert(pick(native, native, native).target == 0);
    assert(pick(unknown, unknown, native).monitor == a.id);
    assert(!pick(native, fixed, fixed).target); // two competing fallback profiles
    assert(saved.encode() == original); // no writes or reordering during discovery
    saved.entries[1].policy = setup::manual;
    assert(!pick(native, fixed, unknown).target);
    auto duplicate = a;
    duplicate.id = 4;
    auto match = saved.selectOutput(std::array{a, duplicate}, 0, [](auto) {
        assert(false && "should not query capabilities of ambiguous UIDs");
        return true;
    });
    assert(!match.target && !match.monitor);
    std::puts("PASS fixed-only selection, native and unknown bypass, migration, fallback and UID collisions.");
}
