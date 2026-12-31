// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// One-shot, unprivileged GUI client. Never changes the system output. The
// relay validates the caller and resolves the Core Audio ID independently.
#import <Foundation/Foundation.h>
#include "WindowIdentity.h"
#include "NativeVolume.h"
#include <charconv>
#include <cstdio>
#include <cstring>
#include <optional>
#include <dispatch/dispatch.h>
#include <xpc/xpc.h>
#include <notify.h>

namespace {
constexpr const char *service = "local.displayvolumelab.Relay";

bool parseNumber(const char *argument, UInt32 &value) {
    auto end = argument + std::strlen(argument);
    auto result = std::from_chars(argument, end, value, 10);
    return result.ec == std::errc{} && result.ptr == end;
}

NSString *incompatibility(const mi::Candidate &display, std::span<const mi::Candidate> devices,
                            mi::VolumeSupport support) {
    if (!display.id || !setup::validUID(display.uid))
        return @"无法读取设备标识，请重新连接显示器。";
    if (!setup::unique(devices, [&](std::string_view uid) { return uid == display.uid; }))
        return @"多个输出具有相同的设备标识，请只保留目标显示器后刷新。";
    UInt32 alive = 0;
    Float64 rate = 0;
    if (!mi::read(display.id, kAudioDevicePropertyDeviceIsAlive, alive) || !alive)
        return @"显示器音频未就绪，请检查连接后刷新。";
    if (support == mi::VolumeSupport::native)
        return @"macOS 已支持这台显示器的音量调节。";
    if (support != mi::VolumeSupport::fixed)
        return @"暂时无法确认显示器的音量功能，请稍后重试。";
    if (!mi::read(display.id, kAudioDevicePropertyNominalSampleRate, rate) || !std::isfinite(rate) ||
        std::abs(rate - 48000.) >= 1.)
        return @"请在「音频 MIDI 设置」中将输出采样率调至 48,000 Hz。";
    if (!mi::supportsStereo(display.id))
        return @"请在「音频 MIDI 设置」中选择双声道输出。仅支持单流双声道浮点格式。";
    if (!mi::supportedBuffer(display.id))
        return @"请退出正在使用这台显示器的音频应用，再重新检测。";
    return @"";
}

int fail(NSString *message, int code = 1) {
    std::fprintf(stderr, "%s\n", message.UTF8String);
    return code;
}

NSString *textField(xpc_object_t object, const char *name, NSString *fallback) {
    auto bytes = xpc_dictionary_get_string(object, name);
    return bytes && *bytes ? [NSString stringWithUTF8String:bytes] ?: fallback : fallback;
}

struct Options {
    UInt32 policy = 0, protect = 0, cap = 0;
    std::optional<bool> ultra; // Missing on pre-0.6.2 commands. Preserve the stored choice.
    setup::Challenge session{};
};

bool challenge(xpc_object_t reply, setup::Challenge &salt) {
    if (!reply || xpc_get_type(reply) != XPC_TYPE_DICTIONARY || !xpc_dictionary_get_bool(reply, "ok"))
        return false;
    size_t n = 0;
    auto data = xpc_dictionary_get_data(reply, "session", &n);
    if (!data || n != salt.size())
        return false;
    std::memcpy(salt.data(), data, n);
    return true;
}

xpc_object_t send(const mi::Candidate *target, UInt32 mode, bool standby, int autoSwitch,
                  const Options *options = nullptr) {
    auto queue = dispatch_queue_create("local.displayvolumelab.Settings.reply", DISPATCH_QUEUE_SERIAL);
    auto connection =
        xpc_connection_create_mach_service(service, queue, XPC_CONNECTION_MACH_SERVICE_PRIVILEGED);
    if (!connection)
        return nil;
    auto message = xpc_dictionary_create_empty();
    xpc_dictionary_set_string(message, "op", standby ? "standby" : options ? "applyProfile" : target ? "apply" : "list");
    if (target) {
        // Omit "id" deliberately. Older relays reject this request rather than
        // silently ignoring a user's choice to disable automatic switching.
        setup::describe(message, target->uid);
        xpc_dictionary_set_uint64(message, "mode", mode);
        if (options) {
            xpc_dictionary_set_uint64(message, "policy", options->policy);
            xpc_dictionary_set_bool(message, "protect", options->protect);
            xpc_dictionary_set_uint64(message, "cap", options->cap);
            if (options->ultra.has_value())
                xpc_dictionary_set_bool(message, "ultra", *options->ultra);
            xpc_dictionary_set_data(message, "session", options->session.data(), options->session.size());
        }
        if (autoSwitch >= 0)
            xpc_dictionary_set_bool(message, "autoSwitch", autoSwitch != 0);
    }
    auto signal = dispatch_semaphore_create(0);
    __block xpc_object_t response = nil;
    xpc_connection_set_event_handler(connection, ^(xpc_object_t){
                                     });
    xpc_connection_activate(connection);
    xpc_connection_send_message_with_reply(connection, message, queue, ^(xpc_object_t result) {
      response = result;
      dispatch_semaphore_signal(signal);
    });
    long pending = dispatch_semaphore_wait(signal, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC));
    xpc_connection_cancel(connection);
    if (pending)
        return nil;
    return response;
}

