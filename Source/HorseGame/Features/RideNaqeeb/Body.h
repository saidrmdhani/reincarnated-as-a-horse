#pragma once
// How Naqeeb's body answers the ride, in plain C++. Everything follows from the velocity and heading the
// horse really has, so a player's own horse and every remote one move alike without extra replication.
//
// Weight  Braking rolls the weight back: the haunches drop and come under, the neck rises. Pushing off
//         squats and stretches the neck. Both spring back and settle after the change is over.
// Turns   The head leads, the forehand follows and the haunches trail. The body leans into the pull.
// Life    Breath, ears, glances and weight shifts come from a shared clock and the player's seed, so
//         everyone sees the same fidget at the same moment.
// Native tests: Tools/check RideNaqeeb
#include "Features/RideNaqeeb/Rig.h"
#include "Foundation/HorseGaits.h"

namespace ride
{
// What the body feels in one frame.
struct Ride
{
    double dt = 0;
    Vec velocity;          // world, cm/s
    double yaw = 0;        // world heading in degrees, positive right
    bool air = false;
    bool relayed = false;  // the velocity arrives over the network, in steps
    double look = 0;       // how far right of the heading the rider looks, degrees
    double rise = 0;       // the ground's pitch under the hooves, degrees, positive climbs
    double cross = 0;      // the ground's roll, degrees, positive when the left side is higher
    double top = horse::speed(horse::Gait::Gallop);
    double clock = 0;      // shared seconds
    uint32_t seed = 0;     // the player
    double free = 1;       // 0 while something else moves the head
    double heard = 0;      // how far right of the heading something stirred, degrees
    double alarm = 0;      // how much it matters, 0 to 1, fading
};

// How the body departs from the clip.
struct Carriage
{
    double sit = 0;             // haunches under, 0 to about 1.1
    double push = 0;            // squat before driving off
    double surge = 0;           // cm forward of the hooves
    double bank = 0;            // degrees, positive leans left
    double chest = 0, hips = 0; // degrees the forehand and haunches point right of the heading
    double pitch = 0;           // degrees nose up, from the ground
    double dipFront = 0, dipHind = 0; // cm down, from landing
    double neck = 0, poll = 0;  // degrees nose up
    double headYaw = 0, headRoll = 0, headPitch = 0;
    double earBack[2] = {}, earTurn[2] = {}; // left, right
    double barrel = 0;          // share the ribs swell
    double breath = 0;          // cm the forehand rises
    double sway = 0;            // cm to the left
    double hipRoll = 0;         // degrees, positive drops the right hip
    double restHind = 0;        // -1 rests the left hind, 1 the right
    double paw = 0;             // -1 stamps the left fore, 1 the right
    double swish = 0;           // tail drive, degrees to the right
    double effort = 0;          // 0 fresh, 1 blown
    double decel = 0;           // cm/s^2 along the travel, positive slows
    double yawRate = 0;         // degrees per second, positive right
    double calm = 0;            // 1 once the horse stands easy
    bool braking = false;
};

inline double noise(uint32_t seed, uint32_t channel, int64_t cell)
{
    uint64_t x = uint64_t(seed) * 0x9e3779b97f4a7c15ull ^ uint64_t(channel) * 0xc2b2ae3d27d4eb4full ^ uint64_t(cell) * 0x165667b19e3779f9ull;
    x = (x ^ x >> 30) * 0xbf58476d1ce4e5b9ull;
    x = (x ^ x >> 27) * 0x94d049bb133111ebull;
    return double((x ^ x >> 31) >> 11) * (2. / 9007199254740992.) - 1;
}
// Holds a random value for a while, then moves to the next one within `snap` of the period.
inline double glance(uint32_t seed, uint32_t channel, double clock, double period, double snap)
{
    const double t = clock / period + noise(seed, channel, -1);
    const double cell = std::floor(t);
    return mix(noise(seed, channel, int64_t(cell) - 1), noise(seed, channel, int64_t(cell)), smooth((t - cell) / snap));
}
// Progress 0 to 1 through an event that happens in some periods, or -1 between them.
inline double event(uint32_t seed, uint32_t channel, double clock, double period, double length, double chance)
{
    const double t = clock + period * noise(seed, channel, -1);
    const int64_t cell = int64_t(std::floor(t / period));
    if (noise(seed, channel, cell) * .5 + .5 > chance)
        return -1;
    const double at = (t - cell * period) - (noise(seed, channel + 1000, cell) * .5 + .5) * (period - length);
    return at >= 0 && at < length ? at / length : -1;
}
inline double swell(double progress) { return progress < 0 ? 0 : std::sin(kPi * progress); }

class Body
{
public:
    void reset() { *this = {}; }

    // A landing at this downward speed. The forehand takes it first.
    void land(double fall)
    {
        const double k = std::clamp(fall, 0., 900.);
        front.v += .40 * k;
        nod.v -= .16 * k;
        late = .08;
        lateFall = k;
    }

