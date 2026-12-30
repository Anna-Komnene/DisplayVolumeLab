// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Deterministic 48 kHz mixer restarts on an already-running HDMI callback.
// Use the production channel and receiver, replacing only the two clocks.
#include <CoreAudio/CoreAudio.h>
#include <CoreAudio/HostTime.h>
#include <mach/mach_time.h>
#include <xpc/xpc.h>
#include <cassert>
#include <cstdio>
static UInt64 simulatedTime;
#define mach_absolute_time() simulatedTime
#define AudioGetCurrentHostTime() simulatedTime
#include "Receiver.h"
#undef mach_absolute_time
#undef AudioGetCurrentHostTime

namespace {
constexpr UInt32 n = 128;
struct Session {
    link04::Channel channel;
    float gain = 1.f;
    std::array<float, 2 * n> out{};
    AudioBufferList buffers{1, {{2, sizeof(out), out.data()}}};
    Session() {
        receiver::shared = &channel;
        receiver::reset();
        channel.storeGain({1, 1, .5f, 1, .5f, false});
    }
    ~Session() { receiver::shared = nullptr; }
    static UInt64 time(UInt64 frame) {
        return AudioConvertNanosToHostTime(1000000000ULL + frame * 1000000000ULL / 48000);
    }
    static float sample(unsigned index) {
        return .125f + float(index % 4096) / 32768.f;
    }
    void write(UInt64 frame, UInt32 width) {
        std::array<float, 1024> input;
        assert(width <= input.size() / 2);
        for (unsigned i = 0, pos = unsigned(channel.write.load()); i < width; ++i) {
            input[2*i] = sample(pos + i);
            input[2*i+1] = -input[2*i];
        }
        simulatedTime = time(frame);
        channel.store(input.data(), width);
    }
    UInt32 read(UInt64 frame) {
        simulatedTime = time(frame);
        auto before = channel.rendered.load();
        assert(receiver::render(0, nullptr, nullptr, nullptr, &buffers, nullptr, nullptr) == noErr);
        assert(!channel.dry && !channel.protect && !channel.dropped);
        auto count = UInt32(channel.rendered.load() - before);
        for (unsigned i = 0; i < count; ++i) {
            if (before + i < 2048)
                assert(out[2*i] == gain * sample(unsigned(before) + i));
            assert(out[2*i] > gain * .05f && out[2*i] < gain * .35f && out[2*i+1] == -.5f * out[2*i]);
        }
        for (unsigned i = 2 * count; i < out.size(); ++i)
            assert(!out[i]);
        return count;
    }
    void idle() {
        channel.running = 0;
        assert(!read(0) && channel.prime && receiver::gWarmStart);
        channel.running = 1;
    }
};

void resume(unsigned width, unsigned phase, unsigned late) {
    Session s;
    s.idle();
    s.write(128, width);
    unsigned next = 128 + width + late;
    bool started = false;
    for (unsigned i = 0; i < 1200; ++i) {
        const unsigned time = 128 + phase + i*n;
        while (next <= time) {
            s.write(next, n);
            next += n;
        }
        const auto count = s.read(time);
        if (!started && !count) {
            assert(receiver::gWarmStart && s.channel.prime && !s.channel.read);
            assert(i < 3);
            continue;
        }
        started = true;
        assert(count == n && !receiver::gWarmStart && !s.channel.prime);
    }
    // Once settled, allow the normal single-block reserve plus the
    // quarter-block scheduling margin at a near-coincident phase.
    assert(started && !receiver::gSink.resumeFrames && s.channel.queued() <= n + n/4);
    assert(s.channel.read == s.channel.rendered + s.channel.shorter - s.channel.longer);
}
} // namespace

int main() {
    for (unsigned phase : {1u, 32u, 63u, 70u, 125u, 127u}) {
        // The 512-frame client hands off to the paced mixer. The first
        // smaller write may miss the nominal boundary by two callbacks.
        for (unsigned late : {0u, 1u, 127u, 129u, 255u})
            resume(512, phase, late);
        for (unsigned late : {0u, 1u, 127u})
            resume(n, phase, late);
    }
    for (unsigned width : {32u, 128u, 512u}) {
        Session s;
        s.idle();
        s.write(128, width);
        assert(!s.read(192) && receiver::gWarmStart);
        s.channel.running = 0;
        for (unsigned i = 0; i < width; i += n)
            assert(s.read(320 + i) == std::min(width - i, n));
        assert(!s.channel.queued() && s.channel.rendered == width);
    }
    Session cold;
    cold.idle();
    receiver::reset();
    cold.write(128, n);
    assert(cold.read(192) == n && !cold.channel.queued() && !receiver::gWarmStart);
    // The user turned down the volume while HDMI remained awake.
    cold.channel.running = 0;
    assert(!cold.read(320));
    cold.gain = .25f;
    cold.channel.storeGain({1, .25f, .125f, 1, .5f, false});
    cold.channel.running = 1;
    cold.write(384, n);
    assert(!cold.read(448));
    cold.write(512, n);
    assert(cold.read(576) == n);
    std::puts("PASS 48 warm phase and width transitions, exact attacks, bounded reserve, short drains and cold start.");
}
