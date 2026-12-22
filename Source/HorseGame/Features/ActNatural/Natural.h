#pragma once
// When a horse may graze innocently, what ends it, and the grazing pose.
// Plain C++20 with no Unreal types, checked by Tools/check ActNatural.
#include "Foundation/LowPoly.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace actnatural
{
using lowpoly::BoneTurn;
using lowpoly::Joint;
using lowpoly::Quat;
using lowpoly::Vec;

enum class Act : std::uint8_t { Idle, Braking, Grazing };
enum class Refusal : std::uint8_t { None, Down, Airborne, Carried, Calling, Kicking };

// Slower than this, in cm/s, a braking horse has stopped and its head may go down.
inline constexpr double kStopped = 15;
// Faster than this, a grazing horse has been shoved or has slid, and its head comes up.
inline constexpr double kShoved = 60;
// A gallop stops in about 1.2 s. A horse that cannot stop, on a steep bank for example, gives up.
inline constexpr double kBrakeSeconds = 3;

// What the server knows about the horse this frame.
struct Body
{
    double speed = 0;
    bool grounded = true;
    bool down = false;     // collapsed, towed or braced on its side
    bool carried = false;  // riding on another horse
    bool holding = false;  // something is in its mouth
    bool calling = false;
    bool kicking = false;
};

// Never erases evidence or grants immunity: this says only what the horse's body is doing.
struct State
{
    Act act = Act::Idle;
    double since = 0; // server time the current act began
    friend bool operator==(const State& a, const State& b) { return a.act == b.act && a.since == b.since; }
};

// Why this horse cannot start now. A held item is not a reason: starting drops it.
inline Refusal refusal(const Body& b)
{
    if (b.down)
        return Refusal::Down;
    if (b.carried)
        return Refusal::Carried;
    if (!b.grounded)
        return Refusal::Airborne;
    if (b.calling)
        return Refusal::Calling;
    if (b.kicking)
        return Refusal::Kicking;
    return Refusal::None;
}

// One press. It starts the act, or ends it whichever part it has reached.
inline Refusal press(State& s, const Body& b, double now)
{
    if (s.act != Act::Idle)
    {
        s = {Act::Idle, now};
        return Refusal::None;
    }
    const Refusal r = refusal(b);
    if (r == Refusal::None)
        s = {Act::Braking, now};
    return r;
}

// One server frame. Anything the horse does with its body or mouth ends the act.
inline void step(State& s, const Body& b, double now)
{
    if (s.act == Act::Idle)
        return;
    // A bump may lift a braking horse for a moment. It still has to land before it grazes.
    const bool lifted = !b.grounded;
    const bool busy = b.down || b.carried || b.holding || b.calling || b.kicking;
    if (busy || (s.act == Act::Grazing && (lifted || b.speed > kShoved)))
        s = {Act::Idle, now};
    else if (s.act == Act::Braking && !lifted && b.speed <= kStopped)
        s = {Act::Grazing, now};
    else if (s.act == Act::Braking && now - s.since > kBrakeSeconds)
        s = {Act::Idle, now};
}

// How far the head is down on one machine, 0 to 1.
inline constexpr double kLowerSeconds = 1.3, kRaiseSeconds = .55;
inline double follow(double down, const State& s, double now, double dt)
{
    if (s.act != Act::Grazing)
        return std::max(0., down - std::max(0., dt) / kRaiseSeconds);
    // A rider who joins, or a horse that comes into view, sees the head where it should be.
    const double due = std::clamp((now - s.since) / kLowerSeconds, 0., 1.);
    if (due - down > .4)
        return due;
    return std::min(1., down + std::max(0., dt) / kLowerSeconds);
}

// One horse's head on one machine. While it rises it finishes the motion it was in, so a stop
// never snaps the neck or an ear back to the first moment of grazing.
struct Head
{
    double down = 0, since = 0;
    void step(const State& s, double now, double dt)
    {
        if (s.act == Act::Grazing)
            since = s.since;
        down = follow(down, s, now, dt);
    }
};

inline double smooth(double t)
{
    t = std::clamp(t, 0., 1.);
    return t * t * (3 - 2 * t);
}

// Whole pitch of each part from rest at full reach, in degrees. Negative lowers the muzzle.
inline constexpr double kNeckDown = -108, kPollDown = -106, kHeadDown = -36;
// The base of the neck slides down and forward between the shoulders.
inline constexpr Vec kNeckBase{-5, 0, -11};
// One tuft: crop it, tear it off toward the chest, chew, then move along.
inline constexpr double kTuftSeconds = 2.6;
// Whole turns of Naqeeb's neck. Component space: the model faces -X and +Z is up.
class Poser
{
public:
    // Joints of the Naqeeb rig at rest, parents first. False when a needed joint is missing.
    bool setup(std::vector<Joint> rest)
    {
        joints = std::move(rest);
        neck = find("Neck"), poll = find("Poll"), head = find("Head");
        left = find("Ear_L"), right = find("Ear_R");
        ready = neck >= 0 && poll >= 0 && head >= 0 && left >= 0 && right >= 0 &&
                joints[size_t(poll)].parent == neck && joints[size_t(head)].parent == poll;
        return ready;
    }
    bool isReady() const { return ready; }

    // `age` is the time since this horse began to graze, so horses that began together chew
    // together and a late one does not.
    std::vector<BoneTurn> pose(double down, double age) const
    {
        if (!ready || down <= 0)
            return {};
        const double fore = smooth(down), nose = smooth((down - .12) / .88);
        // The motion fades in once the lips are near the grass.
        const double busy = smooth((down - .75) / .25);
        age = std::max(0., age);
        const double beat = age / kTuftSeconds, tuft = std::floor(beat), at = beat - tuft;
        const double tear = smooth((at - .22) / .1) * (1 - smooth((at - .34) / .2));
        const double chew = smooth((at - .4) / .1) * (1 - smooth((at - .88) / .1)) * std::sin(at * kTuftSeconds * 2 * kPi * 2.2);
        // Each tuft is a little to one side of the last.
        const double side = glide(tuft, at) * 9;

        const double n = kNeckDown * fore + busy * 2.5 * tear;
        const double p = kPollDown * fore + busy * 3 * tear;
        const double h = kHeadDown * nose + busy * (-9 * tear + 1.6 * chew);
        const double y = busy * side;
        const Quat cn = whole(y * .5, n), cp = whole(y * .8, p), ch = whole(y, h, busy * 2.2 * chew);
        std::vector<BoneTurn> out;
        // No `still` and no trunk turn: the horse keeps its breath and its hooves on the slope.
        out.push_back({neck, cn, kNeckBase * fore, 0});
        out.push_back({poll, cp * cn.inverse(), {}, 0});
        out.push_back({head, ch * cp.inverse(), {}, 0});
        // One ear at a time turns to check who is watching.
        const double glance = std::fmod(age, 5.2), swing = smooth((glance - 3) / .15) * (1 - smooth((glance - 4.1) / .3));
        const bool first = std::fmod(std::floor(age / 5.2), 2) < 1;
        for (int k = 0; k < 2; ++k)
        {
            const double turn = busy * swing * ((k == 0) == first ? 1 : .15) * (k == 0 ? 48 : -48);
            out.push_back({k == 0 ? left : right, lowpoly::about(ch.turn({0, 0, 1}), turn), {}, 0});
        }
        return out;
    }

    const std::vector<Joint>& rest() const { return joints; }

private:
    static constexpr double kPi = 3.14159265358979;
    static Quat whole(double yaw, double pitch, double roll = 0)
    {
        return lowpoly::about({0, 0, 1}, yaw) * lowpoly::about({0, 1, 0}, pitch) * lowpoly::about({1, 0, 0}, roll);
    }
    static double place(double tuft) { return std::sin(tuft * 2.4); }
    static double glide(double tuft, double at)
    {
        const double k = smooth((at - .72) / .28);
        return place(tuft) * (1 - k) + place(tuft + 1) * k;
    }
    int find(const char* name) const
    {
        for (size_t i = 0; i < joints.size(); ++i)
            if (joints[i].name == name)
                return int(i);
        return -1;
    }
    std::vector<Joint> joints;
    int neck = -1, poll = -1, head = -1, left = -1, right = -1;
    bool ready = false;
};
} // namespace actnatural