int list(xpc_object_t response, std::optional<setup::Challenge> window) {
    setup::Challenge salt;
    auto saved = xpc_dictionary_get_array(response, "profiles");
    if (!challenge(response, salt) || !saved || !xpc_dictionary_get_value(response, "configured") ||
        !xpc_dictionary_get_bool(response, "nativeGuard"))
        return fail(@"转发服务版本过旧，请重新安装 Display Volume，重启 Mac 后再试。");
    const setup::WindowIdentity identity(salt, window);
    auto devices = mi::displayDevices(true);
    const auto selectedID = setup::resolve(devices, response);
    const auto mode = xpc_dictionary_get_uint64(response, "mode");
    auto choices = [NSMutableArray array];
    for (const auto &device : devices) {
        const auto support = mi::volumeSupport(device.id);
        NSString *reason = incompatibility(device, devices, support);
        // Never send, print or serialize the hardware UID.
        NSString *name = [[NSString alloc] initWithBytes:device.name.data()
                                                  length:device.name.size()
                                                encoding:NSUTF8StringEncoding];
        const auto key = identity.selectionKey(device.uid);
        const auto presetKey = identity.presetKey(device.uid);
        xpc_object_t preset = nullptr;
        for (size_t i = 0; i < xpc_array_get_count(saved); ++i) {
            auto entry = xpc_array_get_dictionary(saved, i);
            const char *savedKey = entry ? xpc_dictionary_get_string(entry, "key") : nullptr;
            if (savedKey && presetKey == savedKey) {
                preset = entry;
                break;
            }
        }
        auto ultra = preset ? xpc_dictionary_get_value(preset, "ultra") : nullptr;
        if (ultra && xpc_get_type(ultra) != XPC_TYPE_BOOL)
            return fail(@"启动方式无效，请检查转发服务版本。");
        // A missing XPC double is NaN, which NSJSONSerialization rejects with an exception.
        const double volume = preset ? xpc_dictionary_get_double(preset, "volume") : .25;
        if (!std::isfinite(volume) || volume < 0 || volume > 1)
            return fail(@"预设音量无效，请刷新后重试。");
        [choices addObject:@{
            @"key" : [NSString stringWithUTF8String:key.c_str()],
            @"remembered" : @(preset != nullptr),
            @"policy" : @(preset ? xpc_dictionary_get_uint64(preset, "policy") : 1),
            @"protect" : @YES,
            @"cap" : @(preset ? xpc_dictionary_get_uint64(preset, "cap") : 100),
            @"mode" : @(preset ? xpc_dictionary_get_uint64(preset, "mode") : 128),
            @"ultra" : @(ultra && xpc_bool_get_value(ultra)),
            @"volume" : @(volume),
            @"muted" : @(preset && xpc_dictionary_get_bool(preset, "muted")),
            @"id" : @(device.id),
            @"transport" : device.transport == kAudioDeviceTransportTypeHDMI ? @"HDMI" : @"DisplayPort",
            @"name" : name ?: @"",
            @"compatible" : @(reason.length == 0),
            @"nativeVolume" : @(support == mi::VolumeSupport::native),
            @"volumeSupport" : support == mi::VolumeSupport::fixed ? @"fixed" :
                               support == mi::VolumeSupport::native ? @"native" : @"unknown",
            @"reason" : reason,
            @"selected" : @(selectedID == device.id)
        }];
    }
    NSDictionary *snapshot = @{
        @"devices" : choices,
        @"challenge" : [NSString stringWithUTF8String:setup::hex(identity.window).c_str()],
        @"relayID" : @(xpc_dictionary_get_uint64(response, "id")),
        @"mode" : @(mode),
        @"configured" : @(xpc_dictionary_get_bool(response, "configured")),
        @"autoSwitch" : @(xpc_dictionary_get_bool(response, "autoSwitch")),
        @"driverReady" : @(xpc_dictionary_get_bool(response, "driverReady")),
        @"playing" : @(xpc_dictionary_get_bool(response, "playing")),
        @"preferencesUnavailable" : @(xpc_dictionary_get_bool(response, "preferencesUnavailable")),
        @"volumeSaveFailed" : @(xpc_dictionary_get_bool(response, "volumeSaveFailed")),
        @"outputError" : @(xpc_dictionary_get_int64(response, "outputError")),
        @"status" : textField(response, "status", @"音频转发服务已连接")
    };
    auto data = [NSJSONSerialization dataWithJSONObject:snapshot options:0 error:nil];
    if (!data || std::fwrite(data.bytes, 1, data.length, stdout) != data.length || std::putchar('\n') == EOF)
        return fail(@"无法生成设备列表。");
    return 0;
}
} // namespace

