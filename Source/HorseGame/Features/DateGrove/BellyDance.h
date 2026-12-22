#pragma once
// DateGrove: the belly dance and the bite, as turns of Naqeeb's bones. Plain C++20 with no Unreal
// types. Tools/DateGrove/tests.cpp checks it on the real rest pose and preview.py renders it.
//
// Space   Unreal component space of the Naqeeb mesh: cm, the horse faces -X, +Y is lateral, +Z up.
// Hooves  The body moves over planted hooves. Each leg is solved from the shoulder or hip down to
//         the pastern, which keeps its rest place and rotation.
#include "Foundation/CommandLine.h"
#include "Foundation/LowPoly.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace dategrove
{
using namespace lowpoly;

// How the body departs from standing. Degrees and centimetres.
struct Steps
{
    Vec body; // sideways, forward and up
    double hipRoll = 0, hipYaw = 0, hipPitch = 0;
    double chestRoll = 0, chestYaw = 0, chestPitch = 0;
    double neckYaw = 0, neckPitch = 0, headRoll = 0;
    double tail = 0, tailLag = .5; // swing, and how far each segment trails the last, in radians
};

inline Steps mix(const Steps& a, const Steps& b, double t)
{
    auto m = [t](double p, double q) { return p + (q - p) * t; };
    Steps s;
    s.body = a.body + (b.body - a.body) * t;
    s.hipRoll = m(a.hipRoll, b.hipRoll), s.hipYaw = m(a.hipYaw, b.hipYaw), s.hipPitch = m(a.hipPitch, b.hipPitch);
    s.chestRoll = m(a.chestRoll, b.chestRoll), s.chestYaw = m(a.chestYaw, b.chestYaw);
    s.chestPitch = m(a.chestPitch, b.chestPitch);
    s.neckYaw = m(a.neckYaw, b.neckYaw), s.neckPitch = m(a.neckPitch, b.neckPitch), s.headRoll = m(a.headRoll, b.headRoll);
    s.tail = m(a.tail, b.tail), s.tailLag = m(a.tailLag, b.tailLag);
    return s;
}

// Four moves of four beats each. The hips lead, the chest answers and the head stays calm.
inline Steps figure(int move, double beat)
{
    const double half = 3.14159265358979 * beat; // one sway every two beats
    const double s = std::sin(half), c = std::cos(half);
    Steps p;
    p.body.z = -5; // soft knees leave the legs room to reach
    switch (((move % 4) + 4) % 4)
    {
    case 0: // Hip sways: out and up on each beat, with the chest held back.
        p.body.y = 13 * s;
        p.hipRoll = 11 * s, p.hipYaw = 11 * s;
        p.chestRoll = -4 * s, p.chestYaw = -7 * s;
        p.neckYaw = -9 * s, p.headRoll = 9 * s;
        p.tail = 45 * s;
        break;
    case 1: // Hip circles.
        p.body = {7 * c, 11 * s, -5};
        p.hipRoll = 8 * s, p.hipPitch = 4 * c, p.hipYaw = 9 * c;
        p.chestYaw = -6 * c;
        p.neckYaw = -8 * c, p.neckPitch = 5 * s;
        p.tail = 50 * c, p.tailLag = .8;
        break;
    case 2: // Belly wave, travelling from the hips to the poll.
        p.body = {0, 3 * std::sin(half / 2), -5 + 2 * s};
        p.hipPitch = 6 * s;
        p.chestPitch = 6 * std::sin(half - 1.6);
        p.neckPitch = 16 * std::sin(half - 2.6);
        p.tail = 30 * std::sin(half / 2);
        break;
    default: // Shimmy: six quick shakes a second over a slow sway.
    {
        const double shake = std::sin(6 * half);
        p.body.y = 8 * s;
        p.hipRoll = 5 * s + 4 * shake, p.hipYaw = 3 * shake;
        p.chestRoll = -3 * shake;
        p.neckYaw = 10 * s, p.headRoll = -9 * s;
        p.tail = 28 * s + 14 * shake;
    }
    }
    return p;
}

// The dance at a beat of server time. Moves melt into each other over the last half beat.
inline Steps stepsAt(double beat)
{
    const double four = std::floor(beat / 4);
    const double t = std::clamp((beat - 4 * four - 3.5) / .5, 0., 1.);
    const int move = int(std::fmod(four, 4.));
    return mix(figure(move, beat), figure(move + 1, beat), t * t * (3 - 2 * t));
}

class Dancer
{
public:
    // Joints of the Naqeeb rig at rest, parents first. False when a needed joint is missing.
    bool setup(std::vector<Joint> rest)
    {
        joints = std::move(rest);
        turned.assign(joints.size(), Quat{});
        placed.assign(joints.size(), Vec{});
        pelvis = find("Pelvis"), spine = find("Spine"), chest = find("Chest");
        neck = find("Neck"), poll = find("Poll"), head = find("Head");
        bool ok = pelvis >= 0 && spine >= 0 && chest >= 0 && neck >= 0 && poll >= 0 && head >= 0;
        const char* const tails[] = {"Tail1", "Tail2", "Tail3", "Tail4", "Tail5"};
        for (int i = 0; i < 5; ++i)
            ok &= (tail[size_t(i)] = find(tails[i])) >= 0;
        int leg = 0;
        for (const char* side : {"_L", "_R"})
        {
            legs[size_t(leg++)] = chain({"Scapula", "UpperArm", "Forearm", "Cannon_F", "Pastern_F"}, side);
            legs[size_t(leg++)] = chain({"Thigh", "Gaskin", "Cannon_H", "Pastern_H"}, side);
        }
        for (const std::vector<int>& l : legs)
            for (int j : l)
                ok &= j >= 0;
        for (size_t i = 0; i < joints.size(); ++i)
            ok &= joints[i].parent < int(i);
        ready = ok;
        return ok;
    }
    bool isReady() const { return ready; }

    // Turns for one frame. Dance scales the whole performance and bite lowers the muzzle to the
    // tray, a point in component space.
    std::vector<BoneTurn> pose(double beat, double dance, double bite, Vec tray)
    {
        std::vector<BoneTurn> out;
        if (!ready || (dance <= 0 && bite <= 0))
            return out;
        Steps s = mix(Steps{}, stepsAt(beat), dance);
        if (bite > 0)
        {
            // Bow over the front feet so the lips reach the tray.
            s.body = s.body + Vec{-12, 0, -1} * bite;
            s.hipPitch -= 2 * bite, s.chestPitch -= 7 * bite;
        }
        for (size_t i = 0; i < joints.size(); ++i)
            turned[i] = Quat{};
        placed[size_t(pelvis)] = at(pelvis) + s.body;
        turned[size_t(pelvis)] = lean(s.hipRoll, s.hipPitch, s.hipYaw);
        turned[size_t(chest)] = lean(s.chestRoll, s.chestPitch, s.chestYaw);
        // The belly bends halfway between the hips and the chest.
        turned[size_t(spine)] = lean((s.hipRoll + s.chestRoll) / 2, (s.hipPitch + s.chestPitch) / 2, (s.hipYaw + s.chestYaw) / 2);
        place(spine), place(chest), place(neck);
        turned[size_t(neck)] = lean(0, s.neckPitch * .6, s.neckYaw * .6);
        turned[size_t(poll)] = lean(0, s.neckPitch * .3, s.neckYaw);
        // The face stays level and forward while the neck moves beneath it.
        turned[size_t(head)] = lean(s.headRoll, 0, s.neckYaw * .3);
        place(poll), place(head);
        if (bite > 0)
            reach(bite, tray);
        for (int i = 0; i < 5; ++i)
        {
            const double swing = s.tail * (.35 + .2 * i) * std::cos(s.tailLag * i * .5);
            turned[size_t(tail[size_t(i)])] = about({0, 0, 1}, swing) * turned[size_t(pelvis)];
        }
        for (const std::vector<int>& leg : legs)
            plant(leg);
        // Children that nobody posed ride along with their parent.
        std::vector<char> posed(joints.size(), 0);
        for (int j : {pelvis, spine, chest, neck, poll, head})
            posed[size_t(j)] = 1;
        for (int j : tail)
            posed[size_t(j)] = 1;
        for (const std::vector<int>& leg : legs)
            for (int j : leg)
                posed[size_t(j)] = 1;
        for (size_t i = 0; i < joints.size(); ++i)
        {
            const int up = joints[i].parent;
            const Quat parent = up < 0 ? Quat{} : turned[size_t(up)];
            if (!posed[i])
            {
                turned[i] = parent;
                continue;
            }
            const bool moves = int(i) == pelvis;
            out.push_back({int(i), turned[i] * parent.inverse(), moves ? s.body : Vec{}});
        }
        return out;
    }

    const std::vector<Joint>& rest() const { return joints; }
    // From the Head joint to the lips at rest.
    static constexpr Vec kMuzzle{-27.6, 0, -36};

private:
    Vec at(int j) const { return joints[size_t(j)].at; }

    int find(std::string_view name) const
    {
        for (size_t i = 0; i < joints.size(); ++i)
            if (cmdline::sameIgnoringCase(joints[i].name, name))
                return int(i);
        return -1;
    }

    std::vector<int> chain(std::initializer_list<const char*> names, const char* side) const
    {
        std::vector<int> found;
        for (const char* name : names)
            found.push_back(find(std::string(name) + side));
        return found;
    }

    static Quat lean(double roll, double pitch, double yaw)
    {
        return about({0, 0, 1}, yaw) * about({0, 1, 0}, pitch) * about({1, 0, 0}, roll);
    }

    void place(int j)
    {
        const int up = joints[size_t(j)].parent;
        placed[size_t(j)] = placed[size_t(up)] + turned[size_t(up)].turn(at(j) - at(up));
    }

    // FABRIK: keep every segment's length while the last point goes to the goal.
    static void solve(std::vector<Vec>& p, Vec goal)
    {
        const Vec base = p.front();
        std::vector<double> size;
        for (size_t i = 0; i + 1 < p.size(); ++i)
            size.push_back(length(p[i + 1] - p[i]));
        for (int pass = 0; pass < 40 && length(p.back() - goal) > .01; ++pass)
        {
            p.back() = goal;
            for (size_t i = p.size() - 1; i > 0; --i)
                p[i - 1] = p[i] + unit(p[i - 1] - p[i]) * size[i - 1];
            p.front() = base;
            for (size_t i = 0; i + 1 < p.size(); ++i)
                p[i + 1] = p[i] + unit(p[i + 1] - p[i]) * size[i];
        }
    }

    // Leg joints run from the shoulder or hip to the pastern, which stays where it stood.
    void plant(const std::vector<int>& leg)
    {
        place(leg.front());
        const Vec moved = placed[size_t(leg.front())] - at(leg.front());
        std::vector<Vec> p;
        for (int j : leg)
            p.push_back(at(j) + moved);
        solve(p, at(leg.back()));
        for (size_t i = 0; i + 1 < leg.size(); ++i)
        {
            turned[size_t(leg[i])] = between(at(leg[i + 1]) - at(leg[i]), p[i + 1] - p[i]);
            placed[size_t(leg[i + 1])] = p[i + 1];
        }
        turned[size_t(leg.back())] = Quat{};
    }

    void reach(double bite, Vec tray)
    {
        const Vec lips = placed[size_t(head)] + turned[size_t(head)].turn(kMuzzle);
        std::vector<Vec> p{placed[size_t(neck)], placed[size_t(poll)], placed[size_t(head)], lips};
        solve(p, tray);
        // Ease each segment's direction, so the head swings down on an arc.
        const int joint[] = {neck, poll, head};
        for (size_t i = 0; i < 3; ++i)
        {
            const Vec from = i < 2 ? at(joint[i + 1]) - at(joint[i]) : kMuzzle;
            const Quat full = between(turned[size_t(joint[i])].turn(from), p[i + 1] - p[i]);
            const double sine = std::sqrt(full.x * full.x + full.y * full.y + full.z * full.z);
            const double degrees = 2 * std::atan2(sine, full.w) * 180 / 3.14159265358979;
            const Quat part = sine < 1e-9 ? Quat{} : about({full.x / sine, full.y / sine, full.z / sine}, degrees * bite);
            turned[size_t(joint[i])] = part * turned[size_t(joint[i])];
        }
        place(poll), place(head);
    }

    std::vector<Joint> joints;
    std::vector<Quat> turned; // whole turn of each joint from rest
    std::vector<Vec> placed;
    int pelvis = -1, spine = -1, chest = -1, neck = -1, poll = -1, head = -1;
    std::array<int, 5> tail{};
    std::array<std::vector<int>, 4> legs;
    bool ready = false;
};
} // namespace dategrove
