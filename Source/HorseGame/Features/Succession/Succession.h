#pragma once
// Succession: population history for the living surface (issue #37). Plain C++20 with no Unreal
// types, so Tools/Succession/tests.cpp runs it offline and every peer, the dedicated server
// included, grows the same forest from the same inputs.
//
// What it owns
//   Lineage   Tree families with inherited trunk, root, branch-tier and crown traits. Trees of one
//             stand share a family and its traits; habitat and light change only their growth.
//   Age       Seedling, sapling, adult, old crown, dead crown, charred snag and resprout.
//   Decay     Hollow snag, rotting log (or a nurse stump where a log would block a route), shelf
//             fungus and cap clusters, then bare soil.
//   Regrowth  A gone site recruits a new generation of the same lineage, with a new id, once the
//             long-term habitat suits the family again.
//   Grazing   Server-recorded bites crop grass, browse seedlings and remove the plant eaten.
//
// What it reuses
//   Placement comes from BiomeRecipes (#68): each patch is planned once, with the preset of the
//   biome its founding habitat selects, through biome::Planner. MeadowCover (#64) and WoodlandCover
//   (#66) supply the grass, flower, tree and deadwood kinds those plans name. Succession never moves
//   a site: it decides which occupant stands there now, its stage, size and look, and which solid a
//   horse meets. Placement, route clearance and overlap rules stay where they are.
//
// Identity and history
//   Everything here is a pure function of (Field, Registry, Settings, Ledger). The Ledger is the
//   persistent history: the season count, climate spells, disturbances and authority removals. It
//   only grows, so a plant that died stays dead whatever is built first or reloaded. Survivors keep
//   their id; a recruit at the same site gets a new one, so a removed id never comes back.
//   Removed ids are kept per tile in GroundStreaming's EditRecord (#72) and saved with its format.
//
// Climate
//   Short weather (a season's moisture anomaly) changes appearance and stresses individuals. The
//   biome label and recruitment eligibility read a long-term average (an exponential moving
//   average with a 16-season time constant) with hysteresis, so a dry summer cannot relabel a biome.
//
// Units are centimetres and seasons (four a year). Random choices draw from stable ids with their
// own salts, never from call order.
#include "Features/BiomeRecipes/BiomeRecipes.h"
#include "Features/GroundStreaming/GroundStreaming.h"

#include <functional>
#include <map>
#include <memory>
#include <unordered_map>
#include <utility>

