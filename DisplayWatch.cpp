// SPDX-License-Identifier: Apache-2.0
// One user-session invocation per attachment. No audio stream or persistent
// observer. A notifyd event only wakes us; the system relay must authorize the
// current physical ID exactly once. This also covers launch at user login.
#include "MiTarget.h"
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <dispatch/dispatch.h>
#include <memory>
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
struct Route {
    AudioDeviceID main = role(mainRole), alerts = role(alertRole);
    bool operator==(const Route &) const = default;
};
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
    AudioDeviceID output = 0, target = 0;
    bool operator==(const Pair &) const = default;
};
Pair online() {
    const auto v = resolve();
    if (!v)
        return {};
    const auto status = "," + mi::stringProperty(v, 'stat') + ",";
    constexpr std::string_view key = ",targetID=";
    auto pos = status.find(key);
    if (pos == std::string::npos || status.find(",version=0.5.0,") == std::string::npos ||
        status.find(",published=yes,") == std::string::npos ||
        status.find(",available=yes,") == std::string::npos)
        return {};
    pos += key.size();
    AudioDeviceID target = 0;
    auto end = status.data() + status.find(',', pos);
    auto r = std::from_chars(status.data() + pos, end, target);
    if (r.ec != std::errc{} || r.ptr != end || !target || target == v || !mi::identify(target, false).id ||
        !compatible(target) || !compatible(v))
        return {};
    return {v, target};
}
bool claim(AudioDeviceID physical) {
    auto q = dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
    auto peer = xpc_connection_create_mach_service("local.displayvolumelab.Relay", q,
                                                   XPC_CONNECTION_MACH_SERVICE_PRIVILEGED);
    if (!peer)
        return false;
    struct Reply {
        dispatch_semaphore_t done = dispatch_semaphore_create(0);
        bool ok = false;
        ~Reply() { dispatch_release(done); }
    };
    auto reply = std::make_shared<Reply>();
    xpc_connection_set_event_handler(peer, ^(xpc_object_t) {});
    xpc_connection_activate(peer);
    auto request = xpc_dictionary_create_empty();
    xpc_dictionary_set_string(request, "op", "claimRoute");
    xpc_dictionary_set_uint64(request, "id", physical);
    xpc_connection_send_message_with_reply(peer, request, q, ^(xpc_object_t response) {
      reply->ok = xpc_get_type(response) == XPC_TYPE_DICTIONARY && xpc_dictionary_get_bool(response, "ok");
      dispatch_semaphore_signal(reply->done);
    });
    xpc_release(request);
    auto pending = dispatch_semaphore_wait(reply->done, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC));
    xpc_connection_cancel(peer);
    xpc_release(peer);
    return !pending && reply->ok;
}
bool setRole(UInt32 selector, AudioDeviceID from, Pair pair) {
    AudioObjectPropertyAddress a{selector, kAudioObjectPropertyScopeGlobal, 0};
    Boolean writable = false;
    if ((selector != mainRole && selector != alertRole) || AudioObjectIsPropertySettable(sys, &a, &writable) ||
        !writable || online() != pair || !foreground() || role(selector) != from ||
        (selector == alertRole && role(mainRole) != pair.output))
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
int apply(bool agent) {
    // The service can announce a new target before the HAL publishes its
    // device list. Back off quickly and stop even if publication fails.
    auto until = Clock::now() + 2500ms;
    auto delay = 10ms;
    do {
        if (!foreground())
            return 2;
        auto pair = online();
        if (pair.output) {
            Route before;
            if (before.main && before.alerts) {
                if (agent && !claim(pair.target))
                    return 0;
                if (before.main == pair.output)
                    return 0;
                if (Route{} != before || !setRole(mainRole, before.main, pair))
                    return 3;
                // A distinct alert device is intentional. Only move alerts
                // which followed the main role and have not already moved.
                if (before.alerts == before.main && role(alertRole) == before.alerts &&
                    !setRole(alertRole, before.alerts, pair) && role(alertRole) != pair.output)
                    return 4;
                return 0;
            }
        }
        std::this_thread::sleep_for(delay);
        delay = std::min(delay * 2, 200ms);
    } while (Clock::now() < until);
    return 2;
}
int report() {
    Pair pair = online();
    Route r;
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
        apply(true);
        // Drain events racing with RunAtLoad or a very quick reconnect.
    } while (Clock::now() < deadline &&
             !dispatch_semaphore_wait(event, dispatch_time(DISPATCH_TIME_NOW, 120 * NSEC_PER_MSEC)));
    return 0;
}
} // namespace
int main(int argc, const char **argv) {
    std::string_view mode = argc == 2 ? argv[1] : "";
    if (mode == "--agent")
        return agent();
    if (mode == "--check" || argc == 1)
        return report();
    if (mode == "--once") {
        int rc = apply(false);
        report();
        return rc;
    }
    std::fprintf(stderr, "Usage: DisplayWatch [--check | --once | --agent]\n");
    return 64;
}
