#pragma once
// Turns a clip pose into Naqeeb moving under his own weight. The game runs this on an animation worker;
// native tests run the same code on the clips in Tools/RideNaqeeb/clips.h.
#include "Features/RideNaqeeb/Mane.h"

namespace ride
{
struct Moment
{
    Footing footing;
    Carriage carriage;
    Vec wind;           // world, cm/s
    double lift = 0;    // degrees the tail is carried up
    double swing = 0;   // degrees the tail is swung
    double body = 1;    // 0 leaves the trunk to another slice
    double clock = 0;   // seconds, for the flutter in the mane
};

class Motion
{
public:
    Legs legs;
    Mane mane;

    void reset() { *this = {}; }

    void step(Pose& p, const Pose& rest, Moment m)
    {
        if (m.footing.dt > .3)
            reset();
        body += (m.body - body) * (1 - std::exp(-14 * m.footing.dt));
        if (!started)
            body = m.body;
        started = true;
        m.footing.weight *= body > .99 || m.body > 0 ? 1 : 0;
        const Pose clip = p;
        if (body > .002)
            carry(p, fade(m.carriage, body));
        legs.stand(p, clip, rest, m.carriage, m.footing);
        hang(p, rest, m);
        mane.step(m.footing.dt, p, rest, m.footing.frame, m.wind, m.clock);
    }

private:
    static Carriage fade(Carriage c, double k)
    {
        if (k > .999)
            return c;
        for (double* v : {&c.sit, &c.push, &c.surge, &c.bank, &c.chest, &c.hips, &c.pitch, &c.dipFront, &c.dipHind, &c.neck, &c.poll,
                          &c.headYaw, &c.headRoll, &c.headPitch, &c.earBack[0], &c.earBack[1], &c.earTurn[0], &c.earTurn[1], &c.barrel,
                          &c.breath, &c.sway, &c.hipRoll, &c.restHind, &c.paw})
            *v *= k;
        return c;
    }

    // The tail hangs from the croup by its own weight.
    void hang(Pose& p, const Pose& rest, const Moment& m)
    {
        const Vec tip{129.78, 0, 22.22};
        const Frame& f = m.footing.frame;
        // The clips flap the tail once a stride. The hair makes its own waves, so it only follows how the tail is carried.
        std::array<Vec, 6> goal;
        Quat lean;
        Vec end = p.at[Tail1];
        goal[0] = f.out(end);
        for (int i = 0; i < 5; ++i)
        {
            const Vec link = i < 4 ? p.at[Tail1 + i + 1] - p.at[Tail1 + i] : p.turn[Tail5].turn(tip - rest.at[Tail5]);
            calm[i] = groomed ? mix(calm[i], link, 1 - std::exp(-m.footing.dt / .35)) : link;
            const double share = .12 + .06 * i;
            lean = about(kUp, (m.swing + m.carriage.swish) * share) * about(kLeft, -m.lift * share) * lean;
            end = end + lean.turn(unit(calm[i])) * length(link);
            goal[i + 1] = f.out(end);
        }
        groomed = true;
        const Vec croup = p.at[Tail1];
        const Quat trunk = p.turn[Pelvis];
        typename Strand<5>::Hair hair;
        hair.held = .7;
        tail.step(m.footing.dt, goal, m.wind, hair, [&](Vec from, Vec at, int i) {
            // Keep the hair behind the buttocks, off the flanks and off the ground.
            Vec q = trunk.inverse().turn(f.in(at) - croup);
            const double behind = 13 - std::min(0., q.z + 20) * .02;
            q.x = std::max(q.x, std::min(behind, 13.));
            q.y = std::clamp(q.y, -13. * i, 13. * i);
            Vec back = croup + trunk.turn(q);
            // A link keeps its length, so a tail that meets the ground lies along it.
            const Vec root = f.in(from);
            const double link = length(at - from);
            Vec way = unit(back - root) * link;
            if (root.z + way.z < 5)
            {
                const double drop = std::clamp(5 - root.z, -link, link), along = std::sqrt(link * link - drop * drop);
                const Vec level = flat(way) > .01 ? Vec{way.x, way.y, 0} * (1 / flat(way)) : Vec{1, 0, 0};
                way = level * along + kUp * drop;
            }
            return f.out(root + way);
        });
        for (int i = 0; i < 5; ++i)
        {
            const Vec from = i < 4 ? p.at[Tail1 + i + 1] - p.at[Tail1 + i] : p.turn[Tail5].turn(tip - rest.at[Tail5]);
            const Vec to = f.in(tail.at[i + 1]) - f.in(tail.at[i]);
            p.rotate(Tail1 + i, between(from, to));
        }
    }

    Strand<5> tail;
    std::array<Vec, 5> calm{}; // each link of the tail as the clip carries it, over the last stride
    bool groomed = false;
    double body = 1;
    bool started = false;
};
} // namespace ride