    Carriage step(const Ride& r)
    {
        Carriage c;
        const double dt = r.dt;
        if (!ready)
        {
            ready = true;
            last = r.velocity;
            yaw = r.yaw;
        }
        if (dt <= 0)
            return held;

        const double turned = std::remainder(r.yaw - yaw, 360.);
        yaw = r.yaw;
        const double rate = turned / dt;
        c.yawRate = rate;
        const double a = r.yaw * kPi / 180;
        const Vec ahead{std::cos(a), std::sin(a), 0}, right{-ahead.y, ahead.x, 0};
        Vec change = (r.velocity - last) * (1 / dt);
        change.z = 0;
        last = r.velocity;
        // Air gives no footing to push against, so the body only feels what the hooves can do.
        rough = mix(rough, r.air ? Vec{} : change, 1 - std::exp(-22 * dt));
        // Updates from another machine land about 30 times a second, so their jolts need a second pass.
        felt = r.relayed ? mix(felt, rough, 1 - std::exp(-20 * dt)) : rough;
        const double speed = flat(r.velocity), forward = dot(r.velocity, ahead);
        const double along = dot(felt, ahead), side = dot(felt, right);
        const double pace = std::clamp(speed / r.top, 0., 1.);
        c.decel = speed > 1 ? -dot(felt, r.velocity) / speed : 0;
        if (braking ? c.decel < 120 || r.air : c.decel > 350 && speed > 60 && !r.air)
            braking = !braking;
        if (speed < 8)
            braking = false;
        c.braking = braking;

        // The haunches stay under until the stop is nearly done, then push the horse upright again.
        const double gather = braking && forward > 60 ? std::tanh(c.decel / 1500) * std::sqrt(std::min(1., speed / 520)) : 0;
        gathered = braking && forward > 60 ? std::max(gathered, gather) : 0;
        c.sit = sit.step(dt, gathered, gathered > sit.x ? 13 : 8.5, .62);
        const double drive = r.air ? 0 : std::clamp(along / 1500, 0., 1.) * (1 - .55 * pace);
        c.push = push.step(dt, drive, 13, .6);
        c.surge = surge.step(dt, std::clamp(-along * .0042, -8., 9.5), 9.5, .33);
        c.neck = neck.step(dt, 12 * gathered - 9 * drive, 7.5, .36) + nod.step(dt, 0, 10, .4);
        c.poll = -.75 * c.neck;

        c.bank = bank.step(dt, -soften(std::atan(side / 981) * 180 / kPi * .36, 14), 7.5, .68);
        // The rider can ask for any turn at once, but the body has to be swung round. Each part starts
        // after the one in front of it, and trails for as long as the turn lasts.
        const double swung = rate - turning;
        turning = rate;
        chest.v -= swung;
        hips.v -= swung;
        c.chest = soften(chest.step(dt, -.008 * rate, 16, .9), 20);
        c.hips = soften(hips.step(dt, -.03 * rate, 11, .85), 30);
        const double wish = soften(rate * .085, 17) + soften(r.look * .4, 17);
        c.headYaw = c.chest + lead.step(dt, soften(wish - c.chest, 28), 17, .62);

        c.pitch = pitch.step(dt, r.air ? 0 : r.rise, 9, .9);
        c.bank -= .35 * tilt.step(dt, r.air ? 0 : r.cross, 8, .9);

        if (late > 0 && (late -= dt) <= 0)
            hind.v += .34 * lateFall;
        c.dipFront = front.step(dt, 0, 13, .42);
        c.dipHind = hind.step(dt, 0, 12, .45);

        // Hard work deepens and quickens the breath, and it takes a while to come back.
        effort += (pace * pace - effort) * (1 - std::exp(-dt * (pace * pace > effort ? .12 : .055)));
        c.effort = effort;
        breath = std::fmod(breath + dt * (.21 + 1.05 * effort), 1.);
        const double air = std::sin(2 * kPi * breath) + .25 * std::sin(4 * kPi * breath + .6);
        c.barrel = air * (.02 + .022 * effort);
        c.breath = air * (.8 + 1.1 * effort) * (1 - .7 * pace);

        still = speed < 5 && std::fabs(rate) < 20 && !r.air ? still + dt : 0;
        calm += ((still > .9 ? 1 : 0) - calm) * (1 - std::exp(-dt * (still > .9 ? 1.4 : 9)));
        c.calm = calm;
        attention.step(dt, std::clamp(r.alarm, 0., 1.), 19, .75);
        live(c, r, pace);
        held = c;
        return c;
    }

private:
    void live(Carriage& c, const Ride& r, double pace) const
    {
        const double t = r.clock;
        const uint32_t s = r.seed;
        for (int i = 0; i < 2; ++i)
        {
            // Each ear listens on its own. Speed and hard stops lay both back.
            const uint32_t ear = uint32_t(10 + i);
            const double flick = event(s, ear + 2, t, 3.3, .34, .62);
            c.earTurn[i] = r.free * (1 - .75 * pace) * 26 * glance(s, ear, t, 2.4, .1);
            c.earBack[i] = 17 * pace + 26 * std::min(c.sit, 1.) + 7 * glance(s, ear + 6, t, 3.7, .12) +
                           (1 - .6 * pace) * 30 * swell(flick) * std::fabs(std::sin(flick * 9));
        }
        // Something stirred: the near ear goes to it, then the head comes up and round as far as the pace allows.
        const double heed = r.free * std::clamp(attention.x, 0., 1.1), toward = std::clamp(r.heard, -100., 100.);
        for (int i = 0; i < 2; ++i)
        {
            c.earTurn[i] = mix(c.earTurn[i], .62 * toward, std::min(1., heed * 1.3));
            c.earBack[i] = mix(c.earBack[i], -9 + .16 * std::fabs(toward), std::min(1., heed));
        }
        c.headYaw += heed * (1 - .55 * pace) * .34 * toward;
        c.neck += heed * (1 - .5 * pace) * 8;
        c.headPitch += heed * 2;
        const double idle = calm * r.free * (1 - std::min(1., heed));
        const double shake = event(s, 20, t, 21, .8, .55), rattle = swell(shake) * std::sin(shake * .8 * 2 * kPi * 4.6);
        c.headYaw += idle * (10 * glance(s, 21, t, 6.1, .12) + 8 * rattle);
        c.headRoll += idle * (3 * glance(s, 22, t, 7.3, .14) + 9 * rattle);
        c.neck += idle * 3.2 * glance(s, 23, t, 5.2, .2);
        c.headPitch += idle * 3.5 * glance(s, 24, t, 4.3, .12);
        c.sway = calm * 2.3 * glance(s, 25, t, 6.7, .22);

        const double doze = event(s, 26, t, 22, 13, .7);
        if (calm > .9 && still > 4 && doze >= 0)
        {
            const double eased = smooth(0, .06, doze) * smooth(1, .95, doze);
            c.restHind = (noise(s, 27, int64_t(t / 60)) < 0 ? -1 : 1) * eased;
            c.hipRoll = 2.6 * c.restHind;
        }
        const double stamp = event(s, 28, t, 27, .55, .5);
        if (calm > .9 && stamp >= 0)
            c.paw = (noise(s, 29, int64_t(t / 27)) < 0 ? -1 : 1) * swell(stamp);

        const double swish = event(s, 30, t, 5.1, .7, .6);
        c.swish = (1 - .6 * pace) * 42 * swell(swish) * std::sin(swish * 2 * kPi) * (noise(s, 31, int64_t(t / 5.1)) < 0 ? -1 : 1);
    }

