#pragma once
// The path a horse has just pressed through the grass, in plain C++. Breeze (Tools/Weather/motion.py) bends the
// grass along it and lets it spring back, so it needs where the horse was a second ago and how the path curved.
#include "Foundation/LowPoly.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace meadow
{
using lowpoly::Vec;

inline constexpr double kRecover = 1;    // seconds a blade takes to stand up again
inline constexpr double kTeleport = 400; // cm in one step: no horse runs that far, so its wake starts afresh
inline constexpr double kPart = 44;      // cm a horse pushes a tall blade out of its way at most
inline constexpr double kPartOver = 80;  // cm from the middle of the path where it is pushed half of that

// How far a blade that many cm from the middle of the path is pushed aside. Nothing at the middle and more
// farther out, so a flower the path runs through moves in one piece instead of being pulled in two. Breeze
// draws the same sum with these numbers.
inline double part(double out) { return kPart * out / (std::fabs(out) + kPartOver); }

class HoofWake
{
public:
    // Where the feet are now.
    void step(Vec feet, double dt)
    {
        const Vec by = feet - at(0);
        if (!count || by.x * by.x + by.y * by.y + by.z * by.z > kTeleport * kTeleport)
        {
            count = 0;
            push(feet);
            since = 0;
            now = feet;
            return;
        }
        now = feet;
        since += std::max(dt, 0.);
        for (; since >= kEvery; since -= kEvery)
            push(feet);
    }

    // Where they were that many seconds ago.
    Vec at(double ago) const
    {
        if (!count)
            return now;
        double back = (ago - since) / kEvery;
        if (back <= 0)
            return mix(now, sample(0), since > 1e-9 ? std::clamp(ago / since, 0., 1.) : 1);
        back = std::min(back, count - 1.);
        const int i = static_cast<int>(back);
        return mix(sample(i), sample(std::min(i + 1, count - 1)), back - i);
    }

    // The far end of the wake.
    Vec tail() const { return at(kRecover); }

    // How far the path swings to the left of the straight line from the feet to the tail, cm, at its middle.
    double bow() const
    {
        const Vec end = tail(), half = at(kRecover / 2);
        const double x = end.x - now.x, y = end.y - now.y, length = std::hypot(x, y);
        if (length < 60)
            return 0;
        const double along = ((half.x - now.x) * x + (half.y - now.y) * y) / (length * length);
        const double out = ((half.y - now.y) * x - (half.x - now.x) * y) / length;
        const double share = 4 * along * (1 - along);
        return share > .3 ? std::clamp(out / share, -length / 2, length / 2) : 0;
    }

private:
    static constexpr double kEvery = 1. / 24;
    static constexpr int kKept = 27;

    static Vec mix(Vec a, Vec b, double t) { return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t}; }
    Vec sample(int back) const { return kept[(next + kKept - 1 - back) % kKept]; }
    void push(Vec p)
    {
        kept[next] = p;
        next = (next + 1) % kKept;
        count = std::min(count + 1, kKept);
    }

    std::array<Vec, kKept> kept{};
    Vec now;
    double since = 0;
    int next = 0, count = 0;
};
} // namespace meadow
