#pragma once
// Neigh: the caller's breath, toss and trill, and a listener's ears, as turns of Naqeeb's bones.
// Plain C++20 with no Unreal types. Tools/Neigh/tests.cpp checks it on the real rest pose.
//
// Space  Unreal component space of the Naqeeb mesh: cm, the horse faces -X, +Y is lateral, +Z up.
//        A positive turn about +Y lifts the muzzle and tips an ear back.
// Jaw    The rig has no jaw bone. The head lifts against the neck instead, so the muzzle opens
//        away from the chest as the call sounds. A Jaw bone would replace this (see README).
#include "Features/Neigh/Call.h"
#include "Features/Neigh/Voice.h"
#include "Foundation/LowPoly.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace neigh
{
using lowpoly::about;
using lowpoly::BoneTurn;
using lowpoly::Joint;
using lowpoly::Quat;
using lowpoly::Vec;

inline constexpr double kPi = 3.14159265358979;
inline constexpr double kCutSeconds = .7; // how long an interrupted horse looks put out

inline double smooth(double t)
{
    t = std::clamp(t, 0., 1.);
    return t * t * (3 - 2 * t);
}

// How strongly the voice sounds at a moment, 0 to 1. Since and cut count seconds from the release
// and from the interruption; negative means it has not happened.
inline double envelope(double since, double length, double cut = -1)
{
    if (since < 0 || since >= length || length <= 0)
        return 0;
    const double rise = smooth(since / .1), fall = smooth((length - since) / std::min(.25, length * .4));
    const double cutOff = cut < 0 ? 1 : std::max(0., 1 - cut / .12);
    return rise * fall * cutOff;
}

// Turns about +Z that carry straight ahead onto a direction in component space, in degrees.
inline double bearing(Vec toSound) { return std::atan2(-toSound.y, -toSound.x) * 180 / kPi; }

// One frame of a horse's voice and attention.
struct Moment
{
    double draw = 0; // breath drawn so far, 0 to 1
    double since = -1; // seconds since the latest release, negative when there is none
    double length = 0, strength = 0; // of that call
    double cut = -1; // seconds since someone cut that call short, negative when nobody did
    double listen = 0; // how intently the ears follow another horse's call, 0 to 1
    double bearing = 0; // degrees about +Z from straight ahead to that call
};

class Body
{
public:
    // Joints of the Naqeeb rig at rest, parents first. False when a needed joint is missing.
    bool setup(const std::vector<Joint>& rest)
    {
        auto find = [&](const char* name) {
            for (size_t i = 0; i < rest.size(); ++i)
                if (rest[i].name == name)
                    return int(i);
            return -1;
        };
        neck = find("Neck"), head = find("Head");
        ears = {find("Ear_L"), find("Ear_R")};
        ready = neck >= 0 && head > neck && ears[0] > head && ears[1] > head;
        return ready;
    }
    bool isReady() const { return ready; }

    // Degrees the head trembles with the trill at a moment of the call.
    static double trill(const Moment& m)
    {
        if (m.since < 0 || m.length <= 0)
            return 0;
        const double u = m.since / m.length;
        // The phase of a trill that quickens linearly through the call.
        const double turns = (8.5 + 2 * u) * m.since;
        return (1.5 + 3 * m.strength) * envelope(m.since, m.length, m.cut) * std::sin(2 * kPi * turns);
    }

    std::vector<BoneTurn> pose(const Moment& m) const
    {
        std::vector<BoneTurn> out;
        if (!ready)
            return out;
        const double draw = smooth(m.draw);
        const double voice = envelope(m.since, m.length, m.cut);
        const bool tap = m.strength <= 0;
        // Put out: ears flick back and the head ducks.
        double put = 0;
        if (m.cut >= 0 && m.cut < kCutSeconds)
            put = smooth(m.cut / .1) * smooth((kCutSeconds - m.cut) / .35);
        const double shake = trill(m);
        const double listen = std::clamp(m.listen, 0., 1.);
        const double glance = std::clamp(.3 * m.bearing, -20., 20.) * listen;

        // Coil while drawing breath, then toss the head up as the call comes out.
        const double neckLift = -6 * draw + (tap ? 9 : 10 + 12 * m.strength) * voice - 8 * put;
        const double headLift = -10 * draw + (tap ? 6 : 8 + 10 * m.strength) * voice + .6 * shake;
        const double earTip = -18 * draw - 14 * voice + 45 * put;
        const double earTurn = std::clamp(m.bearing, -110., 110.) * listen - glance;
        if (draw <= 0 && voice <= 0 && put <= 0 && listen <= 0)
            return out;
        out.push_back({neck, about({0, 0, 1}, glance) * about({0, 1, 0}, neckLift), {}, 0});
        out.push_back({head, about({0, 0, 1}, shake) * about({0, 1, 0}, headLift), {}, 0});
        for (int ear : ears)
            out.push_back({ear, about({0, 0, 1}, earTurn) * about({0, 1, 0}, earTip), {}, 0});
        return out;
    }

private:
    int neck = -1, head = -1;
    std::array<int, 2> ears{-1, -1};
    bool ready = false;
};
} // namespace neigh
