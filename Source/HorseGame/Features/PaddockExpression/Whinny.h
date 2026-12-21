#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace whinny
{
inline constexpr int Rate = 24000;
inline double seconds(double strength) { return .39 + .76 * strength; }
inline float charge(double elapsed) { return float(std::clamp((elapsed - .13) / .82, 0., 1.)); }

// Two independent pitches: a high whistle breaking over a lower, pulsing throat tone.
// The short call stays breathier, the long call trails into a descending trill.
inline std::vector<int16_t> voice(double strength, double tuning)
{
    constexpr double tau = 6.283185307179586;
    const double length = seconds(strength);
    std::vector<int16_t> pcm(size_t(Rate * length));
    double throat = 0, whistle = 0, noise = 0;
    uint32_t state = 781;
    for (size_t i = 0; i < pcm.size(); ++i)
    {
        const double t = double(i) / Rate, u = t / length;
        const double tremolo = std::sin(tau * (6.4 * t + 1.35 * t * t));
        const double arc = std::sin(std::min(1., u * 2.5) * (tau * .25)) * (1 - u);
        throat += tau / Rate * tuning * (152 + 166 * arc + 18 * tremolo);
        whistle += tau / Rate * tuning * (610 + (545 + 235 * strength) * arc + 37 * tremolo - 215 * u);
        state = state * 1664525u + 1013904223u;
        const double air = double(state >> 16) / 32768. - 1.;
        noise += .29 * (air - noise);
        const double chest = std::sin(throat) + .55 * std::sin(2 * throat) + .36 * std::sin(3 * throat) + .17 * std::sin(5 * throat);
        const double ring = std::sin(whistle + .25 * std::sin(throat)) + .18 * std::sin(2 * whistle);
        const double env = std::min(1., t * 33) * std::min(1., (1 - u) * 3.5) * (.76 + .24 * tremolo);
        pcm[i] = int16_t(8500 * env * (.68 * chest + (.82 - .6 * u) * ring + noise * (.18 + .8 * u)));
    }
    return pcm;
}
}
