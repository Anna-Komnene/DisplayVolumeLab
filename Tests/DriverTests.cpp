// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Compile this translation unit standalone. The host and control transport
// stay in process. The actual shared-memory ring and its clock are exercised.
// No installed devices, client HAL API calls, XPC or hardware playback.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "Channel.h"
#include <memory>
#include <cstdio>
#include <cassert>
#include <cmath>
namespace bridge {
static link04::Channel channel;
static std::atomic<unsigned> starts{0}, stops{0}, initCount{0}, changes{0};
static std::atomic<bool> online{false};
static void (*notify)(bool);
static bool (*restore)(xpc_object_t);
static unsigned gainHints = 0;
inline void initialize(void (*f)(bool), bool (*apply)(xpc_object_t)) {
    restore = apply;
    notify = f;
    initCount++;
}
inline bool available() { return online.load(); }
inline void running(bool b) {
    if (b)
        starts++;
    else
        stops++;
    channel.running = b;
}
inline void gain(const link04::GainSnapshot &v) {
    channel.storeGain(v);
    changes++;
}
inline void gainChanged() { ++gainHints; }
inline void request() {}
inline void clients(UInt32 n) { channel.clients=n; }
inline void push(const float *p, UInt32 n) { channel.store(p, n); }
inline void late() { channel.late++; }
inline CFStringRef copyStatus() { return channel.status(available()); }
inline void simulate(bool b) {
    online.store(b);
    notify(b);
}
} // namespace bridge
#define DVL_OFFLINE_DRIVER_TEST
#include "PureDriver.cpp"

using Host = AudioServerPlugInHostRef;
std::atomic<unsigned> changes{0};
static unsigned mainCalls, leftCalls, rightCalls, muteCalls;
template <typename T> T get(AudioObjectID d, AudioObjectPropertySelector k);
static const AudioServerPlugInHostInterface mockHost{
    [](Host, AudioObjectID object, UInt32 count, const AudioObjectPropertyAddress *a) -> OSStatus {
        assert(a && object);
        if (IsVolume(object)) {
            assert(count == 2 && a[0].mSelector == kAudioLevelControlPropertyScalarValue &&
                   a[1].mSelector == kAudioLevelControlPropertyDecibelValue);
            for (unsigned i = 0; i < count; ++i)
                assert(a[i].mScope == kAudioObjectPropertyScopeGlobal &&
                       a[i].mElement == kAudioObjectPropertyElementMain);
            // Synchronous reads from the host must already see the new value.
            const bool left = object == kObjectIDVolumeLeft;
            const bool main = object == kObjectIDVolumeMain;
            const float l = bridge::channel.left.load(), r = bridge::channel.right.load();
            const float value = main ? std::max(l, r) : (left ? l : r);
            assert(get<Float32>(object, a[0].mSelector) == value);
            assert(get<Float32>(object, a[1].mSelector) == ScalarToDB(value));
            ++(main ? mainCalls : (left ? leftCalls : rightCalls));
            return noErr;
        }
        assert(count == 1);
        if (object == kObjectIDMute) {
            assert(a->mSelector == kAudioBooleanControlPropertyValue);
            assert(get<UInt32>(object, a->mSelector) == UInt32(bridge::channel.mute.load()));
            ++muteCalls;
        }
        if (object == kObjectIDPlugIn && a->mSelector == kAudioPlugInPropertyDeviceList) {
            UInt32 bytes = 0;
            assert(GetPropertyDataSize(gDriverRef, object, 0, a, 0, nullptr, &bytes) == 0);
            assert(bytes == 0 || bytes == 4);
            changes++;
        }
        return noErr;
    },
    [](Host, CFStringRef, CFPropertyListRef *out) -> OSStatus {
        *out = nullptr;
        return noErr;
    },
    [](Host, CFStringRef, CFPropertyListRef) -> OSStatus { abort(); },
    [](Host, CFStringRef) -> OSStatus { abort(); },
    [](Host, AudioObjectID, UInt64, void *) -> OSStatus { abort(); }};
