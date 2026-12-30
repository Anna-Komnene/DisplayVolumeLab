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
    float gain[2] = {};
    bool validGain = false;
    UInt32 countDown = 0;
    UInt32 early = 0;
    UInt32 late = 0;
    bool first = true;
    UInt32 lastWidth=0, lastQuantum=0;
    int previousPhase = -1;
    int jitter = 0;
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
// Bounded, stereo-linked waveform matching. Used only for an audible backlog
// or slow relative clock motion. Select one offset for both channels, then
// overlap the two segments with a smooth complementary fade. Only inspect
// samples already present in the ring. No continuous sample-rate conversion.
int matchLag(UInt64 pos, int low, int high, int sign, int window) {
    float best = std::numeric_limits<float>::max();
    int choice = low;
    auto score = [&](int lag, int step) {
        float error = 0, power = 1e-16f;
        for (int j = 0; j < window; j += step) {
            const auto a = frameAt(pos + j), b = frameAt(pos + j + sign * lag);
            for (unsigned ch = 0; ch < 2; ch++) {
                float l = channel(a, ch), r = channel(b, ch);
                error += (l - r) * (l - r);
                power += l * l + r * r;
            }
        }
        float s = error / power;
        if (s < best) {
            best = s;
            choice = lag;
        }
    };
    for (int lag = low; lag <= high; lag += 3)
        score(lag, window >= 96 ? 5 : 2);
    int initial = choice;
    best = std::numeric_limits<float>::max();
    for (int lag = std::max(initial - 2, low); lag <= std::min(initial + 2, high); ++lag)
        score(lag, 1);
    return choice * sign;
}

