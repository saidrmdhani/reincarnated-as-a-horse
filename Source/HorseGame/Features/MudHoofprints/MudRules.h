#pragma once
#include <algorithm>
#include <cmath>

namespace mud
{
inline constexpr double X = -1800., Y = -1300., RadiusX = 650., RadiusY = 420.;
inline bool inside(double x, double y)
{
    const double u = (x - X) / RadiusX, v = (y - Y) / RadiusY;
    return std::isfinite(u) && std::isfinite(v) && u * u + v * v <= 1.;
}
// Centimetres per second. Slow crossings stay clean; fast entries carry a small, one-off drift.
inline double intensity(double speed) { return std::isfinite(speed) ? std::clamp((speed - 260.) / 540., 0., 1.) : 0.; }
inline double drift(double speed) { return intensity(speed) * 90.; }
inline double brakingDrift(double entrySpeed) { return intensity(entrySpeed) * 65.; }
inline bool splash(double entry, double before, double now)
{
    return std::isfinite(before) && std::isfinite(now) && intensity(entry) >= .45 && before - now >= 120.;
}
inline constexpr int MaxPrints = 48;
inline constexpr double PrintInterval = .35;
}