    bool ready = false, braking = false;
    Vec last, rough, felt;
    double yaw = 0, turning = 0, gathered = 0, late = 0, lateFall = 0, effort = 0, breath = 0, still = 0, calm = 0;
    Spring sit, push, surge, neck, nod, bank, chest, hips, lead, pitch, tilt, front, hind, attention;
    Carriage held;
};

// Moves the body from the clip's pose. The hooves go back to the ground afterwards (Legs.h).
inline void carry(Pose& p, const Carriage& c)
{
    const Vec ground{};
    p.rotate(Pelvis, about(kUp, c.hips), ground);
    const Quat bend = about(kUp, (c.chest - c.hips) * .5);
    p.rotate(Spine, bend);
    p.rotate(Chest, bend);

    // Sitting turns the trunk about the withers, so the croup drops while the shoulders hold.
    const double low = 17.5 * c.sit + 3.6 * c.push;
    p.rotate(Pelvis, about(kLeft, low), p.at[Chest]);
    p.rotate(Pelvis, about(kLeft, 11 * c.sit + 3 * c.push));
    p.rotate(Spine, about(kLeft, -8 * c.sit - 2 * c.push));
    p.shift(Pelvis, {-c.surge, c.sway, c.breath * .4 - 8 * c.sit - 2.5 * c.push});

    const double dip = std::atan((c.dipHind - c.dipFront) / 109) * 180 / kPi;
    p.shift(Pelvis, {0, 0, -c.dipHind});
    p.rotate(Pelvis, about(kLeft, dip));
    p.rotate(Pelvis, about(kLeft, c.pitch), ground);
    p.rotate(Pelvis, about({1, 0, 0}, -c.bank), ground);
    p.rotate(Pelvis, about({1, 0, 0}, c.hipRoll));
    p.rotate(Spine, about({1, 0, 0}, -c.hipRoll));

    // The head stays level and looks where the horse is going.
    const double yaw = c.headYaw - c.chest, level = .55 * c.bank + c.headRoll;
    const double nose = c.neck - .5 * c.pitch;
    p.rotate(Neck, about(kUp, yaw * .4) * about({1, 0, 0}, level * .3) * about(kLeft, nose));
    p.rotate(Poll, about(kUp, yaw * .25) * about(kLeft, c.poll * .5));
    p.rotate(Head, about(kUp, yaw * .35) * about({1, 0, 0}, level * .7) * about(kLeft, c.poll * .5 + c.headPitch));
    for (int i = 0; i < 2; ++i)
        p.rotate(EarL + i, p.turn[Head] * about(kUp, (i ? 1 : -1) * std::fabs(c.earTurn[i]) * .6 + c.earTurn[i] * .4) *
                               about(kLeft, c.earBack[i]) * p.turn[Head].inverse());
}
} // namespace ride