int main(int argc, const char **argv) {
    @autoreleasepool {
        // CLI callers without --window retain the original session-scoped keys.
        std::optional<setup::Challenge> window;
        if (argc >= 2 && !std::strcmp(argv[1], "--window")) {
            if (argc < 4 || !(window = setup::WindowIdentity::parse(argv[2])))
                return fail(@"窗口标识无效，请重新打开应用。", 64);
            argc -= 2;
            argv += 2;
        }
        if (argc == 2 && !strcmp(argv[1], "wake")) {
            return notify_post("local.displayvolumelab.wake") == NOTIFY_STATUS_OK ? 0 : 1;
        }
        const bool standby = argc == 2 && !strcmp(argv[1], "standby");
        const bool apply = (argc == 4 || argc == 5) && std::strcmp(argv[1], "apply") == 0;
        const bool query = argc == 2 && std::strcmp(argv[1], "list") == 0;
        UInt32 target = 0, mode = 0, automatic = 0;
        const bool byKey = (argc == 7 || argc == 8) && !std::strcmp(argv[1], "apply-key");
        Options opts;
        if ((!query && !apply && !standby && !byKey) ||
            (byKey && (std::strlen(argv[2]) != 64 || !parseNumber(argv[3], mode) ||
                       !parseNumber(argv[4], opts.policy) || !parseNumber(argv[5], opts.protect) ||
                       opts.protect > 1 || !parseNumber(argv[6], opts.cap) ||
                       (argc == 8 && std::strcmp(argv[7], "0") && std::strcmp(argv[7], "1")) ||
                       !setup::options(mode, opts.policy, opts.cap))) ||
            (apply && (!parseNumber(argv[2], target) || !target || !parseNumber(argv[3], mode) ||
                       !setup::allowedMode(mode) ||
                       (argc == 5 && (!parseNumber(argv[4], automatic) || automatic > 1)))))
            return fail(@"用法  displayctl list\n"
                        @"      displayctl apply <设备编号> <0|128|256> [0|1]\n"
                        @"      displayctl apply-key <key> <缓冲> <策略> <耳机保护> <上限> [超低延迟 0|1]", 64);
        mi::Candidate selected;
        if (apply || byKey) {
            auto state = send(nullptr, 0, false, -1);
            if (!state || xpc_get_type(state) != XPC_TYPE_DICTIONARY || !xpc_dictionary_get_bool(state, "nativeGuard"))
                return fail(@"请重新安装 Display Volume 并重启 Mac。");
            if (byKey) {
                if (!challenge(state, opts.session))
                    return fail(@"服务未就绪，请重新检测。");
                if (argc == 8) {
                    // Avoid partially applying a profile on an older relay that ignores ultra.
                    auto supported = xpc_dictionary_get_value(state, "ultra");
                    if (!supported || xpc_get_type(supported) != XPC_TYPE_BOOL)
                        return fail(@"转发服务不支持启动方式，请完整更新后重启 Mac。");
                    opts.ultra = argv[7][0] == '1';
                }
            }
            auto devices = mi::displayDevices(true);
            if (byKey) {
                target = setup::WindowIdentity(opts.session, window).resolveSelection(devices, argv[2]);
            }
            for (const auto &device : devices)
                if (device.id == target) {
                    auto reason = incompatibility(device, devices, mi::volumeSupport(device.id));
                    if (reason.length)
                        return fail(reason);
                    selected = device;
                    break;
                }
            if (!selected.id)
                return fail(@"没有找到所选显示器。请检查连接后刷新。");
        }
        auto reply = send((apply || byKey) ? &selected : nullptr, mode, standby,
                          argc == 5 ? int(automatic) : -1, byKey ? &opts : nullptr);
        if (!reply)
            return fail(@"音频转发服务响应超时，请刷新后确认当前设置。");
        if (xpc_get_type(reply) != XPC_TYPE_DICTIONARY)
            return fail(@"无法连接音频转发服务。请确认已完整安装 Display Volume。");
        if (standby && !xpc_dictionary_get_bool(reply, "ok"))
            return fail(@"请先切换到其他音频输出，等待播放完全停止。");
        if (!xpc_dictionary_get_bool(reply, "ok"))
            return fail(textField(reply, "error", @"服务拒绝了请求，请检查音频服务状态和当前登录用户。"));
        return query ? list(reply, window) : 0;
    }
}
