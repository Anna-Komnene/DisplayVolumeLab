// SPDX-License-Identifier: Apache-2.0 AND LicenseRef-MITNC-1.1
// Upstream portions remain Apache-2.0. Display Volume Lab modifications are MITNC-1.1. See NOTICE.
// Modified from boyan01/mac-display-volume relay code. The local 0.3 fork adds
// block-size-aware overlap, bounded phase correction and jitter protection.
// 0.4 includes this in the independent physical output client. All realtime storage is preallocated.
// No logging, service calls, timers, locks or allocation on either render thread.
static_assert(std::atomic<UInt64>::is_always_lock_free && std::atomic<float>::is_always_lock_free);
static_assert((kRingCapacityFrames & (kRingCapacityFrames - 1)) == 0);
constexpr UInt32 kMask = kRingCapacityFrames - 1;
#ifndef DVL_RECEIVER
std::atomic<UInt64> gSilentRemoved{0}, gCompressed{0}, gStretched{0};
std::atomic<UInt32> gWriteBlock{0};
std::atomic<UInt64> gLastWriteTicks{0}, gDrainDeadline{0}, gRelayEpoch{0};
std::atomic<bool> gProtect{false};
std::atomic<int> gPhaseFrames{-1};
std::atomic<UInt64> gPeakQueue{0};
std::atomic<UInt32> gDeadlineMiss{0};
#endif

// This state belongs solely to the target callback. A flush requests a reset by
// advancing the epoch; a control thread must not touch the realtime state.
struct SinkState {
    UInt64 epoch = ~UInt64(0);
    UInt64 sessionStart = 0;
    float gain[2] = {};
    float targetGain[2] = {};
    UInt32 rampLeft[2] = {};
    bool validGain = false;
    UInt32 countDown = 0, probeIn = 0;
    UInt32 resumeFrames = 0, coldFrames = 0;
    unsigned fraction = 0;
    UInt64 nextFrame = 0;
    UInt32 early = 0;
    UInt32 late = 0;
    bool first = true;
    UInt32 lastWidth=0, lastQuantum=0;
    int previousPhase = -1;
    int jitter = 0;
    UInt32 jitterTicks = 0;
    int spareTicks = 0;
};
SinkState gSink;

inline UInt64 pack(float left, float right) {
    return UInt64(std::bit_cast<UInt32>(left)) | (UInt64(std::bit_cast<UInt32>(right)) << 32);
}
inline float channel(UInt64 pair, unsigned c) { return std::bit_cast<float>(UInt32(pair >> (c * 32))); }
inline UInt64 frameAt(UInt64 pos) { return gRing[pos & kMask].load(std::memory_order_relaxed); }
inline bool digitalZero(UInt64 sample) {
    // A signed zero is silent. Never classify quiet music as startup padding.
    return (sample & 0x7fffffff7fffffffULL) == 0;
}
#ifndef DVL_RECEIVER
void StoreFrames(const Float32 *input, UInt32 frames) {
    if (!input || !frames)
        return;
    if (frames > kMaxQueuedFrames) {
        UInt32 skip = frames - kMaxQueuedFrames;
        input += size_t(skip) * kChannels;
        frames -= skip;
        gDroppedFrames.fetch_add(skip, std::memory_order_relaxed);
    }
    const UInt64 write = gWritePosition.load(std::memory_order_relaxed);
    for (UInt32 f = 0; f < frames; ++f)
        gRing[(write + f) & kMask].store(pack(input[2 * f], input[2 * f + 1]), std::memory_order_relaxed);
    const UInt64 end = write + frames;
    gFramesWritten.fetch_add(frames, std::memory_order_relaxed);
    gWriteBlock.store(frames, std::memory_order_relaxed);
    gLastWriteTicks.store(AudioGetCurrentHostTime(), std::memory_order_relaxed);
    gWritePosition.store(end, std::memory_order_release);
    // Emergency ceiling only. A large queue is never used as a startup threshold.
    if (end > kMaxQueuedFrames) {
        auto lost = AdvanceReadPositionAtLeast(end - kMaxQueuedFrames);
        if (lost)
            gDroppedFrames.fetch_add(lost, std::memory_order_relaxed);
    }
    UInt64 read = gReadPosition.load(std::memory_order_relaxed);
    if (end > read && end - read > gPeakQueue.load(std::memory_order_relaxed))
        gPeakQueue.store(end - read, std::memory_order_relaxed);
}