// Thresholds must round the same on every peer: no FMA contraction (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace succession
{

// Changing a rule below changes every forest. Bump with it; saved ledgers name the version.
inline constexpr uint32_t kVersion = 1;
inline constexpr int kSeasonsPerYear = 4;
inline constexpr uint32_t kMaxSeason = 4000;         // A thousand years of history is plenty.
// The ledger refuses more. A late joiner receives the whole ledger in one update, which UE caps at
// 64 KB: about 53 bytes per disturbance and 25 per removal keep both full arrays near 40 KB.
inline constexpr size_t kMaxDisturbances = 512;
inline constexpr size_t kMaxRemovals = 512;

// ---------------------------------------------------------------------------------------------
// Families. Inventory P01-P06.

enum class Group : uint8_t { Conifer, Broadleaf, Riparian };
enum class TrunkForm : uint8_t { Straight, Tapered, Forked, Twisted, Leaning };        // P01
enum class RootForm : uint8_t { Hidden, Exposed, Buttress, Prop, RootBall, CutFan };  // P02
enum class CrownForm : uint8_t                                                         // P04-P06
{
    Fir, Spruce, Pine, Larch, BentTreeline,        // Conifers.
    Round, Slender, Columnar, Spreading,           // Broadleaves: oak-, birch-like, columnar, spreading.
    Weeping, Coppiced, FloodTolerant,              // Willow-like, coppiced stools, flood-tolerant.
};

struct Family
{
    std::string name;
    Group group = Group::Broadleaf;
    CrownForm crown = CrownForm::Round;
    TrunkForm trunk = TrunkForm::Straight;
    RootForm roots = RootForm::Hidden; // Shown on wet banks and when uprooted.
    int tiers = 3;                     // P03 branch tiers.
    double branchAngle = 60;           // Degrees from vertical.
    double crownRatio = 0.4;           // Crown radius / height in the open.
    double height = 900;               // cm at maturity, ideal ground and full light.
    double wetOptimum = 0.5, wetWidth = 0.3; // Long-term moisture niche.
    double drought = 0.5, shade = 0.5, flood = 0.2, resprout = 0.3; // Tolerances, 0-1.
    int lifespan = 480;                // Seasons.
    bool deciduous = true;
};

// The share of growth a family reaches on this habitat, 0-1: a Gaussian niche in long-term
// moisture, eased by deep soil.
inline double fit(const Family& f, double moisture, double soil)
{
    const double d = (moisture - f.wetOptimum) / f.wetWidth;
    return genfield::dm::exp(-d * d) * (0.55 + 0.45 * genfield::detail::clamp01(soil));
}

// ---------------------------------------------------------------------------------------------
// Biomes. Inventory B02-B06. A window on long-term habitat selects one; its preset places sites.

struct Habitat
{
    double soil = 0.5;     // Field soil.
    double moisture = 0.5; // Long-term moisture, 0 dry, 1 waterlogged.
    double warmth = 0.45;  // 0 cold, 1 hot. From the Region (#38 can supply a real one).
    double openness = 0.3; // Inclination to stay open: grazing pressure, thin soil, old clearings.
    double slope = 0;      // 1 - normal Z.
};

struct Biome
{
    std::string name, code;
    biome::Preset preset; // Placement through BiomeRecipes.
    std::vector<std::pair<std::string, double>> families; // Eligible families and weights.
    double minMoisture = 0, maxMoisture = 1, minWarmth = 0, maxWarmth = 1, minOpen = 0, maxOpen = 1;
    bool contains(const Habitat& h, double margin) const
    {
        return h.moisture >= minMoisture - margin && h.moisture < maxMoisture + margin && h.warmth >= minWarmth - margin &&
               h.warmth < maxWarmth + margin && h.openness >= minOpen - margin && h.openness < maxOpen + margin;
    }
};

// Families and biomes every peer agrees on. Siblings (#38 warm regions, #39 marsh and reef, #41
// treeline, #43 storm and fire) add their own with addFamily and addBiome on every peer before the
// first grow; the digest goes into every plan digest, so a peer that registered differently shows up.
struct Registry
{
    std::vector<Family> families;
    std::vector<Biome> biomes; // Classified in order; the last should accept any habitat.

    // Adds or replaces (same name) a family. Returns its index.
    int addFamily(Family f)
    {
        for (size_t i = 0; i < families.size(); ++i)
            if (families[i].name == f.name)
                return families[i] = std::move(f), int(i);
        families.push_back(std::move(f));
        return int(families.size() - 1);
    }
    // Adds or replaces a biome. New biomes go before the last one (the fallback) unless `last`.
    int addBiome(Biome b, bool last = false)
    {
        for (size_t i = 0; i < biomes.size(); ++i)
            if (biomes[i].name == b.name)
                return biomes[i] = std::move(b), int(i);
        if (last || biomes.empty())
        {
            biomes.push_back(std::move(b));
            return int(biomes.size() - 1);
        }
        biomes.insert(biomes.end() - 1, std::move(b));
        return int(biomes.size() - 2);
    }
    int family(std::string_view name) const
    {
        for (size_t i = 0; i < families.size(); ++i)
            if (families[i].name == name)
                return int(i);
        return -1;
    }
    int biomeIndex(std::string_view name) const
    {
        for (size_t i = 0; i < biomes.size(); ++i)
            if (biomes[i].name == name)
                return int(i);
        return -1;
    }
    std::string validate() const
    {
        if (families.empty() || biomes.empty())
            return "the registry needs at least one family and one biome";
        if (families.size() > 60000)
            return "too many families";
        for (const Family& f : families)
            if (f.name.empty() || !(f.height >= 50 && f.height <= 4000) || !(f.wetWidth > 0.01) || f.lifespan < 16 || f.tiers < 1 ||
                f.tiers > 12 || !(f.crownRatio > 0.05 && f.crownRatio < 1.5))
                return "family '" + f.name + "' needs a name, height 50-4000 cm, wetWidth > 0.01, lifespan >= 16, 1-12 tiers and crownRatio 0.05-1.5";
        for (const Biome& b : biomes)
        {
            if (std::string e = biome::validate(b.preset); !e.empty())
                return "biome '" + b.name + "': " + e;
            double total = 0;
            for (const auto& [name, weight] : b.families)
            {
                if (family(name) < 0)
                    return "biome '" + b.name + "' names unknown family '" + name + "'";
                total += weight > 0 ? weight : 0;
            }
            if (!(total > 0))
                return "biome '" + b.name + "' needs at least one family with a positive weight";
        }
        return {};
    }
    uint64_t digest() const
    {
        auto text = [](uint64_t h, const std::string& s) { return genfield::mix(h ^ streaming::detail::fnv(s)); };
        auto num = [](uint64_t h, double v) { return genfield::mix(h ^ uint64_t(std::llround(v * 1000))); };
        uint64_t h = genfield::mix(kVersion);
        for (const Family& f : families)
        {
            h = text(h, f.name);
            h = genfield::mix(h ^ uint64_t(f.group) ^ (uint64_t(f.crown) << 8) ^ (uint64_t(f.trunk) << 16) ^ (uint64_t(f.roots) << 24) ^
                              (uint64_t(f.tiers) << 32) ^ (uint64_t(f.lifespan) << 40) ^ (uint64_t(f.deciduous) << 63));
            for (double v : {f.branchAngle, f.crownRatio, f.height, f.wetOptimum, f.wetWidth, f.drought, f.shade, f.flood, f.resprout})
                h = num(h, v);
        }
        for (const Biome& b : biomes)
        {
            h = text(h, b.name);
            h = text(h, b.preset.name);
            for (const auto& [name, weight] : b.families)
                h = num(text(h, name), weight);
            for (double v : {b.minMoisture, b.maxMoisture, b.minWarmth, b.maxWarmth, b.minOpen, b.maxOpen, b.preset.trees, b.preset.grass,
                             b.preset.flowers, b.preset.treeSpacing, b.preset.clearings, b.preset.understory, b.preset.deadwood, b.preset.rocks})
                h = num(h, v);
        }
        return h;
    }
};

// The stock families: P04 conifers, P05 broadleaf crowns and P06 riparian trees.
inline std::vector<Family> stockFamilies()
{
    using G = Group;
    using C = CrownForm;
    using T = TrunkForm;
    using R = RootForm;
    // name, group, crown, trunk, roots, tiers, angle, crownRatio, height, wetOpt, wetWidth, drought, shade, flood, resprout, life, deciduous
    return {
        {"Fir", G::Conifer, C::Fir, T::Straight, R::Hidden, 5, 75, 0.22, 1000, 0.5, 0.3, 0.4, 0.8, 0.1, 0.0, 480, false},
        {"Spruce", G::Conifer, C::Spruce, T::Tapered, R::Exposed, 6, 70, 0.2, 1100, 0.6, 0.3, 0.3, 0.9, 0.2, 0.0, 520, false},
        {"HighPine", G::Conifer, C::Pine, T::Tapered, R::Hidden, 3, 60, 0.26, 1150, 0.35, 0.35, 0.8, 0.2, 0.05, 0.1, 560, false},
        {"Larch", G::Conifer, C::Larch, T::Straight, R::Hidden, 5, 80, 0.2, 1050, 0.5, 0.3, 0.5, 0.3, 0.15, 0.0, 480, true},
        {"BentTreeline", G::Conifer, C::BentTreeline, T::Leaning, R::Exposed, 3, 85, 0.25, 650, 0.45, 0.35, 0.6, 0.4, 0.05, 0.0, 600, false},
        {"OakLike", G::Broadleaf, C::Round, T::Forked, R::Buttress, 3, 55, 0.45, 900, 0.5, 0.3, 0.6, 0.5, 0.2, 0.5, 800, true},
        {"BirchLike", G::Broadleaf, C::Slender, T::Straight, R::Hidden, 4, 35, 0.22, 850, 0.55, 0.35, 0.4, 0.2, 0.3, 0.4, 320, true},
        {"Columnar", G::Broadleaf, C::Columnar, T::Straight, R::Hidden, 6, 15, 0.14, 1000, 0.6, 0.3, 0.4, 0.3, 0.4, 0.3, 400, true},
        {"Spreading", G::Broadleaf, C::Spreading, T::Twisted, R::Exposed, 2, 70, 0.6, 700, 0.3, 0.35, 0.85, 0.3, 0.1, 0.7, 900, false},
        {"WillowLike", G::Riparian, C::Weeping, T::Leaning, R::Exposed, 3, 40, 0.5, 800, 0.8, 0.25, 0.15, 0.4, 0.9, 0.8, 320, true},
        {"Coppiced", G::Riparian, C::Coppiced, T::Forked, R::RootBall, 2, 30, 0.4, 500, 0.65, 0.3, 0.3, 0.6, 0.6, 0.95, 600, true},
        {"FloodAlder", G::Riparian, C::FloodTolerant, T::Straight, R::Prop, 4, 45, 0.3, 850, 0.8, 0.25, 0.2, 0.4, 1.0, 0.6, 400, true},
    };
}

// B02-B06 as BiomeRecipes presets. Every number stays inside biome::validate's ranges.
inline biome::Preset mixedForestPreset()
{
    biome::Preset p;
    p.name = "MixedForest";
    p.grass = 0.6, p.flowers = 0.4, p.flowerDrift = 0.2, p.shadeTolerance = 0.3;
    p.rocks = 0.4, p.boulderShare = 0.3, p.slabShare = 0.2;
    p.trees = 0.8, p.treeSpacing = 320, p.clearings = 0.2, p.broadleaf = 0.9, p.understory = 1, p.deadwood = 1;
    return p;
}
inline biome::Preset clearingPreset()
{
    biome::Preset p;
    p.name = "WoodlandClearing";
    p.grass = 1.1, p.flowers = 1.3, p.flowerDrift = 0.4, p.shadeTolerance = 0.5;
    p.rocks = 0.5;
    p.trees = 0.15, p.treeSpacing = 450, p.clearings = 0.6, p.broadleaf = 0.8, p.understory = 0.5, p.deadwood = 0.6;
    return p;
}
inline biome::Preset prairiePreset()
{
    biome::Preset p;
    p.name = "Prairie";
    p.dryGrass = true, p.grassSpacing = 28, p.grass = 1.3, p.flowers = 0.7, p.flowerDrift = 0.2, p.soilAffinity = 0.4, p.shadeTolerance = 0.7;
    p.rocks = 0.3, p.boulderShare = 0.2, p.slabShare = 0.3;
    p.trees = 0.03, p.treeSpacing = 600, p.clearings = 0.8, p.broadleaf = 1, p.understory = 0.2, p.deadwood = 0.2;
    return p;
}
inline biome::Preset mediterraneanPreset()
{
    biome::Preset p;
    p.name = "MediterraneanScrub";
    p.dryGrass = true, p.grassSpacing = 36, p.grass = 0.6, p.flowers = 0.5, p.flowerDrift = 0.15, p.soilAffinity = 0.6, p.shadeTolerance = 0.6;
    p.rocks = 1.6, p.boulderShare = 0.2, p.slabShare = 0.55, p.minGravel = 5, p.maxGravel = 12;
    p.trees = 0.3, p.treeSpacing = 420, p.clearings = 0.35, p.broadleaf = 1, p.understory = 1, p.deadwood = 0.5, p.understoryCell = 80;
    return p;
}
inline biome::Preset riversidePreset()
{
    biome::Preset p;
    p.name = "RiversideWoodland";
    p.grass = 1.4, p.flowers = 1.1, p.flowerDrift = 0.45, p.shadeTolerance = 0.5;
    p.rocks = 0.3;
    p.trees = 0.45, p.treeSpacing = 380, p.clearings = 0.3, p.broadleaf = 1, p.understory = 0.9, p.deadwood = 0.7, p.reedWetness = 0.55;
    return p;
}
inline biome::Preset marshPreset()
{
    biome::Preset p;
    p.name = "FreshwaterMarsh";
    p.grass = 1.2, p.flowers = 0.5, p.flowerDrift = 0.25, p.shadeTolerance = 0.6;
    p.rocks = 0.1;
    p.trees = 0.1, p.treeSpacing = 500, p.clearings = 0.6, p.broadleaf = 1, p.understory = 1, p.deadwood = 1, p.reedWetness = 0.3,
    p.understoryCell = 70;
    return p;
}

inline Registry stock()
{
    Registry r;
    r.families = stockFamilies();
    // Classified in this order: wettest first, the mixed forest last as the fallback.
    r.biomes = {
        {"Marsh", "B06", marshPreset(), {{"FloodAlder", 2}, {"WillowLike", 1}, {"Coppiced", 1}, {"BirchLike", 1}}, 0.78, 2, -1, 2, -1, 2},
        {"Riverside", "B04", riversidePreset(), {{"WillowLike", 3}, {"FloodAlder", 2}, {"Coppiced", 2}, {"Columnar", 1}}, 0.62, 0.78, -1, 2, -1, 2},
        {"Mediterranean", "B05", mediterraneanPreset(), {{"Spreading", 3}, {"HighPine", 2}, {"OakLike", 1}}, -1, 0.5, 0.65, 2, -1, 2},
        {"Prairie", "B03", prairiePreset(), {{"OakLike", 1}, {"Spreading", 1}, {"Columnar", 0.5}}, -1, 0.35, -1, 2, -1, 2},
        {"Clearing", "B02", clearingPreset(), {{"BirchLike", 3}, {"OakLike", 2}, {"Fir", 1}}, -1, 2, -1, 2, 0.6, 2},
        {"MixedForest", "B02", mixedForestPreset(), {{"OakLike", 3}, {"BirchLike", 2}, {"Fir", 2}, {"Spruce", 1}, {"Larch", 1}, {"Columnar", 0.5}}, -1, 2, -1, 2, -1, 2},
    };
    return r;
}

// ---------------------------------------------------------------------------------------------
// Settings: the region's baseline climate. Shared by every peer, never changed by play.

// A stretch of field-local U whose baseline replaces the region's. Bands make a ride cross biomes.
struct Band
{
    double u0 = 0, u1 = 0;
    double moisture = 0.5, warmth = 0.45, openness = 0.3;
};

struct Settings
{
    double moisture = 0.5, warmth = 0.45, openness = 0.3; // Baseline habitat.
    double fieldWeight = 1.0;  // How strongly field wetness moves moisture: moisture += w * (wetness - 0.5).
    std::vector<Band> bands;
    double standSize = 1200;   // cm. Trees in one stand of one biome share a lineage.
    std::vector<biome::Override> overrides = {biome::vista()};
    // Patches outside [lo, hi] hold nothing. Defaults to the field's built rectangle.
    std::optional<std::pair<genfield::PatchId, genfield::PatchId>> bounds;
    // Seam for siblings (#38 warm regions): adjust a site's base habitat, for example with a real
    // temperature. It must be a pure function of position and identical on every peer.
    std::function<void(double x, double y, Habitat&)> habitat;
};

// The issue's ride: meadow, woodland, grassland, scrub and wetland, one band per 10 m patch, with a
// riverside sixth for a 6 x 1 field. Field wetness adds local variation.
inline Settings route()
{
    Settings s;
    s.fieldWeight = 0.3;
    s.bands = {
        {0, 1000, 0.52, 0.45, 0.85},     // Woodland clearing: the meadow.
        {1000, 2000, 0.55, 0.45, 0.2},   // Mixed forest.
        {2000, 3000, 0.24, 0.5, 0.4},    // Prairie.
        {3000, 4000, 0.32, 0.82, 0.35},  // Mediterranean scrub.
        {4000, 5000, 0.88, 0.45, 0.3},   // Freshwater marsh.
        {5000, 6000, 0.7, 0.45, 0.3},    // Riverside woodland and flood meadow.
    };
    return s;
}

// ---------------------------------------------------------------------------------------------
// The ledger: persistent history. Only the server changes it; peers receive it by replication.

enum class Disturb : uint8_t { Graze, Burn, Flood, Windthrow, Clear, Count };

inline const char* disturbName(Disturb d)
{
    static const char* names[] = {"graze", "burn", "flood", "windthrow", "clear"};
    return d < Disturb::Count ? names[uint8_t(d)] : "unknown";
}

struct Disturbance
{
    Disturb kind = Disturb::Graze;
    uint32_t season = 0;
    double x = 0, y = 0, radius = 150; // World cm.
    double intensity = 0.5;            // 0-1.
    double heading = 0;                // Degrees: windthrow fall direction, flood flow.
    bool operator==(const Disturbance&) const = default;
};

// A climate anomaly over seasons [from, to): moisture and warmth added to the baseline.
struct Spell
{
    uint32_t from = 0, to = 0;
    double moisture = 0, warmth = 0;
    bool operator==(const Spell&) const = default;
};

struct Removal
{
    uint64_t id = 0;
    streaming::TileKey tile;
    uint32_t season = 0;
    bool operator==(const Removal&) const = default;
};

struct Ledger
{
    uint64_t seed = 73;
    uint32_t season = 0; // Seasons elapsed. Season index `season` is now.
    std::vector<Spell> spells;
    std::vector<Disturbance> disturbances;
    std::vector<Removal> removals;     // In the order recorded.
    streaming::EditRecord removed;     // The same ids per tile, in GroundStreaming's record.

    bool operator==(const Ledger& o) const
    {
        return seed == o.seed && season == o.season && spells == o.spells && disturbances == o.disturbances && removals == o.removals &&
               removed.all() == o.removed.all();
    }

    std::string advance(uint32_t seasons)
    {
        if (seasons > kMaxSeason || season + seasons > kMaxSeason)
            return "the ledger holds at most " + std::to_string(kMaxSeason) + " seasons";
        season += seasons;
        return {};
    }
    std::string addSpell(Spell s)
    {
        if (!(s.to > s.from) || s.to > kMaxSeason || !std::isfinite(s.moisture) || !std::isfinite(s.warmth) || std::abs(s.moisture) > 1 ||
            std::abs(s.warmth) > 1)
            return "a spell needs from < to <= max season and anomalies within +-1";
        if (spells.size() >= 256)
            return "too many climate spells";
        spells.push_back(s);
        return {};
    }
    // Records a disturbance at the current season. Returns why it was refused, or nothing.
    std::string disturb(Disturbance d)
    {
        d.season = season;
        if (d.kind >= Disturb::Count || !std::isfinite(d.x) || !std::isfinite(d.y) || !(d.radius > 0 && d.radius <= 5000) ||
            !(d.intensity >= 0 && d.intensity <= 1) || !std::isfinite(d.heading))
            return "a disturbance needs a known kind, a finite centre, radius 0-50 m and intensity 0-1";
        if (disturbances.size() >= kMaxDisturbances)
            return "the ledger is full";
        disturbances.push_back(d);
        return {};
    }
    // Removes a plant for good at the current season. False if it was already removed, or the
    // ledger holds kMaxRemovals already.
    bool remove(uint64_t id, streaming::TileKey tile)
    {
        if (removals.size() >= kMaxRemovals || !removed.remove(tile, id))
            return false;
        removals.push_back({id, tile, season});
        return true;
    }
    uint64_t digest() const
    {
        auto num = [](uint64_t h, double v) { return genfield::mix(h ^ uint64_t(std::llround(v * 1000))); };
        uint64_t h = genfield::mix(seed ^ (uint64_t(season) << 32) ^ kVersion);
        for (const Spell& s : spells)
            h = num(num(genfield::mix(h ^ s.from ^ (uint64_t(s.to) << 32)), s.moisture), s.warmth);
        for (const Disturbance& d : disturbances)
        {
            h = genfield::mix(h ^ uint64_t(d.kind) ^ (uint64_t(d.season) << 8));
            for (double v : {d.x, d.y, d.radius, d.intensity, d.heading})
                h = num(h, v);
        }
        for (const Removal& r : removals)
            h = genfield::mix(genfield::mix(h ^ r.id) ^ uint64_t(r.tile.x) ^ (uint64_t(r.tile.y) << 24) ^ (uint64_t(r.season) << 48));
        return h;
    }
};

// Text save, format 1. The removed ids also go to GroundStreaming's own edit file format
// (streaming::saveEdits) beside it; load() needs both and refuses them unless they agree.
//
//   SuccessionLedger 1
//   seed 73
//   version 1 1                 genfield and succession versions
//   season 40
//   spell 16 24 -0.35 0
//   disturb graze 30 1234.5 678.25 150 0.5 0
//   removed 0123456789abcdef 1 0 30
//   end 0123456789abcdef        FNV-1a 64 of every byte before this line
inline constexpr uint32_t kLedgerFormat = 1;

inline std::string saveLedger(const Ledger& l)
{
    char line[256];
    std::string out = "SuccessionLedger " + std::to_string(kLedgerFormat) + "\n";
    out += "seed " + std::to_string(l.seed) + "\nversion " + std::to_string(genfield::kVersion) + " " + std::to_string(kVersion) + "\n";
    out += "season " + std::to_string(l.season) + "\n";
    for (const Spell& s : l.spells)
    {
        std::snprintf(line, sizeof line, "spell %u %u %.17g %.17g\n", s.from, s.to, s.moisture, s.warmth);
        out += line;
    }
    for (const Disturbance& d : l.disturbances)
    {
        std::snprintf(line, sizeof line, "disturb %s %u %.17g %.17g %.17g %.17g %.17g\n", disturbName(d.kind), d.season, d.x, d.y, d.radius,
                      d.intensity, d.heading);
        out += line;
    }
    for (const Removal& r : l.removals)
    {
        std::snprintf(line, sizeof line, "removed %016llx %lld %lld %u\n", static_cast<unsigned long long>(r.id), static_cast<long long>(r.tile.x),
                      static_cast<long long>(r.tile.y), r.season);
        out += line;
    }
    std::snprintf(line, sizeof line, "end %016llx\n", static_cast<unsigned long long>(streaming::detail::fnv(out)));
    return out + line;
}

inline std::string saveRemoved(const Ledger& l) { return streaming::saveEdits(l.removed.all(), l.seed, kVersion); }

// Parses both files. Returns nothing and sets `why` unless the ledger is complete and for this seed
// and these versions. The ledger is the record: the removed-plant file is only GroundStreaming's
// per-tile index of it, so a missing, damaged or stale one (a crash between the two writes) is
// reported in `note` and should be rewritten from the ledger.
inline std::optional<Ledger> loadLedger(const std::string& ledgerText, const std::string& removedText, uint64_t seed, std::string* why = nullptr,
                                        std::string* note = nullptr)
{
    auto refuse = [&](const std::string& reason) {
        if (why)
            *why = reason;
        return std::optional<Ledger>{};
    };
    const size_t end = ledgerText.rfind("end ");
    if (end == std::string::npos || (end > 0 && ledgerText[end - 1] != '\n'))
        return refuse("no end line: the ledger is truncated");
    unsigned long long sum = 0;
    char tail = 0;
    if (std::sscanf(ledgerText.c_str() + end, "end %16llx%c", &sum, &tail) != 2 || tail != '\n' || end + 21 != ledgerText.size())
        return refuse("malformed end line");
    const std::string body = ledgerText.substr(0, end);
    if (streaming::detail::fnv(body) != sum)
        return refuse("checksum mismatch: the ledger was altered or partly written");
    std::istringstream in(body);
    std::string word;
    unsigned long long format = 0, fileSeed = 0, fieldVersion = 0, ownVersion = 0, season = 0;
    if (!(in >> word >> format) || word != "SuccessionLedger")
        return refuse("not a succession ledger");
    if (format != kLedgerFormat)
        return refuse("unsupported ledger format");
    if (!(in >> word >> fileSeed) || word != "seed" || !(in >> word >> fieldVersion >> ownVersion) || word != "version")
        return refuse("missing seed or version");
    if (fileSeed != seed || fieldVersion != genfield::kVersion || ownVersion != kVersion)
        return refuse("the ledger belongs to another seed or generation version");
    if (!(in >> word >> season) || word != "season" || season > kMaxSeason)
        return refuse("missing or out-of-range season");
    Ledger out;
    out.seed = seed, out.season = uint32_t(season);
    auto number = [&](double& v) {
        std::string t;
        if (!(in >> t))
            return false;
        char* stop = nullptr;
        v = std::strtod(t.c_str(), &stop);
        return stop && *stop == 0 && std::isfinite(v);
    };
    while (in >> word)
    {
        if (word == "spell")
        {
            Spell s;
            if (!(in >> s.from >> s.to) || !number(s.moisture) || !number(s.warmth) || !out.addSpell(s).empty())
                return refuse("malformed spell line");
        }
        else if (word == "disturb")
        {
            std::string kind;
            Disturbance d;
            if (!(in >> kind >> d.season) || !number(d.x) || !number(d.y) || !number(d.radius) || !number(d.intensity) || !number(d.heading))
                return refuse("malformed disturb line");
            d.kind = Disturb::Count;
            for (uint8_t k = 0; k < uint8_t(Disturb::Count); ++k)
                if (kind == disturbName(Disturb(k)))
                    d.kind = Disturb(k);
            const uint32_t at = d.season;
            const uint32_t now = out.season;
            out.season = at; // disturb() stamps the current season.
            const std::string e = at > now ? "a disturbance from the future" : out.disturb(d);
            out.season = now;
            if (!e.empty())
                return refuse("malformed disturb line: " + e);
        }
        else if (word == "removed")
        {
            std::string hex;
            long long x = 0, y = 0;
            uint32_t at = 0;
            if (!(in >> hex >> x >> y >> at) || hex.size() != 16 || hex.find_first_not_of("0123456789abcdef") != std::string::npos || at > out.season)
                return refuse("malformed removed line");
            const uint32_t now = out.season;
            out.season = at;
            const bool fresh = out.remove(std::stoull(hex, nullptr, 16), {x, y});
            out.season = now;
            if (!fresh)
                return refuse("duplicate removed id");
        }
        else
            return refuse("unknown line '" + word + "'");
    }
    std::string editWhy;
    const std::optional<streaming::EditRecord::Map> edits = streaming::loadEdits(removedText, seed, kVersion, &editWhy);
    if (note)
        *note = !edits ? "the removed-plant file was refused (" + editWhy + ")"
                : *edits != out.removed.all() ? "the removed-plant file lists different plants from the ledger"
                                              : "";
    return out;
}

// ---------------------------------------------------------------------------------------------
// What grows. Inventory P11-P20.

enum class Stage : uint8_t
{
    Seedling, Sapling, Adult, OldCrown,   // Living.
    DeadCrown, CharredSnag, Resprout,     // P18: Resprout is living, shoots from a burnt base.
    HollowSnag, RottingLog, NurseStump,   // P17 decay.
    Gone,                                 // Bare soil: the site waits for a recruit.
};
inline bool living(Stage s) { return s <= Stage::OldCrown || s == Stage::Resprout; }
inline const char* stageName(Stage s)
{
    static const char* names[] = {"seedling", "sapling", "adult", "old crown", "dead crown", "charred snag", "resprout",
                                  "hollow snag", "rotting log", "nurse stump", "gone"};
    return names[uint8_t(s)];
}

enum class Cause : uint8_t { None, Age, Drought, Waterlog, Burn, Windthrow, Browse, Cleared, Flood };
enum class Leaf : uint8_t { Bud, SummerLeaf, DroughtBrown, Autumn, Frost, Ash, FreshGrowth, Bare };  // P19
enum class Fungus : uint8_t { None, ShelfFungus, CapCluster };                                         // P17

enum class CoverKind : uint8_t
{
    Turf, Bunchgrass, SeedHeads, Sedge, DryStalks,                        // P11
    Fern, Bracken, Moss, Ivy, BerryBush, Thorn, Reeds,                    // P13
    BroadFlower, FlowerSpike, BellCluster, LowBlossom, SeedPod,           // P14
    Count
};
inline const char* coverName(CoverKind k)
{
    static const char* names[] = {"turf", "bunchgrass", "seed heads", "sedge", "dry stalks", "fern", "bracken", "moss", "ivy",
                                  "berry bush", "thorn", "reeds", "broad flower", "flower spike", "bell cluster", "low blossom", "seed pod"};
    return k < CoverKind::Count ? names[uint8_t(k)] : "unknown";
}

enum class DriftKind : uint8_t { FallingLeaves, Pollen, DriftingSeed, BlossomFragments, Spores, Count }; // P20

struct Tree
{
    uint64_t id = 0;       // This occupant. Founders keep BiomeRecipes' id.
    uint64_t site = 0;     // The founding id of the site.
    uint64_t lineage = 0;  // Stand and biome: trees with one lineage share a family and its traits.
    uint16_t family = 0, generation = 0;
    Stage stage = Stage::Adult;
    Cause cause = Cause::None;
    Leaf leaf = Leaf::SummerLeaf;
    Fungus fungus = Fungus::None;
    // Inherited from the lineage, identical for every member of it.
    CrownForm crown = CrownForm::Round;
    TrunkForm trunk = TrunkForm::Straight;
    RootForm roots = RootForm::Hidden;
    int tiers = 3;
    double branchAngle = 60;
    bool rootsShown = false; // The family's roots, exposed on wet banks or by an uprooting.
    // Grown from habitat, light and age.
    int age = 0; // Seasons.
    double x = 0, y = 0, z = 0, yaw = 0;
    double height = 0, crownRadius = 0, crownBase = 0;
    double light = 1, moisture = 0.5, soil = 0.5, growth = 1;
    CoverKind understorey = CoverKind::Turf;
    bool deadwoodSite = false; // A founding stump or log: decays, never recruits.
    bool operator==(const Tree&) const = default;
};

struct Cover
{
    uint64_t id = 0, site = 0;
    uint16_t generation = 0;
    CoverKind kind = CoverKind::Turf;
    biome::Layer layer = biome::Grass;
    uint8_t clump = 0; // meadow::Clump for grass and flowers, woods::Kind for understory.
    Leaf leaf = Leaf::SummerLeaf;
    double x = 0, y = 0, z = 0, yaw = 0, scale = 1;
    bool dry = false, showing = true, grazed = false;
    bool operator==(const Cover&) const = default;
};

// How a batch looks until art exists for every stage: the adapter tints placeholders by it.
enum class Look : uint8_t { Living, Dry, Dead, Charred, Fungal, Grazed, Fresh, Count };

struct Batch
{
    std::string name; // BiomeRecipes' batch name with a look suffix, e.g. "Deadwood.Stump.Summer.Charred".
    biome::Layer layer = biome::Grass;
    biome::Source source = biome::Source::Meadow;
    uint8_t kind = 0, variant = 0;
    Look look = Look::Living;
    std::vector<biome::Placed> items;
    bool operator==(const Batch&) const = default;
    // The same batch in BiomeRecipes' terms, for BiomeRecipesArt::MeshPath.
    biome::Batch asBiome() const { return {name, layer, source, kind, variant, items}; }
};

struct Drift
{
    DriftKind kind = DriftKind::FallingLeaves;
    double x = 0, y = 0, rate = 0; // A local emitter: centre and particles per second.
    bool operator==(const Drift&) const = default;
};

struct PatchLife
{
    std::string error;
    genfield::PatchId patch;
    int founding = -1, biome = -1;        // Registry biome indices: placement, and the label now.
    uint32_t season = 0;
    uint64_t registry = 0;                // The digest of the families and biomes it grew from.
    std::vector<Tree> trees;              // Every tree and deadwood site not gone, by site id.
    std::vector<Cover> cover;             // Every living cover plant, in plan order.
    std::vector<Batch> batches;           // What a renderer draws, sorted by name.
    std::vector<biome::Solid> solids;     // What a horse meets: owned by this patch, rank order.
    double shelter = 0;                   // Share of the patch under a living crown.
    size_t sites = 0, gone = 0, lost = 0; // Tree sites, tree sites bare now, cover sites bare now.
    size_t logs = 0, stumpsForLogs = 0;   // Fallen trees lying as logs, and kept as stumps for a route.
    std::vector<Drift> drift;             // P20, cheap and optional for a renderer.
    bool ok() const { return error.empty(); }
    size_t count(Stage s) const
    {
        size_t n = 0;
        for (const Tree& t : trees)
            n += t.stage == s;
        return n;
    }
    size_t count(CoverKind k) const
    {
        size_t n = 0;
        for (const Cover& c : cover)
            n += c.kind == k;
        return n;
    }
    const Tree* findTree(uint64_t id) const
    {
        for (const Tree& t : trees)
            if (t.id == id)
                return &t;
        return nullptr;
    }
    const Cover* findCover(uint64_t id) const
    {
        for (const Cover& c : cover)
            if (c.id == id)
                return &c;
        return nullptr;
    }
    // Every tree's id, stage and size, every cover plant's id, kind and scale, and every solid.
    uint64_t digest(uint64_t seed = 0) const
    {
        auto mm = [](double cm) { return uint64_t(std::llround(cm * 10)); };
        uint64_t h = genfield::mix(seed ^ uint64_t(patch.x) ^ (uint64_t(patch.y) << 32) ^ (uint64_t(season) << 20));
        h = genfield::mix(h ^ uint64_t(founding + 1) ^ (uint64_t(biome + 1) << 16));
        h = genfield::mix(h ^ registry);
        for (const Tree& t : trees)
        {
            h = genfield::mix(h ^ t.id);
            h = genfield::mix(h ^ uint64_t(t.stage) ^ (uint64_t(t.family) << 8) ^ (uint64_t(t.leaf) << 24) ^ (uint64_t(t.fungus) << 32));
            h = genfield::mix(h ^ mm(t.height) ^ (mm(t.crownRadius) << 21) ^ (mm(t.crownBase) << 42));
        }
        for (const Cover& c : cover)
            h = genfield::mix(genfield::mix(h ^ c.id) ^ uint64_t(c.kind) ^ (uint64_t(c.showing) << 8) ^ (mm(c.scale * 100) << 16));
        return genfield::mix(h ^ biome::digest(solids, seed));
    }
};

// What a bite at a point would do, decided by the server.
struct GrazeResult
{
    bool accepted = false;
    std::string reason;       // Why it was refused.
    uint64_t eaten = 0;       // The plant removed for good, or 0 when only grass was cropped.
    streaming::TileKey tile;  // The eaten plant's tile.
    double x = 0, y = 0;      // Where the bite lands.
};

inline constexpr double kGrazeReach = 130;   // cm from the muzzle to an edible plant.
inline constexpr double kGrazeRadius = 140;  // cm of grass cropped around the bite.

namespace detail
{
using Key = std::pair<int64_t, int64_t>;
inline Key keyOf(genfield::PatchId p) { return {p.x, p.y}; }
inline double chance(uint64_t id, uint64_t salt) { return genfield::unit(genfield::mix(id ^ salt)); }
inline double length(double x, double y) { return std::sqrt(x * x + y * y); }
inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kCycle[kSeasonsPerYear] = {0.04, -0.06, 0.02, 0.0}; // Spring, summer, autumn, winter moisture.
inline constexpr double kLongTerm = 16;  // Seasons: the long-term average's time constant.
inline constexpr double kHysteresis = 0.04;
inline const uint32_t kLineage = genfield::layerId("SuccessionLineage"), kFlowerFamily = genfield::layerId("SuccessionFlowerFamily");

inline uint64_t recruitId(uint64_t site, uint16_t generation)
{
    return generation == 0 ? site : genfield::mix(site ^ (0x5375636365737300ull + generation));
}

// Decay chains, in seasons since death. Small plants leave nothing behind.
struct Chain
{
    int snag, hollow, log, stump; // Ends of each stage; stump is when the site is bare.
};
inline Chain chainFor(Cause c)
{
    switch (c)
    {
    case Cause::Windthrow: return {0, 0, 24, 40};
    case Cause::Burn: return {12, 20, 44, 60};
    case Cause::Browse:
    case Cause::Cleared: return {0, 0, 0, 0};
    default: return {8, 20, 44, 60};
    }
}
// A founding log rots straight back to soil instead of ending as a stump.
inline Stage decayStage(Cause c, int t, bool tiny, bool founderLog = false)
{
    if (tiny)
        return Stage::Gone;
    const Chain k = chainFor(c);
    if (t < k.snag)
        return c == Cause::Burn ? Stage::CharredSnag : Stage::DeadCrown;
    if (t < k.hollow)
        return Stage::HollowSnag;
    if (t < k.log)
        return Stage::RottingLog;
    if (t < k.stump && !founderLog)
        return Stage::NurseStump;
    return Stage::Gone;
}
inline int chainEnd(Cause c, bool tiny, bool founderLog = false) { return tiny ? 0 : founderLog ? chainFor(c).log : chainFor(c).stump; }
} // namespace detail

// The growth a lineage member reaches on a habitat: the core of family resemblance. Traits come
// from the lineage; only height, crown and crown base answer to moisture, soil and light.
struct Growth
{
    double height = 0, crownRadius = 0, crownBase = 0, growth = 0;
    CoverKind understorey = CoverKind::Turf;
    bool rootsShown = false;
};

inline CoverKind understoreyFor(double moisture, double light)
{
    if (moisture > 0.75 && light < 0.45)
        return CoverKind::Moss;
    if (moisture > 0.6)
        return light < 0.5 ? CoverKind::Fern : CoverKind::BerryBush;
    if (moisture < 0.4)
        return light > 0.6 ? CoverKind::Thorn : CoverKind::Ivy;
    return light < 0.4 ? CoverKind::Ivy : CoverKind::Bracken;
}

inline Growth grow(const Family& f, double crownRatio, double moisture, double soil, double slope, double light, int age, bool old)
{
    Growth g;
    const double fitted = std::clamp(fit(f, moisture - 1.5 * slope, soil), 0.3, 1.0);
    const double maturity = genfield::dm::pow(std::min(1.0, double(std::max(age, 0)) / (0.35 * f.lifespan)), 0.7);
    g.growth = fitted * (0.65 + 0.35 * light);
    g.height = std::max(18.0, f.height * maturity * g.growth * (old ? 1.05 : 1.0));
    // Open-grown crowns spread; shaded ones stay narrow and prune their lower boughs.
    // Bounded like BiomeRecipes' crowns, so a crown never reaches past what placement planned for.
    g.crownRadius = std::clamp(g.height * crownRatio * (0.7 + 0.5 * light) * (old ? 1.15 : 1.0), 10.0, biome::detail::kMaxCrown);
    g.crownBase = g.height * (0.12 + 0.45 * (1 - light));
    g.understorey = understoreyFor(moisture, light);
    g.rootsShown = f.roots != RootForm::Hidden && (moisture > 0.7 || slope > 0.08);
    return g;
}

// ---------------------------------------------------------------------------------------------
// The grower: plans and grows patches from (field, registry, settings, ledger). One instance per
// thread; reuse it across patches so neighbours are planned once. Results never depend on order.

class Grower
{
public:
    Grower(genfield::Field field, Registry registry, Settings settings, Ledger ledger)
        : f_(std::move(field)), reg_(std::move(registry)), set_(std::move(settings)), led_(std::move(ledger))
    {
        error_ = genfield::validate(f_);
        if (error_.empty())
            error_ = reg_.validate();
        if (!error_.empty())
            return;
        if (!set_.bounds)
            set_.bounds = {{0, 0}, {f_.layout.patchesX - 1, f_.layout.patchesY - 1}};
        if (led_.season > kMaxSeason)
        {
            error_ = "the ledger's season is out of range";
            return;
        }
        regDigest_ = reg_.digest();
        // Long-term anomalies and the per-season index of disturbances.
        const uint32_t s = led_.season;
        lt_.assign(s + 2, 0.0), ltWarm_.assign(s + 2, 0.0);
        for (uint32_t i = 0; i <= s; ++i)
        {
            lt_[i + 1] = lt_[i] + (weatherMoisture(i) - lt_[i]) / detail::kLongTerm;
            ltWarm_[i + 1] = ltWarm_[i] + (weatherWarmth(i) - ltWarm_[i]) / detail::kLongTerm;
        }
        bySeason_.assign(s + 1, {});
        for (size_t i = 0; i < led_.disturbances.size(); ++i)
            if (led_.disturbances[i].season <= s)
                bySeason_[led_.disturbances[i].season].push_back(i);
        for (const Removal& r : led_.removals)
            removedAt_.emplace(r.id, r.season);
    }

    const std::string& error() const { return error_; }
    const genfield::Field& field() const { return f_; }
    const Registry& registry() const { return reg_; }
    const Settings& settings() const { return set_; }
    const Ledger& ledger() const { return led_; }

    // The season's moisture and warmth anomalies from the ledger's spells.
    double weatherMoisture(uint32_t season) const
    {
        double a = 0;
        for (const Spell& sp : led_.spells)
            if (season >= sp.from && season < sp.to)
                a += sp.moisture;
        return std::clamp(a, -1.0, 1.0);
    }
    double weatherWarmth(uint32_t season) const
    {
        double a = 0;
        for (const Spell& sp : led_.spells)
            if (season >= sp.from && season < sp.to)
                a += sp.warmth;
        return std::clamp(a, -1.0, 1.0);
    }
    // The long-term moisture anomaly at the start of a season.
    double longTerm(uint32_t season) const { return lt_[std::min<size_t>(season, lt_.size() - 1)]; }

    bool inBounds(genfield::PatchId p) const
    {
        return p.x >= set_.bounds->first.x && p.x <= set_.bounds->second.x && p.y >= set_.bounds->first.y && p.y <= set_.bounds->second.y;
    }

    // A site's habitat with no climate anomaly: field weights, the region and any sibling hook.
    Habitat baseHabitat(double x, double y) const { return baseHabitat(x, y, genfield::sample(f_, x, y)); }
    Habitat baseHabitat(double x, double y, const genfield::Sample& s) const
    {
        Habitat h;
        h.moisture = set_.moisture, h.warmth = set_.warmth, h.openness = set_.openness;
        const double u = x - f_.layout.originX;
        for (const Band& b : set_.bands)
            if (u >= b.u0 && u < b.u1)
                h.moisture = b.moisture, h.warmth = b.warmth, h.openness = b.openness;
        h.moisture = genfield::detail::clamp01(h.moisture + set_.fieldWeight * (s.wetness - 0.5));
        h.soil = s.soil;
        h.slope = std::max(0.0, 1 - s.nz);
        if (set_.habitat)
            set_.habitat(x, y, h);
        return h;
    }

    // The patch's mean habitat (4 x 4 samples) without climate.
    Habitat patchHabitat(genfield::PatchId p) const
    {
        Habitat sum;
        sum.soil = sum.moisture = sum.warmth = sum.openness = sum.slope = 0;
        const genfield::Layout& l = f_.layout;
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i)
            {
                const Habitat h = baseHabitat(l.originX + (double(p.x) + (i + 0.5) / 4) * l.patchSize, l.originY + (double(p.y) + (j + 0.5) / 4) * l.patchSize);
                sum.soil += h.soil / 16, sum.moisture += h.moisture / 16, sum.warmth += h.warmth / 16, sum.openness += h.openness / 16;
                sum.slope += h.slope / 16;
            }
        return sum;
    }

    // The biome a habitat selects. With a previous label, the label changes only once the habitat
    // lies deep in another biome: inside its window shrunk by the hysteresis margin, and outside
    // every earlier biome's window widened by it. A habitat wandering near a boundary keeps its label.
    int classify(const Habitat& h, int previous = -1) const
    {
        int strict = int(reg_.biomes.size() - 1);
        for (size_t i = 0; i < reg_.biomes.size(); ++i)
            if (reg_.biomes[i].contains(h, 0))
            {
                strict = int(i);
                break;
            }
        if (previous < 0 || strict == previous)
            return strict;
        bool deep = reg_.biomes[size_t(strict)].contains(h, -detail::kHysteresis);
        for (int i = 0; deep && i < strict; ++i)
            deep = !reg_.biomes[size_t(i)].contains(h, detail::kHysteresis);
        return deep ? strict : previous;
    }

    // The biome the patch's founding habitat selected: it fixes placement for good.
    int foundingBiome(genfield::PatchId p) { return labels(p).front(); }
    // The label at a season, following the long-term average with hysteresis.
    int biomeAt(genfield::PatchId p, uint32_t season) { return labels(p)[std::min<size_t>(season, led_.season)]; }

    // The patch as BiomeRecipes planned it at founding.
    const biome::PatchPlan& founding(genfield::PatchId p)
    {
        const detail::Key k = detail::keyOf(p);
        if (auto it = raw_.find(k); it != raw_.end())
            return it->second;
        biome::PatchPlan plan;
        plan.patch = p;
        if (inBounds(p))
        {
            const int b = foundingBiome(p);
            auto& planner = planners_[b];
            if (!planner)
                planner = std::make_unique<biome::Planner>(f_, biome::single(reg_.biomes[size_t(b)].preset, set_.overrides));
            plan = planner->plan(p);
        }
        return raw_.emplace(k, std::move(plan)).first->second;
    }

    PatchLife grow(genfield::PatchId p);

    // What a bite at (x, y) would do now, growing the 3 x 3 patches around it. The adapter uses
    // grazeAt with the patches it has already grown instead.
    GrazeResult graze(double x, double y);

    // The ledger after an accepted bite: the cropped circle and the eaten plant.
    static std::string applyGraze(Ledger& l, const GrazeResult& g)
    {
        if (!g.accepted)
            return "refused: " + g.reason;
        if (g.eaten)
        {
            const std::vector<uint64_t> gone = l.removed.removed(g.tile);
            if (std::binary_search(gone.begin(), gone.end(), g.eaten))
                return "that plant was already eaten";
            if (l.removals.size() >= kMaxRemovals)
                return "the ledger is full";
        }
        Disturbance d;
        d.kind = Disturb::Graze, d.x = g.x, d.y = g.y, d.radius = kGrazeRadius, d.intensity = 0.6;
        if (std::string e = l.disturb(d); !e.empty())
            return e;
        if (g.eaten)
            l.remove(g.eaten, g.tile);
        return {};
    }

    // The family a lineage inherits: a weighted pick among its founding biome's families.
    int lineageFamily(uint64_t lineage, int biomeIndex) const
    {
        const Biome& b = reg_.biomes[size_t(biomeIndex)];
        double total = 0;
        for (const auto& [name, w] : b.families)
            total += std::max(0.0, w);
        double roll = detail::chance(lineage, 0x66616D69ull) * total;
        for (const auto& [name, w] : b.families)
            if ((roll -= std::max(0.0, w)) < 0)
                return reg_.family(name);
        return reg_.family(b.families.back().first);
    }

    uint64_t lineageAt(double x, double y, int biomeIndex) const
    {
        const uint64_t stand = genfield::key(f_, detail::kLineage, int64_t(std::floor(x / set_.standSize)), int64_t(std::floor(y / set_.standSize)));
        return genfield::mix(stand ^ (uint64_t(biomeIndex + 1) << 40));
    }

    // The traits a lineage inherits from its family, with a small mutation shared by the stand.
    struct Traits
    {
        int tiers = 3;
        double branchAngle = 60, crownRatio = 0.4;
    };
    Traits traits(uint64_t lineage, const Family& f) const
    {
        Traits t;
        const double r = detail::chance(lineage, 0x74726169ull);
        t.tiers = std::clamp(f.tiers + (r < 0.2 ? -1 : r > 0.8 ? 1 : 0), 1, 12);
        t.branchAngle = f.branchAngle + 16 * (detail::chance(lineage, 0x616E676Cull) - 0.5);
        t.crownRatio = f.crownRatio * (0.9 + 0.2 * detail::chance(lineage, 0x63726F77ull));
        return t;
    }

private:
    struct Site
    {
        enum class Role : uint8_t { Tree, Deadwood, Cover, Rock } role = Role::Cover;
        uint64_t id = 0;
        biome::Layer layer = biome::Grass;
        biome::Source source = biome::Source::Meadow;
        uint8_t kind = 0, variant = 0;
        biome::Placed at;
        bool solid = false;
        biome::Solid body;
        double crown = 0;
        Habitat base;
        bool sapling = false; // An understory young fir: a tree site founded young.
    };

    // A patch's sites and their state now, before neighbours' logs and solids are applied.
    struct Grown
    {
        std::vector<Site> sites;
        std::vector<Tree> trees;   // Parallel to tree and deadwood sites, including gone ones.
        std::vector<size_t> treeSite;
        std::vector<Cover> cover;  // Living cover, parallel to coverSite.
        std::vector<size_t> coverSite;
        size_t coverSites = 0, lost = 0;
        std::vector<size_t> rocks; // Rock and stone sites.
    };

    const std::vector<int>& labels(genfield::PatchId p)
    {
        const detail::Key k = detail::keyOf(p);
        if (auto it = labels_.find(k); it != labels_.end())
            return it->second;
        const Habitat base = patchHabitat(p);
        std::vector<int> out(led_.season + 1);
        int prev = -1;
        for (uint32_t s = 0; s <= led_.season; ++s)
        {
            Habitat h = base;
            h.moisture = genfield::detail::clamp01(base.moisture + lt_[s]);
            h.warmth = genfield::detail::clamp01(base.warmth + ltWarm_[s]);
            out[s] = prev = classify(h, prev);
        }
        return labels_.emplace(k, std::move(out)).first->second;
    }

    bool covers(const Disturbance& d, double x, double y) const { return detail::length(x - d.x, y - d.y) < d.radius; }

    // Light at a site: 1 in the open, less under founding crowns that no disturbance has opened.
    double lightAt(const std::vector<const Site*>& shaders, uint32_t season) const
    {
        // An opening removes `intensity` of a crown's shade, which closes again over 40 seasons.
        double shade = 0;
        for (const Site* o : shaders)
        {
            double weight = 0.35;
            for (const Disturbance& d : led_.disturbances)
                if (d.season <= season && (d.kind == Disturb::Burn || d.kind == Disturb::Windthrow || d.kind == Disturb::Clear) &&
                    covers(d, o->at.x, o->at.y))
                {
                    const double closed = genfield::detail::smoothstep(double(d.season), double(d.season) + 40, double(season));
                    weight *= 1 - d.intensity * (1 - closed);
                }
            shade += weight;
        }
        return 1 - std::min(0.85, shade);
    }

    const Grown& grown(genfield::PatchId p);
    void growTree(const Site& s, const std::vector<const Site*>& shaders, genfield::PatchId p, Tree& out);
    void growCover(const Site& s, double light, Cover& out, bool& alive);

    // Accepted logs and every solid present now, for the patch and its neighbours.
    struct Standing
    {
        std::vector<biome::Solid> solids;  // Owned by the patch.
        std::vector<bool> logFits;         // Parallel to Grown::trees: lying stages that lie as logs.
    };
    const Standing& standing(genfield::PatchId p);

    genfield::Field f_;
    Registry reg_;
    Settings set_;
    Ledger led_;
    std::string error_;
    uint64_t regDigest_ = 0;
    std::vector<double> lt_, ltWarm_;
    std::vector<std::vector<size_t>> bySeason_;
    std::unordered_map<uint64_t, uint32_t> removedAt_;
    std::map<int, std::unique_ptr<biome::Planner>> planners_;
    std::map<detail::Key, biome::PatchPlan> raw_;
    std::map<detail::Key, std::vector<int>> labels_;
    std::map<detail::Key, Grown> grown_;
    std::map<detail::Key, Standing> standing_;
};

