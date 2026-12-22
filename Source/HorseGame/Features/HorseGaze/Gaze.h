#pragma once
// Where Naqeeb is looking, how the neck carries it and how it eases home.
// Plain C++20 with no Unreal types, so Tools/HorseGaze/build.sh checks it offline.
//
// A gaze is a yaw and a pitch in degrees, relative to the horse's body. Positive yaw looks to the
// horse's right and positive pitch looks up. The body never turns; only the neck, head and ears do.
#include "Foundation/LowPoly.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace horsegaze
{
using lowpoly::BoneTurn;
using lowpoly::Joint;
using lowpoly::Quat;
using lowpoly::Vec;

// The neck's comfortable arc. A horse can bend further, but not while it keeps a straight course.
inline constexpr double kMaxYaw = 70;
inline constexpr double kMaxPitch = 20;
inline constexpr double kMinPitch = -30;
// Degrees per unit of Unreal's mouse axis (0.07 per pixel by default), the same as the riding
// camera's, so the free-look camera swings with the head. About 500 px reaches the limit.
inline constexpr double kMouseDegrees = 2;
// Per-second rates of the exponential ease. The head leads, the neck follows, the ears trail.
inline constexpr double kHeadRate = 14, kNeckRate = 6, kEarRate = 4;
// How the whole turn is shared along the neck. The head's share uses the faster ease.
inline constexpr double kNeckShare = .35, kPollShare = .25, kHeadShare = .4;
// The ears swivel further than the head, toward where it looks, and prick forward.
inline constexpr double kEarSwivel = .5, kEarPrick = 14;
// Below this, in degrees, a turn is not worth posing.
inline constexpr double kSettled = .05;

struct Aim
{
    double yaw = 0, pitch = 0;
    friend bool operator==(Aim a, Aim b) { return a.yaw == b.yaw && a.pitch == b.pitch; }
};

inline bool isDirection(Aim a) { return std::isfinite(a.yaw) && std::isfinite(a.pitch); }

// Holds any request inside the comfortable arc. Not-a-number becomes straight ahead.
inline Aim clampAim(Aim a)
{
    if (!isDirection(a))
        return {};
    return {std::clamp(a.yaw, -kMaxYaw, kMaxYaw), std::clamp(a.pitch, kMinPitch, kMaxPitch)};
}

// Whole degrees, as the server stores and replicates them.
inline Aim quantize(Aim a)
{
    const Aim c = clampAim(a);
    return {std::round(c.yaw), std::round(c.pitch)};
}

// One frame of mouse movement while the look button is held. Mouse up looks up.
inline Aim steer(Aim from, double mouseX, double mouseY)
{
    if (!std::isfinite(mouseX) || !std::isfinite(mouseY))
        return clampAim(from);
    return clampAim({from.yaw + mouseX * kMouseDegrees, from.pitch + mouseY * kMouseDegrees});
}

// The gaze direction that points from a horse facing bodyYaw (degrees about up, Unreal's sense)
// at a target offset (dx, dy, dz) in world centimetres. Not clamped.
inline Aim toward(double bodyYaw, double dx, double dy, double dz)
{
    constexpr double toDeg = 180 / 3.14159265358979;
    const double flat = std::sqrt(dx * dx + dy * dy);
    if (flat < 1e-6 && std::abs(dz) < 1e-6)
        return {};
    double yaw = std::atan2(dy, dx) * toDeg - bodyYaw;
    yaw = std::remainder(yaw, 360.0);
    return {yaw, std::atan2(dz, flat) * toDeg};
}

inline double ease(double value, double target, double rate, double dt)
{
    if (!(dt > 0))
        return value;
    return target + (value - target) * std::exp(-rate * dt);
}

// The eased gaze on one peer. Every peer eases from the same replicated target.
struct Follow
{
    Aim head, neck, ears;

    void step(Aim target, double dt)
    {
        const Aim t = clampAim(target);
        head = {ease(head.yaw, t.yaw, kHeadRate, dt), ease(head.pitch, t.pitch, kHeadRate, dt)};
        neck = {ease(neck.yaw, t.yaw, kNeckRate, dt), ease(neck.pitch, t.pitch, kNeckRate, dt)};
        ears = {ease(ears.yaw, t.yaw, kEarRate, dt), ease(ears.pitch, t.pitch, kEarRate, dt)};
    }
    // A horse that arrives already looking somewhere shows it at once.
    void snap(Aim target)
    {
        head = neck = ears = clampAim(target);
    }
    // The direction the head points, relative to the body.
    Aim shown() const
    {
        return {neck.yaw * (kNeckShare + kPollShare) + head.yaw * kHeadShare,
                neck.pitch * (kNeckShare + kPollShare) + head.pitch * kHeadShare};
    }
    bool home() const
    {
        for (const Aim& a : {head, neck, ears})
            if (std::abs(a.yaw) > kSettled || std::abs(a.pitch) > kSettled)
                return false;
        return true;
    }
};

// Send the latest look again if the server has not answered within this many seconds.
inline constexpr double kAnswerSeconds = 1;

// The rider's latest request. The server echoes the number of the last one it answered.
struct Request
{
    std::uint8_t number = 0;
    bool waiting = false; // the server has not answered this number yet
    double age = 0;

    bool due() const { return waiting && age >= kAnswerSeconds; }
    // Sending the same look again keeps its number, so an answer that was only slow still counts.
    void send(bool sameLook)
    {
        if (!sameLook)
            ++number;
        waiting = true;
        age = 0;
    }
    void answer(std::uint8_t answered)
    {
        if (answered == number)
            waiting = false;
    }
};

// Turns Naqeeb's neck, poll, head and ears. Component space: the model faces -X, +Z is up.
class Poser
{
public:
    // Joints of the Naqeeb rig at rest, parents first. False when a needed joint is missing.
    bool setup(std::vector<Joint> rest)
    {
        joints = std::move(rest);
        bool ok = true;
        auto find = [&](const std::string& name) {
            for (size_t i = 0; i < joints.size(); ++i)
                if (joints[i].name == name)
                    return int(i);
            ok = false;
            return 0;
        };
        neck = find("Neck"), poll = find("Poll"), head = find("Head");
        ears = {find("Ear_L"), find("Ear_R")};
        ready = ok && joints[size_t(poll)].parent == neck && joints[size_t(head)].parent == poll;
        return ready;
    }
    bool isReady() const { return ready; }

    // Whole turn of the head from rest for a shown gaze: pitch in the body's plane, then yaw about up.
    static Quat whole(Aim a)
    {
        // The model faces -X, so a turn about +Z swings the muzzle to the horse's right and a turn
        // about +Y lifts it.
        return lowpoly::about({0, 0, 1}, a.yaw) * lowpoly::about({0, 1, 0}, a.pitch);
    }

    // Empty once the gaze has settled home, so the slice stops touching the gait.
    std::vector<BoneTurn> pose(const Follow& f) const
    {
        if (!ready || f.home())
            return {};
        const Aim n{f.neck.yaw * kNeckShare, f.neck.pitch * kNeckShare};
        const Aim p{n.yaw + f.neck.yaw * kPollShare, n.pitch + f.neck.pitch * kPollShare};
        const Aim h{p.yaw + f.head.yaw * kHeadShare, p.pitch + f.head.pitch * kHeadShare};
        // Each turn is about component axes after the parents have moved, so a child's turn is its
        // whole turn less its parent's.
        const Quat cn = whole(n), cp = whole(p), ch = whole(h);
        std::vector<BoneTurn> out;
        out.push_back({neck, cn, {}, 0});
        out.push_back({poll, cp * cn.inverse(), {}, 0});
        out.push_back({head, ch * cp.inverse(), {}, 0});

        // The ears trail the head, then swivel further toward the look about the head's up axis
        // and prick forward about its side axis, more as the gaze moves off centre.
        const double off = std::min(1.0, std::hypot(f.ears.yaw, f.ears.pitch) / 30);
        const Quat ear = lowpoly::about(ch.turn({0, 0, 1}), f.ears.yaw * kEarSwivel) *
                         lowpoly::about(ch.turn({0, 1, 0}), -kEarPrick * off);
        for (int e : ears)
            out.push_back({e, ear, {}, 0});
        return out;
    }

    const std::vector<Joint>& rest() const { return joints; }
    int headJoint() const { return head; }

private:
    std::vector<Joint> joints;
    int neck = 0, poll = 0, head = 0;
    std::array<int, 2> ears{};
    bool ready = false;
};
} // namespace horsegaze
