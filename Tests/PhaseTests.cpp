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
#include "Recovery.h"
#undef AudioGetCurrentHostTime
#undef mach_absolute_time

namespace {
constexpr unsigned block = 128;
void at(double frame) {
    clockTick = AudioConvertNanosToHostTime(1000000000ULL + UInt64(frame * 1.e9 / 48000));
}
struct Stream {
    link04::Channel s;
    std::array<float, 4 * block> in{};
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
    void tone(double time, unsigned frames) {
        static const auto wave = [] {
            std::array<float, 97> samples{};
            for (unsigned i = 0; i < samples.size(); ++i)
                samples[i] = float(.625 * std::cos(2 * std::numbers::pi * i / samples.size()));
            return samples;
        }();
        assert(2 * frames <= in.size());
        const auto index = s.write.load();
        for (unsigned i = 0; i < frames; ++i) {
            in[2*i] = wave[(index + i) % wave.size()];
            in[2*i+1] = -in[2*i];
        }
        at(time);
        s.store(in.data(), frames);
    }
    unsigned take(double time, unsigned frames = block) {
        assert(2 * frames <= out.size());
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
    unsigned next = 0;
    UInt32 state = 234617654;
    x.s.diagnosticsUntil = UINT64_MAX;
    bool started = false;
    for (unsigned k = 0; k < 12000; ++k) {
        state = 1664525u * state + 1013904223u;
        const int offset = k ? int((state >> 8) % (2 * deviation + 1)) - int(deviation) : 0;
        const auto time = phase + k * quantum * (1. + ppm / 1.e6) + offset;
        while (next <= time) {
            x.tone(next, block);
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

// Hold the clock offset for several full block slips. An injected stall lasts
// three callbacks, then the producer catches up on the very next callback.
void drift(unsigned width, unsigned quantum, int ppm, unsigned stalls, unsigned applied) {
    Stream x;
    x.s.applied = applied;
    link04::ReserveRecovery recovery;
    unsigned next = 0, watchdog = 4800;
    const unsigned seconds = stalls ? 240 : 120;
    bool continuous = false;
    float previous = 0;
    for (unsigned k = 0; k < seconds * 48000 / quantum; ++k) {
        const double t = quantum * .5 + k * quantum * (1. + ppm / 1.e6);
        const bool stalled = (stalls && k >= 10 && k < 13) || (stalls > 1 && k >= 3000 && k < 3003);
        const bool catchUp = (stalls && k == 13) || (stalls > 1 && k == 3003);
        while (!stalled && next <= t) {
            x.tone(catchUp ? t : next, width);
            next += width;
        }
        const auto n = x.take(t, quantum);
        // After priming, a short read is only expected during the injection.
        if (k >= 4 && !stalled)
            assert(n == quantum);
        for (unsigned i = 0; i < n; ++i) {
            const float sample = x.out[2*i];
            assert(std::abs(sample) < .64f && x.out[2*i+1] == -.5f * sample);
            if (continuous)
                assert(std::abs(sample - previous) < .06f);
            previous = sample;
            continuous = true;
        }
        if (n != quantum)
            continuous = false;
        if (t >= watchdog) {
            watchdog += 4800; // 100 ms while guarded, as in RelayService.
            if (recovery.observe(x.s.dry, x.s.rendered, x.s.protect, !x.s.prime,
                                 x.s.width, x.s.actual, x.s.applied))
                x.s.protect = false;
        }
    }
    assert(x.s.dry == stalls && !x.s.dropped && x.s.queued() <= 3 * std::max(width, quantum));
    assert(x.s.write + x.s.longer == x.s.rendered + x.s.shorter + x.s.trim + x.s.queued());
    assert(ppm < 0 ? x.s.longer > 0 : x.s.shorter > 0);
    if (stalls) {
        assert(x.s.protect);
        assert(recovery.attempted == (applied == 256));
    }
}

void shortTail(unsigned tail) {
    Stream x;
    x.in.fill(.5f);
    at(0);
    x.s.store(x.in.data(), 32);
    assert(x.take(24, 32) == 32);
    at(32);
    x.s.store(x.in.data(), 32);
    x.s.running = 0;
    assert(x.take(56, tail) == tail && x.take(56 + tail, 32) == 32 - tail);
    assert(!x.s.queued() && !x.s.dry && x.s.rendered == 64 && !receiver::invalidOutput);
}
} // namespace

int main() {
    for (unsigned tail : {0u, 48u, block})
        missedPause(tail);
    adjacentSessions();
    // In system mode the guard stays on. At 256 frames it releases once,
    // then latches after the second underrun. Both paths must track drift.
    drift(128, 128, -100, 1, 0);
    drift(256, 256, -200, 2, 256);
    for (int ppm : {-100, 100}) {
        drift(32, 32, ppm, 0, 0);
        for (unsigned quantum : {32u, 56u, 64u, 96u, 192u})
            drift(128, quantum, ppm, 0, 0);
    }
    for (unsigned tail = 1; tail < 32; ++tail)
        shortTail(tail);
    std::puts("PASS guarded drift, small and non-integral block ratios, and 1–31 frame tails.");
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
