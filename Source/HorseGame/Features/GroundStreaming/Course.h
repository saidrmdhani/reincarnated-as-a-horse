#pragma once
// The streaming course: the field, settings and test edit that the Unreal adapter, its probe and
// Tools/GroundStreaming all use, so the offline simulation rides the same ground as the game.
//
// Course  A strip of 10 × 3 tiles along the arena's south side: world X -5000..5000 and
//         Y -5000..-2000. It stays clear of the starts (X -1800, Y ±1575), the rail at the origin
//         and the generation-field fixture (Y 100..1100). A pale path runs along it at about
//         Y -3500, a low hill stands beside the path at (2500, -2650) and a keep-out circle at
//         (-2000, -4300). Its outer 1.5 m fades to the arena floor, and outside it the floor is
//         the ground, so the streamer only streams inside the strip.
#include "Features/GroundStreaming/GroundStreaming.h"
#include "Foundation/HorseGaits.h"
#include "Foundation/ProbeRules.h"

// Placement thresholds must round the same on every peer: no FMA contraction (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace streamcourse
{

inline constexpr double kGallop = horse::speed(horse::Gait::Gallop); // cm/s
inline constexpr double kStartX = -1800;

inline genfield::Field field(uint64_t seed = 73)
{
    genfield::Field f;
    f.seed = seed;
    genfield::Layout& l = f.layout;
    l.originX = -5000, l.originY = -5000;
    l.patchesX = 10, l.patchesY = 3;
    l.pathY = 1500, l.pathBend = 120;
    l.hillX = 7500, l.hillY = 2350, l.hillRadius = 420, l.hillHeight = 105;
    // Leave room for the full horse to turn from the track into the arena approach.
    l.keepOutX = kStartX - l.originX, l.keepOutY = 1900, l.keepOutRadius = 200;
    return f;
}

// server: collision for every rider and no meshes. A client also builds meshes, at its own detail.
// The server looks a second further ahead than any client (same radius), so its required set
// always contains a client's for the same riders, and it builds collision only, so it leads: a
// client never has ground where the server still has a blocker, which would correct the horse.
inline constexpr double kServerExtraLookahead = 1.0;

inline streaming::Config config(bool server, int detailBias = 0)
{
    streaming::Config c;
    c.visuals = !server;
    if (server)
        c.lookahead += kServerExtraLookahead;
    c.detailBias = detailBias;
    c.bounded = true;
    c.bounds = {0, 0, 10, 3};
    return c;
}

// World Y of the path's centre at world X.
inline double pathY(const genfield::Field& f, double x)
{
    return f.layout.originY + genfield::detail::pathCentre(f.layout, x - f.layout.originX);
}

// GroundStreamingProbe's route. Each rider rides a lane beside the path: out to its own end, back to
// the middle to meet the other rider, on to the far end and home to the start, then up to the arena.
inline constexpr double kProbeEndX = 4200, kProbeMiddleX = 200, kProbeHomeY = -1500, kProbeLane = 70, kProbeAhead = 250;
inline constexpr int kProbeLegs = 6;

// Where a rider on `leg` (side +1 rides east first, -1 west) steers from world X `atX`. Legs 1-4
// follow the path's bends with a short lookahead instead of cutting straight between turnarounds,
// which rode the horses over boulders beside the trail in #80.
inline probe::Point probeAim(const genfield::Field& f, int leg, int side, double atX)
{
    const double lane = -side * kProbeLane;
    auto onPath = [&](double x) { return probe::Point{x, pathY(f, x) + lane}; };
    auto follow = [&](double goalX) { return probe::alongCurve([&](double x) { return pathY(f, x); }, atX, goalX, kProbeAhead, lane); };
    switch (leg)
    {
    case 0: return onPath(kStartX);
    case 1: return follow(side * kProbeEndX);
    case 2: return follow(side * kProbeMiddleX);
    case 3: return follow(-side * kProbeEndX);
    case 4: return follow(kStartX);
    default: return {kStartX, kProbeHomeY + side * 120};
    }
}

// The leg's own end, where it counts as done (within 150 cm).
inline probe::Point probeLegEnd(const genfield::Field& f, int leg, int side)
{
    const double lane = -side * kProbeLane;
    const double x[] = {kStartX, side * kProbeEndX, side * kProbeMiddleX, -side * kProbeEndX, kStartX};
    if (leg < 5)
        return {x[leg], pathY(f, x[leg]) + lane};
    return {kStartX, kProbeHomeY + side * 120};
}

// The boulder the test edit removes: in the tile where riders first ride onto the course, the one
// nearest their line of travel. Id 0 if the tile has none.
struct TestEdit
{
    streaming::TileKey tile{3, 2};
    uint64_t id = 0;
};

inline TestEdit testEdit(const genfield::Field& f)
{
    TestEdit e;
    double best = 1e300;
    for (const streaming::Boulder& b : streaming::boulders(f, e.tile))
        if (const double d = std::abs(b.x - kStartX); d < best)
            best = d, e.id = b.id;
    return e;
}

} // namespace streamcourse

GENFIELD_EXACT_END
