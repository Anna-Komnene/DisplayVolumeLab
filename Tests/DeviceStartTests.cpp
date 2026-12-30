// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// The physical client may pull multiple blocks before AudioDeviceStart
// returns. Exercise burst reads and a staggered 128 -> 256 transition.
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
void at(unsigned frame) {
    clockTick = AudioConvertNanosToHostTime(1000000000ULL + UInt64(frame) * 1000000000 / 48000);
}
void startup(unsigned quantum, unsigned burst) {
    link04::Channel ch{};
    receiver::shared = &ch;
    receiver::reset();
    ch.running = 1;
    ch.applied = quantum;
    std::array<float, 512> in{}, out{};
    for (unsigned t = 0; t < 3072; t += quantum) {
        at(t);
        ch.store(in.data(), quantum);
    }
    receiver::gStartupUntil = UINT64_MAX;
    // Pull hardware callbacks faster than the producer can supply them.
    for (unsigned i = 0; i < burst; ++i) {
        at(3072 - quantum / 2 + 3 * i);
        assert(receiver::FetchFrames(out.data(), quantum) == quantum);
    }
    at(3072 + 1152);
    receiver::gStartupUntil = clockTick;
    for (unsigned i = 0; i < 48000; i += quantum) {
        at(3072 + i);
        ch.store(in.data(), quantum);
        at(3072 + i + quantum / 2);
        assert(receiver::FetchFrames(out.data(), quantum) == quantum);
    }
    assert(!ch.dry && !ch.dropped && ch.queued() <= quantum);
    assert(ch.write == ch.trim + ch.rendered + ch.queued());
    receiver::shared = nullptr;
}
void fallback() {
    link04::Channel ch{};
    receiver::shared = &ch;
    receiver::reset();
    ch.running = 1;
    ch.applied = 128;
    std::array<float, 512> in{}, out{};
    auto push = [&](unsigned frame, unsigned n) {
        at(frame);
        ch.store(in.data(), n);
        at(frame + 64);
    };
    push(0, 128);
    assert(receiver::FetchFrames(out.data(), 128) == 128);
    at(192);
    assert(!receiver::FetchFrames(out.data(), 128) && ch.dry == 1 && ch.protect);
    for (unsigned i : {256u, 384u}) {
        push(i, 128);
        assert(!receiver::FetchFrames(out.data(), 128) && ch.prime);
    }
    for (unsigned i = 512; i < 8192; i += 128) {
        push(i, 128);
        assert(receiver::FetchFrames(out.data(), 128) == 128 && ch.queued() == 256);
    }
    ch.applied = 256;
    // HDMI doubled its request before the producer switched to 256.
    at(8192);
    assert(receiver::FetchFrames(out.data(), 256) == 256 && ch.dry == 1);
    push(8192, 256);
    assert(receiver::FetchFrames(out.data(), 256) == 256 && ch.dry == 1);
    at(8500);
    assert(!receiver::FetchFrames(out.data(), 256) && ch.dry == 2 && ch.lastDryMissing == 256);
    receiver::shared = nullptr;
}
} // namespace
int main() {
    for (unsigned n : {128u, 256u})
        for (unsigned i = 1; i <= 1536 / n; ++i)
            startup(n, i);
    fallback();
    std::puts("PASS 18 device-start bursts, complete fallback blocks and true missing-block reporting.");
}
