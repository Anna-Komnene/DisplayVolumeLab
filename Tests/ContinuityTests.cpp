// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Accelerated offline continuity check. Both clocks share a simulated
// 48 kHz timeline. Neither a HAL client nor actual playback is used.
#include <CoreAudio/CoreAudio.h>
#include <CoreAudio/HostTime.h>
#include <mach/mach_time.h>
#include <xpc/xpc.h>
#include <chrono>
#include <new>
#include <cstdio>
#include <cstring>
#include <cassert>
static UInt64 stamp;
#define mach_absolute_time() stampClock()
#define AudioGetCurrentHostTime() stampClock()
static inline UInt64 stampClock() { return stamp; }
#include "Receiver.h"
#undef mach_absolute_time
#undef AudioGetCurrentHostTime
int main() {
    using namespace link04;
    constexpr UInt64 rate = 48000, hours = 8, total = hours * rate * 3600;
    constexpr UInt32 n = 128;
    static_assert(total % n == 0 && total < UINT32_MAX);
    auto address = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_ANON | MAP_SHARED, -1, 0);
    assert(address != MAP_FAILED);
    auto region = xpc_shmem_create(address, bytes);
    assert(region);
    auto *w = new (address) Channel{};
    void *other = nullptr;
    auto length = xpc_shmem_map(region, &other);
    assert(other && length >= sizeof(Channel));
    receiver::shared = static_cast<Channel *>(other);
    receiver::reset();
    w->storeGain({1, .5f, .25f, 1.f, .5f, false});
    w->running = 1;
    w->diagnosticsUntil = UINT64_MAX;
    std::array<float, 2*n> in, expected, audio;
    AudioBufferList buffers{1, {{2, sizeof(audio), audio.data()}}};
    auto ticks = [](UInt64 frame) {
        return AudioConvertNanosToHostTime(1000000000ULL + frame * 1000000000ULL / rate);
    };
    const auto start = std::chrono::steady_clock::now();
    for (UInt64 base = 0; base < total; base += n) {
        // Bijective 32-bit frame tags split across stereo. Both signs and
        // magnitudes vary by channel, neither channel can contain a zero.
        for (UInt32 j = 0; j < n; ++j) {
            const auto idx = UInt32(base + j);
            const auto lo = idx & 65535u, hi = (idx >> 16) ^ lo;
            in[2*j] = float(1 + lo) / 65536;
            in[2*j+1] = -float(1 + hi) / 65536;
            expected[2*j] = float(1 + lo) / 131072;
            expected[2*j+1] = -float(1 + hi) / 262144;
        }
        stamp = ticks(base);
        w->store(in.data(), n);
        stamp = ticks(base + n / 2);
        auto status = receiver::render(0, nullptr, nullptr, nullptr, &buffers, nullptr, nullptr);
        if (status || w->dry || w->dropped || w->trim || w->shorter || w->longer ||
            w->read != base+n || w->write != base+n || w->rendered != base+n || w->queued() ||
            w->prime || w->protect || w->actual != n || w->wait != 1333 ||
            std::memcmp(audio.data(), expected.data(), sizeof(audio)) != 0) {
            std::fprintf(stderr, "FAIL callback=%llu frame=%llu read=%llu render=%llu wait=%d\n",
                         base/n, base, w->read.load(), w->rendered.load(), w->wait.load());
            for (unsigned i = 0; i < 2*n; ++i)
                if (audio[i] != expected[i]) {
                    std::fprintf(stderr, "sample=%u obtained=%g expected=%g\n", i, audio[i], expected[i]);
                    break;
                }
            return 1;
        }
    }
    double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
    std::printf("PASS version=%08x hours=%llu rate=%llu quantum=%u phaseFrames=64 callbacks=%llu frames=%llu "
                "samples=%llu wraps=%llu dry=%llu dropped=%llu trim=%llu shorter=%llu longer=%llu "
                "queued=%u gainL=.5 gainR=.25 sampleMismatches=0 elapsedSeconds=%.3f\n",
                w->magic, hours, rate, n, total / n, w->rendered.load(), total*2, total/capacity, w->dry.load(),
                w->dropped.load(), w->trim.load(), w->shorter.load(), w->longer.load(), w->queued(), elapsed);
    receiver::shared = nullptr;
    munmap(address, bytes);
    munmap(other, length);
    xpc_release(region);
}
