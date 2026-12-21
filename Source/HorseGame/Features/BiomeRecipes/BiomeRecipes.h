#pragma once
// BiomeRecipes: one placement request for a whole biome on the generation field. Plain C++20 with
// no Unreal types, so Tools/BiomeRecipes/tests.cpp runs it offline and every peer plans the same
// solids.
//
// A caller asks for one patch with a Recipe: a biome Preset, optionally a second preset blended in
// along one transect of field U, and authored Overrides that keep a path or vista open. The answer
// is named instance batches, solid footprints with their collision bodies, and per-layer counts
// with the reason each rejected piece was dropped.
//
// The module composes the existing planners through their public interfaces: meadow::plan for
// grass and flowers, rocks::plan for stones and woods::plan for trees, understory and deadwood. It
// translates a preset into their presets, then resolves what they cannot see of each other:
//
//   1. Authored overrides remove what they cover.
//   2. Large solids (trees, boulders and ledges, then deadwood) resolve overlaps. A solid survives
//      unless an overlapping solid outranks it; rank is tree, rock, deadwood, then the lower id.
//      The decision reads the raw neighbours, never the survivors, so build order cannot change it.
//   3. Understory and ground cover under a surviving solid are removed, and grass and flowers
//      thin under tree crowns by the preset's shade tolerance.
//
// Solids from neighbouring patches are planned within a margin around the requested patch, so a
// boulder or trunk standing just across the join clears the grass on this side, and two patches
// requested in either order agree with one large request.
//
// Units are centimetres and field-local U/V (from Layout::originX/originY), as in the field.
// Every random choice draws from the piece's stable id with its own salt. A flower-density edit
// can therefore never move a tree, a stone or any collision.
#include "Features/GenerationField/Field.h"
#include "Features/MeadowCover/MeadowCover.h"
#include "Features/RockCover/RockCover.h"
#include "Features/WoodlandCover/WoodlandCover.h"
#include <array>
#include <cstdio>
#include <map>
#include <optional>
#include <tuple>

