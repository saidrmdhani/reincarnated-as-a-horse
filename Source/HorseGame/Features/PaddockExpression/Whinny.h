#pragma once

#include <algorithm>
#include "Features/Neigh/Voice.h"
#include <cstdint>
#include <vector>

namespace whinny
{
inline constexpr int Rate = neigh::kSampleRate;
inline double seconds(double strength) { return .39 + .76 * strength; }
inline float charge(double elapsed) { return float(std::clamp((elapsed - .13) / .82, 0., 1.)); }

// Keep the paddock release timing and leave room for several nearby callers.
inline std::vector<int16_t> voice(double strength, double tuning, uint32_t release = 0)
{
    auto pcm = neigh::whinny(strength, tuning, seconds(strength), release);
    for (auto& sample : pcm)
        sample = int16_t(sample * .64);
    return pcm;
}
}
