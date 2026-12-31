// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// A deterministic writer and reader exercise the production queue offline.
#include <CoreAudio/CoreAudio.h>
#include <CoreAudio/HostTime.h>
#include <mach/mach_time.h>
#include <xpc/xpc.h>
#include <cassert>
#include <cstdio>
#include <numbers>
static UInt64 clockTick;
#define mach_absolute_time() clockTick
#define AudioGetCurrentHostTime() clockTick
#include "Receiver.h"
#undef AudioGetCurrentHostTime
#undef mach_absolute_time

namespace {
constexpr unsigned n = 128;
using Block = std::array<float, 2*n>;
void at(UInt64 sample) {
    clockTick = AudioConvertNanosToHostTime(1000000000ULL + sample * 1000000000ULL / 48000);
}
struct Stream {
    link04::Channel ch;
    Block out{};
    Stream() {
        receiver::shared = &ch;
        receiver::reset();
        ch.storeGain({1, 1, 1, 1, 1, false});
        ch.running = 1;
    }
    ~Stream() { receiver::shared = nullptr; }
    void push(const Block &block) {
        at(ch.write);
        ch.store(block.data(), n);
    }
    void take() {
        at(ch.write - n/2);
        assert(receiver::FetchFrames(out.data(), n) == n);
        assert(!ch.dry && !ch.dropped);
    }
};

// Same cold-start backlog as StartupTests. Without repeated waveforms or
// digital padding, preserving the signal is more important than a fast splice.
void nonPeriodic() {
    Stream s;
    unsigned seed = 84939568;
    Block input{};
    for (unsigned b = 0; b < 60 + 24 * 48000 / n; ++b) {
        for (unsigned i = 0; i < n; ++i) {
            int frame = int(b*n+i) - 424;
            seed = 1664525u * seed + 1013904223u;
            float noise = (int(seed)/2147483648.f)*.2f;
            float tone = .2f * std::cos(frame * std::numbers::pi / 24);
            input[2*i] = input[2*i+1] = frame < 0 ? 0 : .7f*tone + .3f*noise;
        }
        s.push(input);
        if (b < 60)
            continue;
        s.take();
        for (unsigned i = 0; i < n; ++i)
            assert(s.out[2*i] == s.out[2*i+1] && std::isfinite(s.out[2*i]));
    }
    assert(s.ch.trim == 424 && s.ch.queued() < n);
    assert(s.ch.write == s.ch.rendered + s.ch.trim + s.ch.shorter + s.ch.queued());
}

void interiorGap() {
    Stream s;
    Block block{};
    block.fill(.125f);
    // One gap entirely inside the fourth callback. Both borders contain
    // single-frame markers. The right side alone guards the first border.
    for (unsigned i = 0; i < 60; ++i) {
        Block next = block;
        if (i == 3) {
            for (unsigned k = 16; k < 112; ++k)
                next[2*k] = next[2*k+1] = -0.f;
            next[30] = 0;
            next[31] = -.75f;
            next[224] = .5f;
        }
        s.push(next);
    }
    for (unsigned i = 0; i < 4; ++i) {
        s.push(block);
        s.take();
    }
    assert(s.ch.trim == 24 && s.ch.shorter == 0 && s.ch.longer == 0);
    assert(s.out[30] == 0 && s.out[31] == -.75f && s.out[2*(112-24)] == .5f);
    for (unsigned i = 16; i < 112-24; ++i)
        assert(!s.out[2*i] && !s.out[2*i+1]);
}

void digitalSilence() {
    Stream s;
    Block input{};
    const float tiny = std::bit_cast<float>(1u);
    for (unsigned b = 0; b < 1600; ++b) {
        input.fill(-0.f);
        if (b == 0 || b == 1100)
            input.back() = tiny;
        if (b == 1101)
            input[0] = .25f;
        const auto pos = s.ch.write.load();
        s.push(input);
        assert(s.ch.stamp[(pos & link04::mask) / link04::Channel::group] == clockTick);
        s.take();
        for (unsigned i = 0; i < input.size(); ++i)
            assert(s.out[i] == input[i]);
        assert(s.ch.write == s.ch.rendered && s.ch.read == s.ch.write);
    }
    assert(s.ch.nonSilentEnd == 1102*n);
    // A genuinely dry callback must still prime the recovery guard.
    assert(receiver::FetchFrames(s.out.data(), n) == 0);
    assert(s.ch.dry == 1 && s.ch.protect && s.ch.prime);
}
} // namespace
int main() {
    nonPeriodic();
    interiorGap();
    digitalSilence();
    std::puts("PASS nonperiodic cold backlog, exact interior silence, tiny samples, wrap and real underruns.");
}
