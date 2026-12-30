// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Compile this file alone with -std=c++20 -I. -framework CoreAudio -framework CoreFoundation.
// Offline only: no HAL registration, target lookup, Initialize, or StartIO.
#include "MacDisplayVolumeAudioDriver.cpp"
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {
#define CHECK(expr)                                                                                            \
    do {                                                                                                       \
        if (!(expr))                                                                                           \
            throw std::runtime_error(#expr);                                                                   \
    } while (false)
constexpr auto scalarValue = kAudioLevelControlPropertyScalarValue;
constexpr auto muteValue = kAudioBooleanControlPropertyValue;
using Samples = std::vector<Float32>;

template <typename T> void set(AudioObjectID object, AudioObjectPropertySelector selector, T value) {
    auto address = MakeAddress(selector);
    Boolean writable = false;
    CHECK(IsPropertySettable(gDriverRef, object, 0, &address, &writable) == noErr && writable);
    CHECK(SetPropertyData(gDriverRef, object, 0, &address, 0, nullptr, sizeof(T), &value) == noErr);
}

template <typename T> T get(AudioObjectID object, AudioObjectPropertySelector selector, T value = {}) {
    auto address = MakeAddress(selector);
    UInt32 size = 0;
    CHECK(GetPropertyDataSize(gDriverRef, object, 0, &address, 0, nullptr, &size) == noErr);
    CHECK(size == sizeof(T));
    CHECK(GetPropertyData(gDriverRef, object, 0, &address, 0, nullptr, sizeof(T), &size, &value) == noErr);
    CHECK(size == sizeof(T));
    return value;
}

void reset(float left = 1, float right = 1, bool mute = false) {
    CHECK(gHost == nullptr);
    gTargetAvailable = true; // Simulate a connected sink. No actual I/O is started.
    gRunningClients = 0;
    FlushRingLocked(true);
    set(kObjectIDVolumeLeft, scalarValue, left);
    set(kObjectIDVolumeRight, scalarValue, right);
    set(kObjectIDMute, muteValue, UInt32(mute));
}

// A deterministic test pattern with distinct signed samples in the two channels.
Samples pattern(UInt32 frames) {
    Samples result(2 * frames);
    for (UInt32 i = 0; i < frames; ++i) {
        result[2 * i] = (i % 127 + 1) / 128.f;
        result[2 * i + 1] = -(float(i % 79) + 1.f) / 96.f;
    }
    return result;
}

void enqueue(Samples &samples) {
    CHECK(DoIOOperation(gDriverRef, kObjectIDDevice, kObjectIDStreamOutput, 0,
                        kAudioServerPlugInIOOperationWriteMix, UInt32(samples.size() / 2), nullptr,
                        samples.data(), nullptr) == noErr);
}

Samples render(UInt32 frames, bool planar = false) {
    constexpr float sentinel = 99.f;
    Samples a((planar ? frames : 2 * frames) + 1, sentinel), b(frames + 1, sentinel);
    alignas(AudioBufferList) std::byte storage[offsetof(AudioBufferList, mBuffers) + 2 * sizeof(AudioBuffer)]{};
    auto *list = new (storage) AudioBufferList{};
    list->mNumberBuffers = planar ? 2 : 1;
    list->mBuffers[0] = {planar ? 1u : 2u, UInt32((a.size() - 1) * sizeof(float)), a.data()};
    if (planar)
        list->mBuffers[1] = {1, UInt32(frames * sizeof(float)), b.data()};
    CHECK(TargetDeviceIOProc(kAudioObjectUnknown, nullptr, nullptr, nullptr, list, nullptr, nullptr) == noErr);
    CHECK(a.back() == sentinel && b.back() == sentinel);
    Samples output(2 * frames);
    for (UInt32 i = 0; i < frames; ++i) {
        output[2 * i] = planar ? a[i] : a[2 * i];
        output[2 * i + 1] = planar ? b[i] : a[2 * i + 1];
    }
    return output;
}

void checkGain(float left, float right, bool mute, bool planar) {
    reset(left, right, mute);
    const auto n = PrebufferFramesFor(128);
    auto input = pattern(n);
    enqueue(input);
    auto output = render(n, planar);
    for (size_t i = 0; i < input.size(); ++i) {
        float gain = mute ? 0.f : (i % 2 ? right : left);
        CHECK(output[i] == input[i] * gain);
    }
    CHECK(QueuedFrames() == 0);
}

void controls() {
    reset();
    using IDs = std::array<AudioObjectID, 3>;
    auto ids = get<IDs>(kObjectIDDevice, kAudioObjectPropertyControlList);
    for (auto id : {kObjectIDVolumeLeft, kObjectIDVolumeRight, kObjectIDMute}) {
        CHECK(std::find(ids.begin(), ids.end(), id) != ids.end());
        CHECK(get<UInt32>(id, kAudioControlPropertyScope) == kAudioObjectPropertyScopeOutput);
    }
    CHECK(get<UInt32>(kObjectIDVolumeLeft, kAudioControlPropertyElement) == 1);
    CHECK(get<UInt32>(kObjectIDVolumeRight, kAudioControlPropertyElement) == 2);
    CHECK(get<UInt32>(kObjectIDMute, kAudioControlPropertyElement) == kAudioObjectPropertyElementMain);
    set(kObjectIDVolumeLeft, scalarValue, -0.1f);
    set(kObjectIDVolumeRight, scalarValue, 1.1f);
    CHECK(get<float>(kObjectIDVolumeLeft, scalarValue) == 0);
    CHECK(get<float>(kObjectIDVolumeRight, scalarValue) == 1);
    auto address = MakeAddress(scalarValue);
    float bad = .5f;
    CHECK(SetPropertyData(gDriverRef, kObjectIDVolumeLeft, 0, &address, 0, nullptr, 1, &bad) ==
          kAudioHardwareBadPropertySizeError);
    CHECK(get<float>(kObjectIDVolumeLeft, scalarValue) == 0);
}

void liveMute() {
    reset(.25f, .5f);
    const auto n = PrebufferFramesFor(128);
    auto input = pattern(n);
    enqueue(input);
    set(kObjectIDMute, muteValue, UInt32(1));
    CHECK(get<UInt32>(kObjectIDMute, muteValue) == 1);
    CHECK(render(32) == Samples(64, 0));
    set(kObjectIDMute, muteValue, UInt32(0));
    auto out = render(n - 32);
    for (size_t i = 0; i < out.size(); ++i) {
        const float progress = std::min(1.f, float(i / 2 + 1) / 96.f);
        CHECK(std::abs(out[i] - input[64 + i] * (i % 2 ? .5f : .25f) * progress) < 1e-6f);
    }
}

void underflow() {
    reset();
    gRunningClients = 1;
    const auto n = PrebufferFramesFor(128);
    auto input = pattern(n);
    Samples partial(input.begin(), input.end() - 2), last(input.end() - 2, input.end());
    enqueue(partial);
    CHECK(render(128) == Samples(256, 0));
    CHECK(QueuedFrames() == n - 1 && gUnderruns == 0);
    enqueue(last);
    auto expected = input;
    expected.resize(2 * (n + 17), 0);
    CHECK(render(128) == Samples(input.begin(), input.begin() + 256));
    CHECK(render(n + 17 - 128, true) == Samples(expected.begin() + 256, expected.end()));
    CHECK(gUnderruns == 1 && QueuedFrames() == 0 && gRelayPriming);
    enqueue(input);
    CHECK(gProtect);
    CHECK(render(n) == Samples(2 * n, 0));
    enqueue(input);
    CHECK(render(n) == input);
    CHECK(QueuedFrames() == n && gUnderruns == 1);
    gRunningClients = 0;
}

void overflow() {
    reset();
    constexpr UInt32 size = kRingCapacityFrames + 71;
    auto input = pattern(size);
    enqueue(input);
    CHECK(gDroppedFrames == size - kMaxQueuedFrames && QueuedFrames() == kMaxQueuedFrames);
    CHECK(render(kMaxQueuedFrames) == Samples(input.end() - 2 * kMaxQueuedFrames, input.end()));
}

void bufferSize() {
    reset();
    auto range = get<AudioValueRange>(kObjectIDDevice, kAudioDevicePropertyBufferFrameSizeRange);
    CHECK(range.mMinimum > 0 && range.mMaximum >= range.mMinimum);
    for (UInt32 n : {UInt32(range.mMinimum), UInt32(range.mMaximum)}) {
        set(kObjectIDDevice, kAudioDevicePropertyBufferFrameSize, n);
        CHECK(get<UInt32>(kObjectIDDevice, kAudioDevicePropertyBufferFrameSize) == n);
        checkGain(.375f, .75f, false, true);
    }
}

void decibels() {
    reset();
    for (float scalar : {.125f, .25f, .5f, .75f, 1.f}) {
        const auto id = kObjectIDVolumeLeft;
        set(id, scalarValue, scalar);
        float db = get<float>(id, kAudioLevelControlPropertyDecibelValue);
        CHECK(std::abs(db - 20.f * std::log10(scalar)) < .001f);
        CHECK(std::abs(get(id, kAudioLevelControlPropertyConvertScalarToDecibels, scalar) - db) < .001f);
        CHECK(std::abs(get(id, kAudioLevelControlPropertyConvertDecibelsToScalar, db) - scalar) < .0001f);
        set(kObjectIDVolumeRight, kAudioLevelControlPropertyDecibelValue, db);
        CHECK(std::abs(get<float>(kObjectIDVolumeRight, scalarValue) - scalar) < .0001f);
    }
}
} // namespace

int main() {
    int total = 0, failed = 0;
    auto run = [&](const char *name, auto test) {
        ++total;
        try {
            test();
            std::printf("PASS %s\n", name);
        } catch (const std::exception &e) {
            ++failed;
            std::fprintf(stderr, "FAIL %s: %s\n", name, e.what());
        }
    };
    run("conservative startup gain", [] {
        CHECK(get<float>(kObjectIDVolumeLeft, scalarValue) == .25f);
        CHECK(get<float>(kObjectIDVolumeRight, scalarValue) == .25f);
    });
    run("disconnected sink outputs silence", [] {
        reset();
        auto input = pattern(512);
        enqueue(input);
        gTargetAvailable = false;
        CHECK(render(512) == Samples(1024, 0));
        CHECK(QueuedFrames() == 512);
    });
    run("stereo channel mapping", [] {
        auto result =
            get<std::array<UInt32, 2>>(kObjectIDDevice, kAudioDevicePropertyPreferredChannelsForStereo);
        CHECK(result[0] == 1 && result[1] == 2);
    });
    run("block output retargeting", [] {
        for (auto obj : {kObjectIDBox, kObjectIDDevice}) {
            auto address = MakeAddress(kPropertyTargetUID);
            Boolean writable = true;
            CHECK(IsPropertySettable(gDriverRef, obj, 0, &address, &writable) == noErr && !writable);
            CFStringRef bad = CFSTR("Another speaker");
            CHECK(SetPropertyData(gDriverRef, obj, 0, &address, 0, nullptr, sizeof(bad), &bad) ==
                  kAudioHardwareIllegalOperationError);
        }
    });
    run("reject nonfinite gain", [] {
        for (auto selector : {scalarValue, kAudioLevelControlPropertyDecibelValue}) {
            auto address = MakeAddress(selector);
            for (float bad : {NAN, INFINITY, -INFINITY}) {
                CHECK(SetPropertyData(gDriverRef, kObjectIDVolumeRight, 0, &address, 0, nullptr, sizeof(bad),
                                      &bad) == kAudioHardwareIllegalOperationError);
            }
        }
    });
    run("reject invalid reset payload", [] {
        auto address = MakeAddress(kPropertyReset);
        for (auto obj : {kObjectIDBox, kObjectIDDevice}) {
            CHECK(SetPropertyData(gDriverRef, obj, 0, &address, 0, nullptr, sizeof(CFPropertyListRef),
                                  nullptr) == kAudioHardwareBadPropertySizeError);
        }
    });
    run("output controls and clamping", controls);
    run("full level, interleaved", [] { checkGain(1, 1, false, false); });
    run("zero level, planar", [] { checkGain(0, 0, false, true); });
    run("mute, interleaved", [] { checkGain(.5f, 1, true, false); });
    run("independent gains, planar", [] { checkGain(.75f, .25f, false, true); });
    run("left only, interleaved", [] { checkGain(.5f, 0, false, false); });
    run("live mute and unmute", liveMute);
    run("priming, underrun, recovery", underflow);
    run("overflow and ring wrap", overflow);
    run("drain short tail after client closes", [] {
        reset();
        auto x = pattern(83);
        enqueue(x);
        gDrainDeadline.store(AudioGetCurrentHostTime() + AudioConvertNanosToHostTime(750000000));
        CHECK(HasPendingTail());
        auto out = render(512);
        x.resize(1024, 0);
        CHECK(out == x && !HasPendingTail() && gUnderruns == 0);
        CHECK(render(512) == Samples(1024, 0));
    });
    run("discard expired tails", [] {
        reset();
        auto x = pattern(200);
        enqueue(x);
        gDrainDeadline.store(1);
        CHECK(!HasPendingTail() && render(512) == Samples(1024, 0));
    });
    run("gain change ramps in 96 frames", [] {
        reset();
        Samples x(1024, 1.f);
        enqueue(x);
        CHECK(render(512) == x);
        set(kObjectIDVolumeLeft, scalarValue, .25f);
        enqueue(x);
        auto y = render(512);
        CHECK(y[0] < 1.f && y[0] > .99f);
        for (unsigned i = 1; i < 512; i++)
            CHECK(y[i * 2] <= y[i * 2 - 2] && y[i * 2 + 1] == 1.f);
        CHECK(y[190] == .25f && y[1022] == .25f);
        set(kObjectIDMute, muteValue, 1u);
        enqueue(x);
        CHECK(render(512) == Samples(1024, 0));
    });
    run("protect impulse after cold wake", [] {
        reset();
        gRunningClients = 1;
        Samples empty(1024, 0);
        for (int b = 0; b < 20; b++)
            enqueue(empty);
        Samples impulse(1024, 0);
        impulse[0] = .5f;
        impulse[1] = -.125f;
        enqueue(impulse);
        gLastWriteTicks = AudioGetCurrentHostTime() - AudioConvertNanosToHostTime(5000000);
        CHECK(render(512) == impulse);
        CHECK(gSilentRemoved == 10240 && gDroppedFrames == 0 && gUnderruns == 0);
        gRunningClients = 0;
    });
    run("reject inconsistent planar lengths", [] {
        reset();
        Samples left(509, 1), right(512, 1);
        alignas(AudioBufferList)
            std::byte storage[offsetof(AudioBufferList, mBuffers) + 2 * sizeof(AudioBuffer)]{};
        auto *list = new (storage) AudioBufferList{};
        list->mNumberBuffers = 2;
        list->mBuffers[0] = {1, 509 * 4, left.data()};
        list->mBuffers[1] = {1, 512 * 4, right.data()};
        FillOutputBufferList(list, 509);
        CHECK(left == Samples(509, 0) && right == Samples(512, 0));
    });
    run("buffer size range", bufferSize);
    run("reported dB vs actual gain", decibels);
    std::printf("Passed %d/%d offline tests\n", total - failed, total);
    return failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
