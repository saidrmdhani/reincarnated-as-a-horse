#pragma once
// The meadow's small creatures: how songbirds, hares and butterflies stand, look about, feed, take
// fright and settle again. Plain C++20 with no Unreal types; Tools/MeadowLife/tests.cpp checks it.
//
// Units     Centimetres, seconds and degrees in Unreal's axes. Every creature faces +X.
// Parts     A pose is a list of rigid parts. Tools/MeadowLife/model.py models each about its joint.
// Agreeing  Where a creature lives comes from the shared clock and its hash, so every client finds it
//           in the same place. What sends it off is a horse, and everyone sees the same horses.
#include "Features/RideNaqeeb/Rig.h"
#include <algorithm>
#include <array>
#include <vector>

namespace meadow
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
using ride::Spring;

constexpr double kPi = 3.14159265358979;
const Vec kAhead{1, 0, 0}, kRight{0, 1, 0}, kUp{0, 0, 1};

inline uint32_t mix(uint32_t h)
{
    h = (h ^ (h >> 16)) * 0x7feb352dU;
    h = (h ^ (h >> 15)) * 0x846ca68bU;
    return h ^ (h >> 16);
}
inline double part(uint32_t h, int n) { return mix(h + 0x9e3779b9u * uint32_t(n + 1)) / 4294967296.; }

struct Dice
{
    uint32_t state = 1;
    double roll()
    {
        state = mix(state + 0x9e3779b9u);
        return state / 4294967296.;
    }
    double range(double a, double b) { return a + (b - a) * roll(); }
    bool chance(double p) { return roll() < p; }
};

inline double wrap(double degrees) { return degrees - 360 * std::floor((degrees + 180) / 360); }
inline double heading(Vec way) { return std::atan2(way.y, way.x) * 180 / kPi; }
inline Vec toward(double yaw) { return {std::cos(yaw * kPi / 180), std::sin(yaw * kPi / 180), 0}; }
inline double flat(Vec v) { return std::hypot(v.x, v.y); }
inline double ease(double t) { return t <= 0 ? 0 : t >= 1 ? 1 : t * t * (3 - 2 * t); }
inline double lerp(double a, double b, double t) { return a + (b - a) * t; }
inline double nudge(double from, double to, double most) { return from + std::clamp(to - from, -most, most); }
inline double follow(double from, double to, double rate, double dt) { return to + (from - to) * std::exp(-rate * dt); }

struct Frame
{
    Vec at;
    Quat turn;
    Vec operator()(Vec local) const { return at + turn.turn(local); }
    Frame child(Vec local, Quat q) const { return {(*this)(local), turn * q}; }
};

enum Mesh
{
    BirdBody, BirdHead, BirdWingL, BirdWingR, BirdTail, BirdLeg,
    HareRump, HareChest, HareHead, HareEar, HareForeleg, HareHindleg, HareScut,
    FlyBody, FlyWingL, FlyWingR, MeshCount
};
// How many of each part one creature has.
inline int uses(int mesh) { return mesh == BirdLeg || mesh == HareEar || mesh == HareForeleg || mesh == HareHindleg ? 2 : 1; }

struct Part
{
    int mesh = 0;
    Vec at;
    Quat turn;
    Vec scale{1, 1, 1};
};

// What a creature has to know about the ground. The world answers with traces.
struct Land
{
    virtual ~Land() = default;
    // The ground below a point. False where nothing small could stand: water, walls or thin air.
    virtual bool stand(Vec from, Vec& at, Vec& normal) = 0;
    // Whether something the size of a hare can run from one point to the other.
    virtual bool clear(Vec from, Vec to) = 0;
    // Whether a creature there is out in the open, not in a bush where nobody would ever see it.
    virtual bool open(Vec at) = 0;
};

// Ground a creature would choose to stop on.
inline bool settle(Land& land, Vec from, Vec& at, Vec& normal) { return land.stand(from, at, normal) && land.open(at); }

struct Horse
{
    Vec at, vel;
};

// How fast a horse is closing on a place.
inline double closing(const Horse& h, Vec place)
{
    const Vec to = place - h.at;
    const double d = flat(to);
    return d < 1 ? flat(h.vel) : std::max(0., (h.vel.x * to.x + h.vel.y * to.y) / d);
}

// The faster a horse comes, the earlier a creature leaves. A horse that stands still is part of the field.
inline double reach(const Horse& h, Vec place, double still, double moving, double perSpeed)
{
    const double speed = flat(h.vel);
    return lerp(still, moving, ease((speed - 25) / 90)) + perSpeed * closing(h, place);
}

// The stretch of the shared clock a creature is in. Each one keeps its own time.
inline int64_t epoch(double clock, uint32_t hash, double span) { return int64_t(std::floor(clock / span + part(hash, 40))); }

// Where a creature spends an epoch. Later attempts are for when the first spot is under water.
inline Vec site(uint32_t hash, int64_t when, int attempt, Vec middle, double radius)
{
    const uint32_t h = mix(hash ^ mix(uint32_t(when) * 2654435761u + uint32_t(attempt) * 97u));
    return middle + toward(360 * part(h, 0)) * (radius * std::sqrt(part(h, 1)));
}

