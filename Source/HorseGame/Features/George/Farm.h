#pragma once
// George: the yard he works in and what the server tells every client about him. Plain C++20 with no
// Unreal types. Routine.h decides, Farmer.h poses, FarmProps.h shapes and George.cpp carries it all
// into the game.
//
// Units  Centimetres, seconds and degrees in Unreal's world axes. Yaw 0 faces +X, 90 faces +Y.
// Height Every point here has z 0. The actor adds the field's height under it.
//
// The yard sits north of the pale path, between the toy court and the farm behind the rail. Riders
// arrive from the west, so George works where they see his side or his face.
#include "Foundation/LowPoly.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace george
{
using lowpoly::Vec;

// The day, in order. It wraps from Sleep back to Wake.
enum class Chore : uint8_t
{
    Wake,   // gets up from the cot
    Feed,   // carries the bucket to the trough, pours, takes the bucket home
    Apples, // carries each fallen apple to the crate
    Haul,   // carries the toolbox to the broken fence
    Fence,  // nails the loose rail back up
    Lunch,  // sits on the stump and eats
    Tidy,   // carries the toolbox home
    Sleep,  // lies down on the cot
};
inline constexpr int kChores = 8;
inline Chore after(Chore c) { return Chore((int(c) + 1) % kChores); }

// What he is doing this moment.
enum class Act : uint8_t
{
    Rest,    // asleep on the cot
    Rise,    // cot to doorstep
    Look,    // stands and looks at where he goes next, so a rider can guess it
    Walk,    // one straight leg from `from` to `to`
    Take,    // bends, picks `target` up and straightens. It is his from the first moment
    Put,     // bends, sets it down at `gaze` and straightens. It is his until the act ends
    Pour,    // tips the bucket into the trough
    Hammer,  // lifts the rail and nails it
    Eat,     // sits on the stump behind him
    LieDown, // doorstep to cot
    Wait,    // something is in the way or in a horse's mouth. Stands and stares at it
    GiveUp,  // shrugs and moves on
};
inline constexpr int kActs = 12;

// Loose things that a horse can also bite. The order is the order of George's props on the wire.
enum Prop : uint8_t
{
    Apple1,
    Apple2,
    Apple3,
    Bucket,
    Toolbox,
    kProps,
    kNothing = 255,
};
inline bool isApple(int prop) { return prop >= Apple1 && prop <= Apple3; }

// How long an act lasts. Walk depends on its length. Rest, Wait and Eat are the longest looks he gives.
inline constexpr double kPace = 130;       // cm/s, slower than a horse's walk
inline constexpr double kPatience = 5;     // seconds he waits before he tries something else
inline double seconds(Act a)
{
    switch (a)
    {
    case Act::Rest: return 12;
    case Act::Rise: return 2.6;
    case Act::Look: return 1.4;
    case Act::Take: return .9;
    case Act::Put: return .9;
    case Act::Pour: return 3;
    case Act::Hammer: return 7;
    case Act::Eat: return 10;
    case Act::LieDown: return 2.6;
    case Act::Wait: return kPatience;
    case Act::GiveUp: return 1.6;
    case Act::Walk: break;
    }
    return 0;
}

// ---------------------------------------------------------------------------------------------
// The yard.

struct Block // a solid rectangle on the ground
{
    Vec at;
    double yaw = 0;
    double hx = 0, hy = 0; // half extents along its own axes
};

struct Spot // where he stands for a job and which way he faces
{
    Vec at;
    double yaw = 0;
};

inline constexpr Vec kYard{2000, -350, 0};
inline constexpr double kYardRadius = 900; // Nothing outside this is his to fetch.
inline bool inYard(Vec p) { return std::hypot(p.x - kYard.x, p.y - kYard.y) <= kYardRadius; }

// A lean-to with its open side to the west. The cot runs along its back wall.
inline constexpr Vec kHut{2710, -700, 0};
inline constexpr double kHutHalfX = 95, kHutHalfY = 160, kHutFront = 265, kHutBack = 215; // the roof's two heights
inline constexpr Vec kCot{2725, -700, 0};
inline constexpr double kCotHalfX = 40, kCotHalfY = 100, kCotTop = 42;
inline constexpr Spot kDoorstep{{2595, -700, 0}, 180};
inline constexpr double kLyingYaw = 90; // On his back with his feet to +Y, so his head is at -Y.

inline constexpr Vec kTrough{1500, -450, 0}; // long side along Y
inline constexpr double kTroughHalfX = 34, kTroughHalfY = 120, kTroughTop = 62;
inline constexpr Spot kAtTrough{{1600, -450, 0}, 180};

inline constexpr Vec kTree{2250, 110, 0};
inline constexpr double kTrunk = 20, kCrownLow = 215; // the crown's lowest leaves clear a horse's ears
inline constexpr Vec kCrate{1950, -130, 0};
inline constexpr double kCrateHalf = 34, kCrateTop = 40;
inline constexpr Spot kAtCrate{{2050, -130, 0}, 180};

// Two bays of rail along X. The top rail of the east bay works loose every night.
inline constexpr Vec kFence{1650, 240, 0};
inline constexpr double kBay = 300, kFenceHalfY = 9, kFenceTop = 118;
inline constexpr Vec kLooseBay{1800, 240, 0};
inline constexpr Spot kAtFence{{1800, 150, 0}, 90};

inline constexpr Vec kStump{2135, -640, 0};
inline constexpr double kStumpRadius = 26, kStumpTop = 46;
inline constexpr Spot kAtStump{{2075, -640, 0}, 180}; // He sits back onto it: hips 50 cm behind him.

inline Vec home(int prop)
{
    switch (prop)
    {
    case Apple1: return {2090, 60, 0};
    case Apple2: return {2170, -80, 0};
    case Apple3: return {2390, -40, 0};
    case Bucket: return {2520, -470, 0};
    case Toolbox: return {2520, -930, 0};
    }
    return {};
}
// Half extents of each prop's box. Its shape and its actor are centred on the box.
inline Vec extent(int prop) { return isApple(prop) ? Vec{13, 13, 13} : prop == Bucket ? Vec{18, 18, 17} : Vec{30, 15, 14}; }
inline constexpr double kArm = 70; // He stops this far short of a prop to pick it up or set it down.
inline constexpr double kGirth = 30; // his radius, for finding a way between things
inline constexpr Vec kToolsAtFence{1905, 150, 0};
// Where each apple's middle lies in the crate, above the ground.
inline Vec crated(int apple) { return kCrate + Vec{apple == Apple3 ? 0. : -13., apple == Apple1 ? -13. : apple == Apple2 ? 13. : 0., 24}; }

// Everything solid that never moves.
inline std::vector<Block> blocks()
{
    return {
        {{kHut.x + kHutHalfX, kHut.y, 0}, 0, 6, kHutHalfY},              // back wall
        {{kHut.x, kHut.y - kHutHalfY, 0}, 0, kHutHalfX, 6},              // side walls
        {{kHut.x, kHut.y + kHutHalfY, 0}, 0, kHutHalfX, 6},
        {kCot, 0, kCotHalfX, kCotHalfY},
        {kTrough, 0, kTroughHalfX, kTroughHalfY},
        {kTree, 0, kTrunk, kTrunk},
        {kCrate, 0, kCrateHalf, kCrateHalf},
        {kFence, 0, kBay + 9, kFenceHalfY},
        {kStump, 0, kStumpRadius, kStumpRadius},
    };
}

// ---------------------------------------------------------------------------------------------
// The state the server replicates. It changes when an act starts, never every frame. Clients work out
// everything between from the server's clock, so a late joiner sees the same George.

struct State
{
    Chore chore = Chore::Sleep;
    Act act = Act::Rest;
    double since = 0;           // server time when the act began
    Vec from = kCot, to = kCot; // the same point while he stands
    double yawFrom = kLyingYaw, yaw = kLyingYaw; // he turns from one to the other as the act begins
    double strode = 0;          // cm walked before this act, so his feet carry on where they were
    Vec gaze = kCot;            // the point on the ground that has his attention
    uint8_t target = kNothing;  // the prop this act is about
    uint8_t carrying = kNothing;
    bool fed = false;           // oats in the trough
    bool mended = false;        // the rail is up
    int day = 0;
};

inline constexpr double kTurnSeconds = .45;
inline double ease(double t)
{
    t = std::clamp(t, 0., 1.);
    return t * t * (3 - 2 * t);
}
inline double wrap(double degrees)
{
    degrees = std::fmod(degrees + 180, 360);
    return (degrees < 0 ? degrees + 360 : degrees) - 180;
}
inline double heading(Vec from, Vec to) { return std::atan2(to.y - from.y, to.x - from.x) * 180 / 3.14159265358979; }
inline double distance(Vec a, Vec b) { return std::hypot(b.x - a.x, b.y - a.y); }
// The news can arrive before this machine's clock reaches it.
inline double age(const State& s, double now) { return std::max(0., now - s.since); }

inline double duration(const State& s) { return s.act == Act::Walk ? distance(s.from, s.to) / kPace : seconds(s.act); }

// Where he stands.
inline Vec place(const State& s, double now)
{
    const double length = duration(s);
    const double t = length > 0 ? std::clamp(age(s, now) / length, 0., 1.) : 1;
    if (s.act == Act::Walk)
        return s.from + (s.to - s.from) * t;
    if (s.act == Act::Rise || s.act == Act::LieDown)
        return s.from + (s.to - s.from) * ease(t);
    return s.to;
}
inline double facing(const State& s, double now) { return wrap(s.yawFrom + wrap(s.yaw - s.yawFrom) * ease(age(s, now) / kTurnSeconds)); }
// How far he has walked, for his gait.
inline double strode(const State& s, double now) { return s.strode + (s.act == Act::Walk ? distance(s.from, place(s, now)) : 0); }

// A part of him, or of the yard, at one moment.
struct Placed
{
    bool shown = false;
    Vec at;
    lowpoly::Quat turn;
    double size = 1;
};
} // namespace george
