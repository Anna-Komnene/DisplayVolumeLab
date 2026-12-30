// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Offline checks for migration, device identity, memory and truthful fallback reporting.
#include "Profiles.h"
#include <cassert>
#include <cstdio>
#include <limits>

using namespace setup;
int main() {
    using C = mi::Candidate;
    C a{10, kAudioDeviceTransportTypeHDMI, "Same Name", "fixture:a"};
    C b{11, kAudioDeviceTransportTypeHDMI, "Same Name", "fixture:b"};
    C c{12, kAudioDeviceTransportTypeDisplayPort, "TV", "fixture:c"};
    Preference old;
    std::strcpy(old.uid, a.uid.c_str());
    old.mode = 128;
    old.autoSwitch = 0;
    auto store = Profiles::migrate(old);
    assert(store.entries.size() == 1 && store.entries[0].policy == manual && store.entries[0].protect);
    Profile p;
    std::strcpy(p.binding.uid, b.uid.c_str());
    p.binding.mode = 256;
    p.left = .375f;
    p.right = .75f;
    p.leftRatio = .5f;
    p.muted = true;
    p.limit(50);
    assert(p.left == .25f && p.right == .5f && store.select(p));
    p.limit(90);
    assert(p.left == .25f && p.right == .5f);
    Profile q;
    q.policy = builtInOnly;
    std::strcpy(q.binding.uid, c.uid.c_str());
    assert(store.select(q));
    const auto data = store.encode();
    auto copy = Profiles::parse(data);
    assert(copy && copy->entries.size() == 3 && copy->encode() == data);
    assert(data.size() == sizeof(ProfileHeader) + 3 * oldSize);
    for (const auto &entry : copy->entries)
        assert(!entry.ultra);
    copy->entries[1].ultra = 1;
    const auto extended = copy->encode();
    assert(extended.size() == sizeof(ProfileHeader) + 3 * sizeof(Profile));
    auto withUltra = Profiles::parse(extended);
    assert(withUltra && withUltra->lookup(b.uid)->ultra && !withUltra->lookup(a.uid)->ultra);
    assert(withUltra->encode() == extended);
    auto malformed = extended;
    malformed[sizeof(ProfileHeader) + oldSize] = 2;
    assert(!Profiles::parse(malformed));
    assert(!Profiles::parse({extended.data(), data.size()}));
    withUltra->entries[0].ultra = 2;
    assert(withUltra->encode().empty());
    copy->entries[1].ultra = 0;
    assert(copy->encode() == data);
    assert(copy->lookup(a.uid)->binding.mode == 128 && !copy->lookup(a.uid)->muted);
    auto second = copy->lookup(b.uid);
    assert(second && second->muted && second->cap == 50 && second->right == .5f && second->leftRatio == .5f);
    assert(!copy->lookup("fixture:missing") && copy->entries.front().policy == builtInOnly);
    assert(store.choose(std::array{a, b}, 0) == 1);
    assert(store.choose(std::array{a, b, c}, 1) == 1);
    assert(store.choose(std::array{a}, 0) == 0); // Do not take over a manual display.
    assert(store.choose(std::array{b, b}, 0) == 0);
    auto alternate = *store.lookup(a.uid);
    alternate.policy = onConnect;
    alternate.binding.autoSwitch = 1;
    assert(store.select(alternate) && store.entries.size() == 3);
    assert(store.choose(std::array{b, c}, 0) == 0); // ambiguous automatic choices
    assert(store.choose(std::array{b, c}, 1) == 1);
    Challenge first{}, next{};
    next.back() = 1;
    assert(hex(first).size() == 32 && deviceKey(a.uid, first).size() == 64);
    assert(deviceKey(a.uid, first) != deviceKey(b.uid, first));
    assert(deviceKey(a.uid, first) != deviceKey(a.uid, next));
    for (size_t n = 0; n < data.size(); ++n)
        assert(!Profiles::parse({data.data(), n}));
    auto bad = data;
    bad.push_back(0);
    assert(!Profiles::parse(bad));
    bad = data;
    std::memcpy(bad.data() + sizeof(ProfileHeader), &store.entries[0], oldSize);
    assert(!Profiles::parse(bad)); // duplicate a
    for (UInt32 cap : {0U, 101U, 0xffffffffU}) {
        p.cap = cap;
        assert(!store.select(p));
    }
    p.cap = 50;
    p.left = std::numeric_limits<float>::quiet_NaN();
    assert(!store.select(p));
    assert(!options(128, 0x100000001ull, 10) && !options(64, 1, 1));
    assert(std::strstr(bufferStatus(true, false, false, 256, 256, 256), "已回退"));
    for (auto text : {bufferStatus(true, true, false, 0, 128, 128),
                      bufferStatus(true, false, true, 128, 128, 128),
                      bufferStatus(true, false, false, 256, 128, 256),
                      bufferStatus(true, false, false, 256, 256, 128)})
        assert(!std::strstr(text, "已回退"));
    std::puts("PASS multi-display migration, separate limits/balance/mute, hot-plug, invalid data and fallback status.");
}
