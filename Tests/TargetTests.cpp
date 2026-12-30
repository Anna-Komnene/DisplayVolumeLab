// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Pure tests. No Core Audio API calls or hardware enumeration.
#include "MiTarget.h"
#include <array>
#include <cstdio>

int main() {
    using namespace mi;
    unsigned tests = 0, failed = 0;
    auto check = [&](bool ok, const char *description) {
        ++tests;
        if (!ok) {
            ++failed;
            std::fprintf(stderr, "Failed: %s\n", description);
        }
    };
    constexpr UInt32 hdmi = kAudioDeviceTransportTypeHDMI;
    constexpr UInt32 dp = kAudioDeviceTransportTypeDisplayPort;
    constexpr Target single{"Mi Monitor", Transport::HDMI, ""};
    constexpr Target either{"Mi Monitor", Transport::Either, ""};
    constexpr Target alternate{"Studio 4K", Transport::DisplayPort, ""};
    const Candidate screen{12, hdmi, "Mi Monitor", "test-a"};
    const Candidate duplicate{13, hdmi, "Mi Monitor", "test-b"};
    const Candidate dpScreen{14, dp, "Studio 4K", "test-c"};
    const Candidate dpSameName{15, dp, "Mi Monitor", "test-d"};
    check(uniqueMatch({}, single) == 0, "no fallback for empty roster");
    check(uniqueMatch(std::array{screen}, single) == 12, "default single HDMI");
    check(uniqueMatch(std::array{screen, dpScreen}, alternate) == 14, "exact DisplayPort selection");
    check(uniqueMatch(std::array{dpSameName}, either) == 15, "either permits DisplayPort");
    check(uniqueMatch(std::array{screen}, either) == 12, "either permits HDMI");
    check(!matches(dpSameName, single), "HDMI excludes DisplayPort");
    check(!matches(screen, {"Mi Monitor", Transport::DisplayPort, ""}), "DisplayPort excludes HDMI");
    check(uniqueMatch(std::array{dpSameName, screen}, single) == 12, "narrow scope separates duplicate names");
    check(uniqueMatch(std::array{dpSameName, screen}, either) == 0, "ambiguous transports");
    check(uniqueMatch(std::array{screen, duplicate}, single) == 0, "ambiguous HDMI roster");
    check(uniqueMatch(std::array{duplicate, screen}, single) == 0, "ambiguous roster, reversed");
    check(uniqueMatch(std::array{screen, duplicate}, {"Mi Monitor", Transport::HDMI, "test-b"}) == 13,
          "explicit UID");
    check(uniqueMatch(std::array{screen, screen}, {"Mi Monitor", Transport::HDMI, "test-a"}) == 0,
          "duplicate UID");
    check(!matches(screen, {"Mi Monitor", Transport::Either, "TEST-A"}), "UID case sensitivity");
    check(!matches(screen, {"Other", Transport::Either, "test-a"}), "UID cannot bypass exact name");
    check(!matches(screen, {"mi monitor", Transport::Either, ""}), "case-sensitive name");
    check(!matches(screen, {"Mi", Transport::Either, ""}), "no prefix matching");
    check(!matches(screen, {"", Transport::Either, ""}), "no wildcard");
    check(!matches({0, hdmi, "Mi Monitor", ""}, single), "invalid device ID");
    check(!matches({16, dp, "Mi Monitor", ""}, {"Mi Monitor", Transport::Either, "test-a"}), "missing UID");
    check(matches({17, dp, "显示器 4K", ""}, {"显示器 4K", Transport::DisplayPort, ""}), "exact UTF-8");
    for (UInt32 transport : {kAudioDeviceTransportTypeVirtual, kAudioDeviceTransportTypeBuiltIn,
                             kAudioDeviceTransportTypeAggregate, kAudioDeviceTransportTypeUSB,
                             kAudioDeviceTransportTypeBluetooth, kAudioDeviceTransportTypeAirPlay}) {
        check(!matches({18, transport, "Mi Monitor", ""}, either), "reject non-display type");
    }
    AudioStreamBasicDescription f{};
    f.mSampleRate = 48000;
    f.mFormatID = kAudioFormatLinearPCM;
    f.mFormatFlags = kAudioFormatFlagIsFloat;
    f.mChannelsPerFrame = 2;
    f.mBitsPerChannel = 32;
    f.mBytesPerFrame = 8;
    check(stereoFormat(f), "interleaved");
    f.mFormatFlags |= kAudioFormatFlagIsNonInterleaved;
    f.mBytesPerFrame = 4;
    check(stereoFormat(f), "planar");
    f.mBytesPerFrame = 8;
    check(!stereoFormat(f), "invalid planar frame size");
    f.mBytesPerFrame = 4;
    f.mSampleRate = 44100;
    check(!stereoFormat(f), "unsupported rate");
    f.mSampleRate = 48000;
    f.mChannelsPerFrame = 6;
    check(!stereoFormat(f), "multichannel");
    f.mChannelsPerFrame = 2;
    f.mFormatFlags |= kAudioFormatFlagIsBigEndian;
    check(!stereoFormat(f), "wrong endianness");
    f.mFormatFlags = kAudioFormatFlagIsSignedInteger;
    f.mBytesPerFrame = 8;
    check(!stereoFormat(f), "integer");
    std::printf("%u/%u offline target tests passed.\n", tests - failed, tests);
    return failed ? 1 : 0;
}
