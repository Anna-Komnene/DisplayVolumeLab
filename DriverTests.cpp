// SPDX-License-Identifier: Apache-2.0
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
inline void initialize(void (*f)(bool)) {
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
inline void gain(float a, float b, bool m) {
    channel.left = a;
    channel.right = b;
    channel.mute = m;
    changes++;
}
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
static const AudioServerPlugInHostInterface mockHost{
    [](Host, AudioObjectID object, UInt32 count, const AudioObjectPropertyAddress *a) -> OSStatus {
        assert(count == 1 && a && object);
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
    bridge::simulate(true);
    flush();
    assert(changes == 1 && list() == 1 && get<ID>(kObjectIDPlugIn, kAudioPlugInPropertyDeviceList) == dev);
    assert(get<UInt32>(dev, kAudioDevicePropertyDeviceIsAlive) == 1);
    auto info = get<AudioServerPlugInCustomPropertyInfo>(dev, kAudioObjectPropertyCustomPropertyInfoList);
    assert(info.mSelector == 'stat');
    auto stat = get<CFStringRef>(dev, 'stat');
    assert(CFStringFind(stat, CFSTR("version=0.5.0"), 0).location != kCFNotFound);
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
    assert(put(kObjectIDVolumeLeft, kAudioLevelControlPropertyScalarValue, .5f) == 0);
    assert(bridge::channel.left == .5f && bridge::channel.right == .25f);
    assert(put(kObjectIDVolumeRight, kAudioLevelControlPropertyDecibelValue, -20.f) == 0);
    assert(std::abs(bridge::channel.right - .1f) < 1.e-6f);
    assert(put(kObjectIDVolumeLeft, kAudioLevelControlPropertyScalarValue, NAN) != 0);
    assert(put(kObjectIDMute, kAudioBooleanControlPropertyValue, 1u) == 0);
    assert(bridge::channel.mute);
    assert(put(kObjectIDMute, kAudioBooleanControlPropertyValue, 0u) == 0);
    assert(!bridge::channel.mute);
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
        for (auto object : {1u, 2u, 3u, 4u, 5u, 6u, 7u})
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