// How good a place is to flee to: away from the horse and out of its path.
inline double refuge(Vec from, Vec to, const Horse& h)
{
    const Vec away = from - h.at, way = to - from;
    const double speed = flat(h.vel), d = flat(way);
    double score = d < 1 ? -9 : (away.x * way.x + away.y * way.y) / (d * std::max(1., flat(away)));
    if (speed > 60 && d >= 1)
        score -= .8 * std::max(0., (h.vel.x * way.x + h.vel.y * way.y) / (speed * d));
    return score;
}

// A leg drawn from its joint to its foot.
inline Part limb(int mesh, Vec joint, Vec foot, double rest, double yaw)
{
    const Vec down = foot - joint;
    const double l = std::max(length(down), .1);
    return {mesh, joint, between({0, 0, -1}, down) * about(kUp, yaw), {1, 1, l / rest}};
}

// Songbirds ----------------------------------------------------------------------------------------

constexpr double kBirdLeg = 4.2;   // hip to toes
constexpr double kBirdCruise = 940;

// A rail, sign or branch a small bird can sit on: the straight run along its top.
struct Rail
{
    Vec a, b;
    bool on = false;
    double along() const { return heading(b - a); }
};

// Is there something under both feet? The stones along a wall have gaps between them.
inline bool foothold(Land& land, const Rail& rail, Vec at)
{
    const Vec run = unit(rail.b - rail.a);
    for (double side : {-1.3, 1.3})
    {
        const Vec foot = at + run * side;
        Vec under, normal;
        if (!land.stand(foot + kUp * 6, under, normal) || std::fabs(under.z - foot.z) > 1.8)
            return false;
    }
    return true;
}

// The nearest firm place to this far along it.
inline Vec perch(Land& land, const Rail& rail, double on)
{
    const Vec run = unit(rail.b - rail.a);
    const double end = length(rail.b - rail.a) - 3;
    for (double aside : {0., 3., -3., 6., -6.})
        if (const Vec at = rail.a + run * std::clamp(on + aside, 3., end); foothold(land, rail, at))
            return at;
    return rail.a + run * on;
}

struct Bird
{
    enum Mood : uint8_t { Feed, Alert, Crouch, Fly, Hidden };

    Vec at, vel;             // under its feet
    Vec goal;                // where it is flying
    bool crown = false;      // the goal is in a tree, out of sight
    Rail rail;               // what the goal is on, when it isn't the ground
    double yaw = 0;
    int kind = 0;            // 2 is a wagtail
    double nerve = 1;        // below one is shy
    Mood mood = Feed;
    Dice dice;

    // Counts down to the next thing it does, or to leaving once something has frightened it.
    double wait = 0, fright = -1;
    double pitch = 18, bank = 0, nod = 0, look = 0, lookTo = 0, tall = 0;
    double fold = 1, beat = 0, swing = 0, spread = 0, fluff = -1, bound = 0;
    double hop = -1, peck = -1;
    int hops = 0, pecks = 0;
    Vec hopFrom, hopTo;
    double hopWas = 0, hopYaw = 0, air = 0;
    Vec under;               // ground below while flying
    double checked = 0;
    Spring knee, tail;

    void start(uint32_t hash, Vec place, int species)
    {
        dice.state = hash;
        at = goal = under = place;
        kind = species;
        yaw = dice.range(-180, 180);
        nerve = dice.range(.8, 1.25);
        wait = dice.range(0, 1.5);
        lookTo = look = dice.range(-60, 60);
    }

    bool grounded() const { return mood == Feed || mood == Alert || mood == Crouch; }

    // Something frightened it, or its neighbour left. It goes after `delay`.
    void leave(Vec to, bool intoCrown, double delay, Rail onto = {})
    {
        if (mood == Hidden || mood == Fly)
        {
            goal = to, crown = intoCrown, rail = onto;
            if (mood == Hidden)
                mood = Fly, vel = {0, 0, 60}, fold = 0, bound = dice.roll();
            return;
        }
        if (mood == Crouch || fright >= 0)
            return;
        next = to, nextRail = onto, crown = intoCrown;
        fright = delay;
    }

    void step(double dt, Land& land, const Horse* horse, Vec wind, Vec home)
    {
        if (mood == Hidden || dt <= 0)
            return;
        air += dt;
        if (mood == Fly)
            soar(dt, land, wind);
        else
            forage(dt, land, horse, wind, home);
        const double turn = wrap(lookTo - look);
        look = nudge(look, look + turn, 950 * dt); // a flick, then dead still
        knee.step(dt, 0, 34, .55);
        tail.step(dt, 0, kind == 2 ? 20 : 26, kind == 2 ? .1 : .3);
    }

private:
    Vec next; // where it will go once it has made up its mind
    Rail nextRail;