// ---------------------------------------------------------------------------------------------

namespace detail
{
// Solid rank across recipes, as BiomeRecipes ranks within one: trees, rocks, deadwood, then id.
inline bool outranks(const biome::Solid& a, const biome::Solid& b) { return a.layer != b.layer ? a.layer < b.layer : a.id < b.id; }

inline woods::Kind treeKind(const Tree& t, const Family& f)
{
    const bool conifer = f.group == Group::Conifer;
    switch (t.stage)
    {
    case Stage::Seedling: return conifer ? woods::YoungFir : woods::Shrub;
    case Stage::Sapling: return conifer ? woods::YoungFir : woods::TallBroadleaf;
    case Stage::Resprout: return woods::Shrub;
    case Stage::Adult:
    case Stage::OldCrown:
        switch (t.crown)
        {
        case CrownForm::Fir:
        case CrownForm::Spruce: return t.stage == Stage::OldCrown ? woods::OldFir : woods::MatureFir;
        case CrownForm::Pine:
        case CrownForm::Larch: return woods::MatureFir;
        case CrownForm::BentTreeline: return woods::LeaningFir;
        case CrownForm::Slender:
        case CrownForm::Columnar:
        case CrownForm::FloodTolerant: return woods::TallBroadleaf;
        default: return woods::RoundBroadleaf;
        }
    case Stage::RottingLog: return woods::FallenLog;
    default: return woods::Stump; // Snags are tall stumps; nurse stumps are stumps.
    }
}

inline woods::Tint tintFor(Leaf l)
{
    return l == Leaf::Autumn || l == Leaf::DroughtBrown ? woods::Tint::Autumn : l == Leaf::Frost || l == Leaf::Bare ? woods::Tint::Snow : woods::Tint::Summer;
}

inline const char* lookName(Look l)
{
    static const char* names[] = {"", ".Dry", ".Dead", ".Charred", ".Fungal", ".Grazed", ".Fresh"};
    return names[uint8_t(l)];
}
} // namespace detail

