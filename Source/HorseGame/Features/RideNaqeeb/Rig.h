#pragma once
// Naqeeb's skeleton in component space, in plain C++ so the body, legs and hair can be posed and tested
// without Unreal. NaqeebAnim.cpp fills a Pose from the clips and writes it back.
//
// Axes  The model faces -X. +Y is its left and +Z is up. Centimetres and degrees.
//       A positive turn about +Y lifts the nose, or swings a hanging leg forward.
//       A positive turn about +Z looks right. A positive turn about +X leans right.
#include "Foundation/LowPoly.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace ride
{
using lowpoly::about;
using lowpoly::between;
using lowpoly::blend;
using lowpoly::cross;
using lowpoly::dot;
using lowpoly::length;
using lowpoly::Quat;
using lowpoly::unit;
using lowpoly::Vec;

inline constexpr Vec kForward{-1, 0, 0}, kLeft{0, 1, 0}, kUp{0, 0, 1};
inline constexpr double kPi = 3.14159265358979323846;

// Parents first.
enum Bone : int
{
    Root, Pelvis, Spine, Chest, Neck, Poll, Head, EarL, EarR,
    ScapulaL, UpperArmL, ForearmL, CannonFL, PasternFL, HoofFL,
    ScapulaR, UpperArmR, ForearmR, CannonFR, PasternFR, HoofFR,
    Tail1, Tail2, Tail3, Tail4, Tail5,
    ThighL, GaskinL, CannonHL, PasternHL, HoofHL,
    ThighR, GaskinR, CannonHR, PasternHR, HoofHR,
    kBones
};

inline constexpr int kParent[kBones] = {
    -1, Root, Pelvis, Spine, Chest, Neck, Poll, Head, Head,
    Chest, ScapulaL, UpperArmL, ForearmL, CannonFL, PasternFL,
    Chest, ScapulaR, UpperArmR, ForearmR, CannonFR, PasternFR,
    Pelvis, Tail1, Tail2, Tail3, Tail4,
    Pelvis, ThighL, GaskinL, CannonHL, PasternHL,
    Pelvis, ThighR, GaskinR, CannonHR, PasternHR};

inline constexpr const char* kName[kBones] = {
    "Root", "Pelvis", "Spine", "Chest", "Neck", "Poll", "Head", "Ear_L", "Ear_R",
    "Scapula_L", "UpperArm_L", "Forearm_L", "Cannon_F_L", "Pastern_F_L", "Hoof_F_L",
    "Scapula_R", "UpperArm_R", "Forearm_R", "Cannon_F_R", "Pastern_F_R", "Hoof_F_R",
    "Tail1", "Tail2", "Tail3", "Tail4", "Tail5",
    "Thigh_L", "Gaskin_L", "Cannon_H_L", "Pastern_H_L", "Hoof_H_L",
    "Thigh_R", "Gaskin_R", "Cannon_H_R", "Pastern_H_R", "Hoof_H_R"};

// Every bone that moves with a bone, itself included.
constexpr std::array<uint64_t, kBones> makeCarried()
{
    std::array<uint64_t, kBones> carried{};
    for (int i = kBones - 1; i >= 0; --i)
    {
        carried[i] |= uint64_t(1) << i;
        if (kParent[i] >= 0)
            carried[kParent[i]] |= carried[i];
    }
    return carried;
}
inline constexpr std::array<uint64_t, kBones> kCarried = makeCarried();

struct Pose
{
    std::array<Vec, kBones> at{};
    std::array<Quat, kBones> turn{};

    // Turns a bone and everything it carries about a point.
    void rotate(int bone, Quat q, Vec pivot)
    {
        for (int i = bone; i < kBones; ++i)
            if (kCarried[bone] >> i & 1)
            {
                at[i] = pivot + q.turn(at[i] - pivot);
                turn[i] = q * turn[i];
            }
    }
    void rotate(int bone, Quat q) { rotate(bone, q, at[bone]); }
    void shift(int bone, Vec by)
    {
        for (int i = bone; i < kBones; ++i)
            if (kCarried[bone] >> i & 1)
                at[i] = at[i] + by;
    }
};

// The skeleton at rest, from Naqeeb's Blender rig. Only native tests need it; the game reads the mesh.
inline Pose restPose()
{
    constexpr Vec at[kBones] = {
        {2.22, 0, .89}, {71.11, 0, 138.67}, {33.33, 0, 142.22}, {-20, 0, 142.67}, {-52.44, 0, 150.22}, {-81.33, 0, 186.67},
        {-110.22, 0, 203.56}, {-114.67, 8, 215.11}, {-122.22, -8, 215.11},
        {-40.44, 17.33, 149.78}, {-62.22, 17.33, 119.11}, {-51.56, 17.33, 95.11}, {-48.89, 17.33, 58.22}, {-45.33, 17.33, 21.78}, {-52, 17.33, 9.33},
        {-40.44, -17.33, 149.78}, {-69.78, -17.33, 119.11}, {-68, -17.33, 95.11}, {-72.44, -17.33, 58.22}, {-78.67, -17.33, 23.11}, {-86.67, -17.33, 10.22},
        {87.56, 0, 158.22}, {112, 0, 139.11}, {119.11, 0, 109.78}, {124, 0, 79.56}, {128.44, 0, 49.78},
        {68.44, 17.33, 142.22}, {58.22, 17.33, 111.11}, {102.22, 17.33, 69.78}, {108.44, 17.33, 21.78}, {102.67, 17.33, 8.89},
        {68.44, -17.33, 142.22}, {52.89, -17.33, 111.11}, {62.67, -17.33, 66.67}, {48.89, -17.33, 21.78}, {39.11, -17.33, 8.89}};
    Pose p;
    for (int i = 0; i < kBones; ++i)
        p.at[i] = at[i];
    return p;
}

inline double smooth(double t)
{
    t = std::clamp(t, 0., 1.);
    return t * t * (3 - 2 * t);
}
inline double smooth(double lo, double hi, double v) { return smooth((v - lo) / (hi - lo)); }
inline double mix(double a, double b, double t) { return a + (b - a) * t; }
inline Vec mix(Vec a, Vec b, double t) { return a + (b - a) * t; }
// A soft limit: gentle inputs pass through and large ones approach the limit.
inline double soften(double v, double limit) { return limit * std::tanh(v / limit); }
inline double flat(Vec v) { return std::hypot(v.x, v.y); }

// A damped spring, exact for a target that holds still during the step. Damping below 1 overshoots.
struct Spring
{
    double x = 0, v = 0;

    double step(double dt, double target, double stiffness, double damping)
    {
        const double w = stiffness, e = x - target, a = std::min(damping, .999) * w, r = std::sqrt(w * w - a * a);
        const double decay = std::exp(-a * dt), c = std::cos(r * dt), s = std::sin(r * dt) / r;
        x = target + decay * (e * c + (v + a * e) * s);
        v = decay * (v * c - (a * v + w * w * e) * s);
        return x;
    }
};
} // namespace ride