    void forage(double dt, Land& land, const Horse* horse, Vec wind, Vec home)
    {
        vel = {};
        bank = follow(bank, 0, 14, dt);
        fold = follow(fold, 1, 16, dt);
        spread = follow(spread, 0, 9, dt);
        swing = follow(swing, 0, 20, dt);
        if (fluff >= 0 && (fluff += dt / .8) > 1)
            fluff = -1;

        if (fright >= 0 && (fright -= dt) < 0)
        {
            mood = Crouch;
            goal = next, rail = nextRail;
            wait = .075;
            hop = peck = -1;
        }
        if (mood == Crouch)
        {
            // Down into its legs, then off them.
            pitch = follow(pitch, 6, 30, dt);
            knee.x = nudge(knee.x, -1.9, 40 * dt);
            nod = follow(nod, 20, 25, dt);
            lookTo = 0;
            if ((wait -= dt) <= 0)
            {
                const double way = heading(goal - at);
                yaw += std::clamp(wrap(way - yaw), -70., 70.);
                vel = toward(yaw) * dice.range(150, 230) + Vec{0, 0, dice.range(260, 350)};
                mood = Fly;
                bound = 0;
                air = 0;
                tail.v += 300;
            }
            return;
        }

        const double near2d = horse ? flat(horse->at - at) : 1e9;
        const bool wary = horse && near2d < 1.75 * reach(*horse, at, 80, 250, .5) * nerve;
        if (wary != (mood == Alert))
        {
            mood = wary ? Alert : Feed;
            if (wary)
                wait = dice.range(.05, .3), pecks = 0;
        }
        tall = follow(tall, mood == Alert ? 1 : 0, mood == Alert ? 14 : 3, dt);

        if (hop >= 0)
        {
            const double time = std::fabs(wrap(hopYaw - hopWas)) > 100 ? .2 : kind == 2 ? .1 : .15;
            hop += dt / time;
            const double t = std::min(hop, 1.), size = flat(hopTo - hopFrom);
            at = hopFrom + (hopTo - hopFrom) * t;
            at.z += 4 * t * (1 - t) * (kind == 2 ? .6 : 1.4 + .22 * size);
            yaw = hopWas + wrap(hopYaw - hopWas) * ease(t);
            pitch = follow(pitch, 18 + 16 * (.5 - t), 25, dt);
            if (hop >= 1)
            {
                hop = -1;
                at = hopTo;
                knee.v -= kind == 2 ? 12 : 34;
                tail.v += kind == 2 ? 420 : 160;
                wait = --hops > 0 ? dice.range(.03, .1) : dice.range(.12, .5);
                if (hops <= 0 && dice.chance(.6))
                    lookTo = dice.range(-75, 75);
            }
            return;
        }
        if (peck >= 0)
        {
            peck += dt / .23;
            const double down = ease(peck / .36) * (1 - ease((peck - .52) / .48));
            pitch = lerp(16, -46, down);
            nod = lerp(0, 6, down);
            lookTo = 0;
            if (peck >= 1)
            {
                peck = -1;
                wait = --pecks > 0 ? dice.range(.02, .12) : dice.range(.15, .6);
            }
            return;
        }
        pitch = follow(pitch, lerp(rail.on ? 32 : 18, 36, tall), 12, dt);
        nod = follow(nod, 0, 14, dt);
        if ((wait -= dt) > 0)
            return;
        if (rail.on)
        {
            sit(land, horse);
            return;
        }

        if (mood == Alert)
        {
            // It watches with one eye and edges away.
            const double from = heading(horse->at - at);
            if (dice.chance(.45))
                jump(land, from + 180 + dice.range(-50, 50), dice.range(8, 17), 1);
            else
            {
                lookTo = std::clamp(wrap(from + (dice.chance(.5) ? 55 : -55) - yaw), -95., 95.);
                tail.v += 260;
                wait = dice.range(.15, .55);
            }
            return;
        }
        const double strayed = flat(home - at), roll = dice.roll();
        if (roll < .42)
            peck = 0, pecks = 1 + int(dice.range(0, 3.6));
        else if (roll < .74 || strayed > 170)
        {
            double way = yaw + dice.range(-75, 75);
            if (strayed > 170)
                way = heading(home - at) + dice.range(-35, 35);
            else if (flat(wind) > 420) // feathers lie flat when it faces the wind
                way = heading(wind * -1) + dice.range(-45, 45);
            jump(land, way, dice.range(6, 15), 1 + int(dice.range(0, 2.9)));
        }
        else if (roll < .95)
        {
            lookTo = dice.range(-85, 85);
            wait = dice.range(.18, .8);
        }
        else
        {
            fluff = 0;
            wait = dice.range(.8, 1.3);
        }
    }

