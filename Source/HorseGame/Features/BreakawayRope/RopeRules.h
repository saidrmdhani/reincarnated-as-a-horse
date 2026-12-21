#pragma once
#include <algorithm>
#include <cmath>

namespace BreakawayRope
{
constexpr double MaxAttachDistance = 350.;
constexpr double Slack = 350.;
constexpr double BreakDistance = 700.;
constexpr double MaxAcceleration = 500.;
inline bool CanJoin(bool a, bool b, bool same, bool invited, double distance)
{
    return a && b && !same && invited && std::isfinite(distance) && distance >= 0. && distance < BreakDistance;
}
inline bool Strained(double distance) { return std::isfinite(distance) && distance > Slack && distance < BreakDistance; }
inline double Pull(double distance, double separatingSpeed)
{
    if (!std::isfinite(distance) || !std::isfinite(separatingSpeed) || distance <= Slack || distance >= BreakDistance)
        return 0.;
    return std::clamp((distance - Slack) * 2.0 + separatingSpeed * 0.5, 0., MaxAcceleration);
}
}