#endif
#include "Timing.h"
// A stretch must finish before the right filter wing reaches the end
// of published input, even at the smallest negotiated device quantum.
static_assert(mi::minOutputFrames > timing::radius);

UInt32 FetchFrames(Float32 *output, UInt32 frames) {
    if (!output || !frames)
        return 0;
    const UInt64 epoch = gRelayEpoch.load(std::memory_order_acquire);
    const bool running = gRunningClients.load(std::memory_order_acquire) > 0;
#ifdef DVL_RECEIVER
    const auto sessionStart = shared->sessionStart.load(std::memory_order_acquire);
#endif
    if (gSink.epoch != epoch) {
        gSink = SinkState{};
        gSink.epoch = epoch;
#ifdef DVL_RECEIVER
        gSink.sessionStart = sessionStart;
#endif
    }
    UInt64 pos = gReadPosition.load(std::memory_order_acquire);
    const UInt64 end = gWritePosition.load(std::memory_order_acquire);
#ifdef DVL_RECEIVER
    // No audio can be skipped: the bound includes the full last non-silent
    // write, and we keep the filter's left wing as well. A concurrent write
    // can only raise the bound, causing a conservative regular render.
    const auto lastSignal = shared->nonSilentEnd.load(std::memory_order_relaxed);
    const bool silent = !lastSignal || pos >= lastSignal + timing::radius;
#else
    constexpr bool silent = false;
#endif
    UInt32 available = UInt32(std::min<UInt64>(end > pos ? end - pos : 0, kMaxQueuedFrames));
    bool draining = !running && gDrainDeadline.load(std::memory_order_acquire) != 0;
    const UInt32 writeBlock = gWriteBlock.load(std::memory_order_relaxed);
    const UInt64 last = gLastWriteTicks.load(std::memory_order_relaxed), now = AudioGetCurrentHostTime();
    const bool realtime = running && writeBlock > 0;
    const bool normal = realtime && mi::supportedOutputFrames(frames) && mi::supportedOutputFrames(writeBlock);
#ifdef DVL_RECEIVER
    // StopIO and StartIO may happen between two HDMI callbacks. Honor the
    // exact last write of the old session, including a partial final block.
    // If the old and new audio already overlap in the queue, keep playing.
    if (running && sessionStart != gSink.sessionStart) {
        if (pos < sessionStart && end == sessionStart) {
            draining = true;
        } else {
            gSink.sessionStart = sessionStart;
            if (pos == sessionStart) {
                gWarmStart.store(true, std::memory_order_relaxed);
                gRelayPriming.store(true, std::memory_order_release);
            }
        }
    }
#endif
    const bool priming = gRelayPriming.load(std::memory_order_acquire);
    const bool protectedMode = gProtect.load(std::memory_order_relaxed);
    // A live HDMI callback can outpace the virtual mixer while its clock
    // restarts. A fresh physical start has already accumulated input.
#ifdef DVL_RECEIVER
    const bool resuming = priming && gWarmStart.load(std::memory_order_relaxed);
#else
    constexpr bool resuming = false;
#endif
    if (priming)
        gSink.resumeFrames = gSink.coldFrames = 0;
    // A restarted mixer or reconfigured endpoint has a new phase.
    // Forget the previous schedule, while retaining the last gain for ramps.
    if ((priming && !gSink.first) || gSink.nextFrame != pos ||
        gSink.lastWidth != writeBlock || gSink.lastQuantum != frames) {
        gSink.lastWidth=writeBlock;
        gSink.lastQuantum=frames;
        gSink.early = gSink.late = gSink.countDown = gSink.probeIn = 0;
        gSink.fraction = 0;
        gSink.jitter=gSink.spareTicks=0;
        gSink.jitterTicks = 0;
        gSink.previousPhase=-1;
        gSink.first=true;
    }
    UInt32 threshold = PrebufferFramesFor(frames);
    if (normal)
        threshold = std::max(frames, writeBlock) + (protectedMode ? writeBlock : 0);
#ifdef DVL_RECEIVER
    // After a *real* underrun, the control queue may switch HDMI to 256
    // before the producer leaves 128. Restore a complete next output block.
    // A normal start or resume never waits for this recovery reserve.
    const bool recovering128 = protectedMode && frames == 128 && writeBlock == 128 &&
                               shared->applied.load(std::memory_order_relaxed) == 128;
    if (recovering128)
        threshold = 128 + 256;
#endif
    if (!available && draining) {
        std::memset(output, 0, frames * kBytesPerFrame);
        return 0;
    }
    if (priming && !draining && available < threshold) {
        std::memset(output, 0, frames * kBytesPerFrame);
        return 0;
    }
    int slip = 0;
    UInt32 gapAt = frames;
    UInt32 removed = 0;
    unsigned fraction = gSink.fraction, step = 0;
    const int window = std::min(128, int(frames / 2));
    const UInt32 fadeStart = (frames - UInt32(window)) / 2;
    if (normal && available >= frames && !draining) {
        const UInt32 age = last && now > last
                               ? UInt32(std::min<UInt64>(
                                     kMaxDeviceBlock, AudioConvertHostTimeToNanos(now - last) * 48 / 1000000))
                               : 0;
        // The residual queue plus elapsed time since WriteMix is robust to
        // phase. For a 512-frame pair we normally keep no extra complete block.
        // Near simultaneous callbacks keep a safety block; adapt after starvation.
        const int lead = int(available - frames) + int(age);
        gPhaseFrames.store(lead, std::memory_order_relaxed);
        const int width = int(writeBlock);
        const int quantum = int(frames);
        const int safe = protectedMode ? width : 0;
        // For non-integral block ratios the age at the read can visit any
        // part of a write period. Budget that full period against the lead.
        const bool mixed = width != quantum && std::max(width, quantum) % std::min(width, quantum) != 0;
        const int base = mixed ? width : std::max(0, width - quantum);
        const int spare = base + safe;
        // Measure jitter from the *predicted* next phase, subtracting our own
        // overlap correction. A wrap in callback ordering is not clock drift.
        const int delta = gSink.previousPhase < 0 ? 0 : std::abs(lead - gSink.previousPhase);
        // A brief run of punctual callbacks need not mean jitter has gone.
        // Decay the last 64 frames of the envelope at one frame per four
        // callbacks, so a whole-period edit cannot spend the reserve too soon.
        const int decay = gSink.jitter > 64 || (++gSink.jitterTicks % 4 == 0);
        gSink.jitter = std::max(std::min(delta, width), gSink.jitter - decay);
        const int headroom = width >= 128 ? 24 : 16;
        int margin = std::clamp(std::max(std::min(64, width / 4), gSink.jitter + headroom), 1, width - 1);
        // Keep as many samples as will be needed before the next write.
        // If the writer is larger, one write serves multiple HDMI callbacks.
        if (priming && !protectedMode && width == quantum)
            margin = std::max(margin, width / 3);
        int reserved;
        if (mixed)
            reserved = std::max(0, width + margin - int(age));
        else if (writeBlock <= frames)
            reserved = age < UInt32(margin) ? width : 0;
        else
            reserved = std::max(0, (width + margin - 1 - int(age)) / quantum) * quantum;
        int needed = safe + reserved;
        // The first producer block may span four 128-frame callbacks, then
        // switch to 128 at a different phase. Reserve two callbacks past
        // the predicted next write in that case, one for matched clocks.
        // Count down only rendered frames, across the width transition.
        if (resuming && quantum == 128)
            needed = std::max(needed, width > quantum ? reserved + 2 * quantum : quantum);
        const bool unstable = gSink.jitter > std::min(96, std::min(width, quantum) / 3);
        if (unstable && width == quantum)
            margin = std::min(width - 1, gSink.jitter + 32);
        int excess = std::min(int(available - frames) - needed, lead - spare - margin);
        if (unstable)
            excess = std::min(excess, lead - spare - width - margin);
        if (priming && int(available - frames) < needed && (!protectedMode || mixed)) {
            std::memset(output, 0, frames * kBytesPerFrame);
            return 0;
        }
        if (resuming && quantum == 128)
            gSink.resumeFrames = 2048;
        // During a cold HDMI start the virtual mixer can still be changing
        // its block size. Spend existing surplus more slowly, without ever
        // waiting for extra input or changing the underrun threshold.
        if (priming && !resuming && !protectedMode && (quantum == 128 || quantum == 256) &&
            available >= std::max(writeBlock, frames) + 256)
            gSink.coldFrames = 24000; // 500 ms at 48 kHz
        if (gSink.coldFrames) {
            int floor = 256 + (width > quantum ? reserved : 0);
#ifdef DVL_RECEIVER
            // Consume existing padding at normal speed during a burst of
            // callbacks from a starting sink. Never wait to accumulate it.
            if (now < gStartupUntil.load(std::memory_order_acquire))
                floor = std::max(floor, 1536);
#endif
            excess = std::min(excess, int(available - frames) - floor);
        }
#ifdef DVL_RECEIVER
        if (recovering128)
            excess = std::min(excess, int(available - frames) - 256);
#endif
        const int minEdit = std::min(16, width / 8);
        // In addition to chasing a deep backlog, reclaim a stable partial
        // block only after a full observation window. Never do so near a wrap.
        const bool calm = excess >= minEdit && gSink.jitter <= std::min(44, width / 4) &&
                          (age >= UInt32(margin + std::min(16, width / 12)) || lead > spare + width + margin);
        gSink.spareTicks = calm ? std::min(gSink.spareTicks + 1, 32) : 0;
        // Preserve cadence on steady streams. Collapse only verified consecutive
        // digital zero at the head of an oversized queue, never a nonzero sample.
        if (!gSink.resumeFrames && excess > 0 &&
            (priming || lead > spare + int(writeBlock) + margin || gSink.spareTicks >= 16)) {
            UInt32 zeros = silent ? UInt32(excess) : 0;
            while (zeros < UInt32(excess) && digitalZero(frameAt(pos + zeros)))
                ++zeros;
            // A single exact zero can be an ordinary zero crossing.
            if (zeros >= 8) {
                removed = zeros;
                gSink.countDown = gSink.probeIn = 0;
                fraction = 0;
                gSilentRemoved.fetch_add(zeros, std::memory_order_relaxed);
                pos += zeros;
                available -= zeros;
                excess -= zeros;
            }
        }
        // Only correct sustained phase error. Leave small block-to-block jitter alone.
        const int phase = int(available - frames) + int(age) - spare;
        gSink.late = phase > int(writeBlock) + margin ? std::min(gSink.late + 1, 100u) : 0;
        // A slowly drifting writer can miss the next read by an entire block.
        // Rebuild a full quantum of reserve before crossing the phase boundary.
        const int earlyMargin = std::min(margin, std::max(std::min(48, width / 8), gSink.jitter + 8));
        // An unaligned callback's age wraps even without drift. Only the
        // residual queue plus age tracks a sustained loss of reserve there.
        bool approaching = mixed ? phase < earlyMargin
                                 : int(age) % quantum < earlyMargin && int(available - frames) < needed;
        gSink.early = approaching ? std::min(gSink.early + 1, 100u) : 0;
        if (gSink.countDown)
            --gSink.countDown;
        if (gSink.probeIn)
            --gSink.probeIn;
        if (!gSink.first && !gSink.resumeFrames) {
            if (!gSink.countDown && (gSink.late >= 4 || gSink.spareTicks >= 16) && excess >= minEdit) {
                // Whole cycles can be removed without changing pitch. If the
                // two channels disagree, refuse the splice even under load.
                // Small gaps contained entirely inside one callback never
                // reach the head trim above. Only borrow their exact-zero
                // middle under sustained deep backlog, preserving both edges.
                if (!fraction && !protectedMode && !unstable && !removed && excess > 1536 &&
                    gSink.late >= 4 && !silent) {
                    slip = timing::interiorSilence(pos, frames, gapAt);
                }
                if (slip) {
                    gSilentRemoved.fetch_add(slip, std::memory_order_relaxed);
                } else if (!gSink.probeIn && !fraction && !silent) {
                    slip = timing::repeatLength(pos + fadeStart, int(available - fadeStart), excess);
                    gSink.probeIn = std::max(1, 768 / quantum);
                }
                if (gapAt < frames) {
                    gSink.probeIn = 0;
                } else if (slip) {
                    gSink.probeIn = 0;
                    // A period is often longer than one callback. Pay for it
                    // across multiple blocks instead of jumping on every one.
                    const int pace = std::max(1, quantum / (phase > 2048 ? 16 : 32));
                    gSink.countDown = UInt32(std::max(1, (slip + pace / 2) / pace));
                } else if (!removed) {
                    // No safe match. Glide by at most 1/128 of a sample per
                    // frame using only surplus input. No extra prebuffer.
                    step = excess > 1536 ? 8 : excess > 96 ? 4 : 2;
                    const int extra = int((fraction + frames * step) / timing::phases);
                    if (extra > excess || available < frames + timing::radius + extra)
                        step = 0;
                    slip = int((fraction + frames * step) / timing::phases);
                }
                if (slip && gapAt == frames)
                    gCompressed.fetch_add(slip, std::memory_order_relaxed);
            } else if (gSink.early >= 3) {
                // The guard adds a reserve, but a faster sink would eventually
                // consume it without ongoing clock correction.
                // Do not force a mismatched backward crossfade or wait for
                // the (possibly long) forward-edit cooldown.
                slip = -std::max(1, quantum / 128);
                gSink.countDown = 8;
                gStretched.fetch_add(UInt32(-slip), std::memory_order_relaxed);
            }
        }
        gSink.previousPhase = std::max(0, int(available - frames) + int(age) - slip);
    }
    const UInt32 count = std::min(available, frames);
    if (priming) {
#ifdef DVL_RECEIVER
        if (resuming && count) {
            // An idle volume change must apply to the very first sample,
            // even when a short sound has already entered its drain.
            gSink.validGain = false;
            gWarmStart.store(false, std::memory_order_relaxed);
        }
#endif
        gRelayPriming.store(false, std::memory_order_release);
    }
    if (gSink.resumeFrames)
        gSink.resumeFrames -= std::min(count, gSink.resumeFrames);
    if (gSink.coldFrames)
        gSink.coldFrames -= std::min(count, gSink.coldFrames);
    // If the surplus disappears mid-step (stop, jitter, or a drain), return
    // gently to the unshifted clock before reaching the available tail.
    const bool glide = step || (fraction && !slip && count > timing::radius);
    gSink.fraction = step ? (fraction + step * frames) % timing::phases : 0;
    const bool muted = gMute.load(std::memory_order_relaxed);
    const float desired[2] = {muted ? 0.f : gVolumeLeft.load(std::memory_order_relaxed),
                              muted ? 0.f : gVolumeRight.load(std::memory_order_relaxed)};
    // Smooth a change for 2 ms of rendered audio, independent of the device
    // quantum and the other channel. Retarget from the last rendered gain.
    // A zero target always silences that channel immediately.
    float delta[2]{};
    for (unsigned ch = 0; ch < 2; ++ch) {
        if (!gSink.validGain || desired[ch] == 0 || desired[ch] == gSink.gain[ch]) {
            gSink.rampLeft[ch] = 0;
        } else if (desired[ch] != gSink.targetGain[ch]) {
            gSink.rampLeft[ch] = 96;
        }
        gSink.targetGain[ch] = desired[ch];
        if (gSink.rampLeft[ch])
            delta[ch] = (desired[ch] - gSink.gain[ch]) / float(gSink.rampLeft[ch]);
    }
    const bool ramp = gSink.rampLeft[0] || gSink.rampLeft[1];
    if (silent || muted || (desired[0] == 0 && desired[1] == 0)) {
        std::memset(output, 0, count * kBytesPerFrame);
    } else if (!slip && !ramp && !glide) {
        for (UInt32 i = 0; i < count; ++i) {
            auto f = frameAt(pos + i);
            output[i * 2] = channel(f, 0) * desired[0];
            output[i * 2 + 1] = channel(f, 1) * desired[1];
        }
    } else {
        for (UInt32 i = 0; i < count; ++i) {
            unsigned offset = 0;
            if (glide) {
                if (step)
                    offset = fraction + i * step;
                else if (i < count - timing::radius)
                    offset = fraction * (count - timing::radius - i) / (count - timing::radius);
            }
            UInt64 source = pos + i + (i >= gapAt ? UInt32(slip) : 0);
            if (slip < 0) {
                // Reach an integer offset before the right-hand filter wing
                // would run out of published input.
                const unsigned length = count - timing::radius;
                const unsigned span = unsigned(-slip) * timing::phases + fraction;
                offset = span - unsigned(UInt64(span) * std::min(i, length) / length);
                source -= unsigned(-slip);
            }
            auto f = timing::interpolate(source + offset / timing::phases, offset % timing::phases);
            auto q = (gapAt == frames && !glide && slip > 0 && i >= fadeStart) ? frameAt(pos + i + slip) : f;
            float u = std::clamp((float(i) - float(fadeStart)) / float(std::max(1, window - 1)), 0.f, 1.f);
            float mix = u * u * (3.f - 2.f * u);
            for (unsigned ch = 0; ch < 2; ch++) {
                float gain = desired[ch];
                if (i + 1 < gSink.rampLeft[ch])
                    gain = gSink.gain[ch] + delta[ch] * float(i + 1);
                float a = channel(f, ch);
                output[i * 2 + ch] = (a + mix * (channel(q, ch) - a)) * gain;
            }
        }
    }
    // De-click a sustained, abrupt full-level onset after actual startup
    // padding. Do not delay a block, touch a soft attack or erase a click.
    if (priming && removed && count >= 24 && !muted) {
        const float peak = std::max(std::abs(output[0]), std::abs(output[1]));
        if (peak >= .25f) {
            unsigned sustained = 0;
            for (UInt32 i = 1; i < 24; ++i)
                sustained += std::max(std::abs(output[2*i]), std::abs(output[2*i+1])) >= .25f * peak;
            if (sustained >= 12) {
                for (UInt32 i = 0; i < 24; ++i) {
                    const float u = float(i + 1) / 24.f;
                    const float gain = u*u*(3.f - 2.f*u);
                    output[2*i] *= gain;
                    output[2*i+1] *= gain;
                }
            }
        }
    }
    for (unsigned ch = 0; ch < 2; ++ch) {
        gSink.rampLeft[ch] -= std::min(count, gSink.rampLeft[ch]);
        gSink.gain[ch] = gSink.rampLeft[ch] ? gSink.gain[ch] + delta[ch] * count : desired[ch];
    }
    gSink.validGain = count > 0;
    gSink.first = false;
    if (count < frames) {
        std::memset(output + count * 2, 0, (frames - count) * kBytesPerFrame);
        gRelayPriming.store(true, std::memory_order_release);
        if (realtime && !draining) {
#ifdef DVL_RECEIVER
            shared->lastDryWidth.store(writeBlock, std::memory_order_relaxed);
            shared->lastDryQuantum.store(frames, std::memory_order_relaxed);
            shared->lastDryMissing.store(frames - count, std::memory_order_relaxed);
            shared->lastDryAgeUS.store(last && now > last ? AudioConvertHostTimeToNanos(now - last) / 1000 : 0,
                                      std::memory_order_relaxed);
#endif
            gUnderruns.fetch_add(1, std::memory_order_release);
            gProtect.store(true, std::memory_order_release);
        }
    }
    gSink.nextFrame = pos + count + slip;
    AdvanceReadPositionAtLeast(gSink.nextFrame);
    gFramesRead.fetch_add(count, std::memory_order_relaxed);
    if (epoch != gRelayEpoch.load(std::memory_order_acquire))
        std::memset(output, 0, frames * kBytesPerFrame);
    return count;
}

