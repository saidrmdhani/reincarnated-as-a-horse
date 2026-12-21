#pragma once
// PineCorridor: the rideable pine corridor of #29, assembled from the shared plant library. Plain
// C++20 with no Unreal types; Tools/PineCorridor/tests.cpp runs it offline.
//
// It owns habitat tuning and route clearances only. Every plant comes from its originating module
// through BiomeRecipes: grass tufts and wildflowers (M06-M07) from MeadowCover, firs, broadleaves,
// shrubs and reeds (M01-M05, M08-M09) from WoodlandCover. A fix to a plant there reaches the
// meadow, this corridor and the valley alike.
//
// The ride, along field U:
//   gate   A pair of old firs flanks the path at `gateU`, the first thing a rider sees.
//   group  Dense firs: the first canopy group.
//   gap    A forest gap across the field at `gapU`. The biome blends from firs to mixed woods
//          inside it, so the two canopy groups read as different stands, not one wood.
//   ford   StreamFord's channel and ford. Its clearances keep the ford, its landings, the trails
//          and the raised route free of anything solid. The channel's clearance keeps solids out
//          but lets understory stand, so reeds line the water's wet margin; the stream's own
//          exclusion still keeps them out of the water. WoodlandCover's habitat rule also puts
//          reeds on the field's own damp ground away from the stream; this module does not
//          change the ground's wetness.
//   group  Mixed broadleaves and firs beyond: the second canopy group.
//
// Units are centimetres, field-local U/V unless noted. Every answer is a pure function of the
// field, the stream design and this design, so patches agree in any order and on every peer.
#include "Features/BiomeRecipes/BiomeRecipes.h"
#include "Features/StreamFord/StreamFord.h"
#include <optional>
#include <string>
#include <vector>

