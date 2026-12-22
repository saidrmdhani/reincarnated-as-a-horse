#pragma once
// Hair that hangs from the horse and lags behind it, in plain C++. A strand is a chain of points in the
// world: it keeps its own speed when the horse stops, streams back at a gallop and answers the wind.
#include "Features/RideNaqeeb/Legs.h"

namespace ride
{
template <int N>
struct Strand
{
    std::array<Vec, N + 1> at{}, rate{}, shape{};
    double heave = 0; // how fast the root has been climbing, cm/s
    bool ready = false;

    struct Hair
    {
        double root = 300, tip = 12;  // pull towards the groomed shape at each end, per second squared
        double kink = 32;             // the sharpest turn between neighbouring links, degrees
        double air = 1.1;             // how firmly the air holds the hair, per second
        double damp = 1.2;            // loss to the world, per second
        double rub = 9;               // loss between neighbouring links, per second
        double weight = 1;            // share of gravity the hair feels
        double held = 0;              // share of a stride's bounce the muscles at the root take out of the hair
    };

    // `goal` is the groomed shape in the world this frame. `clear` pushes the far end of a link out of the body.
    template <class Clear>
    void step(double dt, const std::array<Vec, N + 1>& goal, Vec wind, const Hair& hair, Clear&& clear)
    {
        bool torn = !ready || dt > .25 || length(goal[0] - shape[0]) > 260;
        if (torn)
        {
            at = shape = goal;
            rate = {};
            heave = 0;
            ready = true;
            return;
        }
        if (dt <= 0)
            return;
        const int steps = std::clamp(int(std::ceil(dt * 120)), 1, 12);
        const double h = dt / steps;
        for (int s = 1; s <= steps; ++s)
        {
            std::array<Vec, N + 1> now;
            for (int i = 0; i <= N; ++i)
                now[i] = mix(shape[i], goal[i], double(s) / steps);
            // The hair rides up and down with the root instead of cracking like a whip at every stride.
            const double rise = (now[0].z - at[0].z) / h;
            heave += (rise - heave) * (1 - std::exp(-h / .3));
            for (Vec& p : at)
                p.z += (rise - heave) * hair.held * h;
            std::array<Vec, N + 1> next = at;
            next[0] = now[0];
            rate[0] = (now[0] - at[0]) * (1 / h);
            const double rub = 1 - std::exp(-hair.rub * h), hold = 1 - std::exp(-hair.air * h);
            for (int i = 1; i <= N; ++i)
            {
                const double u = N > 1 ? double(i - 1) / (N - 1) : 0;
                const double pull = hair.root * std::pow(hair.tip / hair.root, u);
                // The groomed shape hangs from where the strand is now, not from where it started.
                const Vec target = at[i - 1] + (now[i] - now[i - 1]);
                Vec& v = rate[i];
                v = v + (target - at[i]) * (pull * h) + (wind - v) * hold;
                v.z -= 981 * hair.weight * h;
                v = mix(v, rate[i - 1], rub) * std::exp(-hair.damp * h);
                next[i] = at[i] + v * h;
            }
            // Every link keeps its length and pulls on both of its ends, so a whip never gains speed.
            const double most = std::cos(hair.kink * kPi / 180), least = std::sin(hair.kink * kPi / 180);
            const auto stretch = [&](int i, double share) {
                const Vec d = next[i] - next[i - 1];
                const Vec fix = unit(d) * (length(now[i] - now[i - 1]) - length(d));
                next[i] = next[i] + fix * share;
                next[i - 1] = next[i - 1] - fix * (1 - share);
            };
            for (int pass = 0; pass < 4; ++pass)
                for (int i = 1; i <= N; ++i)
                    stretch(i, i == 1 ? 1 : .5);
            for (int i = 1; i <= N; ++i)
            {
                const Vec link = now[i] - now[i - 1];
                Vec way = unit(next[i] - next[i - 1]);
                if (i > 1)
                {
                    const Vec along = unit(between(now[i - 1] - now[i - 2], next[i - 1] - next[i - 2]).turn(link));
                    const double bend = dot(way, along);
                    if (bend < most)
                        way = unit(along * most + unit(way - along * bend) * least);
                }
                next[i] = clear(next[i - 1], next[i - 1] + way * length(link), i);
                rate[i] = (next[i] - at[i]) * (1 / h);
                const double fastest = length(rate[i]);
                if (fastest > 1600)
                    rate[i] = rate[i] * (1600 / fastest);
            }
            at = next;
        }
        shape = goal;
    }
};
} // namespace ride
