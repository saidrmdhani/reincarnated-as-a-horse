// The streaming course as GroundStreamingProbe rides it, checked without Unreal.
//   Tools/check GroundStreaming/route
#include "horsetest.h"

#include "Features/GroundStreaming/Course.h"
#include "Foundation/HorseBody.h"

namespace
{
// The cleared corridor either side of the path's centre, and a boulder's footprint (a rotated cube's
// circumcircle). A rider's whole body must fit in the corridor.
double corridor(const genfield::Field& f) { return f.layout.pathHalfWidth + f.layout.pathFeather; }
double footprint(const streaming::Boulder& b) { return 1.31 * b.radius; }
} // namespace

TEST(ridersFitInsideTheClearedCorridor)
{
    const auto f = streamcourse::field();
    CHECK(streamcourse::kProbeLane + horse::halfWidth() <= corridor(f));
}

// #80: boulders were placed by their centre, so a 50 cm stone could stand with half its body in the
// riding lane and catch a galloping horse. No seed, no tile may put any part of one in the corridor.
PROPERTY(bouldersStayOutOfTheCorridor, 120)
{
    const auto f = streamcourse::field(g.next());
    const streaming::TileKey tile{g.between(0, f.layout.patchesX - 1), g.between(0, f.layout.patchesY - 1)};
    for (const auto& b : streaming::boulders(f, tile))
    {
        ht::note("seed %llu tile (%d, %d) boulder %016llx at (%.1f, %.1f) r %.1f, path at %.1f", (unsigned long long)f.seed, tile.x,
                 tile.y, (unsigned long long)b.id, b.x, b.y, b.radius, streamcourse::pathY(f, b.x));
        CHECK(std::abs(b.y - streamcourse::pathY(f, b.x)) >= corridor(f) + footprint(b));
    }
}

// #80: the horses turn off the track and ride north to the arena along X = kStartX. A boulder at that
// turn caught the body. The keep-out circle protects the turn for every seed...
PROPERTY(bouldersLeaveTheArenaTurnClear, 120)
{
    const auto f = streamcourse::field(g.next());
    const double keepX = f.layout.originX + f.layout.keepOutX, keepY = f.layout.originY + f.layout.keepOutY;
    const int column = int(f.layout.keepOutX / f.layout.patchSize);
    for (int dx = -1; dx <= 1; ++dx)
        for (int y = 0; y < f.layout.patchesY; ++y)
            if (column + dx >= 0 && column + dx < f.layout.patchesX)
                for (const auto& b : streaming::boulders(f, {column + dx, y}))
                {
                    ht::note("seed %llu boulder at (%.1f, %.1f) r %.1f", (unsigned long long)f.seed, b.x, b.y, b.radius);
                    CHECK(std::hypot(b.x - keepX, b.y - keepY) >= 0.9 * f.layout.keepOutRadius);
                }
}

// The keep-out is what protects that turn, so it must stand on the approach line, just north of the
// path where the horse swings round, and be at least a gallop's turning circle across.
TEST(keepOutGuardsTheArenaTurn)
{
    const auto f = streamcourse::field();
    const double keepX = f.layout.originX + f.layout.keepOutX, keepY = f.layout.originY + f.layout.keepOutY;
    const double pathAtTurn = streamcourse::pathY(f, streamcourse::kStartX), turn = horse::turningRadius(horse::Gait::Gallop);
    CHECK(std::abs(keepX - streamcourse::kStartX) < 1);
    CHECK(keepY > pathAtTurn && keepY < pathAtTurn + 3 * turn);
    CHECK(f.layout.keepOutRadius >= turn);
}

// ...and on the course the game and its probe ride (seed 73), the whole approach is clear for the body.
// Other seeds can put a boulder on the approach's far end, north of the keep-out (see the README).
TEST(approachIsClearOnTheProbesCourse)
{
    const auto f = streamcourse::field();
    const double x = streamcourse::kStartX, from = streamcourse::pathY(f, x), to = f.layout.originY + f.layout.patchesY * f.layout.patchSize;
    for (int column = 0; column < f.layout.patchesX; ++column)
        for (int y = 0; y < f.layout.patchesY; ++y)
            for (const auto& b : streaming::boulders(f, {column, y}))
                CHECK(std::hypot(b.x - x, b.y - std::clamp(b.y, from, to)) >= horse::halfWidth() + footprint(b));
}

// #80: the probe aimed straight at turnarounds 4 km apart and cut across the path's bends onto the
// verge. Every aim keeps the straight line to it inside the corridor, with room for the body.
PROPERTY(probeAimsKeepTheRiderOnTheTrack, 3000)
{
    const auto f = streamcourse::field(g.next());
    const int leg = g.between(1, 4), side = g.chance(.5) ? 1 : -1;
    const double atX = g.range(-4300, 4300);
    const probe::Point from{atX, streamcourse::pathY(f, atX) - side * streamcourse::kProbeLane};
    const probe::Point aim = streamcourse::probeAim(f, leg, side, atX);
    ht::note("seed %llu leg %d side %d from (%.1f, %.1f) aim (%.1f, %.1f)", (unsigned long long)f.seed, leg, side, from.x, from.y, aim.x,
             aim.y);
    for (int i = 0; i <= 32; ++i)
    {
        const double t = i / 32.0, x = from.x + (aim.x - from.x) * t, y = from.y + (aim.y - from.y) * t;
        CHECK(std::abs(y - streamcourse::pathY(f, x)) + horse::halfWidth() <= corridor(f));
    }
}

PROPERTY(probeLegsFinishWhereTheyAim, 500)
{
    const auto f = streamcourse::field(g.next());
    const int leg = g.between(0, 5), side = g.chance(.5) ? 1 : -1;
    const probe::Point end = streamcourse::probeLegEnd(f, leg, side);
    const probe::Point aim = streamcourse::probeAim(f, leg, side, end.x);
    ht::note("leg %d side %d end (%.1f, %.1f) aim (%.1f, %.1f)", leg, side, end.x, end.y, aim.x, aim.y);
    CHECK(probe::distance(aim, end) < 150);
}

HORSETEST_MAIN()
