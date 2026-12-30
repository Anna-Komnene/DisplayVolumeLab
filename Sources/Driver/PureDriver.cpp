// SPDX-License-Identifier: Apache-2.0 AND LicenseRef-MITNC-1.1
// Upstream portions remain Apache-2.0. Display Volume Lab modifications are MITNC-1.1. See NOTICE.
// Display Volume Lab, experimental derivative of Mac Display Volume
// by boyan01, https://github.com/boyan01/mac-display-volume (Apache-2.0).
// Changes: auto-detect the single matching HDMI stereo sink, never change
// system defaults, read-only target, monitor reconfiguration, lower initial
// gain, accurate dB scale, output and property size validation. See NOTICE.
// v0.2: adaptive HDMI relay, bounded startup, asynchronous discovery,
// stream-format observation, idle drainage, watchdog and status counters.
// v0.3: independent bundle, device, and factory IDs; exact configurable
// HDMI or DisplayPort selection and revised relay handling for small blocks.
// v0.4: output-only virtual device. The separate relay is the sole hardware
// client. No device discovery, AudioDevice I/O, or physical controls live here.
// AudioHardware.h supplies selector constants only. No client HAL calls.
#include <mach/mach_time.h>
#include <CoreAudio/AudioHardware.h>
#include <CoreAudio/AudioServerPlugIn.h>
#include <CoreFoundation/CoreFoundation.h>
#include <os/log.h>
#include <dispatch/dispatch.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstddef>
#include <cmath>
#include <cstring>
#include <limits>
#include <mutex>
#if !defined(DVL_OFFLINE_DRIVER_TEST)
#include "DriverBridge.h"
#endif