void FillOutputBufferList(AudioBufferList *list, UInt32 frames) {
    if (!list || !frames)
        return;
    // Fast path for a single interleaved stereo Float32 buffer.
    if (list->mNumberBuffers == 1 && list->mBuffers[0].mNumberChannels == 2 && list->mBuffers[0].mData &&
        frames <= list->mBuffers[0].mDataByteSize / kBytesPerFrame) {
        FetchFrames(static_cast<float *>(list->mBuffers[0].mData), frames);
        return;
    }
    // Other supported layout: two separate mono buffers. Never overrun the smaller one.
    if (list->mNumberBuffers == 2 && list->mBuffers[0].mNumberChannels == 1 &&
        list->mBuffers[1].mNumberChannels == 1 && list->mBuffers[0].mData && list->mBuffers[1].mData &&
        list->mBuffers[0].mDataByteSize == list->mBuffers[1].mDataByteSize &&
        list->mBuffers[0].mDataByteSize == frames * sizeof(float)) {
        std::array<float, kMaxDeviceBlock * 2> temp;
        for (UInt32 offset = 0; offset < frames;) {
            UInt32 n = std::min(kMaxDeviceBlock, frames - offset);
            FetchFrames(temp.data(), n);
            for (unsigned ch = 0; ch < 2; ch++) {
                auto &b = list->mBuffers[ch];
                if (!b.mData)
                    continue;
                UInt32 size = b.mDataByteSize / sizeof(float);
                for (UInt32 i = 0; i < n && offset + i < size; i++)
                    static_cast<float *>(b.mData)[offset + i] = temp[i * 2 + ch];
            }
            offset += n;
        }
        return;
    }
    for (UInt32 k = 0; k < list->mNumberBuffers; k++)
        if (list->mBuffers[k].mData)
            std::memset(list->mBuffers[k].mData, 0, list->mBuffers[k].mDataByteSize);
}
