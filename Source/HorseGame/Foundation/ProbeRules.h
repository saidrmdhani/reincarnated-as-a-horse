// Decisions shared by multiplayer probes, in plain C++ so they are tested without Unreal.
// A probe that rides a route uses these instead of hand-rolled leg and stuck logic.
// Native tests: Tools/check Foundation
#pragma once

#include <cmath>
#include <limits>

namespace probe
{
struct Point
{
    double x = 0, y = 0;
};

inline double distance(Point a, Point b) { return std::hypot(a.x - b.x, a.y - b.y); }

// One leg of a ridden route: steer at `target` and count the leg done within `arrive` of it.
// Arrival is measured against the same point the rider steers at, so a leg can always finish.
struct Leg
{
    Point target;
    double arrive = 150;
    bool reached(Point at) const { return distance(at, target) < arrive; }
};

// Flags a rider that stops closing on its goal. Progress counts once the remaining distance falls
// `step` below the best seen since the last progress, however many frames that takes, so a slow
// but steady rider at a high frame rate is never flagged.
struct Progress
{
    double step = 50, patience = 12;
    double best = std::numeric_limits<double>::max();
    double since = 0;

    // Returns true while the rider still counts as moving.
    bool update(double remaining, double dt)
    {
        if (remaining < best - step)
        {
            best = remaining;
            since = 0;
        }
        else
            since += dt;
        return since <= patience;
    }
    void reset()
    {
        best = std::numeric_limits<double>::max();
        since = 0;
    }
};

// Steering point for following a curve y = curve(x) toward `goalX` with lookahead `ahead`, offset
// `lane` to one side. Following the curve keeps a rider on bends a straight line would cut.
template <class Curve>
Point alongCurve(const Curve& curve, double atX, double goalX, double ahead, double lane)
{
    const double dx = goalX - atX;
    const double x = std::fabs(dx) > ahead ? atX + (dx > 0 ? ahead : -ahead) : goalX;
    return {x, curve(x) + lane};
}
} // namespace probe
