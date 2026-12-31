// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// One-shot control clients only. Core Audio object numbers need not agree
// across processes after the audio server restarts. Resolve the relay's saved
// display in this client's own device list using the existing setup protocol.
#pragma once
#include "Preferences.h"
#include <dispatch/dispatch.h>
#include <memory>
#include <string_view>

namespace setup {
// Versions with the expected diagnostic field names and counters.
inline constexpr bool diagnosticVersion(std::string_view version) {
    if (version.size() < 5 || version[3] != '.')
        return false;
    const bool legacy = version.starts_with("0.") && version[2] >= '4' && version[2] <= '9';
    return (legacy || version.starts_with("1.0.")) &&
           version.find_first_not_of("0123456789", 4) == std::string_view::npos;
}

struct TargetBinding {
    AudioDeviceID remote = 0, local = 0;

    AudioDeviceID forRelay(AudioDeviceID id) const { return id && id == remote ? local : 0; }
};

inline TargetBinding bindDisplay(AudioDeviceID remote, std::span<const mi::Candidate> devices,
                                 xpc_object_t reply) {
    if (!remote || !reply || xpc_get_type(reply) != XPC_TYPE_DICTIONARY ||
        !xpc_dictionary_get_bool(reply, "ok") || !xpc_dictionary_get_bool(reply, "driverReady") ||
        xpc_dictionary_get_uint64(reply, "id") != remote)
        return {};
    auto local = resolve(devices, reply);
    return local ? TargetBinding{remote, local} : TargetBinding{};
}

// A late reply owns its semaphore and payload until the block has finished.
struct TargetReply {
    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    xpc_object_t value = nullptr;
    ~TargetReply() {
        if (value)
            xpc_release(value);
        dispatch_release(done);
    }
};

inline std::shared_ptr<TargetReply> requestTarget(AudioDeviceID claim = 0) {
    auto q = dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0);
    auto peer = xpc_connection_create_mach_service("local.displayvolumelab.Relay", q,
                                                   XPC_CONNECTION_MACH_SERVICE_PRIVILEGED);
    if (!peer)
        return {};
    auto result = std::make_shared<TargetReply>();
    xpc_connection_set_event_handler(peer, ^(xpc_object_t) {});
    xpc_connection_activate(peer);
    auto request = xpc_dictionary_create_empty();
    xpc_dictionary_set_string(request, "op", claim ? "claimRoute" : "list");
    if (claim)
        xpc_dictionary_set_uint64(request, "id", claim);
    xpc_connection_send_message_with_reply(peer, request, q, ^(xpc_object_t reply) {
      if (xpc_get_type(reply) == XPC_TYPE_DICTIONARY)
          result->value = xpc_retain(reply);
      dispatch_semaphore_signal(result->done);
    });
    xpc_release(request);
    auto pending = dispatch_semaphore_wait(result->done, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC));
    xpc_connection_cancel(peer);
    xpc_release(peer);
    if (pending || !result->value)
        return {};
    return result;
}

inline TargetBinding currentTarget(AudioDeviceID remote) {
    if (!remote)
        return {};
    auto reply = requestTarget();
    if (!reply)
        return {};
    return bindDisplay(remote, mi::displayDevices(true), reply->value);
}

// A diagnostic run is bound to its initial device. Never send another XPC
// request from the sampling loop, or silently change targets mid-measurement.
inline AudioDeviceID diagnosticTarget(std::string_view version, AudioDeviceID remote) {
    if (!remote || version.starts_with("0.4.") || version == "0.5.0")
        return remote;
    static const TargetBinding binding = currentTarget(remote);
    return binding.forRelay(remote);
}
} // namespace setup
