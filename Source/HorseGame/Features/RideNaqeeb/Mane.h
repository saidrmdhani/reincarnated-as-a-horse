#pragma once
// Naqeeb's mane and forelock, in plain C++. Each lock is rooted along the crest and free at its far edge.
// It lags behind the neck, lifts in the air a gallop makes, rolls in a crosswind and falls back into place.
// The bones and their pose at rest come from Art/RideNaqeeb/Naqeeb-Bay.blend.
#include "Features/RideNaqeeb/Strand.h"

namespace ride
{
inline constexpr int kLocks = 8;

struct Lock
{
    const char* name;
    Vec root, reach;    // component space, and from the root to the free edge
    double follow[4];   // how much the root moves with the chest, neck, poll and head
    double spring;      // pull back into place, per second squared
};

// Neighbours swing at slightly different rates, so the crest ripples.
inline constexpr Lock kMane[kLocks] = {
    {"Mane1", {-109.20, 0, 202.21}, {11.45, 0, 11.78}, {0, .01, .14, .85}, 250},
    {"Mane2", {-104.23, 0, 199.16}, {17.71, 0, 8.70}, {0, .08, .31, .61}, 215},
    {"Mane3", {-94.62, 0, 196.63}, {20.33, 0, 4.29}, {0, .27, .54, .19}, 185},
    {"Mane4", {-85.05, 0, 192.23}, {21.23, 0, -1.22}, {0, .59, .39, .02}, 170},
    {"Mane5", {-74.13, 0, 181.82}, {19.88, 0, -1.54}, {.06, .84, .10, 0}, 180},
    {"Mane6", {-60.37, 0, 166.70}, {16.94, 0, 5.01}, {.41, .59, 0, 0}, 210},
    {"Mane7", {-49.67, 0, 165.39}, {20.06, 0, -.61}, {.66, .34, 0, 0}, 240},
    {"Forelock", {-105.30, 0, 214.90}, {-23.90, -5.30, -10.20}, {0, 0, 0, 1}, 190}};

struct Mane
{
    static constexpr double kLift = 32, kRoll = 13; // degrees

    std::array<Vec, kLocks> at{};
    std::array<Quat, kLocks> turn{};

    void step(double dt, const Pose& p, const Pose& rest, const Frame& f, Vec wind, double clock)
    {
        for (int i = 0; i < kLocks; ++i)
        {
            const Lock& lock = kMane[i];
            Vec root;
            Quat base;
            double total = 0;
            for (int b = 0; b < 4; ++b)
                if (const double share = lock.follow[b]; share > 0)
                {
                    const int bone = Chest + b;
                    total += share;
                    root = root + (p.at[bone] + p.turn[bone].turn(lock.root - rest.at[bone])) * share;
                    base = blend(base, p.turn[bone], share / total);
                }
            const Vec along = unit(lock.reach), side = unit(cross(along, kUp)), up = cross(side, along);
            const double reach = length(lock.reach);

            // Air that meets the crest gets under the free edge, and never evenly.
            const Vec meets = wind - hair[i].rate[0];
            const double flutter = 1 + .4 * std::sin(clock * (17 + 1.7 * i) + 2.1 * i) * std::sin(clock * 5.3 + i);
            const Vec outward = f.turn.turn(base.turn(up));
            const Vec air = wind + outward * (.42 * length(meets) * flutter);
            hair[i].step(dt, {f.out(root), f.out(root + base.turn(lock.reach))}, air, {lock.spring, lock.spring, 180, 3, .6, 8, 0}, [&](Vec, Vec tip, int) {
                // The lock lies on the neck and cannot fold right over.
                const Vec v = base.inverse().turn(f.in(tip) - root);
                const double lift = std::atan2(dot(v, up), std::max(dot(v, along), 1e-3)) * 180 / kPi;
                const double held = std::clamp(lift, -3., 60.);
                if (held == lift)
                    return tip;
                const Vec flatten = along * std::cos(held * kPi / 180) + up * std::sin(held * kPi / 180);
                return f.out(root + base.turn(unit(flatten + side * (dot(v, side) / reach)) * reach));
            });

            const Vec v = base.inverse().turn(f.in(hair[i].at[1]) - f.in(hair[i].at[0]));
            const double lift = std::atan2(dot(v, up), std::max(dot(v, along), 1e-3)) * 180 / kPi;
            const double lean = std::asin(std::clamp(dot(v, side) / reach, -1., 1.)) * 180 / kPi;
            at[i] = root;
            turn[i] = base * about(along, soften(lean, kRoll)) * about(up, -soften(lean * .35, 6)) *
                      about(side, lift > 0 ? soften(lift, kLift) : lift);
        }
    }

private:
    std::array<Strand<1>, kLocks> hair;
};
} // namespace ride
