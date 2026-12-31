// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Included inside the relay namespace. No allocations, locks, or lookahead
// beyond samples already queued by the producer.
#pragma once

namespace timing {
constexpr unsigned phases = 1024, radius = 12;
// The coefficient bank is constructed at program startup, outside the I/O
// callback. A Blackman-windowed sinc avoids the high-frequency level ripple
// of linear interpolation as the fractional delay sweeps through a sample.
struct Bank {
    alignas(64) float taps[phases][radius * 2]{};
    Bank() {
        constexpr double pi = 3.141592653589793;
        for (unsigned p = 1; p < phases; ++p) {
            double sum = 0;
            for (unsigned j = 0; j < radius * 2; ++j) {
                double x = double(j) - (radius - 1) - double(p) / phases;
                double angle = pi * x / radius;
                double win = .42 + .50 * std::cos(angle) + .08 * std::cos(2 * angle);
                double v = win * std::sin(pi * x) / (pi * x);
                taps[p][j] = float(v);
                sum += v;
            }
            for (auto &v : taps[p])
                v = float(v / sum);
        }
    }
};
inline const Bank bank{};

inline UInt64 interpolate(UInt64 pos, unsigned phase) {
    if (!phase)
        return frameAt(pos);
    float left = 0, right = 0;
    const auto *c = bank.taps[phase];
    for (unsigned j = 0; j < radius * 2; ++j) {
        auto x = frameAt(pos - (radius - 1) + j);
        left += c[j] * channel(x, 0);
        right += c[j] * channel(x, 1);
    }
    return pack(left, right); // Preserve float headroom before software gain.
}

// Look for an isolated gap between two nonzero frames in this block only.
// Leave at least 3/4 of its duration and both edges. Longer gaps spanning
// callbacks remain the responsibility of the regular queue-head trim.
inline int interiorSilence(UInt64 pos, UInt32 frames, UInt32 &at) {
    constexpr UInt32 stride = 32;
    for (UInt32 probe = stride; probe + 1 < frames; probe += stride) {
        if (!digitalZero(frameAt(pos + probe)))
            continue;
        UInt32 first = probe, last = probe + 1;
        while (first && digitalZero(frameAt(pos + first - 1)))
            --first;
        while (last < frames && digitalZero(frameAt(pos + last)))
            ++last;
        const auto length = last - first;
        if (first && last < frames && length >= stride) {
            const auto skip = length / 4;
            at = first + (length - skip) / 2;
            return int(skip);
        }
        probe = last - 1;
    }
    return 0;
}

// Screen candidate periods with sparse probes, then verify *every* sample
// including the entire interval to be removed. Never jump over a transient
// just because its two endpoints happen to match. Test each channel separately.
inline int repeatLength(UInt64 pos, int available, int excess) {
    const int high = std::min({1920, available / 2, excess});
    if (high < 24)
        return 0;
    constexpr int probes = 12;
    int offsets[probes];
    UInt64 ref[probes];
    const int span = std::min(available - high, 192);
    float scale = 0;
    for (int j = 0; j < probes; ++j) {
        offsets[j] = j * (span - 1) / (probes - 1);
        auto x = ref[j] = frameAt(pos + offsets[j]);
        for (unsigned c = 0; c < 2; ++c)
            scale += channel(x, c) * channel(x, c);
    }
    if (!(scale > 0))
        return 0;
    float best = .035f * scale;
    int choice = 0;
    for (int lag = 24; lag <= high; ++lag) {
        float diff = 0;
        for (int j = 0; j < probes && diff < best; ++j) {
            auto x = frameAt(pos + lag + offsets[j]);
            for (unsigned c = 0; c < 2; ++c) {
                float d = channel(x, c) - channel(ref[j], c);
                diff += d * d;
            }
        }
        if (diff < best) {
            best = diff;
            choice = lag;
            if (diff <= scale * 1.e-10f)
                break;
        }
    }
    if (!choice)
        return 0;
    const int length = std::min(available - choice, std::max(choice, 256));
    float energy[2]{}, error[2]{}, peak[2]{}, deviation[2]{};
    for (int i = 0; i < length; ++i) {
        const auto a = frameAt(pos + i), b = frameAt(pos + i + choice);
        for (int c = 0; c < 2; ++c) {
            float x = channel(a, c), y = channel(b, c), d = x - y;
            energy[c] += x*x + y*y;
            error[c] += d*d;
            peak[c] = std::max(peak[c], std::max(std::abs(x), std::abs(y)));
            deviation[c] = std::max(deviation[c], std::abs(d));
        }
    }
    // Two nearby attacks can resemble each other. Reject impulsive
    // intervals even if they pass the correlation check on both channels.
    // Energy covers both windows, giving a peak-to-mean-square limit of 8.
    for (int c = 0; c < 2; ++c)
        if (!(error[c] <= .012f * energy[c] && deviation[c] <= .17f * peak[c] &&
              peak[c] * peak[c] * length <= 4.f * energy[c]))
            return 0;
    return choice;
}
} // namespace timing
