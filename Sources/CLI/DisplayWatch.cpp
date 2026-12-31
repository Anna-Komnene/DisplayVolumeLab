// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// The routing job runs once per attachment and on login. A separate mode
// waits for the installed app to move without starting any Core Audio client.
#include "InstallWatch.h"
#include <pwd.h>
#include "ClientTarget.h"
#include "Routing.h"
#include "NativeVolume.h"
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <dispatch/dispatch.h>
#include <string_view>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <xpc/xpc.h>

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
constexpr auto sys = kAudioObjectSystemObject;
constexpr auto mainRole = kAudioHardwarePropertyDefaultOutputDevice;
constexpr auto alertRole = kAudioHardwarePropertyDefaultSystemOutputDevice;
bool foreground() {
    struct stat st{};
    return geteuid() >= 500 && geteuid() == getuid() && !stat("/dev/console", &st) && st.st_uid == geteuid();
}
AudioDeviceID role(UInt32 selector) {
    AudioDeviceID id = 0;
    return mi::read(sys, selector, id) ? id : 0;
}
using routing::Route;
Route current(AudioDeviceID target) {
    auto id = role(mainRole);
    auto uid = mi::stringProperty(id, kAudioDevicePropertyDeviceUID);
    if (!setup::validUID(uid))
        return {};
    UInt32 source = 0, terminal = 0, transport = 0;
    mi::read(id, kAudioDevicePropertyTransportType, transport);
    if (transport == kAudioDeviceTransportTypeBuiltIn) {
        AudioStreamID stream = 0;
        mi::read(id, kAudioDevicePropertyDataSource, source, kAudioObjectPropertyScopeOutput);
        if (mi::read(id, kAudioDevicePropertyStreams, stream, kAudioObjectPropertyScopeOutput))
            mi::read(stream, kAudioStreamPropertyTerminalType, terminal);
    }
    return {id, role(alertRole), uid, routing::classify(transport, terminal, source, id == target)};
}
bool remember(const std::string &uid, bool followed, uint64_t epoch) {
    auto json = routing::history(uid, followed, epoch);
    auto data = CFDataCreate(nullptr, reinterpret_cast<const UInt8 *>(json.data()), json.size());
    if (!data)
        return false;
    auto app = CFSTR("local.displayvolumelab.Settings");
    CFPreferencesSetValue(CFSTR("DisplayVolumeLab.previousOutput"), data, app,
                          kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
    CFRelease(data);
    return CFPreferencesSynchronize(app, kCFPreferencesCurrentUser, kCFPreferencesAnyHost);
}
AudioDeviceID resolve() {
    CFStringRef uid = CFSTR("local.displayvolumelab.Audio.Device");
    AudioObjectPropertyAddress a{kAudioHardwarePropertyTranslateUIDToDevice, kAudioObjectPropertyScopeGlobal, 0};
    AudioDeviceID id = 0;
    UInt32 n = sizeof id;
    return !AudioObjectGetPropertyData(sys, &a, sizeof uid, &uid, &n, &id) && n == sizeof id ? id : 0;
}
bool compatible(AudioDeviceID id) {
    UInt32 alive = 0;
    Float64 rate = 0;
    return mi::read(id, kAudioDevicePropertyDeviceIsAlive, alive) && alive &&
           mi::read(id, kAudioDevicePropertyNominalSampleRate, rate) && std::abs(rate - 48000.) < 1. &&
           mi::supportsStereo(id);
}
struct Pair {
    AudioDeviceID output = 0, target = 0, relayTarget = 0;
    uint64_t epoch = 0;
    bool operator==(const Pair &) const = default;
};
Pair online() {
    const auto v = resolve();
    if (!v)
        return {};
    const auto status = "," + mi::stringProperty(v, 'stat') + ",";
    if (status.find(",version=1.0.0,") == std::string::npos ||
        status.find(",published=yes,") == std::string::npos ||
        status.find(",available=yes,") == std::string::npos)
        return {};
    auto parse = [&](std::string_view key, auto &value) {
        auto pos = status.find(key);
        if (pos == std::string::npos)
            return false;
        pos += key.size();
        auto end = status.data() + status.find(',', pos);
        auto r = std::from_chars(status.data() + pos, end, value);
        return r.ec == std::errc{} && r.ptr == end && value != 0;
    };
    AudioDeviceID target = 0;
    uint64_t epoch = 0;
    if (!parse(",targetID=", target) || !parse(",routeEpoch=", epoch))
        return {};
    auto binding = setup::currentTarget(target);
    if (!binding.local || binding.local == v || !compatible(binding.local) || !compatible(v) ||
        !mi::supportedBuffer(binding.local) || mi::volumeSupport(binding.local) != mi::VolumeSupport::fixed)
        return {};
    return {v, binding.local, binding.remote, epoch};
}
routing::Grant claim(AudioDeviceID relayTarget) {
    auto reply = setup::requestTarget(relayTarget);
    if (!reply || !xpc_dictionary_get_bool(reply->value, "ok"))
        return {};
    auto policy = xpc_dictionary_get_value(reply->value, "policy");
    auto protect = xpc_dictionary_get_value(reply->value, "protect");
    if (!policy || !protect || xpc_get_type(policy) != XPC_TYPE_UINT64 || xpc_get_type(protect) != XPC_TYPE_BOOL)
        return {};
    return {xpc_uint64_get_value(policy), xpc_bool_get_value(protect)};
}
bool setRole(bool alert, const Route &before, Pair pair) {
    auto selector = alert ? alertRole : mainRole;
    auto from = alert ? before.alerts : before.main;
    AudioObjectPropertyAddress a{selector, kAudioObjectPropertyScopeGlobal, 0};
    Boolean writable = false;
    if (AudioObjectIsPropertySettable(sys, &a, &writable) || !writable || online() != pair ||
        !foreground() || mi::stringProperty(from, kAudioDevicePropertyDeviceUID) != before.uid ||
        (alert ? role(mainRole) != pair.output : current(pair.target) != before) || role(selector) != from)
        return false;
    if (AudioObjectSetPropertyData(sys, &a, 0, nullptr, sizeof pair.output, &pair.output))
        return false;
    for (int i = 0; i < 30; ++i) {
        auto current = role(selector);
        if (current == pair.output)
            return true;
        if (current && current != from)
            return false;
        std::this_thread::sleep_for(10ms);
    }
    return role(selector) == pair.output;
}
int apply() {
    // The service can announce a new target before the HAL publishes its
    // device list. Back off quickly and stop even if publication fails.
    auto until = Clock::now() + 2500ms;
    auto delay = 10ms;
    // Keep the initial choice across retries. Do not override a switch made
    // by the foreground user while the virtual device was being published.
    Route initial;
    do {
        if (!foreground())
            return 2;
        if (!initial.main)
            initial = current(0);
        auto pair = online();
        if (pair.output) {
            auto before = current(pair.target);
            if (before.main && before.alerts) {
                auto grant = claim(pair.relayTarget);
                if (!grant.policy || !foreground() || initial.main != before.main || initial.uid != before.uid)
                    return 0;
                return routing::move(before, pair.output, grant, [&] { return current(pair.target); },
                                     [&](bool alerts) { return setRole(alerts, before, pair); },
                                     [&](bool followed) {
                                         return online() == pair && foreground() && role(mainRole) == pair.output &&
                                                remember(before.uid, followed, pair.epoch);
                                     });
            }
        }
        std::this_thread::sleep_for(delay);
        delay = std::min(delay * 2, 200ms);
    } while (Clock::now() < until);
    return 2;
}
int report() {
    Pair pair = online();
    auto r = current(pair.target);
    std::printf("console=%d virtual=%u display=%u default=%u alerts=%u active=%d\n",
                foreground(), pair.output, pair.target, r.main, r.alerts, pair.output && r.main == pair.output);
    return pair.output && foreground() ? 0 : 2;
}
int agent() {
    // A duplicate event is harmless even across process launches. The relay
    // consumes the grant once, including if the desired output is already set.
    static auto event = dispatch_semaphore_create(0);
    xpc_set_event_stream_handler("com.apple.notifyd.matching", nullptr, ^(xpc_object_t msg) {
      auto name = xpc_dictionary_get_string(msg, XPC_EVENT_KEY_NAME);
      if (name && !std::strcmp(name, "connected"))
          dispatch_semaphore_signal(event);
    });
    auto deadline = Clock::now() + 4s;
    do {
        apply();
        // Drain events racing with RunAtLoad or a very quick reconnect.
    } while (Clock::now() < deadline &&
             !dispatch_semaphore_wait(event, dispatch_time(DISPATCH_TIME_NOW, 120 * NSEC_PER_MSEC)));
    return 0;
}
} // namespace
extern "C" int DVLConfirmRemoval(int bundle, int binary);
static install::Paths installedPaths() {
    auto pw = getpwuid(getuid());
    return {install::app, install::watcher, install::maintenance,
            pw && pw->pw_dir ? std::string(pw->pw_dir) + "/.Trash" : ""};
}
extern "C" bool DVLInTrash(int bundle, int binary, bool authorized) {
    return foreground() && install::trashed(bundle, binary, installedPaths(), authorized);
}
int main(int argc, const char **argv) {
    std::string_view mode = argc == 2 ? argv[1] : "";
    if (mode == "--observe-install") {
        if (geteuid() < 500 || getuid() != geteuid()) return 1;
        return install::observe(installedPaths(), 0, 6s, [](int bundle, int binary) {
            if (!DVLInTrash(bundle, binary, false) || !DVLConfirmRemoval(bundle, binary))
                return false;
            // Our own LaunchAgent must outlive the authorization and rollback.
            // The plist is gone. Deregister this session last.
            if (install::missing(install::watcher)) {
                auto job = "gui/" + std::to_string(getuid()) + "/local.displayvolumelab.Install";
                execl("/bin/launchctl", "launchctl", "bootout", job.c_str(), nullptr);
            }
            return true;
        });
    }
    if (mode == "--agent")
        return agent();
    if (mode == "--check" || argc == 1)
        return report();
    if (mode == "--once") {
        int rc = apply();
        report();
        return rc;
    }
    std::fprintf(stderr, "Usage: DisplayWatch [--check | --once | --agent]\n");
    return 64;
}
