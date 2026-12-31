// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// HAL side. The audio thread only writes the preallocated ring. Lifecycle
// events and dispatch/XPC remain on the control side, including reconnects.
#pragma once
#include "Channel.h"
#include <dispatch/dispatch.h>
#include <new>
#include <IOKit/IOKitLib.h>
#include <notify.h>
namespace bridge {
inline link04::Channel *ch = nullptr;
inline std::atomic<bool> ready{false};
inline dispatch_queue_t queue = nullptr;
inline xpc_connection_t peer = nullptr;
inline xpc_object_t memory = nullptr;
inline void (*notify)(bool) = nullptr;
inline bool (*restore)(xpc_object_t) = nullptr;
inline bool available() { return ready.load(std::memory_order_acquire); }
inline void state(bool flag) {
    if (ready.exchange(flag) != flag && notify)
        notify(flag);
}
// All connection and IOKit transitions execute on queue. A normal exit
// after detach is different from an interrupted service during playback.
inline bool parked = false;
inline UInt64 lastMatch = 0;
inline void send(bool attach) {
    if (!peer || parked)
        return;
    auto msg = xpc_dictionary_create_empty();
    xpc_dictionary_set_string(msg, "op", attach ? "attach" : "wake");
    if (attach)
        xpc_dictionary_set_value(msg, "region", memory);
    xpc_connection_send_message(peer, msg);
    xpc_release(msg);
}
inline void sendGain() {
    if (!peer || parked || !ch || !ch->profile.load(std::memory_order_acquire))
        return;
    auto msg = xpc_dictionary_create_empty();
    xpc_dictionary_set_string(msg, "op", "gain");
    xpc_connection_send_message(peer, msg);
    xpc_release(msg);
}
// Only control changes come here. The audio path never schedules dispatch work.
// A wheel burst updates the shared scalars immediately but only needs one hint
// per window. Clear the pending flag before sending so the last step is kept.
inline void gainChanged() {
    static std::atomic<bool> pending{false};
    if (!queue || pending.exchange(true))
        return;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 20 * NSEC_PER_MSEC), queue, ^{
      pending = false;
      if (available())
          sendGain();
    });
}
inline void connect();
inline void resume() {
    if (!parked)
        return;
    parked = false;
    if (peer)
        send(true);
    else
        connect();
}
inline void request() {
    if (queue)
        dispatch_async(queue, ^{
          resume();
        });
}
inline bool drain(io_iterator_t it) {
    bool found = false;
    while (auto object = IOIteratorNext(it)) {
        found = true;
        IOObjectRelease(object);
    }
    return found;
}
inline void matching(void *, io_iterator_t it) {
    if (drain(it)) {
        lastMatch = mach_absolute_time();
        resume();
    }
}
inline void observe() {
    // Retain the iterators for the lifetime of the plug-in. No polling and
    // no Core Audio client calls. Only the service validates physical UIDs.
    static IONotificationPortRef port = IONotificationPortCreate(kIOMainPortDefault);
    if (!port)
        return;
    IONotificationPortSetDispatchQueue(port, queue);
    static io_iterator_t iterators[4]{};
    constexpr const char *classes[] = {"DCPAVAudioDriver", "DCPAVAudioInterfaceProxy", "IOAudioEngine",
                                       "IOUserAudioDevice"};
    UInt32 mask = 0;
    for (unsigned i = 0; i < 4; i++) {
        auto match = IOServiceMatching(classes[i]);
        if (match && IOServiceAddMatchingNotification(port, kIOFirstMatchNotification, match, matching,
                                                      nullptr, &iterators[i]) == KERN_SUCCESS) {
            mask |= 1u << i;
            if (drain(iterators[i]))
                mask |= 1u << (8 + i);
        }
    }
    ch->hooks = mask;
}
inline void connect() {
    if (peer || parked)
        return;
    auto c =
        xpc_connection_create_mach_service(link04::service, queue, XPC_CONNECTION_MACH_SERVICE_PRIVILEGED);
    if (!c)
        return;
    peer = c;
    xpc_connection_set_event_handler(c, ^(xpc_object_t e) {
      if (xpc_get_type(e) == XPC_TYPE_ERROR) {
          if (peer != c)
              return;
          state(false);
          if (e == XPC_ERROR_CONNECTION_INTERRUPTED) {
              if (parked)
                  return;
              dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 500 * NSEC_PER_MSEC), queue, ^{
                if (peer == c)
                    send(true);
              });
          } else {
              peer = nullptr;
              xpc_release(c);
              dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC), queue, ^{
                connect();
              });
          }
      } else if (peer == c && xpc_get_type(e) == XPC_TYPE_DICTIONARY &&
                 xpc_dictionary_get_uint64(e, "version") == link04::version) {
          if (xpc_dictionary_get_bool(e, "park")) {
              auto token = xpc_dictionary_get_uint64(e, "token");
              // A new display may have arrived between the final scan
              // and receipt of the sleep request. Ask for a fresh scan.
              if (lastMatch >= token) {
                  parked = false;
                  send(true);
                  return;
              }
              parked = true;
              state(false);
              auto ack = xpc_dictionary_create_empty();
              xpc_dictionary_set_string(ack, "op", "parked");
              xpc_dictionary_set_uint64(ack, "token", token);
              xpc_connection_send_message(c, ack);
              xpc_release(ack);
          } else {
              parked = false;
              if (!xpc_dictionary_get_bool(e, "available")) {
                  state(false);
                  return;
              }
              const auto profile = xpc_dictionary_get_uint64(e, "profile");
              if (!profile || !ch || !restore) {
                  state(false);
                  return;
              }
              // An availability update may repeat during device discovery.
              // Never replay a saved level over subsequent user adjustments.
              const bool changed = ch->profile.load(std::memory_order_acquire) != profile;
              if (changed && !restore(e)) {
                  state(false);
                  return;
              }
              state(true);
              if (changed)
                  sendGain();
          }
      }
    });
    xpc_connection_resume(c);
    send(true);
}
inline void initialize(void (*change)(bool), bool (*apply)(xpc_object_t)) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
      notify = change;
      restore = apply;
      void *p = mmap(nullptr, link04::bytes, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
      if (p == MAP_FAILED)
          return;
      memory = xpc_shmem_create(p, link04::bytes);
      if (!memory) {
          munmap(p, link04::bytes);
          return;
      }
      ch = new (p) link04::Channel{};
      queue = dispatch_queue_create("local.displayvolumelab.Bridge", DISPATCH_QUEUE_SERIAL);
      dispatch_async(queue, ^{
        observe();
        static int token;
        notify_register_dispatch("local.displayvolumelab.wake", &token, queue, ^(int) {
          resume();
        });
        connect();
      });
    });
}
inline void clients(UInt32 count) {
    if (ch)
        ch->clients.store(count, std::memory_order_release);
}
inline void running(bool value) {
    if (!ch)
        return;
    if (value && !ch->running.load(std::memory_order_acquire))
        ch->beginSession();
    ch->running.store(value ? 1u : 0u, std::memory_order_release);
    dispatch_async(queue, ^{
      send(false);
    });
}
inline void gain(const link04::GainSnapshot &v) {
    if (ch)
        ch->storeGain(v);
}
inline void late() {
    if (ch)
        ch->late.fetch_add(1, std::memory_order_relaxed);
}
inline void push(const float *data, UInt32 frames) {
    if (available() && ch)
        ch->store(data, frames);
}
inline CFStringRef copyStatus() {
    if (ch) {
        ch->requestDiagnostics();
        return ch->status(available());
    }
    return CFStringCreateCopy(nullptr, CFSTR("version=1.0.0,available=no,published=no,error=noMemory"));
}
} // namespace bridge
