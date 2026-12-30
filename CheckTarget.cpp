// SPDX-License-Identifier: Apache-2.0
// Read-only output discovery, expanded from the Mi Monitor diagnostic.
#include "MiTarget.h"
#include <cstdio>
#include <cstring>
#include <chrono>
#include <thread>

// Keep each result on one line. Quote strings so they can be copied into C++ config.
static std::string quoted(std::string_view text) {
    std::string result = "\"";
    for (unsigned char byte : text) {
        if (byte == '\\' || byte == '"')
            result += '\\';
        if (byte < 0x20 || byte == 0x7f) {
            char digits[5] = {};
            std::snprintf(digits, sizeof(digits), "\\%03o", unsigned(byte));
            result += digits;
        } else {
            result += static_cast<char>(byte);
        }
    }
    return result + '"';
}

int main(int argc, char **argv) {
    const bool showUIDs = argc == 2 && !std::strcmp(argv[1], "--show-uids");
    if (argc != 1 && !showUIDs) {
        std::puts("Usage: check-output [--show-uids]\nThe default output omits unique device IDs. Keep UIDs "
                  "private.");
        return argc == 2 && !std::strcmp(argv[1], "--help") ? 0 : 64;
    }
    if (showUIDs)
        std::fputs("Private UID display enabled. Do not share this output.\n", stderr);
    auto devices = mi::displayDevices(showUIDs);
    // HAL can briefly return an empty list after changing the physical format.
    for (int delay : {100, 300, 600}) {
        if (!devices.empty()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(delay));
        devices = mi::displayDevices(showUIDs);
    }
    const auto selected = mi::uniqueMatch(devices);
    unsigned matches = 0;
    bool ready = false;
    printf("Configured target %s, %s, UID filter %s\n", quoted(mi::kTarget.name).c_str(),
           mi::kTarget.transport == mi::Transport::Either ? "HDMI or DisplayPort"
           : mi::kTarget.transport == mi::Transport::HDMI ? "HDMI"
                                                          : "DisplayPort",
           mi::kTarget.uid.empty() ? "off" : "on");
    for (const auto &device : devices) {
        const bool match = mi::matches(device);
        if (match)
            ++matches;
        UInt32 alive = 0, frames = 0;
        Float64 rate = 0;
        mi::read(device.id, kAudioDevicePropertyDeviceIsAlive, alive);
        mi::read(device.id, kAudioDevicePropertyNominalSampleRate, rate);
        mi::read(device.id, kAudioDevicePropertyBufferFrameSize, frames);
        const bool compatible = alive && std::abs(rate - 48000.) < 1. && frames > 0 && frames <= 2048 &&
                                mi::supportsStereo(device.id);
        if (selected == device.id)
            ready = compatible;
        std::printf("%s %s | %s | %s | %.0f Hz, %u frames, %s",
                    device.transport == kAudioDeviceTransportTypeHDMI ? "HDMI" : "DisplayPort",
                    device.name.empty() ? "<name unavailable>" : quoted(device.name).c_str(),
                    !match     ? "not selected"
                    : selected ? "matched"
                               : "ambiguous",
                    alive ? "online" : "offline", rate, frames, compatible ? "compatible" : "incompatible");
        if (showUIDs)
            std::printf(" | UID %s", device.uid.empty() ? "<unavailable>" : quoted(device.uid).c_str());
        std::puts("");
    }
    if (!matches) {
        std::puts("No matching display. Check the connection and TargetConfig.h.");
        return 1;
    }
    if (!selected) {
        std::puts("Multiple matches. No output selected. Specify the exact UID locally.");
        return 1;
    }
    if (!ready) {
        std::puts(
            "A single live stereo Float32 stream at 48 kHz and a buffer of 1 to 2048 frames are required.");
        return 2;
    }
    std::puts("One compatible target found. No playback or changes were made.");
    return 0;
}
