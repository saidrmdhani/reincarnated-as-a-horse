// The homeward rider's route in BiomeRecipesProbe, in plain C++ so it is checked without Unreal.
//   Tools/check BiomeRecipes/route
#pragma once

#include "Features/GenerationField/Field.h"
#include "Foundation/ProbeRules.h"

#include <algorithm>
#include <array>

namespace biomeprobe
{
inline constexpr double kLane = 70;      // Either side of the path's centre line, so the horses pass.
inline constexpr double kOutside = -220; // Field-local V of the southern detour, off the field.
inline constexpr double kBeyond = 400;   // How far past the field's far end the second rider turns.
inline constexpr double kAhead = 250;    // Lookahead while following the path home.

inline double width(const genfield::Layout& l) { return l.patchesX * l.patchSize; }
inline double pathV(const genfield::Layout& l, double u) { return genfield::detail::pathCentre(l, std::clamp(u, 0.0, width(l))); }

// Field-local (U along the field, V across) legs: south off the field, past its far end, back onto
// the path's line, then home along it. Each leg finishes at the point the rider steers toward.
inline std::array<probe::Leg, 4> homeward(const genfield::Layout& l)
{
    const double w = width(l);
    return {{
        {{-200, kOutside}, 80},
        {{w + kBeyond, kOutside}, 80},
        {{w + kBeyond, pathV(l, w) + kLane}, 80},
        {{0, pathV(l, 0) + kLane}, 150},
    }};
}

// Where the rider on `leg` steers from (u, v). The last leg follows the path's bends home.
inline probe::Point aim(const genfield::Layout& l, int leg, double u)
{
    const auto legs = homeward(l);
    if (leg == 3)
        return probe::alongCurve([&](double x) { return pathV(l, x); }, u, legs[3].target.x, kAhead, kLane);
    return legs[size_t(leg)].target;
}
} // namespace biomeprobe