    // On a rail it faces across it, shuffles along it and turns about.
    void sit(Land& land, const Horse* horse)
    {
        const double across = rail.along() + (std::fabs(wrap(rail.along() + 90 - yaw)) < 90 ? 90 : -90), roll = dice.roll();
        const bool askew = std::fabs(wrap(across - yaw)) > 32;
        if (mood == Alert)
            lookTo = std::clamp(wrap(heading(horse->at - at) + (dice.chance(.5) ? 50 : -50) - yaw), -95., 95.), tail.v += 300;
        if (askew || roll < .34)
        {
            // Sideways a little, never out of its own place, or right round.
            const bool about = !askew && roll < .08;
            const Vec run = unit(rail.b - rail.a);
            const Vec to = at + run * (askew || about ? 0 : dice.range(4, 9) * (dice.chance(.5) ? 1 : -1));
            const double on = dot(to - rail.a, run);
            hopFrom = hopTo = at;
            if (flat(to - goal) < 10 && on > 2 && on < length(rail.b - rail.a) - 2 && foothold(land, rail, to))
                hopTo = to;
            hop = 0;
            hops = 1;
            hopWas = yaw;
            hopYaw = wrap(across + (about ? 180 : 0) + dice.range(-22, 22));
            knee.v -= 16;
        }
        else if (roll < .84 || mood == Alert)
        {
            if (mood != Alert)
                lookTo = dice.range(-95, 95);
            if (roll > .7)
                tail.v += 380;
            wait = dice.range(.25, 1.3) * (mood == Alert ? .5 : 1);
        }
        else
            fluff = 0, wait = dice.range(1, 2);
    }

    void jump(Land& land, double way, double stretch, int count)
    {
        Vec to, normal;
        const Vec aim = at + toward(way) * stretch;
        wait = .2;
        if (!settle(land, aim + kUp * 25, to, normal) || std::fabs(to.z - at.z) > 12)
            return;
        hop = 0;
        hops = std::max(hops, count);
        hopFrom = at, hopTo = to;
        hopWas = yaw;
        hopYaw = yaw + std::clamp(wrap(way - yaw), -80., 80.);
        knee.v -= 20;
        lookTo = dice.range(-20, 20);
    }