namespace {

constexpr AudioObjectID kObjectIDPlugIn = kAudioObjectPlugInObject;
constexpr AudioObjectID kObjectIDBox = 2;
constexpr AudioObjectID kObjectIDDevice = 3;
constexpr AudioObjectID kObjectIDStreamOutput = 4;
constexpr AudioObjectID kObjectIDVolumeLeft = 5;
constexpr AudioObjectID kObjectIDVolumeRight = 6;
constexpr AudioObjectID kObjectIDMute = 7;
constexpr AudioObjectID kObjectIDVolumeMain = 8;
constexpr AudioObjectID kControls[] = {
    kObjectIDVolumeMain, kObjectIDVolumeLeft, kObjectIDVolumeRight, kObjectIDMute};
constexpr AudioObjectID kDeviceObjects[] = {
    kObjectIDStreamOutput, kObjectIDVolumeMain, kObjectIDVolumeLeft, kObjectIDVolumeRight, kObjectIDMute};

constexpr AudioObjectPropertySelector kPropertyStatus = 'stat';

constexpr UInt32 kChannels = 2;
constexpr UInt32 kBytesPerChannel = sizeof(Float32);
constexpr UInt32 kBytesPerFrame = kChannels * kBytesPerChannel;
constexpr UInt32 kDefaultBufferFrames = 128;
constexpr UInt32 kZeroTimestampPeriodFrames = 16384;
constexpr Float64 kDefaultSampleRate = 48000.0;
constexpr Float32 kMinDB = -60.0f;
constexpr Float32 kMaxDB = 0.0f;

AudioServerPlugInHostRef gHost = nullptr;
std::atomic<UInt32> gRefCount{1};
extern AudioServerPlugInDriverRef gDriverRef;

std::mutex gStateMutex;
std::once_flag gInitialized;
dispatch_queue_t gPublicationQueue =
    dispatch_queue_create("local.displayvolumelab.Audio.publication", DISPATCH_QUEUE_SERIAL);
double gTicksPerPeriod = 0.0; // Immutable after Initialize.
constexpr UInt32 kSmallestBufferFrames = 64;
constexpr UInt32 kLargestBufferFrames = 4096;
std::atomic<UInt32> gRunningClients{0};
std::atomic<UInt32> gPreferredBufferFrames{kDefaultBufferFrames};
// The main control is a linked view of the absolute channel gains. There
// is no second gain stage. Ratios are guarded by gStateMutex and survive
// a trip to zero, so a wheel adjustment never recentres a panned signal.
std::atomic<Float32> gVolumeMain{0.25f};
Float32 gLeftRatio = 1, gRightRatio = 1, gCeiling = 1;
UInt64 gProfile = 0; // Protected by gStateMutex along with ratios and ceiling.
std::atomic<Float32> gVolumeLeft{0.25f};
std::atomic<Float32> gVolumeRight{0.25f};
std::atomic_bool gMute{false};
std::atomic_bool gStreamOutputActive{true};
std::atomic_bool gBoxAcquired{true};
std::atomic_bool gTargetAvailable{false};
std::atomic_bool gDevicePublished{false};
std::atomic<UInt64> gAnchorHostTime{0};

AudioObjectPropertyAddress MakeAddress(AudioObjectPropertySelector selector,
                                       AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal,
                                       AudioObjectPropertyElement element = kAudioObjectPropertyElementMain) {
    return AudioObjectPropertyAddress{selector, scope, element};
}

std::array<char, 5> SelectorString(AudioObjectPropertySelector selector) {
    return {
        static_cast<char>((selector >> 24) & 0xff),
        static_cast<char>((selector >> 16) & 0xff),
        static_cast<char>((selector >> 8) & 0xff),
        static_cast<char>(selector & 0xff),
        '\0',
    };
}

void LogUnknownProperty(const char *operation, AudioObjectID objectID,
                        const AudioObjectPropertyAddress *address) {
    if (address == nullptr) {
        return;
    }
    auto selector = SelectorString(address->mSelector);
    auto scope = SelectorString(address->mScope);
    os_log_error(OS_LOG_DEFAULT,
                 "DisplayVolumeLab %{public}s unknown property object=%u selector=%{public}s "
                 "scope=%{public}s element=%u",
                 operation, objectID, selector.data(), scope.data(), address->mElement);
}

bool IsSupportedSampleRate(Float64 sampleRate) { return sampleRate == kDefaultSampleRate; }

bool HasSupportedStreamShape(const AudioStreamBasicDescription &format) {
    return format.mFormatID == kAudioFormatLinearPCM &&
           format.mFormatFlags ==
               static_cast<AudioFormatFlags>(static_cast<UInt32>(kAudioFormatFlagIsFloat) |
                                             static_cast<UInt32>(kAudioFormatFlagsNativeEndian) |
                                             static_cast<UInt32>(kAudioFormatFlagIsPacked)) &&
           format.mBytesPerPacket == kBytesPerFrame && format.mFramesPerPacket == 1 &&
           format.mBytesPerFrame == kBytesPerFrame && format.mChannelsPerFrame == kChannels &&
           format.mBitsPerChannel == kBytesPerChannel * 8;
}

bool HasValidSampleTime(const AudioTimeStamp &timeStamp) {
    return (timeStamp.mFlags & kAudioTimeStampSampleTimeValid) != 0;
}

bool IsLateWriteMix(const AudioServerPlugInIOCycleInfo *cycleInfo, UInt32 frameCount) {
    if (cycleInfo == nullptr || !HasValidSampleTime(cycleInfo->mCurrentTime) ||
        !HasValidSampleTime(cycleInfo->mOutputTime)) {
        return false;
    }

    return cycleInfo->mCurrentTime.mSampleTime >
           cycleInfo->mOutputTime.mSampleTime + static_cast<Float64>(frameCount);
}

CFUUIDRef CreateFactoryUUID() {
    return CFUUIDCreateFromString(nullptr, CFSTR("4D45A512-E005-4306-ABE8-116AD29CA509"));
}

AudioClassID ClassIDForObject(AudioObjectID objectID) {
    switch (objectID) {
    case kObjectIDPlugIn:
        return kAudioPlugInClassID;
    case kObjectIDBox:
        return kAudioBoxClassID;
    case kObjectIDDevice:
        return kAudioDeviceClassID;
    case kObjectIDStreamOutput:
        return kAudioStreamClassID;
    case kObjectIDVolumeMain:
    case kObjectIDVolumeLeft:
    case kObjectIDVolumeRight:
        return kAudioVolumeControlClassID;
    case kObjectIDMute:
        return kAudioMuteControlClassID;
    default:
        return kAudioObjectClassID;
    }
}

AudioClassID BaseClassIDForObject(AudioObjectID objectID) {
    switch (objectID) {
    case kObjectIDPlugIn:
    case kObjectIDBox:
    case kObjectIDDevice:
    case kObjectIDStreamOutput:
        return kAudioObjectClassID;
    case kObjectIDVolumeMain:
    case kObjectIDVolumeLeft:
    case kObjectIDVolumeRight:
        return kAudioLevelControlClassID;
    case kObjectIDMute:
        return kAudioBooleanControlClassID;
    default:
        return kAudioObjectClassID;
    }
}

UInt32 WriteObjectIDs(void *outData, UInt32 inDataSize, const AudioObjectID *ids, UInt32 count) {
    UInt32 writableCount = std::min(count, inDataSize / static_cast<UInt32>(sizeof(AudioObjectID)));
    if (writableCount > 0) {
        std::memcpy(outData, ids, writableCount * sizeof(AudioObjectID));
    }
    return writableCount * sizeof(AudioObjectID);
}

AudioStreamBasicDescription StreamFormatForSampleRate(Float64 sampleRate) {
    AudioStreamBasicDescription format{};
    format.mSampleRate = sampleRate;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = static_cast<AudioFormatFlags>(static_cast<UInt32>(kAudioFormatFlagIsFloat) |
                                                        static_cast<UInt32>(kAudioFormatFlagsNativeEndian) |
                                                        static_cast<UInt32>(kAudioFormatFlagIsPacked));
    format.mBytesPerPacket = kBytesPerFrame;
    format.mFramesPerPacket = 1;
    format.mBytesPerFrame = kBytesPerFrame;
    format.mChannelsPerFrame = kChannels;
    format.mBitsPerChannel = kBytesPerChannel * 8;
    return format;
}

Float32 ScalarToDB(Float32 scalar) {
    if (!std::isfinite(scalar) || scalar <= 0)
        return kMinDB;
    return std::clamp(20.f * std::log10(scalar), kMinDB, kMaxDB);
}

Float32 DBToScalar(Float32 db) {
    if (!std::isfinite(db) || db <= kMinDB)
        return 0.f;
    return std::pow(10.0f, std::min(db, kMaxDB) / 20.f);
}

void Notify(AudioObjectID objectID, AudioObjectPropertySelector selector,
            AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal,
            AudioObjectPropertyElement element = kAudioObjectPropertyElementMain) {
    if (gHost == nullptr) {
        return;
    }
    AudioObjectPropertyAddress address = MakeAddress(selector, scope, element);
    gHost->PropertiesChanged(gHost, objectID, 1, &address);
}

void ReanchorTimelineLocked() {
    // Use the epoch's mach time as its seed too. Readers need a single
    // atomic load for a consistent (time, seed) pair on the real-time path.
    gAnchorHostTime.store(mach_absolute_time(), std::memory_order_release);
}

void SyncGainLocked() {
    bridge::gain({gProfile, gVolumeLeft.load(), gVolumeRight.load(), gLeftRatio, gRightRatio, gMute.load()});
}

// The host can synchronously query properties during PropertiesChanged.
// Serialize availability changes, but never hold the state lock over a host call.
void UpdateDevicePublication() {
    bool publish;
    {
        std::lock_guard<std::mutex> lock(gStateMutex);
        publish = gBoxAcquired.load() && gTargetAvailable.load();
        if (gDevicePublished.exchange(publish) == publish)
            return;
        if (publish)
            SyncGainLocked();
        if (gRunningClients.load())
            bridge::running(publish);
    }
    Notify(kObjectIDBox, kAudioBoxPropertyDeviceList);
    Notify(kObjectIDPlugIn, kAudioPlugInPropertyDeviceList);
    Notify(kObjectIDPlugIn, kAudioObjectPropertyOwnedObjects);
    Notify(kObjectIDBox, kPropertyStatus);
    if (publish) {
        Notify(kObjectIDDevice, kAudioDevicePropertyDeviceIsAlive);
        Notify(kObjectIDDevice, kPropertyStatus);
    }
}

void AvailabilityChanged(bool online) {
    gTargetAvailable.store(online, std::memory_order_release);
    dispatch_async(gPublicationQueue, ^{
      UpdateDevicePublication();
    });
}

bool IsStreamObject(AudioObjectID objectID) { return objectID == kObjectIDStreamOutput; }

bool IsVolume(AudioObjectID id) {
    return id == kObjectIDVolumeMain || id == kObjectIDVolumeLeft || id == kObjectIDVolumeRight;
}

bool IsControlObject(AudioObjectID objectID) { return IsVolume(objectID) || objectID == kObjectIDMute; }

Float32 Volume(AudioObjectID id) {
    if (id == kObjectIDVolumeMain)
        return gVolumeMain.load(std::memory_order_acquire);
    return (id == kObjectIDVolumeLeft ? gVolumeLeft : gVolumeRight).load(std::memory_order_acquire);
}

void NotifyLevel(AudioObjectID id) {
    if (!gHost)
        return;
    const AudioObjectPropertyAddress changed[] = {
        MakeAddress(kAudioLevelControlPropertyScalarValue),
        MakeAddress(kAudioLevelControlPropertyDecibelValue)};
    gHost->PropertiesChanged(gHost, id, 2, changed);
}

// A complete profile must be installed before the relay may start this display.
// The service owns device identity. This driver only receives an opaque generation
// and bounded gain controls, never the UID or the user's display name.
bool ApplyProfile(xpc_object_t message) {
    const auto profile = xpc_dictionary_get_uint64(message, "profile");
    const auto retain = xpc_dictionary_get_uint64(message, "retainProfile");
    const auto percent = xpc_dictionary_get_uint64(message, "cap");
    auto mute = xpc_dictionary_get_value(message, "muted");
    if (!profile || !percent || percent > 100 || !mute || xpc_get_type(mute) != XPC_TYPE_BOOL)
        return false;
    auto scalar = [&](const char *key, float &result) {
        auto field = xpc_dictionary_get_value(message, key);
        if (!field || xpc_get_type(field) != XPC_TYPE_DOUBLE)
            return false;
        double value = xpc_double_get_value(field);
        if (!(value >= 0 && value <= 1))
            return false;
        result = Float32(value);
        return true;
    };
    float left, right, lRatio, rRatio;
    if (!scalar("left", left) || !scalar("right", right) ||
        !scalar("leftRatio", lRatio) || !scalar("rightRatio", rRatio))
        return false;
    const float ceiling = Float32(percent) / 100.f;
    bool muted = xpc_bool_get_value(mute);
    float level = std::max(left, right);
    if (level > 0) {
        lRatio = left / level;
        rRatio = right / level;
    } else if (std::max(lRatio, rRatio) != 1.f) {
        // At zero there is no amplitude from which to infer a balance.
        return false;
    }
    bool mainChanged, leftChanged, rightChanged, muteChanged;
    {
        std::lock_guard<std::mutex> lock(gStateMutex);
        if (gProfile == profile)
            return true;
        // A wheel or mute event can arrive while the relay saves settings.
        // Carry it forward only for an exact same-display predecessor.
        if (retain && retain == gProfile) {
            left = gVolumeLeft.load();
            right = gVolumeRight.load();
            level = std::max(left, right);
            lRatio = gLeftRatio;
            rRatio = gRightRatio;
            muted = gMute.load();
        }
        if (level > ceiling) {
            level = ceiling;
            left = level * lRatio;
            right = level * rRatio;
        }
        gProfile = profile;
        gCeiling = ceiling;
        gLeftRatio = lRatio;
        gRightRatio = rRatio;
        leftChanged = gVolumeLeft.exchange(left) != left;
        rightChanged = gVolumeRight.exchange(right) != right;
        mainChanged = gVolumeMain.exchange(level) != level;
        muteChanged = gMute.exchange(muted) != muted;
        SyncGainLocked();
        if (!gDevicePublished.load())
            return true;
    }
    // Keep synchronous host re-entry off the transport queue. During first
    // publication the host reads the restored controls as part of enumeration.
    dispatch_async(gPublicationQueue, ^{
      if (!gDevicePublished.load())
          return;
      if (mainChanged)
          NotifyLevel(kObjectIDVolumeMain);
      if (leftChanged)
          NotifyLevel(kObjectIDVolumeLeft);
      if (rightChanged)
          NotifyLevel(kObjectIDVolumeRight);
      if (muteChanged)
          Notify(kObjectIDMute, kAudioBooleanControlPropertyValue);
    });
    return true;
}

void SetLevel(AudioObjectID id, Float32 value) {
    bool mainChanged, leftChanged, rightChanged;
    {
        std::lock_guard<std::mutex> lock(gStateMutex);
        value = std::min(value, gCeiling);
        // Compare normalized values exactly. A second identical HAL write
        // needs no work, but a genuine one-ULP change must not be lost.
        if (Volume(id) == value)
            return;

        Float32 left = Volume(kObjectIDVolumeLeft), right = Volume(kObjectIDVolumeRight);
        Float32 main = value;
        if (id == kObjectIDVolumeMain) {
            left = value * gLeftRatio;
            right = value * gRightRatio;
        } else {
            (id == kObjectIDVolumeLeft ? left : right) = value;
            main = std::max(left, right);
            if (main > 0) {
                gLeftRatio = left / main;
                gRightRatio = right / main;
            }
        }

        leftChanged = gVolumeLeft.exchange(left) != left;
        rightChanged = gVolumeRight.exchange(right) != right;
        mainChanged = gVolumeMain.exchange(main) != main;
        SyncGainLocked();
    }

    bridge::gainChanged();
    // The host may re-enter the driver when notified. All related properties
    // and the relay must already agree, with the state lock released.
    if (mainChanged)
        NotifyLevel(kObjectIDVolumeMain);
    if (leftChanged)
        NotifyLevel(kObjectIDVolumeLeft);
    if (rightChanged)
        NotifyLevel(kObjectIDVolumeRight);
}

Boolean HasPlugInProperty(AudioObjectPropertySelector selector) {
    switch (selector) {
    case kAudioObjectPropertyBaseClass:
    case kAudioObjectPropertyClass:
    case kAudioObjectPropertyOwner:
    case kAudioObjectPropertyManufacturer:
    case kAudioObjectPropertyOwnedObjects:
    case kAudioPlugInPropertyBundleID:
    case kAudioPlugInPropertyDeviceList:
    case kAudioPlugInPropertyTranslateUIDToDevice:
    case kAudioPlugInPropertyBoxList:
    case kAudioPlugInPropertyTranslateUIDToBox:
        return true;
    default:
        return false;
    }
}

Boolean HasBoxProperty(AudioObjectPropertySelector selector) {
    switch (selector) {
    case kAudioObjectPropertyBaseClass:
    case kAudioObjectPropertyClass:
    case kAudioObjectPropertyOwner:
    case kAudioObjectPropertyName:
    case kAudioObjectPropertyManufacturer:
    case kAudioObjectPropertyCustomPropertyInfoList:
    case kAudioBoxPropertyBoxUID:
    case kAudioBoxPropertyTransportType:
    case kAudioBoxPropertyHasAudio:
    case kAudioBoxPropertyHasVideo:
    case kAudioBoxPropertyHasMIDI:
    case kAudioBoxPropertyIsProtected:
    case kAudioBoxPropertyAcquired:
    case kAudioBoxPropertyAcquisitionFailed:
    case kAudioBoxPropertyDeviceList:
    case kPropertyStatus:
        return true;
    default:
        return false;
    }
}

Boolean HasDeviceProperty(AudioObjectPropertySelector selector, AudioObjectPropertyScope scope) {
    switch (selector) {
    case kAudioObjectPropertyBaseClass:
    case kAudioObjectPropertyClass:
    case kAudioObjectPropertyOwner:
    case kAudioObjectPropertyName:
    case kAudioObjectPropertyManufacturer:
    case kAudioObjectPropertyOwnedObjects:
    case kAudioObjectPropertyCustomPropertyInfoList:
        return true;
    default:
        break;
    }

    switch (selector) {
    case kAudioDevicePropertyDeviceUID:
    case kAudioDevicePropertyModelUID:
    case kAudioDevicePropertyTransportType:
    case kAudioDevicePropertyPlugIn:
    case kAudioDevicePropertyRelatedDevices:
    case kAudioDevicePropertyClockDomain:
    case kAudioDevicePropertyClockAlgorithm:
    case kAudioDevicePropertyClockIsStable:
    case kAudioDevicePropertyDeviceIsAlive:
    case kAudioDevicePropertyDeviceIsRunning:
    case kAudioDevicePropertyDeviceIsRunningSomewhere:
    case kAudioDevicePropertyDeviceCanBeDefaultDevice:
    case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice:
    case kAudioDevicePropertyHogMode:
    case kAudioDevicePropertyLatency:
    case kAudioDevicePropertySafetyOffset:
    case kAudioDevicePropertyNominalSampleRate:
    case kAudioDevicePropertyActualSampleRate:
    case kAudioDevicePropertyAvailableNominalSampleRates:
    case kAudioDevicePropertyIsHidden:
    case kAudioDevicePropertyZeroTimeStampPeriod:
    case kAudioDevicePropertyStreams:
    case kAudioDevicePropertyStreamConfiguration:
        return scope == kAudioObjectPropertyScopeGlobal || scope == kAudioObjectPropertyScopeInput ||
               scope == kAudioObjectPropertyScopeOutput;
    case kAudioDevicePropertyBufferFrameSize:
    case kAudioDevicePropertyBufferFrameSizeRange:
    case kAudioDevicePropertyUsesVariableBufferFrameSizes:
    case kAudioDevicePropertyIOCycleUsage:
    case kAudioObjectPropertyControlList:
    case kAudioDevicePropertyPreferredChannelsForStereo:
    case kAudioDevicePropertyPreferredChannelLayout:
        return scope == kAudioObjectPropertyScopeGlobal || scope == kAudioObjectPropertyScopeOutput;
    case kPropertyStatus:
        return true;
    default:
        return false;
    }
}

Boolean HasStreamProperty(AudioObjectPropertySelector selector) {
    switch (selector) {
    case kAudioObjectPropertyBaseClass:
    case kAudioObjectPropertyClass:
    case kAudioObjectPropertyOwner:
    case kAudioObjectPropertyName:
    case kAudioObjectPropertyManufacturer:
    case kAudioObjectPropertyElementName:
    case kAudioObjectPropertyOwnedObjects:
    case kAudioObjectPropertyControlList:
    case kAudioStreamPropertyIsActive:
    case kAudioStreamPropertyDirection:
    case kAudioStreamPropertyTerminalType:
    case kAudioStreamPropertyStartingChannel:
    case kAudioStreamPropertyLatency:
    case kAudioStreamPropertyVirtualFormat:
    case kAudioStreamPropertyPhysicalFormat:
    case kAudioStreamPropertyAvailableVirtualFormats:
    case kAudioStreamPropertyAvailablePhysicalFormats:
        return true;
    default:
        return false;
    }
}

Boolean HasControlProperty(AudioObjectID objectID, AudioObjectPropertySelector selector) {
    switch (selector) {
    case kAudioObjectPropertyBaseClass:
    case kAudioObjectPropertyClass:
    case kAudioObjectPropertyOwner:
    case kAudioObjectPropertyName:
    case kAudioObjectPropertyManufacturer:
    case kAudioObjectPropertyElementName:
    case kAudioObjectPropertyOwnedObjects:
    case kAudioObjectPropertyControlList:
    case kAudioControlPropertyScope:
    case kAudioControlPropertyElement:
        return true;
    case kAudioLevelControlPropertyScalarValue:
    case kAudioLevelControlPropertyDecibelValue:
    case kAudioLevelControlPropertyDecibelRange:
    case kAudioLevelControlPropertyConvertScalarToDecibels:
    case kAudioLevelControlPropertyConvertDecibelsToScalar:
        return IsVolume(objectID);
    case kAudioBooleanControlPropertyValue:
        return objectID == kObjectIDMute;
    default:
        return false;
    }
}

HRESULT QueryInterface(void *driver, REFIID uuid, LPVOID *interface) {
    if (driver == nullptr || interface == nullptr) {
        return E_POINTER;
    }
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }

    CFUUIDRef requestedUUID = CFUUIDCreateFromUUIDBytes(nullptr, uuid);
    if (requestedUUID == nullptr) {
        *interface = nullptr;
        return E_NOINTERFACE;
    }
    if (CFEqual(requestedUUID, kAudioServerPlugInDriverInterfaceUUID) ||
        CFEqual(requestedUUID, IUnknownUUID)) {
        *interface = driver;
        gRefCount += 1;
    } else {
        *interface = nullptr;
    }
    CFRelease(requestedUUID);
    return *interface == nullptr ? E_NOINTERFACE : S_OK;
}

ULONG AddRef(void *) { return ++gRefCount; }

ULONG Release(void *) {
    UInt32 before = gRefCount.load();
    while (before && !gRefCount.compare_exchange_weak(before, before - 1)) {
    }
    if (before == 1) {
        CFUUIDRef factoryUUID = CreateFactoryUUID();
        CFPlugInRemoveInstanceForFactory(factoryUUID);
        CFRelease(factoryUUID);
    }
    return before ? before - 1 : 0;
}

OSStatus Initialize(AudioServerPlugInDriverRef driver, AudioServerPlugInHostRef host) {
    if (driver != gDriverRef || host == nullptr)
        return kAudioHardwareBadObjectError;
    std::call_once(gInitialized, [host] {
        gHost = host;
        mach_timebase_info_data_t tb{};
        mach_timebase_info(&tb);
        gTicksPerPeriod = (1.0e9 * tb.denom / tb.numer) * kZeroTimestampPeriodFrames / kDefaultSampleRate;
        ReanchorTimelineLocked();
        bridge::initialize(AvailabilityChanged, ApplyProfile);
        {
            std::lock_guard<std::mutex> lock(gStateMutex);
            SyncGainLocked();
        }
        // The bridge announces changes asynchronously. The box is always
        // discoverable even during handshake or without a physical device.
    });
    return noErr;
}