inline const Grower::Grown& Grower::grown(genfield::PatchId p)
{
    const detail::Key k = detail::keyOf(p);
    if (auto it = grown_.find(k); it != grown_.end())
        return it->second;
    Grown g;
    const biome::PatchPlan& plan = founding(p);
    const int foundB = inBounds(p) ? foundingBiome(p) : -1;
    // Solids of neighbours planned with another biome: BiomeRecipes resolved overlaps within one
    // recipe; across recipes the higher-ranked solid keeps its spot, judged on raw plans only.
    std::vector<const biome::Solid*> foreign;
    for (int64_t j = -1; j <= 1; ++j)
        for (int64_t i = -1; i <= 1; ++i)
        {
            const genfield::PatchId q{p.x + i, p.y + j};
            if ((i || j) && inBounds(q) && foundingBiome(q) != foundB)
                for (const biome::Solid& s : founding(q).solids)
                    foreign.push_back(&s);
        }
    std::unordered_map<uint64_t, const biome::Solid*> solidOf;
    for (const biome::Solid& s : plan.solids)
        solidOf.emplace(s.id, &s);
    auto suppressed = [&](const biome::Solid* own, double x, double y) {
        for (const biome::Solid* o : foreign)
        {
            if (own ? (biome::detail::overlaps(own->footprint, o->footprint, biome::detail::kSolidGap) && detail::outranks(*o, *own))
                    : biome::detail::distance(o->footprint, x, y) < biome::detail::kCoverClearance)
                return true;
        }
        return false;
    };
    for (const biome::Batch& b : plan.batches)
        for (const biome::Placed& item : b.items)
        {
            Site s;
            s.id = item.id, s.layer = b.layer, s.source = b.source, s.kind = b.kind, s.variant = b.variant, s.at = item;
            if (auto it = solidOf.find(item.id); it != solidOf.end())
                s.solid = true, s.body = *it->second;
            if (suppressed(s.solid ? &s.body : nullptr, item.x, item.y))
                continue;
            if (b.layer == biome::Rocks || b.layer == biome::Stones)
                s.role = Site::Role::Rock;
            else if (b.layer == biome::Trees || (b.layer == biome::Understory && b.source == biome::Source::Woods && b.kind == woods::YoungFir))
            {
                s.role = Site::Role::Tree;
                s.sapling = b.layer == biome::Understory;
                s.crown = woods::shape(woods::Kind(b.kind)).crownRadius * item.scale[0];
            }
            else if (b.layer == biome::Deadwood)
                s.role = Site::Role::Deadwood;
            else
                s.role = Site::Role::Cover;
            if (s.role != Site::Role::Rock)
                s.base = baseHabitat(item.x, item.y);
            g.sites.push_back(s);
        }
    // Founding crowns in this patch and its neighbours shade each other.
    std::vector<const Site*> crowns;
    for (const Site& s : g.sites)
        if (s.role == Site::Role::Tree && !s.sapling)
            crowns.push_back(&s);
    std::vector<Site> neighbourCrowns;
    for (int64_t j = -1; j <= 1; ++j)
        for (int64_t i = -1; i <= 1; ++i)
        {
            const genfield::PatchId q{p.x + i, p.y + j};
            if ((i || j) && inBounds(q))
            {
                const biome::PatchPlan& np = founding(q);
                for (const biome::Batch& b : np.batches)
                    if (b.layer == biome::Trees)
                        for (const biome::Placed& item : b.items)
                        {
                            Site s;
                            s.id = item.id, s.at = item, s.role = Site::Role::Tree;
                            s.crown = woods::shape(woods::Kind(b.kind)).crownRadius * item.scale[0];
                            neighbourCrowns.push_back(s);
                        }
            }
        }
    for (const Site& s : neighbourCrowns)
        crowns.push_back(&s);
    auto shadersOf = [&](const Site& s) {
        std::vector<const Site*> out;
        for (const Site* o : crowns)
            if (o->id != s.id && detail::length(o->at.x - s.at.x, o->at.y - s.at.y) < o->crown)
                out.push_back(o);
        return out;
    };
    for (size_t i = 0; i < g.sites.size(); ++i)
    {
        const Site& s = g.sites[i];
        if (s.role == Site::Role::Tree || s.role == Site::Role::Deadwood)
        {
            Tree t;
            growTree(s, shadersOf(s), p, t);
            g.trees.push_back(t);
            g.treeSite.push_back(i);
        }
        else if (s.role == Site::Role::Cover)
        {
            ++g.coverSites;
            Cover c;
            bool alive = true;
            growCover(s, lightAt(shadersOf(s), led_.season), c, alive);
            if (alive)
                g.cover.push_back(c), g.coverSite.push_back(i);
            else
                ++g.lost;
        }
        else
            g.rocks.push_back(i);
    }
    return grown_.emplace(k, std::move(g)).first->second;
}

