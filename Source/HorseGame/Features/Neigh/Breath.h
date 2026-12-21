#pragma once
// Neigh: the visible breath. Pale low-poly puffs blow out of the nostrils on a call, wisps are
// drawn in while a horse winds up, and a ring spreads on the ground at the moment the mouth opens.
// Plain C++20 with no Unreal types. Tools/Neigh/tests.cpp checks it.
//
// Space  World space in cm, Z up. The engine rebuilds one mesh section from shape() each frame
//        while anything is alive, so there is nothing to render or tick when the horse is quiet.
#include "Features/Neigh/Call.h"
#include "Foundation/LowPoly.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace neigh
{
class Breath
{
public:
    static constexpr int kPuffs = 24;
    static constexpr int kPuffCorners = 8 * 3; // an octahedron
    static constexpr int kRingSides = 16;
    static constexpr int kRingCorners = kRingSides * 2 * 3;
    static constexpr int kCorners = kPuffs * kPuffCorners + kRingCorners;
    static constexpr double kRingSeconds = .8;

    // A call leaves the muzzle. Forward points out of the nostrils.
    void exhale(lowpoly::Vec muzzle, lowpoly::Vec forward, double strength, int count)
    {
        const lowpoly::Vec f = lowpoly::unit(forward);
        const lowpoly::Vec side = lowpoly::unit(lowpoly::cross(f, {0, 0, 1}));
        for (int i = 0; i < count; ++i)
        {
            const double spread = (random() - .5) * .5, lift = (random() - .3) * .3;
            const double speed = (220 + 200 * strength) * (.75 + .5 * random());
            const lowpoly::Vec dir = lowpoly::unit(f + side * spread + lowpoly::Vec{0, 0, lift - .25});
            // Later puffs leave a moment later, so a big call streams out.
            const double delay = .045 * i;
            Puff& p = add();
            p.at = muzzle;
            p.velocity = dir * speed;
            p.life = .75 + .45 * strength + .2 * random();
            p.size = (6.5 + 6 * strength) * (.8 + .4 * random());
            p.age = -delay;
        }
    }

    // While a breath is drawn, small wisps come in towards the nostrils.
    void wisp(lowpoly::Vec muzzle, lowpoly::Vec forward)
    {
        const lowpoly::Vec f = lowpoly::unit(forward);
        const lowpoly::Vec side = lowpoly::unit(lowpoly::cross(f, {0, 0, 1}));
        const lowpoly::Vec from = muzzle + f * (35 + 20 * random()) + side * ((random() - .5) * 40) + lowpoly::Vec{0, 0, (random() - .6) * 25};
        Puff& p = add();
        p.at = from;
        p.velocity = (muzzle - from) * (1 / .45);
        p.life = .45;
        p.size = 3.5 + 2 * random();
        p.inward = true;
    }

    // The ring on the ground, centred under the horse.
    void ripple(lowpoly::Vec feet, double radius)
    {
        ringAt = feet;
        ringRadius = radius;
        ringAge = 0;
    }

    // Someone cut the call short: the breath stops and what is in the air thins out at once.
    void cut()
    {
        for (Puff& p : puffs)
            if (p.life > 0 && !p.inward)
                p.life = p.age < 0 ? 0 : std::min(p.life, p.age + .15);
    }

    // Drops every wisp, for a breath that was let go without a call.
    void dropWisps()
    {
        for (Puff& p : puffs)
            if (p.inward)
                p.life = 0;
    }

    void step(double dt)
    {
        for (Puff& p : puffs)
        {
            if (p.life <= 0)
                continue;
            p.age += dt;
            if (p.age >= p.life)
            {
                p.life = 0;
                continue;
            }
            // A puff waiting its turn (negative age) stays at the nostrils.
            const double moving = std::min(dt, std::max(0., p.age));
            if (moving <= 0)
                continue;
            if (p.inward)
            {
                p.at = p.at + p.velocity * moving;
                continue;
            }
            // Drag, and a little lift as warm breath rises.
            const double decay = std::exp(-2.2 * moving);
            p.at = p.at + p.velocity * ((1 - decay) / 2.2);
            p.velocity = p.velocity * decay + lowpoly::Vec{0, 0, 30 * moving};
        }
        if (ringAge >= 0)
        {
            ringAge += dt;
            if (ringAge >= kRingSeconds)
                ringAge = -1;
        }
    }

    // Puffs in the air, counting wisps.
    int live() const
    {
        int n = 0;
        for (const Puff& p : puffs)
            n += p.life > 0 && p.age >= 0;
        return n;
    }
    bool busy() const
    {
        for (const Puff& p : puffs)
            if (p.life > 0)
                return true;
        return ringAge >= 0;
    }
    // Current radius of the ring, 0 when there is none.
    double ring() const { return ringAge < 0 ? 0 : ringRadius * (.2 + .8 * std::sqrt(ringAge / kRingSeconds)); }

    // Every puff and the ring as flat-shaded triangles, always kCorners long. Anything not in the
    // air collapses to a point at the anchor, which keeps the mesh bounds on the horse.
    lowpoly::Shape shape(lowpoly::Vec anchor) const
    {
        lowpoly::Shape s;
        s.reserve(kCorners);
        const lowpoly::Paint pale = lowpoly::paint(0xeef4f6), shade = lowpoly::paint(0xc9d6dc), ringPaint = lowpoly::paint(0xf6f0dc);
        for (const Puff& p : puffs)
        {
            double r = 0;
            if (p.life > 0 && p.age >= 0)
            {
                const double t = p.age / p.life;
                r = p.inward ? p.size * (1 - t) : p.size * (.4 + 1.1 * std::sin(3.14159265358979 * std::pow(t, .6)));
            }
            octahedron(s, r > .05 ? p.at : anchor, std::max(r, 0.), pale, shade);
        }
        const double radius = ring();
        for (int i = 0; i < kRingSides; ++i)
        {
            const double a = 360. * i / kRingSides, b = 360. * (i + 1) / kRingSides;
            const lowpoly::Vec at = radius > 0 ? ringAt + lowpoly::Vec{0, 0, 3} : anchor;
            // The band thins as it spreads.
            const double fade = ringAge < 0 ? 0 : 1 - ringAge / kRingSeconds;
            const double outer = radius, band = radius * (.95 - .09 * fade);
            const lowpoly::Vec p = lowpoly::rim(at, outer, a), q = lowpoly::rim(at, outer, b);
            const lowpoly::Vec r = lowpoly::rim(at, band, a), t = lowpoly::rim(at, band, b);
            // Facing up: the normal is cross(c - a, b - a).
            lowpoly::face(s, p, t, q, ringPaint);
            lowpoly::face(s, p, r, t, ringPaint);
        }
        return s;
    }

private:
    struct Puff
    {
        lowpoly::Vec at, velocity;
        double age = 0, life = 0, size = 1;
        bool inward = false;
    };

    Puff& add()
    {
        Puff& p = puffs[size_t(next)];
        next = (next + 1) % kPuffs;
        p = Puff{};
        return p;
    }

    double random()
    {
        seed = seed * 1664525u + 1013904223u;
        return double(seed >> 8) / double(1u << 24);
    }

    static void octahedron(lowpoly::Shape& s, lowpoly::Vec c, double r, lowpoly::Paint top, lowpoly::Paint bottom)
    {
        const lowpoly::Vec x{r, 0, 0}, y{0, r * .85, 0}, z{0, 0, r * .8};
        const lowpoly::Vec ring[] = {c + x, c + y, c - x, c - y};
        for (int i = 0; i < 4; ++i)
        {
            const lowpoly::Vec a = ring[i], b = ring[(i + 1) % 4];
            lowpoly::outward(s, c + z, a, b, c, top);
            lowpoly::outward(s, c - z, b, a, c, bottom);
        }
    }

    std::array<Puff, kPuffs> puffs{};
    int next = 0;
    uint32_t seed = 29;
    lowpoly::Vec ringAt;
    double ringRadius = 0, ringAge = -1;
};
} // namespace neigh
