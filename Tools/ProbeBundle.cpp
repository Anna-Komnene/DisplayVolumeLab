// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Experimental Display Volume Lab diagnostics with a separate target identity.
// Test a trusted local build in this process. Never install, write a property or start I/O.
#include <CoreAudio/AudioServerPlugIn.h>
#include <CoreAudio/AudioHardware.h>
#include <CoreFoundation/CoreFoundation.h>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <unistd.h>

#if defined(LINKED_PROBE)
// Test a local source build as part of this executable. The dynamic bundle,
// signature and host loading policy are deliberately outside this check.
extern "C" void *DisplayVolumeLab_Create(CFAllocatorRef, CFUUIDRef);
#endif

namespace {
using Host = AudioServerPlugInHostRef;
AudioServerPlugInDriverRef driver = nullptr;

[[noreturn]] void finish(int code, const char *text) {
    std::fprintf(code ? stderr : stdout, "%s\n", text);
    std::fflush(nullptr);
    // Initialize registers asynchronous listeners. Keep the bundle and host alive until process exit.
    std::_Exit(code);
}
#define CHECK(expr)                                                                                          \
    do {                                                                                                     \
        if (!(expr))                                                                                         \
            finish(1, "FAILED: " #expr);                                                                     \
    } while (false)

} // namespace

int main(int argc, char **argv) {
#if defined(LINKED_PROBE)
    (void)argv;
    if (argc != 1)
        finish(2, "Usage: probe-linked");
    std::puts("Source-linked test only. No installed or dynamic plug-in is loaded.");
    auto unknown =
        static_cast<AudioServerPlugInDriverRef>(DisplayVolumeLab_Create(nullptr, kAudioServerPlugInTypeUUID));
#else
    if (argc != 2 || argv[1][0] != '/')
        finish(2, "Usage: ProbeBundle /absolute/path/to/Name.driver");
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(nullptr, reinterpret_cast<const UInt8 *>(argv[1]),
                                                           std::strlen(argv[1]), true);
    CHECK(url);
    auto plugin = CFPlugInCreate(nullptr, url);
    CHECK(plugin);
    CFErrorRef loadError = nullptr;
    if (!CFBundleLoadExecutableAndReturnError(CFPlugInGetBundle(plugin), &loadError)) {
        if (loadError)
            CFShow(loadError);
        finish(4,
               "Dynamic loading failed. Check signing and macOS policy. The linked test covers source only.");
    }
    auto factories = CFPlugInFindFactoriesForPlugInTypeInPlugIn(kAudioServerPlugInTypeUUID, plugin);
    CHECK(factories && CFArrayGetCount(factories) == 1);
    auto factory = static_cast<CFUUIDRef>(CFArrayGetValueAtIndex(factories, 0));
    auto unknown = static_cast<AudioServerPlugInDriverRef>(
        CFPlugInInstanceCreate(nullptr, factory, kAudioServerPlugInTypeUUID));
#endif
    CHECK(unknown && *unknown);
    void *api = nullptr;
    CHECK((*unknown)->QueryInterface(unknown, CFUUIDGetUUIDBytes(kAudioServerPlugInDriverInterfaceUUID),
                                     &api) == S_OK);
    driver = static_cast<AudioServerPlugInDriverRef>(api);
    CHECK(driver && *driver);
    (*unknown)->Release(unknown);
    finish(0,"PASS dynamic loading, factory creation and driver interface. No hardware I/O.");
}
