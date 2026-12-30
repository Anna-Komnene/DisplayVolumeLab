// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Offline virtual-time tests. Build this translation unit alone.
// No audio device enumeration, I/O, HAL initialization, wall-clock waits or playback.
#include "MacDisplayVolumeAudioDriver.cpp"
#include <cmath>
#include <cstdio>
#include <limits>

namespace {
constexpr int block = 512, ticks = 180 * 48000 / block;
static_assert(ticks * block == 180 * 48000);
using Stereo = std::array<Float32, block * 2>;

struct Case {
    const char *name;
    int phase;     // frames from the most recent producer block to the first consumer
    int jitter;    // peak absolute timing deviation in frames, < half the block period
    int ppm;       // elapsed producer frames per consumer interval, fractional skew
    int padding;   // number of all-zero blocks before the first nonzero sample
    int prefilled; // total blocks in the ring by the first read
};

bool simulate(Case test) {
    gRunningClients = 1;
    gTargetAvailable = true;
    FlushRingLocked(true);
    gMute = false;
    gVolumeLeft = 1.f;
    gVolumeRight = 1.f;
    gProtect = false;
    gDrainDeadline = 0;
    const auto startSilent = gSilentRemoved.load(), startComp = gCompressed.load(),
               startStretch = gStretched.load();
    const UInt64 initialWritten = gWritePosition.load();
    // A synthetic test signal whose period differs from the I/O block size.
    // All signal samples are nonzero. R is always exactly -L/2.
    constexpr unsigned period = 97;
    std::array<float, period> wave;
    for (unsigned i = 0; i < period; i++)
        wave[i] = float(.625 * std::cos(6.2831853071795864769 * i / period));
    unsigned offset = 0;
    Stereo in{}, out{};
    int writes = 0, outputBlocks = 0, primedAt = -1, firstSignal = -1, laterGap = 0;
    unsigned minQ = UINT32_MAX, maxQ = 0;
    UInt64 queueSum = 0, observations = 0, sampleErrors = 0, signalCount = 0;
    float maxJump = 0.f, lastSample = 0.f;
    auto feed = [&] {
        if (writes < test.padding)
            in.fill(0.f);
        else
            for (int j = 0; j < block; j++) {
                float x = wave[offset];
                offset = (offset + 1) % period;
                in[2 * j] = x;
                in[2 * j + 1] = -.5f * x;
            }
        StoreFrames(in.data(), block);
        ++writes;
    };
    // Sequence of events expressed in producer frames. If clock drift crosses
    // the block boundary, a target cycle gets zero or two writes, as on hardware.
    UInt32 rng = 0x352429efu;
    UInt64 firstTrim = 0;
    for (int k = 0; k < ticks; k++) {
        rng = 1664525u * rng + 1013904223u;
        const int jitter = k ? int((rng >> 8) % UInt32(test.jitter * 2 + 1)) - test.jitter : 0;
        const double t =
            (test.prefilled - 1) * block + test.phase + jitter + k * block * (1. + test.ppm / 1.e6);
        while (writes * block <= t)
            feed();
        const double age = t - (writes - 1) * block;
        const UInt64 nanos = UInt64(age * 1.e9 / 48000.);
        out.fill(std::numeric_limits<float>::quiet_NaN());
        gLastWriteTicks = AudioGetCurrentHostTime() - AudioConvertNanosToHostTime(nanos);
        const auto n = FetchFrames(out.data(), block);
        if (k == 0)
            firstTrim = gSilentRemoved.load() - startSilent;
        if (n == block) {
            ++outputBlocks;
            if (primedAt < 0)
                primedAt = k;
        } else if (primedAt >= 0 || n != 0)
            ++laterGap;
        bool hasSignal = false;
        for (int j = 0; j < block; j++) {
            const float left = out[2 * j], right = out[2 * j + 1];
            if (!std::isfinite(left) || !std::isfinite(right) || std::abs(left) > .626f ||
                std::abs(right + .5f * left) > 1.e-6f || (!n && (left != 0 || right != 0)))
                ++sampleErrors;
            if (firstSignal >= 0)
                maxJump = std::max(maxJump, std::abs(left - lastSample));
            if (left != 0.f) {
                hasSignal = true;
                if (firstSignal < 0) {
                    firstSignal = k;
                    if (std::abs(left - wave.front()) > 1.e-6f)
                        ++sampleErrors;
                }
            }
            lastSample = left;
        }
        if (firstSignal >= 0 && !hasSignal)
            ++laterGap;
        if (hasSignal)
            ++signalCount;
        // Track post-read backlog once the simulated startup has settled.
        if (k >= ticks / 3) {
            const UInt32 q = QueuedFrames();
            minQ = std::min(minQ, q);
            maxQ = std::max(maxQ, q);
            queueSum += q;
            ++observations;
        }
    }
    const auto written = gWritePosition.load() - initialWritten;
    const auto removed = gSilentRemoved.load() - startSilent;
    const auto squeezed = gCompressed.load() - startComp, stretched = gStretched.load() - startStretch;
    const auto lost = gDroppedFrames.load(), starved = gUnderruns.load();
    const bool accounted =
        written + stretched == UInt64(outputBlocks) * block + QueuedFrames() + removed + squeezed + lost;
    const bool ok = primedAt >= 0 && primedAt <= 1 && firstSignal >= 0 && firstSignal <= 2 &&
                    signalCount >= ticks - 2 && !sampleErrors && !laterGap && !lost && !starved && accounted &&
                    removed <= UInt64(test.padding) * block &&
                    (!test.padding || firstTrim >= UInt64(test.padding - 2) * block) && maxQ <= 2 * block &&
                    maxJump < .15f;
    std::printf("%s %-15s post-read frames=%u/%.1f/%u zero=%llu compress=%llu stretch=%llu dropped=%llu "
                "underruns=%llu stereo_errors=%llu max_step=%.4f\n",
                ok ? "PASS" : "FAIL", test.name, minQ, double(queueSum) / observations, maxQ, removed, squeezed,
                stretched, lost, starved, sampleErrors, maxJump);
    if (!ok)
        std::printf("  priming=%d first_signal=%d gaps=%d firstTrim=%llu signal_blocks=%llu accounted=%d\n",
                    primedAt, firstSignal, laterGap, firstTrim, signalCount, int(accounted));
    return ok;
}
} // namespace
int main() {
    constexpr Case cases[] = {{"near-coincident", 16, 8, 0, 0, 1},   {"mid-phase", 245, 24, 0, 0, 1},
                              {"late-phase", 474, 18, 0, 0, 1},      {"24-silent", 208, 24, 0, 24, 24},
                              {"24-signal", 248, 18, 0, 0, 24},      {"producer+50ppm", 246, 12, 50, 0, 1},
                              {"producer-50ppm", 246, 12, -50, 0, 1}};
    int pass = 0;
    for (auto c : cases)
        pass += simulate(c);
    constexpr int total = sizeof(cases) / sizeof(cases[0]);
    std::printf("%d/%d simulations passed. 180 synthetic seconds each, 48 kHz, stereo, 512 frames. Backlog = "
                "min/mean/max after reads.\n",
                pass, total);
    return pass == total ? 0 : 1;
}
