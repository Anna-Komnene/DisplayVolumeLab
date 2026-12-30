// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Offline relay stress tests. Compile as one translation unit with C++20, CoreAudio
// and CoreFoundation. No device enumeration, audio I/O, driver attachment or waits.
#include "MacDisplayVolumeAudioDriver.cpp"
#include <cmath>
#include <cstdio>
#include <limits>

namespace {
constexpr unsigned hz = 48000;
struct Blocks {
    unsigned producer;
    unsigned consumer;
};
struct Scenario {
    const char *label;
    bool silent;
    int skewPPM;
    unsigned seconds;
    unsigned period;
};
using Buffer = std::array<float, 2 * 512 + 2>;

// Model two asynchronous callbacks on one virtual timeline. Every source block
// that has arrived by the next sink callback is written, including zero or
// multiple writes when drift or unequal block sizes change their ordering.
bool exercise(Blocks sizes, Scenario test) {
    const unsigned in = sizes.producer, out = sizes.consumer;
    const unsigned quantum = std::min(in, out);
    const unsigned limit = 2 * std::max(in, out);
    const unsigned ticks = test.seconds * hz / out;
    const unsigned startupBlocks = (hz / 5 + in - 1) / in;
    const double t0 = (startupBlocks - 1) * in + quantum * .47;

    FlushRingLocked(true);
    gRunningClients = 1;
    gTargetAvailable = true;
    gMute = false;
    gVolumeLeft = 1.f;
    gVolumeRight = 1.f;
    const auto writeBase = gWritePosition.load();
    const auto readBase = gReadPosition.load();
    Buffer input{}, output{};
    // Synthetic probes use short, odd periods, a harmonic and an independent
    // magnitude bound. The right channel is an inverted, scaled copy, so a
    // missed frame, channel swap or independent slip can be detected.
    constexpr float ratio = -.375f;
    std::array<float, 128> wave{};
    for (unsigned j = 0; j < test.period; ++j) {
        double phase = 6.283185307179586 * j / test.period;
        wave[j] = float(.51 * std::cos(phase) + .055 * std::sin(2 * phase));
    }
    UInt64 sent = 0, received = 0, stereoErrors = 0, gaps = 0;
    unsigned offset = 0;
    auto write = [&] {
        if (!test.silent) {
            for (unsigned i = 0; i < in; ++i) {
                const float x = wave[offset];
                input[2 * i] = x;
                input[2 * i + 1] = ratio * x;
                offset = (offset + 1) % test.period;
            }
        }
        StoreFrames(input.data(), in);
        sent += in;
    };

    unsigned first = ticks, lastLarge = 0, minQueue = UINT32_MAX, maxQueue = 0;
    UInt64 queueSum = 0, observations = 0;
    float peak = 0, biggestStep = 0, previous = 0;
    UInt32 rng = 0x287c6731u ^ (in << 16) ^ out;
    bool firstPairOK = false;
    for (unsigned k = 0; k < ticks; ++k) {
        rng = 1664525u * rng + 1013904223u;
        // Mild jitter throughout and short bursts of larger timing variations.
        const int span = int(quantum) / ((k % 257 < 7) ? 12 : 30);
        const int noise = k == 0 ? 0 : int((rng >> 8) % unsigned(2 * span + 1)) - span;
        const double when = t0 + double(k) * out * (1. + test.skewPPM * 1.e-6) + noise;
        while (double(sent) <= when)
            write();
        const double ageFrames = when - double(sent - in);
        const UInt64 ageTicks = AudioConvertNanosToHostTime(UInt64(ageFrames * 1.e9 / hz));
        output.fill(std::numeric_limits<float>::quiet_NaN());
        output[2 * out] = 42.f;
        output[2 * out + 1] = -42.f;
        gLastWriteTicks = AudioGetCurrentHostTime() - ageTicks;
        const auto n = FetchFrames(output.data(), out);
        if (output[2 * out] != 42.f || output[2 * out + 1] != -42.f)
            ++stereoErrors;
        if (n && first == ticks) {
            first = k;
            const float expected = test.silent ? 0.f : wave[0];
            firstPairOK =
                std::abs(output[0] - expected) < 1.e-6f && std::abs(output[1] - ratio * expected) < 1.e-6f;
        }
        if (first != ticks && n != out)
            ++gaps;
        received += n;
        float localPeak = 0;
        for (unsigned j = 0; j < out; ++j) {
            const float x = output[2 * j], y = output[2 * j + 1];
            if (!std::isfinite(x) || !std::isfinite(y) || std::abs(x) > .566f ||
                std::abs(y - ratio * x) > 1.e-6f || ((test.silent || j >= n) && (x != 0 || y != 0)))
                ++stereoErrors;
            if (k > first || (k == first && j))
                biggestStep = std::max(biggestStep, std::abs(x - previous));
            previous = x;
            localPeak = std::max(localPeak, std::abs(x));
        }
        if (!test.silent && n == out && localPeak < .18f)
            ++gaps;
        peak = std::max(peak, localPeak);
        const unsigned q = QueuedFrames();
        if (q > limit)
            lastLarge = k + 1;
        if (k >= ticks / 2) {
            minQueue = std::min(minQueue, q);
            maxQueue = std::max(maxQueue, q);
            queueSum += q;
            ++observations;
        }
    }
    const auto lost = gDroppedFrames.load(), dry = gUnderruns.load();
    const auto trim = gSilentRemoved.load(), shorten = gCompressed.load(), stretch = gStretched.load();
    const bool accounted = gWritePosition.load() - writeBase == sent &&
                           gReadPosition.load() - readBase + QueuedFrames() == sent &&
                           gFramesWritten.load() == sent && gFramesRead.load() == received &&
                           sent + stretch == received + QueuedFrames() + trim + shorten + lost;
    const double settle = double(lastLarge) * out / hz;
    const bool converged = maxQueue <= limit && settle < 12.;
    const bool validSignal = test.silent ? peak == 0.f : (peak >= .49f && trim == 0);
    const bool pass = accounted && converged && firstPairOK && first <= 1 && !gaps && !lost && !dry &&
                      !stereoErrors && validSignal && biggestStep < .26f;
    std::printf("%s %3u->%3u %-9s settle=%.3fs post_read=%u/%.1f/%u frames trim=%llu "
                "compress=%llu stretch=%llu lost=%llu underrun=%llu gaps=%llu first=%s "
                "stereo_errors=%llu peak=%.3f step=%.3f balance=%s\n",
                pass ? "PASS" : "FAIL", in, out, test.label, settle, minQueue,
                double(queueSum) / observations, maxQueue, trim, shorten, stretch, lost, dry, gaps,
                firstPairOK ? "ok" : "bad", stereoErrors, peak, biggestStep, accounted ? "ok" : "bad");
    gRunningClients = 0;
    return pass;
}
} // namespace

int main() {
    constexpr Blocks configurations[] = {{128, 128}, {256, 256}, {128, 512}, {256, 512},
                                         {512, 256}, {512, 128}, {256, 128}, {128, 256}};
    constexpr Scenario checks[] = {{"silence", true, 0, 24, 43},
                                   {"nonzero", false, 0, 24, 53},
                                   {"fast50ppm", false, 50, 120, 37},
                                   {"slow50ppm", false, -50, 120, 47}};
    unsigned count = 0, passed = 0;
    for (auto sizes : configurations) {
        for (auto test : checks) {
            ++count;
            passed += exercise(sizes, test);
        }
    }
    std::printf(
        "%u/%u offline cases passed. 48 kHz stereo with ~200 ms initial backlog. "
        "Post-read queue min/mean/max over second half. Settle = last time above two larger blocks.\n",
        passed, count);
    return count == passed ? 0 : 1;
}
