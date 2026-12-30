// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Use real shared-channel writes and physical callback code with a virtual
// 48 kHz clock. This test never starts an audio device.
#include <CoreAudio/CoreAudio.h>
#include <CoreAudio/HostTime.h>
#include <mach/mach_time.h>
#include <xpc/xpc.h>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <numbers>
static UInt64 clockTick;
#define mach_absolute_time() clockTick
#define AudioGetCurrentHostTime() clockTick
#include "Receiver.h"
#undef AudioGetCurrentHostTime
#undef mach_absolute_time

namespace {
constexpr unsigned block = 128;
void at(double frame) {
    clockTick = AudioConvertNanosToHostTime(1000000000ULL + UInt64(frame * 1.e9 / 48000));
}
struct Stream {
    link04::Channel s;
    std::array<float, 2 * block> in{};
    std::array<float, 4 * block> out{};
    AudioBufferList buffers{1, {{2, 0, out.data()}}};
    Stream() {
        receiver::shared = &s;
        receiver::reset();
        s.beginSession();
        s.running = 1;
        s.storeGain({1, 1, .5f, 1, .5f, false});
    }
    ~Stream() { receiver::shared = nullptr; }
    void restart() {
        // The physical callback misses both edges of the pause.
        s.running = 0;
        s.beginSession();
        s.running = 1;
    }
    unsigned take(double time, unsigned frames = block) {
        at(time);
        buffers.mBuffers[0].mDataByteSize = frames * 8;
        const auto before = s.rendered.load();
        assert(receiver::render(0, nullptr, nullptr, nullptr, &buffers, nullptr, nullptr) == noErr);
        return unsigned(s.rendered.load() - before);
    }
};

void missedPause(unsigned tail) {
    Stream x;
    x.in.fill(.5f);
    at(0);
    x.s.store(x.in.data(), block);
    assert(x.take(64) == block);
    if (tail) {
        at(128);
        x.s.store(x.in.data(), tail);
    }
    x.restart();
    assert(x.take(192) == tail);
    for (unsigned i = 0; i < block; ++i)
        assert(x.out[2*i] == (i < tail ? .5f : 0.f));
    assert(!x.take(320) && x.s.prime && !x.s.dry);
    x.in.fill(-.25f);
    at(384);
    x.s.store(x.in.data(), block);
    assert(!x.take(448) && x.s.prime);
    at(512);
    x.s.store(x.in.data(), block);
    assert(x.take(576) == block && !x.s.dry && !x.s.protect && !x.s.prime);
    assert(x.out[0] == -.25f && x.out[1] == -.125f);
    // A real missing block later in the same run must still count.
    assert(x.take(704) == block);
    assert(!x.take(832) && x.s.dry == 1 && x.s.protect && x.s.prime);
    assert(x.s.lastDryQuantum == block && x.s.lastDryWidth == block &&
           x.s.lastDryMissing == block && x.s.lastDryAgeUS >= 6666 && x.s.lastDryAgeUS <= 6667);
}

void adjacentSessions() {
    Stream x;
    x.in.fill(.25f);
    at(0);
    x.s.store(x.in.data(), block);
    assert(x.take(64) == block);
    at(128);
    x.s.store(x.in.data(), block / 2);
    x.restart();
    x.in.fill(-.5f);
    at(192);
    x.s.store(x.in.data(), block);
    assert(x.take(224) == block && !x.s.dry);
    for (unsigned i = 0; i < block; ++i)
        assert(x.out[2*i] == (i < block / 2 ? .25f : -.5f));
    assert(x.take(352) == block / 2);
    assert(x.s.dry == 1 && x.s.lastDryMissing == block / 2 && x.s.protect);
}

void jitter(unsigned quantum, unsigned phase, int ppm, unsigned deviation) {
    Stream x;
    std::array<float, 97> wave{};
    for (unsigned i = 0; i < wave.size(); ++i)
        wave[i] = float(.625 * std::cos(2 * std::numbers::pi * i / wave.size()));
    unsigned next = 0, index = 0;
    UInt32 state = 234617654;
    bool started = false;
    for (unsigned k = 0; k < 12000; ++k) {
        state = 1664525u * state + 1013904223u;
        const int offset = k ? int((state >> 8) % (2 * deviation + 1)) - int(deviation) : 0;
        const auto time = phase + k * quantum * (1. + ppm / 1.e6) + offset;
        while (next <= time) {
            for (unsigned i = 0; i < block; ++i) {
                x.in[2*i] = wave[index++ % wave.size()];
                x.in[2*i+1] = -x.in[2*i];
            }
            at(next);
            x.s.store(x.in.data(), block);
            next += block;
        }
        const auto rendered = x.take(time, quantum);
        if (!started && !rendered) {
            assert(k < 3);
            continue;
        }
        started = true;
        assert(rendered == quantum && !x.s.dry && !x.s.dropped && !x.s.protect);
        float peak = 0;
        for (unsigned i = 0; i < quantum; ++i) {
            assert(x.out[2*i+1] == -.5f * x.out[2*i]);
            peak = std::max(peak, std::abs(x.out[2*i]));
        }
        assert(peak > .60f && peak < .64f && x.s.peakOut == peak);
    }
    assert(started && x.s.queued() <= 3 * block);
    assert(x.s.write + x.s.longer == x.s.rendered + x.s.shorter + x.s.trim + x.s.queued());
}
} // namespace

int main() {
    for (unsigned tail : {0u, 48u, block})
        missedPause(tail);
    adjacentSessions();
    for (unsigned n : {block, 2 * block})
        for (int ppm : {-200, 100, 200})
            for (unsigned phase : {1u, 64u, 124u})
                for (unsigned deviation : {24u, 32u})
                    jitter(n, phase, ppm, deviation);
    // Exercise all vector tails with unaligned input and out-of-range sentinels.
    std::array<float, 41> samples{};
    for (unsigned n = 1; n < 40; ++n) {
        samples.fill(.125f);
        samples[0] = samples[n+1] = 3.f;
        samples[n] = -1.25f;
        assert(receiver::peakMagnitude(samples.data() + 1, n) == 1.25f);
    }
    std::puts("PASS rapid restarts, true full and partial underruns, 36 drift/jitter cases and peak tails.");
}
