#pragma once
// Rides Naqeeb without Unreal: the real clips, physics rules and pose code at any frame rate.
#include "Features/RideNaqeeb/Motion.h"
#include "Features/RideNaqeeb/Pace.h"
#include "Foundation/HorseWeight.h"
#include "clips.h"

#include <functional>

namespace sim
{
using namespace ride;

inline Pose clipAt(int clip, double phase)
{
    static const Pose rest = restPose();
    const clips::Joint(*rows)[kBones] = clip == 0 ? clips::kWalk : clip == 1 ? clips::kTrot : clip == 2 ? clips::kCanter : clip == 3 ? clips::kGallop : clips::kJump;
    const int counts[] = {int(std::size(clips::kWalk)), int(std::size(clips::kTrot)), int(std::size(clips::kCanter)), int(std::size(clips::kGallop)), int(std::size(clips::kJump))};
    if (clip > 4)
        return rest;
    const double t = std::clamp(phase, 0., 1.) * (counts[clip] - 1);
    const int a = std::min(int(t), counts[clip] - 2);
    Pose p;
    for (int i = 0; i < kBones; ++i)
    {
        const auto &u = rows[a][i], &v = rows[a + 1][i];
        const double k = t - a;
        p.at[i] = Vec{mix(u[0], v[0], k), mix(u[1], v[1], k), mix(u[2], v[2], k)} * .1;
        double turn = v[3] - u[3];
        turn = std::remainder(turn, 3600.);
        p.turn[i] = about(kLeft, (u[3] + turn * k) * .1);
    }
    return p;
}

struct Rider
{
    double forward = 0;     // -1..1 along the heading
    double heading = 0;     // degrees the rider wants to face
    int gait = 3;
};

struct Horse
{
    Vec at, velocity;
    double yaw = 0, phase = 0, clock = 100;
    Vec wind;
    double weights[6] = {0, 0, 0, 0, 0, 1};
    double relay = 0;       // seconds between updates from the horse's own machine, 0 for one's own horse
    Vec heard;              // the velocity in the last update
    double waited = 1;
    int stride = -1;
    std::function<double(double, double)> ground = [](double, double) { return 0.; };
    double deep = 0, wading = 0; // cm of water around the legs, and what the legs have noticed of it
    double gap = 0;              // cm the game's capsule floats above the ground
    bool lent = false;           // another slice moves the whole body, as the belly dance does
    Body body;
    Motion motion;
    Carriage carriage;
    Pose pose;
    Frame frame;

    Ground probe(Vec p) const
    {
        const double e = 2, z = ground(p.x, p.y);
        const Vec n = unit({-(ground(p.x + e, p.y) - z) / e, -(ground(p.x, p.y + e) - z) / e, 1});
        return {{p.x, p.y, z}, n, true};
    }

    void tick(double dt, const Rider& rider)
    {
        // The rules URidingMovement applies on the ground.
        const double a = yaw * kPi / 180;
        const Vec ahead{std::cos(a), std::sin(a), 0};
        const double turn = std::remainder(rider.heading - yaw, 360.), most = horse::swing(float(flat(velocity))) * dt;
        const double turned = std::clamp(turn, -most, most);
        double v = dot(velocity, ahead);
        const double top = horse::kGaitSpeed[rider.gait];
        if (rider.forward && v <= top)
            v = std::min(top, v + 3000 * horse::push(float(std::fabs(v))) * dt * rider.forward);
        else
            v = std::copysign(double(horse::slowed(float(std::fabs(v)), float(dt))), v);
        yaw += turned;
        const double b = yaw * kPi / 180;
        velocity = Vec{std::cos(b), std::sin(b), 0} * v;
        at = at + velocity * dt;
        at.z = ground(at.x, at.y);
        clock += dt;

        const double speed = flat(velocity);
        Ride r;
        r.dt = dt;
        r.velocity = velocity;
        if (relay > 0)
        {
            if ((waited += dt) >= relay)
            {
                waited = std::fmod(waited, relay);
                heard = {std::round(velocity.x), std::round(velocity.y), 0};
            }
            r.velocity = heard;
            r.relayed = true;
        }
        r.yaw = yaw;
        r.look = std::remainder(rider.heading - yaw, 360.);
        r.clock = clock;
        r.seed = 7;
        const Vec f{std::cos(b), std::sin(b), 0};
        r.rise = std::atan((ground(at.x + f.x * 70, at.y + f.y * 70) - ground(at.x - f.x * 70, at.y - f.y * 70)) / 140) * 180 / kPi;
        carriage = body.step(r);

        stride = speed > 1 ? strideFor(speed, rider.gait, stride, -carriage.decel) : -1;
        const int clip = speed > 1 && !carriage.braking ? stride : 5;
        const double length[] = {1, 20 / 30., .6, .5, 1};
        double rate = 0;
        if (stride >= 0)
        {
            rate = std::min(1.25, speed / horse::kGaitSpeed[stride]) * (v < 0 ? -1 : 1);
            phase += rate * dt / length[stride];
            phase -= std::floor(phase);
        }
        double sum = 0;
        for (int i = 0; i < 6; ++i)
        {
            weights[i] += ((i == clip) - weights[i]) * (1 - std::exp(-12 * dt));
            sum += weights[i];
        }
        Pose p;
        for (int c = 0; c < 6; ++c)
        {
            const Pose q = clipAt(c, phase);
            for (int i = 0; i < kBones; ++i)
                p.at[i] = p.at[i] + q.at[i] * (weights[c] / sum);
        }
        // Turns blend about one axis, so their angles average.
        for (int i = 0; i < kBones; ++i)
        {
            double angle = 0;
            for (int c = 0; c < 6; ++c)
            {
                const Quat q = clipAt(c, phase).turn[i];
                angle += 2 * std::atan2(q.y, q.w) * 180 / kPi * weights[c] / sum;
            }
            p.turn[i] = about(kLeft, angle);
        }

        frame.at = at + kUp * gap;
        frame.turn = about(kUp, yaw + 180);
        Moment m;
        m.footing.dt = dt;
        m.footing.frame = frame;
        m.footing.velocity = velocity;
        m.footing.deep = wading += (deep - wading) * (1 - std::exp(-7 * dt));
        m.footing.yawRate = turned / dt;
        m.footing.stopping = horse::stopping(float(speed));
        m.footing.stride = speed > 30 && !carriage.braking;
        m.footing.clipSpeed = stride >= 0 ? rate * horse::kGaitSpeed[stride] : 0;
        m.footing.stance = stride >= 0 ? std::min(.8, kStance[stride] * length[stride] / std::max(std::fabs(rate), .05)) : .2;
        for (int i = 0; i < kLegs; ++i)
            m.footing.ground[i] = probe(motion.legs.hooves[i].next.x || motion.legs.hooves[i].next.y ? motion.legs.hooves[i].next : at);
        m.carriage = carriage;
        m.clock = clock;
        m.wind = wind;
        m.footing.lent = lent;
        m.body = lent ? 0 : 1;
        static const Pose rest = restPose();
        motion.step(p, rest, m);
        pose = p;
    }
};
} // namespace sim
