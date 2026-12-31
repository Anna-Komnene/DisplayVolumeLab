// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Exercise the actual render code with simulated callbacks, no audio devices.
#include "Receiver.h"
#include <cassert>
#include <cstdio>

namespace {
struct Stream {
    link04::Channel channel;
    std::array<float, 512> data{}, output{};
    Stream() {
        receiver::shared = &channel;
        receiver::reset();
        channel.running = 1;
        data.fill(.5f);
    }
    ~Stream() { receiver::shared = nullptr; }
    void play(unsigned n, float left, float right, bool mute = false) {
        channel.storeGain({1, left, right, 1, 1, mute});
        channel.store(data.data(), n);
        channel.time = AudioGetCurrentHostTime() - AudioConvertNanosToHostTime(UInt64(n) * 750000 / 48);
        assert(receiver::FetchFrames(output.data(), n) == n);
        assert(!channel.dry && !channel.dropped);
    }
};

void sweep(unsigned frames, unsigned side) {
    Stream s;
    auto play = [&](float value) {
        s.play(frames, side == 1 ? 0 : value, side == 0 ? 0 : value);
    };
    play(.25f);
    assert(s.output[side] == .125f);
    for (unsigned base = 0; base < 160; base += frames) {
        play(.75f);
        for (unsigned i = 0; i < frames; ++i) {
            auto gain = .25f + .5f * std::min(96u, base + i + 1) / 96;
            assert(std::abs(s.output[2*i+side] - .5f*gain) < 1.e-6f);
            assert(s.output[2*i+1-side] == 0);
        }
    }
}
} // namespace

int main() {
    for (auto n : {32u, 48u, 64u, 96u, 128u, 256u})
        for (unsigned side : {0u, 1u})
            sweep(n, side);
    Stream s;
    s.play(32, .25f, .25f);
    s.play(32, 1, .625f);
    assert(s.output[62] == .25f && s.output[63] == .1875f);
    // Reverse only one slider mid-ramp. The other channel must keep its deadline.
    s.play(32, .125f, .625f);
    assert(std::abs(s.output[0] - (.25f - .1875f/96)) < 1.e-6f);
    s.play(32, 0, .625f);
    assert(s.output[0] == 0 && s.output[63] == .3125f);
    s.play(32, 1, 1, true);
    for (unsigned i = 0; i < 64; ++i)
        assert(!s.output[i]);
    // Changing volume while idle must not fade the first sample of a new clip.
    receiver::gWarmStart = true;
    s.channel.prime = true;
    s.play(32, .75f, .5f);
    assert(s.output[0] == .375f && s.output[1] == .25f);
    std::puts("PASS independent 96-frame gain ramps, retargeting, zero, mute and warm restart.");
}
