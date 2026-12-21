#pragma once

#include "Features/GlobeEntry/GlobeEntry.h"
#include "Features/StreamFord/StreamFord.h"

namespace globeentry
{
// The finite water layout surrounds the face edge. The streamed field keeps its original
// lattice, so both sides of x = 0 still meet at the same fine collision vertices.
inline stream::Built buildFord(const Region& region, bool closed, double flood, double shift = 0)
{
    genfield::Field local = fieldFor(region);
    auto& layout = local.layout;
    layout.patchesX = layout.patchesY = 4;
    layout.originX = layout.originY = -2 * layout.patchSize;

    const auto& points = region.ground->snapshot().world->grid.points;
    if (region.down < 0 || size_t(region.down) >= points.size())
    {
        stream::Built refused;
        refused.error = "the selected cell has no downstream outlet";
        return refused;
    }
    const planet::V downstream = points[size_t(region.down)] - points[size_t(region.cell)];
    // Follow the watershed's downstream component along the seam so the through trail
    // crosses at right angles and approaches from either face join the same banks.
    const double downY = downstream.dot(region.basis.south) < 0 ? -1.0 : 1.0;
    stream::Design design = stream::along(layout, 0, downY, region.fieldSeed);
    design.lift = 0; // Already elevated above the Entry floor.
    design.trailHalfWidth = ChartGround::kTrailHalfWidth;
    design.trailShoulder = 90; // Leave room for the two riding lanes and nearby rock footprints.
    design.flood = flood;
    design.fordDistance += shift;
    design.fordClosed = closed || design.fordDepth + flood > design.wadeLimit;
    return stream::build(local, design);
}

class FordGround final : public genfield::Ground
{
public:
    explicit FordGround(std::shared_ptr<const stream::Ground> ford) : Ford(std::move(ford)) {}

    double height(double x, double y) const override { return Ford->height(x, y); }
    genfield::Rgb colour(double x, double y, genfield::Rgb base) const override { return Ford->colour(x, y, base); }

    bool allowsSolid(double x, double y, double radius) const override
    {
        // The bent approach may pass outside the original layout path and the finite ford mesh.
        const double trailMargin = ChartGround::kTrailHalfWidth + ChartGround::kTrailFeather + radius;
        return (std::abs(x) + radius < Ford->layout().patchSize * 0.9 ||
                std::abs(y - approachY(x)) >= trailMargin) &&
               Ford->allowsSolid(x, y, radius);
    }

    void weights(double x, double y, genfield::Sample& out) const override
    {
        Ford->weights(x, y, out);
        // Blend its approach back to the original trail before either end of the finite layout.
        if (std::abs(x) > Ford->layout().patchSize * 0.9)
            out.path = ChartGround::trail(y - approachY(x));
    }

private:
    double approachY(double x) const
    {
        const double patch = Ford->layout().patchSize;
        const double fade = genfield::detail::smoothstep(patch * 0.9, patch * 1.78, std::abs(x));
        return Ford->fordY() * (1 - fade);
    }

    std::shared_ptr<const stream::Ground> Ford;
};

inline genfield::Field fieldWithFord(const Region& region, const std::shared_ptr<const stream::Ground>& ford)
{
    genfield::Field field = fieldFor(region);
    if (ford)
        field.ground = std::make_shared<FordGround>(ford);
    return field;
}
} // namespace globeentry