    void soar(double dt, Land& land, Vec wind)
    {
        const Vec to = goal - at;
        const double d = flat(to);
        if ((checked -= dt) <= 0)
        {
            checked = .12;
            Vec found, normal;
            if (land.stand(at + vel * .15 + kUp * 60, found, normal))
                under = found;
        }
        // Wings beat in bursts and close between them, so it rises and dips across the field.
        bound += dt / .82;
        const double cycle = bound - std::floor(bound);
        const bool arriving = d < 300, leaving = air < .7;
        const bool beating = arriving || leaving || cycle < .6;

        const double brake = std::sqrt(2 * 1100 * std::max(d - 6, 0.));
        const double fast = std::min(kBirdCruise, 70 + brake);
        const double top = std::min(560., 30 + d * .42) * (crown ? .5 : 1);
        double aim = goal.z + (d > 60 ? top : d * .3);
        if (d > 220)
            aim = std::max(aim, under.z + 130);
        double climb = std::clamp((aim - at.z) * 3.2, -430., 400.);
        if (!arriving && !leaving)
            climb += beating ? 110 : -165;
        const Vec way = d > 1 ? Vec{to.x / d, to.y / d, 0} : toward(yaw);
        Vec want = way * fast + wind * (arriving ? 0 : .22);
        want.z = climb;
        const Vec change = want - vel;
        const double most = (arriving ? 3400 : 1900) * dt, size = length(change);
        vel = vel + change * (size > most ? most / size : 1);
        const Vec before = at;
        at = at + vel * dt;
        if (d > 40)
            at.z = std::max(at.z, under.z + 2);

        const double was = yaw;
        if (flat(vel) > 40)
            yaw = nudge(yaw, yaw + wrap(heading(vel) - yaw), 700 * dt);
        bank = follow(bank, std::clamp(-.09 * (yaw - was) / dt, -55., 55.), 9, dt);
        const double flare = arriving ? ease(1 - (d - 30) / 200) : 0;
        pitch = follow(pitch, lerp(std::clamp(.65 * std::atan2(vel.z, std::max(120., flat(vel))) * 180 / kPi, -35., 42.), 52, flare), 14, dt);
        nod = follow(nod, -pitch * .75, 20, dt);
        lookTo = 0;
        tall = follow(tall, 0, 6, dt);
        spread = follow(spread, std::max(flare, leaving ? .7 : .1), 14, dt);
        fold = follow(fold, beating ? 0 : .93, beating ? 40 : 24, dt);
        beat += dt * (flare > .2 || leaving ? 17 : 14.5);
        swing = follow(swing, beating ? (flare > .2 || leaving ? 1 : .8) : 0, 30, dt);

        const Vec left = goal - at;
        if (length(left) < 7 || (d < 25 && dot(goal - before, left) < 0))
        {
            at = goal;
            yaw = wrap(yaw);
            if (crown)
            {
                mood = Hidden;
                return;
            }
            mood = Feed;
            fright = -1;
            knee.v -= 46;
            tail.v += 420;
            hops = pecks = 0;
            wait = dice.range(.35, 1.1); // it looks round before it feeds
            lookTo = dice.range(-70, 70);
            if (dice.chance(.5))
                fluff = 0;
        }
    }

public:
    std::array<Part, 7> pose() const
    {
        const bool flying = mood == Fly;
        const double puff = fluff >= 0 ? std::sin(kPi * std::min(fluff, 1.)) : 0, rattle = puff * std::sin(air * 2 * kPi * 13);
        const double hopping = hop >= 0 ? 1 : 0;
        // The body rides up as the wings push down.
        const double stroke = std::sin(2 * kPi * beat), heave = flying ? .9 * swing * std::cos(2 * kPi * beat) : 0;
        const Frame root{at, about(kUp, yaw)};
        const double hip = kBirdLeg + std::clamp(knee.x, -2.6, .8) + .5 * tall + heave;
        const Frame body = root.child({0, 0, hip}, about(kAhead, bank + 7 * rattle) * about(kRight, -pitch));
        const double size = 1 + .13 * puff;

        std::array<Part, 7> p;
        p[0] = {BirdBody, body.at, body.turn, {1, size, size}};
        // The head holds its own angle to the world whatever the body does.
        const Quat face = about(kUp, yaw + look + 16 * rattle) * about(kAhead, .25 * bank + 12 * rattle) *
                          about(kRight, -(flying ? pitch + nod : lerp(4, pitch + nod, peck >= 0 || mood == Crouch ? 1 : 0)));
        p[1] = {BirdHead, body({4.6 - .3 * tall, 0, 3.5 + 1.1 * tall}), face, {1, 1, 1}};
        for (int i = 0; i < 2; ++i)
        {
            const double s = i ? 1 : -1;
            const double up = 10 + 58 * swing * stroke, back = -6 + 20 * std::max(0., std::cos(2 * kPi * beat)) * swing;
            const Quat open = about(kAhead, s * up) * about(kUp, s * back) * about(kRight, -9 * swing * std::cos(2 * kPi * beat));
            const Quat shut = about(kAhead, s * (-62 + 14 * puff)) * about(kUp, s * 80);
            const double f = std::clamp(fold, 0., 1.);
            p[2 + i] = {i ? BirdWingR : BirdWingL, body({2.6, s * 2.9 * size, 3.6}), body.turn * blend(open, shut, f),
                        {lerp(1, .85, f), lerp(1, .72, f), 1}};
        }
        const double wag = std::clamp(tail.x, -24., 30.);
        p[4] = {BirdTail, body({-5.6, 0, 1.7}), body.turn * about(kRight, 6 + wag + 16 * spread * (flying ? 1 : 0)),
                {kind == 2 ? 1.6 : 1, 1 + 1.7 * spread, 1}};
        for (int i = 0; i < 2; ++i)
        {
            const double s = i ? 1 : -1;
            const Vec joint = body({-.2, s * 1.5, .2});
            Vec foot = root({0, s * 1.5, 0});
            if (flying)
            {
                // Tucked in flight, reaching for the ground at the end.
                const double down = std::max(ease((spread - .55) / .3) * (air > .7 ? 1 : 0), ease(1 - air / .16));
                foot = joint + (body.turn.turn({-3.4, 0, -.6})) * (1 - down) + Vec{0, 0, -4} * down;
            }
            else if (hopping > 0)
                foot = joint + root.turn.turn({-1.6 * std::sin(2 * kPi * std::min(hop, 1.)), 0, 0}) + (foot - joint) * (1 - .3 * std::sin(kPi * std::min(hop, 1.)));
            p[5 + i] = limb(BirdLeg, joint, foot, kBirdLeg, yaw);
        }
        return p;
    }
};

// Hares --------------------------------------------------------------------------------------------

struct Hare
{
    enum Mood : uint8_t { Graze, Sit, Wash, Freeze, Bolt };

    Vec at, up{0, 0, 1}, goal;
    double yaw = 0, speed = 0, nerve = 1;
    Mood mood = Graze;
    Dice dice;
    double wait = 0, clock = 0;

    double stride = 0;             // where it is in a bound: 0 the forefeet strike, half way the hind feet push
    double lope = 0;               // left to go of a short unhurried move
    double jink = 0, jinkIn = 0, dodge = 0, checked = 0;
    bool hemmed = false, tight = false; // something stands in its way, or right in front of it
    double sit = 0, crouch = 0, wash = 0, lean = 0, headPitch = 0, headYaw = 0, headTo = 0, ears = 0;
    std::array<double, 2> earTurn{}, earTo{};
    double earIn = 0, flick = -1;
    int flicking = 0;
    Spring bob;

    void start(uint32_t hash, Vec place)
    {
        dice.state = hash;
        at = goal = place;
        yaw = dice.range(-180, 180);
        nerve = dice.range(.85, 1.2);
        wait = dice.range(.5, 4);
        clock = dice.range(0, 50);
    }

    void bolt(Vec to)
    {
        goal = to;
        if (mood != Bolt)
        {
            mood = Bolt;
            stride = .45; // hind feet first
            jinkIn = dice.range(.35, .8);
            bob.v += 60;
        }
    }