inline void Grower::growTree(const Site& s, const std::vector<const Site*>& shaders, genfield::PatchId p, Tree& out)
{
    const uint32_t now = led_.season;
    const int foundB = foundingBiome(p);
    out.site = s.id;
    out.x = s.at.x, out.y = s.at.y, out.z = s.at.z, out.yaw = s.at.yaw;
    out.deadwoodSite = s.role == Site::Role::Deadwood;
    const bool founderLog = out.deadwoodSite && s.kind == woods::FallenLog;
    out.lineage = lineageAt(s.at.x, s.at.y, foundB);
    int familyIndex = lineageFamily(out.lineage, foundB);
    const auto lifeOf = [&](uint64_t id, const Family& f) { return int(f.lifespan * (0.8 + 0.4 * detail::chance(id, 0x6C696665ull))); };

    // The occupant's history, season by season. Founders start at an age drawn from their id.
    uint64_t id = s.id;
    uint16_t gen = 0;
    bool dead = false, bare = false; // Dead: no longer living. Bare: nothing left at the site.
    int born = 0, died = 0, gone = 0, burnt = -1000;
    Cause cause = Cause::None;
    bool tiny = false, resprouted = false;
    double stress = 0;
    {
        const Family& f = reg_.families[size_t(familyIndex)];
        if (out.deadwoodSite)
        {
            // Founding deadwood: a log well into its rot, or a stump.
            dead = true, cause = Cause::Age;
            died = founderLog ? -(20 + int(20 * detail::chance(id, 0x6C6F6721ull))) : -(44 + int(12 * detail::chance(id, 0x7374756Dull)));
        }
        else if (s.sapling)
            born = -int(f.lifespan * (0.05 + 0.08 * detail::chance(id, 0x73617021ull)));
        else
            born = -int(f.lifespan * (0.18 + 0.62 * detail::chance(id, 0x61676521ull)));
    }
    auto ageAt = [&](uint32_t season) { return int(season) - born; };
    auto stageOfLiving = [&](const Family& f, int age) {
        if (resprouted && age < int(0.15 * f.lifespan))
            return Stage::Resprout;
        return age < int(0.04 * f.lifespan) ? Stage::Seedling : age < int(0.15 * f.lifespan) ? Stage::Sapling
             : age < int(0.7 * f.lifespan)  ? Stage::Adult : Stage::OldCrown;
    };
    auto die = [&](uint32_t season, Cause c, const Family& f) {
        const Stage was = stageOfLiving(f, ageAt(season));
        tiny = was <= Stage::Sapling || was == Stage::Resprout || c == Cause::Browse || c == Cause::Cleared;
        dead = true, died = int(season), cause = c;
        if (tiny)
            bare = true, gone = int(season);
    };
    double fallYaw = 360 * detail::chance(s.id, 0x66616C6Cull);
    for (uint32_t season = 0; season <= now; ++season)
    {
        const Family& f = reg_.families[size_t(familyIndex)];
        // Authority removals first: a cleared or eaten plant is gone for good.
        if (!bare)
            if (auto r = removedAt_.find(id); r != removedAt_.end() && r->second == season)
            {
                if (!dead)
                    die(season, Cause::Cleared, f);
                bare = true, gone = int(season), tiny = true;
            }
        for (size_t di : bySeason_[season])
        {
            const Disturbance& d = led_.disturbances[di];
            if (bare || !covers(d, s.at.x, s.at.y))
                continue;
            const double roll = detail::chance(id ^ (uint64_t(di) << 20), 0x64697374ull);
            switch (d.kind)
            {
            case Disturb::Burn:
                if (!dead)
                {
                    burnt = int(season);
                    if (roll < f.resprout * (0.5 + 0.5 * d.intensity) + (1 - d.intensity) * 0.5)
                        // The crown burns; shoots come from the base: the same plant, young again.
                        resprouted = true, born = int(season) - 1, stress = 0;
                    else
                        die(season, Cause::Burn, f);
                }
                else
                {
                    // Lying deadwood burns away; a snag chars.
                    const Stage st = detail::decayStage(cause, int(season) - died, tiny, founderLog);
                    if (st == Stage::RottingLog || st == Stage::NurseStump)
                        bare = true, gone = int(season);
                    else
                        cause = Cause::Burn, died = int(season), burnt = int(season);
                }
                break;
            case Disturb::Windthrow:
                if (!dead && stageOfLiving(f, ageAt(season)) >= Stage::Adult && stageOfLiving(f, ageAt(season)) != Stage::Resprout &&
                    roll < d.intensity)
                {
                    die(season, Cause::Windthrow, f);
                    fallYaw = d.heading;
                }
                break;
            case Disturb::Flood:
                if (!dead && roll < d.intensity * (1 - f.flood) * (stageOfLiving(f, ageAt(season)) <= Stage::Sapling ? 1.0 : 0.3))
                    die(season, Cause::Flood, f);
                break;
            case Disturb::Graze:
                if (!dead && stageOfLiving(f, ageAt(season)) <= Stage::Sapling &&
                    roll < d.intensity * (stageOfLiving(f, ageAt(season)) == Stage::Seedling ? 1.0 : 0.4))
                    die(season, Cause::Browse, f);
                break;
            case Disturb::Clear:
                if (!dead)
                    die(season, Cause::Cleared, f);
                bare = true, gone = int(season), tiny = true;
                break;
            default:
                break;
            }
        }
        if (season == now)
            break; // Events of the current season apply; its growth has not happened yet.
        // Natural progression through this season.
        if (!dead)
        {
            const double moist = s.base.moisture + weatherMoisture(season) + detail::kCycle[season % kSeasonsPerYear];
            const double need = 0.45 - 0.4 * f.drought - 0.04 * (detail::chance(id, 0x6E656564ull) - 0.5);
            const double deficit = std::max(0.0, need - moist);
            const double excess = std::max(0.0, moist - (f.wetOptimum + f.wetWidth + 0.35 * f.flood + 0.1));
            const Stage st = stageOfLiving(f, ageAt(season));
            stress = stress * 0.75 + (deficit + excess) * 2.0 * (st <= Stage::Sapling ? 1.6 : 1.0);
            if (stress > 1)
                die(season, deficit >= excess ? Cause::Drought : Cause::Waterlog, f);
            else if (ageAt(season) >= lifeOf(id, f))
                die(season, Cause::Age, f);
        }
        else if (!bare)
        {
            if (int(season) - died >= detail::chainEnd(cause, tiny, founderLog))
                bare = true, gone = int(season);
        }
        else if (!out.deadwoodSite)
        {
            // Regrowth: a recruit of the lineage once the gap has waited, nothing grazes it and the
            // long-term habitat suits a family. Persistent climate decides eligibility.
            const int delay = 4 + int(4 * detail::chance(id, 0x77616974ull));
            bool grazedLately = false;
            for (uint32_t back = season >= 2 ? season - 2 : 0; back <= season; ++back)
                for (size_t di : bySeason_[back])
                    grazedLately |= led_.disturbances[di].kind == Disturb::Graze && covers(led_.disturbances[di], s.at.x, s.at.y);
            if (int(season) - gone < delay || grazedLately || weatherMoisture(season) < -0.2)
                continue;
            const double lt = genfield::detail::clamp01(s.base.moisture + lt_[season]);
            const uint16_t nextGen = uint16_t(gen + 1);
            int pick = lineageFamily(out.lineage, foundB);
            if (fit(reg_.families[size_t(pick)], lt, s.base.soil) < 0.25)
            {
                // The lineage's family no longer suits the place: one eligible now takes over.
                pick = lineageFamily(genfield::mix(out.lineage ^ nextGen), biomeAt(p, season));
                if (fit(reg_.families[size_t(pick)], lt, s.base.soil) < 0.25)
                    continue;
            }
            if (lightAt(shaders, season) < 1 - 0.9 * reg_.families[size_t(pick)].shade)
                continue;
            const uint64_t next = detail::recruitId(s.id, nextGen);
            familyIndex = pick;
            gen = nextGen, id = next;
            born = int(season) + 1, dead = false, bare = false, cause = Cause::None, tiny = false, resprouted = false, stress = 0;
            fallYaw = 360 * detail::chance(id, 0x66616C6Cull);
        }
    }

    const Family& f = reg_.families[size_t(familyIndex)];
    const Traits tr = traits(out.lineage, f);
    out.id = id, out.generation = gen, out.family = uint16_t(familyIndex), out.cause = cause;
    out.crown = f.crown, out.trunk = f.trunk, out.roots = f.roots, out.tiers = tr.tiers, out.branchAngle = tr.branchAngle;
    out.age = !dead ? ageAt(now) : std::max(0, died - born);
    out.stage = !dead ? stageOfLiving(f, ageAt(now)) : bare ? Stage::Gone : detail::decayStage(cause, int(now) - died, tiny, founderLog);
    out.moisture = genfield::detail::clamp01(s.base.moisture + lt_[now]);
    out.soil = s.base.soil;
    out.light = lightAt(shaders, now);
    const Growth gr = succession::grow(f, tr.crownRatio, out.moisture, out.soil, s.base.slope, out.light, out.age, out.stage == Stage::OldCrown);
    out.height = gr.height, out.crownRadius = gr.crownRadius, out.crownBase = gr.crownBase, out.growth = gr.growth;
    out.understorey = gr.understorey;
    out.rootsShown = gr.rootsShown || cause == Cause::Windthrow;
    if (cause == Cause::Windthrow)
        out.roots = RootForm::RootBall;
    if (out.deadwoodSite)
    {
        // A founding log or stump keeps BiomeRecipes' size and yaw.
        out.height = woods::shape(woods::Kind(s.kind)).height * s.at.scale[0];
        out.crownRadius = 0;
    }
    else if (dead)
        out.yaw = fallYaw;
    // Leaf and fungus for the season now (P17, P19).
    const int quarter = int(now % kSeasonsPerYear);
    const double weather = weatherMoisture(now);
    const bool burning = burnt >= int(now) - 2;
    if (!living(out.stage))
        out.leaf = burning ? Leaf::Ash : Leaf::Bare;
    else if (burning && out.stage != Stage::Resprout)
        out.leaf = Leaf::Ash;
    else if (out.stage == Stage::Resprout || out.age < 2)
        out.leaf = Leaf::FreshGrowth;
    else if (quarter == 0)
        out.leaf = f.deciduous ? Leaf::Bud : Leaf::FreshGrowth;
    else if (quarter == 1)
        out.leaf = weather < -0.2 || out.moisture < 0.2 ? Leaf::DroughtBrown : Leaf::SummerLeaf;
    else if (quarter == 2)
        out.leaf = f.deciduous ? Leaf::Autumn : Leaf::SummerLeaf;
    else
        out.leaf = f.deciduous ? Leaf::Bare : Leaf::Frost;
    out.fungus = out.stage == Stage::HollowSnag && out.moisture > 0.35 ? Fungus::ShelfFungus
               : (out.stage == Stage::RottingLog || out.stage == Stage::NurseStump) && out.moisture > 0.3 ? Fungus::CapCluster
                                                                                                     : Fungus::None;
}

