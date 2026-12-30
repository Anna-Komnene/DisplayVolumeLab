// SPDX-License-Identifier: Apache-2.0
// One-shot migration between two known virtual outputs only. No HDMI writes.
// Only activate and rollback change output roles. No sample-rate changes or test audio.
#include "MiTarget.h"
#include <AudioToolbox/AudioHardwareService.h>
#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <string_view>
#include <thread>

namespace {
using namespace std::chrono_literals;
constexpr auto sys = kAudioObjectSystemObject;
constexpr auto global = kAudioObjectPropertyScopeGlobal;
constexpr auto output = kAudioObjectPropertyScopeOutput;
constexpr auto mainRole = kAudioHardwarePropertyDefaultOutputDevice;
constexpr auto alertRole = kAudioHardwarePropertyDefaultSystemOutputDevice;
constexpr auto volume = kAudioDevicePropertyVolumeScalar;
constexpr auto mute = kAudioDevicePropertyMute;
constexpr auto master = kAudioHardwareServiceDeviceProperty_VirtualMainVolume;
volatile std::sig_atomic_t cancelled = 0;
void onSignal(int) { cancelled = 1; }

template <class T>
T read(AudioObjectID id, UInt32 key, T fallback, UInt32 scope = global, UInt32 channel = 0) {
    AudioObjectPropertyAddress a{key, scope, channel};
    T value{};
    UInt32 bytes = sizeof value;
    return id && AudioObjectGetPropertyData(id, &a, 0, nullptr, &bytes, &value) == noErr &&
                   bytes == sizeof value
               ? value
               : fallback;
}
AudioDeviceID resolve(CFStringRef uid) {
    AudioObjectPropertyAddress a{kAudioHardwarePropertyTranslateUIDToDevice, global, 0};
    AudioDeviceID id{};
    UInt32 n = sizeof id;
    return AudioObjectGetPropertyData(sys, &a, sizeof uid, &uid, &n, &id) == noErr && n == sizeof id ? id : 0;
}
struct Device {
    CFStringRef uid;
    const char *version;
    AudioDeviceID id;
    Device(CFStringRef u, const char *v) : uid(u), version(v), id(resolve(u)) {}
    bool same() const { return id && resolve(uid) == id; }
    bool online() const {
        if (!same() || read(id, kAudioDevicePropertyDeviceIsAlive, 0U) != 1)
            return false;
        auto s = "," + mi::stringProperty(id, 'stat') + ",";
        return s.find(std::string(",version=") + version + ".") != std::string::npos &&
               s.find(",available=yes,") != std::string::npos &&
               s.find(",published=yes,") != std::string::npos;
    }
    bool idle() const {
        return online() && read(id, kAudioDevicePropertyDeviceIsRunningSomewhere, 2U) == 0 &&
               ("," + mi::stringProperty(id, 'stat') + ",").find(",running=0,") != std::string::npos;
    }
    template <class T> bool set(UInt32 selector, T value, UInt32 channel = 0) const {
        if (!same() || !(selector == mute || selector == volume || selector == master))
            return false;
        AudioObjectPropertyAddress a{selector, output, channel};
        Boolean writable = false;
        return AudioObjectIsPropertySettable(id, &a, &writable) == noErr && writable &&
               AudioObjectSetPropertyData(id, &a, 0, nullptr, sizeof value, &value) == noErr;
    }
};
struct Route {
    AudioDeviceID main = read(sys, mainRole, 0U), alerts = read(sys, alertRole, 0U);
    bool operator==(const Route &) const = default;
    Route moved(AudioDeviceID from, AudioDeviceID to) const {
        return {main == from ? to : main, alerts == from ? to : alerts};
    }
};
bool near(float a, float b) { return std::abs(a - b) < 0.0001f; }
struct Levels {
    float left, right;
    UInt32 muted;
    explicit Levels(const Device &d)
        : left(read(d.id, volume, -1.f, output, 1)), right(read(d.id, volume, -1.f, output, 2)),
          muted(read(d.id, mute, 2U, output)) {}
    bool valid() const { return left >= 0 && left <= 1 && right >= 0 && right <= 1 && muted < 2; }
    bool operator==(const Levels &b) const {
        return near(left, b.left) && near(right, b.right) && muted == b.muted;
    }
};
template <class F> bool waitFor(F check) {
    for (int i = 0; i < 50; ++i) {
        if (check())
            return true;
        std::this_thread::sleep_for(20ms);
    }
    return check();
}
bool apply(const Device &to, const Levels &wanted) {
    if (!wanted.valid() || !to.online())
        return false;
    Levels current(to);
    if (!current.valid())
        return false;
    if (current == wanted)
        return true;
    // Apply a requested mute before level changes. Unmute only after both
    // channels are verified. Preserve non-centred stereo balance exactly.
    if (wanted.muted && !current.muted &&
        (!to.set(mute, 1U) || !waitFor([&] { return Levels(to).muted == 1; })))
        return false;
    auto matched = [&] {
        Levels x(to);
        return near(x.left, wanted.left) && near(x.right, wanted.right);
    };
    if (!matched()) {
        bool masterOK = wanted.left == wanted.right && to.set(master, wanted.left) && waitFor(matched);
        if (!masterOK &&
            (!to.set(volume, wanted.left, 1) || !to.set(volume, wanted.right, 2) || !waitFor(matched)))
            return false;
    }
    if (Levels(to).muted != wanted.muted && !to.set(mute, wanted.muted))
        return false;
    return waitFor([&] { return Levels(to) == wanted; });
}
void report(const Device &old, const Device &next) {
    Route r;
    std::printf("default=%u alerts=%u\n", r.main, r.alerts);
    for (auto *d : {&old, &next}) {
        Levels x(*d);
        std::printf("%s id=%u online=%d idle=%d L=%.6f R=%.6f mute=%u\n", d->version, d->id, d->online(),
                    d->idle(), x.left, x.right, x.muted);
    }
}
// Each write is conditional on the current role still referencing one of
// the expected endpoints. The HAL may move alerts together with the main role.
bool setRole(UInt32 selector, const Device &from, const Device &to) {
    if ((selector != mainRole && selector != alertRole) || !to.online())
        return false;
    auto current = [&] { return read(sys, selector, 0U); };
    if (current() == to.id)
        return true;
    if (!from.same() || current() != from.id)
        return false;
    AudioObjectPropertyAddress a{selector, global, 0};
    Boolean writable = false;
    if (AudioObjectIsPropertySettable(sys, &a, &writable) != noErr || !writable || !to.same() ||
        current() != from.id)
        return false;
    auto code = AudioObjectSetPropertyData(sys, &a, 0, nullptr, sizeof to.id, &to.id);
    if (code)
        std::fprintf(stderr, "Role assignment returned %d\n", code);
    return !code && waitFor([&] { return current() == to.id; });
}
int migrate(const Device &from, const Device &to, const bool activate) {
    Route initial;
    if (!from.id || !to.id || from.id == to.id || !from.online() || !to.online() || !initial.alerts ||
        (initial.main != from.id && initial.main != to.id)) {
        std::puts("Endpoints missing or default is unrelated. No changes.");
        return 3;
    }
    const Route goal = initial.moved(from.id, to.id);
    if (initial == goal) {
        std::puts("No roles to move.");
        return 0;
    }
    const Levels previous(to);
    const Levels desired = activate ? Levels(from) : previous;
    if (!previous.valid() || !desired.valid() || cancelled || !from.idle() || !to.idle() ||
        Route{} != initial) {
        std::puts("Audio active, levels unknown or route changing. No changes.");
        return 3;
    }
    bool ok = apply(to, desired) && !cancelled && from.idle() && to.idle() && Route{} == initial;
    bool began = false;
    if (ok && initial.main == from.id) {
        began = true;
        ok = setRole(mainRole, from, to);
    }
    if (ok && !cancelled && initial.alerts == from.id) {
        began = true;
        ok = setRole(alertRole, from, to);
    }
    if (ok && !cancelled) {
        // Let default-device restoration settle, then verify gains once more.
        std::this_thread::sleep_for(350ms);
        ok = Route{} == goal && from.online() && to.online() && apply(to, desired);
        std::this_thread::sleep_for(150ms);
        ok = ok && Route{} == goal && to.online() && Levels(to) == desired;
    }
    if (ok && !cancelled) {
        std::printf("Migrated roles to %s, levels and mute verified.\n", to.version);
        return 0;
    }
    if (began) {
        std::this_thread::sleep_for(160ms);
        if (initial.main == from.id)
            setRole(mainRole, to, from);
        if (initial.alerts == from.id)
            setRole(alertRole, to, from);
        std::this_thread::sleep_for(200ms);
    }
    bool routeRestored = Route{} == initial;
    bool levelsRestored = routeRestored && apply(to, previous);
    std::fprintf(stderr, "Migration failed. Original roles restored=%d destination levels restored=%d\n",
                 routeRestored, levelsRestored);
    return routeRestored && levelsRestored ? 4 : 5;
}
} // namespace

int main(int argc, char **argv) {
    std::setbuf(stdout, nullptr);
    std::string_view mode = argc > 1 ? argv[1] : "report";
    if (argc > 2 || (mode != "report" && mode != "activate" && mode != "rollback")) {
        std::fprintf(stderr, "Usage: select05 [report | activate | rollback]\n");
        return 64;
    }
    for (int sig : {SIGINT, SIGTERM, SIGHUP})
        std::signal(sig, onSignal);
    Device old(CFSTR("local.mivolume.HDMI.Device"), "0.2");
    Device next(CFSTR("local.displayvolumelab.Audio.Device"), "0.5");
    report(old, next);
    if (mode == "report")
        return 0;
    const int result = mode == "activate" ? migrate(old, next, true) : migrate(next, old, false);
    report(old, next);
    return result;
}
