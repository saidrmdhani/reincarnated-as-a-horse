// How a bale hangs from a horse's mouth, checked natively.
//   Tools/check PaddockToys
#include "horsetest.h"

#include "Features/PaddockToys/Grip.h"

#include <algorithm>
#include <cmath>

// The mouth's component ticks during physics, so each force lands on the following step. Servers tick at 30.
PROPERTY(aHeldBaleSettles, 500)
{
    const double rate = g.range(24, 120), dt = 1 / rate;
    const double start = g.range(-110, 110);
    double off = start, closing = 0, late = 0, early = 0, end = 0;
    ht::note("%.1f Hz from %.1f cm", rate, start);
    for (double t = 0; t < 4; t += dt)
    {
        const double push = std::clamp(paddocktoys::carry(off, closing, dt), -12500., 12500.);
        closing -= late * dt;
        off += closing * dt;
        late = push;
        if (t > 1 && t < 2)
            early = std::max(early, std::abs(off));
        if (t > 3)
            end = std::max(end, std::abs(off));
    }
    CHECK(early < 4);
    CHECK(end < .1);
}

TEST(aBaleKeepsUpWithAGallop)
{
    // Speed is matched, so only the change of speed leaves the bale behind.
    double off = 0, closing = 900, late = 0, worst = 0;
    for (int i = 0; i < 90; ++i)
    {
        const double push = std::clamp(paddocktoys::carry(off, closing, 1. / 30), -12500., 12500.);
        closing -= late / 30;
        off += closing / 30;
        late = push;
        worst = std::max(worst, std::abs(off));
    }
    CHECK(worst < 110);
    CHECK(std::abs(off) < 1);
}

HORSETEST_MAIN()
