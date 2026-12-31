// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#pragma once
#include "Channel.h"
#include "AudioLimits.h"
#include <CoreAudio/CoreAudio.h>
#include <CoreAudio/HostTime.h>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
#include <cmath>
#include <cstring>
#include <limits>
namespace receiver {
using link04::Channel;
inline Channel *shared = nullptr; // replaced only after synchronous teardown of the physical I/O proc.
constexpr UInt32 kRingCapacityFrames = link04::capacity, kMaxQueuedFrames = link04::limit,
                 kMaxDeviceBlock = mi::maxOutputFrames, kBytesPerFrame = 8;
// Local to the receiver, cleared only after the old callback has stopped.
inline std::atomic<bool> invalidOutput{false};
inline std::atomic<UInt64> gDrainDeadline{1}, gRelayEpoch{0};
inline std::atomic<bool> gWarmStart{false};
// On some HDMI sinks the first callbacks arrive in a burst, well before
// AudioDeviceStart returns. The control queue owns the end of this interval.
inline std::atomic<UInt64> gStartupUntil{0};
inline UInt32 PrebufferFramesFor(UInt32 n) { return n; }
inline UInt64 AdvanceReadPositionAtLeast(UInt64 target) { return shared->advance(target); }
#define DVL_RECEIVER
#define gRunningClients shared->running
#define gRing shared->ring
#define gWritePosition shared->write
#define gReadPosition shared->read
#define gWriteBlock shared->width
#define gLastWriteTicks shared->time
#define gRelayPriming shared->prime
#define gFramesRead shared->rendered
#define gVolumeLeft shared->left
#define gVolumeRight shared->right
#define gMute shared->mute
#define gUnderruns shared->dry
#define gProtect shared->protect
#define gPhaseFrames shared->phase
#define gSilentRemoved shared->trim
#define gCompressed shared->shorter
#define gStretched shared->longer
#include "Relay.h"
#undef DVL_RECEIVER
#undef gRunningClients
#undef gRing
#undef gWritePosition
#undef gReadPosition
#undef gWriteBlock
#undef gLastWriteTicks
#undef gRelayPriming
#undef gFramesRead
#undef gVolumeLeft
#undef gVolumeRight
#undef gMute
#undef gUnderruns
#undef gProtect
#undef gPhaseFrames
#undef gSilentRemoved
#undef gCompressed
#undef gStretched
inline void clearDiagnostics(Channel *s) {
    s->measuredAt = 0;
    s->wait = s->lead = -1;
    s->peakOut = 0.f;
}
inline void reset() {
    invalidOutput.store(false, std::memory_order_relaxed);
    gStartupUntil.store(0, std::memory_order_relaxed);
    ++gRelayEpoch;
    gWarmStart = false;
    if (shared) {
        shared->prime = true;
        shared->protect = false;
        shared->actual = 0;
        clearDiagnostics(shared);
        shared->phase = -1;
    }
}
inline std::atomic<UInt64> lastCallback{0};
// Both stereo layouts need an exact peak, including the final partial vector.
// FMAXNM ignores a NaN lane as std::max(previous, sample) would.
inline float peakMagnitude(const float *p, unsigned length) {
    unsigned i = 0;
    float peak = 0;
#if defined(__aarch64__)
    float32x4_t a = vdupq_n_f32(0), b = a;
    for (; i + 7 < length; i += 8) {
        a = vmaxnmq_f32(a, vabsq_f32(vld1q_f32(p + i)));
        b = vmaxnmq_f32(b, vabsq_f32(vld1q_f32(p + i + 4)));
    }
    peak = vmaxnmvq_f32(vmaxnmq_f32(a, b));
#endif
    for (; i < length; ++i)
        peak = std::max(peak, std::abs(p[i]));
    return peak;
}
inline UInt32 stereoFrames(const AudioBufferList *out) {
    if (!out || !out->mNumberBuffers)
        return 0;
    const auto &first = out->mBuffers[0];
    if (!first.mData)
        return 0;
    if (out->mNumberBuffers == 1 && first.mNumberChannels == 2 && first.mDataByteSize % kBytesPerFrame == 0)
        return first.mDataByteSize / kBytesPerFrame;
    if (out->mNumberBuffers == 2 && first.mNumberChannels == 1 && first.mDataByteSize % sizeof(float) == 0) {
        const auto &second = out->mBuffers[1];
        if (second.mNumberChannels == 1 && second.mData && second.mDataByteSize == first.mDataByteSize)
            return first.mDataByteSize / sizeof(float);
    }
    return 0;
}
inline float outputPeak(const AudioBufferList *out, UInt32 n) {
    float peak = 0;
    // Either one interleaved buffer or two mono buffers. Bound each scan to
    // the rendered block even if a malformed list advertises extra space.
    for (UInt32 index = 0; index < out->mNumberBuffers; ++index) {
        const auto &buffer = out->mBuffers[index];
        if (!buffer.mData)
            continue;
        const float *p = static_cast<const float *>(buffer.mData);
        const unsigned length = std::min<unsigned>(buffer.mDataByteSize / sizeof(float), n * 2);
        peak = std::max(peak, peakMagnitude(p, length));
    }
    return peak;
}
inline void recordDiagnostics(Channel *s, UInt64 now, const AudioTimeStamp *future, UInt32 n, UInt64 pos,
                              UInt64 rendered, float peak) {
    if (future && (future->mFlags & kAudioTimeStampHostTimeValid) && future->mHostTime > now)
        s->lead = int(AudioConvertHostTimeToNanos(future->mHostTime - now) / 1000);
    else
        s->lead = -1;
    const auto end = s->read.load();
    if (end >= pos + n && end <= pos + n + (n + 127) / 128 &&
        s->rendered.load() == rendered + n) {
        // Include the small extra advance during fractional catch-up. Exclude
        // pruning and whole-cycle edits where a linear estimate is misleading.
        UInt64 elapsed = 0;
        unsigned valid = 0;
        for (unsigned j = 0; j < 4; j++) {
            auto stamp = s->stamp[((pos + (2 * j + 1) * (end - pos) / 8) & link04::mask) / Channel::group].load(
                std::memory_order_relaxed);
            if (stamp && now > stamp) {
                elapsed += now - stamp;
                ++valid;
            }
        }
        s->wait = valid ? int(AudioConvertHostTimeToNanos(elapsed / valid) / 1000) : -1;
    } else
        s->wait = -1;
    s->peakOut = peak;
    s->measuredAt.store(now, std::memory_order_release);
}
inline OSStatus render(AudioObjectID, const AudioTimeStamp *, const AudioBufferList *, const AudioTimeStamp *,
                       AudioBufferList *out, const AudioTimeStamp *future, void *) {
    auto now = AudioGetCurrentHostTime();
    const UInt32 n = stereoFrames(out);
    auto *s = shared;
    if (!s || !n || n > kMaxDeviceBlock || invalidOutput.load(std::memory_order_relaxed)) {
        for (UInt32 i = 0; out && i < out->mNumberBuffers; ++i)
            if (out->mBuffers[i].mData)
                std::memset(out->mBuffers[i].mData, 0, out->mBuffers[i].mDataByteSize);
        if (s && !invalidOutput.load(std::memory_order_relaxed)) {
            s->actual = n;
            clearDiagnostics(s);
            s->error = kAudioDeviceUnsupportedFormatError;
            invalidOutput.store(true, std::memory_order_release);
        }
        return noErr;
    }
    lastCallback.store(now, std::memory_order_relaxed);
    if (!s->actual.load(std::memory_order_relaxed)) {
        const auto started = s->startTime.load();
        s->callbackUS = started && now > started ? UInt32(AudioConvertHostTimeToNanos(now - started) / 1000) : 0;
        s->initialFrames = s->queued();
    }
    // The physical clock keeps ticking during standby. No mixing, peak
    // scan or stamp reads are needed until the next producer or tail.
    if (!s->running.load(std::memory_order_acquire) && !s->queued()) {
        for (UInt32 i = 0; i < out->mNumberBuffers; ++i)
            if (out->mBuffers[i].mData)
                std::memset(out->mBuffers[i].mData, 0, out->mBuffers[i].mDataByteSize);
        if (s->actual.load(std::memory_order_relaxed) != n)
            s->actual = n;
        if (!gWarmStart.load(std::memory_order_relaxed) || !s->prime.load(std::memory_order_relaxed) ||
            s->measuredAt.load(std::memory_order_relaxed)) {
            clearDiagnostics(s);
            s->prime = true;
            gWarmStart = true;
        }
        return noErr;
    }
    s->actual = n;
    const bool measuring = now < s->diagnosticsUntil.load(std::memory_order_relaxed);
    const auto started = s->firstOutputUS.load(std::memory_order_relaxed) < 0
                             ? s->startTime.load(std::memory_order_relaxed)
                             : 0;
    const auto pos = measuring || started ? s->read.load(std::memory_order_relaxed) : 0;
    const auto rendered = measuring ? s->rendered.load(std::memory_order_relaxed) : 0;
    FillOutputBufferList(out, n);
    // Check the rendered samples (after mute and gain), including filter tails.
    // The first output is captured even if nobody was polling during startup.
    const auto signal = started ? s->nonSilentEnd.load(std::memory_order_relaxed) : 0;
    const bool candidate = signal && pos < signal + timing::radius &&
                           (gSink.targetGain[0] != 0.f || gSink.targetGain[1] != 0.f);
    if (measuring || candidate) {
        const auto peak = outputPeak(out, n);
        if (started && now >= started && peak > 0)
            s->firstOutputUS.store(SInt64(AudioConvertHostTimeToNanos(now - started) / 1000),
                                   std::memory_order_relaxed);
        if (measuring)
            recordDiagnostics(s, now, future, n, pos, rendered, peak);
    }
    if (!measuring && s->measuredAt.load(std::memory_order_relaxed))
        clearDiagnostics(s);
    if (!s->running.load() && !s->queued()) {
        s->prime = true;
        gWarmStart = true;
    }
    return noErr;
}
} // namespace receiver
