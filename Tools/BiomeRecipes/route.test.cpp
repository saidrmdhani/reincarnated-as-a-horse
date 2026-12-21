// The homeward route BiomeRecipesProbe rides, checked without Unreal.
//   Tools/check BiomeRecipes/route
#include "horsetest.h"

#include "Features/BiomeRecipes/BiomeProbeRoute.h"

static genfield::Layout randomLayout(ht::Gen& g)
{
    genfield::Layout l;
    if (g.chance(.25))
        return l; // The fixture the probe runs on.
    l.patchesX = g.between(1, 10);
    l.patchesY = g.between(1, 3);
    l.pathY = g.range(200, 800);
    l.pathBend = g.range(0, 300);
    return l;
}

// #79: the first leg steered at (-200, -220) but only finished once U > -100, so the rider reached its
// target and circled there until the probe timed out. Every leg must finish at its own aim point.
PROPERTY(everyLegFinishesWhereItAims, 500)
{
    const genfield::Layout l = randomLayout(g);
    const auto legs = biomeprobe::homeward(l);
    for (int leg = 0; leg < int(legs.size()); ++leg)
    {
        const probe::Point aim = biomeprobe::aim(l, leg, legs[size_t(leg)].target.x);
        ht::note("patches %dx%d, leg %d aims at (%.1f, %.1f)", l.patchesX, l.patchesY, leg, aim.x, aim.y);
        CHECK(legs[size_t(leg)].reached(aim));
    }
}

// A point that always moves toward the aim point finishes the whole route, from anywhere a
// rider can start, without ever crossing the field's interior on the detour legs.
PROPERTY(aRiderThatFollowsTheAimFinishes, 300)
{
    const genfield::Layout l = randomLayout(g);
    const auto legs = biomeprobe::homeward(l);
    probe::Point at{g.range(-300, 200), g.range(-150, 150) + biomeprobe::pathV(l, 0)};
    int leg = 0;
    const double step = g.range(5, 30);
    const double budget = 4 * (biomeprobe::width(l) + biomeprobe::kBeyond + 1500) / step;
    int steps = 0;
    for (; steps < budget && leg < int(legs.size()); ++steps)
    {
        while (leg < int(legs.size()) && legs[size_t(leg)].reached(at))
            ++leg;
        if (leg >= int(legs.size()))
            break;
        const probe::Point aim = biomeprobe::aim(l, leg, at.x);
        const double d = probe::distance(at, aim);
        if (d > 1e-9)
            at = {at.x + (aim.x - at.x) / d * std::min(step, d), at.y + (aim.y - at.y) / d * std::min(step, d)};
        if (leg == 1)
            CHECK(at.y < 0); // The detour stays off the field.
    }
    ht::note("patches %dx%d step %.1f: stopped on leg %d at (%.1f, %.1f) after %d steps", l.patchesX, l.patchesY, step, leg, at.x, at.y,
             steps);
    CHECK(leg == int(legs.size()));
}

HORSETEST_MAIN()
