// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// One-shot, unprivileged GUI client. Never changes the system output. The
// relay validates the caller and resolves the Core Audio ID independently.
#import <Foundation/Foundation.h>
#include "Preferences.h"
#include <charconv>
#include <cstdio>
#include <cstring>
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

NSString *incompatibility(const mi::Candidate &display, std::span<const mi::Candidate> devices) {
    if (!display.id || !setup::validUID(display.uid))
        return @"无法读取设备标识，请重新连接显示器。";
    if (!setup::unique(devices, [&](std::string_view uid) { return uid == display.uid; }))
        return @"多个输出具有相同的设备标识，请只保留目标显示器后刷新。";
    UInt32 alive = 0, frames = 0;
    Float64 rate = 0;
    if (!mi::read(display.id, kAudioDevicePropertyDeviceIsAlive, alive) || !alive)
        return @"显示器音频未就绪，请检查连接后刷新。";
    if (!mi::read(display.id, kAudioDevicePropertyNominalSampleRate, rate) || !std::isfinite(rate) ||
        std::abs(rate - 48000.) >= 1.)
        return @"请在「音频 MIDI 设置」中将输出采样率调至 48,000 Hz。";
    if (!mi::supportsStereo(display.id))
        return @"请在「音频 MIDI 设置」中选择双声道输出。仅支持单流双声道浮点格式。";
    if (!mi::read(display.id, kAudioDevicePropertyBufferFrameSize, frames) || !frames || frames > 2048)
        return @"设备缓冲不可用或超过 2048 帧。请检查音频应用的缓冲设置。";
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

xpc_object_t send(const mi::Candidate *target, UInt32 mode, bool standby, int autoSwitch) {
    auto queue = dispatch_queue_create("local.displayvolumelab.Settings.reply", DISPATCH_QUEUE_SERIAL);
    auto connection =
        xpc_connection_create_mach_service(service, queue, XPC_CONNECTION_MACH_SERVICE_PRIVILEGED);
    if (!connection)
        return nil;
    auto message = xpc_dictionary_create_empty();
    xpc_dictionary_set_string(message, "op", standby ? "standby" : target ? "apply" : "list");
    if (target) {
        // Omit "id" deliberately. Older relays reject this request rather than
        // silently ignoring a user's choice to disable automatic switching.
        setup::describe(message, target->uid);
        xpc_dictionary_set_uint64(message, "mode", mode);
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

int list(xpc_object_t response) {
    if (!xpc_dictionary_get_value(response, "configured"))
        return fail(@"转发服务版本过旧，请完整安装 0.5.2 或更新版本，重启 Mac 后刷新。");
    auto devices = mi::displayDevices(true);
    const auto selectedID = setup::resolve(devices, response);
    const auto mode = xpc_dictionary_get_uint64(response, "mode");
    auto choices = [NSMutableArray array];
    for (const auto &device : devices) {
        NSString *reason = incompatibility(device, devices);
        // Never send, print or serialize the hardware UID.
        NSString *name = [[NSString alloc] initWithBytes:device.name.data()
                                                  length:device.name.size()
                                                encoding:NSUTF8StringEncoding];
        [choices addObject:@{
            @"id" : @(device.id),
            @"transport" : device.transport == kAudioDeviceTransportTypeHDMI ? @"HDMI" : @"DisplayPort",
            @"name" : name ?: @"",
            @"compatible" : @(reason.length == 0),
            @"reason" : reason,
            @"selected" : @(selectedID == device.id)
        }];
    }
    NSDictionary *snapshot = @{
        @"devices" : choices,
        @"mode" : @(mode),
        @"configured" : @(xpc_dictionary_get_bool(response, "configured")),
        @"autoSwitch" : @(xpc_dictionary_get_bool(response, "autoSwitch")),
        @"driverReady" : @(xpc_dictionary_get_bool(response, "driverReady")),
        @"playing" : @(xpc_dictionary_get_bool(response, "playing")),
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
        if (argc == 2 && !strcmp(argv[1], "wake")) {
            return notify_post("local.displayvolumelab.wake") == NOTIFY_STATUS_OK ? 0 : 1;
        }
        const bool standby = argc == 2 && !strcmp(argv[1], "standby");
        const bool apply = (argc == 4 || argc == 5) && std::strcmp(argv[1], "apply") == 0;
        const bool query = argc == 2 && std::strcmp(argv[1], "list") == 0;
        UInt32 target = 0, mode = 0, automatic = 0;
        if ((!query && !apply && !standby) ||
            (apply && (!parseNumber(argv[2], target) || !target || !parseNumber(argv[3], mode) ||
                       !setup::allowedMode(mode) ||
                       (argc == 5 && (!parseNumber(argv[4], automatic) || automatic > 1)))))
            return fail(@"用法  displayctl list  或  displayctl apply <设备编号> <0|128|256> [0|1]", 64);
        mi::Candidate selected;
        if (apply) {
            auto devices = mi::displayDevices(true);
            for (const auto &device : devices)
                if (device.id == target) {
                    auto reason = incompatibility(device, devices);
                    if (reason.length)
                        return fail(reason);
                    selected = device;
                    break;
                }
            if (!selected.id)
                return fail(@"没有找到所选显示器。请检查连接后刷新。");
        }
        auto reply = send(apply ? &selected : nullptr, mode, standby, argc == 5 ? int(automatic) : -1);
        if (!reply)
            return fail(@"音频转发服务响应超时，请刷新后确认当前设置。");
        if (xpc_get_type(reply) != XPC_TYPE_DICTIONARY)
            return fail(@"无法连接音频转发服务。请确认已完整安装 Display Volume Lab。");
        if (standby && !xpc_dictionary_get_bool(reply, "ok"))
            return fail(@"请先切换到其他音频输出，等待播放完全停止。");
        if (!xpc_dictionary_get_bool(reply, "ok"))
            return fail(textField(reply, "error", @"服务拒绝了请求，请检查音频服务状态和当前登录用户。"));
        return query ? list(reply) : 0;
    }
}
