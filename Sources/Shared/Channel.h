// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// One producer in the HAL plug-in and one consumer in a separate, unprivileged
// system service. Only lock-free data crosses the boundary. No process pointers.
#pragma once
#include <mach/mach_time.h>
#include <CoreFoundation/CoreFoundation.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <sys/mman.h>
#include <xpc/xpc.h>
namespace link04 {
constexpr char service[] = "local.displayvolumelab.Relay";
constexpr UInt32 version = 0x444c0503, capacity = 32768, limit = 24576, mask = capacity - 1;
static_assert(std::atomic<UInt64>::is_always_lock_free && std::atomic<float>::is_always_lock_free);
struct alignas(128) Channel {
    UInt32 magic = version;
    std::atomic<UInt32> running{0};
    std::atomic<float> left{.25f}, right{.25f};
    std::atomic<bool> mute{false};
    alignas(128) std::atomic<UInt64> write{0}, time{0}, dropped{0}, peak{0};
    std::atomic<UInt32> width{0}, late{0};
    alignas(128) std::atomic<UInt64> read{0}, rendered{0}, dry{0}, trim{0}, shorter{0}, longer{0};
    std::atomic<int> phase{-1}, error{0}, wait{-1}, lead{-1};
    std::atomic<UInt32> id{0}, actual{0}, requested{0}, applied{0}, physical{0}, safety{0}, changes{0};
    std::atomic<bool> active{false}, prime{true}, protect{false};
    std::atomic<float> peakOut{0};
    std::atomic<UInt32> clients{0}, hooks{0}, paced{0};
    // Keep timestamps per group of 16 frames. Core Audio's normal block
    // sizes are multiples of 16. For irregular sizes record the first stamp.
    static constexpr UInt32 group = 16;
    alignas(128) std::array<std::atomic<UInt64>, capacity> ring{};
    alignas(128) std::array<std::atomic<UInt64>, capacity / group> stamp{};
    UInt64 advance(UInt64 target) {
        UInt64 before = read.load(std::memory_order_acquire);
        while (before < target)
            if (read.compare_exchange_weak(before, target, std::memory_order_acq_rel))
                return target - before;
        return 0;
    }
    UInt32 queued() const {
        auto w = write.load(std::memory_order_acquire), r = read.load(std::memory_order_acquire);
        return UInt32(w > r ? std::min<UInt64>(w - r, limit) : 0);
    }
    void store(const float *p, UInt32 n) {
        if (!p || !n)
            return;
        if (n > limit) {
            auto over = n - limit;
            p += 2ull * over;
            n = limit;
            dropped.fetch_add(over, std::memory_order_relaxed);
        }
        auto start = write.load(std::memory_order_relaxed), now = mach_absolute_time();
        for (UInt32 f = 0; f < n; f++) {
            auto index = (start + f) & mask;
            ring[index].store(UInt64(std::bit_cast<UInt32>(p[2 * f])) |
                                  (UInt64(std::bit_cast<UInt32>(p[2 * f + 1])) << 32),
                              std::memory_order_relaxed);
        }
        for (auto pos = (start + group - 1) & ~UInt64(group - 1); pos < start + n; pos += group) {
            stamp[(pos & mask) / group].store(now, std::memory_order_relaxed);
        }
        const auto end = start + n;
        width.store(n, std::memory_order_relaxed);
        time.store(now, std::memory_order_relaxed);
        write.store(end, std::memory_order_release);
        if (end > limit) {
            auto lost = advance(end - limit);
            if (lost)
                dropped.fetch_add(lost, std::memory_order_relaxed);
        }
        auto q = queued();
        if (q > peak.load(std::memory_order_relaxed))
            peak.store(q, std::memory_order_relaxed);
    }
    CFStringRef status(bool ok) const {
        char s[1400];
        UInt32 q = queued();
        std::snprintf(
            s, sizeof(s),
            "running=%u,target=%s,available=%s,published=%s,priming=%s,queuedFrames=%u,queuedMS=%.3f,"
            "bufferFrames=%u,targetBufferFrames=%u,targetIOFrames=%u,targetIOMS=%.3f,dropped=%llu,underruns=%"
            "llu,sampleRate=48000,targetStartError=%d,version=0.5.2,writeBlock=%u,written=%llu,read=%llu,"
            "trimmed=%llu,compressed=%llu,stretched=%llu,guard=%u,phaseFrames=%d,peak=%llu,late=%u,targetID=%"
            "u,waitUS=%d,leadUS=%d,mode=%u,applied=%u,changes=%u,outPeak=%.9g,safety=%u,clients=%u,hooks=%u,"
            "paced=%u",
            running.load(), active.load() ? "yes" : "no", ok ? "yes" : "no", ok ? "yes" : "no",
            prime.load() ? "yes" : "no", q, q / 48., width.load(), physical.load(), actual.load(),
            actual.load() / 48., dropped.load(), dry.load(), error.load(), width.load(), write.load(),
            rendered.load(), trim.load(), shorter.load(), longer.load(), UInt32(protect.load()), phase.load(),
            peak.load(), late.load(), id.load(), wait.load(), lead.load(), requested.load(), applied.load(),
            changes.load(), double(peakOut.load()), safety.load(), clients.load(), hooks.load(),
            paced.load());
        return CFStringCreateWithCString(nullptr, s, kCFStringEncodingUTF8);
    }
};
constexpr size_t bytes = (sizeof(Channel) + 16383) & ~size_t(16383);
} // namespace link04