OSStatus CreateDevice(AudioServerPlugInDriverRef driver, CFDictionaryRef, const AudioServerPlugInClientInfo *,
                      AudioObjectID *) {
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }
    return kAudioHardwareUnsupportedOperationError;
}

OSStatus DestroyDevice(AudioServerPlugInDriverRef driver, AudioObjectID) {
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }
    return kAudioHardwareUnsupportedOperationError;
}

OSStatus AddDeviceClient(AudioServerPlugInDriverRef driver, AudioObjectID deviceID,
                         const AudioServerPlugInClientInfo *) {
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }
    if (deviceID != kObjectIDDevice) {
        return kAudioHardwareBadObjectError;
    }
    return noErr;
}

OSStatus RemoveDeviceClient(AudioServerPlugInDriverRef driver, AudioObjectID deviceID,
                            const AudioServerPlugInClientInfo *) {
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }
    if (deviceID != kObjectIDDevice) {
        return kAudioHardwareBadObjectError;
    }
    return noErr;
}

// No sample-rate or stream-format reconfiguration is required for a fixed
// 48 kHz stereo endpoint. The HAL owns selection of its client mix quantum.
OSStatus PerformDeviceConfigurationChange(AudioServerPlugInDriverRef driver, AudioObjectID deviceID,
                                          UInt64 action, void *) {
    if (driver != gDriverRef || deviceID != kObjectIDDevice)
        return kAudioHardwareBadObjectError;
    return action == 0 ? OSStatus(noErr) : kAudioHardwareIllegalOperationError;
}

OSStatus AbortDeviceConfigurationChange(AudioServerPlugInDriverRef driver, AudioObjectID deviceID, UInt64,
                                        void *) {
    return driver == gDriverRef && deviceID == kObjectIDDevice ? OSStatus(noErr) : kAudioHardwareBadObjectError;
}

Boolean HasProperty(AudioServerPlugInDriverRef driver, AudioObjectID objectID, pid_t,
                    const AudioObjectPropertyAddress *address) {
    if (driver != gDriverRef) {
        return false;
    }
    if (address == nullptr) {
        return false;
    }
    if (objectID == kObjectIDPlugIn) {
        return HasPlugInProperty(address->mSelector);
    }
    if (objectID == kObjectIDBox) {
        return HasBoxProperty(address->mSelector);
    }
    if (objectID == kObjectIDDevice) {
        return HasDeviceProperty(address->mSelector, address->mScope);
    }
    if (IsStreamObject(objectID)) {
        return HasStreamProperty(address->mSelector);
    }
    if (IsControlObject(objectID)) {
        return HasControlProperty(objectID, address->mSelector);
    }
    return false;
}

OSStatus IsPropertySettable(AudioServerPlugInDriverRef driver, AudioObjectID objectID, pid_t,
                            const AudioObjectPropertyAddress *address, Boolean *isSettable) {
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }
    if (address == nullptr || isSettable == nullptr || !HasProperty(driver, objectID, 0, address)) {
        LogUnknownProperty("IsPropertySettable", objectID, address);
        return kAudioHardwareUnknownPropertyError;
    }

    *isSettable = false;
    if (objectID == kObjectIDBox) {
        *isSettable = address->mSelector == kAudioBoxPropertyAcquired;
    } else if (objectID == kObjectIDDevice) {
        switch (address->mSelector) {
        case kAudioDevicePropertyNominalSampleRate:
        case kAudioDevicePropertyBufferFrameSize:
            *isSettable = true;
            break;
        default:
            break;
        }
    } else if (objectID == kObjectIDStreamOutput) {
        switch (address->mSelector) {
        case kAudioStreamPropertyIsActive:
        case kAudioStreamPropertyVirtualFormat:
        case kAudioStreamPropertyPhysicalFormat:
            *isSettable = true;
            break;
        default:
            break;
        }
    } else if (IsVolume(objectID)) {
        *isSettable = address->mSelector == kAudioLevelControlPropertyScalarValue ||
                      address->mSelector == kAudioLevelControlPropertyDecibelValue;
    } else if (objectID == kObjectIDMute) {
        *isSettable = address->mSelector == kAudioBooleanControlPropertyValue;
    }
    return noErr;
}

