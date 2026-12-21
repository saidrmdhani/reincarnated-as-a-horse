#pragma once
// Shallows (#39): marsh plants, mangrove fringes and reef shallows on TidalCoast's coast.
//
// Plain C++20 with no Unreal types, so every rule is tested offline (Tools/Shallows/build.sh).
//
// What it places  Fifteen kinds from three kits: P08 fan, feather and leaning coastal palms and
//                 mangroves; P15 rush, cattail, reed plume, water lily, floating leaf and duckweed;
//                 P16 seagrass, ribbon kelp, branching algae, reef fans and sponge colonies.
// From what       coast::Ground's readings only: salinity, depth, exposure, wave energy and the
//                 water's own current, plus light at the bed (from depth and clarity) and warmth
//                 (the site's climate, warmed in the sheltered lagoon and cooled by the river).
// Identity        Every colony's id comes from (seed, size class, lattice cell). Its position,
//                 kind and size are pure functions of that id and the habitat, never of the tide
//                 step, the order patches are planned in or what was planned before, so a patch
//                 planned again on a revisit gives exactly the same colonies.
// Anchoring       Rooted colonies stand on the built ground (coast::Ground::builtHeight) and never
//                 move. Floating ones ride the water's level when wet and rest on the mud when dry.
// Life            An uninhabited seed has no colonies at all; a barren patch has none inside it.
// Overdraw        Every triangle uses the opaque Paint material, so the shallows add no translucent
//                 layer over TidalCoast's one water sheet. Dense reeds are capped by their 75 cm
//                 lattice (at most 2 colonies and 16 stems a square metre, tested) and become one
//                 spike each beyond the near ring.
#include "Features/GenerationField/DetMath.h"
#include "Features/GenerationField/Field.h"
#include "Features/TidalCoast/TidalCoast.h"
#include "Foundation/LowPoly.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

GENFIELD_EXACT_BEGIN

