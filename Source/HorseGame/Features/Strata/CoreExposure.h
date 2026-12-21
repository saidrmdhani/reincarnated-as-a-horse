#pragma once
// A shared-coordinate inspection view of the planet's existing underground model.
// Depths are metres below the current surface; no independent rock, vein or fossil
// geometry is fabricated. A cut-face sample and a core use the same Column::at.
#include "Features/Planet/Region.h"
#include <cmath>
#include <vector>
#include <cstdint>
#include <algorithm>

namespace strata::core
{
struct Sample
{
    double depthMetres = 0;
    planet::Stratum material{};
    // Rock, ore and fossil values are visible on a deliberately exposed cut face.
    // Ore and fossils are concentrations only: neither identifies a specimen,
    // mineral species or an ancestor.
    bool exposed = false;
    bool operator==(const Sample&) const = default;
};

// Decorative signs are a speculative visualisation of sampled concentration,
// not individual fossils or identified minerals. Their size is bounded and
// stable at an outcrop across streaming/rebuild order. A covered or void
// surface can never show a sign.
struct SurfaceSigns
{
    double mineral = 0, fossil = 0;
    bool operator==(const SurfaceSigns&) const = default;
};
inline SurfaceSigns surfaceSigns(const Sample& sample, double surfaceExposure)
{
    if (!sample.exposed || sample.material.voidSpace || !std::isfinite(surfaceExposure) || surfaceExposure < .3)
        return {};
    const double exposure = std::clamp(surfaceExposure, 0.0, 1.0);
    const double ore = std::isfinite(sample.material.ore) ? std::max(0.0, sample.material.ore) : 0.0;
    const double fossils = std::isfinite(sample.material.fossils) ? std::max(0.0, sample.material.fossils) : 0.0;
    return {exposure * ore / (ore + .02), exposure * fossils / (fossils + .2)};
}

// Approximate marks lie on the flat bounding top of an outcrop. This is a
// presentation convention, not a claim that the mesh is a sampled rock face.
struct Mark
{
    int kind = 0; // 0 mineral concentration, 1 fossil density.
    double x = 0, y = 0, z = 0, length = 0, width = 0, height = 0, yaw = 0;
    bool operator==(const Mark&) const = default;
};
inline std::vector<Mark> outcropMarks(const Sample& sample, double exposure, double x, double y, double z,
                                      double height, double halfLength, double halfWidth, double yaw)
{
    std::vector<Mark> result;
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(height) ||
        !std::isfinite(halfLength) || !std::isfinite(halfWidth) || !std::isfinite(yaw) ||
        height <= 0 || halfLength <= 0 || halfWidth <= 0)
        return result;
    const SurfaceSigns signs = surfaceSigns(sample, exposure);
    const double top = z + height + 1;
    if (signs.mineral > .05)
        result.push_back({0, x, y, top, std::min(halfLength, 12.0 + 48.0 * signs.mineral),
                          3.0 + 4.0 * signs.mineral, 1, yaw});
    if (signs.fossil > .05)
    {
        constexpr double dx[] = {1, .5, -.5, -1, -.5, .5};
        constexpr double dy[] = {0, .8660254037844386, .8660254037844386, 0, -.8660254037844386, -.8660254037844386};
        const double radius = std::min(halfWidth * .4, 4.0 + 9.0 * signs.fossil);
        for (int i = 0; i < 6; ++i)
            result.push_back({1, x + radius * dx[i], y + radius * dy[i], top + 1, 3, 2, 1, double(i) * 60});
    }
    return result;
}

class Column
{
public:
    Column(const planet::World& world, planet::V direction) : Source(world, direction) {}

    Sample at(double depthMetres, bool cutFace) const
    {
        const planet::Stratum material = Source.at(depthMetres);
        return {depthMetres, material, cutFace && !material.voidSpace};
    }
private:
    planet::Column Source;
};

// Integer lattice coordinates are global to the cube face, not relative to a
// region. Adjacent regions therefore evaluate their shared edge identically,
// even when built in the opposite order. Inputs must describe a valid face,
// nonnegative extents, positive scale and a nonnegative finite depth grid.
struct Section
{
    bool valid = false;
    std::vector<Sample> samples; // horizontal coordinate major, then depth.
};

inline Section cutFace(const planet::World& world, int face, int x, int y,
                       int dx, int dy, int segments, int scale,
                       int depths, double spacingMetres)
{
    Section result;
    if (face < 0 || face >= 6 || scale <= 0 || segments < 0 || depths < 0 ||
        !std::isfinite(spacingMetres) || spacingMetres < 0 ||
        (dx == 0 && dy == 0))
        return result;
    result.valid = true;
    for (int i = 0; i <= segments; ++i)
    {
        // Promote before multiplication to avoid signed integer overflow.
        const double u = 2.0 * (double(x) + double(i) * dx) / scale - 1.0;
        const double v = 2.0 * (double(y) + double(i) * dy) / scale - 1.0;
        const Column column(world, planet::cube(face, u, v));
        for (int z = 0; z < depths; ++z)
            result.samples.push_back(column.at(z * spacingMetres, true));
    }
    return result;
}
} // namespace strata::core
