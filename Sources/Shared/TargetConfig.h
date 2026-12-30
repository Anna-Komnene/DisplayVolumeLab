// SPDX-License-Identifier: LicenseRef-MITNC-1.1
#pragma once
#include <string_view>

namespace mi {
enum class Transport { HDMI, DisplayPort, Either };

struct Target {
    std::string_view name; // Exact Core Audio name (UTF-8), never a wildcard.
    Transport transport;   // Either still excludes USB audio, analog and virtual devices.
    std::string_view uid;  // Optional exact Core Audio device UID.
};

// To override locally, put one definition like the line below in TargetConfig.local.h.
// Use Transport::DisplayPort or Transport::Either for a DisplayPort audio device.
// Never commit a local UID. A binary built with a UID also embeds that identifier.
#if __has_include("TargetConfig.local.h")
#include "TargetConfig.local.h"
#else
inline constexpr Target kTarget{"Mi Monitor", Transport::HDMI, ""};
#endif

static_assert(!kTarget.name.empty(), "Select one exact display audio device name.");
static_assert(kTarget.name.find('\0') == std::string_view::npos &&
                  kTarget.uid.find('\0') == std::string_view::npos,
              "Device names and UIDs must not contain NUL bytes.");
} // namespace mi