namespace shallows
{
inline constexpr uint32_t kVersion = 1;
inline constexpr double kFastCurrent = 25; // cm/s: water this fast stays open.
inline constexpr double kRouteClearLarge = 320, kRouteClearReeds = 150; // cm either side of a riding route.
inline constexpr int kMaxReedStemsPerSquareMetre = 16;
inline constexpr int kMaxReedClumpsPerSquareMetre = 2; // In each 1 m cell of the world grid.

enum class Kind : uint8_t
{
    FanPalm,
    FeatherPalm,
    LeaningPalm,
    Mangrove,
    Rush,
    Cattail,
    ReedPlume,
    WaterLily,
    RibbonKelp,
    ReefFan,
    SpongeColony,
    Duckweed,
    FloatingLeaf,
    Seagrass,
    BranchingAlgae,
    Count
};
inline constexpr int kKinds = int(Kind::Count);

enum class Class : uint8_t
{
    Large,  // Palms and mangroves: trunks with collision.
    Medium, // Reeds, cattails, lilies, kelp, fans and sponges.
    Small,  // Duckweed, floating leaves, seagrass and algae.
};
inline constexpr int kClasses = 3;
inline constexpr double kSpacing[kClasses] = {260, 75, 45};

enum class Anchor : uint8_t
{
    Rooted,
    Floating,
};

inline constexpr uint32_t zoneBit(coast::Zone z) { return 1u << unsigned(z); }
template <class... Z>
constexpr uint32_t zones(Z... z) { return (zoneBit(z) | ...); }

// A kind's niche. Windows are hard: a habitat outside one gives the kind no chance at all, so the
// rules the tests check (a fast channel stays open, nothing salt-intolerant in the sea) are exact.
struct Niche
{
    const char* name;
    const char* code; // Inventory row.
    Class size;
    Anchor anchor;
    bool emergent;   // Stands up out of the water or ground: what makes a silhouette.
    double density;  // Chance in a perfect habitat.
    double salt0, salt1, warm0, warm1;
    double depth0, depth1; // Water depth at mean sea level (or the own water's), cm; negative is above it.
    double maxExposure;    // Share of the spring-neap window out of the water.
    double maxCurrent, wave0, wave1, minLight;
    bool alwaysWet;        // Needs water at the lowest spring tide.
    bool dryAtSprings;     // Needs dry ground at the highest spring tide.
    uint32_t zoneMask;     // 0: any zone.
    double height, radius; // At size 1, cm.
};

namespace detail
{
using coast::Zone;
inline constexpr uint32_t kSand = zones(Zone::Seabed, Zone::Shoal, Zone::Lagoon, Zone::TidalFlat, Zone::Beach, Zone::Estuary, Zone::Inlet,
                                        Zone::Distributary, Zone::Mudflat);
inline constexpr uint32_t kHard = zones(Zone::Rock, Zone::Shelf, Zone::RockPool, Zone::Reef, Zone::Stack, Zone::Inlet);
inline constexpr uint32_t kFringe = zones(Zone::Lagoon, Zone::TidalFlat, Zone::SaltMarsh, Zone::Mudflat, Zone::Beach, Zone::Spit, Zone::Creek,
                                          Zone::Distributary, Zone::Estuary);
inline constexpr uint32_t kMarsh = zones(Zone::SaltMarsh, Zone::Mudflat, Zone::Creek, Zone::Estuary, Zone::River, Zone::Distributary,
                                         Zone::SpringPool, Zone::Land, Zone::Beach, Zone::TidalFlat, Zone::Lagoon);
inline constexpr uint32_t kStill = zones(Zone::SpringPool, Zone::River, Zone::Estuary, Zone::Creek, Zone::SaltMarsh);
inline constexpr uint32_t kShore = zones(Zone::Dune, Zone::Spit, Zone::Beach, Zone::TidalFlat);
inline constexpr uint32_t kReefFloor = zones(Zone::Reef, Zone::Seabed, Zone::Shoal, Zone::Inlet, Zone::Rock);
} // namespace detail

// clang-format off
inline const std::array<Niche, kKinds>& niches()
{
    using namespace detail;
    static const std::array<Niche, kKinds> table = {{
        // name             code   size           anchor            emerg dens  salt      warm      depth        expo  curr  wave      light wet    dry    zones                                   h     r
        {"fan palm",        "P08", Class::Large,  Anchor::Rooted,   true, 0.85, 0,   0.45, 0.5,  1,   -400, -60,  1,    999,  0,   1,   0,    false, true,  zones(Zone::Land, Zone::Dune),          480,  150},
        {"feather palm",    "P08", Class::Large,  Anchor::Rooted,   true, 0.6,  0,   1,    0.55, 1,   -420, -105, 1,    999,  0,   1,   0,    false, true,  zones(Zone::Dune, Zone::Spit),          700,  190},
        {"leaning palm",    "P08", Class::Large,  Anchor::Rooted,   true, 0.85, 0,   1,    0.55, 1,   -135, -82,  1,    999,  0,   1,   0,    false, true,  kShore,                                 600,  190},
        {"mangrove",        "P08", Class::Large,  Anchor::Rooted,   true, 0.95, 0.4, 1,    0.62, 1,   -80,  58,   1,    45,   0,   0.4, 0,    false, false, kFringe,                                380,  170},
        {"rush",            "P15", Class::Medium, Anchor::Rooted,   true, 0.6,  0,   0.82, 0,    0.8, -95,  12,   1,    18,   0,   0.3, 0,    false, false, kMarsh,                                 75,   26},
        {"cattail",         "P15", Class::Medium, Anchor::Rooted,   true, 0.65, 0,   0.42, 0,    0.75,-20,  40,   1,    15,   0,   0.2, 0,    false, false, kMarsh,                                 175,  30},
        {"reed plume",      "P15", Class::Medium, Anchor::Rooted,   true, 0.65, 0,   0.62, 0,    0.68,-70,  28,   1,    18,   0,   0.25,0,    false, false, kMarsh,                                 230,  30},
        {"water lily",      "P15", Class::Medium, Anchor::Floating, false,0.7,  0,   0.15, 0.2,  1,   25,   400,  0,    8,    0,   0.1, 0,    true,  false, kStill,                                 6,    38},
        {"ribbon kelp",     "P16", Class::Medium, Anchor::Rooted,   true, 0.75, 0.85,1,    0,    0.58, 40,  999,  0.08, 999,  0.25,1,   0.15, true,  false, kReefFloor,                             260,  30},
        {"reef fan",        "P16", Class::Medium, Anchor::Rooted,   true, 0.85, 0.9, 1,    0.6,  1,   10,   999,  0.05, 999,  0,   1,   0.4,  true,  false, kReefFloor,                             85,   34},
        {"sponge colony",   "P16", Class::Medium, Anchor::Rooted,   false,0.4,  0.85,1,    0,    1,   30,   999,  0.05, 999,  0,   1,   0.1,  true,  false, kReefFloor | zoneBit(Zone::Shelf),      45,   30},
        {"duckweed",        "P15", Class::Small,  Anchor::Floating, false,0.85, 0,   0.12, 0.25, 1,   3,    400,  0,    4,    0,   0.05,0,    true,  false, kStill,                                 1,    24},
        {"floating leaf",   "P15", Class::Small,  Anchor::Floating, false,0.55, 0,   0.3,  0,    1,   10,   400,  0,    12,   0,   0.15,0,    true,  false, kStill,                                 2,    20},
        {"seagrass",        "P16", Class::Small,  Anchor::Rooted,   false,0.6,  0.6, 1,    0,    1,   12,   230,  0.35, 60,   0,   0.7, 0.3,  false, false, kSand,                                  35,   14},
        {"branching algae", "P16", Class::Small,  Anchor::Rooted,   false,0.6,  0.5, 1,    0,    1,   -60,  999,  0.65, 999,  0,   1,   0.2,  false, false, kHard,                                  24,   12},
    }};
    return table;
}
// clang-format on
// The table is in Kind's order (tested).
inline const Niche& niche(Kind k) { return niches()[size_t(k)]; }
inline const char* name(Kind k) { return niche(k).name; }
inline bool isReed(Kind k) { return k == Kind::Rush || k == Kind::Cattail || k == Kind::ReedPlume; }
inline bool isTropical(Kind k) { return niche(k).size == Class::Large; }
inline bool hasTrunk(Kind k) { return niche(k).size == Class::Large; }

inline std::vector<Kind> kindsOf(Class c)
{
    std::vector<Kind> out;
    for (int k = 0; k < kKinds; ++k)
        if (niches()[size_t(k)].size == c)
            out.push_back(Kind(k));
    return out;
}

// ------------------------------------------------------------------------------------------------
// Inputs every peer derives from the same replicated values.

struct Climate
{
    double warmth = 0.6; // 0 cold, 1 hot: the site's air. The authored coast is warm temperate.
    double light = 1;    // Surface light, 0-1.
    std::string source = "authored";
};

// Warmth from a planet cell's temperature in degrees Celsius.
inline double warmthOf(double celsius) { return genfield::detail::clamp01((celsius - 4) / 26); }

struct Life
{
    bool inhabited = true;  // False: a seed with no life at all. Nothing grows.
    double vigour = 1;      // 0-1: thins every kind evenly.
    std::vector<std::pair<int, int>> barren; // Patches (x, y) with nothing living.
    bool isBarren(int px, int py) const
    {
        return std::find(barren.begin(), barren.end(), std::pair<int, int>{px, py}) != barren.end();
    }
};

struct Settings
{
    uint64_t seed = 73;
    Climate climate;
    Life life;
};

// ------------------------------------------------------------------------------------------------
// The habitat at a point: long-term, never the tide now.

struct Habitat
{
    coast::Zone zone = coast::Zone::Land;
    double ground = 0;      // Built ground, world Z.
    double depth = 0;       // At mean sea level (or the own water's level), cm; negative above it.
    double depthLow = 0;    // At the lowest spring tide.
    double depthHigh = 0;   // At the highest spring tide.
    double exposure = 1;    // Share of the spring-neap window out of the water.
    double salinity = 0;    // Mean of the spring low and spring high readings.
    double current = 0;     // cm/s, the fastest of the river's flow and the tidal stream.
    double wave = 0;        // Largest wave energy.
    double light = 1;       // At the bed.
    double warmth = 0.5;
    bool freshNear = false; // Fresh water (river or spring) within 3 m.
    bool reached = true;    // Water reaches it at spring high water, or fresh water is near.
};

namespace detail
{
using genfield::detail::clamp01;
using genfield::detail::smoothstep;

inline double localWarmth(coast::Zone z)
{
    switch (z)
    {
    case Zone::Lagoon:
    case Zone::Reef:
    case Zone::Spit:
    case Zone::TidalFlat:
    case Zone::Shoal:
        return 0.22; // Shallow, sheltered, sunlit water warms.
    case Zone::SaltMarsh:
    case Zone::Mudflat:
    case Zone::Creek:
    case Zone::Estuary:
    case Zone::River:
    case Zone::Distributary:
    case Zone::SpringPool:
        return -0.22; // The river's cold water.
    default:
        return 0;
    }
}

inline bool headlandWater(const coast::Ground& g, coast::Zone z, double x, double y)
{
    // The rocky headland's exposed water runs colder than the sheltered bay.
    if (z == Zone::Land || z == Zone::Dune || z == Zone::Ramp)
        return false;
    return z == Zone::Rock || z == Zone::Shelf || z == Zone::Stack || z == Zone::Inlet || z == Zone::RockPool || g.canonQ(x, y) < -450;
}

inline bool tidalChannel(coast::Zone z) { return z == Zone::Creek || z == Zone::Estuary || z == Zone::Distributary || z == Zone::Inlet; }
} // namespace detail

// The current at a point: the river's own flow, fastest over its deep thread, and the tidal stream
// in creeks, the estuary and the inlet, fastest where they are deep at mean sea level.
inline double currentAt(const coast::Ground& g, coast::Zone zone, const stream::Water& low, double depthMsl)
{
    using namespace detail;
    double c = low.speed > 0 ? low.speed * smoothstep(4, 25, low.depth) : 0;
    if (tidalChannel(zone))
        c = std::max(c, 55 * g.tide().siteFactor() * smoothstep(5, 45, depthMsl));
    return c;
}

inline double currentAt(const coast::Ground& g, double x, double y)
{
    const stream::Water mean = g.water(x, y, g.tide().msl());
    return currentAt(g, g.zoneAt(x, y), g.water(x, y, g.tide().lowest()), mean.depth);
}

inline Habitat habitatAt(const coast::Ground& g, const Climate& climate, double x, double y)
{
    using namespace detail;
    Habitat h;
    const coast::Tide& t = g.tide();
    const coast::Reading lo = g.readingAt(x, y, t.springLow()), hi = g.readingAt(x, y, t.springHigh());
    h.zone = lo.zone;
    h.ground = g.builtHeight(x, y);
    const stream::Water mean = g.water(x, y, t.msl()), low = g.water(x, y, t.lowest()), high = g.water(x, y, t.highest());
    // A dry hollow below the tide that no water reaches reads as depth 0: treat it as high ground.
    auto depthOf = [](const stream::Water& w) { return w.wet || w.depth < 0 ? w.depth : -300.0; };
    h.depth = depthOf(mean), h.depthLow = depthOf(low), h.depthHigh = depthOf(high);
    h.exposure = low.wet ? 0.0 : (g.seaOpen(x, y) ? t.exposure(lo.ground) : 1.0);
    h.salinity = (lo.salinity + hi.salinity) / 2;
    h.current = currentAt(g, h.zone, low, mean.depth);
    h.wave = std::max(lo.waveEnergy, hi.waveEnergy);
    const double clarity = 60 + 160 * smoothstep(0.5, 0.95, h.salinity);
    h.light = climate.light * genfield::dm::exp(-std::max(0.0, h.depth) / clarity);
    h.warmth = clamp01(climate.warmth + (headlandWater(g, h.zone, x, y) ? -0.15 : localWarmth(h.zone)));
    if (!high.wet)
        for (int k = 0; k < 4 && !h.freshNear; ++k)
        {
            const double dx = k == 0 ? 300 : k == 1 ? -300 : 0, dy = k == 2 ? 300 : k == 3 ? -300 : 0;
            const coast::Zone n = g.zoneAt(x + dx, y + dy);
            h.freshNear = n == Zone::River || n == Zone::SpringPool;
        }
    h.reached = high.wet || h.freshNear;
    return h;
}

// 0 outside [lo, hi]; rises to 1 over `soft` inside each end. An end at the quantity's own limit
// (vmin, vmax) does not taper, so fresh water fits a window from 0 and the open sea one up to 1.
inline double band(double v, double lo, double hi, double soft, double vmin = -1e300, double vmax = 1e300)
{
    if (v < lo || v > hi)
        return 0;
    const double s = std::min(soft, (hi - lo) / 2);
    if (s <= 0)
        return 1;
    const double up = lo <= vmin ? 1 : detail::smoothstep(lo, lo + s, v);
    const double down = hi >= vmax ? 1 : 1 - detail::smoothstep(hi - s, hi, v);
    return up * down;
}

// How well a kind fits a habitat, 0-1. Zero is exact: the kind can never be placed there.
inline double fit(Kind k, const Habitat& h)
{
    const Niche& n = niche(k);
    if (n.zoneMask && !(n.zoneMask & zoneBit(h.zone)))
        return 0;
    if (h.current > n.maxCurrent || h.exposure > n.maxExposure || h.light < n.minLight)
        return 0;
    if (n.alwaysWet && h.depthLow < std::max(3.0, std::min(n.depth0, 25.0)))
        return 0;
    if (n.dryAtSprings && h.depthHigh > -10)
        return 0;
    if (k == Kind::FanPalm && !h.freshNear)
        return 0; // The inland oasis palm grows by fresh water, never on the salt fringe.
    if (isReed(k) && !h.reached)
        return 0; // Reeds need water at the roots: the spring tide's reach or a fresh bank.
    const double depth = n.alwaysWet ? h.depthLow : h.depth;
    return band(h.salinity, n.salt0, n.salt1, 0.05, 0, 1) * band(h.warmth, n.warm0, n.warm1, 0.06, 0, 1) * band(depth, n.depth0, n.depth1, 8) *
           band(h.wave, n.wave0, n.wave1, 0.04, 0, 1);
}

// ------------------------------------------------------------------------------------------------
// Colonies.

struct Colony
{
    uint64_t id = 0;
    Kind kind = Kind::Rush;
    int px = 0, py = 0;       // Owning patch.
    double x = 0, y = 0, z = 0; // Root on the built ground.
    double yaw = 0;           // Degrees.
    double lean = 0;          // Degrees from upright, towards yaw (leaning palms).
    double size = 1;
    double height = 0;        // cm.
    double radius = 0;        // Footprint, cm.
    bool operator==(const Colony&) const = default;
};

struct PatchPlan
{
    int px = 0, py = 0;
    std::vector<Colony> colonies; // Sorted by id.
};

inline uint64_t digest(const std::vector<Colony>& cs, uint64_t h = genfield::mix(kVersion))
{
    auto add = [&](double v) { h = genfield::mix(h ^ static_cast<uint64_t>(std::llround(v * 10))); };
    for (const Colony& c : cs)
    {
        h = genfield::mix(h ^ c.id ^ (uint64_t(c.kind) << 56));
        for (double v : {c.x, c.y, c.z, c.yaw, c.lean, c.size * 100, c.height, c.radius})
            add(v);
    }
    return h;
}

inline uint64_t digest(const std::vector<PatchPlan>& plans)
{
    uint64_t h = genfield::mix(kVersion ^ 0x5A110ull);
    for (const PatchPlan& p : plans)
        h = digest(p.colonies, genfield::mix(h ^ uint64_t(p.px) * 131 ^ uint64_t(p.py)));
    return h;
}

// Where a colony shows at a tide step: rooted ones on their root, floating ones on the water when it
// is there and on the mud when it is not.
inline double shownZ(const coast::Ground& g, const Colony& c, int64_t step)
{
    if (niche(c.kind).anchor == Anchor::Rooted)
        return c.z;
    const stream::Water w = g.waterAt(c.x, c.y, step);
    return w.wet ? std::max(c.z, w.level) : c.z;
}

// ------------------------------------------------------------------------------------------------
// The planner. Each candidate is a pure function of (seed, class, cell): its own habitat decides
// its kind, and only larger classes' candidates (also pure) can crowd it out. A plan of one patch
// therefore never depends on another patch having been planned, nor on the order.

class Planner
{
public:
    Planner(std::shared_ptr<const coast::Ground> ground, Settings settings) : G(std::move(ground)), S(std::move(settings))
    {
        Routes.push_back(G->lowRoute());
        Routes.push_back(G->highRoute());
        const coast::P2 e = G->entry();
        Routes.push_back(coast::detail::line({e, G->lowRoute().p.front()}));
        Routes.push_back(coast::detail::line({e, G->highRoute().p.front()}));
        // Down the beach from the high route's start to the low route's: how riders reach the shelf.
        Routes.push_back(coast::detail::line({G->highRoute().p.front(), G->lowRoute().p.front()}));
    }

