// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#include "WindowIdentity.h"
#include <cassert>
#include <cstdio>

int main() {
    using namespace setup;
    const auto app = WindowIdentity::parse("B4f3E8B45d16466e85c93EC6B62868A2");
    assert(app && hex(*app) == "b4f3e8b45d16466e85c93ec6b62868a2");
    for (auto bad : {"", "ab", "b4f3e8b45d16466e85c93ec6b62868aZ", "b4f3e8b45d16466e85c93ec6b62868a22"})
        assert(!WindowIdentity::parse(bad));
    const Challenge first{1}, restarted{2}, reopened{3};
    WindowIdentity before(first, app), after(restarted, app);
    const mi::Candidate screen{42, kAudioDeviceTransportTypeHDMI, "Screen", "fixture-A"};
    auto same = screen;
    same.id = 88;
    auto other = screen;
    other.uid = "fixture-B";
    const auto selection = before.selectionKey(screen.uid);
    // Even a first-run draft must survive the relay parking while the user
    // reads the window. Presets still use the *new* relay session.
    assert(after.selectionKey(same.uid) == selection);
    assert(after.presetKey(same.uid) != before.presetKey(screen.uid));
    assert(after.presetKey(same.uid) == deviceKey(same.uid, restarted));
    assert(after.resolveSelection(std::array{same, other}, selection) == same.id);
    assert(!after.resolveSelection(std::array{other}, selection));
    assert(!after.resolveSelection(std::array{screen, same}, selection));
    assert(!WindowIdentity(restarted, reopened).resolveSelection(std::array{same}, selection));
    WindowIdentity cli(first, std::nullopt);
    assert(cli.selectionKey(screen.uid) == deviceKey(screen.uid, first));
    assert(!WindowIdentity(restarted, std::nullopt).resolveSelection(std::array{same}, cli.selectionKey(same.uid)));
    puts("PASS first-run selection across relay restart, fresh preset keys, duplicate UID and CLI expiry.");
}