OSStatus GetPropertyDataSize(AudioServerPlugInDriverRef driver, AudioObjectID objectID, pid_t clientPID,
                             const AudioObjectPropertyAddress *address, UInt32, const void *,
                             UInt32 *outDataSize) {
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }
    if (address == nullptr || outDataSize == nullptr || !HasProperty(driver, objectID, clientPID, address)) {
        LogUnknownProperty("GetPropertyDataSize", objectID, address);
        return kAudioHardwareUnknownPropertyError;
    }

    switch (address->mSelector) {
    case kAudioObjectPropertyOwnedObjects:
        if (objectID == kObjectIDPlugIn) {
            *outDataSize = (gDevicePublished.load(std::memory_order_acquire) ? 2 : 1) * sizeof(AudioObjectID);
        } else if (objectID == kObjectIDDevice) {
            *outDataSize = sizeof(kDeviceObjects);
        } else {
            *outDataSize = 0;
        }
        return noErr;
    case kAudioPlugInPropertyDeviceList:
    case kAudioBoxPropertyDeviceList:
        *outDataSize = gDevicePublished.load(std::memory_order_acquire) ? sizeof(AudioObjectID) : 0;
        return noErr;
    case kAudioPlugInPropertyBoxList:
        *outDataSize = sizeof(AudioObjectID);
        return noErr;
    case kAudioDevicePropertyPreferredChannelsForStereo:
        *outDataSize = 2 * sizeof(UInt32);
        return noErr;
    case kAudioDevicePropertyRelatedDevices:
        *outDataSize = sizeof(AudioObjectID);
        return noErr;
    case kAudioDevicePropertyStreams:
        *outDataSize = address->mScope == kAudioObjectPropertyScopeInput ? 0 : sizeof(AudioObjectID);
        return noErr;
    case kAudioObjectPropertyControlList:
        *outDataSize = objectID == kObjectIDDevice ? sizeof(kControls) : 0;
        return noErr;
    case kAudioObjectPropertyCustomPropertyInfoList:
        *outDataSize = sizeof(AudioServerPlugInCustomPropertyInfo);
        return noErr;
    case kAudioObjectPropertyName:
    case kAudioObjectPropertyManufacturer:
    case kAudioObjectPropertyElementName:
    case kAudioPlugInPropertyBundleID:
    case kAudioBoxPropertyBoxUID:
    case kAudioDevicePropertyDeviceUID:
    case kAudioDevicePropertyModelUID:
    case kPropertyStatus:
        *outDataSize = sizeof(CFStringRef);
        return noErr;
    case kAudioStreamPropertyVirtualFormat:
    case kAudioStreamPropertyPhysicalFormat:
        *outDataSize = sizeof(AudioStreamBasicDescription);
        return noErr;
    case kAudioStreamPropertyAvailableVirtualFormats:
    case kAudioStreamPropertyAvailablePhysicalFormats:
        *outDataSize = sizeof(AudioStreamRangedDescription);
        return noErr;
    case kAudioDevicePropertyAvailableNominalSampleRates:
    case kAudioDevicePropertyBufferFrameSizeRange:
    case kAudioLevelControlPropertyDecibelRange:
        *outDataSize = sizeof(AudioValueRange);
        return noErr;
    case kAudioDevicePropertyStreamConfiguration:
        *outDataSize = offsetof(AudioBufferList, mBuffers) + sizeof(AudioBuffer);
        return noErr;
    case kAudioDevicePropertyPreferredChannelLayout:
        *outDataSize = offsetof(AudioChannelLayout, mChannelDescriptions) +
                       (kChannels * sizeof(AudioChannelDescription));
        return noErr;
    case kAudioDevicePropertyNominalSampleRate:
    case kAudioDevicePropertyActualSampleRate:
        *outDataSize = sizeof(Float64);
        return noErr;
    case kAudioDevicePropertyIOCycleUsage:
        *outDataSize = sizeof(Float32);
        return noErr;
    case kAudioDevicePropertyHogMode:
        *outDataSize = sizeof(pid_t);
        return noErr;
    default:
        *outDataSize = sizeof(UInt32);
        return noErr;
    }
}

