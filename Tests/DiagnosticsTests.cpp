// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Simulate the producer, the physical callback and stat queries on the same
// host clock. No real Core Audio device or external process is involved.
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
#undef AudioGetCurrentHostTime
#undef mach_absolute_time

int main() {
    using namespace receiver;
    static Channel ch;
    shared = &ch;
    reset();
    ch.left = ch.right = 1;
    ch.running = 1;
    ch.mixerUS = 711;
    ch.startTime = clockTick = AudioConvertNanosToHostTime(1000000000);
    std::array<float, 256> in{}, out{};
    AudioBufferList b{1, {{2, sizeof(out), out.data()}}};
    AudioTimeStamp future{};
    future.mFlags = kAudioTimeStampHostTimeValid;
    auto play = [&](float sample) {
        clockTick += AudioConvertNanosToHostTime(1166667);
        in.back() = sample;
        ch.store(in.data(), 128);
        clockTick += AudioConvertNanosToHostTime(1500000);
        future.mHostTime = clockTick + AudioConvertNanosToHostTime(9000000);
        assert(render(0, nullptr, nullptr, nullptr, &b, &future, nullptr) == noErr);
        assert(out.back() == (ch.mute ? 0.f : sample));
    };
    auto check = [](CFStringRef expected) {
        auto s = ch.status(true);
        assert(s && CFStringFind(s, expected, 0).location != kCFNotFound);
        CFRelease(s);
    };
    auto inactive = [&] {
        assert(!ch.measuredAt && ch.wait == -1 && ch.lead == -1 && !ch.peakOut);
        check(CFSTR("diagnosticsReady=0"));
    };
    play(0.f);
    ch.mute = true;
    play(-.5f);
    check(CFSTR("mixerUS=711,firstOutputUS=-1"));
    inactive();
    ch.mute = false;
    play(-1.e-10f); // Only the last sample of the right channel is nonzero.
    const auto first = SInt64(AudioConvertHostTimeToNanos(clockTick - ch.startTime) / 1000);
    assert(ch.firstOutputUS == first);
    inactive();
    ch.requestDiagnostics();
    inactive(); // Polling without a fresh callback must not invent a sample.
    play(-.25f);
    assert(ch.measuredAt == clockTick && ch.wait == 1500 && ch.lead == 9000 && ch.peakOut == .25f);
    check(CFSTR("diagnosticsReady=1"));
    const auto originalEnd = ch.diagnosticsUntil.load();
    clockTick += AudioConvertNanosToHostTime(60000000);
    ch.requestDiagnostics();
    clockTick = originalEnd;
    play(-.75f);
    assert(ch.measuredAt == clockTick && ch.peakOut == .75f);
    clockTick += Channel::diagnosticWindow();
    check(CFSTR("diagnosticsReady=0")); // Clock stopped before the next callback.
    check(CFSTR("waitUS=-1,leadUS=-1"));
    check(CFSTR("outPeak=0,"));
    play(.5f);
    inactive();
    ch.requestDiagnostics();
    play(.5f);
    assert(ch.peakOut == .5f && ch.firstOutputUS == first);
    ch.running = 0;
    assert(render(0, nullptr, nullptr, nullptr, &b, &future, nullptr) == noErr);
    inactive();
    std::puts("PASS first nonzero output, on-demand diagnostics, expiry, renewal and standby.");
}