    void step(double dt, Land& land, const Horse* horse, Vec home)
    {
        if (dt <= 0)
            return;
        clock += dt;
        if (mood == Bolt)
            run(dt, land, horse);
        else
            live(dt, land, horse, home);

        const double rate = speed < 1 ? 0 : 1.25 + speed / 520;
        if (rate > 0)
            stride = std::fmod(stride + rate * dt, 1.);
        if (speed > 1)
        {
            at = at + toward(yaw) * (speed * dt);
            Vec found, normal;
            if (land.stand(at + kUp * 70, found, normal))
            {
                at.z = follow(at.z, found.z, 25, dt);
                if (std::fabs(at.z - found.z) > 30)
                    at.z = found.z;
                up = unit(up + (normal - up) * (1 - std::exp(-12 * dt)));
            }
        }
        const double washing = mood == Wash ? 1 : 0, sat = mood == Sit ? 1 : mood == Wash ? .8 : 0;
        sit = follow(sit, sat, 7, dt);
        wash = follow(wash, washing, 8, dt);
        crouch = follow(crouch, mood == Freeze ? 1 : 0, mood == Freeze ? 16 : 5, dt);
        bob.step(dt, 0, 20, .4);

        // Nibbling, washing or watching.
        const bool feeding = mood == Graze && speed < 1;
        const double nibble = feeding ? 3.5 * std::sin(clock * 2 * kPi * 3.1) : 0;
        const double scrub = washing * 13 * std::sin(clock * 2 * kPi * 2.6);
        headPitch = follow(headPitch, feeding ? -52 + nibble : mood == Freeze ? -4 : mood == Bolt ? -6 : -8 + scrub, mood == Bolt ? 14 : 9, dt);
        headYaw = nudge(headYaw, headTo, 260 * dt);
        ears = follow(ears, mood == Freeze ? 1 : mood == Bolt ? .55 : feeding ? .35 : 0, 11, dt);
        if ((earIn -= dt) <= 0)
        {
            earIn = dice.range(.3, 1.6);
            const int side = dice.chance(.5);
            earTo[side] = dice.range(-55, 75);
            if (dice.chance(.25))
                flick = 0, flicking = side;
        }
        if (flick >= 0 && (flick += dt / .3) > 1)
            flick = -1;
        for (int i = 0; i < 2; ++i)
            earTurn[i] = nudge(earTurn[i], mood == Bolt || mood == Freeze ? 0 : earTo[i], 420 * dt);
    }

private:
    void live(double dt, Land& land, const Horse* horse, Vec home)
    {
        const double d = horse ? flat(horse->at - at) : 1e9, alarm = horse ? reach(*horse, at, 220, 520, .75) * nerve : 0;
        lean = follow(lean, 0, 8, dt);
        if (horse && d < 1.9 * alarm && flat(horse->vel) > 25)
        {
            // Flat to the ground and still, watching. It only runs when the horse keeps coming.
            if (mood != Freeze)
                mood = Freeze, wait = dice.range(1.2, 2.4), lope = 0;
            wait = std::max(wait, .8);
            headTo = std::clamp(wrap(heading(horse->at - at) - yaw), -50., 50.);
        }
        speed = nudge(speed, lope > 0 ? 95 : 0, (lope > 0 ? 500 : 700) * dt);
        if (lope > 0)
        {
            lope -= speed * dt;
            const double way = heading(goal - at);
            yaw += std::clamp(wrap(way - yaw), -160 * dt, 160 * dt);
            if (!land.clear(at, at + toward(yaw) * 60))
                lope = 0;
            else if (lope <= 0 && !land.open(at + toward(yaw) * (speed * speed / 1400)))
                lope = 15; // on through the bush before it stops
            return;
        }
        if ((wait -= dt) > 0)
            return;
        const double roll = dice.roll();
        if (mood == Freeze)
            mood = Sit, wait = dice.range(1.5, 3.5);
        else if (roll < .45)
        {
            mood = Graze;
            wait = dice.range(1.8, 5);
            // On to the next mouthful, drifting back to where it belongs.
            const bool stray = flat(home - at) > 260;
            goal = at + toward(stray ? heading(home - at) + dice.range(-30, 30) : yaw + dice.range(-70, 70)) * 100;
            lope = dice.range(18, 70);
        }
        else if (roll < .68)
            mood = Graze, wait = dice.range(2, 5);
        else if (roll < .9)
            mood = Sit, wait = dice.range(1.6, 4.5);
        else
            mood = Wash, wait = dice.range(2, 3.6);
        headTo = mood == Sit ? dice.range(-55, 55) : 0;
    }