using ID = AudioObjectID;
using Key = AudioObjectPropertySelector;
template <typename T> T get(ID d, Key k) {
    T out{};
    auto a = MakeAddress(k);
    UInt32 n = 0;
    assert(HasProperty(gDriverRef, d, 0, &a));
    assert(GetPropertyDataSize(gDriverRef, d, 0, &a, 0, nullptr, &n) == 0);
    assert(n == sizeof(T));
    assert(GetPropertyData(gDriverRef, d, 0, &a, 0, nullptr, sizeof(T), &n, &out) == 0);
    assert(n == sizeof(T));
    return out;
}
template <typename T> OSStatus put(ID d, Key k, T t) {
    auto a = MakeAddress(k);
    Boolean yes = false;
    assert(IsPropertySettable(gDriverRef, d, 0, &a, &yes) == 0 && yes);
    return SetPropertyData(gDriverRef, d, 0, &a, 0, nullptr, sizeof(T), &t);
}
void flush() {
    dispatch_sync(gPublicationQueue, ^{ /* wait for pending publication updates */ });
}
unsigned list() {
    auto a = MakeAddress(kAudioPlugInPropertyDeviceList);
    UInt32 n = 0;
    assert(GetPropertyDataSize(gDriverRef, kObjectIDPlugIn, 0, &a, 0, nullptr, &n) == 0);
    return n / sizeof(ID);
}
int main() {
    auto dr = gDriverRef;
    constexpr auto dev = kObjectIDDevice, box = kObjectIDBox;
    assert(Initialize(dr, &mockHost) == 0);
    assert(Initialize(dr, &mockHost) == 0);
    assert(bridge::initCount == 1);
    assert(get<ID>(kObjectIDPlugIn, kAudioPlugInPropertyBoxList) == box);
    assert(bridge::channel.left == .25f && bridge::channel.right == .25f && !bridge::channel.mute &&
           bridge::changes == 1);
    assert(list() == 0 && StartIO(dr, dev, 1) != 0);
    auto profile = xpc_dictionary_create_empty();
    xpc_dictionary_set_uint64(profile, "profile", 1);
    xpc_dictionary_set_uint64(profile, "cap", 100);
    xpc_dictionary_set_bool(profile, "muted", false);
    xpc_dictionary_set_double(profile, "left", .25);
    xpc_dictionary_set_double(profile, "right", .25);
    xpc_dictionary_set_double(profile, "leftRatio", 1.);
    xpc_dictionary_set_double(profile, "rightRatio", 1.);
    assert(bridge::restore(profile) && bridge::channel.profile == 1 && list() == 0);
    bridge::simulate(true);
    flush();
    assert(changes == 1 && list() == 1 && get<ID>(kObjectIDPlugIn, kAudioPlugInPropertyDeviceList) == dev);
    assert(get<UInt32>(dev, kAudioDevicePropertyDeviceIsAlive) == 1);
    auto info = get<AudioServerPlugInCustomPropertyInfo>(dev, kAudioObjectPropertyCustomPropertyInfoList);
    assert(info.mSelector == 'stat');
    auto stat = get<CFStringRef>(dev, 'stat');
    assert(CFStringFind(stat, CFSTR("version=0.7.0"), 0).location != kCFNotFound);
    CFRelease(stat);
    for (auto k : {'tgud', 'rset', 'bfsz'}) {
        auto a = MakeAddress(k);
        assert(!HasProperty(dr, dev, 0, &a));
    }
    assert(put(dev, kAudioDevicePropertyBufferFrameSize, 512u) == 0);
    assert(get<UInt32>(dev, kAudioDevicePropertyBufferFrameSize) == 512);
    assert(put(dev, kAudioDevicePropertyBufferFrameSize, 128u) == 0);
    assert(put(dev, kAudioDevicePropertyNominalSampleRate, 44100.) != 0);
    assert(put(dev, kAudioDevicePropertyNominalSampleRate, 48000.) == 0);
    constexpr auto mainID = kObjectIDVolumeMain;
    constexpr auto scalar = kAudioLevelControlPropertyScalarValue;
    constexpr auto db = kAudioLevelControlPropertyDecibelValue;
    assert(get<UInt32>(mainID, kAudioObjectPropertyClass) == kAudioVolumeControlClassID);
    assert(get<UInt32>(mainID, kAudioControlPropertyScope) == kAudioObjectPropertyScopeOutput);
    assert(get<UInt32>(mainID, kAudioControlPropertyElement) == kAudioObjectPropertyElementMain);
    assert(get<Float32>(mainID, scalar) == .25f);
    for (Key key : {Key(kAudioObjectPropertyOwnedObjects), Key(kAudioObjectPropertyControlList)}) {
        auto addr = MakeAddress(key);
        AudioObjectID ids[5]{};
        UInt32 n = 0;
        assert(GetPropertyData(dr, dev, 0, &addr, 0, nullptr, sizeof(ids), &n, ids) == 0);
        assert(n == (key == kAudioObjectPropertyOwnedObjects ? 5 : 4) * sizeof(ID));
        for (auto id : {mainID, kObjectIDVolumeLeft, kObjectIDVolumeRight, kObjectIDMute})
            assert(std::count(ids, ids + n / sizeof(ID), id) == 1);
    }
    assert(put(kObjectIDVolumeLeft, kAudioLevelControlPropertyScalarValue, .5f) == 0);
    assert(bridge::channel.left == .5f && bridge::channel.right == .25f);
    assert(put(kObjectIDVolumeRight, kAudioLevelControlPropertyDecibelValue, -20.f) == 0);
    assert(std::abs(bridge::channel.right - .1f) < 1.e-6f);
    assert(put(kObjectIDVolumeLeft, kAudioLevelControlPropertyScalarValue, NAN) != 0);
    assert(put(kObjectIDMute, kAudioBooleanControlPropertyValue, 1u) == 0);
    assert(bridge::channel.mute);
    assert(put(kObjectIDMute, kAudioBooleanControlPropertyValue, 2u) == 0);
    assert(put(kObjectIDVolumeRight, kAudioLevelControlPropertyDecibelValue, -20.f) == 0);
    assert(put(kObjectIDMute, kAudioBooleanControlPropertyValue, 0u) == 0);
    assert(!bridge::channel.mute);
    assert(leftCalls == 1 && rightCalls == 1 && muteCalls == 2);
    const auto before = bridge::changes.load();
    // Replay two identical stereo passes and a redundant unmute per wheel step.
    for (unsigned i = 0; i < 64; ++i) {
        const float level = i % 2 ? .3125f : .25f;
        for (unsigned pass = 0; pass < 2; ++pass) {
            assert(put(kObjectIDVolumeLeft, kAudioLevelControlPropertyScalarValue, level) == 0);
            assert(put(kObjectIDVolumeRight, kAudioLevelControlPropertyScalarValue, level) == 0);
        }
        assert(put(kObjectIDMute, kAudioBooleanControlPropertyValue, 0u) == 0);
        assert(bridge::channel.left == level && bridge::channel.right == level && !bridge::channel.mute);
    }
    assert(leftCalls == 65 && rightCalls == 65 && muteCalls == 2 && bridge::changes == before + 128);
    assert(put(kObjectIDVolumeLeft, kAudioLevelControlPropertyScalarValue, 1.2f) == 0);
    assert(put(kObjectIDVolumeLeft, kAudioLevelControlPropertyDecibelValue, 0.f) == 0);
    assert(put(kObjectIDVolumeLeft, kAudioLevelControlPropertyScalarValue, std::nextafter(1.f, 0.f)) == 0);
    assert(leftCalls == 67 && rightCalls == 65);
    std::puts("PASS stereo volume notifications, redundant mute, exact changes and host readback.");
    // One main write updates both channels once. A repeated main write
    // and an unchanged mute must not produce additional notifications.
    assert(put(kObjectIDVolumeLeft, scalar, .5f) == 0);
    assert(put(kObjectIDVolumeRight, scalar, .25f) == 0);
    const auto oldMain = mainCalls, oldLeft = leftCalls, oldRight = rightCalls;
    const auto oldChanges = bridge::changes.load();
    for (unsigned i = 0; i < 256; ++i) {
        const float level = i % 2 ? .3125f : .25f;
        assert(put(mainID, scalar, level) == 0);
        assert(put(mainID, scalar, level) == 0);
        assert(put(kObjectIDMute, kAudioBooleanControlPropertyValue, 0u) == 0);
        assert(bridge::channel.left == level && bridge::channel.right == level * .5f);
    }
    assert(mainCalls == oldMain + 256 && leftCalls == oldLeft + 256 && rightCalls == oldRight + 256);
    assert(bridge::changes == oldChanges + 256 && muteCalls == 2);
    assert(put(mainID, scalar, NAN) != 0 && put(mainID, db, INFINITY) != 0);
    assert(put(mainID, scalar, -2.f) == 0 && !bridge::channel.left && !bridge::channel.right);
    assert(put(kObjectIDMute, kAudioBooleanControlPropertyValue, 1u) == 0);
    assert(put(mainID, db, 12.f) == 0 && bridge::channel.mute);
    assert(bridge::channel.left == 1.f && bridge::channel.right == .5f);
    assert(put(kObjectIDVolumeLeft, scalar, 0.f) == 0 && get<Float32>(mainID, scalar) == .5f);
    assert(put(mainID, scalar, 0.f) == 0 && put(mainID, scalar, .75f) == 0);
    assert(!bridge::channel.left && bridge::channel.right == .75f);
    assert(put(kObjectIDVolumeLeft, scalar, .75f) == 0);
    assert(put(mainID, scalar, .25f) == 0 && bridge::channel.left == .25f && bridge::channel.right == .25f);
    assert(put(kObjectIDMute, kAudioBooleanControlPropertyValue, 0u) == 0);
    std::puts("PASS linked main, balance through zero, mute, dB, repeated control writes and object lists.");
    // Switch profiles while still published. Limit the linked control, both
    // channel controls and dB writes. Re-announcing must not undo a wheel step.
    xpc_dictionary_set_uint64(profile, "profile", 2);
    xpc_dictionary_set_uint64(profile, "cap", 40);
    xpc_dictionary_set_bool(profile, "muted", true);
    xpc_dictionary_set_double(profile, "left", .8);
    xpc_dictionary_set_double(profile, "right", .4);
    const auto oldMute = muteCalls;
    assert(bridge::restore(profile));
    flush();
    auto saved = bridge::channel.gainSnapshot();
    assert(saved && saved->profile == 2 && saved->left == .4f && saved->right == .2f &&
           saved->leftRatio == 1.f && saved->rightRatio == .5f && saved->muted);
    assert(muteCalls == oldMute + 1 && get<float>(mainID, scalar) == .4f);
    auto hints = bridge::gainHints;
    const auto capped = mainCalls;
    for (unsigned i = 0; i < 1024; ++i)
        assert(put(mainID, scalar, .625f) == 0);
    assert(mainCalls == capped && bridge::gainHints == hints);
    assert(put(mainID, scalar, .25f) == 0 && bridge::gainHints == hints + 1);
    assert(bridge::restore(profile));
    flush();
    assert(get<float>(mainID, scalar) == .25f && get<float>(kObjectIDVolumeRight, scalar) == .125f);
    assert(put(mainID, db, 0.f) == 0 && get<float>(mainID, scalar) == .4f);
    assert(put(kObjectIDVolumeRight, db, 0.f) == 0 && get<float>(kObjectIDVolumeRight, scalar) == .4f);
    assert(put(kObjectIDVolumeLeft, scalar, 1.f) == 0 && get<float>(kObjectIDVolumeLeft, scalar) == .4f);
    assert(put(kObjectIDMute, kAudioBooleanControlPropertyValue, 0u) == 0 && !bridge::channel.mute);
    assert(bridge::gainHints == hints + 4);

    // Restore silent, left-panned audio. A later wheel step recalls the
    // balance, without inheriting the previous display's ceiling or mute.
    xpc_dictionary_set_uint64(profile, "profile", 3);
    xpc_dictionary_set_uint64(profile, "cap", 101);
    assert(!bridge::restore(profile) && bridge::channel.profile == 2);
    xpc_dictionary_set_uint64(profile, "cap", 75);
    xpc_dictionary_set_double(profile, "left", NAN);
    assert(!bridge::restore(profile) && bridge::channel.profile == 2);
    xpc_dictionary_set_double(profile, "left", 0.);
    xpc_dictionary_set_double(profile, "right", 0.);
    xpc_dictionary_set_double(profile, "rightRatio", .5);
    xpc_dictionary_set_bool(profile, "muted", false);
    assert(bridge::restore(profile));
    flush();
    assert(bridge::channel.profile == 3 && !bridge::channel.left && !bridge::channel.right);
    assert(put(mainID, scalar, 1.f) == 0 && bridge::channel.left == .75f && bridge::channel.right == .375f);
    assert(put(mainID, scalar, 0.f) == 0);
    saved = bridge::channel.gainSnapshot();
    assert(saved && !saved->left && !saved->right && saved->leftRatio == 1.f &&
           saved->rightRatio == .5f && !saved->muted);
    std::puts("PASS restore before publication, profile caps, mute, stereo balance, duplicate and invalid profiles.");

    // Save the same display while the wheel and mute button change. Stale
    // snapshot fields must not undo either change, even with a silent pan.
    xpc_dictionary_set_double(profile, "left", .125);
    xpc_dictionary_set_double(profile, "right", .25);
    auto update = [&](UInt64 next, UInt64 retain, UInt64 cap) {
        xpc_dictionary_set_uint64(profile, "profile", next);
        xpc_dictionary_set_uint64(profile, "retainProfile", retain);
        xpc_dictionary_set_uint64(profile, "cap", cap);
        assert(bridge::restore(profile));
        flush();
        saved = bridge::channel.gainSnapshot();
        assert(saved && saved->profile == next);
    };
    assert(put(kObjectIDMute, kAudioBooleanControlPropertyValue, 1u) == 0);
    update(4, 3, 60);
    assert(!saved->left && !saved->right && saved->leftRatio == 1.f && saved->rightRatio == .5f && saved->muted);
    assert(put(mainID, scalar, 1.f) == 0 && get<float>(mainID, scalar) == .6f);
    update(5, 4, 30);
    assert(saved->left == .3f && saved->right == .15f && saved->muted && get<float>(mainID, scalar) == .3f);
    update(6, 5, 100);
    assert(saved->left == .3f && saved->right == .15f && saved->muted);
    // A stale predecessor must never carry gain across displays.
    update(7, 5, 100);
    assert(saved->left == .125f && saved->right == .25f && !saved->muted);
    xpc_release(profile);
    std::puts("PASS same-display save retains live mute, gain and silent balance only for an exact predecessor.");
    assert(StartIO(dr, dev, 1) == 0);
    assert(StartIO(dr, dev, 2) == 0 && bridge::starts == 1);
    double sample;
    UInt64 tick, seed;
    assert(GetZeroTimeStamp(dr, dev, 1, &sample, &tick, &seed) == 0 && seed == gAnchorHostTime.load());
    assert(std::abs(double(tick - seed) - sample / kZeroTimestampPeriodFrames * gTicksPerPeriod) < 1.);
    // Simulate one complete period without depending on timer scheduling.
    gAnchorHostTime.store(seed - static_cast<UInt64>(gTicksPerPeriod * 1.5));
    UInt64 next, nextSeed;
    assert(GetZeroTimeStamp(dr, dev, 1, &sample, &next, &nextSeed) == 0 &&
           sample >= kZeroTimestampPeriodFrames && nextSeed == gAnchorHostTime.load());
    assert(std::abs(double(next - nextSeed) - sample / kZeroTimestampPeriodFrames * gTicksPerPeriod) < 1.);
    float b[256]{};
    const auto write = [&]() {
        return DoIOOperation(dr, dev, kObjectIDStreamOutput, 1, kAudioServerPlugInIOOperationWriteMix, 128,
                             nullptr, b, nullptr);
    };
    assert(write() == 0 && bridge::channel.write == 128);
    AudioServerPlugInIOCycleInfo late{};
    late.mCurrentTime.mFlags = late.mOutputTime.mFlags = kAudioTimeStampSampleTimeValid;
    late.mCurrentTime.mSampleTime = 129;
    assert(DoIOOperation(dr, dev, kObjectIDStreamOutput, 1, kAudioServerPlugInIOOperationWriteMix, 128, &late,
                         b, nullptr) != noErr);
    assert(bridge::channel.write == 128 && bridge::channel.late == 1);
    stat = get<CFStringRef>(dev, 'stat');
    assert(CFStringFind(stat, CFSTR(",late=1,"), 0).location != kCFNotFound);
    CFRelease(stat);
    assert(StopIO(dr, dev, 1) == 0 && bridge::stops == 0);
    assert(write() == 0 && bridge::channel.write == 256);
    bridge::simulate(false);
    flush();
    assert(changes == 2 && list() == 0 && bridge::stops == 1);
    assert(write() == 0 && bridge::channel.write == 256);
    bridge::simulate(true);
    flush();
    assert(changes == 3 && list() == 1 && bridge::starts == 2);
    assert(write() == 0 && bridge::channel.write == 384);
    assert(StopIO(dr, dev, 2) == 0 && bridge::stops == 2);
    assert(StopIO(dr, dev, 2) != 0);
    assert(put(box, kAudioBoxPropertyAcquired, 0u) == 0);
    flush();
    assert(changes == 4 && list() == 0);
    assert(put(box, kAudioBoxPropertyAcquired, 1u) == 0);
    flush();
    assert(changes == 5 && list() == 1);
    // Exercise each advertised property in every supported object/scope.
    // Counting the shared transport and latency selectors once each per object/scope.
    // ASan checks writes past both the exact-size and the shortened buffer.
    static_assert(UInt32(kAudioBoxPropertyTransportType) == UInt32(kAudioDevicePropertyTransportType));
    static_assert(UInt32(kAudioStreamPropertyLatency) == UInt32(kAudioDevicePropertyLatency));
    const Key all[] = {kAudioBooleanControlPropertyValue,
                       kAudioBoxPropertyAcquired,
                       kAudioBoxPropertyAcquisitionFailed,
                       kAudioBoxPropertyBoxUID,
                       kAudioBoxPropertyDeviceList,
                       kAudioBoxPropertyHasAudio,
                       kAudioBoxPropertyHasMIDI,
                       kAudioBoxPropertyHasVideo,
                       kAudioBoxPropertyIsProtected,
                       kAudioControlPropertyElement,
                       kAudioControlPropertyScope,
                       kAudioDevicePropertyActualSampleRate,
                       kAudioDevicePropertyAvailableNominalSampleRates,
                       kAudioDevicePropertyBufferFrameSize,
                       kAudioDevicePropertyBufferFrameSizeRange,
                       kAudioDevicePropertyClockAlgorithm,
                       kAudioDevicePropertyClockDomain,
                       kAudioDevicePropertyClockIsStable,
                       kAudioDevicePropertyDeviceCanBeDefaultDevice,
                       kAudioDevicePropertyDeviceCanBeDefaultSystemDevice,
                       kAudioDevicePropertyDeviceIsAlive,
                       kAudioDevicePropertyDeviceIsRunning,
                       kAudioDevicePropertyDeviceIsRunningSomewhere,
                       kAudioDevicePropertyDeviceUID,
                       kAudioDevicePropertyHogMode,
                       kAudioDevicePropertyIOCycleUsage,
                       kAudioDevicePropertyIsHidden,
                       kAudioDevicePropertyLatency,
                       kAudioDevicePropertyModelUID,
                       kAudioDevicePropertyNominalSampleRate,
                       kAudioDevicePropertyPlugIn,
                       kAudioDevicePropertyPreferredChannelLayout,
                       kAudioDevicePropertyPreferredChannelsForStereo,
                       kAudioDevicePropertyRelatedDevices,
                       kAudioDevicePropertySafetyOffset,
                       kAudioDevicePropertyStreamConfiguration,
                       kAudioDevicePropertyStreams,
                       kAudioDevicePropertyTransportType,
                       kAudioDevicePropertyUsesVariableBufferFrameSizes,
                       kAudioDevicePropertyZeroTimeStampPeriod,
                       kAudioLevelControlPropertyConvertDecibelsToScalar,
                       kAudioLevelControlPropertyConvertScalarToDecibels,
                       kAudioLevelControlPropertyDecibelRange,
                       kAudioLevelControlPropertyDecibelValue,
                       kAudioLevelControlPropertyScalarValue,
                       kAudioObjectPropertyBaseClass,
                       kAudioObjectPropertyClass,
                       kAudioObjectPropertyControlList,
                       kAudioObjectPropertyCustomPropertyInfoList,
                       kAudioObjectPropertyElementName,
                       kAudioObjectPropertyManufacturer,
                       kAudioObjectPropertyName,
                       kAudioObjectPropertyOwnedObjects,
                       kAudioObjectPropertyOwner,
                       kAudioPlugInPropertyBoxList,
                       kAudioPlugInPropertyBundleID,
                       kAudioPlugInPropertyDeviceList,
                       kAudioPlugInPropertyTranslateUIDToBox,
                       kAudioPlugInPropertyTranslateUIDToDevice,
                       kAudioStreamPropertyAvailablePhysicalFormats,
                       kAudioStreamPropertyAvailableVirtualFormats,
                       kAudioStreamPropertyDirection,
                       kAudioStreamPropertyIsActive,
                       kAudioStreamPropertyPhysicalFormat,
                       kAudioStreamPropertyStartingChannel,
                       kAudioStreamPropertyTerminalType,
                       kAudioStreamPropertyVirtualFormat,
                       kPropertyStatus};
    unsigned visited = 0;
    for (auto key : all)
        for (auto object : {1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u})
            for (auto scope : {kAudioObjectPropertyScopeInput, kAudioObjectPropertyScopeOutput,
                               kAudioObjectPropertyScopeGlobal}) {
                auto a = MakeAddress(key, scope);
                if (!HasProperty(dr, object, 0, &a))
                    continue;
                UInt32 n = 0;
                assert(GetPropertyDataSize(dr, object, 0, &a, 0, nullptr, &n) == noErr);
                std::unique_ptr<std::byte[]> data(new std::byte[std::max(1u, n)]{});
                UInt32 filled = 0;
                auto res = GetPropertyData(dr, object, 0, &a, 0, nullptr, n, &filled, data.get());
                if (res || filled > n) {
                    printf("BAD KEY %u %08x %d %d %d\n", object, key, n, filled, res);
                    abort();
                }
                if (key == 'stat')
                    CFRelease(*reinterpret_cast<CFStringRef *>(data.get()));
                visited++;
                if (n > 1) {
                    std::unique_ptr<std::byte[]> small(new std::byte[n - 1]{});
                    auto s = GetPropertyData(dr, object, 0, &a, 0, nullptr, n - 1, &filled, small.get());
                    assert(s || filled <= n - 1);
                }
            }
    printf("PASS %u properties, exact and undersized buffers.\n", visited);
    puts("PASS mock driver host, no device or playback");
}