inline void Grower::growCover(const Site& s, double light, Cover& out, bool& alive)
{
    const uint32_t now = led_.season;
    const bool flower = s.layer == biome::Flowers;
    const bool wetKind = s.base.moisture > 0.65 || (s.source == biome::Source::Woods && s.kind == woods::Reeds);
    // Seasons of continuous drought a plant survives: grasses and shrubs hold out longer than
    // flowers, wet sites longer than dry ones.
    const int base = flower ? 1 + int(3 * detail::chance(s.id, 0x746F6C21ull))
                   : s.layer == biome::Understory ? 4 + int(10 * detail::chance(s.id, 0x746F6C21ull))
                                                  : 2 + int(10 * detail::chance(s.id, 0x746F6C21ull));
    uint64_t id = s.id;
    uint16_t gen = 0;
    int gone = -1, dryRun = 0, wetRun = 0, burnt = -1000, recruited = -1000;
    for (uint32_t season = 0; season <= now; ++season)
    {
        if (gone < 0)
            if (auto r = removedAt_.find(id); r != removedAt_.end() && r->second == season)
                gone = int(season);
        for (size_t di : bySeason_[season])
        {
            const Disturbance& d = led_.disturbances[di];
            if (gone >= 0 || !covers(d, s.at.x, s.at.y))
                continue;
            const double roll = detail::chance(id ^ (uint64_t(di) << 20), 0x636F7665ull);
            if (d.kind == Disturb::Burn && roll < 0.4 + 0.6 * d.intensity)
                gone = int(season), burnt = int(season);
            else if (d.kind == Disturb::Flood && !wetKind && roll < d.intensity * 0.8)
                gone = int(season);
            else if (d.kind == Disturb::Clear)
                gone = int(season);
        }
        if (season == now)
            break;
        const double weather = weatherMoisture(season);
        dryRun = weather <= -0.25 ? dryRun + 1 : 0;
        wetRun = weather > -0.15 ? wetRun + 1 : 0;
        if (gone < 0)
        {
            const int hold = base + int(std::lround(4 * s.base.moisture)) + (wetKind ? 2 : 0);
            if (dryRun > hold)
                gone = int(season); // Lost to the drought: this plant never comes back.
        }
        else if (wetRun >= 2 && int(season) - gone >= 3 + int(3 * detail::chance(id, 0x72656372ull)))
        {
            // Recolonised from seed once rain returns: a new plant with a new id.
            gen = uint16_t(gen + 1), id = detail::recruitId(s.id, gen), gone = -1, recruited = int(season);
        }
    }
    alive = gone < 0;
    out.id = id, out.site = s.id, out.generation = gen, out.layer = s.layer, out.clump = s.kind;
    out.x = s.at.x, out.y = s.at.y, out.z = s.at.z, out.yaw = s.at.yaw;
    const double weather = weatherMoisture(now);
    const double moistNow = s.base.moisture + lt_[now] + weather;
    const int quarter = int(now % kSeasonsPerYear);
    out.dry = weather < -0.15 || (quarter == 1 && moistNow < 0.3) || s.variant != 0;
    // Grazing crops what it covers and recovers over six seasons.
    double crop = 1;
    for (const Disturbance& d : led_.disturbances)
        if (d.kind == Disturb::Graze && d.season <= now && now - d.season < 6 && covers(d, s.at.x, s.at.y))
            crop = std::min(crop, 1 - d.intensity * (1 - double(now - d.season) / 6));
    crop = std::max(crop, 0.3);
    out.grazed = crop < 0.95;
    const double vigour = 0.75 + 0.35 * genfield::detail::clamp01(moistNow);
    out.scale = std::max(0.15, s.at.scale[0] * crop * vigour);
    const bool fresh = gen > 0 && int(now) - recruited < 4;
    if (fresh)
        out.scale *= 0.6;
    // Kinds (P11, P13, P14).
    if (flower)
    {
        static const CoverKind petals[] = {CoverKind::BroadFlower, CoverKind::FlowerSpike, CoverKind::BellCluster, CoverKind::LowBlossom};
        // One petal shape per flower family: a stand-sized cell, so a drift reads as one plant.
        const uint64_t fam = genfield::key(f_, detail::kFlowerFamily, int64_t(std::floor(s.at.x / 600)), int64_t(std::floor(s.at.y / 600)));
        out.kind = quarter == 2 ? CoverKind::SeedPod : petals[genfield::mix(fam ^ s.kind) % 4];
        out.showing = quarter <= 2 && !out.grazed;
    }
    else if (s.layer == biome::Grass)
    {
        switch (meadow::Clump(s.kind))
        {
        case meadow::FineGrass: out.kind = CoverKind::Turf; break;
        case meadow::ArchedGrass: out.kind = crop < 0.7 ? CoverKind::Turf : CoverKind::Bunchgrass; break;
        case meadow::BroadGrass: out.kind = s.base.moisture > 0.62 ? CoverKind::Sedge : CoverKind::Turf; break;
        default: out.kind = quarter >= 1 && quarter <= 2 && crop > 0.7 ? CoverKind::SeedHeads : CoverKind::Bunchgrass; break;
        }
        if (weather < -0.25 && out.kind != CoverKind::Sedge)
            out.kind = CoverKind::DryStalks;
    }
    else if (s.source == biome::Source::Woods && s.kind == woods::Reeds)
        out.kind = s.base.moisture > 0.6 ? CoverKind::Reeds : CoverKind::Sedge;
    else
        out.kind = understoreyFor(s.base.moisture + lt_[now], light);
    out.leaf = burnt >= int(now) - 2 ? Leaf::Ash
             : fresh ? Leaf::FreshGrowth
             : out.dry ? Leaf::DroughtBrown
             : quarter == 0 ? Leaf::FreshGrowth : quarter == 1 ? Leaf::SummerLeaf : quarter == 2 ? Leaf::Autumn : Leaf::Frost;
}