    void run(double dt, Land& land, const Horse* horse)
    {
        const Vec to = goal - at;
        const double d = flat(to);
        if ((jinkIn -= dt) <= 0)
        {
            // It throws the chase off with a hard cut to one side.
            jink = d > 700 ? (jink > 0 ? -1 : 1) * dice.range(35, 65) : 0;
            jinkIn = dice.range(.45, 1.1);
        }
        jink = follow(jink, 0, 1.6, dt);
        if ((checked -= dt) <= 0)
        {
            checked = .05;
            const double ahead = 110 + speed * .3, way = heading(to) + jink;
            const auto open = [&](double yawTo, double l) { return land.clear(at, at + toward(yawTo) * std::min(l, d + 20)); };
            hemmed = !open(yaw, ahead * .8);
            tight = hemmed && !open(yaw, 95);
            // Round whichever side asks the least of it, given the way it is already going.
            double best = 1e9;
            dodge = 0;
            for (const double turn : {0., 25., -25., 50., -50., 80., -80., 115., -115., 150., -150.})
            {
                const double cost = std::fabs(turn) + .35 * std::fabs(wrap(way + turn - yaw));
                if (cost < best && open(way + turn, ahead))
                    best = cost, dodge = turn;
            }
        }
        const double want = wrap(heading(to) + jink + dodge - yaw), turn = std::clamp(want * 7, -430., 430.);
        yaw = wrap(yaw + turn * dt);
        lean = follow(lean, std::clamp(turn * speed / 981 * .045, -32., 32.), 10, dt);
        headTo = std::clamp(want * .5, -30., 30.);
        const double brake = std::sqrt(2 * 1500 * std::max(d - 10, 0.));
        const double most = std::min(1180., 60 + brake) * (tight ? .05 : hemmed ? .4 : std::fabs(want) > 60 ? .55 : 1);
        speed = nudge(speed, most, (most > speed ? 3300 : tight ? 7000 : 3600) * dt);
        if (hemmed && !land.clear(at, at + toward(yaw) * std::min(speed * dt + 12, d)))
            speed = 0; // it props on its forelegs and swings round
        if (d < 24)
        {
            speed = 0;
            mood = Sit;
            wait = dice.range(2, 4.5);
            headTo = horse ? std::clamp(wrap(heading(horse->at - at) - yaw), -75., 75.) : 0;
            bob.v -= 40;
        }
    }

public:
    std::array<Part, 10> pose() const
    {
        const double pace = std::min(speed / 900, 1.), move = ease(speed / 70), w = 2 * kPi * stride;
        // One bound: the forefeet strike, the back folds and the hind feet land past them, then it springs out long.
        const double flex = move * (.35 + .65 * pace) * std::sin(w), lift = move * (2.5 + 11 * pace);
        const double rise = lift * (.6 * std::max(0., -std::sin(w)) + .3 * std::max(0., std::sin(w)));
        const double rock = -move * (4 + 8 * pace) * std::cos(w);
        const double breath = .25 * std::sin(clock * 2 * kPi * lerp(1.1, 3.2, std::max(crouch, pace)));
        const Frame root{at, between(kUp, unit(up * .8 + kUp * .2)) * about(kUp, yaw) * about(kAhead, lean)};
        const double high = 15 + 4 * sit - 4.6 * crouch + rise + std::clamp(bob.x, -3., 3.) - 1.5 * move * pace;
        const double arch = 24 * std::max(0., flex) + 9 * std::min(0., flex);
        const Frame rump = root.child({0, 0, high + breath}, about(kRight, -(2 + 26 * sit + rock + arch - 3 * crouch)));
        const Frame chest = root.child({0, 0, high}, about(kRight, -(6 + 34 * sit + rock - arch - 5 * crouch)));

        std::array<Part, 10> p;
        const double fill = 1 + .02 * breath;
        p[0] = {HareRump, rump.at, rump.turn, {1, fill, fill}};
        p[1] = {HareChest, chest.at, chest.turn, {1, fill, fill}};
        const double nose = .5 * std::sin(clock * 2 * kPi * 5.3) * (1 - pace);
        const Frame head{chest({17.5, 0, 5.2}), root.turn * about(kUp, headYaw) * about(kRight, -(headPitch + nose + 14 * crouch))};
        p[2] = {HareHead, head.at, head.turn, {1, 1, 1}};
        for (int i = 0; i < 2; ++i)
        {
            const double s = i ? 1 : -1;
            const double shake = flick >= 0 && flicking == i ? 22 * std::sin(kPi * flick) * std::sin(flick * 2 * kPi * 3) : 0;
            const double back = lerp(16, 74, ears) + 7 * pace * std::cos(w - .9) * move + shake;
            const Quat turn = head.turn * about(kAhead, s * (10 - 6 * ears)) * about(kRight, -back) * about(kUp, s * earTurn[i]);
            p[3 + i] = {HareEar, head({-.6, s * 1.9, 4.2}), turn, {1, 1, 1}};
        }
        for (int i = 0; i < 2; ++i)
        {
            const double s = i ? 1 : -1, side = s * .035 * 2 * kPi;
            // Forefeet.
            const Vec elbow = chest({11, s * 2.9, -3});
            Vec foot = root({12 + 3 * sit - 1.5 * crouch, s * 3.2, 0});
            const double swing = (20 + 34 * pace) * std::cos(w + .44 + side);
            const Vec running = elbow + root.turn.turn(about(kRight, -swing).turn({0, 0, -13 + 3 * pace * std::max(0., std::sin(w + .44))}));
            foot = foot + (running - foot) * move;
            if (wash > .01)
            {
                const double rub = std::sin(clock * 2 * kPi * 2.6 + (i ? .5 : 0));
                foot = foot + (head({6.5 + 2.5 * rub, s * 2.2, -3.2 + 1.6 * rub}) - foot) * wash;
            }
            const double low = root({0, 0, 0}).z + dot(foot - root.at, Vec{up.x, up.y, 0}) * -.8;
            foot.z = std::max(foot.z, low);
            p[5 + i] = limb(HareForeleg, elbow, foot, 13, yaw);

            // Hind feet: long, flat on the ground until it springs.
            const Vec hock = root({-11 - 1.5 * sit, s * 6.6, 9.2 - 1.2 * crouch});
            const double kick = move * (10 + (18 + 44 * pace) * std::cos(w - 2.39 + side));
            Frame leg{hock + (rump({-12, s * 6.6, -5.8}) - hock) * move, root.turn * about(kRight, -kick)};
            const double ground = std::min(leg({7, 0, -9}).z, leg({-6.4, 0, -9}).z);
            const double floor = root({-11, 0, 0}).z;
            if (ground < floor)
                leg.at.z += floor - ground;
            p[7 + i] = {HareHindleg, leg.at, leg.turn, {1, 1, 1}};
        }
        const double scut = 18 * pace * move + 10 * crouch * -1;
        p[9] = {HareScut, rump({-22.5, 0, -1.5}), rump.turn * about(kRight, scut), {1, 1, 1}};
        return p;
    }
};

