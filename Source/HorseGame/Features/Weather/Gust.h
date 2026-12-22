#pragma once

// The gust fronts that cross every meadow, as plain C++. GUST in Tools/Weather/motion.py is the same
// sum for the foliage, so a front that bends the grass reaches the horse's mane as it passes.
#include <algorithm>
#include <cmath>

namespace gust
{
struct Wind
{
    double x = 1, y = 0;   // world direction it blows toward, a unit vector
    double strength = .5;  // 0 calm, about .5 on a fair day, past 1 in a storm
    double clock = 0;      // Weather::WindClockAt, which runs faster in strong wind
};

namespace detail
{
inline double frac(double v) { return v - std::floor(v); }
inline double hash(double x, double y)
{
    x -= std::floor(x / 289) * 289;
    y -= std::floor(y / 289) * 289;
    double a = frac(x * .1031), b = frac(y * .1031), c = a;
    const double add = a * (b + 33.33) + b * (c + 33.33) + c * (a + 33.33);
    a += add, b += add, c += add;
    return frac((a + b) * c);
}
inline double noise(double x, double y)
{
    const double i = std::floor(x), j = std::floor(y);
    double u = x - i, v = y - j;
    u = u * u * (3 - 2 * u);
    v = v * v * (3 - 2 * v);
    const double low = std::lerp(hash(i, j), hash(i + 1, j), u), high = std::lerp(hash(i, j + 1), hash(i + 1, j + 1), u);
    return std::lerp(low, high, v);
}
} // namespace detail

// How much of a gust stands over a place now: 0 in the lull, 1 under the front.
inline double at(const Wind& w, double x, double y)
{
    const double along = x * w.x + y * w.y;
    const double front = std::sin(along * .0025 - w.clock * 2.4 + detail::noise(x * .0009, y * .0009) * 3);
    return std::pow(std::clamp(front * .5 + .5, 0., 1.), 3);
}

// Speed of the air there, cm/s.
inline double speed(const Wind& w, double x, double y) { return 450 * w.strength * (.3 + 1.4 * at(w, x, y)); }
} // namespace gust
