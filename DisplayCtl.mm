// SPDX-License-Identifier: Apache-2.0
// One-shot, unprivileged GUI client. Never changes the system output. The
// relay validates the caller and resolves the Core Audio ID independently.
#import <Foundation/Foundation.h>
#include "MiTarget.h"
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

bool compatible(const mi::Candidate &display) {
    UInt32 alive = 0, frames = 0;
    Float64 rate = 0;
    return display.id && !display.uid.empty() && !display.name.empty() &&
           mi::allowedTransport(display.transport, mi::Transport::Either) &&
           mi::read(display.id, kAudioDevicePropertyDeviceIsAlive, alive) && alive &&
           mi::read(display.id, kAudioDevicePropertyNominalSampleRate, rate) &&
           std::abs(rate - 48000.) < 1. &&
           mi::read(display.id, kAudioDevicePropertyBufferFrameSize, frames) && frames && frames <= 2048 &&
           mi::supportsStereo(display.id);
}

int fail(NSString *message, int code = 1) {
    std::fprintf(stderr, "%s\n", message.UTF8String);
    return code;
}

NSString *textField(xpc_object_t object, const char *name, NSString *fallback) {
    auto bytes = xpc_dictionary_get_string(object, name);
    return bytes && *bytes ? [NSString stringWithUTF8String:bytes] ?: fallback : fallback;
}

xpc_object_t send(bool apply, UInt32 target, UInt32 mode, bool standby) {
    auto queue = dispatch_queue_create("local.displayvolumelab.Settings.reply", DISPATCH_QUEUE_SERIAL);
    auto connection =
        xpc_connection_create_mach_service(service, queue, XPC_CONNECTION_MACH_SERVICE_PRIVILEGED);
    if (!connection)
        return nil;
    auto message = xpc_dictionary_create_empty();
    xpc_dictionary_set_string(message, "op", standby ? "standby" : apply ? "apply" : "list");
    if (apply) {
        xpc_dictionary_set_uint64(message, "id", target);
        xpc_dictionary_set_uint64(message, "mode", mode);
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
    const auto selectedID = xpc_dictionary_get_uint64(response, "id");
    const auto mode = xpc_dictionary_get_uint64(response, "mode");
    auto choices = [NSMutableArray array];
    for (const auto &device : mi::displayDevices(true)) {
        // Never send, print or serialize the hardware UID.
        NSString *name = [[NSString alloc] initWithBytes:device.name.data()
                                                  length:device.name.size()
                                                encoding:NSUTF8StringEncoding];
        [choices addObject:@{
            @"id" : @(device.id),
            @"transport" : device.transport == kAudioDeviceTransportTypeHDMI ? @"HDMI" : @"DisplayPort",
            @"name" : name ?: @"",
            @"compatible" : @(compatible(device)),
            @"selected" : @(selectedID == device.id)
        }];
    }
    NSDictionary *snapshot = @{
        @"devices" : choices,
        @"mode" : @(mode),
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
        const bool apply = argc == 4 && std::strcmp(argv[1], "apply") == 0;
        const bool query = argc == 2 && std::strcmp(argv[1], "list") == 0;
        UInt32 target = 0, mode = 0;
        if ((!query && !apply && !standby) ||
            (apply && (!parseNumber(argv[2], target) || !target || !parseNumber(argv[3], mode) ||
                       (mode != 0 && mode != 128 && mode != 256))))
            return fail(@"用法  displayctl list  或  displayctl apply <设备编号> <0|128|256>", 64);
        if (apply) {
            bool available = false;
            for (const auto &device : mi::displayDevices(true)) {
                if (device.id == target && compatible(device))
                    available = true;
            }
            if (!available)
                return fail(@"没有找到可用的目标设备。请检查连接，并确认音频格式为 48 kHz 双声道。");
        }
        auto reply = send(apply, target, mode, standby);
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