inline const Grower::Standing& Grower::standing(genfield::PatchId p)
{
    const detail::Key k = detail::keyOf(p);
    if (auto it = standing_.find(k); it != standing_.end())
        return it->second;
    Standing out;
    const Grown& g = grown(p);
    out.logFits.assign(g.trees.size(), false);
    if (!inBounds(p))
        return standing_.emplace(k, std::move(out)).first->second;
    const int foundB = foundingBiome(p);
    const woods::Preset wp = biome::woodsPreset(reg_.biomes[size_t(foundB)].preset);

    // A fallen tree's log, if it could lie there: along its fall yaw, from its base.
    auto logBody = [&](const Tree& t, const Site& s, biome::Solid& solid) {
        const double radius = std::max(10.0, s.solid ? s.body.body.ex : woods::shape(woods::FallenLog).trunkRadius * 0.6);
        const double half = std::clamp(t.height * 0.35, 120.0, 210.0);
        const double a = t.yaw * detail::kPi / 180;
        const double cx = t.x + genfield::dm::cos(a) * half, cy = t.y + genfield::dm::sin(a) * half;
        const double cz = genfield::surfaceHeight(f_, cx, cy) + radius - 4;
        solid.id = t.id, solid.layer = biome::Deadwood, solid.owner = p;
        solid.footprint = {true, cx, cy, 0, half, radius, t.yaw};
        solid.body = {biome::Body::Box, cx, cy, cz, t.yaw, half, radius, radius};
    };
    // Candidate logs in a 3 x 3 neighbourhood, for rank checks against each other.
    struct Candidate
    {
        biome::Solid solid;
        biome::Footprint base; // The trunk's foot: a log starts there, a stump stays there.
        genfield::PatchId owner;
        size_t index;
    };
    auto candidatesIn = [&](genfield::PatchId q, std::vector<Candidate>& into) {
        if (!inBounds(q))
            return;
        const Grown& gq = grown(q);
        for (size_t i = 0; i < gq.trees.size(); ++i)
        {
            const Tree& t = gq.trees[i];
            if (t.stage == Stage::RottingLog && !t.deadwoodSite)
            {
                Candidate c;
                logBody(t, gq.sites[gq.treeSite[i]], c.solid);
                c.base = biome::detail::circle(t.x, t.y, c.solid.footprint.halfWidth);
                c.owner = q, c.index = i;
                into.push_back(c);
            }
        }
    };
    // Solids present now that are not fallen-tree logs: rocks, trunks, snags, founding deadwood.
    auto fixedSolidsIn = [&](genfield::PatchId q, std::vector<biome::Solid>& into) {
        if (!inBounds(q))
            return;
        const Grown& gq = grown(q);
        for (size_t r : gq.rocks)
            if (gq.sites[r].solid)
                into.push_back(gq.sites[r].body);
        for (size_t i = 0; i < gq.trees.size(); ++i)
        {
            const Tree& t = gq.trees[i];
            const Site& s = gq.sites[gq.treeSite[i]];
            if (!s.solid)
                continue;
            const bool upright = t.stage == Stage::Adult || t.stage == Stage::OldCrown || t.stage == Stage::DeadCrown ||
                                 t.stage == Stage::CharredSnag || t.stage == Stage::HollowSnag;
            const bool lying = t.stage == Stage::RottingLog || t.stage == Stage::NurseStump;
            if (upright || (lying && (t.deadwoodSite || t.stage == Stage::NurseStump)))
            {
                biome::Solid b = s.body;
                b.id = t.id;
                into.push_back(b);
            }
        }
    };
    std::vector<Candidate> nearby;
    std::vector<biome::Solid> fixed;
    for (int64_t j = -1; j <= 1; ++j)
        for (int64_t i = -1; i <= 1; ++i)
        {
            candidatesIn({p.x + i, p.y + j}, nearby);
            fixedSolidsIn({p.x + i, p.y + j}, fixed);
        }
    auto fits = [&](const Candidate& c) {
        const biome::Footprint& fp = c.solid.footprint;
        const double a = fp.yaw * detail::kPi / 180;
        for (int step = -4; step <= 4; ++step)
        {
            const double x = fp.x + genfield::dm::cos(a) * fp.halfLength * step / 4, y = fp.y + genfield::dm::sin(a) * fp.halfLength * step / 4;
            if (!woods::detail::clearOfRoutes(f_, wp, x, y, 80) || genfield::sample(f_, x, y).nz < 0.88)
                return false;
            for (const biome::Override& o : set_.overrides)
                if (o.solids && biome::detail::toSegment(f_, o, x, y) < o.halfWidth + fp.halfWidth)
                    return false;
        }
        for (const biome::Solid& o : fixed)
            if (o.id != c.solid.id && biome::detail::overlaps(fp, o.footprint, biome::detail::kSolidGap))
                return false;
        for (const Candidate& o : nearby)
        {
            if (o.solid.id == c.solid.id)
                continue;
            // Lower ids lie first; every other fallen tree keeps at least its foot.
            if (o.solid.id < c.solid.id && biome::detail::overlaps(fp, o.solid.footprint, biome::detail::kSolidGap))
                return false;
            if (biome::detail::overlaps(fp, o.base, biome::detail::kSolidGap))
                return false;
        }
        return true;
    };
    for (const Candidate& c : nearby)
        if (c.owner == p)
            out.logFits[c.index] = fits(c);

    // Every solid this patch owns now, in rank order.
    for (size_t r : g.rocks)
        if (g.sites[r].solid)
            out.solids.push_back(g.sites[r].body);
    for (size_t i = 0; i < g.trees.size(); ++i)
    {
        const Tree& t = g.trees[i];
        const Site& s = g.sites[g.treeSite[i]];
        biome::Solid b = s.body;
        b.id = t.id;
        switch (t.stage)
        {
        case Stage::Adult:
        case Stage::OldCrown:
            if (s.solid)
                out.solids.push_back(b);
            break;
        case Stage::DeadCrown:
        case Stage::CharredSnag:
        case Stage::HollowSnag:
            if (s.solid)
            {
                // The snag stands to about half the tree; its capsule follows it down.
                const double snag = std::max(t.height * 0.45, 2 * b.body.ex);
                b.body.ez = std::min(b.body.ez, std::max(b.body.ex, snag / 2));
                b.body.z = s.at.z + b.body.ez - 10;
                out.solids.push_back(b);
            }
            break;
        case Stage::RottingLog:
            if (t.deadwoodSite)
            {
                if (s.solid)
                    out.solids.push_back(b);
            }
            else if (out.logFits[i])
            {
                biome::Solid log;
                logBody(t, s, log);
                out.solids.push_back(log);
            }
            else if (s.solid)
            {
                b.body.ez = std::max(b.body.ex, 25.0), b.body.z = s.at.z + b.body.ez - 10;
                out.solids.push_back(b);
            }
            break;
        case Stage::NurseStump:
            if (s.solid)
            {
                if (!t.deadwoodSite)
                    b.body.ez = std::max(b.body.ex, 25.0), b.body.z = s.at.z + b.body.ez - 10;
                if (b.body.kind == biome::Body::Capsule || t.deadwoodSite)
                    out.solids.push_back(b);
            }
            break;
        default:
            break;
        }
    }
    std::sort(out.solids.begin(), out.solids.end(), [](const biome::Solid& a, const biome::Solid& b) { return detail::outranks(a, b); });
    return standing_.emplace(k, std::move(out)).first->second;
}

