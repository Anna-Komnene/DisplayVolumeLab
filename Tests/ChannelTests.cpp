// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#include "Receiver.h"
#include <new>
#include <thread>
#include <cassert>
int main() {
    using namespace link04;
    auto p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_ANON | MAP_SHARED, -1, 0);
    assert(p != MAP_FAILED);
    auto memory = xpc_shmem_create(p, bytes);
    assert(memory);
    auto *w = new (p) Channel{};
    void *r = nullptr;
    size_t size = xpc_shmem_map(memory, &r);
    assert(r && size >= sizeof(Channel));
    auto *reader = static_cast<Channel *>(r);
    receiver::shared = reader;
    assert(reader->magic == 0x444c0610 && !reader->profile && !reader->routeEpoch);
    // A concurrent persistence read may decline a busy snapshot but must not
    // mix the gain, mute, or balance from different profile generations.
    GainSnapshot a{41, .125f, .25f, .5f, 1.f, true};
    GainSnapshot b{42, .75f, 0, 1.f, 0, false};
    w->storeGain(a);
    std::thread writer([&] {
        for (int i = 0; i < 50000; ++i)
            w->storeGain(i & 1 ? b : a);
    });
    for (int i = 0; i < 50000; ++i) {
        if (auto value = reader->gainSnapshot()) {
            auto &expected = value->profile == a.profile ? a : b;
            assert(value->profile == expected.profile && value->left == expected.left &&
                   value->right == expected.right && value->leftRatio == expected.leftRatio &&
                   value->rightRatio == expected.rightRatio && value->muted == expected.muted);
        }
    }
    writer.join();
    assert(reader->gainSnapshot()->profile == b.profile);
    ++w->gainRevision;
    assert(!reader->gainSnapshot());
    ++w->gainRevision;
    reader->routeEpoch = 123456;
    std::array<float, 4096> signal{}, audio{};
    AudioBufferList buffers{1, {{2, 0, audio.data()}}};
    for (size_t i = 0; i < signal.size(); ++i)
        signal[i] = (i & 1) ? -.25f : .5f;
    for (UInt32 n : {128u, 256u, 512u}) {
        receiver::reset();
        w->running = 1;
        w->left = .5f;
        w->right = .25f;
        w->mute = false;
        buffers.mBuffers[0].mDataByteSize = n * 8;
        w->store(signal.data(), n);
        for (int i = 0; i < 1000; i++) {
            w->store(signal.data(), n);
            receiver::render(0, nullptr, nullptr, nullptr, &buffers, nullptr, nullptr);
            assert(audio[0] == .25f && audio[1] == -.0625f && w->actual == n &&
                   w->read.load() <= w->write.load());
            assert(w->dry == 0 && w->dropped == 0);
        }
        w->mute = true;
        w->store(signal.data(), n);
        receiver::render(0, nullptr, nullptr, nullptr, &buffers, nullptr, nullptr);
        for (unsigned j = 0; j < 2 * n; j++)
            assert(!audio[j]);
        w->advance(w->write.load());
    }
    // Reproduce a 531 ms cold wake, then cover a full second of input
    // before the HDMI endpoint is ready. No overwrite, even across wrap.
    const auto first = w->write.load();
    for (int i = 0; i < 375; ++i) {
        signal[0] = float(i + 1) / 512;
        w->store(signal.data(), 128);
        assert(w->dropped == 0 && w->read == first);
    }
    for (int i = 0; i < 375; ++i) {
        const auto head = w->ring[(first + 128 * i) & mask].load();
        assert(std::bit_cast<float>(UInt32(head)) == float(i + 1) / 512);
        assert(std::bit_cast<float>(UInt32(head >> 32)) == -.25f);
    }
    for (int i = 0; i < 25; ++i)
        w->store(signal.data(), 128);
    assert(w->queued() == limit && w->dropped.load() == 51200 - limit);
    auto s = w->status(true);
    assert(CFStringFind(s, CFSTR("version=0.6.1"), 0).location != kCFNotFound);
    assert(CFStringFind(s, CFSTR("routeEpoch=123456"), 0).location != kCFNotFound);
    CFRelease(s);
    receiver::shared = nullptr;
    munmap(p, bytes);
    munmap(r, size);
    xpc_release(memory);
    puts("PASS 0.6 gain snapshots, shared mapping, 3000 render callbacks, stereo gain, mute, status, wrap and overflow.");
}
