#pragma once
// A read-only view of the planet's underground volume. Directions use the same cube-face
// coordinates as PlanetGround; depths and clearance are metres below the local surface. The
// planet model supplies a karst void and discharge, not a surface entrance, spring, sound, or
// traversable route. Callers must not treat these samples as evidence of any of those things.
#include "Features/Planet/Region.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace connectedcaves
{
inline constexpr double CentreDepth = 120.0;
inline constexpr double StreamThickness = 6.0;

struct Sample
{
    bool valid = false;
    bool hasPassage = false;
    bool inVoid = false;
    bool saturated = false;
    double ceilingDepth = 0; // Depth increases downwards.
    double floorDepth = 0;
    double depth = 0;
    double discharge = 0;    // Simulation units; zero outside the actual stream.
    bool operator==(const Sample&) const = default;
};

// Uses the same Column and its strict boundary as planet::sample, including at the waterline.
// This is a measurement of an existing model, not a claim of an opening or reachable cave.
inline Sample sample(const planet::World& world, planet::V direction, double depth)
{
    Sample out;
    const double length = direction.length();
    if (!std::isfinite(depth) || depth < 0 || !std::isfinite(length) || length <= 0)
        return out;
    planet::Column column(world, direction * (1.0 / length));
    const planet::Stratum layer = column.at(depth);
    out.valid = true;
    out.hasPassage = column.tunnel > 0;
    out.inVoid = layer.voidSpace;
    out.saturated = layer.saturated;
    out.depth = depth;
    if (out.hasPassage)
    {
        out.ceilingDepth = CentreDepth - column.tunnel;
        out.floorDepth = CentreDepth + column.tunnel;
    }
    out.discharge = layer.discharge;
    return out;
}

// Whether the local section has enough headroom and wading depth for a proposed rider. This is
// not a connectivity or reachability test, and makes no promise about terrain or collision.
inline bool sectionClear(const Sample& s, double heightMetres, double wadeMetres)
{
    if (!s.valid || !s.hasPassage || !std::isfinite(heightMetres) || !std::isfinite(wadeMetres) ||
        heightMetres <= 0 || wadeMetres < 0)
        return false;
    // Probe the stream separately: discharge is only defined within its wet stratum. Callers
    // must sample at CentreDepth to assess the water in this section.
    if (s.depth != CentreDepth)
        return false;
    const double wet = s.discharge > 0 ? std::min(StreamThickness, s.floorDepth - CentreDepth) : 0;
    return s.floorDepth - s.ceilingDepth >= heightMetres && wet <= wadeMetres;
}

// Inclusive edges let neighbouring regions independently request the same points in any order.
// n counts intervals; scale is the number of intervals across the whole cube face.
inline std::vector<Sample> section(const planet::World& world, int face, int x, int y, int n, int scale, double depth)
{
    if (face < 0 || face >= 6 || n < 0 || scale <= 0 || x < 0 || y < 0 || x > scale || y > scale ||
        n > scale - x || n > scale - y || !std::isfinite(depth) || depth < 0)
        return {};
    std::vector<Sample> out;
    for (int j = y; j <= y + n; ++j)
        for (int i = x; i <= x + n; ++i)
            out.push_back(connectedcaves::sample(world, planet::cube(face, 2.0 * i / scale - 1, 2.0 * j / scale - 1), depth));
    return out;
}
} // namespace connectedcaves
