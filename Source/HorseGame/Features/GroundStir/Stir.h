#pragma once
// Small loose things and the dust they lie in, as plain C++20 with no Unreal types.
//
// A piece is a capsule with its long axis along local X. It falls, bounces, slides into a roll and
// goes to sleep lying down, so a kicked cone hops twice and rocks to rest. Nothing here replicates:
// every client sees the same hooves, so every client kicks the same stones nearly the same way.
//
// Units  Centimetres, seconds and radians per second in Unreal's axes.
#include "Foundation/LowPoly.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace stir
{
using lowpoly::Quat;
using lowpoly::Vec;

enum class Kind : uint8_t { Clod, Pebble, Cone, Stick, Leaf, Count };

struct Form
{
    double radius; // of the capsule
    double half;   // from its middle to where the round ends start
    double bounce; // speed kept off the ground
    double grip;   // friction against the ground
    double roll;   // resistance to rolling: 0 a marble, 1 a brick
    double air;    // how hard air pushes it, 1/cm for heavy things
};

inline const Form& form(Kind kind)
{
    static constexpr std::array<Form, size_t(Kind::Count)> kForms{{
        {3.2, 0, .12, .9, .55, 2e-4},     // Clod
        {3.6, 1.2, .34, .55, .22, 5e-5},  // Pebble
        {4.2, 3.4, .42, .5, .16, 4e-4},   // Cone
        {1.5, 17, .22, .6, .3, 4e-4},     // Stick
        {.5, 3.2, 0, .8, .9, 0},          // Leaf: see kLeaf*
    }};
    return kForms[size_t(kind)];
}

inline constexpr double kGravity = 980;
inline constexpr double kLeafFall = 95; // cm/s, straight down in still air
inline constexpr double kLeafHold = 7;  // 1/s, how fast a leaf takes up the air's speed
inline constexpr double kLeafLift = 170; // cm/s of air that picks a leaf up
inline constexpr double kRest = 5;      // cm/s, slow enough to fall asleep
inline constexpr double kHoof = 7;      // cm, a hoof's radius

struct Ground
{
    Vec at, normal{0, 0, 1};
};

struct Piece
{
    Kind kind = Kind::Pebble;
    Vec at, vel, spin;
    Quat turn;
    double size = 1;
    double quiet = 0; // seconds spent slow and on the ground
    bool asleep = true;
    bool touching = false;

    void wake() { asleep = false, quiet = 0; }
};

// How far the middle of the piece sits above ground it is touching.
inline double support(const Piece& p, Vec normal)
{
    const Form& f = form(p.kind);
    return p.size * (f.radius + f.half * std::abs(dot(p.turn.turn({1, 0, 0}), normal)));
}

// The turn that lays the long axis along the ground, keeping its heading.
inline Quat lie(Quat turn, Vec normal)
{
    const Vec axis = turn.turn({1, 0, 0});
    const Vec flat = axis - normal * dot(axis, normal);
    return length(flat) < .05 ? turn : lowpoly::between(axis, flat) * turn;
}

inline Quat turned(Quat turn, Vec spin, double dt)
{
    const double rate = length(spin);
    if (rate < 1e-6)
        return turn;
    const Quat q = lowpoly::about(spin * (1 / rate), rate * dt * 57.29577951) * turn;
    const double l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return {q.x / l, q.y / l, q.z / l, q.w / l};
}

namespace detail
{
// Points the piece a new way. Its roll stays about its own long axis.
inline void face(Piece& p, Quat turn)
{
    const Vec was = p.turn.turn({1, 0, 0}), is = turn.turn({1, 0, 0});
    const double roll = dot(p.spin, was);
    const Vec whirl = p.spin - was * roll;
    p.turn = turn;
    if (form(p.kind).half > 0)
        p.spin = is * roll + whirl - is * dot(whirl, is);
}

inline void tick(Piece& p, const Ground& g, Vec wind, double dt)
{
    const Form& f = form(p.kind);
    if (p.kind == Kind::Leaf)
    {
        // A leaf takes up the air around it and slips sideways as it falls.
        const Vec blade = p.turn.turn({0, 0, 1});
        const Vec sway{blade.x * 60, blade.y * 60, 0};
        const Vec want = wind + sway + Vec{0, 0, -kLeafFall};
        p.vel = p.vel + (want - p.vel) * (1 - std::exp(-kLeafHold * dt));
        p.spin = p.spin * std::exp(-.8 * dt);
    }
    else
    {
        const Vec rush = wind - p.vel;
        p.vel = p.vel + rush * std::min(1., f.air * length(rush) * dt) + Vec{0, 0, -kGravity * dt};
    }
    p.at = p.at + p.vel * dt;
    face(p, turned(p.turn, p.spin, dt));

    const Vec n = g.normal;
    const double gap = dot(p.at - g.at, n) - support(p, n);
    p.touching = gap <= .05;
    if (!p.touching)
        return;
    if (gap < 0)
        p.at = p.at + n * -gap;
    const double into = -dot(p.vel, n);
    double press = kGravity * n.z * dt;
    if (into > 0)
    {
        const double back = into > 45 ? f.bounce * into : 0;
        p.vel = p.vel + n * (into + back);
        press += into + back;
    }
    // Where it touches, friction stops the slide and turns it into a roll.
    const double r = f.radius * p.size;
    const Vec arm = n * -r;
    Vec slide = p.vel + cross(p.spin, arm);
    slide = slide - n * dot(slide, n);
    const double speed = length(slide);
    if (speed > 1e-6)
    {
        const double take = std::min(speed * 2 / 7, f.grip * press);
        const Vec push = slide * (-take / speed);
        p.vel = p.vel + push;
        // Easy to roll about its long axis, hard to swing end over end.
        const Vec twist = cross(arm, push), axis = p.turn.turn({1, 0, 0}), about = axis * dot(twist, axis);
        const double h = f.half * p.size, easy = .4 * r * r;
        p.spin = p.spin + about * (1 / easy) + (twist - about) * (1 / (easy + h * h / 3));
    }
    // It is lumpy, so it never rolls far. Long pieces also turn until they lie along the ground.
    const Vec along = p.vel - n * dot(p.vel, n);
    const double pace = length(along);
    if (pace > 1e-6)
    {
        const double keep = std::max(0., 1 - f.roll * press / pace);
        p.vel = p.vel - along * (1 - keep);
        p.spin = p.spin * keep;
    }
    p.spin = p.spin * std::exp(-(2 + 10 * f.roll) * dt);
    if (f.half > 0)
    {
        // Its low end is on the ground, so it slaps down and stops instead of pole-vaulting.
        face(p, lowpoly::blend(p.turn, lie(p.turn, n), 1 - std::exp(-16 * dt)));
        const Vec hinge = cross(n, p.turn.turn({1, 0, 0}));
        if (length(hinge) > .01)
        {
            const Vec h = lowpoly::unit(hinge);
            p.spin = p.spin - h * (dot(p.spin, h) * (1 - std::exp(-60 * dt)));
        }
    }
}
} // namespace detail

// Moves a waking piece. `g` is the ground under it and `wind` the air around it, cm/s.
inline void step(Piece& p, const Ground& g, Vec wind, double dt)
{
    if (p.asleep)
        return;
    constexpr double kTick = 1. / 120;
    dt = std::min(dt, .1);
    const int ticks = std::max(1, int(std::ceil(dt / kTick - 1e-6)));
    for (int i = 0; i < ticks; ++i)
        detail::tick(p, g, wind, dt / ticks);
    const bool slow = p.touching && length(p.vel) < kRest && length(p.spin) * form(p.kind).radius < kRest * 2;
    const bool held = p.kind != Kind::Leaf || length(wind) < kLeafLift;
    p.quiet = slow && held ? p.quiet + dt : 0;
    if (p.quiet > .25)
    {
        p.asleep = true;
        p.vel = p.spin = {};
        p.turn = lie(p.turn, g.normal);
        p.at = p.at + g.normal * (support(p, g.normal) - dot(p.at - g.at, g.normal));
    }
}

// A hoof sweeping from one place to another in `dt`. Returns whether it struck the piece.
inline bool kick(Piece& p, Vec from, Vec to, double dt)
{
    const Form& f = form(p.kind);
    const Vec sweep = to - from;
    const double reach = kHoof + f.radius * p.size + f.half * p.size * .5;
    // Where the hoof was when it first touched: that side of the piece takes the blow.
    const Vec gap = p.at - from;
    const double a = dot(sweep, sweep), b = dot(gap, sweep), c = dot(gap, gap) - reach * reach;
    if (b <= 0) // moving away
        return false;
    double t = 0;
    if (c > 0)
    {
        const double root = b * b - a * c;
        if (root < 0)
            return false;
        t = (b - std::sqrt(root)) / a;
    }
    if (t > 1 || dt <= 0)
        return false;
    Vec apart = gap - sweep * t;
    // A hoof is flat underneath: what it catches goes out from under it, never down.
    apart.z = std::max(apart.z, 0.);
    if (length(apart) < .1)
        apart = Vec{-sweep.y, sweep.x, 0};
    const Vec out = lowpoly::unit(Vec{apart.x, apart.y, .35 * length(apart)});
    const Vec hoof = sweep * (1 / dt);
    const double hit = dot(hoof - p.vel, out);
    if (hit > 0)
    {
        const double heavy = p.kind == Kind::Leaf ? .5 : 1 + f.bounce;
        p.vel = p.vel + out * std::min(hit * heavy, 900.);
        // Struck below its middle, it tumbles the way it flies.
        p.spin = p.spin + cross(Vec{0, 0, 1}, p.vel) * (.8 / (f.radius * p.size + f.half * p.size));
    }
    // It leaves with the hoof, not through it.
    p.at = p.at + sweep * (1 - t) + out * std::max(0., reach - length(apart));
    p.at.z = std::max(p.at.z, from.z);
    p.wake();
    return true;
}

// 500 kg comes down nearby and small things jump. `force` 1 is a gallop stride.
inline void shake(Piece& p, Vec hoof, double force)
{
    const Vec away = p.at - hoof;
    const double far = length(away), reach = 60 + 70 * force;
    if (far > reach || force < .45)
        return;
    const double hop = 95 * force * (1 - far / reach);
    if (hop < 18 || (!p.asleep && !p.touching))
        return;
    p.vel = p.vel + Vec{0, 0, hop} + lowpoly::unit(Vec{away.x, away.y, 0}) * (hop * .3);
    p.spin = p.spin + Vec{away.y, -away.x, away.x} * (hop * .002);
    p.wake();
}

// The air a horse drags along and lifts behind it, for leaves and dust.
inline Vec slipstream(Vec place, Vec horse, Vec velocity)
{
    const double speed = std::hypot(velocity.x, velocity.y);
    if (speed < 100)
        return {};
    const Vec way{velocity.x / speed, velocity.y / speed, 0};
    const Vec to = place - horse;
    const double ahead = dot(to, way), side = std::abs(to.x * way.y - to.y * way.x);
    // Strongest beside the body and for two lengths behind it.
    const double length = ahead > 0 ? ahead / 120 : ahead / 420;
    const double pull = std::exp(-length * length - side * side / (130. * 130.));
    return way * (.55 * speed * pull) + Vec{0, 0, .32 * speed * pull * std::exp(-std::max(0., to.z + 40) / 160)};
}

// Dust that hangs. It swells fast, slows down in the air it is thrown into and thins out as it goes.
struct Billow
{
    Vec at, vel;
    double age = 0, life = 0, size = 1, thick = 1;

    bool alive() const { return age < life; }

    void step(Vec wind, double floor, double dt)
    {
        age += dt;
        const Vec air{wind.x * .8, wind.y * .8, 9 * std::exp(-age)};
        const double hold = std::exp(-2.4 * dt);
        // Exact for a steady wind, so it drifts the same at every frame rate.
        at = at + air * dt + (vel - air) * ((1 - hold) / 2.4);
        vel = air + (vel - air) * hold;
        at.z = std::max(at.z, floor);
    }
    double swell() const { return size * (.35 + 1.5 * (1 - std::exp(-1.7 * age))); }
    // Thrown up round, it settles into a low haze.
    double flat() const { return .55 + .4 * std::exp(-1.1 * age); }
    double shade() const
    {
        const double left = std::clamp(1 - age / life, 0., 1.);
        return thick * std::min(1., age / .07) * left * std::sqrt(left);
    }
};

// A hoof that slides while it carries weight ploughs a furrow and throws up what it cuts.
struct Skid
{
    Vec from, to;
    double run = 0;  // cm so far
    double shed = 0; // cm since it last threw something

    // Feed it every frame the hoof is down. Returns how many times to throw something.
    int drag(Vec hoof, double slip, bool planted, double dt)
    {
        if (!planted || slip < kSlip)
        {
            if (!planted || (idle += dt) > .1)
                *this = {};
            return 0;
        }
        idle = 0;
        if (!cutting)
            from = to = hoof;
        cutting = true;
        const double step = std::hypot(hoof.x - to.x, hoof.y - to.y);
        to = hoof;
        run += step;
        shed += step;
        const int throws = int(shed / kThrow);
        shed -= throws * kThrow;
        return std::min(throws, 3);
    }

    static constexpr double kSlip = 60, kThrow = 16;

private:
    double idle = 0;
    bool cutting = false;
};

// Where loose things lie before anyone moves them: the same on every client and every visit.
struct Seed
{
    double x = 0, y = 0, yaw = 0, size = 1;
    double pick = 0; // 0..1, chooses the kind once the ground is known
    uint32_t hash = 0;
};

inline constexpr double kCell = 600; // cm
inline constexpr int kSeeds = 5;     // per cell

inline uint32_t mix(uint32_t h)
{
    h ^= h >> 16, h *= 0x7feb352du, h ^= h >> 15, h *= 0x846ca68bu;
    return h ^ (h >> 16);
}
inline double part(uint32_t h, int n) { return mix(h + 0x9e3779b9u * uint32_t(n + 1)) / 4294967296.; }

inline Seed seed(int cx, int cy, int i)
{
    const uint32_t h = mix(uint32_t(cx) * 73856093u ^ uint32_t(cy) * 19349663u ^ uint32_t(i) * 83492791u);
    return {(cx + part(h, 0)) * kCell, (cy + part(h, 1)) * kCell, part(h, 2) * 360, .75 + .55 * part(h, 3), part(h, 4), h};
}

// What lies there: nothing in the open but the odd stone, stones on the trail, and under a tree what
// the tree has dropped.
inline bool litter(double pick, bool trail, bool crown, Kind& kind)
{
    if (crown)
    {
        if (pick > .85)
            return false;
        kind = pick < .34 ? Kind::Cone : pick < .54 ? Kind::Stick : pick < .8 ? Kind::Leaf : Kind::Pebble;
        return true;
    }
    kind = Kind::Pebble;
    return pick < (trail ? .55 : .1);
}
} // namespace stir
