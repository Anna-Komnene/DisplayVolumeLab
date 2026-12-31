// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#pragma once
#include <cstdint>

namespace mi {
// Negotiated hardware size. A final callback may contain fewer frames.
inline constexpr uint32_t minOutputFrames = 32, maxOutputFrames = 2048;
inline constexpr bool supportedOutputFrames(uint32_t frames) {
    return frames >= minOutputFrames && frames <= maxOutputFrames;
}
} // namespace mi
