#pragma once
// George: the farmer's low-poly body and how it moves. Plain C++20 with no Unreal types.
// Tools/George/farmer.test.cpp checks the poses offline and Tools/George/preview.py renders them.
//
// Space  Centimetres in his own frame: he stands under `place(s, now)`, +X is `facing(s, now)`, +Y is his right hand and +Z is up.
// Parts  Each part is modelled about its own joint with its limb hanging along -Z. Local +X is the front of a limb.
// Method Every pose is a few numbers (Pose). Legs and arms are solved by two-bone IK, so feet stay planted and hands
//        stay on what they hold. Acts are blended from and back to one neutral stance, so nothing pops between them.
#include "Features/George/Farm.h"
#include <array>
#include <cstring>

namespace george
{
enum Part
{
    Torso,
    Head,
    Jaw,
    Hat,
    UpperArmL,
    ForearmL,
    UpperArmR,
    ForearmR,
    ThighL,
    ShinL,
    BootL,
    ThighR,
    ShinR,
    BootR,
    EyesOpen,
    EyesShut,
    Hammer,
    Sandwich,
    kParts,
};
using Body = std::array<Placed, kParts>;

inline constexpr int kBlows = 7, kBites = 3;
// When each hammer blow lands, in seconds into the Hammer act.
inline double blowTime(int k) { return 1.9 + .6 * k; }
// When each bite of the sandwich lands, in seconds into the Eat act.
inline double biteTime(int k) { return 2 + 2.8 * k; }

namespace farmer
{
using namespace lowpoly;

inline constexpr double kPi = 3.14159265358979;
inline constexpr Vec kX{1, 0, 0}, kY{0, 1, 0}, kZ{0, 0, 1};
inline constexpr double kThigh = 41, kShin = 37, kAnkle = 9, kUpper = 29, kFist = 34, kSpine = 46;
inline constexpr double kHipHalf = 11, kShoulderHalf = 23, kShoulderUp = 40, kStand = 84, kFootX = 2, kFootY = 12;
inline constexpr double kStride = 50, kOverlap = .55; // a step, and how far past its foot the hips are when it lifts
inline constexpr Vec kHinge{-3, 0, 9};                // the jaw turns about this point of the head
inline constexpr double kHammerFace = 5, kHammerFaceUp = 24.5; // where the striking face is from the grip
inline constexpr Vec kStrike{82, 10, 100};            // the nail he drives, in front of him
inline double sin360(double turns) { return std::sin(2 * kPi * turns); }
inline double lerp(double a, double b, double k) { return a + (b - a) * k; }
inline Vec lerp(Vec a, Vec b, double k) { return a + (b - a) * k; }
inline double rad(double degrees) { return degrees * kPi / 180; }

// A pose is only numbers, so two of them mix like Passerby's Stance. Vec is three doubles.
struct Pose
{
    Vec pelvis{0, 0, kStand};
    double hipYaw = 0, hipPitch = 0, hipRoll = 0;
    double bend = 0, twist = 0, lean = 0;
    double nod = 0, shake = 0, tilt = 0, jaw = 0;
    double hatOn = 0, hatPitch = -9; // hatOn 1 puts the hat at hatAt instead of on his head
    Vec hatAt;
    Vec footL{kFootX, -kFootY, kAnkle}, footR{kFootX, kFootY, kAnkle};
    double toeL = 0, toeR = 0, splayL = -8, splayR = 8;
    Vec handL{3, -34, 70}, handR{3, 34, 70}; // the middle of each fist
    Vec poleL{-1, -.35, -.2}, poleR{-1, .35, -.2}; // the way each elbow points
};
static_assert(sizeof(Pose) % sizeof(double) == 0);
inline Pose mix(const Pose& a, const Pose& b, double t)
{
    constexpr size_t n = sizeof(Pose) / sizeof(double);
    std::array<double, n> x, y;
    std::memcpy(x.data(), &a, sizeof a), std::memcpy(y.data(), &b, sizeof b);
    for (size_t i = 0; i < n; ++i)
        x[i] += (y[i] - x[i]) * t;
    Pose p;
    std::memcpy(static_cast<void*>(&p), x.data(), sizeof p);
    return p;
}
inline void shift(Pose& p, Vec d)
{
    for (Vec* v : {&p.pelvis, &p.hatAt, &p.footL, &p.footR, &p.handL, &p.handR})
        *v = *v + d;
}
inline Quat hipsOf(const Pose& p) { return about(kZ, p.hipYaw) * about(kY, p.hipPitch) * about(kX, p.hipRoll); }
inline Quat backOf(const Pose& p) { return hipsOf(p) * about(kZ, p.twist) * about(kX, p.lean) * about(kY, p.bend); }
inline Quat headOf(const Pose& p) { return backOf(p) * about(kZ, p.shake) * about(kY, p.nod) * about(kX, p.tilt); }
inline Vec onTorso(const Pose& p, Vec v) { return p.pelvis + backOf(p).turn(v); }
inline Vec neckOf(const Pose& p) { return onTorso(p, {0, 0, kSpine}); }
inline Vec shoulderOf(const Pose& p, int side) { return onTorso(p, {0, side * kShoulderHalf, kShoulderUp}); }

// A rotation that sends local +Z to `z` and local +X as near as it can to `x`.
inline Quat frameQuat(Vec x, Vec z)
{
    z = unit(z);
    Vec c = x - z * dot(x, z);
    if (length(c) < 1e-6)
        c = std::abs(z.x) < .9 ? cross(kX, z) : cross(kY, z);
    x = unit(c);
    const Vec y = cross(z, x);
    const double tr = x.x + y.y + z.z;
    Quat q;
    if (tr > 0)
    {
        const double s = std::sqrt(tr + 1) * 2;
        q = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, s / 4};
    }
    else if (x.x > y.y && x.x > z.z)
    {
        const double s = std::sqrt(1 + x.x - y.y - z.z) * 2;
        q = {s / 4, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
    }
    else if (y.y > z.z)
    {
        const double s = std::sqrt(1 + y.y - x.x - z.z) * 2;
        q = {(y.x + x.y) / s, s / 4, (z.y + y.z) / s, (z.x - x.z) / s};
    }
    else
    {
        const double s = std::sqrt(1 + z.z - x.x - y.y) * 2;
        q = {(z.x + x.z) / s, (z.y + y.z) / s, s / 4, (x.y - y.x) / s};
    }
    const double l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w) * (q.w < 0 ? -1 : 1);
    return {q.x / l, q.y / l, q.z / l, q.w / l};
}

struct Chain
{
    Vec mid, tip, bend;
    bool reached = true;
};
// Two bones from `root` that end at `goal` if they can, with the middle joint pushed towards `pole`.
inline Chain solve(Vec root, Vec goal, double a, double b, Vec pole)
{
    const Vec d = goal - root;
    const double dist = length(d), reach = (a + b) * .9995;
    const Vec u = dist > 1e-9 ? d * (1 / dist) : Vec{0, 0, -1};
    const double len = std::clamp(dist, std::abs(a - b) + 1e-3, reach);
    Vec n = pole - u * dot(pole, u);
    if (length(n) < 1e-6)
        n = cross(u, std::abs(u.y) < .9 ? kY : kX);
    n = unit(n);
    const double c = (a * a - b * b + len * len) / (2 * len), h = std::sqrt(std::max(0., a * a - c * c));
    return {root + u * c + n * h, root + u * len, n, dist <= reach};
}

// ---------------------------------------------------------------------------------------------
// What is on the scene at one moment.

struct Scene
{
    Pose pose;
    bool prop = false; // he carries something
    Placed carried;
    bool holdL = false, holdR = false; // each hand is exactly on the grip below
    Vec gripL, gripR;
    bool hammer = false;
    double hammerAngle = 0;
    bool sandwich = false;
    double sandSize = 1;
    bool shut = false;
    Vec moved;      // the frame the pose was written in, seen from his own: shift
    double turned = 0; // and turn, for acts that start somewhere else
    bool moves = false;
};

// Joints of one pose, in the frame it was written in.
inline Body build(const Scene& sc)
{
    const Pose& p = sc.pose;
    Body b;
    auto put = [&](Part part, Vec at, Quat turn) { b[part] = {true, at, turn, 1}; };
    const Quat hips = hipsOf(p), back = backOf(p), head = headOf(p);
    const Vec neck = neckOf(p);
    put(Torso, p.pelvis, back);
    put(Head, neck, head);
    put(Jaw, neck + head.turn(kHinge), head * about(kY, p.jaw));
    const Quat worn = head * about(kY, p.hatPitch), loose = about(kZ, p.hipYaw) * about(kY, p.hatPitch);
    put(Hat, lerp(neck, p.hatAt, p.hatOn), blend(worn, loose, p.hatOn));
    put(EyesOpen, neck, head);
    put(EyesShut, neck, head);
    b[EyesOpen].shown = !sc.shut, b[EyesShut].shown = sc.shut;
    for (int side : {-1, 1})
    {
        const bool left = side < 0;
        const Vec hip = p.pelvis + hips.turn({0, side * kHipHalf, 0});
        const Chain leg = solve(hip, left ? p.footL : p.footR, kThigh, kShin, hips.turn({1, side * .12, 0}));
        put(left ? ThighL : ThighR, hip, frameQuat(leg.bend, hip - leg.mid));
        put(left ? ShinL : ShinR, leg.mid, frameQuat(leg.bend, leg.mid - leg.tip));
        put(left ? BootL : BootR, leg.tip, about(kZ, left ? p.splayL : p.splayR) * about(kY, left ? p.toeL : p.toeR));
        const Vec shoulder = shoulderOf(p, side);
        const Chain arm = solve(shoulder, left ? p.handL : p.handR, kUpper, kFist, left ? p.poleL : p.poleR);
        const Quat fore = frameQuat(arm.bend * -1, arm.mid - arm.tip);
        put(left ? UpperArmL : UpperArmR, shoulder, frameQuat(arm.bend * -1, shoulder - arm.mid));
        put(left ? ForearmL : ForearmR, arm.mid, fore);
        if (!left)
        {
            if (sc.hammer)
                b[Hammer] = {true, arm.tip, about(kY, sc.hammerAngle), 1};
            if (sc.sandwich)
                b[Sandwich] = {true, arm.tip + fore.turn({6, 0, -1}), fore * about(kY, 90), sc.sandSize};
        }
    }
    if (sc.moves)
    {
        const Quat turn = about(kZ, sc.turned);
        for (Placed& part : b)
            part.at = sc.moved + turn.turn(part.at), part.turn = turn * part.turn;
    }
    return b;
}

// ---------------------------------------------------------------------------------------------
// Walking. Feet plant on the ground and hold still while the hips pass over them.

struct Foot
{
    double x = 0;     // along the ground from where the walk began
    double lift = 0, pitch = 0, plant = 1;
};
inline Foot footAt(bool left, double w, double length)
{
    const int n = std::max(1, int(std::lround(length / kStride)));
    const double s = length / n;
    auto raw = [&](int k) { return k > n ? length : k * s; };
    auto at = [&](int k) { return std::max(0., raw(k)); };
    // A foot lifts when the hips are a little past it and lands when they are a little short of the next plant.
    // The first step has no room for that, so it starts as he does.
    auto lifts = [&](int k) { return std::max(0., raw(k) + kOverlap * s); };
    auto lands = [&](int k) { return k > n ? length : raw(k) - kOverlap * s; };
    for (int prev = left ? -1 : 0;; prev += 2)
    {
        const int k = prev + 2;
        if (k > n + 1 || w < lifts(prev))
            return {at(prev), 0, 0, 1};
        if (w < lands(k))
        {
            const double u = (w - lifts(prev)) / std::max(1e-6, lands(k) - lifts(prev));
            Foot f;
            f.x = at(prev) + (at(k) - at(prev)) * ease(u);
            f.lift = 11 * std::sin(kPi * u);
            f.pitch = u < .35 ? 22 * std::sin(kPi * u / .35) : u > .65 ? -16 * std::sin(kPi * (u - .65) / .35) : 0;
            f.plant = 1 - ease(f.lift / 6);
            return f;
        }
    }
}

// One walk of `length` centimetres. `w` is how far along it he is. The pelvis stays at the origin.
inline Pose gait(Pose p, double w, double length, bool swingL, bool swingR)
{
    const Foot l = footAt(true, w, length), r = footAt(false, w, length);
    const double g = ease(w / 22) * ease((length - w) / 22);
    p.footL = {l.x - w + kFootX, -kFootY, kAnkle + l.lift}, p.toeL = l.pitch;
    p.footR = {r.x - w + kFootX, kFootY, kAnkle + r.lift}, p.toeR = r.pitch;
    p.pelvis.y += 3.2 * g * (r.plant - l.plant);
    p.hipYaw += .08 * (l.x - r.x);
    p.twist -= 1.4 * .08 * (l.x - r.x);
    // The hips sink until the planted leg just reaches. A swinging leg is never the one that limits them.
    double z = kStand;
    for (int side : {-1, 1})
    {
        const Vec ankle = side < 0 ? p.footL : p.footR;
        const double dx = ankle.x - p.pelvis.x, dy = ankle.y - (p.pelvis.y + side * kHipHalf), reach = .975 * (kThigh + kShin);
        z = std::min(z, ankle.z + std::sqrt(std::max(0., reach * reach - dx * dx - dy * dy)));
    }
    p.pelvis.z = z;
    const double swing = .28 * (r.x - l.x);
    if (swingL)
        p.handL.x += swing;
    if (swingR)
        p.handR.x -= swing;
    return p;
}

// ---------------------------------------------------------------------------------------------
// Holding things.

struct Hold
{
    Placed prop;
    bool l = false, r = false;
    Vec gl, gr;
};
// Where each hand goes on a prop standing at `at` and turned by `turn`.
inline Hold gripsOn(int prop, Vec at, Quat turn)
{
    Hold h;
    h.prop = {true, at, turn, 1};
    auto on = [&](Vec local) { return at + turn.turn(local); };
    if (isApple(prop))
        h.l = h.r = true, h.gl = on({0, -14, 0}), h.gr = on({0, 14, 0});
    else if (prop == Bucket)
        h.r = true, h.gr = on({0, 0, 30});
    else if (prop == Toolbox)
        h.l = true, h.gl = on({0, 0, 13});
    return h;
}
// The prop where he carries it. Sway is in degrees and swings the load from his hand.
inline Hold carrying(int prop, double now, double walk)
{
    const double sx = 2.5 * sin360(1.3 * now) + walk, sy = 2 * sin360(.9 * now + .2) + .6 * walk;
    const Quat sway = about(kX, sx) * about(kY, sy);
    if (isApple(prop))
        return gripsOn(prop, {44, 0, 108}, {});
    if (prop == Bucket)
    {
        const Vec grip{2, 46, 82};
        return gripsOn(prop, grip + sway.turn({0, 0, -30}), sway);
    }
    const Vec grip{0, -46, 78};
    return gripsOn(prop, grip + sway.turn({0, 0, -13}), sway);
}
inline Pose holdPose(Pose p, const Hold& h, int prop)
{
    // A load held at his side keeps his elbow behind him. A held apple pushes the elbows out.
    const double out = isApple(prop) ? 1 : .3, back = isApple(prop) ? .3 : 1;
    if (h.l)
        p.handL = h.gl, p.poleL = {-back, -out, -.2};
    if (h.r)
        p.handR = h.gr, p.poleR = {-back, out, -.2};
    if (prop == Bucket)
        p.lean = 6, p.pelvis.y += 2;
    if (prop == Toolbox)
        p.lean = -6, p.pelvis.y -= 2;
    return p;
}
// Bends knees and back until the shoulders can reach the grips, without going lower than that.
inline Pose crouched(Pose p, double c)
{
    p.pelvis.x -= 12 * c, p.pelvis.z -= 44 * c, p.bend += 82 * c, p.nod -= 24 * c;
    return p;
}
inline double crouchFor(const Pose& p, const Hold& h)
{
    // How far past its reach each grip is, the worst of the two. Zero means both hands get there.
    auto short_ = [&](double c) {
        const Pose q = crouched(p, c);
        const double limit = .96 * (kUpper + kFist);
        double worst = 0;
        if (h.l)
            worst = std::max(worst, length(shoulderOf(q, -1) - h.gl) - limit);
        if (h.r)
            worst = std::max(worst, length(shoulderOf(q, 1) - h.gr) - limit);
        return worst;
    };
    // The reach is not monotonic in the crouch, so take the shallowest crouch that works, else the one that comes closest.
    constexpr int n = 40;
    double best = 1, least = 1e9;
    for (int i = 0; i <= n; ++i)
    {
        const double c = double(i) / n, miss = short_(c);
        if (miss <= 0)
        {
            double lo = i ? c - 1. / n : 0, hi = c;
            for (int k = 0; k < 12 && i; ++k)
                (short_((lo + hi) / 2) <= 0 ? hi : lo) = (lo + hi) / 2;
            return hi;
        }
        if (miss < least)
            least = miss, best = c;
    }
    return best;
}

inline bool blinking(double now) { return std::fmod(now, 3.7) > 3.56 || std::fmod(now + 1.3, 5.9) > 5.77; }

// His head and shoulders turn to a point on the ground, as far as a neck goes.
inline void lookAt(Pose& p, Vec at, double k)
{
    // A neck turns 72 degrees. A point further round than 120 pulls the head back to the front, so it never flips sides.
    const double rel = wrap(std::atan2(at.y, at.x) * 180 / kPi), mag = std::abs(rel);
    const double yaw = (rel < 0 ? -1 : 1) * (mag <= 120 ? std::min(mag, 72.) : 72 * (180 - mag) / 60), dist = std::hypot(at.x, at.y);
    p.twist += .4 * yaw * k, p.shake += .6 * yaw * k;
    p.nod += std::clamp(std::atan2(150., std::max(dist, 1.)) * 90 / kPi, 0., 35.) * k;
}

// ---------------------------------------------------------------------------------------------
// Acts in the cot's own frame: X towards the doorstep, written for the whole act from lying to standing.

inline Pose lying(double psi, double now, double breath)
{
    Pose p;
    p.pelvis = {0, 0, 58 + .5 * breath * sin360(.25 * now)};
    p.hipPitch = -90, p.hipYaw = psi;
    p.bend = .8 * breath * sin360(.25 * now), p.nod = -4, p.tilt = 7, p.jaw = 5 * breath;
    p.footL = {74, -12, 53}, p.footR = {74, 12, 53}, p.toeL = p.toeR = -90, p.splayL = p.splayR = psi;
    p.handL = {-6, -9, 98}, p.handR = {-8, 9, 98};
    p.poleL = {0, -1, .4}, p.poleR = {0, 1, .4};
    p.hatOn = 1, p.hatAt = {-62, 0, 54};
    const double c = std::cos(rad(psi)), s = std::sin(rad(psi));
    for (Vec* v : {&p.footL, &p.footR, &p.handL, &p.handR, &p.hatAt, &p.poleL, &p.poleR})
        *v = {v->x * c - v->y * s, v->x * s + v->y * c, v->z};
    return p;
}
inline Pose sitting()
{
    Pose p;
    p.pelvis = {30, 0, 54};
    p.footL = {78, -kFootY, kAnkle}, p.footR = {78, kFootY, kAnkle};
    p.handL = {48, -20, 68}, p.handR = {48, 20, 68};
    p.poleL = {-1, -1, 0}, p.poleR = {-1, 1, 0};
    p.bend = 8, p.nod = 6;
    return p;
}

inline Scene cotScene(const State& s, double now, double f, Vec o, double t, double dur)
{
    const bool rise = s.act == Act::Rise, rest = s.act == Act::Rest;
    const Vec cot = rise ? s.from : s.to, stand = rise ? s.to : s.from;
    const double yawStand = rise ? s.yaw : rest ? s.yaw : s.yawFrom, yawLying = rise ? s.yawFrom : s.yaw;
    const double psi = rest ? 0 : wrap(yawLying - yawStand);
    const double u = rest ? 0 : rise ? std::clamp(t / dur, 0., 1.) : 1 - std::clamp(t / dur, 0., 1.);
    const double beside = 76; // where his feet are when he first stands, from the middle of the cot
    const double length = std::max(0., about(kZ, -yawStand).turn(stand - cot).x - beside);
    Scene sc;
    Pose neutralStand;
    shift(neutralStand, {beside, 0, 0});
    const double awake = ease(u / .1);
    Pose p;
    if (u < .62)
    {
        const Pose lie = lying(psi, now, 1 - awake), sit = sitting();
        if (u < .4)
        {
            const double k = ease(u / .3);
            p = mix(lie, sit, k);
            for (double* z : {&p.footL.z, &p.footR.z})
                *z += 30 * std::sin(kPi * k);
        }
        else
        {
            const double v = ease((u - .4) / .22);
            p = mix(sit, neutralStand, v);
            p.bend += 26 * std::sin(kPi * v);
            p.nod -= 10 * std::sin(kPi * v);
        }
    }
    else
    {
        const double walked = length * ease((u - .62) / .38);
        p = gait(Pose(), walked, length, true, true);
        shift(p, {beside + walked, 0, 0});
    }
    // The hat rides up off his face and onto his head. It travels on its own, so no arm has to reach through him.
    p.hatOn = 1 - ease((u - .12) / .2);
    p.hatAt.z += 22 * std::sin(kPi * p.hatOn);
    sc.pose = p;
    sc.shut = u < .08 || blinking(now);
    sc.moves = true;
    sc.turned = yawStand - f;
    sc.moved = about(kZ, -f).turn(cot - o);
    return sc;
}

// ---------------------------------------------------------------------------------------------
// The whole scene for a state and a time.

inline Scene scene(const State& s, double now)
{
    const double t = age(s, now), dur = duration(s), f = facing(s, now);
    const Vec o = place(s, now);
    if (s.act == Act::Rest || s.act == Act::Rise || s.act == Act::LieDown)
        return cotScene(s, now, f, o, t, dur);
    Scene sc;
    const Vec gazeF = about(kZ, -f).turn(s.gaze - o);
    const double e = ease(t / .35) * ease((dur - t) / .35);
    const int prop = s.carrying;
    const bool carries = prop != kNothing;
    const double walked = s.act == Act::Walk ? std::clamp(strode(s, now) - s.strode, 0., dur * kPace) : 0;
    const double length = s.act == Act::Walk ? dur * kPace : 0;
    const double g = s.act == Act::Walk ? ease(walked / 22) * ease((length - walked) / 22) : 0;

    // Whatever he carries, and the stance that carries it.
    Hold hold;
    Pose p;
    if (carries && s.act != Act::Take && s.act != Act::Put && s.act != Act::Pour)
    {
        hold = carrying(prop, now, 3 * g * sin360(walked / (2 * kStride)));
        p = holdPose(p, hold, prop);
        sc.prop = true, sc.carried = hold.prop;
        sc.holdL = hold.l, sc.holdR = hold.r, sc.gripL = hold.gl, sc.gripR = hold.gr;
    }
    const bool freeL = !hold.l, freeR = !hold.r;
    auto gesture = [&](bool left, Vec goal, Vec pole, double k) {
        if (left ? !freeL : !freeR)
            return;
        Vec& hand = left ? p.handL : p.handR;
        Vec& elbow = left ? p.poleL : p.poleR;
        // The hand swings out on the way, so it never passes through its own shoulder.
        hand = lerp(hand, goal, k) + Vec{0, left ? -1. : 1., 0} * (72 * k * (1 - k)), elbow = lerp(elbow, pole, k);
    };
    const Vec outL{-.3, -1, -.1}, outR{-.3, 1, -.1};
    sc.shut = blinking(now);

    switch (s.act)
    {
    case Act::Walk:
        p = gait(p, walked, length, freeL, freeR);
        break;
    case Act::Look:
    {
        const double u = t / dur;
        lookAt(p, gazeF, e);
        const double bump = e * std::pow(std::sin(kPi * u), 2);
        switch (s.chore)
        {
        case Chore::Wake:
        {
            const double yawn = ease((u - .25) / .15) * (1 - ease((u - .6) / .15)) * e;
            gesture(true, {-4, -27, 176}, {-.5, -1, .3}, bump), gesture(false, {-4, 27, 176}, {-.5, 1, .3}, bump);
            p.bend -= 9 * bump, p.nod -= 10 * yawn, p.jaw = 30 * yawn;
            sc.shut = sc.shut || yawn > .5;
            break;
        }
        case Chore::Feed:
        {
            const double rub = sin360(2.6 * t);
            gesture(true, {32, -4 + 2 * rub, 98}, outL, e), gesture(false, {32, 4 - 2 * rub, 98}, outR, e);
            p.bend += 8 * e, p.nod += 6 * e;
            break;
        }
        case Chore::Apples:
            gesture(false, {18, 9, 155}, {-.5, 1, .2}, e), gesture(true, {-2, -30, 92}, {0, -1, 0}, e);
            p.tilt += 5 * e, p.nod -= 6 * e;
            break;
        case Chore::Haul:
        {
            const double hitch = std::max(0., sin360(1.2 * t));
            p.twist += 6 * sin360(1.7 * t) * e;
            gesture(true, {12, -26, 90 + 8 * hitch}, outL, e), gesture(false, {12, 26, 90 + 8 * hitch}, outR, e);
            break;
        }
        case Chore::Fence:
        {
            sc.hammer = true;
            const double tap = std::max(0., sin360(2.2 * t));
            sc.hammerAngle = 60 + 22 * tap;
            if (freeR)
                p.handR = lerp(p.handR, {32, 8, 92}, e), p.poleR = lerp(p.poleR, {-.3, 1, -.2}, e);
            gesture(true, {38, -2, 94}, {-.3, -1, -.2}, e);
            sc.hammerAngle = lerp(0, sc.hammerAngle, e);
            break;
        }
        case Chore::Lunch:
            gesture(false, {30, 10 - 2 * sin360(2.4 * t), 98}, outR, e), gesture(true, {-2, -30, 92}, {0, -1, 0}, e);
            p.pelvis.z -= 1 * e;
            break;
        case Chore::Tidy:
            gesture(true, {-2, -31, 94}, {0, -1, 0}, e), gesture(false, {-2, 31, 94}, {0, 1, 0}, e);
            break;
        case Chore::Sleep:
        {
            const double yawn = ease((u - .2) / .2) * (1 - ease((u - .65) / .2)) * e;
            p.jaw = 28 * yawn, p.nod += 14 * e, p.bend += 8 * e;
            gesture(false, {14, 3, 138}, {-.4, 1, .1}, yawn);
            sc.shut = sc.shut || yawn > .4;
            break;
        }
        }
        break;
    }
    case Act::Take:
    case Act::Put:
    {
        const bool take = s.act == Act::Take;
        const int what = carries ? prop : s.target;
        if (what == kNothing || what >= kProps)
            break;
        // Where it lies: where he looks, or in the crate if an apple is going there.
        Vec lies = {gazeF.x, gazeF.y, extent(what).z};
        if (!take && isApple(what) && distance(s.gaze, kCrate) < 60)
        {
            const Vec c = crated(what) - o;
            lies = about(kZ, -f).turn({c.x, c.y, 0}) + Vec{0, 0, crated(what).z};
        }
        const Quat lyingTurn = about(kZ, -f);
        const Hold carried = carrying(what, now, 0);
        const double k = take ? ease((t - .45) / .45) : 1 - ease(t / .45);
        const Hold placed = gripsOn(what, lerp(lies, carried.prop.at, k), blend(lyingTurn, carried.prop.turn, k));
        const double hf = take ? ease((t - .5) / .4) : 1 - ease((t - .5) / .4);
        Pose from = mix(Pose(), holdPose(Pose(), carried, what), hf);
        const double need = crouchFor(from, placed);
        const double c = take ? need * ease(t / .38) : t < .5 ? need : need * (1 - ease((t - .5) / .4));
        p = crouched(from, c);
        // A hand that holds nothing hangs from its shoulder, however far he bends.
        p.handL = shoulderOf(p, -1) + Vec{3, -11, -54}, p.handR = shoulderOf(p, 1) + Vec{3, 11, -54};
        p.poleL = {-1, -.35, -.2}, p.poleR = {-1, .35, -.2};
        const double hw = take ? ease(t / .4) : 1 - ease((t - .5) / .4);
        const Pose held = holdPose(Pose(), carried, what); // the elbows he carries with
        if (placed.l)
            p.handL = lerp(p.handL, placed.gl, hw), p.poleL = lerp(p.poleL, held.poleL, hw);
        if (placed.r)
            p.handR = lerp(p.handR, placed.gr, hw), p.poleR = lerp(p.poleR, held.poleR, hw);
        sc.prop = true, sc.carried = placed.prop;
        sc.holdL = placed.l && hw > .999, sc.holdR = placed.r && hw > .999;
        sc.gripL = placed.gl, sc.gripR = placed.gr;
        break;
    }
    case Act::Pour:
    {
        if (!carries)
            break;
        const double up = t < .8 ? ease(t / .8) : 1 - ease((t - 2.3) / .7);
        const double tip = t < 2 ? ease((t - .8) / .6) : 1 - ease((t - 2) / .7);
        const double alpha = 110 * tip + (tip > .99 && t < 2 ? 2 * sin360(3 * t) : 0);
        const Hold rest = carrying(prop, now, 0);
        const Vec grip = lerp(rest.gr, {86, 22, 96}, up);
        const Quat sway = about(kX, 2.5 * (1 - up) * sin360(1.3 * now)) * about(kY, alpha);
        Hold h = gripsOn(prop, grip + sway.turn({0, 0, -30}), sway);
        p = mix(holdPose(Pose(), rest, prop), Pose(), up);
        p.pelvis.x += 8 * up, p.pelvis.z -= 4 * up, p.bend += 34 * up, p.nod -= 12 * up;
        p.handR = h.gr, p.poleR = {-.3, 1, -.3};
        const double support = ease((t - .5) / 1) * ease((2.7 - t) / .5);
        const Vec base = h.prop.at + sway.turn({0, -6, -19});
        p.handL = lerp(p.handL, base, support), p.poleL = lerp(p.poleL, {-.2, -1, -.3}, support);
        sc.prop = true, sc.carried = h.prop, sc.holdR = true, sc.gripR = h.gr;
        sc.holdL = support > .999, sc.gripL = base;
        break;
    }
    case Act::Hammer:
    {
        const double settle = ease(t / .4) * ease((dur - t) / .4);
        const double lift = ease(t / 1.5);
        // Both hands lift the rail. Then the right takes the hammer from his belt, and every blow lands at blowTime(k).
        const Vec railL{88, -22, 54 + 46 * lift}, railR{88, 22, 54 + 46 * lift}, belt{6, 30, 84}, look{38, 12, 96};
        auto cockAt = [&](double at) {
            for (int k = 0; k < kBlows; ++k)
            {
                const double u = (at - (blowTime(k) - .6)) / .6;
                if (u >= 0 && u < 1)
                    return u < .7 ? ease(u / .7) : 1 - std::pow((u - .7) / .3, 2);
            }
            return 0.;
        };
        const double inspect = ease((t - 5.65) / .3) * (1 - ease((t - 6.45) / .35));
        const double cock = cockAt(t);
        const double angle = lerp(lerp(5, -35, cock), 60, inspect);
        const Vec face{kHammerFace, 0, kHammerFaceUp};
        auto swing = [&](double c, double a) { return kStrike - about(kY, a).turn(face) + Vec{-14 * c, 0, 6 * c}; };
        Vec goal = swing(cock, lerp(5, -35, cock));
        if (t < 1.1)
            goal = railR;
        else if (t < 1.4)
            goal = lerp(railR, belt, ease((t - 1.1) / .3));
        else if (t < blowTime(0))
            goal = lerp(belt, goal, ease((t - 1.4) / .5));
        else if (t > 5.65)
            goal = lerp(lerp(goal, look, inspect), belt, ease((t - 6.45) / .4));
        p.pelvis.x += 10 * settle, p.pelvis.z -= 3 * settle;
        p.bend += (38 - 22 * inspect) * settle, p.nod += (-8 + 22 * inspect) * settle;
        const double rail = settle * (1 - ease((t - 5.5) / .3)); // he lets go of the rail to step back and look
        // He bends only as far as the hands need to reach the rail and the nail.
        Hold need;
        need.l = rail > .01, need.gl = railL, need.r = true, need.gr = goal;
        const double down = crouchFor(p, need) * settle;
        p = crouched(p, down);
        p.handL = lerp(shoulderOf(p, -1) + Vec{3, -11, -54}, railL, rail), p.poleL = lerp({-1, -.35, -.2}, {-.2, -1, -.2}, settle);
        p.handR = lerp(shoulderOf(p, 1) + Vec{3, 11, -54}, goal, settle), p.poleR = lerp({-1, .35, -.2}, {-.3, 1, -.2}, settle);
        sc.hammer = t > 1.4 && t < 6.85;
        sc.hammerAngle = angle;
        sc.holdL = rail > .999, sc.gripL = railL;
        sc.holdR = settle > .999, sc.gripR = goal;
        break;
    }
    case Act::Eat:
    {
        const double q = ease(t / 1.3) * ease((dur - t) / 1.3);
        p.pelvis = {-50 * q, 0, kStand - 26 * q};
        p.bend = 16 * 4 * q * (1 - q) + 4 * q;
        p.handL = lerp(p.handL, {-12, -24, 70}, q), p.poleL = {-1, -1, 0};
        Vec hand{-14, 24, 68};
        double mouthK = 0, chew = 0;
        for (int k = 0; k < kBites; ++k)
        {
            const double b = t - biteTime(k);
            mouthK = std::max(mouthK, ease((b + .8) / .5) * (1 - ease((b - .05) / .45)));
            if (b > .1 && b < 1.7)
                chew = std::max(chew, 7 + 6 * std::abs(sin360(1.6 * b)) * ease((1.7 - b) / .3));
        }
        p.jaw = chew + 12 * mouthK * (1 - chew / 14);
        p.shake = 22 * sin360(.11 * t) * q * (1 - mouthK);
        p.nod = 3 * q - 3 * mouthK;
        const Vec mouth = neckOf(p) + headOf(p).turn({22, 0, 7});
        hand = lerp(hand, mouth - Vec{4, 0, 0}, mouthK);
        p.handR = lerp(p.handR, hand, q), p.poleR = {-.5, 1, -.2};
        int bites = 0;
        for (int k = 0; k < kBites; ++k)
            bites += t > biteTime(k) + .05;
        sc.sandwich = t > 1.1 && bites < kBites;
        sc.sandSize = 1 - .27 * bites;
        sc.shut = sc.shut || mouthK > .9;
        break;
    }
    case Act::Wait:
    {
        lookAt(p, gazeF, e);
        p.pelvis.y += 3 * e * sin360(.17 * t), p.hipRoll += 2 * e * sin360(.17 * t);
        gesture(false, {-2, 31, 94}, {0, 1, 0}, e);
        if (!carries)
        {
            const double tap = std::max(0., sin360(2.2 * t)) * e;
            const Vec heel{kFootX - 7, kFootY, 0};
            p.toeR = -22 * tap;
            p.footR = heel + about(kY, p.toeR).turn({7, 0, kAnkle});
            if (s.target != kNothing)
                p.shake += 22 * e * sin360(.5 * t);
        }
        break;
    }
    case Act::GiveUp:
    {
        const double u = t / dur, up = e * std::pow(std::sin(kPi * std::min(1., u * 1.3)), 2);
        gesture(true, {30, -40, 100}, {-.2, -1, 0}, up), gesture(false, {30, 40, 100}, {-.2, 1, 0}, up);
        p.pelvis.z -= 3 * up;
        p.bend += 10 * up, p.nod += 12 * up;
        p.shake += (carries ? 24 : 14) * sin360(1.6 * t) * ease((u - .45) / .2) * e;
        break;
    }
    default:
        break;
    }
    if (s.act != Act::Take && s.act != Act::Put && s.act != Act::Pour)
        p.bend += .5 * sin360(.25 * now);
    sc.pose = p;
    return sc;
}

// ---------------------------------------------------------------------------------------------
// The shapes.
namespace shapes
{
struct Oval
{
    Vec middle;
    double x, y; // radii
};
// A flat-shaded body through level ovals from the bottom up, closed at both ends. `under` paints the bottom lid.
inline void loft(Shape& s, const std::vector<Oval>& rings, int sides, Paint colour, double turn = 0, const Paint* under = nullptr)
{
    auto edge = [&](const Oval& o, int i) {
        const double a = rad(turn + 360. * i / sides);
        return o.middle + Vec{o.x * std::cos(a), o.y * std::sin(a), 0};
    };
    for (size_t k = 0; k + 1 < rings.size(); ++k)
    {
        const Oval &low = rings[k], &high = rings[k + 1];
        const Vec inside = (low.middle + high.middle) * .5;
        for (int i = 0; i < sides; ++i)
        {
            const Vec p = edge(low, i), q = edge(low, i + 1), r = edge(high, i), t = edge(high, i + 1);
            outward(s, p, q, t, inside, colour);
            outward(s, p, t, r, inside, colour);
            if (k == 0)
                outward(s, low.middle, p, q, inside, under ? *under : colour);
            if (k + 2 == rings.size())
                outward(s, high.middle, r, t, inside, colour);
        }
    }
}
inline void limb(Shape& s, Oval low, Oval high, int sides, Paint colour, double turn = 0) { loft(s, {low, high}, sides, colour, turn); }
// A tapered tube between any two points. `flat` squashes the second axis.
inline void frustum(Shape& s, Vec a, double ra, Vec b, double rb, int sides, Paint colour, double flat = 1)
{
    const Vec w = unit(b - a), u = unit(cross(w, std::abs(w.z) < .9 ? kZ : kX)), v = cross(w, u) * flat;
    const Vec inside = (a + b) * .5;
    auto edge = [&](Vec c, double r, int i) {
        const double an = 2 * kPi * i / sides;
        return c + u * (r * std::cos(an)) + v * (r * std::sin(an));
    };
    for (int i = 0; i < sides; ++i)
    {
        const Vec p = edge(a, ra, i), q = edge(a, ra, i + 1), r = edge(b, rb, i), t = edge(b, rb, i + 1);
        outward(s, p, q, t, inside, colour);
        outward(s, p, t, r, inside, colour);
        outward(s, a, p, q, inside, colour);
        outward(s, b, r, t, inside, colour);
    }
}
inline void corners(Shape& s, const Vec c[8], Paint colour)
{
    Vec inside;
    for (int i = 0; i < 8; ++i)
        inside = inside + c[i] * .125;
    static const int quads[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
    for (const auto& q : quads)
    {
        outward(s, c[q[0]], c[q[1]], c[q[2]], inside, colour);
        outward(s, c[q[0]], c[q[2]], c[q[3]], inside, colour);
    }
}
inline void block(Shape& s, Vec m, Vec h, Paint colour)
{
    Vec c[8];
    for (int i = 0; i < 8; ++i)
        c[i] = m + Vec{i & 1 ? h.x : -h.x, i & 2 ? h.y : -h.y, i & 4 ? h.z : -h.z};
    corners(s, c, colour);
}
// A box from a to b, `w` wide along `side` and `t` thick across both.
inline void beam(Shape& s, Vec a, Vec b, Vec side, double w, double t, Paint colour)
{
    const Vec d = unit(b - a);
    const Vec u = unit(side - d * dot(side, d)), v = cross(d, u);
    Vec c[8];
    for (int i = 0; i < 8; ++i)
        c[i] = (i & 4 ? b : a) + u * ((i & 1 ? .5 : -.5) * w) + v * ((i & 2 ? .5 : -.5) * t);
    corners(s, c, colour);
}
inline void translate(Shape& s, Vec by)
{
    for (Corner& c : s)
        c.at = c.at + by;
}
} // namespace shapes

inline Shape shapeOf(Part part)
{
    using namespace shapes;
    const Paint skin = paint(0xd9a07c), nose = paint(0xcc7a5c), lid = paint(0xb98266), grey = paint(0xcfccc4), hair = paint(0xaaa69e);
    const Paint shirt = paint(0xd6a62c), cuff = paint(0xb88a20), denim = paint(0x4d6280), bib = paint(0x5a7194), seam = paint(0x394a64);
    const Paint turnup = paint(0x7088a8), brass = paint(0xdcb54a), straw = paint(0xe9cb5c), strawDark = paint(0xc2a043);
    const Paint red = paint(0xb3302a), leather = paint(0x5c3b22), sole = paint(0x24170f), dark = paint(0x1e1a1a), white = paint(0xf2ede0);
    Shape s;
    switch (part)
    {
    case Torso:
    {
        // Dungarees over a round belly, and a mustard shirt above them.
        loft(s, {{{.5, 0, -13}, 14, 16}, {{2, 0, 0}, 18.5, 19.5}, {{7, 0, 14}, 26, 23.5}, {{4.5, 0, 26}, 23.5, 22}, {{3, 0, 31}, 21, 21.5}}, 10,
             denim, 18);
        loft(s, {{{2.5, 0, 29}, 21.6, 22.2}, {{1, 0, 38}, 19, 23.5}, {{0, 0, 44}, 13.5, 22}, {{-.5, 0, 47.5}, 8.5, 13}}, 10, shirt, 18);
        beam(s, {25.3, 0, 26}, {21.4, 0, 41}, kY, 25, 1.6, bib); // the bib
        beam(s, {26.2, 0, 31.5}, {25.3, 0, 36.5}, kY, 11, 1.2, seam); // its pocket
        for (double y : {-10.5, 10.5})
        {
            beam(s, {21.3, y, 40}, {4.5, y * 1.2, 48}, kY, 3.6, 1.4, bib); // straps over the shoulders
            beam(s, {4.5, y * 1.2, 48}, {-17.5, y * 1.1, 32}, kY, 3.6, 1.4, bib);
            block(s, {21.8, y, 38.4}, {.9, 1.8, 1.8}, brass);
        }
        break;
    }
    case Head:
    {
        const Paint mouth = paint(0x3a1a18);
        loft(s, {{{4, 0, 9}, 9.5, 10.5}, {{4.5, 0, 15}, 11.5, 12.5}, {{3.5, 0, 22}, 12, 13}, {{2.5, 0, 28}, 11.5, 12.3}, {{1.5, 0, 32.5}, 8.5, 9.5}},
             10, skin, 18, &mouth);
        frustum(s, {0, 0, -8}, 6.5, {1, 0, 10}, 7, 8, skin); // neck
        frustum(s, {15, 0, 14.5}, 4.4, {24, 0, 12}, 2.6, 6, nose, .9); // a big nose
        for (double y : {-1., 1.})
        {
            frustum(s, {1, y * 12.3, 18}, 3.6, {1, y * 16.4, 18}, 2.4, 6, skin); // ears
            block(s, {-1.5, y * 11.6, 21}, {5, 1.6, 4.5}, hair);              // what hair there is, at the sides
        }
        block(s, {-9, 0, 21}, {2, 9, 5.5}, hair); // and at the back
        break;
    }
    case Jaw:
    {
        loft(s, {{{7.5, 0, 1}, 4.5, 6}, {{6.2, 0, 4.5}, 8, 9.2}, {{4.5, 0, 9.3}, 9.7, 10.8}}, 10, skin, 18);
        // A big drooping moustache that runs with the jaw.
        block(s, {17.2, 0, 11}, {2.2, 3.4, 2.4}, grey);
        for (double y : {-1., 1.})
        {
            beam(s, {16.6, y * 2, 11.6}, {14.6, y * 10.5, 4.2}, kZ, 4.2, 4.4, grey);
            beam(s, {15.4, y * 6.5, 8}, {13.4, y * 12.5, .5}, kZ, 2.4, 3, grey);
        }
        translate(s, kHinge * -1);
        break;
    }
    case Hat:
    {
        // A wide yellow straw hat with a red band, a dented crown and a brim that droops all round.
        loft(s, {{{2, 0, 28.6}, 27, 29}, {{2, 0, 30}, 20, 22}, {{2, 0, 31.2}, 15.5, 17}}, 12, straw, 15, &strawDark);
        loft(s, {{{2, 0, 31}, 14.8, 15.8}, {{1.5, 0, 39}, 13.8, 14.8}, {{1, 0, 45.5}, 11.5, 14}, {{.5, 0, 48.6}, 7, 11.2}}, 10, straw, 18);
        loft(s, {{{2, 0, 31.6}, 15.2, 16.3}, {{1.8, 0, 36}, 14.7, 15.6}}, 10, red, 18);
        break;
    }
    case UpperArmL:
    case UpperArmR:
        loft(s, {{{0, 0, 4.5}, 7.4, 7.4}, {{0, 0, -3}, 8, 8}, {{0, 0, -17}, 7, 7}, {{0, 0, -29}, 6.6, 6.6}}, 8, shirt);
        break;
    case ForearmL:
    case ForearmR:
    {
        const double thumb = part == ForearmL ? 1 : -1; // towards the other hand
        loft(s, {{{0, 0, 1}, 7, 7}, {{0, 0, -6}, 6.6, 6.6}}, 8, cuff);   // rolled sleeve
        loft(s, {{{0, 0, -6}, 5.6, 5.6}, {{0, 0, -27}, 4, 4}}, 8, skin); // thick forearm
        loft(s, {{{.5, 0, -27}, 3.8, 4.4}, {{2, 0, -30}, 6, 6.8}, {{2, 0, -37}, 6.3, 7.4}, {{.5, 0, -41}, 4.6, 6}}, 6, skin); // big fist
        frustum(s, {5, thumb * 3, -29}, 2.4, {6.5, thumb * 2, -38}, 1.8, 5, skin);
        break;
    }
    case ThighL:
    case ThighR:
        loft(s, {{{0, 0, 5}, 10.5, 10.5}, {{0, 0, -18}, 9.6, 9.6}, {{0, 0, -41}, 7.8, 7.8}}, 8, denim);
        break;
    case ShinL:
    case ShinR:
        loft(s, {{{0, 0, 2}, 7.6, 7.6}, {{0, 0, -25}, 6.8, 6.8}}, 8, denim);
        loft(s, {{{0, 0, -24}, 7.6, 7.6}, {{0, 0, -33}, 7.8, 7.8}}, 8, turnup); // turned-up cuffs
        break;
    case BootL:
    case BootR:
        // Chunky brown boots with a heel and a round toe.
        loft(s, {{{-2, 0, -4}, 7.6, 7.2}, {{-2, 0, 9}, 7, 6.6}}, 8, leather);
        frustum(s, {-5, 0, -3.5}, 7, {12, 0, -4.2}, 6.3, 8, leather, .75);
        frustum(s, {11, 0, -4.4}, 6.2, {17.5, 0, -5.3}, 3.6, 8, leather, .7);
        block(s, {4.5, 0, -7.5}, {15, 7.2, 1.7}, sole);
        break;
    case EyesOpen:
        // Tired: small eyes under heavy lids, bags beneath and brows that slope up in the middle.
        for (double y : {-1., 1.})
        {
            block(s, {15.5, y * 5.2, 19.2}, {1, 2.4, 1.6}, white);
            block(s, {16.5, y * 4.6, 19}, {.5, 1.2, 1.3}, dark);
            block(s, {16.1, y * 5.2, 21.1}, {1.2, 3.2, 1.3}, lid); // a heavy lid
            block(s, {15.5, y * 5.2, 16.9}, {.7, 2.8, .45}, lid);  // and a bag under it
            beam(s, {14.9, y * 1.3, 28}, {14.4, y * 9.8, 24.8}, kZ, 3.4, 3.4, grey);
        }
        break;
    case EyesShut:
        for (double y : {-1., 1.})
        {
            block(s, {15.8, y * 5.2, 20.3}, {1.2, 3.8, 2.9}, lid);
            block(s, {17, y * 5.2, 19.4}, {.3, 3.2, .45}, dark);
            beam(s, {14.9, y * 1.3, 27}, {14.4, y * 9.8, 24}, kZ, 3.4, 3.4, grey);
        }
        break;
    case Hammer:
        // Grip at the origin, handle along +Z and the striking face on +X.
        frustum(s, {0, 0, -9}, 1.9, {0, 0, 22}, 1.6, 6, paint(0x8a6238));
        block(s, {0, 0, 24.5}, {3.2, 2.5, 2.6}, paint(0x8d939a));
        frustum(s, {3, 0, 24.5}, 2.6, {kHammerFace, 0, 24.5}, 2.8, 6, paint(0xaab0b7));
        frustum(s, {-3, 0, 24.5}, 2, {-9, 0, 26}, .7, 5, paint(0x8d939a));
        break;
    case Sandwich:
    {
        const Paint bread = paint(0xe6cb92), ham = paint(0xe0948b), leaf = paint(0x8cc063);
        block(s, {0, 0, -2.2}, {5.5, 7, 1.2}, bread);
        block(s, {0, 0, -.7}, {5.8, 7.4, .6}, leaf);
        block(s, {0, 0, .2}, {5.6, 7, .6}, ham);
        block(s, {0, 0, 1.8}, {5.5, 7, 1.2}, bread);
        break;
    }
    case kParts:
        break;
    }
    return s;
}
} // namespace farmer

// Everything there is to draw at one moment, in his frame.
inline Body figure(const State& s, double now) { return farmer::build(farmer::scene(s, now)); }

// The prop he carries, where it is. It rests where it lies for the first half of Take and again for the last of Put.
inline Placed carry(const State& s, double now)
{
    const farmer::Scene sc = farmer::scene(s, now);
    return sc.prop ? sc.carried : Placed{true, {40, 0, 90}, {}, 1};
}

// Where each hand is meant to be when it holds something: on the prop, or on the rail and hammer.
struct Grips
{
    bool left = false, right = false;
    Vec l, r;
};
inline Grips grips(const State& s, double now)
{
    const farmer::Scene sc = farmer::scene(s, now);
    return {sc.holdL, sc.holdR, sc.gripL, sc.gripR};
}

inline lowpoly::Shape shape(Part part) { return farmer::shapeOf(part); }
} // namespace george