OSStatus GetPropertyData(AudioServerPlugInDriverRef driver, AudioObjectID objectID, pid_t clientPID,
                         const AudioObjectPropertyAddress *address, UInt32 qualifierDataSize,
                         const void *qualifierData, UInt32 inDataSize, UInt32 *outDataSize, void *outData) {
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }
    if (address == nullptr || outDataSize == nullptr || outData == nullptr ||
        !HasProperty(driver, objectID, clientPID, address)) {
        LogUnknownProperty("GetPropertyData", objectID, address);
        return kAudioHardwareUnknownPropertyError;
    }

    switch (address->mSelector) {
    case kAudioObjectPropertyBaseClass:
        if (inDataSize < sizeof(AudioClassID)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<AudioClassID *>(outData) = BaseClassIDForObject(objectID);
        *outDataSize = sizeof(AudioClassID);
        return noErr;
    case kAudioObjectPropertyClass:
        if (inDataSize < sizeof(AudioClassID)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<AudioClassID *>(outData) = ClassIDForObject(objectID);
        *outDataSize = sizeof(AudioClassID);
        return noErr;
    case kAudioObjectPropertyOwner:
        if (inDataSize < sizeof(AudioObjectID)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<AudioObjectID *>(outData) = objectID == kObjectIDPlugIn   ? kAudioObjectUnknown
                                                 : objectID == kObjectIDBox    ? kObjectIDPlugIn
                                                 : objectID == kObjectIDDevice ? kObjectIDPlugIn
                                                                               : kObjectIDDevice;
        *outDataSize = sizeof(AudioObjectID);
        return noErr;
    case kAudioObjectPropertyManufacturer:
        if (inDataSize < sizeof(CFStringRef)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<CFStringRef *>(outData) = CFSTR("Display Volume Lab");
        *outDataSize = sizeof(CFStringRef);
        return noErr;
    case kAudioObjectPropertyName:
    case kAudioObjectPropertyElementName:
        if (inDataSize < sizeof(CFStringRef)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<CFStringRef *>(outData) = objectID == kObjectIDBox ? CFSTR("Display Volume Lab Box")
                                               : objectID == kObjectIDStreamOutput
                                                   ? CFSTR("Display Volume Lab Output Stream")
                                               : objectID == kObjectIDVolumeMain  ? CFSTR("Main Volume")
                                               : objectID == kObjectIDVolumeLeft  ? CFSTR("Left Volume")
                                               : objectID == kObjectIDVolumeRight ? CFSTR("Right Volume")
                                               : objectID == kObjectIDMute        ? CFSTR("Mute")
                                                                           : CFSTR("Display Volume Lab");
        *outDataSize = sizeof(CFStringRef);
        return noErr;
    case kAudioObjectPropertyOwnedObjects: {
        if (objectID == kObjectIDPlugIn) {
            const AudioObjectID ids[] = {kObjectIDBox, kObjectIDDevice};
            *outDataSize = WriteObjectIDs(outData, inDataSize, ids,
                                          gDevicePublished.load(std::memory_order_acquire) ? 2 : 1);
        } else if (objectID == kObjectIDDevice) {
            *outDataSize = WriteObjectIDs(outData, inDataSize, kDeviceObjects, std::size(kDeviceObjects));
        } else {
            *outDataSize = 0;
        }
        return noErr;
    }
    case kAudioPlugInPropertyBundleID:
        if (inDataSize < sizeof(CFStringRef)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<CFStringRef *>(outData) = CFSTR("local.displayvolumelab.Audio.AudioServerPlugIn");
        *outDataSize = sizeof(CFStringRef);
        return noErr;
    case kAudioPlugInPropertyDeviceList: {
        const AudioObjectID ids[] = {kObjectIDDevice};
        *outDataSize = WriteObjectIDs(outData, inDataSize, ids,
                                      gDevicePublished.load(std::memory_order_acquire) ? 1 : 0);
        return noErr;
    }
    case kAudioPlugInPropertyTranslateUIDToDevice: {
        if (inDataSize < sizeof(AudioObjectID)) {
            return kAudioHardwareBadPropertySizeError;
        }
        AudioObjectID deviceID = kAudioObjectUnknown;
        if (qualifierDataSize == sizeof(CFStringRef) && qualifierData != nullptr) {
            auto uid = *static_cast<CFStringRef const *>(qualifierData);
            if (gDevicePublished.load(std::memory_order_acquire) && uid != nullptr &&
                CFStringCompare(uid, CFSTR("local.displayvolumelab.Audio.Device"), 0) == kCFCompareEqualTo) {
                deviceID = kObjectIDDevice;
            }
        }
        *static_cast<AudioObjectID *>(outData) = deviceID;
        *outDataSize = sizeof(AudioObjectID);
        return noErr;
    }
    case kAudioPlugInPropertyBoxList: {
        const AudioObjectID ids[] = {kObjectIDBox};
        *outDataSize = WriteObjectIDs(outData, inDataSize, ids, 1);
        return noErr;
    }
    case kAudioPlugInPropertyTranslateUIDToBox:
        if (inDataSize < sizeof(AudioObjectID)) {
            return kAudioHardwareBadPropertySizeError;
        }
        {
            AudioObjectID boxID = kAudioObjectUnknown;
            if (qualifierDataSize == sizeof(CFStringRef) && qualifierData != nullptr) {
                auto uid = *static_cast<CFStringRef const *>(qualifierData);
                if (uid != nullptr &&
                    CFStringCompare(uid, CFSTR("local.displayvolumelab.Audio.Box"), 0) == kCFCompareEqualTo) {
                    boxID = kObjectIDBox;
                }
            }
            *static_cast<AudioObjectID *>(outData) = boxID;
        }
        *outDataSize = sizeof(AudioObjectID);
        return noErr;
    case kAudioBoxPropertyBoxUID:
        if (inDataSize < sizeof(CFStringRef)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<CFStringRef *>(outData) = CFSTR("local.displayvolumelab.Audio.Box");
        *outDataSize = sizeof(CFStringRef);
        return noErr;
    case kAudioBoxPropertyDeviceList: {
        const AudioObjectID ids[] = {kObjectIDDevice};
        *outDataSize = WriteObjectIDs(outData, inDataSize, ids,
                                      gDevicePublished.load(std::memory_order_acquire) ? 1 : 0);
        return noErr;
    }
    case kAudioDevicePropertyTransportType:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = kAudioDeviceTransportTypeVirtual;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioDevicePropertyPlugIn:
        if (inDataSize < sizeof(AudioObjectID)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<AudioObjectID *>(outData) = kObjectIDPlugIn;
        *outDataSize = sizeof(AudioObjectID);
        return noErr;
    case kAudioBoxPropertyHasAudio:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = 1;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioBoxPropertyHasVideo:
    case kAudioBoxPropertyHasMIDI:
    case kAudioBoxPropertyIsProtected:
    case kAudioBoxPropertyAcquisitionFailed:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = 0;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioBoxPropertyAcquired:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = gBoxAcquired.load(std::memory_order_acquire) ? 1 : 0;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioDevicePropertyDeviceUID:
        if (inDataSize < sizeof(CFStringRef)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<CFStringRef *>(outData) = CFSTR("local.displayvolumelab.Audio.Device");
        *outDataSize = sizeof(CFStringRef);
        return noErr;
    case kAudioDevicePropertyModelUID:
        if (inDataSize < sizeof(CFStringRef)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<CFStringRef *>(outData) = CFSTR("local.displayvolumelab.Audio.Model");
        *outDataSize = sizeof(CFStringRef);
        return noErr;
    case kAudioDevicePropertyRelatedDevices: {
        const AudioObjectID ids[] = {kObjectIDDevice};
        *outDataSize = WriteObjectIDs(outData, inDataSize, ids, 1);
        return noErr;
    }
    case kAudioDevicePropertyLatency:
    case kAudioDevicePropertySafetyOffset:
    case kAudioDevicePropertyIsHidden:
    case kAudioDevicePropertyUsesVariableBufferFrameSizes:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = 0;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioDevicePropertyClockDomain:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = 0;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioDevicePropertyClockAlgorithm:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = kAudioDeviceClockAlgorithmRaw;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioDevicePropertyClockIsStable:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = 1;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioDevicePropertyDeviceIsAlive:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = gDevicePublished.load(std::memory_order_acquire) ? 1 : 0;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioDevicePropertyDeviceCanBeDefaultDevice:
    case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = 1;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioStreamPropertyIsActive:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = gStreamOutputActive.load(std::memory_order_acquire) ? 1 : 0;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioDevicePropertyDeviceIsRunning:
    case kAudioDevicePropertyDeviceIsRunningSomewhere:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = gRunningClients.load(std::memory_order_acquire) > 0 ? 1 : 0;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioDevicePropertyNominalSampleRate:
    case kAudioDevicePropertyActualSampleRate:
        if (inDataSize < sizeof(Float64)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<Float64 *>(outData) = kDefaultSampleRate;
        *outDataSize = sizeof(Float64);
        return noErr;
    case kAudioDevicePropertyHogMode:
        if (inDataSize < sizeof(pid_t)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<pid_t *>(outData) = -1;
        *outDataSize = sizeof(pid_t);
        return noErr;
    case kAudioDevicePropertyIOCycleUsage:
        if (inDataSize < sizeof(Float32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<Float32 *>(outData) = 0.0f;
        *outDataSize = sizeof(Float32);
        return noErr;
    case kAudioDevicePropertyAvailableNominalSampleRates:
        if (inDataSize < sizeof(AudioValueRange)) {
            return kAudioHardwareBadPropertySizeError;
        }
        static_cast<AudioValueRange *>(outData)->mMinimum = kDefaultSampleRate;
        static_cast<AudioValueRange *>(outData)->mMaximum = kDefaultSampleRate;
        *outDataSize = sizeof(AudioValueRange);
        return noErr;
    case kAudioDevicePropertyZeroTimeStampPeriod:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = kZeroTimestampPeriodFrames;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioDevicePropertyStreams: {
        const AudioObjectID ids[] = {kObjectIDStreamOutput};
        *outDataSize = WriteObjectIDs(outData, inDataSize, ids,
                                      address->mScope == kAudioObjectPropertyScopeInput ? 0 : 1);
        return noErr;
    }
    case kAudioObjectPropertyControlList: {
        *outDataSize = WriteObjectIDs(outData, inDataSize, kControls,
                                      objectID == kObjectIDDevice ? std::size(kControls) : 0);
        return noErr;
    }
    case kAudioDevicePropertyStreamConfiguration:
        if (inDataSize < offsetof(AudioBufferList, mBuffers) + sizeof(AudioBuffer)) {
            return kAudioHardwareBadPropertySizeError;
        }
        {
            AudioBufferList *list = static_cast<AudioBufferList *>(outData);
            list->mNumberBuffers = address->mScope == kAudioDevicePropertyScopeInput ? 0 : 1;
            if (list->mNumberBuffers == 1) {
                list->mBuffers[0].mNumberChannels = kChannels;
                list->mBuffers[0].mDataByteSize = 0;
                list->mBuffers[0].mData = nullptr;
            }
        }
        *outDataSize = offsetof(AudioBufferList, mBuffers) + sizeof(AudioBuffer);
        return noErr;
    case kAudioDevicePropertyBufferFrameSize:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = gPreferredBufferFrames.load(std::memory_order_acquire);
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioDevicePropertyBufferFrameSizeRange:
        if (inDataSize < sizeof(AudioValueRange)) {
            return kAudioHardwareBadPropertySizeError;
        }
        static_cast<AudioValueRange *>(outData)->mMinimum = kSmallestBufferFrames;
        static_cast<AudioValueRange *>(outData)->mMaximum = kLargestBufferFrames;
        *outDataSize = sizeof(AudioValueRange);
        return noErr;
    case kAudioDevicePropertyPreferredChannelsForStereo:
        if (inDataSize < 2 * sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        static_cast<UInt32 *>(outData)[0] = 1;
        static_cast<UInt32 *>(outData)[1] = 2;
        *outDataSize = 2 * sizeof(UInt32);
        return noErr;
    case kAudioDevicePropertyPreferredChannelLayout:
        if (inDataSize < offsetof(AudioChannelLayout, mChannelDescriptions) +
                             kChannels * sizeof(AudioChannelDescription)) {
            return kAudioHardwareBadPropertySizeError;
        }
        {
            AudioChannelLayout *layout = static_cast<AudioChannelLayout *>(outData);
            std::memset(layout, 0,
                        offsetof(AudioChannelLayout, mChannelDescriptions) +
                            kChannels * sizeof(AudioChannelDescription));
            layout->mChannelLayoutTag = kAudioChannelLayoutTag_UseChannelDescriptions;
            layout->mChannelBitmap = 0;
            layout->mNumberChannelDescriptions = kChannels;
            layout->mChannelDescriptions[0].mChannelLabel = kAudioChannelLabel_Left;
            layout->mChannelDescriptions[1].mChannelLabel = kAudioChannelLabel_Right;
            layout->mChannelDescriptions[0].mChannelFlags = 0;
            layout->mChannelDescriptions[1].mChannelFlags = 0;
        }
        *outDataSize =
            offsetof(AudioChannelLayout, mChannelDescriptions) + kChannels * sizeof(AudioChannelDescription);
        return noErr;
    case kAudioObjectPropertyCustomPropertyInfoList:
        if (inDataSize < sizeof(AudioServerPlugInCustomPropertyInfo)) {
            return kAudioHardwareBadPropertySizeError;
        }
        {
            auto *info = static_cast<AudioServerPlugInCustomPropertyInfo *>(outData);
            info[0] = {kPropertyStatus, kAudioServerPlugInCustomPropertyDataTypeCFString,
                       kAudioServerPlugInCustomPropertyDataTypeNone};
        }
        *outDataSize = sizeof(AudioServerPlugInCustomPropertyInfo);
        return noErr;
    case kAudioStreamPropertyDirection:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = 0;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioStreamPropertyTerminalType:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = kAudioStreamTerminalTypeSpeaker;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioStreamPropertyStartingChannel:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = 1;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kAudioStreamPropertyVirtualFormat:
    case kAudioStreamPropertyPhysicalFormat:
        if (inDataSize < sizeof(AudioStreamBasicDescription)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<AudioStreamBasicDescription *>(outData) = StreamFormatForSampleRate(kDefaultSampleRate);
        *outDataSize = sizeof(AudioStreamBasicDescription);
        return noErr;
    case kAudioStreamPropertyAvailableVirtualFormats:
    case kAudioStreamPropertyAvailablePhysicalFormats:
        if (inDataSize < sizeof(AudioStreamRangedDescription)) {
            return kAudioHardwareBadPropertySizeError;
        }
        static_cast<AudioStreamRangedDescription *>(outData)->mFormat =
            StreamFormatForSampleRate(kDefaultSampleRate);
        static_cast<AudioStreamRangedDescription *>(outData)->mSampleRateRange.mMinimum = kDefaultSampleRate;
        static_cast<AudioStreamRangedDescription *>(outData)->mSampleRateRange.mMaximum = kDefaultSampleRate;
        *outDataSize = sizeof(AudioStreamRangedDescription);
        return noErr;
    case kAudioControlPropertyScope:
        if (inDataSize < sizeof(AudioObjectPropertyScope)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<AudioObjectPropertyScope *>(outData) = kAudioObjectPropertyScopeOutput;
        *outDataSize = sizeof(AudioObjectPropertyScope);
        return noErr;
    case kAudioControlPropertyElement:
        if (inDataSize < sizeof(AudioObjectPropertyElement)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<AudioObjectPropertyElement *>(outData) = objectID == kObjectIDVolumeLeft ? 1
                                                              : objectID == kObjectIDVolumeRight
                                                                  ? 2
                                                                  : kAudioObjectPropertyElementMain;
        *outDataSize = sizeof(AudioObjectPropertyElement);
        return noErr;
    case kAudioLevelControlPropertyScalarValue:
        if (inDataSize < sizeof(Float32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<Float32 *>(outData) = Volume(objectID);
        *outDataSize = sizeof(Float32);
        return noErr;
    case kAudioLevelControlPropertyDecibelValue:
    case kAudioLevelControlPropertyConvertScalarToDecibels:
        if (inDataSize < sizeof(Float32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        {
            Float32 value = address->mSelector == kAudioLevelControlPropertyDecibelValue
                                ? Volume(objectID)
                                : *static_cast<Float32 *>(outData);
            *static_cast<Float32 *>(outData) = ScalarToDB(value);
        }
        *outDataSize = sizeof(Float32);
        return noErr;
    case kAudioLevelControlPropertyDecibelRange:
        if (inDataSize < sizeof(AudioValueRange)) {
            return kAudioHardwareBadPropertySizeError;
        }
        static_cast<AudioValueRange *>(outData)->mMinimum = kMinDB;
        static_cast<AudioValueRange *>(outData)->mMaximum = kMaxDB;
        *outDataSize = sizeof(AudioValueRange);
        return noErr;
    case kAudioLevelControlPropertyConvertDecibelsToScalar:
        if (inDataSize < sizeof(Float32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<Float32 *>(outData) = DBToScalar(*static_cast<Float32 *>(outData));
        *outDataSize = sizeof(Float32);
        return noErr;
    case kAudioBooleanControlPropertyValue:
        if (inDataSize < sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<UInt32 *>(outData) = gMute.load(std::memory_order_acquire) ? 1 : 0;
        *outDataSize = sizeof(UInt32);
        return noErr;
    case kPropertyStatus:
        if (inDataSize < sizeof(CFStringRef)) {
            return kAudioHardwareBadPropertySizeError;
        }
        *static_cast<CFStringRef *>(outData) = bridge::copyStatus();
        *outDataSize = sizeof(CFStringRef);
        return noErr;
    default:
        return kAudioHardwareUnknownPropertyError;
    }
}

OSStatus SetPropertyData(AudioServerPlugInDriverRef driver, AudioObjectID objectID, pid_t,
                         const AudioObjectPropertyAddress *address, UInt32, const void *, UInt32 inDataSize,
                         const void *inData) {
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }
    if (address == nullptr || !HasProperty(driver, objectID, 0, address)) {
        LogUnknownProperty("SetPropertyData", objectID, address);
        return kAudioHardwareUnknownPropertyError;
    }
    if (!inData) {
        return kAudioHardwareBadPropertySizeError;
    }

    if (objectID == kObjectIDDevice) {
        switch (address->mSelector) {
        case kAudioDevicePropertyNominalSampleRate: {
            if (inDataSize != sizeof(Float64)) {
                return kAudioHardwareBadPropertySizeError;
            }
            Float64 requestedSampleRate = *static_cast<const Float64 *>(inData);
            if (!IsSupportedSampleRate(requestedSampleRate)) {
                return kAudioHardwareIllegalOperationError;
            }

            return noErr;
        }
        case kAudioDevicePropertyBufferFrameSize: {
            if (inDataSize != sizeof(UInt32)) {
                return kAudioHardwareBadPropertySizeError;
            }
            const auto frames = *static_cast<const UInt32 *>(inData);
            if (frames < kSmallestBufferFrames || frames > kLargestBufferFrames)
                return kAudioHardwareIllegalOperationError;
            if (gPreferredBufferFrames.exchange(frames) != frames)
                Notify(kObjectIDDevice, kAudioDevicePropertyBufferFrameSize);
            return noErr;
        }
        default:
            return kAudioHardwareUnknownPropertyError;
        }
    }

    if (objectID == kObjectIDStreamOutput) {
        switch (address->mSelector) {
        case kAudioStreamPropertyIsActive:
            if (inDataSize != sizeof(UInt32)) {
                return kAudioHardwareBadPropertySizeError;
            }
            {
                bool isActive = *static_cast<const UInt32 *>(inData) != 0;
                bool didChange =
                    gStreamOutputActive.exchange(isActive, std::memory_order_acq_rel) != isActive;
                if (didChange) {
                    Notify(kObjectIDStreamOutput, kAudioStreamPropertyIsActive);
                }
            }
            return noErr;
        case kAudioStreamPropertyVirtualFormat:
        case kAudioStreamPropertyPhysicalFormat: {
            if (inDataSize != sizeof(AudioStreamBasicDescription)) {
                return kAudioHardwareBadPropertySizeError;
            }
            const auto &requestedFormat = *static_cast<const AudioStreamBasicDescription *>(inData);
            if (!HasSupportedStreamShape(requestedFormat)) {
                return kAudioDeviceUnsupportedFormatError;
            }
            if (!IsSupportedSampleRate(requestedFormat.mSampleRate)) {
                return kAudioHardwareIllegalOperationError;
            }

            return noErr;
        }
        default:
            return kAudioHardwareUnknownPropertyError;
        }
    }

    if (objectID == kObjectIDBox && address->mSelector == kAudioBoxPropertyAcquired) {
        if (inDataSize != sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        bool acquired = *static_cast<const UInt32 *>(inData) != 0;
        if (acquired && !bridge::available())
            bridge::request();
        if (gBoxAcquired.exchange(acquired, std::memory_order_acq_rel) == acquired) {
            return noErr;
        }
        dispatch_async(gPublicationQueue, ^{
          UpdateDevicePublication();
        });
        Notify(kObjectIDBox, kAudioBoxPropertyAcquired);
        Notify(kObjectIDBox, kPropertyStatus);
        return noErr;
    }

    if (IsVolume(objectID)) {
        if (inDataSize != sizeof(Float32))
            return kAudioHardwareBadPropertySizeError;
        if (!std::isfinite(*static_cast<const Float32 *>(inData)))
            return kAudioHardwareIllegalOperationError;
        const Float32 value = *static_cast<const Float32 *>(inData);
        if (address->mSelector == kAudioLevelControlPropertyScalarValue)
            SetLevel(objectID, std::clamp(value, 0.f, 1.f));
        else if (address->mSelector == kAudioLevelControlPropertyDecibelValue)
            SetLevel(objectID, DBToScalar(value));
        else
            return kAudioHardwareUnknownPropertyError;
        return noErr;
    }

    if (objectID == kObjectIDMute && address->mSelector == kAudioBooleanControlPropertyValue) {
        if (inDataSize != sizeof(UInt32)) {
            return kAudioHardwareBadPropertySizeError;
        }
        {
            std::lock_guard<std::mutex> lock(gStateMutex);
            const bool muted = *static_cast<const UInt32 *>(inData) != 0;
            if (gMute.load(std::memory_order_relaxed) == muted)
                return noErr;
            gMute.store(muted, std::memory_order_release);
            SyncGainLocked();
        }
        bridge::gainChanged();
        Notify(kObjectIDMute, kAudioBooleanControlPropertyValue);
        return noErr;
    }

    return kAudioHardwareUnknownPropertyError;
}

OSStatus StartIO(AudioServerPlugInDriverRef driver, AudioObjectID deviceID, UInt32) {
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }
    if (deviceID != kObjectIDDevice) {
        return kAudioHardwareBadDeviceError;
    }
    {
        std::lock_guard<std::mutex> lock(gStateMutex);
        if (!gDevicePublished.load() || !gTargetAvailable.load() || !bridge::available()) {
            return kAudioHardwareBadDeviceError;
        }
        const UInt32 runningClients = gRunningClients.load();
        if (runningClients == std::numeric_limits<UInt32>::max())
            return kAudioHardwareIllegalOperationError;
        gRunningClients.store(runningClients + 1);
        bridge::clients(runningClients+1);
        if (runningClients)
            return noErr;
        ReanchorTimelineLocked();
        SyncGainLocked();
        bridge::running(true);
    }
    Notify(kObjectIDDevice, kAudioDevicePropertyDeviceIsRunning);
    return noErr;
}

OSStatus StopIO(AudioServerPlugInDriverRef driver, AudioObjectID deviceID, UInt32) {
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }
    if (deviceID != kObjectIDDevice) {
        return kAudioHardwareBadDeviceError;
    }

    {
        std::lock_guard<std::mutex> lock(gStateMutex);
        const UInt32 runningClients = gRunningClients.load();
        if (!runningClients)
            return kAudioHardwareIllegalOperationError;
        gRunningClients.store(runningClients - 1);
        bridge::clients(runningClients-1);
        if (runningClients > 1)
            return noErr;
        if (gDevicePublished.load())
            bridge::running(false);
    }
    Notify(kObjectIDDevice, kAudioDevicePropertyDeviceIsRunning);
    return noErr;
}

OSStatus GetZeroTimeStamp(AudioServerPlugInDriverRef driver, AudioObjectID deviceID, UInt32,
                          Float64 *sampleTime, UInt64 *hostTime, UInt64 *seed) {
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }
    if (deviceID != kObjectIDDevice) {
        return kAudioHardwareBadDeviceError;
    }
    const UInt64 anchor = gAnchorHostTime.load(std::memory_order_acquire);
    const UInt64 now = mach_absolute_time();
    if (!anchor || now < anchor)
        return kAudioHardwareIllegalOperationError;
    const double periods = std::floor(static_cast<double>(now - anchor) / gTicksPerPeriod);
    if (sampleTime)
        *sampleTime = periods * kZeroTimestampPeriodFrames;
    if (hostTime)
        *hostTime = anchor + static_cast<UInt64>(periods * gTicksPerPeriod);
    if (seed)
        *seed = anchor;
    return noErr;
}

OSStatus WillDoIOOperation(AudioServerPlugInDriverRef driver, AudioObjectID deviceID, UInt32,
                           UInt32 operationID, Boolean *willDo, Boolean *willDoInPlace) {
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }
    if (deviceID != kObjectIDDevice) {
        return kAudioHardwareBadDeviceError;
    }
    if (willDo != nullptr) {
        *willDo = operationID == kAudioServerPlugInIOOperationWriteMix;
    }
    if (willDoInPlace != nullptr) {
        *willDoInPlace = true;
    }
    return noErr;
}

OSStatus BeginIOOperation(AudioServerPlugInDriverRef driver, AudioObjectID deviceID, UInt32, UInt32, UInt32,
                          const AudioServerPlugInIOCycleInfo *) {
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }
    if (deviceID != kObjectIDDevice) {
        return kAudioHardwareBadDeviceError;
    }
    return noErr;
}

OSStatus DoIOOperation(AudioServerPlugInDriverRef driver, AudioObjectID deviceID, AudioObjectID streamID,
                       UInt32, UInt32 operationID, UInt32 frameCount,
                       const AudioServerPlugInIOCycleInfo *cycleInfo, void *ioMainBuffer, void *) {
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }
    if (deviceID != kObjectIDDevice || streamID != kObjectIDStreamOutput) {
        return kAudioHardwareBadObjectError;
    }
    if (operationID != kAudioServerPlugInIOOperationWriteMix) {
        return kAudioHardwareIllegalOperationError;
    }
    if (IsLateWriteMix(cycleInfo, frameCount)) {
        bridge::late();
        return kAudioHardwareUnspecifiedError;
    }
    if (frameCount && ioMainBuffer && gStreamOutputActive.load(std::memory_order_relaxed) &&
        gDevicePublished.load(std::memory_order_relaxed) && gRunningClients.load(std::memory_order_relaxed)) {
        bridge::push(static_cast<const Float32 *>(ioMainBuffer), frameCount);
    }
    return noErr;
}

OSStatus EndIOOperation(AudioServerPlugInDriverRef driver, AudioObjectID deviceID, UInt32, UInt32, UInt32,
                        const AudioServerPlugInIOCycleInfo *) {
    if (driver != gDriverRef) {
        return kAudioHardwareBadObjectError;
    }
    if (deviceID != kObjectIDDevice) {
        return kAudioHardwareBadDeviceError;
    }
    return noErr;
}

AudioServerPlugInDriverInterface gDriverInterface = {
    nullptr,
    QueryInterface,
    AddRef,
    Release,
    Initialize,
    CreateDevice,
    DestroyDevice,
    AddDeviceClient,
    RemoveDeviceClient,
    PerformDeviceConfigurationChange,
    AbortDeviceConfigurationChange,
    HasProperty,
    IsPropertySettable,
    GetPropertyDataSize,
    GetPropertyData,
    SetPropertyData,
    StartIO,
    StopIO,
    GetZeroTimeStamp,
    WillDoIOOperation,
    BeginIOOperation,
    DoIOOperation,
    EndIOOperation,
};
AudioServerPlugInDriverInterface *gDriverInterfacePointer = &gDriverInterface;
AudioServerPlugInDriverRef gDriverRef = &gDriverInterfacePointer;

} // namespace

extern "C" __attribute__((visibility("default"))) void *DisplayVolumeLab_Create(CFAllocatorRef,
                                                                                CFUUIDRef requestedTypeUUID) {
    if (!requestedTypeUUID || !CFEqual(requestedTypeUUID, kAudioServerPlugInTypeUUID)) {
        return nullptr;
    }
    CFUUIDRef factoryUUID = CreateFactoryUUID();
    CFPlugInAddInstanceForFactory(factoryUUID);
    CFRelease(factoryUUID);
    return gDriverRef;
}
