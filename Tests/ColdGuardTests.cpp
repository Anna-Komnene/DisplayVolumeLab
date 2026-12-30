// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Model a cold mixer handoff, using 512-frame writes before 128/256-frame
// pacing. All times are synthetic. No client HAL I/O or playback.
#include <CoreAudio/CoreAudio.h>
#include <CoreAudio/HostTime.h>
#include <mach/mach_time.h>
#include <xpc/xpc.h>
#include <cassert>
#include <cstdio>
static UInt64 clockTick;
#define mach_absolute_time() clockTick
#define AudioGetCurrentHostTime() clockTick
#include "Receiver.h"
#undef mach_absolute_time
#undef AudioGetCurrentHostTime
namespace {
void at(double frame) {
    clockTick = AudioConvertNanosToHostTime(1000000000ULL + UInt64(frame * 1.e9 / 48000));
}
void handoff(unsigned quantum, unsigned delayMS, bool stalled) {
    link04::Channel ch{};
    receiver::shared = &ch;
    receiver::reset();
    ch.running = 1;
    ch.left = 1.f;
    ch.right = .5f;
    const auto backlog = quantum == 128 ? 7680u : 4096u;
    const auto pause = quantum == 128 ? 2u : 1u;
    const double ageUS = quantum == 128 ? 5662.5 : 7513.5;
    const double phase = ageUS * .048 - pause * quantum;
    std::array<float, 1024> in{}, out{};
    AudioBufferList b{1,{{2,quantum * 8,out.data()}}};
    for (unsigned j = 0; j < backlog; j += 512) {
        at(j);
        ch.store(in.data(), 512);
    }
    const auto gap = backlog + delayMS * 48 / quantum * quantum;
    const auto resume = gap + quantum * (pause + unsigned(stalled));
    unsigned next = backlog, marks = 0;
    for (unsigned t = backlog - 512; t < backlog + 48000; t += quantum) {
        if (t < gap || t >= resume)
            while (next <= t) {
                at(t);
                // An isolated, opposite-polarity click must survive the handoff.
                in[0] = next == gap ? .5f : 0.f;
                in[1] = -in[0];
                ch.store(in.data(), quantum);
                next += quantum;
            }
        at(t + phase);
        auto before = ch.rendered.load();
        assert(receiver::render(0, nullptr, nullptr, nullptr, &b, nullptr, nullptr) == noErr);
        if (ch.dry) {
            assert(stalled && ch.dry == 1 && ch.protect && ch.lastDryMissing == quantum);
            receiver::shared = nullptr;
            return;
        }
        assert(ch.rendered == before + quantum && !ch.dropped && !ch.protect);
        for (unsigned i = 0; i < quantum; ++i) {
            assert(out[2*i+1] == -.5f * out[2*i]);
            if (out[2*i] != 0.f) {
                assert(out[2*i] == .5f);
                ++marks;
            }
        }
    }
    assert(!stalled && marks == 1 && ch.queued() <= quantum);
    assert(!ch.shorter && ch.write + ch.longer == ch.trim + ch.rendered + ch.queued());
    receiver::shared = nullptr;
}
} // namespace
int main() {
    for (unsigned n : {128u, 256u}) {
        for (unsigned delay : {8u, 50u, 180u, 320u, 460u})
            handoff(n, delay, false);
        handoff(n, 50, true);
    }
    std::puts("PASS cold 512-to-128/256 pacing, bounded gaps, preserved impulses and genuine underruns.");
}
