#pragma once
// Deterministic landmark placement for the streamed GlobeEntry route, in world centimetres.
#include "Features/GlobeEntry/GlobeEntryFord.h"
#include "Features/BiomeRecipes/BiomeRecipes.h"
#include "Features/MeadowVista/Vista.h"

namespace regionalnavigation
{
struct Point { double x = 0, y = 0, z = 0; };
struct Plan
{
    bool valid = false;
    Point mill, board, water;
    double boardYaw = 0;
};
inline constexpr double kMillRadius = 310;
inline constexpr double kBoardRadius = 35;

// Use a fixed search order, independent of tile residency, weather, decorative density and peer.
// Refuse rather than place a landmark on water, a path, a start, or uneven ground.
inline Plan plan(const globeentry::Region& region, const stream::Ground* ford)
{
    Plan p;
    if (!region.ok() || !region.ground || !ford)
        return p;
    const genfield::Field f = globeentry::fieldWithFord(region, std::shared_ptr<const stream::Ground>(ford, [](const stream::Ground*) {}));
    auto candidate = [&](double x, double y, double radius, Point& out) {
        if (!f.ground->allowsSolid(x, y, radius)) return false;
        for (const auto& s : region.starts)
            if (std::hypot(x - s.x, y - s.y) < radius + globeentry::kFlatRadius + 200) return false;
        double lo = 1e30, hi = -1e30;
        for (int i = 0; i < 9; ++i)
        {
            const double dx = i == 0 ? 0 : radius * std::cos((i - 1) * vista::kPi / 4);
            const double dy = i == 0 ? 0 : radius * std::sin((i - 1) * vista::kPi / 4);
            const auto s = genfield::sample(f, x + dx, y + dy);
            if (s.exclusion > 0.01 || s.nz < 0.9 || ford->water(x + dx, y + dy).wet) return false;
            lo = std::min(lo, s.height); hi = std::max(hi, s.height);
        }
        if (hi - lo > 100) return false;
        out = {x, y, genfield::surfaceHeight(f, x, y)};
        return true;
    };
    // Across from the crossing and well clear of the trail and start reservations.
    for (double x : {2400., 3200., 4000., 1600., -2400., -3200., -4000.})
    {
        if (x < region.routeFrom + 500 || x > region.routeTo - 500) continue;
        for (double y : {-1200., 1200., -1800., 1800., -2400., 2400.})
            if (candidate(x, y, kMillRadius, p.mill)) { p.valid = true; break; }
        if (p.valid) break;
    }
    if (!p.valid) return p;
    bool board = false;
    for (double x : {-1100., 1100., -1600., 1600.})
    {
        for (double y : {-650., 650., -900., 900.})
            if (std::hypot(x - p.mill.x, y - p.mill.y) > kMillRadius + 250 && candidate(x, y, kBoardRadius, p.board)) { board = true; break; }
        if (board) break;
    }
    if (!board) { p.valid = false; return p; }
    p.boardYaw = std::atan2(p.mill.y - p.board.y, p.mill.x - p.board.x) * 180 / vista::kPi;
    p.water = {ford->fordX(), ford->fordY(), ford->water(ford->fordX(), ford->fordY()).level};
    return p;
}
// Field-local reservations consumed by every tile planner. Sightlines from both approaches
// leave grass intact but clear trees and understory from the mill's silhouette.
inline std::vector<biome::Override> reservations(const Plan& p, const genfield::Layout& layout)
{
    if (!p.valid) return {};
    const double mx = p.mill.x - layout.originX, my = p.mill.y - layout.originY;
    const double bx = p.board.x - layout.originX, by = p.board.y - layout.originY;
    return {{"RegionalMill", mx, my, mx, my, kMillRadius + 100, true, true, true},
            {"RegionalBoard", bx, by, bx, by, kBoardRadius + 80, true, true, true},
            {"MillApproachWest", -1800 - layout.originX, -layout.originY, mx, my, 160, true, true, false},
            {"MillApproachEast", 1800 - layout.originX, -layout.originY, mx, my, 160, true, true, false}};
}
} // namespace regionalnavigation
