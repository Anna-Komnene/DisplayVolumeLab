// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Display Volume 0.9. Client HAL calls live in this unprivileged process.
// The control queue owns the device lifecycle, preferences and XPC connections.
#include "Receiver.h"
#include <notify.h>
#include "Recovery.h"
#include "Standby.h"
#include "ProfileStore.h"
#include "NativeVolume.h"
#include <dispatch/dispatch.h>
#include <sys/stat.h>
#include <signal.h>
#include <unistd.h>
#include <pwd.h>
#include <string>

namespace {
using namespace link04;
using receiver::shared;
setup::ProfileStore store{"/Library/Application Support/DisplayVolumeLab/State"};
using setup::Preference;
AudioDeviceID justSaved = 0;
Preference config;
setup::Profiles profiles;
size_t activeProfile = 0;
setup::Challenge session{};
UInt64 generationID = 0, retainProfile = 0;
bool withdrawing = false;
bool gainsPending = false, gainsDirty = false, writeError = false, awaitingProfile = false;
bool tuneFailed = false;
constexpr int restoreBufferError = -4004;
dispatch_queue_t control;
xpc_connection_t source = nullptr;
size_t mapped = 0;
AudioDeviceID target = 0;
AudioDeviceIOProcID proc = nullptr;
UInt64 stopAt = 0, retryAt = 0, dryAtStart = 0;
uid_t halUser = uid_t(-1);
bool fallback = false, busy = false;
ReserveRecovery recovery;
BufferRecovery<setup::maxProfiles> bufferRecovery;
dispatch_source_t watchdog;
UInt64 routeUntil = 0, parkToken = 0, scanSerial = 0, sleepSerial = 0;
bool manualPark = false, defaultRoute = false;
unsigned clockPeriod = 0;
Standby standby;
UInt64 checkRouteAt = 0, routeSerial = 0;
bool routeObserverReady = false;
bool ultra() {
    return activeProfile < profiles.entries.size() && profiles.entries[activeProfile].ultra;
}
UInt64 lastBusyCheck = 0;
unsigned consecutive = 0;
AudioDeviceID monitored = 0;
AudioStreamID stream = 0;
void scan();
void tick();
OSStatus change(AudioObjectID, UInt32, const AudioObjectPropertyAddress *, void *);
void arm(bool value, unsigned period = 100) {
    const unsigned requested = value ? period : 0;
    if (requested == clockPeriod)
        return;
    clockPeriod = requested;
    const uint64_t delay = requested * NSEC_PER_MSEC;
    dispatch_source_set_timer(
        watchdog, value ? dispatch_time(DISPATCH_TIME_NOW, delay) : DISPATCH_TIME_FOREVER,
        value ? delay : DISPATCH_TIME_FOREVER, 10 * NSEC_PER_MSEC);
}
UInt64 now() { return AudioGetCurrentHostTime(); }
UInt64 ms(UInt64 n) { return AudioConvertNanosToHostTime(n * 1000000ULL); }
void loadProfiles() {
    auto loaded = store.load();
    if (!loaded)
        return;
    profiles = std::move(*loaded);
    config = profiles.entries.empty() ? Preference{} : profiles.entries.front().binding;
}
bool save(const setup::Profiles &values, bool checkIdle = false) {
    return store.save(values, [checkIdle] { return !checkIdle || !shared || !shared->running; });
}
int playbackError() {
    const int code = target && shared ? shared->error.load() : 0;
    return code == restoreBufferError ? 0 : code;
}
// Errors and recoveries need not produce any HAL device-list change. Only
// notify on transitions, on the control queue, never from the audio callback.
void reportHealth() {
    static unsigned previous = 0;
    const unsigned current = (playbackError() ? 1u : 0u) | (writeError ? 2u : 0u);
    if (current != previous) {
        previous = current;
        notify_post("local.displayvolumelab.health");
    }
}
void flushGain() {
    if (gainsDirty) {
        writeError = !save(profiles);
        gainsDirty = writeError;
        reportHealth();
    }
}
void captureGain() {
    if (!target || !shared || !generationID || activeProfile >= profiles.entries.size())
        return;
    auto value = shared->gainSnapshot();
    if (!value || value->profile != generationID)
        return;
    auto &p = profiles.entries[activeProfile];
    if (p.left == value->left && p.right == value->right && p.leftRatio == value->leftRatio &&
        p.rightRatio == value->rightRatio && p.muted == value->muted)
        return;
    auto updated = p;
    updated.left = value->left;
    updated.right = value->right;
    updated.leftRatio = value->leftRatio;
    updated.rightRatio = value->rightRatio;
    updated.muted = value->muted;
    if (!updated.valid())
        return;
    p = updated;
    gainsDirty = true;
    // One pending write across a wheel burst. No file access on the HAL path.
    if (!gainsPending) {
        gainsPending = true;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 800 * NSEC_PER_MSEC), control, ^{
          gainsPending = false;
          flushGain();
        });
    }
}
void newGeneration(bool newRoute, UInt64 retain = 0) {
    retainProfile = retain;
    generationID = now();
    awaitingProfile = target != 0;
    if (newRoute && shared)
        shared->routeEpoch = generationID;
}
bool profileReady() {
    return shared && generationID && shared->profile.load(std::memory_order_acquire) == generationID;
}
UInt32 frames(AudioDeviceID id) {
    UInt32 n = 0;
    mi::read(id, kAudioDevicePropertyBufferFrameSize, n);
    return n;
}
AudioDeviceID virtualDevice() {
    auto a = AudioObjectPropertyAddress{kAudioHardwarePropertyTranslateUIDToDevice,
                                        kAudioObjectPropertyScopeGlobal, 0};
    CFStringRef uid = CFSTR("local.displayvolumelab.Audio.Device");
    UInt32 size = 4, id = 0;
    return AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, sizeof(uid), &uid, &size, &id) == noErr
               ? id
               : 0;
}
bool selectedOutput() {
    AudioDeviceID out = 0;
    return mi::read(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice, out) &&
           out && out == virtualDevice();
}
// Only an actual switch to our endpoint predicts use. Opening Settings,
// enumerating devices or adding a client alone must not start the HDMI clock.
OSStatus routeChanged(AudioObjectID, UInt32, const AudioObjectPropertyAddress *, void *) {
    dispatch_async(control, ^{
      if (!routeObserverReady || !target || !profileReady())
          return;
      const UInt64 serial = ++routeSerial, epoch = generationID;
      // Coalesce default changes while HAL publishes/removes endpoints.
      dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 80 * NSEC_PER_MSEC), control, ^{
        if (serial != routeSerial || epoch != generationID || !target || !profileReady())
            return;
        const bool selected = selectedOutput();
        if (selected && !defaultRoute && !proc)
            standby.routeSelected(now() / ms(1));
        defaultRoute = selected;
        checkRouteAt = now() + ms(2000);
        tick();
      });
    });
    return noErr;
}
bool suitable(AudioDeviceID id) {
    UInt32 alive = 0;
    Float64 rate = 0;
    return id && mi::supportedBuffer(id) && mi::read(id, kAudioDevicePropertyDeviceIsAlive, alive) && alive &&
           mi::read(id, kAudioDevicePropertyNominalSampleRate, rate) && std::abs(rate - 48000.) < 1. &&
           mi::supportsStereo(id) && mi::volumeSupport(id) == mi::VolumeSupport::fixed;
}
bool stillBound() {
    if (!target || !config.configured())
        return false;
    const auto current = mi::identify(target, true);
    return current.id == target && current.uid == config.uid && suitable(target);
}
bool setFrames(AudioDeviceID id, UInt32 n) {
    if (!id || !n)
        return false;
    if (frames(id) == n)
        return true;
    AudioObjectPropertyAddress a{kAudioDevicePropertyBufferFrameSize, kAudioObjectPropertyScopeGlobal, 0};
    Boolean can = false;
    if (AudioObjectIsPropertySettable(id, &a, &can) != noErr || !can)
        return false;
    if (AudioObjectSetPropertyData(id, &a, 0, nullptr, sizeof(n), &n) != noErr)
        return false;
    for (int i = 0; i < 20; i++) {
        if (frames(id) == n)
            return true;
        usleep(2500);
    }
    return frames(id) == n;
}
struct Lease {
    AudioDeviceID id = 0;
    UInt32 original = 0, held = 0;
    bool set(AudioDeviceID d, UInt32 n) {
        if (!d || !n)
            return false;
        auto current = frames(d);
        if (!current || (id && (d != id || current != held)))
            return false;
        if (!id) {
            id = d;
            original = current;
            held = current;
        }
        bool ok = setFrames(d, n);
        if (ok || frames(d) == n)
            held = n;
        return ok;
    }
    void restore() {
        if (id && held != original) {
            // A later change by another app owns the new value.
            for (int retry = 0; retry < 3 && frames(id) == held; retry++) {
                if (setFrames(id, original))
                    break;
                usleep(10000);
            }
            if (frames(id) == held && shared)
                shared->error = restoreBufferError;
        }
        *this = {};
    }
} hardware, virt;
// Clock-only sessions keep the mixer at the requested quantum without
// adding another audio callback. Monitor one independent output client
// per session. Keep no process names, input handles or audio recordings.
AudioObjectID witness = 0;
AudioDeviceID paceDevice = 0;
UInt64 lastPaceCheck = 0;
std::vector<UInt32> ids(AudioObjectID obj, UInt32 key, UInt32 scope = kAudioObjectPropertyScopeGlobal) {
    AudioObjectPropertyAddress a{key, scope, 0};
    UInt32 bytes = 0;
    if (AudioObjectGetPropertyDataSize(obj, &a, 0, nullptr, &bytes) != noErr || !bytes || bytes % 4 ||
        bytes > 65536)
        return {};
    const UInt32 cap = bytes;
    std::vector<UInt32> result(cap / 4);
    if (AudioObjectGetPropertyData(obj, &a, 0, nullptr, &bytes, result.data()) != noErr || bytes > cap ||
        bytes % 4)
        return {};
    result.resize(bytes / 4);
    return result;
}
bool playingOn(AudioObjectID process, AudioDeviceID v) {
    UInt32 playing = 0;
    pid_t pid = 0;
    if (!v || !process || !mi::read(process, kAudioProcessPropertyIsRunningOutput, playing) || !playing ||
        !mi::read(process, kAudioProcessPropertyPID, pid) || pid == getpid())
        return false;
    for (auto device : ids(process, kAudioProcessPropertyDevices, kAudioObjectPropertyScopeOutput))
        if (device == v)
            return true;
    return false;
}
OSStatus playerEvent(AudioObjectID obj, UInt32, const AudioObjectPropertyAddress *, void *) {
    dispatch_async(control, ^{
      if (obj == witness && paceDevice) {
          lastPaceCheck = 0;
          tick();
      }
    });
    return noErr;
}
void listen(AudioObjectID id, UInt32 key, bool add, AudioObjectPropertyListenerProc fn,
            UInt32 scope = kAudioObjectPropertyScopeGlobal) {
    if (!id)
        return;
    AudioObjectPropertyAddress a{key, scope, 0};
    if (add)
        AudioObjectAddPropertyListener(id, &a, fn, nullptr);
    else
        AudioObjectRemovePropertyListener(id, &a, fn, nullptr);
}
void observePlayer(AudioObjectID obj) {
    if (witness == obj)
        return;
    for (auto id : {witness, obj}) {
        listen(id, kAudioProcessPropertyIsRunningOutput, id == obj, playerEvent);
        listen(id, kAudioProcessPropertyDevices, id == obj, playerEvent, kAudioObjectPropertyScopeOutput);
    }
    witness = obj;
}
bool hasPlayer(AudioDeviceID v) {
    if (playingOn(witness, v))
        return true;
    for (auto obj : ids(kAudioObjectSystemObject, kAudioHardwarePropertyProcessObjectList)) {
        if (playingOn(obj, v)) {
            observePlayer(obj);
            return true;
        }
    }
    observePlayer(0);
    return false;
}
void leaveMixer() {
    observePlayer(0);
    if (paceDevice)
        AudioDeviceStop(paceDevice, nullptr);
    paceDevice = 0;
    if (shared)
        shared->paced = 0;
}
void manageMixer(bool starting = false) {
    if (!virt.id || !shared->applied || !shared->running) {
        leaveMixer();
        return;
    }
    auto t = now();
    if (paceDevice && t - lastPaceCheck < ms(1800))
        return;
    if (!paceDevice && !starting && shared->width && shared->width <= shared->applied)
        return;
    if (!paceDevice && !starting && t - lastPaceCheck < ms(90))
        return;
    lastPaceCheck = t;
    if (!hasPlayer(virt.id)) {
        leaveMixer();
        return;
    }
    if (paceDevice)
        return;
    if (AudioDeviceStart(virt.id, nullptr) == noErr) {
        paceDevice = virt.id;
        shared->paced = 1;
    } else
        observePlayer(0);
}
void observeDevice(AudioDeviceID id) {
    AudioStreamID current = 0;
    if (id)
        mi::read(id, kAudioDevicePropertyStreams, current, kAudioObjectPropertyScopeOutput);
    if (id == monitored && current == stream)
        return;
    listen(stream, kAudioStreamPropertyVirtualFormat, false, change);
    for (auto d : {monitored, id}) {
        if (d == monitored && monitored == id)
            continue;
        listen(d, kAudioDevicePropertyDeviceIsAlive, d == id, change);
        listen(d, kAudioDevicePropertyNominalSampleRate, d == id, change);
        listen(d, kAudioDevicePropertyBufferFrameSize, d == id, change);
        listen(d, kAudioObjectPropertyControlList, d == id, change);
        for (auto selector : std::array<UInt32, 4>{kAudioDevicePropertyStreams, kAudioDevicePropertyStreamConfiguration,
                              kAudioDevicePropertyPreferredChannelsForStereo, kAudioObjectPropertyControlList})
            listen(d, selector, d == id, change, kAudioObjectPropertyScopeOutput);
    }
    listen(current, kAudioStreamPropertyVirtualFormat, true, change);
    monitored = id;
    stream = current;
}
void announce() {
    if (!source || !shared)
        return;
    shared->id = target;
    shared->requested = config.mode;
    auto msg = xpc_dictionary_create_empty();
    xpc_dictionary_set_uint64(msg, "version", version);
    xpc_dictionary_set_bool(msg, "available", target != 0);
    if (target) {
        const auto &p = profiles.entries[activeProfile];
        xpc_dictionary_set_uint64(msg, "profile", generationID);
        if (retainProfile)
            xpc_dictionary_set_uint64(msg, "retainProfile", retainProfile);
        xpc_dictionary_set_uint64(msg, "cap", p.cap);
        xpc_dictionary_set_double(msg, "left", p.left);
        xpc_dictionary_set_double(msg, "right", p.right);
        xpc_dictionary_set_double(msg, "leftRatio", p.leftRatio);
        xpc_dictionary_set_double(msg, "rightRatio", p.rightRatio);
        xpc_dictionary_set_bool(msg, "muted", p.muted);
    }
    xpc_connection_send_message(source, msg);
    xpc_release(msg);
}
void halt(bool drained = false) {
    leaveMixer();
    if (proc) {
        const OSStatus stop = AudioDeviceStop(target, proc);
        const OSStatus destroy = AudioDeviceDestroyIOProcID(target, proc);
        // Never recycle a mapping while an old I/O callback might still run.
        if (stop && destroy && stop != kAudioHardwareBadDeviceError &&
            destroy != kAudioHardwareBadDeviceError)
            _Exit(71);
        proc = nullptr;
    }
    hardware.restore();
    virt.restore();
    if (shared) {
        shared->active = false;
        shared->applied = 0;
        shared->physical = frames(target);
        // An idle teardown can race the first write of a new session.
        // Only discard audio on a forced stop or physical route change.
        if (!drained)
            shared->advance(shared->write.load());
        receiver::reset();
    }
    arm(false);
    standby.close(drained);
    checkRouteAt = stopAt = lastPaceCheck = 0;
    retryAt = 0;
}
void releaseSource() {
    captureGain();
    flushGain();
    halt();
    if (shared) {
        munmap(shared, mapped);
        shared = nullptr;
        mapped = 0;
    }
    if (source) {
        xpc_release(source);
        source = nullptr;
    }
}
// An explicit park handshake suppresses crash reconnection only after the
// final device scan. If notifications are unavailable, stay event-driven.
void park(UInt64 token) {
    if (!source || !shared || target || monitored || !shared->hooks || parkToken)
        return;
    parkToken = token;
    auto msg = xpc_dictionary_create_empty();
    xpc_dictionary_set_uint64(msg, "version", version);
    xpc_dictionary_set_bool(msg, "park", true);
    xpc_dictionary_set_uint64(msg, "token", token);
    xpc_connection_send_message(source, msg);
    xpc_release(msg);
}
void noScreen() {
    auto serial = ++sleepSerial;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 1800 * NSEC_PER_MSEC), control, ^{
      if (serial != sleepSerial || target || monitored)
          return;
      auto token = now();
      scan();
      if (!target && !monitored)
          park(token);
    });
}
void shouldRoute() {
    if (!source || !shared || !setup::mayRoute(config, target, justSaved))
        return;
    routeUntil = now() + ms(10000);
    notify_post("local.displayvolumelab.route");
}
bool retired() {
    const auto id = virtualDevice();
    UInt32 alive = 1;
    return !shared || (!shared->running &&
                       (!id || (mi::read(id, kAudioDevicePropertyDeviceIsAlive, alive) && !alive)));
}
void rescanAfterWithdrawal(unsigned attempts) {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 200 * NSEC_PER_MSEC), control, ^{
      if (!withdrawing)
          return;
      if (!retired()) {
          if (attempts > 1)
              rescanAfterWithdrawal(attempts - 1);
          return; // Future device changes can retry without polling.
      }
      scan();
      tick();
    });
}
void scan() {
    if (manualPark)
        return;
    if (withdrawing && !retired())
        return;
    if (withdrawing && shared)
        shared->advance(shared->write.load());
    withdrawing = false;
    auto devices = mi::displayDevices(true);
    const auto choice = profiles.selectOutput(devices, target ? activeProfile : 0, suitable);
    const auto selected = choice.index;
    const auto chosen = profiles.entries.empty() ? Preference{} : profiles.entries[selected].binding;
    const auto found = choice.target;
    if (found != justSaved)
        justSaved = 0;
    observeDevice(choice.monitor);
    // A new physical output must never inherit the previous output's stream.
    // Withdraw the virtual endpoint before a different saved profile appears.
    if (target && (selected != activeProfile || found != target)) {
        captureGain();
        halt();
        target = 0;
        routeUntil = 0;
        newGeneration(true);
        announce();
        withdrawing = true;
        rescanAfterWithdrawal(10);
        return;
    }
    if (found != target || selected != activeProfile) {
        captureGain();
        halt();
        activeProfile = selected;
        config = chosen;
        target = found;
        if (shared && found)
            shared->error = 0;
        fallback = tuneFailed = false;
        routeUntil = parkToken = 0;
        newGeneration(true);
        announce();
        if (found)
            shouldRoute();
    }
    if (shared) {
        shared->physical = frames(target);
        UInt32 safety = 0;
        mi::read(target, kAudioDevicePropertySafetyOffset, safety, kAudioDevicePropertyScopeOutput);
        shared->safety = safety;
    }
    if (monitored)
        ++sleepSerial;
    else if (shared && shared->hooks && !parkToken)
        noScreen();
}
void tune(UInt32 n) {
    auto v = virtualDevice();
    if (!n || busy || !v || v == target)
        return;
    tuneFailed = false;
    bool a = virt.set(v, n);
    bool b = a && hardware.set(target, n);
    if (!a || !b) {
        leaveMixer();
        hardware.restore();
        virt.restore();
        shared->applied = 0;
        shared->physical = frames(target);
        tuneFailed = true;
        return;
    }
    shared->applied = n;
    shared->physical = frames(target);
    shared->changes++;
}
// Wait for sole ownership after a previous audio output's drain period.
// Incomplete process information is never proof of exclusivity.
bool exclusiveOutput(AudioDeviceID id) {
    bool own = false;
    for (auto p : ids(kAudioObjectSystemObject, kAudioHardwarePropertyProcessObjectList)) {
        UInt32 running = 0;
        if (!mi::read(p, kAudioProcessPropertyIsRunningOutput, running))
            return false;
        if (!running)
            continue;
        auto devs = ids(p, kAudioProcessPropertyDevices, kAudioObjectPropertyScopeOutput);
        if (devs.empty())
            return false;
        for (auto d : devs)
            if (d == id) {
                pid_t pid = 0;
                if (!mi::read(p, kAudioProcessPropertyPID, pid) || pid != getpid())
                    return false;
                own = true;
            }
    }
    return own;
}
void start() {
    if (!target || !profileReady() || proc)
        return;
    const auto began = now();
    // A dock can change the control set without changing the device ID.
    // Never tune or open the physical endpoint on a stale saved capability.
    if (!stillBound()) {
        scan();
        if (target && !proc) {
            retryAt = now() + ms(200);
            arm(true);
        }
        return;
    }
    UInt32 other = 1;
    busy = !mi::read(target, kAudioDevicePropertyDeviceIsRunningSomewhere, other) || other;
    lastBusyCheck = now();
    consecutive = 0;
    fallback = bufferRecovery.useFallback(config.uid, config.mode, lastBusyCheck / ms(1));
    receiver::reset();
    tuneFailed = false;
    shared->error = 0;
    dryAtStart = shared->dry.load();
    recovery = {};
    tune(fallback && config.mode == 128 ? 256 : config.mode);
    const auto tuned = now();
    shared->setupUS = UInt32(AudioConvertHostTimeToNanos(tuned - began) / 1000);
    shared->mixerUS = shared->startUS = shared->callbackUS = shared->initialFrames = 0;
    shared->firstOutputUS = -1;
    shared->startTime = 0;
    OSStatus err = AudioDeviceCreateIOProcID(target, receiver::render, nullptr, &proc);
    const auto created = now();
    shared->createUS = UInt32(AudioConvertHostTimeToNanos(created - tuned) / 1000);
    if (!err) {
        // Request the virtual mixer clock before opening HDMI. A device
        // start may itself run many callbacks before returning to us.
        manageMixer(true);
        const auto opening = now();
        receiver::lastCallback = opening;
        shared->startTime = opening;
        shared->mixerUS = UInt32(AudioConvertHostTimeToNanos(opening - created) / 1000);
        receiver::gStartupUntil.store(UINT64_MAX, std::memory_order_release);
        err = AudioDeviceStart(target, proc);
        const auto opened = now();
        receiver::gStartupUntil.store(opened + ms(24), std::memory_order_release);
        shared->startUS = UInt32(AudioConvertHostTimeToNanos(opened - opening) / 1000);
    }
    if (err) {
        halt();
        shared->error = err;
        retryAt = now() + ms(1500);
        arm(true);
        return;
    }
    shared->active = true;
    // A client may have joined during a prewarm or slow device start.
    if (!paceDevice)
        manageMixer(true);
}
void updatePlayback() {
    if (!shared)
        return;

    if (!target || !profileReady())
        return;
    // A callback can report a changed layout before HAL delivers a property
    // notification. Only the control queue may stop or reopen the endpoint.
    if (proc && receiver::invalidOutput.load(std::memory_order_acquire)) {
        halt();
        scan();
        if (target) {
            retryAt = now() + ms(1500);
            arm(true);
        }
        return;
    }
    auto t = now();
    const auto millis = t / ms(1);
    if (shared->running.load()) {
        const bool resume = !standby.playing && proc;
        standby.play(millis, shared->write.load(), shared->queued());
        if (resume)
            manageMixer(true);
        stopAt = 0;
        // Keep short recovery intervals during start, contention or a dry
        // callback. In steady state player changes already wake us via HAL.
        const bool steady = proc && paceDevice && !busy && !shared->protect && !shared->prime;
        arm(true, steady ? 250 : 100);
        if (!proc && t >= retryAt)
            start();
        if (proc && busy && config.mode && t > lastBusyCheck + ms(1000)) {
            lastBusyCheck = t;
            consecutive = exclusiveOutput(target) ? consecutive + 1 : 0;
            if (consecutive >= 2) {
                busy = false;
                tune(fallback && config.mode == 128 ? 256 : config.mode);
                manageMixer(true);
            }
        }
        if (proc)
            manageMixer();
        if (proc && now() > receiver::lastCallback.load() + ms(1500)) {
            halt();
            scan();
            retryAt = now() + ms(200);
            if (target)
                arm(true);
            return;
        }
        if (proc && config.mode == 128 && shared->dry.load() > dryAtStart &&
            shared->applied == 128 && !fallback) {
            // Keep the extra safety block enabled and step up once. Never
            // take over buffers which have since been changed by another client.
            fallback = true;
            if (exclusiveOutput(target)) {
                if (shared->lastDryQuantum == 128 && shared->lastDryWidth == 128)
                    bufferRecovery.underrun(config.uid, now() / ms(1));
                tune(256);
            } else {
                busy = true;
                consecutive = 0;
            }
        }
        if (proc && recovery.observe(shared->dry.load(), shared->rendered.load(), shared->protect.load(),
                                     !shared->prime.load(), shared->width.load(), shared->actual.load(),
                                     shared->applied.load())) {
            // Only withdraw a redundant reserve. Relay.h still enforces the
            // jitter margin and overlaps or removes digital zeros as needed.
            if (shared->dry.load() == recovery.underruns)
                shared->protect.store(false, std::memory_order_release);
        }
    } else {
        if (standby.playing || paceDevice || witness)
            leaveMixer();
        standby.stop(millis, shared->write.load(), proc ? shared->callbackUS.load() : 0);
        // Never resolve the default role while Core Audio bootstraps its
        // plug-in list. Normal playback and tail drainage need no role read.
        const bool wantStandby = standby.hold(millis, true, ultra());
        if (routeObserverReady && wantStandby && t >= checkRouteAt) {
            defaultRoute = selectedOutput();
            checkRouteAt = t + ms(2000);
        }
        const bool keep = routeObserverReady && wantStandby && defaultRoute;
        if (!proc && (shared->queued() || keep) && t >= retryAt)
            start();
        if (!proc) {
            arm(shared->queued() || (keep && retryAt), 500);
            return;
        }
        // A clock that stopped during sleep is not a warm endpoint.
        if (now() > receiver::lastCallback.load() + ms(1800)) {
            halt(true);
            scan();
            retryAt = now() + ms(1500);
            if (target)
                arm(true, 500);
            return;
        }
        if (shared->running.load()) {
            arm(true);
            return; // A wake can race the synchronous physical start.
        }
        if (keep) {
            stopAt = 0;
            // The XPC start signal resumes the fast watchdog immediately.
            // Use a coarse health check until close to the release deadline.
            arm(true, ultra() || standby.until > millis + 1100 ? 1000 : 100);
            return;
        }
        if (!stopAt)
            stopAt = now() + ms(1200);
        const bool empty = !shared->queued();
        if (empty || now() >= stopAt) {
            halt(empty);
            if (shared->running || shared->queued())
                arm(true);
        } else {
            arm(true);
        }
    }
}
void tick() {
    updatePlayback();
    reportHealth();
}
bool consoleUser(xpc_connection_t peer) {
    struct stat st{};
    return stat("/dev/console", &st) == 0 && st.st_uid >= 500 && xpc_connection_get_euid(peer) == st.st_uid;
}
// An orphan timer created on launch must not terminate a newly saved setup
// while its wake notification is in flight. All calls run on control.
void expireIfDetached() {
    static UInt64 generation = 0;
    const auto queued = ++generation;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 6 * NSEC_PER_SEC), control, ^{
      if (!source && queued == generation)
          _Exit(0);
    });
}
void settings(xpc_connection_t peer, xpc_object_t msg, bool apply, bool byKey) {
    auto reply = xpc_dictionary_create_reply(msg);
    if (!reply)
        return;
    captureGain();
    const char *error = nullptr;
    if (!consoleUser(peer))
        error = "仅允许当前登录用户更改输出设置。";
    else if (apply && !store.writable())
        error = "无法读取已保存的设置。原文件已保留，请重新检测。";
    else if (apply) {
        auto modeField = xpc_dictionary_get_value(msg, "mode");
        auto autoField = xpc_dictionary_get_value(msg, "autoSwitch");
        auto ultraField = xpc_dictionary_get_value(msg, "ultra");
        auto mode = xpc_dictionary_get_uint64(msg, "mode");
        auto devices = mi::displayDevices(true);
        const auto id = setup::resolve(devices, msg);
        // Re-read the resolved object immediately before persisting it.
        // An object number may have been reused during a hot-plug.
        const auto selected = mi::identify(id, true);
        size_t saltSize = 0;
        auto salt = xpc_dictionary_get_data(msg, "session", &saltSize);
        if (byKey && (!xpc_dictionary_get_value(msg, "policy") || !salt || saltSize != session.size() ||
                      std::memcmp(salt, session.data(), session.size())))
            error = "设备列表已过期，请刷新后重新选择。";
        else if (ultraField && (!byKey || xpc_get_type(ultraField) != XPC_TYPE_BOOL))
            error = "启动方式无效，请重新选择。";
        else if (!modeField || xpc_get_type(modeField) != XPC_TYPE_UINT64 || !setup::allowedMode(mode) ||
            (autoField && xpc_get_type(autoField) != XPC_TYPE_BOOL))
            error = "缓冲或自动切换设置无效，请重新选择。";
        else if (!id || !selected.id || setup::resolve({&selected, 1}, msg) != id || !suitable(id))
            error = "显示器连接或音频格式已变化，请刷新后重新选择。";
        else if (withdrawing || (target && shared && !profileReady()))
            error = "正在切换显示器，请稍后再试。";
        else if (shared && shared->running.load())
            error = "请暂停正在播放的音频，再保存设置。";
        else {
            captureGain();
            const auto *old = profiles.lookup(selected.uid);
            auto p = old ? *old : setup::Profile{};
            if (!old)
                std::memcpy(p.binding.uid, selected.uid.c_str(), selected.uid.size() + 1);
            auto policyField = xpc_dictionary_get_value(msg, "policy");
            auto protectField = xpc_dictionary_get_value(msg, "protect");
            auto capField = xpc_dictionary_get_value(msg, "cap");
            if ((policyField || protectField || capField) &&
                (!policyField || !protectField || !capField ||
                 xpc_get_type(policyField) != XPC_TYPE_UINT64 || xpc_get_type(protectField) != XPC_TYPE_BOOL ||
                 xpc_get_type(capField) != XPC_TYPE_UINT64 ||
                 !setup::options(mode, xpc_uint64_get_value(policyField), xpc_uint64_get_value(capField))))
                error = "接管策略或音量上限无效。";
            else if (policyField) {
                p.policy = UInt32(xpc_uint64_get_value(policyField));
                p.protect = true; // Always protect accessories, including legacy settings.
                p.limit(UInt32(xpc_uint64_get_value(capField)));
            } else if (autoField)
                p.policy = xpc_bool_get_value(autoField) ? setup::onConnect : setup::manual;
            if (ultraField)
                p.ultra = xpc_bool_get_value(ultraField);
            p.binding.mode = UInt32(mode);
            p.binding.autoSwitch = p.policy != setup::manual;
            auto next = profiles;
            if (!error && !next.select(p))
                error = "无法新增显示器，请检查设置或已保存数量。";
            if (!error && mi::volumeSupport(id) != mi::VolumeSupport::fixed)
                error = "无法确认这台显示器需要软件音量，请重新检测。";
            if (!error && !save(next, true))
                error = "无法保存本地配置。";
            if (!error) {
                bool changedDisplay = !target || std::strcmp(config.uid, p.binding.uid);
                halt();
                if (changedDisplay && shared)
                    shared->error = 0;
                profiles = std::move(next);
                config = p.binding;
                activeProfile = 0;
                gainsDirty = writeError = false;
                reportHealth();
                routeUntil = parkToken = 0;
                justSaved = id;
                manualPark = fallback = tuneFailed = false;
                // Invalidate old acknowledgements before any scan can start I/O.
                target = id;
                newGeneration(changedDisplay, changedDisplay ? 0 : generationID);
                scan();
                announce();
            }
        }
    }
    if (!error && !apply) {
        // A read-only refresh may recover from temporary I/O failures. Never
        // let a stale apply request turn an unreadable database into first use.
        if (!store.writable())
            loadProfiles();
        else if (writeError)
            flushGain();
        scan();
    }
    if (!error && !shared) {
        expireIfDetached();
        // Both an unconfigured driver and a disconnected display can leave
        // the HAL parked. Waking it does not start an audio stream.
        notify_post("local.displayvolumelab.wake");
    }
    xpc_dictionary_set_bool(reply, "ok", !error);
    if (error)
        xpc_dictionary_set_string(reply, "error", error);
    else {
        xpc_dictionary_set_uint64(reply, "id", target);
        xpc_dictionary_set_uint64(reply, "mode", config.mode);
        xpc_dictionary_set_bool(reply, "nativeGuard", true);
        xpc_dictionary_set_bool(reply, "preferencesUnavailable", !store.writable());
        xpc_dictionary_set_bool(reply, "volumeSaveFailed", writeError);
        xpc_dictionary_set_int64(reply, "outputError", playbackError());
        xpc_dictionary_set_bool(reply, "ultra", ultra());
        xpc_dictionary_set_bool(reply, "configured", config.configured());
        xpc_dictionary_set_bool(reply, "autoSwitch", config.autoSwitch != 0);
        xpc_dictionary_set_bool(reply, "driverReady", source && shared && !parkToken && (!target || profileReady()));
        xpc_dictionary_set_data(reply, "session", session.data(), session.size());
        auto saved = xpc_array_create_empty();
        for (const auto &p : profiles.entries) {
            auto item = xpc_dictionary_create_empty();
            xpc_dictionary_set_string(item, "key", setup::deviceKey(p.binding.uid, session).c_str());
            xpc_dictionary_set_uint64(item, "mode", p.binding.mode);
            xpc_dictionary_set_bool(item, "ultra", p.ultra);
            xpc_dictionary_set_uint64(item, "policy", p.policy);
            xpc_dictionary_set_bool(item, "protect", true);
            xpc_dictionary_set_uint64(item, "cap", p.cap);
            xpc_dictionary_set_double(item, "volume", std::max(p.left, p.right));
            xpc_dictionary_set_bool(item, "muted", p.muted);
            xpc_array_append_value(saved, item);
            xpc_release(item);
        }
        xpc_dictionary_set_value(reply, "profiles", saved);
        xpc_release(saved);
        xpc_dictionary_set_bool(reply, "playing", shared && shared->running.load() != 0);
        if (config.configured() && monitored)
            setup::describe(reply, config.uid);
        char state[320];
        if (!store.writable())
            snprintf(state, sizeof(state), "无法读取已保存的设置。原文件已保留，请重新检测。");
        else if (writeError)
            snprintf(state, sizeof(state), "本地偏好读写失败，请检查权限并重新保存设置。");
        else if (!config.configured())
            snprintf(state, sizeof(state), "请为显示器启用系统音量调节。");
        else if (!monitored)
            snprintf(state, sizeof(state), "已保存的显示器未连接，接入后请刷新。");
        else if (!target && mi::volumeSupport(monitored) == mi::VolumeSupport::native)
            snprintf(state, sizeof(state), "这台显示器支持系统音量，无需启用。");
        else if (!shared)
            snprintf(state, sizeof(state), "转发服务就绪，等待系统加载音频驱动。");
        else if (!target)
            snprintf(state, sizeof(state), "未找到已选显示器，请检查连接和音频格式。");
        else if (shared->error)
            snprintf(state, sizeof(state), "音频设备返回错误 %d，请检查输出。", shared->error.load());
        else if (!profileReady())
            snprintf(state, sizeof(state), "正在恢复显示器的音量和静音设置。");
        else if (shared->active && !shared->running && !shared->queued())
            snprintf(state, sizeof(state), "%s · 输出已预热 · %u 帧", ultra() ? "超低延迟" : "智能保活",
                     shared->actual.load());
        else if (shared->active) {
            const auto applied = shared->applied.load();
            const auto input = shared->width.load(), output = shared->actual.load();
            const char *detail = setup::bufferStatus(fallback, tuneFailed, busy && config.mode,
                                                     applied, input, output);
            snprintf(state, sizeof(state), "转发中 · 输入 %u 帧 · 输出 %u 帧 · 欠载 %llu 次%s",
                     input, output, shared->dry.load(), detail);
        } else
            snprintf(state, sizeof(state), "驱动已连接 · 48 kHz 双声道 · 待机");
        xpc_dictionary_set_string(reply, "status", state);
    }
    xpc_connection_send_message(peer, reply);
    xpc_release(reply);
}
void incoming(xpc_connection_t peer, xpc_object_t msg) {
    if (xpc_get_type(msg) == XPC_TYPE_ERROR) {
        if (peer == source) {
            releaseSource();
            expireIfDetached();
        }
        return;
    }
    if (xpc_get_type(msg) != XPC_TYPE_DICTIONARY)
        return;
    const char *op = xpc_dictionary_get_string(msg, "op");
    if (!op)
        return;
    // Allow an explicit standby test only with both routes elsewhere,
    // a stopped engine and a working wake registration. Never change config.
    if (!strcmp(op, "standby")) {
        auto reply = xpc_dictionary_create_reply(msg);
        if (!reply)
            return;
        AudioDeviceID out = 0, alerts = 0, v = virtualDevice();
        bool ok =
            consoleUser(peer) && v && target && shared && source && shared->hooks && !shared->running &&
            !proc && mi::read(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice, out) &&
            mi::read(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultSystemOutputDevice, alerts) &&
            out && alerts && out != v && alerts != v;
        if (ok) {
            captureGain();
            flushGain();
            auto token = now();
            manualPark = true;
            halt();
            observeDevice(0);
            target = 0;
            routeUntil = 0;
            announce();
            park(token);
        }
        xpc_dictionary_set_bool(reply, "ok", ok);
        xpc_connection_send_message(peer, reply);
        xpc_release(reply);
        return;
    }
    if (!strcmp(op, "claimRoute")) {
        auto reply = xpc_dictionary_create_reply(msg);
        if (!reply)
            return;
        bool ok = consoleUser(peer) && shared && source && routeUntil > now() &&
                  setup::mayRoute(config, target, justSaved) &&
                  xpc_dictionary_get_uint64(msg, "id") == target && stillBound();
        if (ok) {
            routeUntil = 0;
            const auto &p = profiles.entries[activeProfile];
            xpc_dictionary_set_uint64(reply, "policy", p.policy);
            xpc_dictionary_set_bool(reply, "protect", true);
        }
        xpc_dictionary_set_bool(reply, "ok", ok);
        xpc_connection_send_message(peer, reply);
        xpc_release(reply);
        return;
    }
    if (!strcmp(op, "list") || !strcmp(op, "apply") || !strcmp(op, "applyProfile")) {
        settings(peer, msg, strcmp(op, "list") != 0, !strcmp(op, "applyProfile"));
        return;
    }
    if (halUser == uid_t(-1) || xpc_connection_get_euid(peer) != halUser)
        return;
    if (!strcmp(op, "attach")) {
        auto region = xpc_dictionary_get_value(msg, "region");
        if (!region || xpc_get_type(region) != XPC_TYPE_SHMEM)
            return;
        void *ptr = nullptr;
        size_t length = xpc_shmem_map(region, &ptr);
        if (!ptr || !length)
            return;
        if (length != bytes || static_cast<Channel *>(ptr)->magic != version) {
            munmap(ptr, length);
            return;
        }
        releaseSource();
        parkToken = 0;
        manualPark = false;
        xpc_retain(peer);
        source = peer;
        shared = static_cast<Channel *>(ptr);
        mapped = length;
        shared->active = false;
        shared->applied = 0;
        shared->paced = 0;
        shared->error = 0;
        receiver::reset();
        shared->advance(shared->write.load());
        auto previous = target;
        newGeneration(true);
        scan();
        announce();
        if (previous && target == previous)
            shouldRoute();
        tick();
    } else if (!strcmp(op, "parked") && peer == source && !target && !monitored && parkToken &&
               xpc_dictionary_get_uint64(msg, "token") == parkToken) {
        releaseSource();
        _Exit(0);
    } else if (!strcmp(op, "gain") && peer == source) {
        captureGain();
        if (awaitingProfile && profileReady()) {
            awaitingProfile = false;
            tick();
        }
    } else if (!strcmp(op, "wake") && peer == source)
        tick();
}
OSStatus change(AudioObjectID, UInt32, const AudioObjectPropertyAddress *, void *) {
    dispatch_async(control, ^{
      auto generation = ++scanSerial;
      for (int delay : {20, 240, 950}) {
          dispatch_after(dispatch_time(DISPATCH_TIME_NOW, delay * NSEC_PER_MSEC), control, ^{
            if (generation != scanSerial)
                return;
            scan();
            tick();
          });
      }
    });
    return noErr;
}
} // namespace
int main() {
    auto account = getpwnam("_coreaudiod");
    if (!account)
        return 2;
    halUser = account->pw_uid;
    if (geteuid() != halUser)
        return 3;
    arc4random_buf(session.data(), session.size());
    loadProfiles();
    control = dispatch_queue_create("local.displayvolumelab.Control", DISPATCH_QUEUE_SERIAL);
    auto listener =
        xpc_connection_create_mach_service(link04::service, control, XPC_CONNECTION_MACH_SERVICE_LISTENER);
    if (!listener)
        return 4;
    xpc_connection_set_event_handler(listener, ^(xpc_object_t e) {
      if (xpc_get_type(e) != XPC_TYPE_CONNECTION)
          return;
      auto p = (xpc_connection_t)e;
      xpc_connection_set_target_queue(p, control);
      xpc_connection_set_event_handler(p, ^(xpc_object_t event) {
        incoming(p, event);
      });
      xpc_connection_resume(p);
    });

    signal(SIGTERM, SIG_IGN);
    auto term = dispatch_source_create(DISPATCH_SOURCE_TYPE_SIGNAL, SIGTERM, 0, control);
    dispatch_source_set_event_handler(term, ^{
      releaseSource();
      _Exit(0);
    });
    dispatch_resume(term);
    watchdog = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, control);
    dispatch_source_set_timer(watchdog, DISPATCH_TIME_FOREVER, DISPATCH_TIME_FOREVER, 0);
    dispatch_source_set_event_handler(watchdog, ^{
      tick();
    });
    dispatch_resume(watchdog);
    xpc_connection_resume(listener);
    // Settings/route requests with no driver attached must not leave an
    // orphaned relay running. A later attach starts the Mach service again.
    dispatch_async(control, ^{
      expireIfDetached();
      AudioObjectPropertyAddress a{kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal, 0};
      AudioObjectAddPropertyListener(kAudioObjectSystemObject, &a, change, nullptr);
      scan();
      // No synchronous default-device lookup on service launch. A later
      // listener handles explicit changes, including manual output selection.
      dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), control, ^{
        routeObserverReady = true;
        listen(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice, true, routeChanged);
        if (target && profileReady() && ultra())
            tick();
      });
    });
    dispatch_main();
}
