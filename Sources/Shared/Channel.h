// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// One producer in the HAL plug-in and one consumer in a separate, unprivileged
// system service. Only lock-free data crosses the boundary. No process pointers.
#pragma once
#include <mach/mach_time.h>
#include <CoreAudio/HostTime.h>
#include <CoreFoundation/CoreFoundation.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <sys/mman.h>
#include <xpc/xpc.h>
namespace link04 {
constexpr char service[] = "local.displayvolumelab.Relay";
// Leave space for a cold HDMI start after a system audio restart. The
// emergency cap is independent of the receiver's normal one-block threshold.
constexpr UInt32 version = 0x444c0900, capacity = 65536, limit = 49152, mask = capacity - 1;
static_assert(std::has_single_bit(capacity) && capacity - limit >= 2 * 2048);
static_assert(std::atomic<UInt64>::is_always_lock_free && std::atomic<float>::is_always_lock_free);
struct GainSnapshot {
    UInt64 profile = 0;
    float left = .25f, right = .25f, leftRatio = 1.f, rightRatio = 1.f;
    bool muted = false;
};

struct alignas(128) Channel {
    UInt32 magic = version;
    std::atomic<UInt32> running{0};
    // Published before the stopped-to-running edge. A quick restart can
    // otherwise be invisible between consecutive physical callbacks.
    std::atomic<UInt64> sessionStart{0};
    std::atomic<float> left{.25f}, right{.25f};
    std::atomic<bool> mute{false};
    std::atomic<float> leftRatio{1.f}, rightRatio{1.f};
    std::atomic<UInt64> profile{0}, gainRevision{0}, routeEpoch{0};
    alignas(128) std::atomic<UInt64> write{0}, time{0}, dropped{0}, peak{0};
    std::atomic<UInt32> width{0}, late{0};
    // Exclusive end of the last block containing a nonzero sample in either
    // channel. The single producer publishes this bound before releasing write.
    std::atomic<UInt64> nonSilentEnd{0};
    alignas(128) std::atomic<UInt64> read{0}, rendered{0}, dry{0}, trim{0}, shorter{0}, longer{0};
    std::atomic<int> phase{-1}, error{0}, wait{-1}, lead{-1};
    std::atomic<UInt32> id{0}, actual{0}, requested{0}, applied{0}, physical{0}, safety{0}, changes{0};
    std::atomic<bool> active{false}, prime{true}, protect{false};
    std::atomic<float> peakOut{0};
    std::atomic<UInt32> clients{0}, hooks{0}, paced{0};
    // Last cold start, in microseconds. No audio data or device identity.
    std::atomic<UInt64> startTime{0};
    std::atomic<UInt32> setupUS{0}, createUS{0}, startUS{0}, callbackUS{0}, initialFrames{0};
    std::atomic<UInt32> lastDryWidth{0}, lastDryQuantum{0}, lastDryMissing{0};
    std::atomic<UInt64> lastDryAgeUS{0};
    // The start interval ends at callback entry, not at the loudspeaker.
    std::atomic<UInt32> mixerUS{0};
    std::atomic<SInt64> firstOutputUS{-1};
    // Only stat readers request detailed metering. No timer or IPC from I/O.
    std::atomic<UInt64> diagnosticsUntil{0}, measuredAt{0};
    static UInt64 diagnosticWindow() { return AudioConvertNanosToHostTime(100000000); }
    void requestDiagnostics() {
        diagnosticsUntil.store(mach_absolute_time() + diagnosticWindow(), std::memory_order_relaxed);
    }
    // Keep timestamps per group of 16 frames. Core Audio's normal block
    // sizes are multiples of 16. For irregular sizes record the first stamp.
    static constexpr UInt32 group = 16;
    alignas(128) std::array<std::atomic<UInt64>, capacity> ring{};
    alignas(128) std::array<std::atomic<UInt64>, capacity / group> stamp{};
    void beginSession() {
        sessionStart.store(write.load(std::memory_order_acquire), std::memory_order_release);
    }
    // The driver serializes writers under its existing control lock. The relay
    // takes a coherent snapshot for persistence without locking across processes.
    // Rendering still reads the three gain controls directly, without retries.
    void storeGain(const GainSnapshot &v) {
        ++gainRevision; // odd while updating
        left = v.left;
        right = v.right;
        leftRatio = v.leftRatio;
        rightRatio = v.rightRatio;
        mute = v.muted;
        profile.store(v.profile, std::memory_order_release);
        ++gainRevision;
    }
    std::optional<GainSnapshot> gainSnapshot() const {
        // Never spin if the writer was interrupted mid-update.
        for (int n = 0; n < 3; ++n) {
            const auto before = gainRevision.load();
            if (before & 1)
                continue;
            GainSnapshot v{profile.load(), left.load(), right.load(),
                           leftRatio.load(), rightRatio.load(), mute.load()};
            if (before == gainRevision.load())
                return v;
        }
        return std::nullopt;
    }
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
        const auto end = start + n;
        // Check the first frame before scanning. Ordinary audio takes only
        // this branch. Integer bits preserve subnormals even in flush-to-zero
        // mode; both signs of zero are exact digital silence.
        UInt32 bits = std::bit_cast<UInt32>(p[0]) | std::bit_cast<UInt32>(p[1]);
        if (!(bits & 0x7fffffffU)) {
            for (UInt32 i = 2; i < 2 * n; ++i)
                bits |= std::bit_cast<UInt32>(p[i]);
        }
        const bool signal = bits & 0x7fffffffU;
        const auto last = signal ? 0 : nonSilentEnd.load(std::memory_order_relaxed);
        // Never leave stale audio in a slot, including the history used by
        // the fractional filter. Only skip stores once the whole ring is zero.
        if (signal || (last && start - last < capacity)) {
            for (UInt32 f = 0; f < n; f++) {
                auto index = (start + f) & mask;
                ring[index].store(UInt64(std::bit_cast<UInt32>(p[2 * f])) |
                                      (UInt64(std::bit_cast<UInt32>(p[2 * f + 1])) << 32),
                                  std::memory_order_relaxed);
            }
        }
        if (signal)
            nonSilentEnd.store(end, std::memory_order_relaxed);
        for (auto pos = (start + group - 1) & ~UInt64(group - 1); pos < start + n; pos += group) {
            stamp[(pos & mask) / group].store(now, std::memory_order_relaxed);
        }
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
        char s[1800];
        UInt32 q = queued();
        const auto stampTime = measuredAt.load(std::memory_order_acquire);
        const auto now = mach_absolute_time();
        const bool sampled = stampTime && now >= stampTime && now - stampTime < diagnosticWindow();
        std::snprintf(
            s, sizeof(s),
            "running=%u,target=%s,available=%s,published=%s,priming=%s,queuedFrames=%u,queuedMS=%.3f,"
            "bufferFrames=%u,targetBufferFrames=%u,targetIOFrames=%u,targetIOMS=%.3f,dropped=%llu,underruns=%"
            "llu,sampleRate=48000,targetStartError=%d,version=1.0.0,writeBlock=%u,written=%llu,read=%llu,"
            "trimmed=%llu,compressed=%llu,stretched=%llu,guard=%u,phaseFrames=%d,peak=%llu,late=%u,targetID=%"
            "u,waitUS=%d,leadUS=%d,mode=%u,applied=%u,changes=%u,outPeak=%.9g,safety=%u,clients=%u,hooks=%u,"
            "paced=%u,routeEpoch=%llu,setupUS=%u,createUS=%u,startUS=%u,callbackUS=%u,initialFrames=%u,"
            "lastDryWidth=%u,lastDryQuantum=%u,lastDryMissing=%u,lastDryAgeUS=%llu,"
            "mixerUS=%u,firstOutputUS=%lld,diagnosticsReady=%u",
            running.load(), active.load() ? "yes" : "no", ok ? "yes" : "no", ok ? "yes" : "no",
            prime.load() ? "yes" : "no", q, q / 48., width.load(), physical.load(), actual.load(),
            actual.load() / 48., dropped.load(), dry.load(), error.load(), width.load(), write.load(),
            rendered.load(), trim.load(), shorter.load(), longer.load(), UInt32(protect.load()), phase.load(),
            peak.load(), late.load(), id.load(), sampled ? wait.load() : -1, sampled ? lead.load() : -1,
            requested.load(), applied.load(), changes.load(), sampled ? double(peakOut.load()) : 0.,
            safety.load(), clients.load(), hooks.load(),
            paced.load(), routeEpoch.load(), setupUS.load(), createUS.load(), startUS.load(),
            callbackUS.load(), initialFrames.load(), lastDryWidth.load(), lastDryQuantum.load(),
            lastDryMissing.load(), lastDryAgeUS.load(), mixerUS.load(), firstOutputUS.load(), UInt32(sampled));
        return CFStringCreateWithCString(nullptr, s, kCFStringEncodingUTF8);
    }
};
constexpr size_t bytes = (sizeof(Channel) + 16383) & ~size_t(16383);
} // namespace link04
