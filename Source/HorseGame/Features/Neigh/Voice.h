#pragma once
// Shared horse voice. Tools/Neigh/build.sh renders the calls offline.
#include "Features/Neigh/Call.h"
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace neigh
{
inline constexpr int kSampleRate = 22050;
inline constexpr double kPeak = .89; // -1 dBFS

// The trill rate at a point of a call, from 0 to 1. Shared by the voice and the head shake.
inline double trillHz(double u) { return 8.5 + 4 * std::clamp(u, 0., 1.); }

namespace detail
{
// Sine of a phase held as a fraction of a turn in 32 bits, so harmonics wrap for free.
inline float sine(uint32_t phase)
{
    static const std::array<float, 4097> table = [] {
        std::array<float, 4097> t{};
        for (size_t i = 0; i < t.size(); ++i)
            t[i] = float(std::sin(2 * 3.14159265358979 * double(i) / 4096));
        return t;
    }();
    const uint32_t i = phase >> 20;
    const float k = float(phase & 0xfffff) * (1.f / 1048576);
    return table[i] + (table[i + 1] - table[i]) * k;
}

inline uint32_t turns(double hz) { return uint32_t(int64_t(hz / kSampleRate * 4294967296.)); }

struct Noise
{
    uint32_t state;
    double low = 0;
    // White noise through a one-pole low-pass. Smaller k is darker.
    double next(double k)
    {
        state = state * 1664525u + 1013904223u;
        const double white = double(state >> 8) / double(1u << 24) * 2 - 1;
        low += (white - low) * k;
        return low;
    }
};

inline std::vector<int16_t> normalise(const std::vector<double>& wave, double peak)
{
    double top = 1e-9;
    for (double v : wave)
        top = std::max(top, std::abs(v));
    std::vector<int16_t> out(wave.size());
    for (size_t i = 0; i < wave.size(); ++i)
        out[i] = int16_t(std::lround(wave[i] / top * peak * 32767));
    return out;
}
} // namespace detail

// A call of the given strength (see Call.h) at a pitch relative to the horse's base voice. It
// lasts exactly the call's length; the engine fades it early when someone cuts in.
inline std::vector<int16_t> whinny(double s, double pitch, double seconds, uint32_t seed = 7)
{
    const int count = std::max(1, int(seconds * kSampleRate));
    std::vector<double> wave(size_t(count), 0.);
    detail::Noise breath{seed}, jitter{seed ^ 0xb47du};
    uint32_t throat = 0, whistle = 0, trill = 0;
    double dark = 0;
    const double lift = s > 0 ? .55 + .45 * s : 0;
    for (int n = 0; n < count; ++n)
    {
        const double t = double(n) / kSampleRate, u = double(n) / std::max(1, count - 1);
        const double arc = std::min(1., u * 5) * (1 - u);
        const double rough = jitter.next(.012);
        trill += detail::turns(trillHz(u) * (1 + .35 * rough));
        const double flutter = detail::sine(trill);
        const double pulse = .5 + .5 * flutter;
        // A low, uneven nicker continues under the descending upper register.
        const double base = 142 - 38 * u + (41 + 185 * lift) * arc;
        throat += detail::turns(pitch * base * (1 + .29 * rough + .084 * flutter));
        const double chest = detail::sine(throat) + .62 * detail::sine(throat * 2)
                           + .43 * detail::sine(throat * 3) + .22 * detail::sine(throat * 5)
                           + .11 * detail::sine(throat * 7);
        whistle += detail::turns(pitch * (480 + 675 * arc - 152 * u)
                                * (1 + .21 * rough + .09 * u * flutter));
        const double cry = detail::sine(whistle) + .27 * detail::sine(whistle * 2);
        const double hiss = breath.next(.42);
        dark += .09 * (hiss - dark);
        const double air = (hiss - dark) * (.42 + 1.25 * u * u);
        const double open = std::min(1., t * 19) * std::min(1., (1 - u) * 3.3);
        const double voiced = chest * (.37 + .59 * pulse) + cry * lift * arc * 1.26;
        wave[size_t(n)] = open * (voiced * (1 - .57 * u) + air * (.45 + .55 * pulse));
    }
    return detail::normalise(wave, kPeak);
}

// The rush of air while a horse draws breath for a big call. Quieter than any call.
inline std::vector<int16_t> inhale(double seconds, uint32_t seed = 11)
{
    const int count = std::max(1, int(seconds * kSampleRate));
    std::vector<double> wave(size_t(count), 0.);
    detail::Noise air{seed}, turbulence{seed + 1};
    double low = 0;
    for (int n = 0; n < count; ++n)
    {
        const double u = double(n) / std::max(1, count - 1);
        const double swell = std::min(1., u * 4) * std::min(1., (1 - u) * 4);
        const double rush = air.next(.13 + .22 * swell);
        low += .084 * (rush - low);
        const double flutter = detail::sine(detail::turns(14 * u + 5 * u * u));
        wave[size_t(n)] = (rush - low) * swell * (.77 + .13 * flutter + turbulence.next(.005));
    }
    return detail::normalise(wave, kPeak * .38);
}

// Root-mean-square level of a buffer, 0 to 1 of full scale.
inline double rms(const std::vector<int16_t>& pcm, size_t from = 0, size_t to = SIZE_MAX)
{
    to = std::min(to, pcm.size());
    if (from >= to)
        return 0;
    double sum = 0;
    for (size_t i = from; i < to; ++i)
        sum += double(pcm[i]) * pcm[i];
    return std::sqrt(sum / double(to - from)) / 32767;
}
} // namespace neigh