inline PatchLife Grower::grow(genfield::PatchId p)
{
    PatchLife out;
    out.patch = p;
    out.season = led_.season;
    if (!error_.empty())
        return out.error = error_, out;
    if (!inBounds(p))
        return out.error = "patch outside the succession bounds", out;
    const biome::PatchPlan& plan = founding(p);
    if (!plan.ok())
        return out.error = plan.error, out;
    out.founding = foundingBiome(p);
    out.biome = biomeAt(p, led_.season);
    const Grown& g = grown(p);
    const Standing& st = standing(p);
    out.solids = st.solids;

    // Solids around the patch: ground cover keeps clear of them, as BiomeRecipes does.
    std::vector<const biome::Solid*> around;
    for (int64_t j = -1; j <= 1; ++j)
        for (int64_t i = -1; i <= 1; ++i)
            if (const genfield::PatchId q{p.x + i, p.y + j}; inBounds(q))
                for (const biome::Solid& s : standing(q).solids)
                    around.push_back(&s);
    auto underSolid = [&](double x, double y) {
        for (const biome::Solid* s : around)
            if (biome::detail::distance(s->footprint, x, y) < biome::detail::kCoverClearance)
                return true;
        return false;
    };

    std::map<std::string, Batch> batches;
    auto add = [&](biome::Layer layer, biome::Source source, uint8_t kind, uint8_t variant, Look look, const biome::Placed& at) {
        static const char* clumps[] = {"FineGrass", "ArchedGrass", "BroadGrass", "SeedGrass", "WhiteFlowers", "YellowFlowers"};
        static const char* kinds[] = {"YoungFir", "MatureFir", "OldFir", "LeaningFir", "RoundBroadleaf", "TallBroadleaf", "Shrub", "Reeds", "Stump", "FallenLog"};
        static const char* tints[] = {"Summer", "Autumn", "Snow"};
        std::string name = std::string(biome::layerName(layer)) + ".";
        if (source == biome::Source::Meadow)
            name += std::string(clumps[kind]) + (layer == biome::Grass ? (variant ? ".Dry" : ".Lush") : "");
        else
            name += std::string(kinds[kind]) + "." + tints[variant];
        name += detail::lookName(look);
        Batch& b = batches[name];
        if (b.name.empty())
            b.name = name, b.layer = layer, b.source = source, b.kind = kind, b.variant = variant, b.look = look;
        b.items.push_back(at);
    };

    // Trees and deadwood.
    for (size_t i = 0; i < g.trees.size(); ++i)
    {
        const Tree& t = g.trees[i];
        ++out.sites;
        if (t.stage == Stage::Gone)
        {
            out.gone += !t.deadwoodSite;
            continue;
        }
        out.trees.push_back(t);
        const Site& s = g.sites[g.treeSite[i]];
        const Family& f = reg_.families[t.family];
        woods::Kind kind = t.deadwoodSite ? woods::Kind(s.kind) : detail::treeKind(t, f);
        if (t.stage == Stage::NurseStump)
            kind = woods::Stump;
        if (t.stage == Stage::RottingLog && !t.deadwoodSite)
        {
            if (st.logFits[i])
                ++out.logs;
            else
                kind = woods::Stump, ++out.stumpsForLogs;
        }
        const woods::Shape& sh = woods::shape(kind);
        biome::Placed at{t.id, t.x, t.y, t.z, t.yaw, {1, 1, 1}};
        Look look = Look::Living;
        biome::Layer layer = biome::Trees;
        if (living(t.stage))
        {
            if (t.stage <= Stage::Sapling || t.stage == Stage::Resprout)
                layer = biome::Understory;
            const double xy = sh.crownRadius > 0 ? t.crownRadius / sh.crownRadius : 1;
            at.scale[0] = at.scale[1] = std::clamp(xy, 0.05, 3.0);
            at.scale[2] = std::clamp(t.height / sh.height, 0.05, 3.0);
            look = t.leaf == Leaf::DroughtBrown ? Look::Dry : t.leaf == Leaf::FreshGrowth ? Look::Fresh : t.leaf == Leaf::Ash ? Look::Charred : Look::Living;
        }
        else
        {
            layer = biome::Deadwood;
            const double trunk = s.solid ? s.body.body.ex : 15;
            if (kind == woods::FallenLog && !t.deadwoodSite)
            {
                const biome::Solid* log = nullptr;
                for (const biome::Solid& so : st.solids)
                    if (so.id == t.id)
                        log = &so;
                const double half = log ? log->footprint.halfLength : 150;
                at.x = log ? log->footprint.x : t.x, at.y = log ? log->footprint.y : t.y;
                at.z = genfield::surfaceHeight(f_, at.x, at.y);
                at.scale[0] = at.scale[1] = at.scale[2] = std::clamp(2 * half / sh.height, 0.3, 2.0);
            }
            else if (t.deadwoodSite)
                at.scale[0] = at.scale[1] = at.scale[2] = s.at.scale[0];
            else
            {
                const bool snag = t.stage == Stage::DeadCrown || t.stage == Stage::CharredSnag || t.stage == Stage::HollowSnag;
                at.scale[0] = at.scale[1] = std::clamp(trunk / sh.trunkRadius, 0.3, 2.0);
                at.scale[2] = snag ? std::clamp(t.height * 0.45 / sh.height, 1.0, 20.0) : 1.0;
            }
            look = t.stage == Stage::CharredSnag || t.cause == Cause::Burn ? Look::Charred : t.fungus != Fungus::None ? Look::Fungal : Look::Dead;
        }
        add(layer, biome::Source::Woods, uint8_t(kind), uint8_t(detail::tintFor(t.leaf)), look, at);
    }

    // Ground cover, kept clear of whatever solid stands now.
    out.lost = g.lost;
    for (const Cover& c : g.cover)
    {
        if (underSolid(c.x, c.y))
            continue;
        out.cover.push_back(c);
        if (!c.showing)
            continue;
        biome::Placed at{c.id, c.x, c.y, c.z, c.yaw, {c.scale, c.scale, c.scale}};
        const Look look = c.leaf == Leaf::Ash ? Look::Charred : c.grazed ? Look::Grazed : c.leaf == Leaf::FreshGrowth ? Look::Fresh : Look::Living;
        if (c.layer == biome::Understory)
        {
            const bool reeds = c.kind == CoverKind::Reeds || c.kind == CoverKind::Sedge;
            add(biome::Understory, biome::Source::Woods, uint8_t(reeds ? woods::Reeds : woods::Shrub),
                uint8_t(c.dry ? woods::Tint::Autumn : woods::Tint::Summer), c.dry ? Look::Dry : look, at);
        }
        else
            add(c.layer, biome::Source::Meadow, c.clump, uint8_t(c.layer == biome::Grass && c.dry), look, at);
    }
    // Rocks and stones pass through unchanged.
    for (size_t r : g.rocks)
    {
        const Site& s = g.sites[r];
        Batch& b = batches["~" + std::string(biome::layerName(s.layer)) + std::to_string(int(s.kind)) + "." + std::to_string(int(s.variant))];
        if (b.name.empty())
        {
            static const char* shapes[] = {"Pebble", "Cobble", "Slab", "Boulder", "Ledge"};
            static const char* minerals[] = {"Granite", "Sandstone", "Slate"};
            b.name = std::string(biome::layerName(s.layer)) + "." + shapes[s.kind % 5] + "." + minerals[s.variant & 3] +
                     ((s.variant & 4) ? ".Worn" : ".Fresh") + ((s.variant & 8) ? ".Moss" : "");
            b.layer = s.layer, b.source = s.source, b.kind = s.kind, b.variant = s.variant;
        }
        b.items.push_back(s.at);
    }
    for (auto& [name, b] : batches)
        out.batches.push_back(std::move(b));
    std::sort(out.batches.begin(), out.batches.end(), [](const Batch& a, const Batch& b) { return a.name < b.name; });

    // Shelter: the share of a 25 cm grid under any living crown standing in or beside the patch.
    std::vector<const Tree*> crowns;
    for (int64_t j = -1; j <= 1; ++j)
        for (int64_t i = -1; i <= 1; ++i)
            if (const genfield::PatchId q{p.x + i, p.y + j}; inBounds(q))
                for (const Tree& t : grown(q).trees)
                    if ((t.stage == Stage::Adult || t.stage == Stage::OldCrown || t.stage == Stage::Sapling) && !t.deadwoodSite)
                        crowns.push_back(&t);
    const genfield::Layout& l = f_.layout;
    int covered = 0, all = 0;
    for (double gy = 12.5; gy < l.patchSize; gy += 25)
        for (double gx = 12.5; gx < l.patchSize; gx += 25)
        {
            const double x = l.originX + double(p.x) * l.patchSize + gx, y = l.originY + double(p.y) * l.patchSize + gy;
            ++all;
            for (const Tree* t : crowns)
                if (detail::length(t->x - x, t->y - y) < t->crownRadius)
                {
                    ++covered;
                    break;
                }
        }
    out.shelter = all ? double(covered) / all : 0;

    // Drifting particles (P20): small local emitters only during the relevant stage and season.
    const int quarter = int(led_.season % kSeasonsPerYear);
    double sum[size_t(DriftKind::Count)] = {}, sx[size_t(DriftKind::Count)] = {}, sy[size_t(DriftKind::Count)] = {};
    auto emit = [&](DriftKind k, double x, double y, double rate) {
        sum[size_t(k)] += rate, sx[size_t(k)] += x * rate, sy[size_t(k)] += y * rate;
    };
    for (const Tree& t : out.trees)
    {
        if (t.leaf == Leaf::Autumn && living(t.stage) && t.stage >= Stage::Adult)
            emit(DriftKind::FallingLeaves, t.x, t.y, 0.5);
        if (t.fungus != Fungus::None)
            emit(DriftKind::Spores, t.x, t.y, 0.2);
        if (quarter == 0 && living(t.stage) && t.stage >= Stage::Adult && reg_.families[t.family].deciduous)
            emit(DriftKind::BlossomFragments, t.x, t.y, 0.15);
    }
    for (const Cover& c : out.cover)
    {
        if (c.layer == biome::Flowers && c.showing && quarter <= 1)
            emit(DriftKind::Pollen, c.x, c.y, 0.02);
        if (c.kind == CoverKind::SeedHeads || c.kind == CoverKind::SeedPod)
            emit(DriftKind::DriftingSeed, c.x, c.y, 0.01);
    }
    for (size_t k = 0; k < size_t(DriftKind::Count); ++k)
        if (sum[k] > 0)
            out.drift.push_back({DriftKind(k), sx[k] / sum[k], sy[k] / sum[k], std::min(sum[k], 12.0)});
    out.registry = regDigest_;
    return out;
}

// What a bite at (x, y) would do, judged against grown patches (the server's latest build) and the
// ledger as it is now. Plants the ledger already removed are never eaten twice.
inline GrazeResult grazeAt(const genfield::Field& f, const Ledger& l, const std::vector<const PatchLife*>& lives, double x, double y)
{
    GrazeResult out;
    out.x = x, out.y = y;
    if (!std::isfinite(x) || !std::isfinite(y))
        return out.reason = "not a place", out;
    const genfield::PatchId p = genfield::patchAt(f, x, y);
    bool inside = false;
    for (const PatchLife* life : lives)
        inside |= life && life->ok() && life->patch == p;
    if (!inside)
        return out.reason = "outside the living surface", out;
    if (genfield::sample(f, x, y).path > 0.55)
        return out.reason = "on the trail: nothing grows there", out;
    for (const Disturbance& d : l.disturbances)
        if (d.kind == Disturb::Graze && d.season == l.season && detail::length(d.x - x, d.y - y) < d.radius)
            return out.reason = "already grazed here this season", out;
    // The nearest edible plant within reach: a flower clump or a seedling is eaten for good; grass
    // is only cropped.
    double best = kGrazeReach, grass = kGrazeReach;
    for (const PatchLife* life : lives)
    {
        if (!life || !life->ok())
            continue;
        const streaming::TileKey tile{life->patch.x, life->patch.y};
        const std::vector<uint64_t> gone = l.removed.removed(tile);
        auto eatenAlready = [&](uint64_t id) { return std::binary_search(gone.begin(), gone.end(), id); };
        for (const Cover& c : life->cover)
        {
            const double dist = detail::length(c.x - x, c.y - y);
            if (dist >= kGrazeReach)
                continue;
            if (c.layer == biome::Flowers && c.showing && dist < best && !eatenAlready(c.id))
                best = dist, out.eaten = c.id, out.tile = tile;
            else if (c.layer == biome::Grass)
                grass = std::min(grass, dist);
        }
        for (const Tree& t : life->trees)
        {
            const double dist = detail::length(t.x - x, t.y - y);
            if (t.stage == Stage::Seedling && dist < best && !eatenAlready(t.id))
                best = dist, out.eaten = t.id, out.tile = tile;
        }
    }
    if (!out.eaten && grass >= kGrazeReach)
        return out.reason = "nothing edible within reach", out;
    out.accepted = true;
    return out;
}

inline GrazeResult Grower::graze(double x, double y)
{
    if (!error_.empty())
    {
        GrazeResult refused;
        refused.reason = error_;
        return refused;
    }
    const genfield::PatchId p = genfield::patchAt(f_, x, y);
    std::vector<PatchLife> lives;
    for (int64_t j = -1; j <= 1; ++j)
        for (int64_t i = -1; i <= 1; ++i)
            if (const genfield::PatchId q{p.x + i, p.y + j}; inBounds(q))
                lives.push_back(grow(q));
    std::vector<const PatchLife*> refs;
    for (const PatchLife& life : lives)
        refs.push_back(&life);
    return grazeAt(f_, led_, refs, x, y);
}

} // namespace succession

GENFIELD_EXACT_END