    const coast::Ground& ground() const { return *G; }
    const Settings& settings() const { return S; }

    PatchPlan plan(int px, int py)
    {
        PatchPlan out;
        out.px = px, out.py = py;
        const genfield::Layout& l = G->layout();
        if (!S.life.inhabited || S.life.isBarren(px, py) || px < 0 || py < 0 || px >= l.patchesX || py >= l.patchesY)
            return out;
        const double x0 = l.originX + px * l.patchSize, y0 = l.originY + py * l.patchSize;
        for (int c = 0; c < kClasses; ++c)
        {
            const double s = kSpacing[c];
            const int64_t cx0 = int64_t(std::floor(x0 / s)), cx1 = int64_t(std::floor((x0 + l.patchSize) / s));
            const int64_t cy0 = int64_t(std::floor(y0 / s)), cy1 = int64_t(std::floor((y0 + l.patchSize) / s));
            for (int64_t cy = cy0; cy <= cy1; ++cy)
                for (int64_t cx = cx0; cx <= cx1; ++cx)
                    if (const Colony* col = at(Class(c), cx, cy); col && col->px == px && col->py == py)
                        out.colonies.push_back(*col);
        }
        std::sort(out.colonies.begin(), out.colonies.end(), [](const Colony& a, const Colony& b) { return a.id < b.id; });
        return out;
    }