// Placement thresholds must round the same on every peer: no FMA contraction (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace corridor
{

inline constexpr uint32_t kVersion = 1;

struct Design
{
    double gateU = 350;        // Field-local U of the old-fir pair, one either side of the path.
    double gapU = 1250;        // Centre of the forest gap, field-local U.
    double gapHalfWidth = 200; // Half width of the gap, cm. The blend spans exactly the gap.
    // Reeds grow on ground at least this wet. The stream's margin reaches it from about 60 cm (where
    // its exclusion ends) to about 1 m from the water. Lower values also fill the field's own damp
    // hollows with reeds far from any water, so the stock threshold stays.
    double reedWetness = 0.8;
    double understoryCell = 60; // cm. Denser understory than the stock biomes, so the narrow margin fills.
};

inline std::string validate(const genfield::Layout& l, const Design& d)
{
    const double width = l.patchesX * l.patchSize;
    if (!std::isfinite(d.gateU) || d.gateU < 0 || d.gateU > width)
        return "gateU must lie on the field (0 to its width)";
    if (!std::isfinite(d.gapHalfWidth) || d.gapHalfWidth < 50 || d.gapHalfWidth > 600)
        return "gapHalfWidth must be 50-600 cm";
    if (!std::isfinite(d.gapU) || d.gapU - d.gapHalfWidth <= d.gateU || d.gapU + d.gapHalfWidth >= width)
        return "the gap must lie on the field, past the gate";
    if (!std::isfinite(d.reedWetness) || d.reedWetness < 0.3 || d.reedWetness > 1)
        return "reedWetness must be 0.3-1";
    if (!std::isfinite(d.understoryCell) || d.understoryCell < 30 || d.understoryCell > 400)
        return "understoryCell must be 30-400 cm";
    return {};
}

// The first canopy group: firs, deadwood and shrubs under them, the old-fir gate.
inline biome::Preset firs(const Design& d = {})
{
    biome::Preset p = biome::pineForest();
    p.name = "CorridorFirs";
    p.trees = 1, p.treeSpacing = 190, p.clearings = 0.05, p.groves = 0, p.broadleaf = 0.1;
    p.grass = 0.8, p.flowers = 0.7, p.flowerDrift = 0.2, p.shadeTolerance = 0.3;
    p.understory = 1, p.deadwood = 0.7;
    p.understoryCell = d.understoryCell, p.reedWetness = d.reedWetness;
    p.landmarks = {{d.gateU, -1}, {d.gateU, 1}};
    return p;
}

// The second canopy group: broadleaves among firs, more light and flowers on the floor.
inline biome::Preset mixed(const Design& d = {})
{
    biome::Preset p = biome::pineForest();
    p.name = "CorridorMixed";
    p.trees = 0.85, p.treeSpacing = 260, p.clearings = 0.1, p.groves = 0, p.broadleaf = 1;
    p.grass = 1, p.flowers = 1, p.flowerDrift = 0.3, p.shadeTolerance = 0.45;
    p.understory = 0.9, p.deadwood = 0.6;
    p.understoryCell = d.understoryCell, p.reedWetness = d.reedWetness;
    return p;
}

// StreamFord's clearances with the channel opened to understory, plus the forest gap.
inline std::vector<biome::Override> overrides(const stream::Ground& g, const Design& d = {})
{
    std::vector<biome::Override> out = stream::overrides(g);
    for (biome::Override& o : out)
        if (o.name == "StreamChannel")
            o.understory = false; // Reeds may stand at the margin; solids still keep out.
    const genfield::Layout& l = g.layout();
    const double depth = l.patchesY * l.patchSize;
    out.push_back({"ForestGap", d.gapU, -200, d.gapU, depth + 200, d.gapHalfWidth, true, true, false});
    return out;
}

inline biome::Recipe recipe(const stream::Ground& g, const Design& d = {})
{
    return biome::transect(firs(d), mixed(d), d.gapU - d.gapHalfWidth, d.gapU + d.gapHalfWidth, overrides(g, d));
}

// Add the caller's regional reservations (bank pieces, crossings or landmark sightlines) to the
// same recipe used by every tile. Coordinates are field-local, like the stream overrides.
inline biome::Recipe regionalRecipe(const genfield::Field& field, const stream::Ground& g, const std::vector<biome::Override>& reservations,
                                   const Design& d = {})
{
    biome::Recipe r = recipe(g, d);
    const double du = g.layout().originX - field.layout.originX;
    const double dv = g.layout().originY - field.layout.originY;
    r.blendFrom += du, r.blendTo += du;
    for (woods::Landmark& m : r.from.landmarks)
        m.u += du;
    if (r.to)
        for (woods::Landmark& m : r.to->landmarks)
            m.u += du;
    for (biome::Override& o : r.overrides)
        o.u0 += du, o.u1 += du, o.v0 += dv, o.v1 += dv;
    r.overrides.insert(r.overrides.end(), reservations.begin(), reservations.end());
    return r;
}

// Plan one resident tile on the actual composed field. The caller supplies the same field and
// complete recipe for each request; neither tile load order nor ground-cover visibility enters
// placement. The returned batches and bodies belong only to this tile and can be retired with it.
// This does not carve a new stream: the supplied field must already include the regional ground.
inline biome::PatchPlan planTile(const genfield::Field& field, const biome::Recipe& r, genfield::PatchId tile)
{
    return biome::plan(field, r, tile);
}

struct Corridor
{
    std::string error;
    stream::Built stream; // The field with the stream carved into its ground.
    biome::Recipe recipe;
    Design design;
    bool ok() const { return error.empty(); }
};

// Carves the stream (the authored design unless one is given) and builds the corridor's recipe.
inline Corridor build(const genfield::Field& f, const Design& d = {}, std::optional<stream::Design> s = std::nullopt)
{
    Corridor out;
    out.design = d;
    if (std::string e = validate(f.layout, d); !e.empty())
        return out.error = e, out;
    out.stream = stream::build(f, s ? *s : stream::authored(f));
    if (!out.stream.ok())
        return out.error = "stream: " + out.stream.error, out;
    out.recipe = recipe(*out.stream.ground, d);
    if (std::string e = biome::validate(out.recipe); !e.empty())
        return out.error = e, out;
    return out;
}

// Every patch of the field, planned on the carved ground.
inline std::vector<biome::PatchPlan> plan(const Corridor& c)
{
    const genfield::Layout& l = c.stream.field.layout;
    return biome::planArea(c.stream.field, c.recipe, {0, 0}, {l.patchesX - 1, l.patchesY - 1});
}

} // namespace corridor

GENFIELD_EXACT_END
