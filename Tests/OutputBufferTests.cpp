// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#include "Receiver.h"
#include <cassert>
#include <cstdio>

int main() {
    using namespace receiver;
    static_assert(mi::supportedOutputFrames(32) && mi::supportedOutputFrames(2048));
    static_assert(!mi::supportedOutputFrames(31) && !mi::supportedOutputFrames(2049));
    static Channel ch;
    shared = &ch;
    ch.running = 1;
    ch.left = ch.right = 1.f;
    reset();
    std::array<float, 256> input;
    input.fill(.5f);
    std::array<float, 8192> output{};
    AudioBufferList b{1, {{2, 128 * 8, output.data()}}};
    auto normal = [&] {
        ch.requestDiagnostics();
        ch.store(input.data(), 128);
        ch.time = AudioGetCurrentHostTime() - AudioConvertNanosToHostTime(1500000);
        assert(render(0, nullptr, nullptr, nullptr, &b, nullptr, nullptr) == noErr);
        assert(!invalidOutput && !ch.error && ch.actual == 128 && ch.peakOut == .5f);
    };
    normal();
    auto lastGood = lastCallback.load();
    b.mBuffers[0].mDataByteSize = 4096 * 8;
    for (int i = 0; i < 32; ++i) {
        output.fill(.5f);
        assert(render(0, nullptr, nullptr, nullptr, &b, nullptr, nullptr) == noErr);
        assert(std::all_of(output.begin(), output.end(), [](float value) { return value == 0; }));
        assert(invalidOutput && ch.actual == 4096 && ch.error == kAudioDeviceUnsupportedFormatError);
        assert(lastCallback == lastGood && ch.wait == -1 && ch.lead == -1 && ch.peakOut == 0);
    }
    // A fresh stream can play again after the control queue has stopped I/O.
    reset();
    ch.error = 0;
    b.mBuffers[0].mDataByteSize = 128 * 8;
    normal();
    b.mBuffers[0].mDataByteSize--;
    render(0, nullptr, nullptr, nullptr, &b, nullptr, nullptr);
    assert(invalidOutput && !ch.actual && ch.error);
    shared = nullptr;
    puts("PASS live 128 to 4096 transition, invalid layout, watchdog signal and valid restart.");
}