    std::vector<PatchPlan> planAll()
    {
        std::vector<PatchPlan> out;
        for (int py = 0; py < G->layout().patchesY; ++py)
            for (int px = 0; px < G->layout().patchesX; ++px)
                out.push_back(plan(px, py));
        return out;
    }

    // The candidate of a class in a lattice cell, or null. Cached for this planner only.
    const Colony* at(Class c, int64_t cx, int64_t cy)
    {
        const Key k{int(c), cx, cy};
        if (auto it = Cache.find(k); it != Cache.end())
            return it->second.id ? &it->second : nullptr;
        Colony col = make(c, cx, cy);
        auto [it, ok] = Cache.emplace(k, col);
        return it->second.id ? &it->second : nullptr;
    }

    double routeDistance(double x, double y) const
    {
        double d = 1e300;
        for (const coast::Line& r : Routes)
            d = std::min(d, coast::detail::nearest(r, x, y).distance);
        return d;
    }

    static uint32_t layer(Class c)
    {
        constexpr uint32_t ids[kClasses] = {genfield::layerId("shallows.large"), genfield::layerId("shallows.medium"), genfield::layerId("shallows.small")};
        return ids[size_t(c)];
    }

private:
    struct Key
    {
        int c;
        int64_t x, y;
        bool operator<(const Key& o) const { return c != o.c ? c < o.c : x != o.x ? x < o.x : y < o.y; }
    };

    uint64_t key(Class c, int64_t cx, int64_t cy) const
    {
        uint64_t h = genfield::mix(S.seed);
        h = genfield::mix(h ^ kVersion);
        h = genfield::mix(h ^ layer(c));
        h = genfield::mix(h ^ static_cast<uint64_t>(cx));
        return genfield::mix(h ^ static_cast<uint64_t>(cy)) | 1; // Never 0: 0 marks "no colony".
    }

