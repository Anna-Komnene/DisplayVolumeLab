// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Exercise the receiver's rate correction at the two queue boundaries.
#include "Receiver.h"
#include <cassert>
#include <cstdio>
#include <numbers>

int main() {
    static link04::Channel s{};
    receiver::shared = &s;
    s.left = s.right = 1;
    s.running = 1;
    constexpr unsigned n = 128;
    std::array<float, 2*n> input{}, output{};
    auto store = [&](unsigned age) {
        s.store(input.data(), n);
        s.time = AudioGetCurrentHostTime() - AudioConvertNanosToHostTime(UInt64(age)*1000000/48);
    };

    // Simulate a 1 kHz stream approaching the edge of the write quantum.
    // The old forced 24–32 sample backward splice could cancel this tone.
    receiver::reset();
    float previous = 1;
    for (unsigned block = 0; block < 100; ++block) {
        for (unsigned i = 0; i < n; ++i) {
            float x = std::cos(2*std::numbers::pi * (block*n+i) / 48);
            input[2*i] = x;
            input[2*i+1] = -x;
        }
        store(block < 5 ? 64 : 12);
        assert(receiver::FetchFrames(output.data(), n) == n);
        for (unsigned i = 0; i < n; ++i) {
            assert(std::abs(output[2*i] - previous) < .14f);
            assert(output[2*i+1] == -output[2*i]);
            previous = output[2*i];
        }
        for (unsigned i = 0; i + 48 <= n; i += 8) {
            float energy = 0;
            for (unsigned k = i; k < i+48; ++k)
                energy += output[2*k]*output[2*k];
            assert(energy > 23 && energy < 25);
        }
    }
    assert(s.longer > 0 && !s.dry && !s.dropped);

    // A loud sustained onset after padding gets a sub-millisecond ramp.
    // A one-sample impulse, soft note, or no padding must pass unchanged.
    for (int mode = 0; mode < 4; ++mode) {
        receiver::reset();
        s.advance(s.write.load());
        input.fill(0);
        if (mode != 3)
            store(64);
        float gain = mode == 2 ? .1f : .8f;
        if (mode == 1)
            input[0] = gain;
        else
            input.fill(gain);
        store(64);
        assert(receiver::FetchFrames(output.data(), n) == n);
        if (!mode) {
            assert(output[0] > 0 && output[0] < .01f);
            for (int i = 1; i < 24; ++i)
                assert(output[2*i] > output[2*i-2] && output[2*i] == output[2*i+1]);
            assert(output[46] == gain && output.back() == gain);
        } else
            assert(output == input);
        assert(!s.queued());
    }
    // Software attenuation can handle a floating-point mix above full scale.
    input.fill(1.25f);
    for (unsigned i = 0; i < 2; ++i)
        store(64);
    auto pair = receiver::timing::interpolate(s.read + 32, receiver::timing::phases / 2);
    assert(std::abs(receiver::channel(pair, 0) - 1.25f) < 1.e-5f);
    std::puts("PASS clock reserve, cold-onset ramp, isolated impulse and float headroom.");
}
