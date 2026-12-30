// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#include "Receiver.h"
#include <new>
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
    receiver::shared = static_cast<Channel *>(r);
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
    for (int i = 0; i < 100; i++)
        w->store(signal.data(), 512);
    assert(w->queued() == limit && w->dropped.load() == 51200 - limit);
    auto s = w->status(true);
    assert(CFStringFind(s, CFSTR("version=0.5.2"), 0).location != kCFNotFound);
    CFRelease(s);
    receiver::shared = nullptr;
    munmap(p, bytes);
    munmap(r, size);
    xpc_release(memory);
    puts("PASS 0.5 shared mapping, 3000 render callbacks, stereo gain, mute, status, wrap and overflow.");
}
