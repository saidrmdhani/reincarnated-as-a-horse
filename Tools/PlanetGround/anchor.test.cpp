// The planet anchor read from the server's command line.
//   Tools/check PlanetGround/anchor
#include "horsetest.h"

#include "Features/PlanetGround/PlanetGround.h"

// #82: FParse::Value stopped at the first comma, so -PlanetAnchor=3,-0.52,0.75 became face 3 at (0, 0)
// and the server and its clients built different worlds from what the probe asked for.
PROPERTY(anchorKeepsAllThreeNumbers, 1000)
{
    const int face = g.between(0, 5);
    const double u = g.range(-1, 1), v = g.range(-1, 1);
    char line[256];
    std::snprintf(line, sizeof line, "/Game/Map -server -PlanetSeed=73 -PlanetAnchor=%d,%.17g,%.17g -PastureFeatures=PlanetGround,PlanetGroundProbe",
                  face, u, v);
    ht::note("%s", line);
    const auto a = planetground::anchorFromCommandLine(line);
    CHECK(a.has_value());
    if (a)
    {
        CHECK(a->face == face);
        CHECK(a->u == u);
        CHECK(a->v == v);
    }
}

TEST(incompleteAnchorsAreRefused)
{
    CHECK(!planetground::anchorFromCommandLine("-PlanetAnchor=3"));
    CHECK(!planetground::anchorFromCommandLine("-PlanetAnchor=3,0.5"));
    CHECK(!planetground::anchorFromCommandLine("-PlanetAnchor=3,0.5,x"));
    CHECK(!planetground::anchorFromCommandLine("-PlanetSeed=3"));
}

HORSETEST_MAIN()
