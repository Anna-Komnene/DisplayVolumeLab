// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Display Volume Lab 0.5. Client HAL calls live in this unprivileged process.
// The control queue owns the device lifecycle, preferences and XPC connections.
#include "Receiver.h"
#include <notify.h>
#include "Recovery.h"
#include "Preferences.h"
#include <dispatch/dispatch.h>
#include <sys/stat.h>
#include <signal.h>
#include <fcntl.h>
#include <unistd.h>
#include <pwd.h>
#include <string>

namespace {
using namespace link04;
using receiver::shared;
constexpr char prefs[] = "/Library/Application Support/DisplayVolumeLab/State/target";
using setup::Preference;
AudioDeviceID justSaved = 0;
Preference config;
dispatch_queue_t control;
xpc_connection_t source = nullptr;
size_t mapped = 0;
AudioDeviceID target = 0;
AudioDeviceIOProcID proc = nullptr;
UInt64 stopAt = 0, retryAt = 0, dryAtStart = 0;
uid_t halUser = uid_t(-1);
bool fallback = false, busy = false;
ReserveRecovery recovery;
dispatch_source_t watchdog;
UInt64 routeUntil = 0, parkToken = 0, scanSerial = 0, sleepSerial = 0;
bool clockArmed = false, manualPark = false;
UInt64 lastBusyCheck = 0, fallbackSince = 0;
unsigned consecutive = 0;
AudioDeviceID monitored = 0;
AudioStreamID stream = 0;
void scan();
void tick();
OSStatus change(AudioObjectID, UInt32, const AudioObjectPropertyAddress *, void *);
void arm(bool value) {
    if (value == clockArmed)
        return;
    clockArmed = value;
    dispatch_source_set_timer(
        watchdog, value ? dispatch_time(DISPATCH_TIME_NOW, 100 * NSEC_PER_MSEC) : DISPATCH_TIME_FOREVER,
        value ? 100 * NSEC_PER_MSEC : DISPATCH_TIME_FOREVER, 10 * NSEC_PER_MSEC);
}
UInt64 now() { return AudioGetCurrentHostTime(); }
UInt64 ms(UInt64 n) { return AudioConvertNanosToHostTime(n * 1000000ULL); }
void load() {
    std::array<unsigned char, sizeof(Preference) + 1> bytes{};
    int fd = open(prefs, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        return;
    auto n = read(fd, bytes.data(), bytes.size());
    close(fd);
    if (n > 0)
        config = setup::decode({bytes.data(), size_t(n)});
}
bool save(const Preference &p) {
    char path[] = "/Library/Application Support/DisplayVolumeLab/State/settings.XXXXXX";
    int fd = mkstemp(path);
    if (fd < 0)
        return false;
    bool ok = write(fd, &p, sizeof(p)) == sizeof(p) && fsync(fd) == 0;
    close(fd);
    if (ok && rename(path, prefs) == 0)
        return true;
    unlink(path);
    return false;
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
bool suitable(AudioDeviceID id) {
    UInt32 alive = 0;
    Float64 rate = 0;
    auto n = frames(id);
    return id && n && n <= 2048 && mi::read(id, kAudioDevicePropertyDeviceIsAlive, alive) && alive &&
           mi::read(id, kAudioDevicePropertyNominalSampleRate, rate) && std::abs(rate - 48000.) < 1. &&
           mi::supportsStereo(id);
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
                shared->error = -4004;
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
        listen(d, kAudioDevicePropertyStreams, d == id, change, kAudioObjectPropertyScopeOutput);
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
    xpc_connection_send_message(source, msg);
    xpc_release(msg);
}
void halt() {
    leaveMixer();
    if (proc) {
        AudioDeviceStop(target, proc);
        AudioDeviceDestroyIOProcID(target, proc);
        proc = nullptr;
    }
    hardware.restore();
    virt.restore();
    if (shared) {
        shared->active = false;
        shared->applied = 0;
        shared->physical = frames(target);
        shared->advance(shared->write.load());
        receiver::reset();
    }
    arm(false);
    stopAt = lastPaceCheck = 0;
    retryAt = 0;
}
void releaseSource() {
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
void scan() {
    if (manualPark)
        return;
    auto found = setup::saved(mi::displayDevices(true), config);
    if (found != justSaved)
        justSaved = 0;
    observeDevice(found);
    if (found && !suitable(found))
        found = 0;
    if (found != target) {
        halt();
        target = found;
        fallback = false;
        routeUntil = parkToken = 0;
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
    bool a = virt.set(v, n);
    bool b = a && hardware.set(target, n);
    if (!a || !b) {
        leaveMixer();
        hardware.restore();
        virt.restore();
        shared->applied = 0;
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
    if (!target || !shared || proc)
        return;
    UInt32 other = 1;
    busy = !mi::read(target, kAudioDevicePropertyDeviceIsRunningSomewhere, other) || other;
    lastBusyCheck = now();
    consecutive = 0;
    if (fallback && fallbackSince && now() - fallbackSince > ms(60000))
        fallback = false;
    receiver::reset();
    shared->error = 0;
    dryAtStart = shared->dry.load();
    recovery = {};
    tune(fallback && config.mode == 128 ? 256 : config.mode);
    manageMixer(true);
    OSStatus err = AudioDeviceCreateIOProcID(target, receiver::render, nullptr, &proc);
    if (!err) {
        receiver::lastCallback = now();
        err = AudioDeviceStart(target, proc);
    }
    if (err) {
        halt();
        shared->error = err;
        retryAt = now() + ms(1500);
        arm(true);
        return;
    }
    shared->active = true;
}
void tick() {
    if (!shared)
        return;

    if (!target)
        return;
    auto t = now();
    if (shared->running.load()) {
        if (stopAt && proc)
            manageMixer(true);
        stopAt = 0;
        arm(true);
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
        if (proc && shared->dry.load() > dryAtStart && shared->applied == 128 && !fallback) {
            // Keep the extra safety block enabled and step up once. Never
            // take over buffers which have since been changed by another client.
            fallback = true;
            fallbackSince = now();
            tune(256);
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
        leaveMixer();
        if (!proc && shared->queued() && !stopAt && t >= retryAt) {
            arm(true);
            start();
        }
        if (!proc && !shared->queued())
            arm(false);
        if (proc) {
            if (!stopAt)
                stopAt = now() + ms(800);
            if (now() >= stopAt)
                halt();
        }
    }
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
void settings(xpc_connection_t peer, xpc_object_t msg, bool apply) {
    auto reply = xpc_dictionary_create_reply(msg);
    if (!reply)
        return;
    const char *error = nullptr;
    if (!consoleUser(peer))
        error = "仅允许当前登录用户更改输出设置。";
    else if (apply) {
        auto modeField = xpc_dictionary_get_value(msg, "mode");
        auto autoField = xpc_dictionary_get_value(msg, "autoSwitch");
        auto mode = xpc_dictionary_get_uint64(msg, "mode");
        auto devices = mi::displayDevices(true);
        const auto id = setup::resolve(devices, msg);
        // Re-read the resolved object immediately before persisting it.
        // An object number may have been reused during a hot-plug.
        const auto selected = mi::identify(id, true);
        if (!modeField || xpc_get_type(modeField) != XPC_TYPE_UINT64 || !setup::allowedMode(mode) ||
            (autoField && xpc_get_type(autoField) != XPC_TYPE_BOOL))
            error = "缓冲或自动切换设置无效，请重新选择。";
        else if (!id || !selected.id || setup::resolve({&selected, 1}, msg) != id || !suitable(id))
            error = "显示器连接或音频格式已变化，请刷新后重新选择。";
        else if (shared && shared->running.load())
            error = "请暂停正在播放的音频，再保存设置。";
        else {
            Preference p;
            p.mode = UInt32(mode);
            p.autoSwitch = autoField ? UInt32(xpc_bool_get_value(autoField)) : config.autoSwitch;
            std::memcpy(p.uid, selected.uid.c_str(), selected.uid.size() + 1);
            if (!save(p))
                error = "无法保存本地配置。";
            else {
                halt();
                config = p;
                // Revoke outstanding grants before the new setting is visible.
                routeUntil = 0;
                justSaved = id;
                manualPark = false;
                fallback = false;
                scan();
                announce();
            }
        }
    }
    if (!error && !apply)
        scan();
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
        xpc_dictionary_set_bool(reply, "configured", config.configured());
        xpc_dictionary_set_bool(reply, "autoSwitch", config.autoSwitch != 0);
        xpc_dictionary_set_bool(reply, "driverReady", source && shared && !parkToken);
        xpc_dictionary_set_bool(reply, "playing", shared && shared->running.load() != 0);
        if (config.configured() && monitored)
            setup::describe(reply, config.uid);
        char state[320];
        if (!config.configured())
            snprintf(state, sizeof(state), "请选择显示器并保存设置。");
        else if (!monitored)
            snprintf(state, sizeof(state), "已保存的显示器未连接，接入后请刷新。");
        else if (!shared)
            snprintf(state, sizeof(state), "转发服务就绪，等待系统加载音频驱动。");
        else if (!target)
            snprintf(state, sizeof(state), "未找到已选显示器，请检查连接和音频格式。");
        else if (shared->error)
            snprintf(state, sizeof(state), "音频设备返回错误 %d，请检查输出。", shared->error.load());
        else if (shared->active)
            snprintf(state, sizeof(state), "转发中 · 输入 %u 帧 · 输出 %u 帧 · 欠载 %llu 次%s",
                     shared->width.load(), shared->actual.load(), shared->dry.load(),
                     fallback ? " · 已回退到 256 帧" : "");
        else
            snprintf(state, sizeof(state), "驱动已连接 · 48 kHz 双声道 · 待机%s",
                     fallback ? " · 本次已回退到 256 帧" : "");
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
                  xpc_dictionary_get_uint64(msg, "id") == target;
        if (ok)
            routeUntil = 0;
        xpc_dictionary_set_bool(reply, "ok", ok);
        xpc_connection_send_message(peer, reply);
        xpc_release(reply);
        return;
    }
    if (!strcmp(op, "list") || !strcmp(op, "apply")) {
        settings(peer, msg, !strcmp(op, "apply"));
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
        auto previous = target;
        scan();
        announce();
        if (previous && target == previous)
            shouldRoute();
        tick();
    } else if (!strcmp(op, "parked") && peer == source && !target && !monitored && parkToken &&
               xpc_dictionary_get_uint64(msg, "token") == parkToken) {
        releaseSource();
        _Exit(0);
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
    load();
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
    });
    dispatch_main();
}
