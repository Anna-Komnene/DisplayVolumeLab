// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Local deterministic regression. No device or output stream is opened.
#include <CoreAudio/CoreAudio.h>
#include <CoreAudio/HostTime.h>
#include <mach/mach_time.h>
#include <xpc/xpc.h>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numbers>
#include <vector>
static UInt64 clockTick;
#define mach_absolute_time() clockTick
#define AudioGetCurrentHostTime() clockTick
#include "Receiver.h"
#undef AudioGetCurrentHostTime
#undef mach_absolute_time

namespace {
constexpr int rate = 48000, n = 128, duration = 6 * rate, w = 96;
constexpr float gain = .5625f, level = .2f, pulse = .85f;
struct Frame {
    float l, r;
};
struct Signal {
    const char *name;
    int left, right, radius = -1;
    bool mix = false;
};

double wave(int hz, int index) { return std::cos(2 * std::numbers::pi * hz * index / rate); }
UInt64 tick(int frame) { return AudioConvertNanosToHostTime(1000000000ULL + 1000000000ULL * frame / rate); }

// Estimate A*c + B*s on 96 frames. Timing offsets change phase, not the
// residual. Report amplitude errors separately using the lowest energy at any phase.
struct Fit {
    double c[w], s[w], cc = 0, ss = 0, cs = 0;
    Fit(int hz) {
        for (int i = 0; i < w; i++) {
            c[i] = wave(hz, i);
            s[i] = std::sin(2 * std::numbers::pi * hz * i / rate);
            cc += c[i] * c[i];
            ss += s[i] * s[i];
            cs += c[i] * s[i];
        }
    }
    double floor() const { return .5 * (cc + ss - std::hypot(cc - ss, 2 * cs)); }
    double projected(double a, double b) const {
        return (ss * a * a + cc * b * b - 2 * cs * a * b) / (cc * ss - cs * cs);
    }
    std::pair<double, double> metrics(const std::vector<Frame> &y, int i, bool right,
                                      const Fit *other) const {
        double power = 0, corrC = 0, corrS = 0, ac = 0, as = 0;
        for (int j = 0; j < w; j++) {
            double z = (right ? y[i + j].r : y[i + j].l) / double(gain * level);
            power += z * z;
            corrC += z * c[j];
            corrS += z * s[j];
            if (other) {
                ac += z * other->c[j];
                as += z * other->s[j];
            }
        }
        double fit = projected(corrC, corrS);
        // Equal-weight mixtures occupy separate integer DFT bins over w
        // samples, so these independent projections are exactly orthogonal.
        if (other)
            fit += other->projected(ac, as);
        return {power / (other ? w * .25 : floor()), std::max(0., power - fit) / (other ? w * .25 : w * .5)};
    }
};

struct Summary {
    double minPower = 1, maxError = 0, minPeak = 1;
    UInt32 endQueue = 0;
};

void test(Signal sig, int preload, int silence, Summary &summary) {
    auto check = [&](bool ok, const char *what, double actual) {
        if (!ok) {
            std::fprintf(stderr, "FAIL startup signal=%s preload=%d %s=%g\n", sig.name, preload, what,
                         actual);
            std::exit(1);
        }
    };
    std::vector<Frame> input(duration + preload), y(duration);
    std::vector<int> marks;
    if (sig.mix)
        assert(sig.left != sig.right && sig.left * w % rate == 0 && sig.right * w % rate == 0);
    for (int k = 0; k + silence < int(input.size()); ++k) {
        if (sig.mix) {
            float both = float(.5 * level * (wave(sig.left, k) + wave(sig.right, k)));
            input[k + silence] = {both, both};
        } else if (sig.radius < 0)
            input[k + silence] = {float(level * wave(sig.left, k)), float(level * wave(sig.right, k))};
        else {
            float bed = float(.018 * wave(500, k));
            input[k + silence] = {bed, bed};
        }
    }
    // Sparse one-frame clicks and 25-frame raised-cosine attacks, anti-phase on
    // a continuous mono bed. The side channel isolates the markers exactly.
    if (sig.radius >= 0)
        for (int i = 0, k = 448; k < rate - 256; k += 661 + (i++ * 37) % 97) {
            marks.push_back(k + silence);
            for (int j = -sig.radius; j <= sig.radius; j++) {
                float z = pulse * float(.5 + .5 * std::cos(std::numbers::pi * j / (sig.radius + 1)));
                auto &f = input[k + silence + j];
                f.l += z;
                f.r -= z;
            }
        }
    link04::Channel ch{};
    receiver::shared = &ch;
    receiver::reset();
    ch.storeGain({1, gain, gain, 1.f, 1.f, false});
    ch.running = 1;
    std::array<float, n * 2> a{}, out{};
    AudioBufferList b{1, {{2, sizeof(out), out.data()}}};
    int pos = 0;
    auto push = [&] {
        clockTick = tick(pos);
        for (int j = 0; j < n; j++) {
            a[2 * j] = input[pos + j].l;
            a[2 * j + 1] = input[pos + j].r;
        }
        ch.store(a.data(), n);
        pos += n;
    };
    while (pos < preload - n)
        push();
    std::vector<int> ends;
    for (int i = 0; i < duration; i += n) {
        push();
        clockTick = tick(pos - n / 2); // 64 frames after the write.
        auto status = receiver::render(0, nullptr, nullptr, nullptr, &b, nullptr, nullptr);
        check(status == noErr, "render status", status);
        check(ch.rendered.load() == UInt64(i + n), "frames rendered", ch.rendered.load());
        for (int j = 0; j < n; j++) {
            check(std::isfinite(out[2 * j]) && std::isfinite(out[2 * j + 1]), "nonfinite frame", i + j);
            y[i + j] = {out[2 * j], out[2 * j + 1]};
        }
        ends.push_back(int(ch.read.load()));
    }
    receiver::shared = nullptr;
    check(!ch.dry, "underruns", ch.dry.load());
    check(!ch.dropped, "frames dropped", ch.dropped.load());
    check(ch.trim.load() == UInt64(silence), "silence trimmed", ch.trim.load());
    check(ch.queued() < n, "end queue", ch.queued());
    summary.endQueue = std::max(summary.endQueue, ch.queued());

    if (sig.radius < 0) {
        // Scan every eight frames. Keep the local amplitude and residual
        // tests separate so a quiet or phase-shifted sine cannot hide a dip.
        Fit left(sig.left), right(sig.right);
        double minPower = 1, maxError = 0;
        for (int i = 0; i + w <= duration; i += 8) {
            for (bool r : {false, true}) {
                auto [power, err] =
                    (r ? right : left).metrics(y, i, r, sig.mix ? (r ? &left : &right) : nullptr);
                minPower = std::min(minPower, power);
                if (i + w <= rate)
                    maxError = std::max(maxError, err);
            }
        }
        double dip = 10 * std::log10(minPower);
        check(dip >= -.2, "2 ms dip (dB)", dip);
        check(maxError < .08 * .08, "worst fit residual (%)", 100 * std::sqrt(maxError));
        summary.minPower = std::min(summary.minPower, minPower);
        summary.maxError = std::max(summary.maxError, maxError);
    } else {
        check(marks.size() == 67, "marker count", marks.size());
        // Match distinct side-channel peaks to all source markers in order.
        // A single peak must never be credited to two nearby skipped markers.
        int last = -n, index = 0;
        double peak = 0;
        for (int i = 0; i < duration; ++i) {
            double amplitude = std::abs(y[i].l - y[i].r) / (2 * pulse * gain);
            if (amplitude >= .01) {
                last = i;
                peak = std::max(peak, amplitude);
            } else if (i - last == n / 2) {
                check(index < int(marks.size()), "extra marker", index);
                const int block = std::upper_bound(ends.begin(), ends.end(), marks[index]) - ends.begin();
                check(std::abs(last / n - block) <= 1, "unmatched source marker", marks[index]);
                check(peak >= .5, "marker peak (%)", 100 * peak);
                summary.minPeak = std::min(summary.minPeak, peak);
                ++index;
                peak = 0;
            }
        }
        check(index == int(marks.size()), "markers received", index);
    }
}
} // namespace
int main() {
    Summary summary;
    for (auto x : {Signal{"250", 250, 250}, Signal{"500", 500, 500}, Signal{"1000", 1000, 1000},
                   Signal{"1500", 1500, 1500}, Signal{"6000", 6000, 6000}, Signal{"440+997", 440, 997},
                   Signal{"120+3000", 120, 3000}, Signal{"3500+12500", 3500, 12500},
                   Signal{"mix500+1000", 500, 1000, -1, true}, Signal{"mix1000+6000", 1000, 6000, -1, true},
                   Signal{"impulse", 0, 0, 0}, Signal{"burst", 0, 0, 12}}) {
        test(x, 128, 0, summary);
        test(x, 2560, 432, summary);
        test(x, 7808, 424, summary);
    }
    std::printf("PASS 36 startup cases, min 2 ms level %.3f dB, max first-second fit residual %.3f%%, "
                "min pulse peak %.3f%%, max final queue %u frames\n",
                10 * std::log10(summary.minPower), 100 * std::sqrt(summary.maxError), 100 * summary.minPeak,
                summary.endQueue);
}