    // A candidate's own answer, before any other candidate of its class is considered.
    Colony base(Class c, int64_t cx, int64_t cy)
    {
        Colony none;
        const genfield::Layout& l = G->layout();
        const double s = kSpacing[size_t(c)];
        Colony col;
        col.id = key(c, cx, cy);
        genfield::Random rng{col.id};
        col.x = (double(cx) + 0.1 + 0.8 * rng.uniform()) * s;
        col.y = (double(cy) + 0.1 + 0.8 * rng.uniform()) * s;
        const double u = (col.x - l.originX) / l.patchSize, v = (col.y - l.originY) / l.patchSize;
        if (u < 0 || v < 0 || u >= l.patchesX || v >= l.patchesY)
            return none;
        col.px = int(std::floor(u)), col.py = int(std::floor(v));
        if (!S.life.inhabited || S.life.isBarren(col.px, col.py))
            return none;
        // Keep riding routes clear of trunks and of tall reeds.
        const double clear = c == Class::Large ? kRouteClearLarge : c == Class::Medium ? kRouteClearReeds : 0;
        const double route = clear > 0 ? routeDistance(col.x, col.y) : 1e300;
        if (route < clear * 0.5)
            return none;
        const Habitat h = habitatAt(*G, S.climate, col.x, col.y);
        double weights[kKinds] = {};
        double total = 0;
        for (Kind k : kindsOf(c))
        {
            if (c == Class::Medium && niche(k).emergent && route < clear)
                continue;
            if (c == Class::Large && route < clear)
                continue;
            weights[size_t(k)] = niche(k).density * fit(k, h);
            total += weights[size_t(k)];
        }
        const double chance = std::min(1.0, total) * genfield::detail::clamp01(S.life.vigour);
        const double roll = rng.uniform(), pick = rng.uniform() * total;
        if (total <= 0 || roll >= chance)
            return none;
        double run = 0;
        col.kind = kindsOf(c).back();
        for (Kind k : kindsOf(c))
            if (weights[size_t(k)] > 0 && (run += weights[size_t(k)]) > pick)
            {
                col.kind = k;
                break;
            }
        const Niche& n = niche(col.kind);
        col.size = 0.75 + 0.5 * rng.uniform();
        col.yaw = 360 * rng.uniform();
        col.z = h.ground;
        col.height = n.height * col.size;
        col.radius = n.radius * col.size;
        switch (col.kind)
        {
        case Kind::LeaningPalm:
        {
            // Leans out over the sand towards the sea.
            const coast::P2 d = G->worldOf(1, 0), o = G->worldOf(0, 0);
            col.yaw = genfield::dm::atan2(d.y - o.y, d.x - o.x) * 180 / genfield::dm::kPi + 50 * (rng.uniform() - 0.5);
            col.lean = 16 + 14 * rng.uniform();
            break;
        }
        case Kind::RibbonKelp:
            col.height = std::clamp(0.85 * h.depthLow, 40.0, n.height) * (0.85 + 0.15 * col.size);
            break;
        case Kind::ReefFan:
            col.lean = 0; // Fans face across the swell; the yaw is enough.
            break;
        default:
            break;
        }
        // Reeds keep their stems out of fast water, not only their roots.
        if (isReed(col.kind))
            for (int k = 0; k < 4; ++k)
            {
                const double a = genfield::dm::kPi / 2 * k;
                if (currentAt(*G, col.x + col.radius * genfield::dm::cos(a), col.y + col.radius * genfield::dm::sin(a)) >= kFastCurrent)
                    return none;
            }
        return col;
    }

    Colony make(Class c, int64_t cx, int64_t cy)
    {
        Colony none;
        Colony col = base(c, cx, cy);
        if (!col.id)
            return none;
        // At most kMaxReedClumpsPerSquareMetre reed clumps in each metre cell: the ones with the
        // lowest ids stay. Base answers decide, so no candidate's fate depends on another's crowding.
        if (isReed(col.kind))
        {
            const double s = kSpacing[size_t(c)];
            const double mx = std::floor(col.x / 100) * 100, my = std::floor(col.y / 100) * 100;
            int lower = 0;
            for (int64_t j = int64_t(std::floor(my / s)); j <= int64_t(std::floor((my + 100) / s)); ++j)
                for (int64_t i = int64_t(std::floor(mx / s)); i <= int64_t(std::floor((mx + 100) / s)); ++i)
                {
                    if (i == cx && j == cy)
                        continue;
                    const Colony o = baseAt(c, i, j);
                    lower += o.id && isReed(o.kind) && o.id < col.id && std::floor(o.x / 100) * 100 == mx && std::floor(o.y / 100) * 100 == my;
                }
            if (lower >= kMaxReedClumpsPerSquareMetre)
                return none;
        }
        // Larger classes crowd smaller ones out of their footprint.
        for (int bigger = 0; bigger < int(c); ++bigger)
        {
            const double bs = kSpacing[size_t(bigger)];
            const int64_t bx = int64_t(std::floor(col.x / bs)), by = int64_t(std::floor(col.y / bs));
            for (int64_t j = by - 1; j <= by + 1; ++j)
                for (int64_t i = bx - 1; i <= bx + 1; ++i)
                    if (const Colony* o = at(Class(bigger), i, j))
                        if (genfield::dm::hypot(o->x - col.x, o->y - col.y) < o->radius * (bigger == 0 ? 0.6 : 0.8) + col.radius * 0.5)
                            return none;
        }
        return col;
    }

    Colony baseAt(Class c, int64_t cx, int64_t cy)
    {
        const Key k{int(c), cx, cy};
        if (auto it = BaseCache.find(k); it != BaseCache.end())
            return it->second;
        return BaseCache.emplace(k, base(c, cx, cy)).first->second;
    }

    std::shared_ptr<const coast::Ground> G;
    Settings S;
    std::vector<coast::Line> Routes;
    std::map<Key, Colony> Cache, BaseCache;
};

inline std::vector<PatchPlan> planAll(std::shared_ptr<const coast::Ground> g, const Settings& s) { return Planner(std::move(g), s).planAll(); }

// ------------------------------------------------------------------------------------------------
// The near ring. A patch shows full detail while its centre is within kNearRing of the viewer and
// drops to silhouettes beyond kFarRing; in between it keeps what it had, so riding along the ring's
// edge does not rebuild it every frame.

inline constexpr double kNearRing = 1600, kFarRing = 2100;

enum class Detail : uint8_t
{
    Near,
    Far,
};

class Ring
{
public:
    explicit Ring(const genfield::Layout& l) : L(l), State(size_t(l.patchesX * l.patchesY), Detail::Far), Seen(State.size(), false) {}

