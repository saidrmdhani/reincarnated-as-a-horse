// The gusts that reach the horse are the ones that bend the grass.
//   Tools/check Weather
#include "horsetest.h"

#include "Features/Weather/Gust.h"

#include <fstream>
#include <sstream>

namespace
{
gust::Wind breeze(ht::Gen& g)
{
    const double a = g.range(0, 6.2832);
    return {std::cos(a), std::sin(a), g.range(0, 1.2), g.range(0, 5000)};
}
} // namespace

PROPERTY(aGustIsAShareOfTheWind, 2000)
{
    const gust::Wind w = breeze(g);
    const double x = g.range(-9000, 9000), y = g.range(-9000, 9000), at = gust::at(w, x, y);
    CHECK(at >= 0 && at <= 1);
    CHECK(gust::speed(w, x, y) >= 0 && gust::speed(w, x, y) <= 450 * w.strength * 1.7 + 1e-6);
}

// A step of a hand's breadth or a hundredth of a second never jumps, so the mane is pushed and not struck.
PROPERTY(gustsAreSmooth, 2000)
{
    gust::Wind w = breeze(g);
    const double x = g.range(-9000, 9000), y = g.range(-9000, 9000), at = gust::at(w, x, y);
    CHECK(std::fabs(gust::at(w, x + 10, y) - at) < .06);
    w.clock += .01;
    CHECK(std::fabs(gust::at(w, x, y) - at) < .06);
}

// Fronts travel the way the wind blows.
PROPERTY(frontsBlowDownwind, 500)
{
    gust::Wind w = breeze(g);
    const double x = g.range(-3000, 3000), y = g.range(-3000, 3000), before = gust::at(w, x, y);
    const double carried = 2.4 * .05 / .0025;
    w.clock += .05;
    CHECK(std::fabs(gust::at(w, x + w.x * carried, y + w.y * carried) - before) < .12);
}

// Both sides of the rule are written by hand, so hold the foliage shader to the same numbers.
TEST(theFoliageUsesTheSameFronts)
{
    const std::string here = __FILE__;
    std::ifstream file(here.substr(0, here.rfind('/')) + "/motion.py");
    std::stringstream text;
    text << file.rdbuf();
    const std::string shader = text.str();
    CHECK(shader.find("sin(along * 0.0025 - Wind.w * 2.4 + L.N(P.xy * 0.0009) * 3") != std::string::npos);
    CHECK(shader.find("pow(saturate(front * 0.5 + 0.5), 3)") != std::string::npos);
}

HORSETEST_MAIN()
