// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Local serialization and XPC dictionary tests only. No device enumeration,
// contact with a running service or changes to on-disk preferences.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "ClientTarget.h"
#include <cassert>
#include <cstdio>

using namespace setup;
namespace {
template <class T> Preference readBytes(const T &p) {
    return decode({reinterpret_cast<const unsigned char *>(&p), sizeof p});
}
} // namespace

int main() {
    static_assert(diagnosticVersion("1.0.0") && diagnosticVersion("1.0.11"));
    static_assert(!diagnosticVersion("1.0.") && !diagnosticVersion("1.0.0-rc") &&
                  !diagnosticVersion("1.1.0") && !diagnosticVersion("2.0.0"));
    static_assert(diagnosticVersion("0.9.0") && diagnosticVersion("0.8.0") && diagnosticVersion("0.7.0") &&
                  diagnosticVersion("0.6.2") && diagnosticVersion("0.5.0") && diagnosticVersion("0.4.10"));
    static_assert(!diagnosticVersion("") && !diagnosticVersion("0.7.") &&
                  !diagnosticVersion("0.7.x") && !diagnosticVersion("0.10.0"));
    std::array<mi::Candidate, 2> screens{{{31, kAudioDeviceTransportTypeHDMI, "Mi Monitor", "test-one"},
                                          {41, kAudioDeviceTransportTypeHDMI, "Mi Monitor", "test-two"}}};
    const Preference clean{};
    assert(clean.mode == 0 && clean.autoSwitch && !clean.configured());
    assert(!saved(screens, clean) && !saved({}, clean) && !mayRoute(clean, 31, 0));

    struct Legacy {
        UInt32 format = Preference::legacy, mode = 128;
        char uid[1024] = "test-two";
    };
    auto migrated = readBytes(Legacy{});
    assert(migrated.configured() && migrated.format == Preference::current);
    assert(migrated.mode == 128 && migrated.autoSwitch == 1);
    assert(saved(screens, migrated) == 41 && !saved({}, migrated));
    assert(!mayRoute(migrated, 0, 0) && !mayRoute(migrated, 41, 41) && mayRoute(migrated, 41, 0));
    migrated.autoSwitch = 0;
    auto user = readBytes(migrated);
    assert(user.configured() && !user.autoSwitch && !mayRoute(user, 41, 0));
    assert(saved(screens, user) == 41 && !saved({screens.data(), 1}, user));
    for (UInt32 n : {0U, 128U, 256U}) {
        user.mode = n;
        assert(readBytes(user).configured() && readBytes(user).mode == n);
    }
    auto malformed = user;
    malformed.mode = 64;
    assert(!readBytes(malformed).configured());
    malformed = user;
    malformed.autoSwitch = 2;
    assert(!readBytes(malformed).configured());
    malformed = user;
    malformed.format = Preference::legacy;
    assert(!readBytes(malformed).configured());
    malformed = user;
    malformed.uid[99] = 'x';
    assert(!readBytes(malformed).configured());
    std::memset(malformed.uid, 'x', sizeof malformed.uid);
    assert(!readBytes(malformed).configured());
    assert(!decode({}).configured());
    std::array<unsigned char, sizeof(Preference) + 1> bytes{};
    std::memcpy(bytes.data(), &user, sizeof user);
    assert(!decode(bytes).configured());
    for (size_t n = 0; n < sizeof user; n++)
        assert(!decode({bytes.data(), n}).configured());
    assert(!validUID("") && !validUID(std::string_view("x\0y", 3)));
    assert(!validUID(std::string(1024, 'a')) && validUID(std::string(1023, 'a')));

    auto msg = xpc_dictionary_create_empty();
    xpc_dictionary_set_uint64(msg, "id", screens[0].id);
    assert(!resolve(screens, msg));
    describe(msg, screens[1].uid);
    assert(resolve(screens, msg) == 41 && !resolve({}, msg));
    // An old ID now names the other monitor. Only the UID may decide.
    screens[0].id = 41;
    screens[1].id = 57;
    assert(resolve(screens, msg) == 57 && saved(screens, user) == 57);
    // The relay's ID has been reused by another device in the client.
    xpc_dictionary_set_uint64(msg, "id", 41);
    xpc_dictionary_set_bool(msg, "ok", true);
    assert(!bindDisplay(41, screens, msg).local);
    xpc_dictionary_set_bool(msg, "driverReady", true);
    auto binding = bindDisplay(41, screens, msg);
    assert(binding.remote == 41 && binding.local == 57);
    assert(binding.forRelay(41) == 57 && !binding.forRelay(57));
    assert(!bindDisplay(57, screens, msg).local && !bindDisplay(41, {}, msg).local);
    assert(!resolve({screens.data(), 1}, msg));
    screens[0].uid = screens[1].uid;
    assert(!resolve(screens, msg) && !saved(screens, user));
    assert(!bindDisplay(41, screens, msg).local);
    screens[0].uid.clear();
    assert(resolve(screens, msg) == 57);
    xpc_dictionary_set_data(msg, "displayKey", "test", 4);
    assert(!resolve(screens, msg));
    xpc_release(msg);
    std::puts("PASS first launch, old/new settings, switch opt-out, malformed settings, UID and ID reuse.");
}