    // Patches whose detail changed (or that were never shown), for the caller to rebuild.
    std::vector<std::pair<int, int>> update(double vx, double vy)
    {
        std::vector<std::pair<int, int>> changed;
        for (int py = 0; py < L.patchesY; ++py)
            for (int px = 0; px < L.patchesX; ++px)
            {
                const size_t i = size_t(py * L.patchesX + px);
                const double cx = L.originX + (px + 0.5) * L.patchSize, cy = L.originY + (py + 0.5) * L.patchSize;
                const double d = genfield::dm::hypot(cx - vx, cy - vy);
                Detail next = State[i];
                if (d < kNearRing)
                    next = Detail::Near;
                else if (d > kFarRing)
                    next = Detail::Far;
                if (next != State[i] || !Seen[i])
                    changed.push_back({px, py});
                State[i] = next, Seen[i] = true;
            }
        return changed;
    }
    Detail at(int px, int py) const { return State[size_t(py * L.patchesX + px)]; }

private:
    genfield::Layout L;
    std::vector<Detail> State;
    std::vector<bool> Seen;
};

// ------------------------------------------------------------------------------------------------
// Counts for logs and tests.

struct Census
{
    int total = 0;
    std::array<int, kKinds> kinds{};
    int trunks = 0;
};

inline Census census(const std::vector<PatchPlan>& plans)
{
    Census c;
    for (const PatchPlan& p : plans)
        for (const Colony& col : p.colonies)
        {
            ++c.total;
            ++c.kinds[size_t(col.kind)];
            c.trunks += hasTrunk(col.kind);
        }
    return c;
}

// ------------------------------------------------------------------------------------------------
// Shapes. Low-poly, flat-shaded, one opaque material. `Detail::Far` keeps silhouettes only: trunks
// and crowns, one spike per reed clump, the reef's fans and kelp; floating and small kinds drop out.

namespace art
{
using lowpoly::Paint;
using lowpoly::Shape;
using lowpoly::Vec;

inline Vec dirOf(double yawDegrees, double r = 1)
{
    const double a = yawDegrees * genfield::dm::kPi / 180;
    return {r * std::cos(a), r * std::sin(a), 0};
}

// A flat, two-sided blade from base to tip.
inline void blade(Shape& s, Vec base, Vec tip, double width, Paint low, Paint high)
{
    const Vec side = lowpoly::unit(lowpoly::cross(tip - base, Vec{0, 0, 1})) * (width / 2);
    const Vec n1 = lowpoly::unit(lowpoly::cross(tip - base, side));
    const Vec n2 = n1 * -1;
    s.push_back({base - side, n1, low}), s.push_back({tip, n1, high}), s.push_back({base + side, n1, low});
    s.push_back({base + side, n2, low}), s.push_back({tip, n2, high}), s.push_back({base - side, n2, low});
}

// A flat polygon facing up.
inline void disc(Shape& s, Vec c, double r, int sides, double turn, Paint colour, double notch = 0)
{
    for (int i = notch > 0 ? 1 : 0; i < sides; ++i)
        lowpoly::face(s, c, lowpoly::rim(c, r, turn + 360.0 * (i + 1) / sides), lowpoly::rim(c, r, turn + 360.0 * i / sides), colour);
}

// A palm frond: an arching strip of leaflets out from the crown.
inline void frond(Shape& s, Vec crown, double yaw, double length, double droop, double width, int segments, Paint dark, Paint light)
{
    Vec prev = crown;
    for (int k = 1; k <= segments; ++k)
    {
        const double t = double(k) / segments;
        const Vec next = crown + dirOf(yaw, length * t) + Vec{0, 0, length * (0.25 * t - droop * t * t)};
        const Vec side = dirOf(yaw + 90, width * (1 - 0.6 * t));
        lowpoly::face(s, prev, next, prev + side, k % 2 ? dark : light);
        lowpoly::face(s, prev, prev - side, next, k % 2 ? light : dark);
        lowpoly::face(s, prev, next, prev - side, dark);
        lowpoly::face(s, prev, prev + side, next, light);
        prev = next;
    }
}

inline void trunk(Shape& s, Vec base, Vec top, double wide, double narrow, int segments, int sides, Paint a, Paint b)
{
    for (int k = 0; k < segments; ++k)
    {
        const double t0 = double(k) / segments, t1 = double(k + 1) / segments;
        lowpoly::tube(s, base + (top - base) * t0, wide + (narrow - wide) * t0, base + (top - base) * t1, wide + (narrow - wide) * t1, sides, 15.0 * k,
                      k % 2 ? a : b);
    }
}

inline void palm(Shape& s, const Colony& c, Vec root, Detail d, int fronds, double frondLength, double droop, bool fan)
{
    const Paint bark = lowpoly::paint(0x8A6E4E), barkDark = lowpoly::paint(0x6E5640), leaf = lowpoly::paint(0x557A34), leafLight = lowpoly::paint(0x7E9C48);
    const Vec lean = dirOf(c.yaw, c.height * genfield::dm::sin(c.lean * genfield::dm::kPi / 180));
    const Vec top = root + lean + Vec{0, 0, c.height * genfield::dm::cos(c.lean * genfield::dm::kPi / 180)};
    // A leaning trunk straightens near the crown: a kink two-thirds up.
    const Vec mid = root + lean * 0.8 + Vec{0, 0, (top.z - root.z) * 0.62};
    const int sides = d == Detail::Near ? 6 : 4;
    trunk(s, root, mid, 17 * c.size, 13 * c.size, d == Detail::Near ? 3 : 1, sides, bark, barkDark);
    trunk(s, mid, top, 13 * c.size, 10 * c.size, d == Detail::Near ? 2 : 1, sides, bark, barkDark);
    const int n = d == Detail::Near ? fronds : std::max(4, fronds / 2);
    for (int k = 0; k < n; ++k)
    {
        const double yaw = c.yaw + 360.0 * k / n + 11 * (k % 3);
        if (fan)
        {
            // A fan palm's leaf: a pleated disc segment on a short stalk.
            const Vec stalk = top + dirOf(yaw, frondLength * 0.35) + Vec{0, 0, 18};
            for (int p = 0; p < (d == Detail::Near ? 5 : 2); ++p)
            {
                const double a0 = yaw - 40 + 80.0 * p / 5, a1 = yaw - 40 + 80.0 * (p + 1) / 5;
                const Vec e0 = stalk + dirOf(a0, frondLength * 0.65) + Vec{0, 0, (p % 2 ? 10.0 : -6.0) - 12},
                          e1 = stalk + dirOf(a1, frondLength * 0.65) + Vec{0, 0, (p % 2 ? -6.0 : 10.0) - 12};
                lowpoly::face(s, stalk, e1, e0, p % 2 ? leaf : leafLight);
                lowpoly::face(s, stalk, e0, e1, p % 2 ? leafLight : leaf);
            }
            blade(s, top, stalk, 5, barkDark, leaf);
        }
        else
            frond(s, top, yaw, frondLength, droop, 26 * c.size, d == Detail::Near ? 4 : 2, leaf, leafLight);
    }
}

inline void mangrove(Shape& s, const Colony& c, Vec root, Detail d)
{
    const Paint bark = lowpoly::paint(0x6B5A48), barkDark = lowpoly::paint(0x52463A), leaf = lowpoly::paint(0x3E5C2E), leafLight = lowpoly::paint(0x587A3A);
    const double R = c.radius, H = c.height;
    const Vec hub = root + Vec{0, 0, H * 0.24};
    const int roots = d == Detail::Near ? 7 : 4;
    for (int k = 0; k < roots; ++k)
    {
        // Stilt roots arch from the trunk out into the mud.
        const double yaw = c.yaw + 360.0 * k / roots;
        const Vec foot = root + dirOf(yaw, R * 0.55), knee = root + dirOf(yaw, R * 0.42) + Vec{0, 0, H * 0.2};
        lowpoly::tube(s, foot, 4.5 * c.size, knee, 4 * c.size, 3, yaw, barkDark);
        lowpoly::tube(s, knee, 4 * c.size, hub, 5 * c.size, 3, yaw, barkDark);
    }
    trunk(s, hub, root + Vec{0, 0, H * 0.62}, 12 * c.size, 9 * c.size, 1, d == Detail::Near ? 5 : 4, bark, barkDark);
    // A broad, low, flat-bottomed dome: the mangrove's mushroom silhouette.
    const Vec under = root + Vec{0, 0, H * 0.55}, brim = root + Vec{0, 0, H * 0.72}, top = root + Vec{0, 0, H};
    const int sides = d == Detail::Near ? 8 : 6;
    lowpoly::tube(s, under, R * 0.7, brim, R, sides, c.yaw, leaf, false);
    lowpoly::tube(s, brim, R, top, R * 0.45, sides, c.yaw + 22.5, leafLight, true);
    // The flat underside.
    for (int k = 0; k < sides; ++k)
        lowpoly::face(s, under, lowpoly::rim(under, R * 0.7, c.yaw + 360.0 * k / sides), lowpoly::rim(under, R * 0.7, c.yaw + 360.0 * (k + 1) / sides),
                      leaf);
}

// Stems per clump for reeds, at near detail. Far detail draws one spike.
inline int stemsOf(Kind k) { return k == Kind::Rush ? 7 : k == Kind::Cattail ? 5 : k == Kind::ReedPlume ? 6 : 0; }

inline void reeds(Shape& s, const Colony& c, Vec root, Detail d)
{
    const Paint stem = lowpoly::paint(c.kind == Kind::ReedPlume ? 0x8C8F4E : 0x5A6B30), tip = lowpoly::paint(c.kind == Kind::ReedPlume ? 0xB8AE74 : 0x7E8C44);
    if (d == Detail::Far)
    {
        const Vec top = root + Vec{0, 0, c.height};
        lowpoly::tube(s, root, c.radius * 0.6, top, 2, 3, c.yaw, stem);
        return;
    }
    const int n = stemsOf(c.kind);
    for (int k = 0; k < n; ++k)
    {
        const double yaw = c.yaw + 360.0 * k / n + 17 * (k % 2);
        const double h = c.height * (0.78 + 0.22 * ((k * 37) % 10) / 10.0);
        const Vec base = root + dirOf(yaw, c.radius * 0.35), tipAt = base + dirOf(yaw, c.radius * 0.5) + Vec{0, 0, h};
        blade(s, base, tipAt, c.kind == Kind::Rush ? 3 : 4, stem, tip);
        if (c.kind == Kind::Cattail && k % 2 == 0)
        {
            const Vec head = base + (tipAt - base) * 0.78;
            lowpoly::tube(s, head, 3.2 * c.size, head + (tipAt - base) * 0.14, 3.2 * c.size, 4, yaw, lowpoly::paint(0x5C3A22), true);
        }
        if (c.kind == Kind::ReedPlume)
        {
            // The plume: a pale feather bending downwind from the stem's tip.
            const Vec plume = tipAt + dirOf(c.yaw + 40, 22 * c.size) + Vec{0, 0, -8};
            blade(s, tipAt + Vec{0, 0, -30 * c.size}, plume, 11 * c.size, lowpoly::paint(0xA89A6A), lowpoly::paint(0xD8CCA0));
        }
    }
}

inline void floating(Shape& s, const Colony& c, Vec at)
{
    const Vec lift = at + Vec{0, 0, 0.6};
    switch (c.kind)
    {
    case Kind::WaterLily:
        for (int k = 0; k < 3; ++k)
            disc(s, lift + dirOf(c.yaw + 120 * k, c.radius * 0.45), 16 * c.size, 7, c.yaw + 40 * k, lowpoly::paint(k % 2 ? 0x4E7A32 : 0x5F8C3C), 1);
        lowpoly::tube(s, lift, 5 * c.size, lift + Vec{0, 0, 8 * c.size}, 2, 5, c.yaw, lowpoly::paint(0xE8D8E0), false);
        break;
    case Kind::FloatingLeaf:
        for (int k = 0; k < 4; ++k)
            disc(s, lift + dirOf(c.yaw + 90 * k, c.radius * 0.5), 7 * c.size, 5, c.yaw + 30 * k, lowpoly::paint(0x6A8A3A));
        break;
    default: // Duckweed: a bright mat.
        disc(s, lift, c.radius, 7, c.yaw, lowpoly::paint(0x8DAE3E));
        break;
    }
}

inline void marine(Shape& s, const Colony& c, Vec root, Detail d)
{
    switch (c.kind)
    {
    case Kind::Seagrass:
        for (int k = 0; k < 5; ++k)
        {
            const double yaw = c.yaw + 72 * k;
            blade(s, root + dirOf(yaw, 4), root + dirOf(yaw + 20, 10) + Vec{0, 0, c.height * (0.7 + 0.06 * k)}, 2.6, lowpoly::paint(0x3E6A3A),
                  lowpoly::paint(0x6E9A4A));
        }
        break;
    case Kind::BranchingAlgae:
        for (int k = 0; k < 3; ++k)
        {
            const Vec fork = root + dirOf(c.yaw + 120 * k, 4) + Vec{0, 0, c.height * 0.5};
            blade(s, root, fork, 3, lowpoly::paint(0x7A3428), lowpoly::paint(0x9A4A34));
            blade(s, fork, fork + dirOf(c.yaw + 120 * k + 30, 6) + Vec{0, 0, c.height * 0.5}, 2.5, lowpoly::paint(0x9A4A34), lowpoly::paint(0xB86448));
            blade(s, fork, fork + dirOf(c.yaw + 120 * k - 30, 6) + Vec{0, 0, c.height * 0.45}, 2.5, lowpoly::paint(0x9A4A34), lowpoly::paint(0xB86448));
        }
        break;
    case Kind::RibbonKelp:
    {
        const int n = d == Detail::Near ? 3 : 1;
        lowpoly::tube(s, root, 7 * c.size, root + Vec{0, 0, 6}, 5 * c.size, 4, c.yaw, lowpoly::paint(0x4A4220), true);
        for (int k = 0; k < n; ++k)
        {
            // A ribbon zig-zags up towards the light.
            Vec prev = root + dirOf(c.yaw + 120 * k, 4) + Vec{0, 0, 5};
            const int segs = d == Detail::Near ? 4 : 2;
            for (int j = 1; j <= segs; ++j)
            {
                const Vec next = root + dirOf(c.yaw + 120 * k + (j % 2 ? 25 : -25), 10 + 4 * j) + Vec{0, 0, c.height * (0.92 + 0.04 * k) * j / segs};
                blade(s, prev, next, 9 * c.size, lowpoly::paint(0x5A5626), lowpoly::paint(0x7A7032));
                prev = next;
            }
        }
        break;
    }
    case Kind::ReefFan:
    {
        // A flat, upright fan facing across the swell.
        const Vec base = root + Vec{0, 0, 4};
        const int petals = d == Detail::Near ? 6 : 2;
        const Paint a = lowpoly::paint(c.id % 2 ? 0xB0527A : 0xC8743E), b = lowpoly::paint(c.id % 2 ? 0xCE7898 : 0xE09658);
        for (int k = 0; k < petals; ++k)
        {
            const double t0 = -70 + 140.0 * k / petals, t1 = -70 + 140.0 * (k + 1) / petals;
            auto at = [&](double t) {
                const double r = genfield::dm::kPi / 180 * t;
                return base + dirOf(c.yaw + 90, c.height * 0.55 * std::sin(r)) + Vec{0, 0, c.height * std::cos(r)};
            };
            lowpoly::face(s, base, at(t1), at(t0), k % 2 ? a : b);
            lowpoly::face(s, base, at(t0), at(t1), k % 2 ? b : a);
        }
        break;
    }
    case Kind::SpongeColony:
        for (int k = 0; k < (d == Detail::Near ? 3 : 1); ++k)
        {
            const Vec at = root + dirOf(c.yaw + 120 * k, k ? 12 * c.size : 0);
            const double h = c.height * (k ? 0.65 : 1);
            lowpoly::tube(s, at, 9 * c.size, at + Vec{0, 0, h}, 11 * c.size, 6, c.yaw, lowpoly::paint(0xC8962E), false);
            disc(s, at + Vec{0, 0, h - 3}, 9 * c.size, 6, c.yaw, lowpoly::paint(0x6E4A1E));
        }
        break;
    default:
        break;
    }
}
} // namespace art

// A colony's triangles with its root (or its floating surface) at `z`. Far detail drops kinds that
// would be under a pixel from the overlook.
inline void shape(lowpoly::Shape& s, const Colony& c, double z, Detail d)
{
    const lowpoly::Vec at{c.x, c.y, z};
    switch (c.kind)
    {
    case Kind::FanPalm:
        return art::palm(s, c, at, d, 9, 120 * c.size, 0.2, true);
    case Kind::FeatherPalm:
        return art::palm(s, c, at, d, 8, 230 * c.size, 0.75, false);
    case Kind::LeaningPalm:
        return art::palm(s, c, at, d, 7, 210 * c.size, 0.8, false);
    case Kind::Mangrove:
        return art::mangrove(s, c, at, d);
    case Kind::Rush:
    case Kind::Cattail:
    case Kind::ReedPlume:
        return art::reeds(s, c, at, d);
    case Kind::WaterLily:
    case Kind::FloatingLeaf:
    case Kind::Duckweed:
        if (d == Detail::Near)
            art::floating(s, c, at);
        return;
    case Kind::ReefFan:
    case Kind::RibbonKelp:
    case Kind::SpongeColony:
        if (d == Detail::Near || c.kind != Kind::SpongeColony)
            art::marine(s, c, at, d);
        return;
    default:
        if (d == Detail::Near)
            art::marine(s, c, at, d);
        return;
    }
}

// What #37 Succession needs to register these kinds as families once both slices merge. Kept as
// plain data so this header does not depend on Succession; see Tools/Shallows/README.md.
struct FamilySeam
{
    const char* name;      // Family name to register.
    const char* code;      // Inventory row.
    bool woody;            // Palms and mangroves: Succession trees. The rest: cover.
    double height;         // cm at maturity.
    double wetOptimum;     // 0 dry, 1 waterlogged.
    double flood;          // Tolerance, 0-1.
    double salt;           // Mean of the niche's salinity window.
};

inline std::vector<FamilySeam> familySeams()
{
    std::vector<FamilySeam> out;
    for (int k = 0; k < kKinds; ++k)
    {
        const Niche& n = niches()[size_t(k)];
        const double wet = n.anchor == Anchor::Floating || n.alwaysWet ? 1.0 : n.dryAtSprings ? 0.35 : 0.85;
        out.push_back({n.name, n.code, n.size == Class::Large, n.height, wet, n.dryAtSprings ? 0.1 : 0.9, (n.salt0 + std::min(n.salt1, 1.0)) / 2});
    }
    return out;
}

} // namespace shallows

GENFIELD_EXACT_END