UInt32 FetchFrames(Float32 *output, UInt32 frames) {
    if (!output || !frames)
        return 0;
    const UInt64 epoch = gRelayEpoch.load(std::memory_order_acquire);
    if (gSink.epoch != epoch) {
        gSink = SinkState{};
        gSink.epoch = epoch;
    }
    UInt64 pos = gReadPosition.load(std::memory_order_acquire);
    const UInt64 end = gWritePosition.load(std::memory_order_acquire);
    UInt32 available = UInt32(std::min<UInt64>(end > pos ? end - pos : 0, kMaxQueuedFrames));
    const bool draining = gDrainDeadline.load(std::memory_order_acquire) != 0 && !gRunningClients.load();
    const UInt32 writeBlock = gWriteBlock.load(std::memory_order_relaxed);
    const UInt64 last = gLastWriteTicks.load(std::memory_order_relaxed), now = AudioGetCurrentHostTime();
    const bool realtime = (gRunningClients.load(std::memory_order_relaxed) > 0 && writeBlock > 0);
    const bool normal = realtime && frames >= 64 && frames <= kMaxDeviceBlock && writeBlock >= 64 &&
                        writeBlock <= kMaxDeviceBlock;
    bool priming = gRelayPriming.load(std::memory_order_acquire);
    const bool protectedMode = gProtect.load(std::memory_order_relaxed);
    // A restarted mixer or reconfigured endpoint has a new phase.
    // Forget the previous schedule, while retaining the last gain for ramps.
    if ((priming && !gSink.first) || gSink.lastWidth!=writeBlock || gSink.lastQuantum!=frames) {
        gSink.lastWidth=writeBlock;
        gSink.lastQuantum=frames;
        gSink.early=gSink.late=gSink.countDown=0;
        gSink.jitter=gSink.spareTicks=0;
        gSink.previousPhase=-1;
        gSink.first=true;
    }
    UInt32 threshold = PrebufferFramesFor(frames);
    if (normal)
        threshold = std::max(frames, writeBlock) + (protectedMode ? writeBlock : 0);
    if (!available && draining) {
        std::memset(output, 0, frames * kBytesPerFrame);
        return 0;
    }
    if (priming && !draining && available < threshold) {
        std::memset(output, 0, frames * kBytesPerFrame);
        return 0;
    }
    if (priming)
        gRelayPriming.store(false, std::memory_order_release);

    int slip = 0;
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
        const int safe = protectedMode ? int(writeBlock) : 0;
        const int base = std::max(0, int(writeBlock) - int(frames));
        const int spare = base + safe;
        // Measure jitter from the *predicted* next phase, subtracting our own
        // overlap correction. A wrap in callback ordering is not clock drift.
        const int width = int(writeBlock);
        const int quantum = int(frames);
        int delta = gSink.previousPhase < 0 ? 0 : std::abs(lead - gSink.previousPhase);
        gSink.jitter = std::max(std::min(delta, width), gSink.jitter - (gSink.jitter + 255) / 256);
        int margin = std::clamp(std::max(std::min(64, width / 4), gSink.jitter + 16), 1, width - 1);
        // Keep as many samples as will be needed before the next write.
        // If the writer is larger, one write serves multiple HDMI callbacks.
        if (priming && !protectedMode && width == quantum)
            margin = std::max(margin, width / 3);
        int reserved = writeBlock <= frames
                           ? (age < UInt32(margin) ? width : 0)
                           : std::max(0, (width + margin - 1 - int(age)) / quantum) * quantum;
        const int needed = safe + reserved;
        const bool unstable = gSink.jitter > std::min(96, std::min(width, quantum) / 3);
        if (unstable && width == quantum)
            margin = std::min(width - 1, gSink.jitter + 32);
        int excess = std::min(int(available - frames) - needed, lead - spare - margin);
        if (unstable)
            excess = std::min(excess, lead - spare - width - margin);
        if (priming && int(available - frames) < needed && !protectedMode) {
            gRelayPriming.store(true, std::memory_order_release);
            std::memset(output, 0, frames * kBytesPerFrame);
            return 0;
        }
        const int minEdit = std::min(16, width / 8);
        // In addition to chasing a deep backlog, reclaim a stable partial
        // block only after a full observation window. Never do so near a wrap.
        const bool calm = excess >= minEdit && gSink.jitter <= std::min(44, width / 4) &&
                          (age >= UInt32(margin + std::min(16, width / 12)) || lead > spare + width + margin);
        gSink.spareTicks = calm ? std::min(gSink.spareTicks + 1, 32) : 0;
        // Preserve cadence on steady streams. Collapse only verified consecutive
        // digital zero at the head of an oversized queue, never a nonzero sample.
        if (excess > 0 && (priming || lead > spare + int(writeBlock) + margin || gSink.spareTicks >= 16)) {
            UInt32 zeros = 0;
            while (zeros < UInt32(excess) && digitalZero(frameAt(pos + zeros)))
                ++zeros;
            if (zeros) {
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
        bool approaching =
            (int(age) % quantum) < std::min(margin, std::max(std::min(48, width / 8), gSink.jitter + 8)) &&
            int(available - frames) < needed;
        gSink.early = approaching ? std::min(gSink.early + 1, 100u) : 0;
        if (gSink.countDown)
            --gSink.countDown;
        if (!gSink.first && !gSink.countDown) {
            const int maxForward = std::min(window * 7 / 8, quantum / 3);
            if ((gSink.late >= 4 || gSink.spareTicks >= 16) && excess >= minEdit) {
                int cap = std::min(maxForward, excess);
                slip = matchLag(pos + fadeStart, std::min(window * 3 / 8, cap), cap, 1, window);
                // Scale recovery speed with actual hardware quantum.
                int pace = std::max(1, quantum / (phase > 2048 ? 16 : 40));
                gSink.countDown = UInt32(std::max(1, (slip + pace / 2) / pace));
                gCompressed.fetch_add(slip, std::memory_order_relaxed);
            } else if (gSink.early >= 3 && !protectedMode) {
                // A backwards overlap must stay inside the current input.
                const int cap = std::min({window, width / 2, int(fadeStart)});
                slip = matchLag(pos + fadeStart, std::min(3 * window / 8, cap), cap, -1, window);
                gSink.countDown = 8;
                gStretched.fetch_add(UInt32(-slip), std::memory_order_relaxed);
            }
        }
        gSink.previousPhase = std::max(0, int(available - frames) + int(age) - slip);
    }
    const UInt32 count = std::min(available, frames);
    const bool muted = gMute.load(std::memory_order_relaxed);
    const float desired[2] = {muted ? 0.f : gVolumeLeft.load(std::memory_order_relaxed),
                              muted ? 0.f : gVolumeRight.load(std::memory_order_relaxed)};
    // Short gain ramp for slider changes only. Mute and zero must silence immediately.
    const auto rampFrames = std::min(96u, count);
    const bool ramp = gSink.validGain && count > 0 && !muted && desired[0] > 0 && desired[1] > 0 &&
                      (gSink.gain[0] != desired[0] || gSink.gain[1] != desired[1]);
    if (muted || (desired[0] == 0 && desired[1] == 0)) {
        std::memset(output, 0, count * kBytesPerFrame);
    } else if (!slip && !ramp) {
        for (UInt32 i = 0; i < count; ++i) {
            auto f = frameAt(pos + i);
            output[i * 2] = channel(f, 0) * desired[0];
            output[i * 2 + 1] = channel(f, 1) * desired[1];
        }
    } else {
        for (UInt32 i = 0; i < count; ++i) {
            auto f = frameAt(pos + i);
            auto q = (slip && i >= fadeStart) ? frameAt(pos + i + slip) : f;
            float u = std::clamp((float(i) - float(fadeStart)) / float(std::max(1, window - 1)), 0.f, 1.f);
            float mix = u * u * (3.f - 2.f * u);
            for (unsigned ch = 0; ch < 2; ch++) {
                float gain = desired[ch];
                if (ramp && i < rampFrames)
                    gain = gSink.gain[ch] + (gain - gSink.gain[ch]) * float(i + 1) / float(rampFrames);
                float a = channel(f, ch);
                output[i * 2 + ch] = (a + mix * (channel(q, ch) - a)) * gain;
            }
        }
    }
    gSink.gain[0] = desired[0];
    gSink.gain[1] = desired[1];
    gSink.validGain = count > 0;
    gSink.first = false;
    if (count < frames) {
        std::memset(output + count * 2, 0, (frames - count) * kBytesPerFrame);
        gRelayPriming.store(true, std::memory_order_release);
        if (realtime && !draining) {
            gUnderruns.fetch_add(1, std::memory_order_relaxed);
            gProtect.store(true, std::memory_order_release);
        }
    }
    AdvanceReadPositionAtLeast(pos + count + slip);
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
