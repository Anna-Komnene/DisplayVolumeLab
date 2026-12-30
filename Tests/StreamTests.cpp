// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Exercise the real shared channel across short stops, changing quanta,
// buffer wrap and injected starvation. No actual device or hardware I/O.
#include "Receiver.h"
#include <cassert>
#include <cstdio>
int main() {
    using namespace receiver;
    static Channel ch;
    shared = &ch;
    std::array<float, 1024> in{}, out{};
    for (unsigned j = 0; j < 512; ++j) {
        in[2 * j] = .25f;
        in[2 * j + 1] = -.25f;
    }
    ch.left = 1.f;
    ch.right = .5f;
    receiver::reset();
    auto put = [&](unsigned n) {
        auto pos = ch.write.load();
        ch.store(in.data(), n);
        for (unsigned j = 0; j < n; j += Channel::group) {
            assert(ch.stamp[((pos + j) & link04::mask) / Channel::group] == ch.time);
        }
        ch.time = AudioGetCurrentHostTime() - AudioConvertNanosToHostTime(UInt64(n) * 15000);
    };
    for (unsigned session = 0; session < 300; ++session) {
        ch.running = 1;
        for (UInt32 n : {512, 128, 128, 256, 128}) {
            put(n);
            assert(FetchFrames(out.data(), n) == n);
            assert(ch.queued() == 0 && !ch.prime && ch.dry == 0);
            assert(gSink.lastWidth == n && gSink.lastQuantum == n);
            for (unsigned j = 0; j < n; ++j)
                assert(out[2 * j] == .25f && out[2 * j + 1] == -.125f);
        }
        ch.running = 0;
        AudioBufferList b{1, {{2, 128 * 8, out.data()}}};
        receiver::render(0, nullptr, nullptr, nullptr, &b, nullptr, nullptr);
        assert(ch.prime && !ch.queued() && ch.dry == 0 && ch.dropped == 0);
        assert(ch.peakOut == 0.f);
    }
    ch.running = 1;
    put(128);
    assert(FetchFrames(out.data(), 128) == 128);
    assert(FetchFrames(out.data(), 128) == 0 && ch.dry == 1 && ch.prime && ch.protect);
    put(256);
    assert(FetchFrames(out.data(), 256) == 0 && ch.prime);
    put(256);
    assert(FetchFrames(out.data(), 256) == 256 && ch.dry == 1 && !ch.prime && ch.protect);
    std::puts("PASS 300 warm restarts, 1500 variable IO blocks, grouped timestamps, underrun and guarded "
              "recovery.");
}
