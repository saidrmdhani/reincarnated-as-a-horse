#pragma once
// Neigh: a placeholder whinny and an indrawn breath, synthesised as 16-bit mono PCM. Plain C++20
// with no Unreal types. Tools/Neigh/tests.cpp checks the levels and Tools/Neigh/main.cpp writes
// WAV files to listen to. A recorded or designed horse call should replace this (see README).
//
// The call is a few harmonics through two broad formants. Its pitch jumps up, then falls through
// a trill that quickens towards the end, which is what makes a whinny read as one. The head pose
// shakes at the same trill rate, so a witness can see the rhythm with the sound off.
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

// Pitch of the call relative to its base, from 0 to 1 through it.
inline double contour(double u)
{
    u = std::clamp(u, 0., 1.);
    if (u < .12)
        return .85 + .4 * u / .12;
    return 1.25 - .7 * std::pow((u - .12) / .88, 1.3);
}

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

inline double formantExact(double hz)
{
    const double a = (hz - 1000) / 500, b = (hz - 2400) / 700;
    return .35 + std::exp(-a * a) + .6 * std::exp(-b * b);
}

// The formant curve sampled every 12 Hz up to the Nyquist limit.
inline double formant(double hz)
{
    static const std::array<float, 1024> table = [] {
        std::array<float, 1024> t{};
        for (size_t i = 0; i < t.size(); ++i)
            t[i] = float(formantExact(double(i) * 12));
        return t;
    }();
    const double f = std::clamp(hz / 12, 0., double(table.size() - 2));
    const size_t i = size_t(f);
    return table[i] + (table[i + 1] - table[i]) * (f - double(i));
}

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
    const double base = (s <= 0 ? 520 : 600 + 60 * s) * pitch;
    std::vector<double> wave(size_t(count), 0.);
    detail::Noise breath{seed};
    uint32_t phase = 0, trill = 0;
    double weight[8] = {};
    for (int k = 1; k <= 7; ++k)
        weight[k] = 1 / std::pow(double(k), 1.1);
    double gain[8] = {};
    double glide = base;
    uint32_t trillStep = 0;
    for (int n = 0; n < count; ++n)
    {
        const double t = double(n) / kSampleRate, u = double(n) / count;
        // The contour and formants move slowly, so update them every 32 samples (1.5 ms).
        if (n % 32 == 0)
        {
            glide = base * contour(u);
            trillStep = detail::turns(trillHz(u));
            for (int k = 1; k <= 7; ++k)
                gain[k] = glide * 1.15 * k < kSampleRate * .45 ? detail::formant(glide * k) * weight[k] : 0;
        }
        trill += trillStep;
        const double wobble = detail::sine(trill);
        const double depth = .025 + .1 * u * (.5 + s);
        phase += detail::turns(glide * (1 + depth * wobble));
        double v = 0;
        for (int k = 1; k <= 7; ++k)
            v += detail::sine(phase * uint32_t(k)) * gain[k];
        // Fast onset, a trembling middle and a breathy tail.
        const double attack = std::min(1., t / .03);
        const double release = std::min(1., (1 - u) / .25);
        const double tremble = 1 - .35 * u * (.5 + .5 * wobble);
        const double air = breath.next(.35) * (.1 + .3 * u * u);
        wave[size_t(n)] = (v * tremble + air * 3) * attack * release;
    }
    return detail::normalise(wave, kPeak);
}

// The rush of air while a horse draws breath for a big call. Quieter than any call.
inline std::vector<int16_t> inhale(double seconds, uint32_t seed = 11)
{
    const int count = std::max(1, int(seconds * kSampleRate));
    std::vector<double> wave(size_t(count), 0.);
    detail::Noise air{seed};
    for (int n = 0; n < count; ++n)
    {
        const double u = double(n) / count;
        const double swell = std::min(1., u * 1.5) * std::min(1., (1 - u) / .1);
        wave[size_t(n)] = air.next(.08 + .12 * u) * swell;
    }
    return detail::normalise(wave, kPeak * .5);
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
