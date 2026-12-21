// How DateGroveProbe rides to the grove, in plain C++ so the route is checked without Unreal.
//   Tools/check DateGrove/route
#pragma once

#include "Features/PineValley/ValleyLayout.h"
#include "Foundation/ProbeRules.h"

#include <optional>

namespace dategrove
{
inline constexpr float kGroveInValley[2] = {5650, -480}; // ADateGrove::Spot on PineTrail
inline constexpr double kLineUpOut = 800;   // Riders line up 8 m from the tray before walking in.
inline constexpr double kTrailAhead = 480, kTrailLane = 85, kClearingFrom = 1100;

// In Pine Valley, while still more than kClearingFrom short of the tray, ride the trail (one lane each
// side) instead of a straight line that crosses the stream banks and the cabins (#81).
inline std::optional<probe::Point> valleyAim(double atX, double trayX, bool leftLane)
{
    if (atX >= trayX - kClearingFrom)
        return std::nullopt;
    return probe::alongCurve([](double x) { return double(pinevalley::trailY(float(x))); }, atX, trayX, kTrailAhead,
                             leftLane ? kTrailLane : -kTrailLane);
}
} // namespace dategrove