// Butterflies --------------------------------------------------------------------------------------

struct Butterfly
{
    Vec at, vel, goal, normal{0, 0, 1};
    double yaw = 0, up = 60, beat = 0, clock = 0, wait = 0, high = 70;
    bool resting = true;
    Dice dice;
    Vec push;
    double pushIn = 0;

    void start(uint32_t hash, Vec place)
    {
        dice.state = hash;
        at = goal = place;
        yaw = dice.range(-180, 180);
        clock = dice.range(0, 20);
        high = dice.range(45, 110);
    }

    void fly(Vec to)
    {
        goal = to;
        if (resting)
        {
            resting = false;
            vel = {0, 0, 90};
            beat = 0;
        }
    }

    // `air` moves it: the wind, and what a horse drags past.
    void step(double dt, Vec air)
    {
        clock += dt;
        const double gust = length(air);
        if (resting)
        {
            // Wings open to the sun and close again. In a gust it shuts them and holds on.
            const double slow = .5 - .5 * std::cos(clock * 2 * kPi / 2.7), held = ease((gust - 260) / 200);
            up = follow(up, lerp(lerp(6, 82, slow * slow), 84 + 3 * std::sin(clock * 31), held), 12, dt);
            return;
        }
        const Vec to = goal - at;
        const double d = flat(to);
        if ((pushIn -= dt) <= 0)
        {
            // It never holds a line.
            pushIn = dice.range(.12, .34);
            push = toward(dice.range(0, 360)) * dice.range(20, 170) + kUp * dice.range(-90, 120);
        }
        const double calm = ease((d - 15) / 70);
        const double aim = goal.z + (d > 40 ? high * calm : 0);
        Vec want = (d > 1 ? Vec{to.x / d, to.y / d, 0} : Vec{}) * std::min(150., 25 + d * 1.6) + push * calm;
        want.z = std::clamp((aim - at.z) * 2.4, -110., 130.) + push.z * calm;
        // Light enough that the air takes it along.
        vel = vel + (want + air * (.45 * calm) - vel) * (1 - std::exp(-7 * dt));
        at = at + vel * dt;
        beat += dt * 9.5;
        // Each stroke throws the body up.
        up = 34 + 50 * std::sin(2 * kPi * beat);
        if (flat(vel) > 15)
            yaw = nudge(yaw, yaw + wrap(heading(vel) - yaw), 420 * dt);
        if (d < 6 && std::fabs(goal.z - at.z) < 5)
        {
            at = goal;
            vel = {};
            resting = true;
        }
    }

    std::array<Part, 3> pose() const
    {
        const double lift = resting ? 0 : -2.4 * std::sin(2 * kPi * beat);
        const Frame root{at + kUp * (.45 + lift), (resting ? between(kUp, normal) : Quat{}) * about(kUp, yaw) * about(kRight, resting ? -4 : -18)};
        std::array<Part, 3> p;
        p[0] = {FlyBody, root.at, root.turn, {1, 1, 1}};
        for (int i = 0; i < 2; ++i)
            p[1 + i] = {i ? FlyWingR : FlyWingL, root.at, root.turn * about(kAhead, (i ? 1 : -1) * up), {1, 1, 1}};
        return p;
    }
};
} // namespace meadow