// Placement thresholds must round the same on every peer: no FMA contraction (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace biome
{

// Changing a rule below changes every biome. Bump with it.
inline constexpr uint32_t kVersion = 2;

enum Layer : uint8_t
{
    Trees,      // Firs and broadleaves. Solid when the trunk is thick enough.
    Rocks,      // Boulders and ledges. Always solid.
    Deadwood,   // Stumps and fallen logs. Always solid.
    Understory, // Shrubs, reeds and saplings. Never solid.
    Stones,     // Pebbles, cobbles and worn slabs. Never solid.
    Grass,
    Flowers,
    LayerCount
};

inline const char* layerName(Layer l)
{
    static const char* names[LayerCount] = {"Trees", "Rocks", "Deadwood", "Understory", "Stones", "Grass", "Flowers"};
    return names[l];
}

enum Reason : uint8_t
{
    Disabled,  // The preset turns the layer off.
    Blend,     // The other preset owns this spot on the transect.
    Thinned,   // A keep fraction: broadleaf, understory or deadwood.
    Soil,      // Thin soil.
    Overridden, // Inside an authored override.
    Overlap,   // A solid outranked by an overlapping solid.
    Covered,   // A non-solid piece under a surviving solid.
    Shade,     // Grass or flowers under a crown.
    ReasonCount
};

inline const char* reasonName(Reason r)
{
    static const char* names[ReasonCount] = {"disabled", "blend", "thinned", "soil", "override", "overlap", "covered", "shade"};
    return names[r];
}

// The data a designer edits. Every number is checked by validate(), which names the field, its
// unit and its range. A preset never names a mesh: the adapter picks meshes per batch.
struct Preset
{
    std::string name = "AlpineMeadow";
    bool layers[LayerCount] = {true, true, true, true, true, true, true}; // Turn a whole layer off.

    // Ground cover.
    bool dryGrass = false;      // Selects the dry colouring and blade mix.
    double grassSpacing = 24;   // cm, 10–200. Candidate cell for grass.
    double grass = 1;           // ×, 0–2. Multiplies the meadow's base grass density (0.9).
    double flowers = 1;         // ×, 0–2. Multiplies the base flower density (0.5).
    double flowerDrift = 0.32;  // share, 0–1. Of the meadow inside a flower drift.
    double dryPatches = 0.2;    // share, 0–1. Of lush grass sun-cured to the dry colouring, in patches.
    double soilAffinity = 0.3;  // 0–1. How strongly thin soil thins grass and flowers.
    double shadeTolerance = 0.5; // 0–1. Share of grass and flowers kept in full crown shade.

    // Stones.
    double rockSpacing = 300;   // cm, 100–2000. Cell for rock cluster anchors.
    double rocks = 1;           // ×, 0–2. Multiplies the base cluster chance (0.5).
    double boulderShare = 0.3;  // share, 0–1, of level anchors that hold a boulder.
    double slabShare = 0.3;     // share, 0–1, that hold a slab. boulderShare + slabShare <= 1.
    int minGravel = 3, maxGravel = 8; // pieces per cluster, 0–64.
    double outcropSize = 1100;  // cm, 0 or 300–5000. Wavelength of rocky outcrops; 0 scatters stones evenly.
    double outcropCover = 0.25; // share, 0.05–0.95, of the ground inside an outcrop.

    // Trees, understory and deadwood.
    double trees = 0.1;         // chance, 0–1, that a suitable tree candidate grows.
    double treeSpacing = 400;   // cm, 150–600. No two trunks closer.
    double clearings = 0.35;    // share, 0–0.9, of ground left open by low-frequency clearings.
    double groves = 0.85;       // 0–1. How strongly trees gather into stands with young firs at the rim; 0 spreads them evenly.
    double broadleaf = 0.4;     // keep fraction, 0–1, of broadleaves. Firs are always kept.
    double treeSoil = 0;        // 0–1. How strongly thin soil thins trees.
    double understory = 0.6;    // keep fraction, 0–1.
    double deadwood = 0.4;      // keep fraction, 0–1.
    double understoryCell = 110; // cm, 30–400. Candidate cell for shrubs, reeds and saplings.
    double reedWetness = 0.8;   // wetness, 0–1. Reeds grow only on wetter ground.
    // Old firs placed by name rather than scattered: field-local U on one side of the field's path
    // (see woods::Landmark). Empty in the stock presets; a route preset uses it to mark a gateway.
    std::vector<woods::Landmark> landmarks;
    woods::Tint tint = woods::Tint::Summer; // Visual only.
};

// High, open and flowery: lush grass and drifts of flowers, scattered stones, a few firs.
inline Preset alpineMeadow() { return {}; }

// Dense firs, little grass in their shade, deadwood and shrubs, few stones.
inline Preset pineForest()
{
    Preset p;
    p.name = "PineForest";
    p.grass = 0.7, p.flowers = 0.3, p.flowerDrift = 0.15, p.shadeTolerance = 0.2;
    p.rocks = 0.5, p.boulderShare = 0.35, p.slabShare = 0.15, p.minGravel = 2, p.maxGravel = 6;
    p.trees = 0.9, p.treeSpacing = 220, p.clearings = 0.1, p.groves = 0.3, p.broadleaf = 0.15;
    p.understory = 1, p.deadwood = 1;
    return p;
}

// Dry, pale and stony: thin seed grass, few flowers, broken rock, a lone tree here and there.
inline Preset dryGrassland()
{
    Preset p;
    p.name = "DryGrassland";
    p.dryGrass = true, p.grassSpacing = 34, p.grass = 0.85, p.flowers = 0.4, p.flowerDrift = 0.12;
    p.soilAffinity = 0.7, p.shadeTolerance = 0.7;
    p.rockSpacing = 260, p.rocks = 1.5, p.boulderShare = 0.25, p.slabShare = 0.4, p.minGravel = 6, p.maxGravel = 14;
    p.trees = 0.08, p.treeSpacing = 550, p.clearings = 0.5, p.broadleaf = 0.7, p.treeSoil = 0.6;
    p.understory = 0.35, p.deadwood = 0.5;
    return p;
}

inline std::optional<Preset> presetByName(std::string_view name)
{
    for (Preset p : {alpineMeadow(), pineForest(), dryGrassland()})
        if (p.name == name)
            return p;
    return std::nullopt;
}

// A corridor between two field-local points, or a circle when they coincide. What it clears is
// chosen per class; ground cover stays by default so a vista reads as a meadow, not a scar.
struct Override
{
    std::string name;
    double u0 = 0, v0 = 0, u1 = 0, v1 = 0;
    double halfWidth = 100; // cm, > 0.
    bool solids = true, understory = true, groundCover = false;
};

// The fixture's authored sightline: from the path, past the keep-out's far side, to the far corner
// of the field, so a rider at the path's entry sees across to the hill in any preset.
inline Override vista() { return {"Sightline", 300, 560, 1350, 920, 140, true, true, false}; }

struct Recipe
{
    Preset from = alpineMeadow();
    std::optional<Preset> to;           // Blended in along field U.
    double blendFrom = 0, blendTo = 0;  // Field-local U, cm. `to` owns nothing before blendFrom and everything after blendTo.
    std::vector<Override> overrides;
};

inline Recipe single(Preset p, std::vector<Override> overrides = {}) { return {std::move(p), std::nullopt, 0, 0, std::move(overrides)}; }

inline Recipe transect(Preset a, Preset b, double from, double to, std::vector<Override> overrides = {})
{
    return {std::move(a), std::move(b), from, to, std::move(overrides)};
}

// Where a solid stands on the ground: a circle or an oriented box, in world X/Y.
struct Footprint
{
    bool box = false;
    double x = 0, y = 0;
    double radius = 0;              // Circle.
    double halfLength = 0, halfWidth = 0, yaw = 0; // Box, length along yaw (degrees about +Z).
    bool operator==(const Footprint&) const = default;
};

// The collision body an adapter builds: world centre, yaw and half extents. A sphere uses ex as
// its radius; a capsule uses ex as radius and ez as half height.
struct Body
{
    enum Kind : uint8_t { Sphere, Box, Capsule } kind = Sphere;
    double x = 0, y = 0, z = 0, yaw = 0;
    double ex = 0, ey = 0, ez = 0;
    bool operator==(const Body&) const = default;
};

struct Solid
{
    uint64_t id = 0;
    Layer layer = Trees;
    Footprint footprint;
    Body body;
    genfield::PatchId owner;
    bool operator==(const Solid&) const = default;
};

enum class Source : uint8_t { Meadow, Rocks, Woods };

struct Placed
{
    uint64_t id = 0;
    double x = 0, y = 0, z = 0, yaw = 0; // Base, on the built surface.
    double scale[3] = {1, 1, 1};
    bool operator==(const Placed&) const = default;
};

// Instances that share one mesh. kind is the source planner's enum value (meadow::Clump,
// rocks::Shape or woods::Kind); variant is the visual variation: dry grass, the stone's
// mineral | worn << 2 | mossy << 3, or the woods tint.
struct Batch
{
    std::string name; // "Grass.FineGrass.Lush", "Stones.Cobble.Granite.Worn", "Trees.MatureFir.Summer".
    Layer layer = Grass;
    Source source = Source::Meadow;
    uint8_t kind = 0, variant = 0;
    std::vector<Placed> items;
    bool operator==(const Batch&) const = default;
};

struct LayerStats
{
    size_t planned = 0, kept = 0;
    size_t rejected[ReasonCount] = {};
    bool operator==(const LayerStats&) const = default;
};

struct PatchPlan
{
    std::string error;
    genfield::PatchId patch;
    std::vector<Batch> batches; // Sorted by source, kind and variant.
    std::vector<Solid> solids;  // Owned by this patch, in rank order.
    LayerStats layers[LayerCount];
    double canopy = 0; // Share of the patch under a surviving crown.
    bool ok() const { return error.empty(); }
    size_t count(Layer l) const { return layers[l].kept; }
    const Batch* find(std::string_view name) const
    {
        for (const Batch& b : batches)
            if (b.name == name)
                return &b;
        return nullptr;
    }
};

// ---------------------------------------------------------------------------------------------

inline std::string validate(const Preset& p)
{
    auto range = [](double v, double lo, double hi) { return std::isfinite(v) && v >= lo && v <= hi; };
    auto bad = [&](const char* field, double v, const char* rule) {
        char got[32];
        std::snprintf(got, sizeof got, "%g", v);
        return p.name + ": " + field + " must be " + rule + ", got " + got;
    };
    if (p.name.empty())
        return "preset needs a name";
    if (!range(p.grassSpacing, 10, 200)) return bad("grassSpacing", p.grassSpacing, "10–200 cm");
    if (!range(p.grass, 0, 2)) return bad("grass", p.grass, "a multiplier of 0–2");
    if (!range(p.flowers, 0, 2)) return bad("flowers", p.flowers, "a multiplier of 0–2");
    if (!range(p.flowerDrift, 0, 1)) return bad("flowerDrift", p.flowerDrift, "a share of 0–1");
    if (!range(p.dryPatches, 0, 1)) return bad("dryPatches", p.dryPatches, "a share of 0–1");
    if (!range(p.soilAffinity, 0, 1)) return bad("soilAffinity", p.soilAffinity, "0–1");
    if (!range(p.shadeTolerance, 0, 1)) return bad("shadeTolerance", p.shadeTolerance, "0–1");
    if (!range(p.rockSpacing, 100, 2000)) return bad("rockSpacing", p.rockSpacing, "100–2000 cm");
    if (!range(p.rocks, 0, 2)) return bad("rocks", p.rocks, "a multiplier of 0–2");
    if (!range(p.boulderShare, 0, 1)) return bad("boulderShare", p.boulderShare, "a share of 0–1");
    if (!range(p.slabShare, 0, 1 - p.boulderShare)) return bad("slabShare", p.slabShare, "0–1 and at most 1 - boulderShare");
    if (!(p.outcropSize == 0 || range(p.outcropSize, 300, 5000))) return bad("outcropSize", p.outcropSize, "0 or 300–5000 cm");
    if (!range(p.outcropCover, 0.05, 0.95)) return bad("outcropCover", p.outcropCover, "a share of 0.05–0.95");
    if (p.minGravel < 0 || p.maxGravel < p.minGravel || p.maxGravel > 64)
        return bad("maxGravel", p.maxGravel, "at least minGravel (>= 0) and at most 64");
    if (!range(p.trees, 0, 1)) return bad("trees", p.trees, "a chance of 0–1");
    if (!range(p.treeSpacing, 150, 600)) return bad("treeSpacing", p.treeSpacing, "150–600 cm");
    if (!range(p.clearings, 0, 0.9)) return bad("clearings", p.clearings, "a share of 0–0.9");
    if (!range(p.groves, 0, 1)) return bad("groves", p.groves, "0–1");
    if (!range(p.broadleaf, 0, 1)) return bad("broadleaf", p.broadleaf, "a keep fraction of 0–1");
    if (!range(p.treeSoil, 0, 1)) return bad("treeSoil", p.treeSoil, "0–1");
    if (!range(p.understory, 0, 1)) return bad("understory", p.understory, "a keep fraction of 0–1");
    if (!range(p.deadwood, 0, 1)) return bad("deadwood", p.deadwood, "a keep fraction of 0–1");
    if (!range(p.understoryCell, 30, 400)) return bad("understoryCell", p.understoryCell, "30–400 cm");
    if (!range(p.reedWetness, 0, 1)) return bad("reedWetness", p.reedWetness, "a wetness of 0–1");
    for (const woods::Landmark& m : p.landmarks)
        if (!std::isfinite(m.u) || (m.side != -1 && m.side != 1))
            return bad("landmarks", m.u, "a finite field-local U with side -1 or +1");
    if (uint8_t(p.tint) > uint8_t(woods::Tint::Snow)) return p.name + ": unknown tint";
    return {};
}

inline std::string validate(const Recipe& r)
{
    if (std::string e = validate(r.from); !e.empty())
        return e;
    if (r.to)
    {
        if (std::string e = validate(*r.to); !e.empty())
            return e;
        if (!std::isfinite(r.blendFrom) || !std::isfinite(r.blendTo) || !(r.blendTo > r.blendFrom))
            return "transect needs finite blendFrom < blendTo in field-local cm";
    }
    for (const Override& o : r.overrides)
        if (!std::isfinite(o.u0) || !std::isfinite(o.v0) || !std::isfinite(o.u1) || !std::isfinite(o.v1) || !(o.halfWidth > 0) ||
            !std::isfinite(o.halfWidth))
            return "override '" + o.name + "' needs finite ends and a positive halfWidth";
    return {};
}

// What each planner is asked for. Public so tools and adapters can show the translation.
inline meadow::Preset meadowPreset(const Preset& p)
{
    meadow::Preset m = p.dryGrass ? meadow::dry() : meadow::lush();
    m.grassSpacing = p.grassSpacing;
    m.grassDensity = std::min(1.0, 0.9 * p.grass);
    m.flowerDensity = std::min(1.0, 0.5 * p.flowers);
    m.driftCover = p.flowerDrift;
    m.dryPatches = p.dryPatches;
    m.flowers = p.layers[Flowers] && p.flowers > 0;
    return m;
}

inline rocks::Preset rockPreset(const Preset& p)
{
    rocks::Preset r = rocks::bank();
    r.anchorSpacing = p.rockSpacing;
    r.clusterRadius = std::min(r.clusterRadius, 2 * p.rockSpacing);
    r.clusterChance = std::min(1.0, 0.5 * p.rocks);
    r.boulderShare = p.boulderShare, r.slabShare = p.slabShare;
    r.minGravel = p.minGravel, r.maxGravel = p.maxGravel;
    r.outcropSize = p.outcropSize, r.outcropCover = p.outcropCover;
    return r;
}

inline woods::Preset woodsPreset(const Preset& p)
{
    woods::Preset w;
    w.name = "Biome";
    w.openDensity = w.groveDensity = p.trees;
    w.minSpacing = p.treeSpacing;
    w.clearings = p.clearings;
    w.groveSize = 1600, w.groveCover = 0.35, w.groveStrength = p.groves;
    w.understoryCell = p.understoryCell;
    w.reedWetness = p.reedWetness;
    // The woodland fixture's own landmarks, gaps and protected spots stay in its slice; a preset
    // names its own landmarks, and overrides do the clearing.
    w.landmarks = p.landmarks, w.gaps.clear(), w.protect.clear();
    w.tint = p.tint;
    return w;
}

namespace detail
{
inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kCoverClearance = 15; // Non-solid pieces keep this far outside a solid's footprint.
inline constexpr double kSolidGap = 30;       // Solids from different planners keep this apart.
inline constexpr double kMaxReach = 260;      // Bounds every footprint's centre-to-edge distance.
inline constexpr double kMaxCrown = 340;      // Bounds every crown radius.
inline constexpr double kHoofLine = 120;      // Tall grass turns short this close to an authored route's centre line.

inline double chance(uint64_t id, uint64_t salt) { return genfield::unit(genfield::mix(id ^ salt)); }

// Length of (x, y). sqrt is correctly rounded everywhere, unlike hypot, so peers built by
// different compilers agree on every threshold below.
inline double length(double x, double y) { return std::sqrt(x * x + y * y); }

inline double reach(const Footprint& f) { return f.box ? length(f.halfLength, f.halfWidth) : f.radius; }

// Distance from a point to a footprint's edge; 0 inside.
inline double distance(const Footprint& f, double x, double y)
{
    if (!f.box)
        return std::max(0.0, length(x - f.x, y - f.y) - f.radius);
    const double a = f.yaw * kPi / 180, c = genfield::dm::cos(a), s = genfield::dm::sin(a);
    const double u = (x - f.x) * c + (y - f.y) * s, v = -(x - f.x) * s + (y - f.y) * c;
    return length(std::max(0.0, std::abs(u) - f.halfLength), std::max(0.0, std::abs(v) - f.halfWidth));
}

// Whether two footprints come within `gap` of each other. Circles exactly; a box against a box by
// separating axes, with the gap added to every projection.
inline bool overlaps(const Footprint& a, const Footprint& b, double gap)
{
    if (length(a.x - b.x, a.y - b.y) >= reach(a) + reach(b) + gap)
        return false;
    if (!a.box)
        return distance(b, a.x, a.y) < a.radius + gap;
    if (!b.box)
        return distance(a, b.x, b.y) < b.radius + gap;
    auto axes = [](const Footprint& f) {
        const double r = f.yaw * kPi / 180;
        return std::array<std::pair<double, double>, 2>{{{genfield::dm::cos(r), genfield::dm::sin(r)}, {-genfield::dm::sin(r), genfield::dm::cos(r)}}};
    };
    auto extent = [&](const Footprint& f, std::pair<double, double> n) {
        const auto ax = axes(f);
        return f.halfLength * std::abs(ax[0].first * n.first + ax[0].second * n.second) +
               f.halfWidth * std::abs(ax[1].first * n.first + ax[1].second * n.second);
    };
    for (const Footprint* f : {&a, &b})
        for (const auto& n : axes(*f))
        {
            const double centres = std::abs((b.x - a.x) * n.first + (b.y - a.y) * n.second);
            if (centres >= extent(a, n) + extent(b, n) + gap)
                return false;
        }
    return true;
}

// Distance from a point to the segment of an override, in world X/Y.
inline double toSegment(const genfield::Field& f, const Override& o, double x, double y)
{
    const double u = x - f.layout.originX, v = y - f.layout.originY;
    const double du = o.u1 - o.u0, dv = o.v1 - o.v0, len = du * du + dv * dv;
    const double t = len > 0 ? std::clamp(((u - o.u0) * du + (v - o.v0) * dv) / len, 0.0, 1.0) : 0;
    return length(u - (o.u0 + t * du), v - (o.v0 + t * dv));
}

// One raw piece, from either preset, before any biome rule.
struct Piece
{
    uint64_t id = 0;
    uint64_t group = 0; // Pieces that blend together: a rock cluster, otherwise the piece itself.
    Layer layer = Grass;
    Source source = Source::Meadow;
    uint8_t kind = 0, variant = 0;
    uint8_t preset = 0; // 0 from, 1 to.
    Placed at;
    bool solid = false;
    Footprint footprint;
    Body body;
    double crown = 0;   // Trees only.
    genfield::PatchId owner;
};

inline Footprint circle(double x, double y, double r) { return {false, x, y, r, 0, 0, 0}; }

// Both presets of a transect draw ids from the same cells, so inside the blend a stone or tree from
// each could share one. Ids name collision components on every peer, so the `to` preset's ids are
// remixed; a single preset keeps the planners' ids unchanged.
inline uint64_t presetId(uint64_t id, uint8_t preset)
{
    if (!preset)
        return id;
    uint64_t z = id ^ 0x6A09E667F3BCC909ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

inline void addStones(const rocks::PatchStones& stones, uint8_t preset, std::vector<Piece>& out)
{
    for (const rocks::Stone& s : stones.stones)
    {
        Piece p;
        p.id = presetId(s.id, preset), p.group = presetId(s.cluster, preset);
        p.source = Source::Rocks, p.kind = s.shape, p.preset = preset, p.owner = s.owner;
        p.variant = uint8_t(s.mineral | (s.worn ? 4 : 0) | (s.mossy ? 8 : 0));
        p.at = {p.id, s.x, s.y, s.z, s.yaw, {s.scale[0], s.scale[1], s.scale[2]}};
        p.solid = s.collision == rocks::Collision::Solid;
        p.layer = p.solid ? Rocks : Stones;
        const rocks::Footprint& fp = s.footprint;
        p.footprint = fp.box ? Footprint{true, s.x, s.y, 0, fp.halfLength, fp.halfWidth, fp.yaw} : circle(s.x, s.y, fp.radius);
        // As RockCoverArt::CollisionTransform: a box standing on the base, or a sphere whose top
        // meets the boulder's top.
        p.body = fp.box ? Body{Body::Box, s.x, s.y, s.z + fp.height / 2, fp.yaw, fp.halfLength, fp.halfWidth, fp.height / 2}
                        : Body{Body::Sphere, s.x, s.y, s.z + fp.height - fp.radius, 0, fp.radius, fp.radius, fp.radius};
        out.push_back(p);
    }
}

inline void addWoods(const genfield::Field& f, const woods::Preset& w, const woods::PatchWoods& got, uint8_t preset, std::vector<Piece>& out)
{
    static const uint32_t treeLayer = genfield::layerId("WoodlandTrees"); // woods' tree candidates, by their public layer name.
    for (const woods::Item& i : got.items)
    {
        Piece p;
        p.id = p.group = presetId(i.id, preset);
        p.source = Source::Woods, p.kind = i.kind, p.variant = uint8_t(w.tint), p.preset = preset, p.owner = got.patch;
        p.at = {p.id, i.x, i.y, i.z, i.yaw, {i.scale, i.scale, i.scale}};
        // Landmark old firs come from their own layer, not the tree cells, but are trees all the same.
        const bool tree = i.kind == woods::OldFir ||
                          (i.kind < woods::kTreeKinds &&
                           genfield::key(f, treeLayer, int64_t(std::floor(i.x / w.treeCell)), int64_t(std::floor(i.y / w.treeCell))) == i.id);
        p.layer = i.kind == woods::Stump || i.kind == woods::FallenLog ? Deadwood : tree ? Trees : Understory;
        p.crown = p.layer == Trees ? i.crownRadius : 0;
        const woods::Footprint& fp = i.footprint;
        p.solid = fp.solid != woods::Solid::None;
        if (fp.solid == woods::Solid::Capsule)
        {
            p.footprint = circle(fp.x, fp.y, fp.radius);
            p.body = {Body::Capsule, fp.x, fp.y, fp.z, 0, fp.radius, fp.radius, fp.halfHeight};
        }
        else if (fp.solid == woods::Solid::Box)
        {
            p.footprint = {true, fp.x, fp.y, 0, fp.halfLength, fp.radius, fp.yaw};
            p.body = {Body::Box, fp.x, fp.y, fp.z, fp.yaw, fp.halfLength, fp.radius, fp.radius};
        }
        out.push_back(p);
    }
}

inline void addMeadow(const meadow::PatchCover& got, bool dry, uint8_t preset, std::vector<Piece>& out)
{
    for (int k = 0; k < meadow::ClumpCount; ++k)
        for (const meadow::Instance& i : got.clumps[k])
        {
            Piece p;
            p.id = p.group = presetId(i.id, preset);
            p.source = Source::Meadow, p.kind = uint8_t(k), p.variant = uint8_t(k < meadow::kGrassClumps && (dry || i.dry) ? 1 : 0);
            p.preset = preset, p.owner = got.patch;
            p.layer = k < meadow::kGrassClumps ? Grass : Flowers;
            p.at = {p.id, i.x, i.y, i.z, i.yaw, {i.scale, i.scale, i.scale}};
            out.push_back(p);
        }
}

inline std::string batchName(const Piece& p)
{
    static const char* clumps[] = {"FineGrass", "ArchedGrass", "BroadGrass", "SeedGrass", "WhiteFlowers", "YellowFlowers"};
    static const char* shapes[] = {"Pebble", "Cobble", "Slab", "Boulder", "Ledge"};
    static const char* minerals[] = {"Granite", "Sandstone", "Slate"};
    static const char* kinds[] = {"YoungFir", "MatureFir", "OldFir", "LeaningFir", "RoundBroadleaf", "TallBroadleaf", "Shrub", "Reeds", "Stump", "FallenLog"};
    static const char* tints[] = {"Summer", "Autumn", "Snow"};
    std::string n = std::string(layerName(p.layer)) + ".";
    switch (p.source)
    {
    case Source::Meadow:
        return n + clumps[p.kind] + (p.layer == Grass ? (p.variant ? ".Dry" : ".Lush") : "");
    case Source::Rocks:
        return n + shapes[p.kind] + "." + minerals[p.variant & 3] + ((p.variant & 4) ? ".Worn" : ".Fresh") + ((p.variant & 8) ? ".Moss" : "");
    case Source::Woods:
        return n + kinds[p.kind] + "." + tints[p.variant];
    }
    return n;
}

// Outranks: trees, then rocks, then deadwood; equal layers by the lower id.
inline bool outranks(const Piece& a, const Piece& b) { return a.layer != b.layer ? a.layer < b.layer : a.id < b.id; }
} // namespace detail

// Plans patches of one recipe and remembers each patch's raw pieces, so a run of neighbouring
// patches plans each neighbour once. Results never depend on what was planned before.
class Planner
{
public:
    Planner(const genfield::Field& field, Recipe recipe) : f(field), r(std::move(recipe)) { error = validate(r); }

    PatchPlan plan(genfield::PatchId patch)
    {
        PatchPlan out;
        out.patch = patch;
        if (!error.empty())
            return out.error = error, out;
        if (std::string e = genfield::validate(f); !e.empty())
            return out.error = e, out;
        const genfield::Layout& l = f.layout;
        const double spacing = std::max(r.from.treeSpacing, r.to ? r.to->treeSpacing : 0.0);
        // A solid matters to this patch when it can cover or shade a piece here; whether it
        // survives depends on solids within one conflict distance of it.
        const double margin = std::max(detail::kMaxCrown, detail::kMaxReach + detail::kCoverClearance);
        const double conflict = std::max(spacing, 2 * detail::kMaxReach + detail::kSolidGap);
        const int64_t ring = static_cast<int64_t>(std::ceil((margin + conflict) / l.patchSize));
        const double x0 = l.originX + double(patch.x) * l.patchSize, x1 = x0 + l.patchSize;
        const double y0 = l.originY + double(patch.y) * l.patchSize, y1 = y0 + l.patchSize;

        // Every selected solid within the ring, and this patch's own pieces.
        std::vector<detail::Piece> solids, own;
        std::vector<Reason> ownWhy;
        for (int64_t j = patch.y - ring; j <= patch.y + ring; ++j)
            for (int64_t i = patch.x - ring; i <= patch.x + ring; ++i)
            {
                const bool home = i == patch.x && j == patch.y;
                const Cached* c = raw({i, j}, home, out.error);
                if (!c)
                    return out;
                for (const detail::Piece& p : c->pieces)
                {
                    // Only solids from neighbours matter here: skip the per-piece rules for the rest.
                    if (!home && !p.solid)
                        continue;
                    const std::optional<Reason> why = select(p);
                    if (home)
                        own.push_back(p), ownWhy.push_back(why.value_or(ReasonCount));
                    if (p.solid && !why)
                        solids.push_back(p);
                }
                if (home)
                    for (const detail::Piece& p : c->meadow)
                    {
                        const std::optional<Reason> why = select(p);
                        own.push_back(p), ownWhy.push_back(why.value_or(ReasonCount));
                    }
            }
        // Survivors among the solids that can reach this patch, decided against all raw solids.
        auto nearby = [&](const detail::Piece& p) {
            return p.at.x > x0 - margin && p.at.x < x1 + margin && p.at.y > y0 - margin && p.at.y < y1 + margin;
        };
        std::vector<const detail::Piece*> standing;
        std::vector<uint64_t> beaten;
        for (const detail::Piece& s : solids)
        {
            if (!nearby(s))
                continue;
            bool lost = false;
            for (const detail::Piece& o : solids)
                if (o.id != s.id && detail::outranks(o, s) && conflicts(s, o))
                {
                    lost = true;
                    break;
                }
            if (lost)
                beaten.push_back(s.id);
            else
                standing.push_back(&s);
        }
        auto lostOverlap = [&](uint64_t id) { return std::find(beaten.begin(), beaten.end(), id) != beaten.end(); };
        auto covered = [&](const detail::Piece& p) {
            for (const detail::Piece* s : standing)
                if (detail::distance(s->footprint, p.at.x, p.at.y) < detail::kCoverClearance)
                    return true;
            return false;
        };
        auto light = [&](double x, double y) {
            double lit = 1;
            for (const detail::Piece* s : standing)
                if (s->crown > 0)
                    lit = std::min(lit, genfield::detail::smoothstep(0.7 * s->crown, s->crown, detail::length(s->at.x - x, s->at.y - y)));
            return lit;
        };
        // This patch's pieces: solids first, then the rest, each in planner order.
        std::map<std::tuple<uint8_t, uint8_t, uint8_t, uint8_t>, Batch> batches;
        for (size_t k = 0; k < own.size(); ++k)
        {
            const detail::Piece& p = own[k];
            LayerStats& stats = out.layers[p.layer];
            ++stats.planned;
            Reason why = ownWhy[k];
            if (why == ReasonCount && p.solid && lostOverlap(p.id))
                why = Overlap;
            if (why == ReasonCount && !p.solid && covered(p))
                why = Covered;
            if (why == ReasonCount && (p.layer == Grass || p.layer == Flowers))
            {
                const Preset& q = preset(p);
                const double keep = genfield::detail::lerp(q.shadeTolerance, 1.0, light(p.at.x, p.at.y));
                if (detail::chance(p.id, 0x5348414445ull) >= keep)
                    why = Shade;
            }
            if (why != ReasonCount)
            {
                ++stats.rejected[why];
                continue;
            }
            ++stats.kept;
            Batch& b = batches[{uint8_t(p.source), p.kind, p.variant, p.layer}];
            if (b.items.empty())
                b.name = detail::batchName(p), b.layer = p.layer, b.source = p.source, b.kind = p.kind, b.variant = p.variant;
            b.items.push_back(p.at);
            if (p.solid)
                out.solids.push_back({p.id, p.layer, p.footprint, p.body, patch});
        }
        for (auto& [key, b] : batches)
            out.batches.push_back(std::move(b));
        std::stable_sort(out.solids.begin(), out.solids.end(), [](const Solid& a, const Solid& b) {
            return a.layer != b.layer ? a.layer < b.layer : a.id < b.id;
        });
        int under = 0, all = 0;
        for (double gy = 12.5; gy < l.patchSize; gy += 25)
            for (double gx = 12.5; gx < l.patchSize; gx += 25)
                ++all, under += light(x0 + gx, y0 + gy) < 0.5;
        out.canopy = double(under) / all;
        return out;
    }

    const std::string& invalid() const { return error; }

private:
    genfield::Field f;
    Recipe r;
    std::string error;
    // A patch's stones and woods (solids first), and separately its ground cover, which only the
    // patch itself needs: a neighbour planned earlier never plans its stones and woods again.
    struct Cached
    {
        bool planned = false;
        bool hasMeadow = false;
        std::vector<detail::Piece> pieces;
        std::vector<detail::Piece> meadow;
    };
    std::map<std::pair<int64_t, int64_t>, Cached> cache;

    const Preset& preset(const detail::Piece& p) const { return p.preset ? *r.to : r.from; }

    // The transect's share for `to` at a world X: 0 before blendFrom, 1 after blendTo.
    double blend(double x) const
    {
        return r.to ? genfield::detail::smoothstep(r.blendFrom, r.blendTo, x - f.layout.originX) : 0;
    }

    // Two selected solids that may not both stand.
    bool conflicts(const detail::Piece& a, const detail::Piece& b) const
    {
        if (a.layer == Trees && b.layer == Trees)
        {
            const double dx = a.at.x - b.at.x, dy = a.at.y - b.at.y, d = std::min(preset(a).treeSpacing, preset(b).treeSpacing);
            return dx * dx + dy * dy < d * d;
        }
        return detail::overlaps(a.footprint, b.footprint, a.source == b.source ? 0 : detail::kSolidGap);
    }

    // Raw pieces of one patch from both presets. Neighbours skip the meadow: grass never collides.
    const Cached* raw(genfield::PatchId patch, bool full, std::string& err)
    {
        Cached& c = cache[{patch.x, patch.y}];
        const int presets = r.to ? 2 : 1;
        if (full && !c.hasMeadow)
        {
            std::vector<detail::Piece> cover;
            for (int k = 0; k < presets; ++k)
            {
                const Preset& p = k ? *r.to : r.from;
                const meadow::PatchCover got = meadow::plan(f, meadowPreset(p), patch);
                if (!got.ok())
                    return err = "meadow: " + got.error, nullptr;
                detail::addMeadow(got, p.dryGrass, uint8_t(k), cover);
            }
            // Keep the hooves' line readable: along the centre of every override that clears solids
            // (routes, legs, the lineup), arched and seed grass give way to the short clumps.
            for (detail::Piece& g : cover)
                if (g.layer == Grass && (g.kind == meadow::ArchedGrass || g.kind == meadow::SeedGrass))
                    for (const Override& o : r.overrides)
                        if (o.solids && detail::toSegment(f, o, g.at.x, g.at.y) < detail::kHoofLine)
                        {
                            g.kind = g.kind == meadow::ArchedGrass ? uint8_t(meadow::FineGrass) : uint8_t(meadow::BroadGrass);
                            break;
                        }
            c.meadow = std::move(cover);
            c.hasMeadow = true;
        }
        if (c.planned)
            return &c;
        std::vector<detail::Piece> pieces;
        for (int k = 0; k < presets; ++k)
        {
            const Preset& p = k ? *r.to : r.from;
            const auto index = uint8_t(k);
            const rocks::PatchStones stones = rocks::plan(f, rockPreset(p), patch);
            if (!stones.ok())
                return err = "rocks: " + stones.error, nullptr;
            detail::addStones(stones, index, pieces);
            const woods::Preset w = woodsPreset(p);
            const woods::PatchWoods trees = woods::plan(f, w, patch);
            if (!trees.ok())
                return err = "woods: " + trees.error, nullptr;
            detail::addWoods(f, w, trees, index, pieces);
        }
        // Solids first, then the rest, keeping each planner's order within a class.
        std::stable_sort(pieces.begin(), pieces.end(), [](const detail::Piece& a, const detail::Piece& b) { return a.solid > b.solid; });
        c.pieces = std::move(pieces);
        c.planned = true;
        return &c;
    }

    // The rules that read only the piece itself. Nothing here depends on other pieces.
    std::optional<Reason> select(const detail::Piece& p) const
    {
        const Preset& q = preset(p);
        if (!q.layers[p.layer])
            return Disabled;
        if (r.to)
        {
            const bool toOwns = detail::chance(p.group, 0x424C454E44ull) < blend(p.at.x);
            if (toOwns != (p.preset == 1))
                return Blend;
        }
        const bool broad = p.source == Source::Woods && (p.kind == woods::RoundBroadleaf || p.kind == woods::TallBroadleaf);
        if (p.layer == Trees && broad && detail::chance(p.id, 0x42524F4144ull) >= q.broadleaf)
            return Thinned;
        if (p.layer == Understory && detail::chance(p.id, 0x554E444552ull) >= q.understory)
            return Thinned;
        if (p.layer == Deadwood && detail::chance(p.id, 0x4445414457ull) >= q.deadwood)
            return Thinned;
        const double affinity = p.layer == Trees ? q.treeSoil : p.layer == Grass || p.layer == Flowers ? q.soilAffinity : 0;
        if (affinity > 0)
        {
            const double soil = genfield::sample(f, p.at.x, p.at.y).soil;
            if (detail::chance(p.id, 0x534F494Cull) >= 1 - affinity * (1 - soil))
                return Soil;
        }
        // Where an override keeps the ground open for riding, outcrops stay at its edge: loose slabs go
        // (a flat slab at a start reads as a trap door) and only a few cobbles and pebbles remain.
        const bool loose = p.layer == Stones && detail::chance(p.id, 0x4C4F4F5345ull) >= (p.kind == rocks::Slab ? 0.0 : 0.35);
        for (const Override& o : r.overrides)
        {
            if (loose && o.solids && detail::toSegment(f, o, p.at.x, p.at.y) < o.halfWidth)
                return Overridden;
            const bool applies = p.solid ? o.solids : p.layer == Trees || p.layer == Understory ? o.understory : o.groundCover;
            if (applies && detail::toSegment(f, o, p.at.x, p.at.y) < o.halfWidth + (p.solid ? detail::reach(p.footprint) : 0))
                return Overridden;
        }
        return std::nullopt;
    }
};

// One patch. Repeated calls with a Planner reuse neighbours; the answer is the same either way.
inline PatchPlan plan(const genfield::Field& f, const Recipe& recipe, genfield::PatchId patch) { return Planner(f, recipe).plan(patch); }

// Every patch from lo to hi inclusive, row by row, sharing one Planner.
inline std::vector<PatchPlan> planArea(const genfield::Field& f, const Recipe& recipe, genfield::PatchId lo, genfield::PatchId hi)
{
    Planner planner(f, recipe);
    std::vector<PatchPlan> out;
    for (int64_t j = lo.y; j <= hi.y; ++j)
        for (int64_t i = lo.x; i <= hi.x; ++i)
            out.push_back(planner.plan({i, j}));
    return out;
}

// A digest of every solid's id, layer, footprint and collision body (to the millimetre), for
// comparing peers: any difference in what a horse can hit changes it.
inline uint64_t digest(const std::vector<Solid>& solids, uint64_t seed = 0)
{
    auto mm = [](double cm) { return uint64_t(std::llround(cm * 10)); };
    uint64_t h = genfield::mix(seed ^ solids.size());
    for (const Solid& s : solids)
    {
        const Footprint& f = s.footprint;
        const Body& b = s.body;
        h = genfield::mix(h ^ s.id);
        h = genfield::mix(h ^ uint64_t(s.layer) ^ (uint64_t(f.box) << 8) ^ (uint64_t(b.kind) << 16));
        h = genfield::mix(h ^ mm(f.x) ^ (mm(f.y) << 32));
        h = genfield::mix(h ^ mm(f.radius) ^ (mm(f.halfLength) << 21) ^ (mm(f.halfWidth) << 42));
        h = genfield::mix(h ^ uint64_t(std::llround(f.yaw * 100)));
        h = genfield::mix(h ^ mm(b.x) ^ (mm(b.y) << 32));
        h = genfield::mix(h ^ mm(b.z) ^ (uint64_t(std::llround(b.yaw * 100)) << 32));
        h = genfield::mix(h ^ mm(b.ex) ^ (mm(b.ey) << 21) ^ (mm(b.ez) << 42));
    }
    return h;
}

} // namespace biome

GENFIELD_EXACT_END
