#pragma once
// TidalCoast: a tidal coast carved into generation-field ground, from a spring and a short river
// through an estuary with salt marsh, mudflats, tidal creeks, delta fingers, a lagoon and a spit,
// onto a curved sandy beach with tidal flats and an offshore shoal, round a rocky headland with sea
// cliffs, stepped shelves and rock pools, into a narrow rocky inlet, with sea stacks offshore. Plain
// C++20 with no Unreal types: Tools/TidalCoast/tests.cpp runs it offline; TidalCoastActor.cpp
// installs it on every peer.
//
// Units    Centimetres, Unreal world axes (+Z up). The design is laid out in a canonical frame: `a`
//          seaward from the field centre and `q` to its left, both cm. The seaward direction is the
//          planet's drainage at the field centre (or +X on the test field), snapped to a field axis
//          so the coast fills the rectangle. The field must be at least 40 x 40 m.
// Tide     One clock, shared by every peer: an integer step. The level at a step is the planet's own
//          tide (planet::System::tide: a lunar and a solar bulge) at the field's point on the sphere,
//          with the moon coming round once per kLunarDay steps and the sun once per kSolarDay, so
//          two bulges beat into springs and neaps. It is a pure function of (sky, point, step):
//          peers, late joiners and both sides of a cube edge agree.
// Water    The ground never changes. Sea water is level at the tide's height wherever the ground is
//          lower; every such hollow is open to the sea (tested), except rock pools, which keep their
//          water, and the river, which keeps its own level until the tide rises over it.
// Walls    Water has no collision. Invisible walls stand only where water really is: along the
//          field's seaward and side rims where the drop is high or the water never leaves, and across
//          the low shortcut's crest while the water there is deeper than a horse can wade.
// Seams    Read-only queries for marsh plants, mangroves and reefs (#39): Ground::readingAt gives
//          tide level and phase, depth, a salinity proxy, exposure fraction and wave energy at a
//          point. RiverMouth::fromChannel takes Watercourse's ChannelAt answer for the river inflow.
#include "Features/GenerationField/DetMath.h"
#include "Features/GenerationField/Field.h"
#include "Features/PlanetGround/PlanetGround.h"
#include "Features/StreamFord/StreamFord.h"
#include "Features/Watercourse/Watercourse.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

GENFIELD_EXACT_BEGIN

namespace coast
{

inline constexpr uint32_t kVersion = 1;
inline constexpr double kWadeLimit = 35;      // Deepest water a horse walks through, cm.
inline constexpr int kLunarDay = 264;         // Steps for the moon to come round: two high waters.
inline constexpr int kSolarDay = 240;         // Steps for the sun to come round.
inline constexpr int kCycle = kLunarDay / 2;  // Steps from one high water to the next.
inline constexpr int kWindow = 2640;          // Steps sampled to scale the tide: the exact repeat of moon and sun (two spring-neap beats).
inline constexpr double kSpringHalfRange = 80; // Half the largest spring range at a fully exposed site, cm.
inline constexpr double kWallHalfWidth = 20, kWallHalfHeight = 90;

using P2 = stream::detail::P2;
using Line = stream::detail::Line;

// ------------------------------------------------------------------------------------------------
// The tide.

// The sun and moon as planet::System holds them: directions in the planet's turning frame (+z is the
// spin axis) and the moon's strength relative to its mean distance.
struct Sky
{
    planet::V sun{0.94, 0.34, 0}, moon{1, 0, 0};
    double lunar = 1;
    std::string source = "authored";
};

inline Sky skyOf(const planet::System& s)
{
    Sky out;
    if (s.moon.length() < 0.5 || s.sun.length() < 0.5 || !(s.lunar > 0))
        return out; // A system that has not advanced yet.
    out.sun = s.sun, out.moon = s.moon, out.lunar = s.lunar, out.source = "planet";
    return out;
}

// The test field's point on the sphere: low latitude, so it sees the whole range.
inline planet::V authoredPoint() { return planet::V{1, 0.12, 0.18}.unit(); }

// A direction turned about the spin axis by `turn` revolutions.
inline planet::V spinOf(planet::V d, double turn)
{
    const double t = 2 * genfield::dm::kPi * turn, c = genfield::dm::cos(t), s = genfield::dm::sin(t);
    return {d.x * c - d.y * s, d.x * s + d.y * c, d.z};
}

// planet::System::tide at p with the planet turned on by `step`: the same two bulges, the moon's once
// per kLunarDay steps and the sun's once per kSolarDay.
inline double rawTide(const Sky& sky, planet::V p, int64_t step)
{
    const int64_t s = step < 0 ? 0 : step;
    const planet::V m = spinOf(sky.moon, -double(s % kLunarDay) / kLunarDay);
    const planet::V n = spinOf(sky.sun, -double(s % kSolarDay) / kSolarDay);
    auto force = [&](planet::V d) { return 1.5 * p.dot(d) * p.dot(d) - .5; };
    return sky.lunar * force(m) + .46 * force(n);
}

class Tide
{
public:
    Tide() : Tide(Sky{}, authoredPoint(), 140) {}
    Tide(const Sky& sky, planet::V point, double msl) : S(sky), P(point.unit()), Msl(msl)
    {
        double lo = 1e300, hi = -1e300;
        std::vector<double> raw(static_cast<size_t>(kWindow));
        for (int k = 0; k < kWindow; ++k)
        {
            raw[size_t(k)] = rawTide(S, P, k);
            lo = std::min(lo, raw[size_t(k)]), hi = std::max(hi, raw[size_t(k)]);
        }
        Mid = (hi + lo) / 2, Half = std::max((hi - lo) / 2, 1e-6);
        // A site far from the bulges' path sees less range; keep enough to cover the shortcut.
        Factor = std::clamp(Half / (0.75 * (S.lunar + .46)), 0.55, 1.0);
        Amp = kSpringHalfRange * Factor;
        Sorted.resize(raw.size());
        for (size_t k = 0; k < raw.size(); ++k)
            Sorted[k] = levelOfRaw(raw[k]);
        HighStep = int(std::max_element(raw.begin(), raw.end()) - raw.begin());
        LowStep = int(std::min_element(raw.begin(), raw.end()) - raw.begin());
        std::sort(Sorted.begin(), Sorted.end());
    }

    double level(int64_t step) const { return levelOfRaw(rawTide(S, P, step)); }
    double msl() const { return Msl; }
    double amplitude() const { return Amp; }
    double siteFactor() const { return Factor; }
    double highest() const { return Sorted.back(); }
    double lowest() const { return Sorted.front(); }
    // The steps of the highest spring high water and the lowest spring low water in the first window.
    int springHigh() const { return HighStep; }
    int springLow() const { return LowStep; }
    bool rising(int64_t step) const { return level(step + 1) > level(step); }
    // 0 at the lowest spring low water, 1 at the highest spring high water.
    double phase(int64_t step) const { return std::clamp((level(step) - lowest()) / std::max(highest() - lowest(), 1e-6), 0.0, 1.0); }
    // The highest water of the last whole cycle up to this step: where the wrack lies.
    double lastHigh(int64_t step) const
    {
        double h = -1e300;
        for (int64_t s = std::max<int64_t>(0, step - kCycle + 1); s <= step; ++s)
            h = std::max(h, level(s));
        return h;
    }
    double lastLow(int64_t step) const
    {
        double l = 1e300;
        for (int64_t s = std::max<int64_t>(0, step - kCycle + 1); s <= step; ++s)
            l = std::min(l, level(s));
        return l;
    }
    // Share of the spring-neap window in which ground at z stands above the water.
    double exposure(double z) const
    {
        return double(std::lower_bound(Sorted.begin(), Sorted.end(), z) - Sorted.begin()) / double(Sorted.size());
    }
    const Sky& sky() const { return S; }
    planet::V point() const { return P; }

private:
    double levelOfRaw(double r) const { return Msl + Amp * (r - Mid) / Half; }

    Sky S;
    planet::V P;
    double Msl = 140, Mid = 0, Half = 1, Factor = 1, Amp = kSpringHalfRange;
    int HighStep = 0, LowStep = 0;
    std::vector<double> Sorted;
};

// ------------------------------------------------------------------------------------------------
// Seams: what the coast reads from the planet and from a river.

// The river that feeds the estuary. Authored by default; from the planet cell's rain, or from
// Watercourse's channel query (UWatercourseFeature::ChannelAt) where its river meets the coast.
struct RiverMouth
{
    double fill = 0.7;       // Share of bankfull now, 0-1.
    double depth = 30;       // Bankfull centre depth, cm.
    double halfWidth = 70;   // Bankfull half width where it enters the estuary, cm.
    std::string source = "authored";
};

inline RiverMouth fromChannel(const course::Ground::Channel& c)
{
    RiverMouth r;
    if (!c.found)
        return r;
    r.fill = std::clamp(c.fill, 0.0, 1.0);
    r.depth = std::clamp(c.depth, 10.0, 80.0);
    r.halfWidth = std::clamp(c.halfWidth, 30.0, 160.0);
    r.source = "watercourse";
    return r;
}

struct Site
{
    double dirX = 1, dirY = 0;   // Seaward on the field, a unit field axis.
    planet::V point = authoredPoint();
    Sky sky;
    double wave = 0.7;           // Open-sea wave energy, 0-1.
    double sediment = 40;        // planet::Cell::sediment, m: a sandier coast has a longer spit.
    RiverMouth river;
    std::string source = "authored";
};

// The test field: seaward along +X, away from the arena's starts, so riders come in over the land.
inline Site authored() { return Site{}; }

inline void snapToAxis(double& x, double& y)
{
    if (std::abs(x) >= std::abs(y))
        x = x < 0 ? -1 : 1, y = 0;
    else
        y = y < 0 ? -1 : 1, x = 0;
}

// What the planet says where a field sits: (x, y) are planet field coordinates on `face`. The sky and
// the point give the tide; the drainage gives the seaward direction (snapped to a field axis, never
// towards the arena's starts); rain gives the river's fill.
inline Site fromPlanet(const planetground::Snapshot& s, int face, double x, double y, const planetground::Scale& scale = {})
{
    Site site;
    site.source = "planet";
    if (!s.world)
        return site.source = "authored (no snapshot)", site;
    const planet::World& w = *s.world;
    const double S = planetground::cmPerFaceUnit(scale);
    site.point = planet::cube(face, x / S, y / S);
    site.sky = skyOf(w.sky);
    const stream::Drainage d = stream::drainage(s, face, x, y, scale);
    if (d.ok())
        site.dirX = d.dirX, site.dirY = d.dirY;
    snapToAxis(site.dirX, site.dirY);
    // Never out to sea towards the arena's starts (-X): riders must arrive over the land. Turn such a
    // coast to the side the drainage leans towards.
    if (site.dirX < 0)
        site.dirX = 0, site.dirY = d.ok() && d.dirY < 0 ? -1 : 1;
    const planet::Cell& c = w.cells[size_t(w.grid.nearest(site.point))];
    site.sediment = c.sediment;
    site.river.fill = std::clamp(0.35 + 0.65 * c.meanRain / 0.1, 0.35, 1.0);
    site.river.source = "planet";
    site.wave = std::clamp(0.5 + 0.4 * genfield::detail::smoothstep(0.3, 0.7, std::abs(site.point.z)), 0.0, 1.0);
    return site;
}

// ------------------------------------------------------------------------------------------------
// The coast.

enum class Zone : uint8_t
{
    Land,
    Dune,
    Beach,     // Sand between the dunes and the low-water line.
    TidalFlat, // Sand and mud flats at the delta.
    Shoal,
    Seabed,
    Reef,
    Rock,      // Headland, cliffs and the inlet's outer wall.
    Shelf,     // The stepped bench along the cliff foot: the low shortcut.
    RockPool,
    Inlet,
    River,
    SpringPool,
    Estuary,
    Creek,
    Distributary,
    Mudflat,
    SaltMarsh,
    Lagoon,
    Spit,
    Stack,
    Ramp,      // The high route's ramp and the inlet landing.
};

inline const char* name(Zone z)
{
    static const char* names[] = {"land", "dune", "beach", "tidal flat", "shoal", "seabed", "reef", "rock", "shelf", "rock pool", "inlet",
                                  "river", "spring pool", "estuary", "creek", "distributary", "mudflat", "salt marsh", "lagoon", "spit",
                                  "stack", "ramp"};
    return names[size_t(z)];
}

// Heights above the field's baseZ, cm. The arena floor sits at baseZ - 2, so nothing goes below it.
struct Design
{
    uint64_t seed = 73;
    double msl = 140;        // Mean sea level.
    double land = 300;       // Back of the beach and the plain behind it.
    double ridge = 420;      // Headland top.
    double landing = 270;    // The inlet landing, where both routes end.
    double crest = 135;      // The low shortcut's lowest point.
    double floor = 4;        // Deepest seabed.
    double ramp = 1000;      // Landward rim ramp down to baseZ.
    double reliefKeep = 0.25;
    double beachSlope = 0.13;
};

struct Wall
{
    enum Kind : uint8_t
    {
        Rim,     // Field edge over water that never leaves or a drop of more than 60 cm.
        Closure, // Across the low shortcut's crest, with collision only while it is closed.
    } kind = Rim;
    uint64_t id = 0;
    double x = 0, y = 0, z = 0; // Centre.
    double yaw = 0;             // Degrees, along the long side.
    double halfLength = 0, halfWidth = kWallHalfWidth, halfHeight = kWallHalfHeight;
};

// What #39 reads at a point.
struct Reading
{
    Zone zone = Zone::Land;
    double ground = 0;      // World Z.
    double level = 0;       // World Z of the water here now (tide, river or pool).
    double tide = 0;        // World Z of the sea now.
    double depth = 0;       // level - ground; negative when dry.
    bool wet = false;
    double phase = 0;       // 0 lowest spring low water, 1 highest spring high water.
    bool rising = false;
    double salinity = 0;    // Proxy, 0 fresh to 1 open sea.
    double exposure = 1;    // Share of the spring-neap window this ground is out of the water.
    double waveEnergy = 0;  // 0 calm to 1 open breaking surf; 0 when dry.
};

// Breakers, wave crests and the foam line at one step.
struct Surf
{
    enum Kind : uint8_t
    {
        Crest,
        Breaker,
        Foam,
    } kind = Breaker;
    double x = 0, y = 0, z = 0;
    double dirX = 1, dirY = 0; // Towards the shore.
    double size = 1, energy = 1;
    int line = 0;              // Which radial line across the bay.
};

// Wrack, shells and the rest of the strandline kit.
struct Item
{
    enum Kind : uint8_t
    {
        Wrack,     // On the last high-water line.
        Kelp,      // Strands on the last high-water line.
        Shells,    // Patches between the last low and high water.
        Driftwood, // Forks on the highest spring line and in the lee of the rocks.
        Barnacles, // A band on the cliff foot between mean sea level and spring high water.
        DuneGrass,
    } kind = Wrack;
    uint64_t id = 0;
    double x = 0, y = 0, z = 0;
    double yaw = 0, size = 1;
};

inline const char* name(Surf::Kind k)
{
    static const char* names[] = {"crest", "breaker", "foam"};
    return names[k];
}

inline const char* name(Item::Kind k)
{
    static const char* names[] = {"wrack", "kelp", "shells", "driftwood", "barnacles", "dune grass"};
    return names[k];
}

namespace detail
{
using genfield::detail::clamp01;
using genfield::detail::lerp;
using genfield::detail::smooth;
using genfield::detail::smoothstep;

inline double hypot2(double x, double y) { return std::sqrt(x * x + y * y); }
inline double bump(double d, double halfWidth) { return smooth(1 - std::abs(d) / halfWidth); }

struct Near
{
    double distance = 1e300;
    double t = 0;       // Arc length along the line to the nearest point.
    double tx = 1, ty = 0;
    double px = 0, py = 0;
};

inline Near nearest(const Line& l, double x, double y)
{
    Near n;
    if (l.p.size() < 2)
        return n;
    const Line::Near m = l.nearest(x, y);
    const P2 a = l.p[m.segment], b = l.p[m.segment + 1];
    const double len = hypot2(b.x - a.x, b.y - a.y);
    n.distance = m.distance;
    n.t = l.s[m.segment] + m.along * len;
    n.tx = len > 0 ? (b.x - a.x) / len : 1, n.ty = len > 0 ? (b.y - a.y) / len : 0;
    n.px = lerp(a.x, b.x, m.along), n.py = lerp(a.y, b.y, m.along);
    return n;
}

inline Line line(std::initializer_list<P2> points)
{
    Line l;
    l.p.assign(points);
    l.finish();
    return l;
}

inline constexpr uint32_t kItems = genfield::layerId("tidalcoast.items");
inline constexpr uint32_t kWalls = genfield::layerId("tidalcoast.walls");
} // namespace detail

class Ground final : public genfield::Ground
{
public:
    Ground(std::shared_ptr<const genfield::Ground> base, const genfield::Layout& layout, const Site& site, const Design& design)
        : Base(std::move(base)), L(layout), Si(site), D(design)
    {
        Dx = Si.dirX, Dy = Si.dirY;
        snapToAxis(Dx, Dy);
        Cx = L.originX + L.patchesX * L.patchSize / 2, Cy = L.originY + L.patchesY * L.patchSize / 2;
        const double w = L.patchesX * L.patchSize / 2, h = L.patchesY * L.patchSize / 2;
        Ha = Dx != 0 ? w : h, Hq = Dx != 0 ? h : w;
        B = L.baseZ;
        T = Tide(Si.sky, Si.point, B + D.msl);
        lay();
        // The base ground's mean over the field, so only its relief is kept.
        double sum = 0;
        int n = 0;
        for (int j = 0; j <= 8; ++j)
            for (int i = 0; i <= 8; ++i, ++n)
                sum += Base->height(L.originX + L.patchesX * L.patchSize * i / 8, L.originY + L.patchesY * L.patchSize * j / 8);
        BaseMean = sum / n;
        flood();
    }

    // -------------------------------------------------------------------------------- Ground
    double height(double x, double y) const override
    {
        const double a = canonA(x, y), q = canonQ(x, y);
        double z = shaped(a, q);
        // A share of the base ground's own relief, on high land only, so every tide line is designed.
        const double keep = detail::smoothstep(T.highest() + 20, T.highest() + 80, z);
        if (keep > 0)
            z += keep * std::clamp(D.reliefKeep * (Base->height(x, y) - BaseMean), -40.0, 40.0);
        // Down to the arena floor at the landward rim, where riders come in.
        const double p = rampOf(a);
        return B + (z - B) * p;
    }

    void weights(double x, double y, genfield::Sample& out) const override
    {
        Base->weights(x, y, out);
        const double a = canonA(x, y), q = canonQ(x, y);
        const Zone z = zoneOf(a, q);
        const double g = height(x, y);
        out.path = 0;
        switch (z)
        {
        case Zone::Dune:
        case Zone::Spit:
            out.path = 0.62, out.soil = 0.25, out.wetness = 0.2;
            break;
        case Zone::Beach:
        case Zone::TidalFlat:
        case Zone::Shoal:
            // Dry sand above spring high water; darker wet sand below it.
            out.path = g > T.highest() ? 0.62 : 0.45;
            out.wetness = g > T.highest() ? 0.3 : 0.6;
            out.soil = 0.2;
            break;
        case Zone::SaltMarsh:
            out.wetness = 0.9, out.soil = 0.75;
            break;
        case Zone::Mudflat:
            out.wetness = 0.75, out.soil = 0.15, out.path = 0.32;
            break;
        case Zone::Shelf:
        case Zone::RockPool:
        case Zone::Rock:
        case Zone::Stack:
        case Zone::Reef:
            out.soil = 0.1, out.wetness = std::min(out.wetness, 0.4);
            break;
        case Zone::Ramp:
            out.path = 0.62, out.soil = 0.3;
            break;
        default:
            break;
        }
        // Water and the wet ground beside it: nothing is placed under the sea or in a channel.
        if (g < T.highest() || z == Zone::River || z == Zone::SpringPool)
            out.exclusion = std::max(out.exclusion, stream::kWaterExclusion);
        out.wetness = std::max(out.wetness, 1 - detail::smoothstep(T.highest() - 10, T.highest() + 120, g));
    }

    // ------------------------------------------------------------------------------- Queries
    const genfield::Layout& layout() const { return L; }
    const Site& site() const { return Si; }
    const Design& design() const { return D; }
    const Tide& tide() const { return T; }
    double baseZ() const { return B; }
    double canonA(double x, double y) const { return (x - Cx) * Dx + (y - Cy) * Dy; }
    double canonQ(double x, double y) const { return -(x - Cx) * Dy + (y - Cy) * Dx; }
    P2 worldOf(double a, double q) const { return {Cx + a * Dx - q * Dy, Cy + a * Dy + q * Dx}; }
    double halfAlong() const { return Ha; }
    double halfAcross() const { return Hq; }

    Zone zoneAt(double x, double y) const { return zoneOf(canonA(x, y), canonQ(x, y)); }

    // Routes in world positions: the low shortcut over the shelf and round the headland's tip, and
    // the high route up the headland and down the ramp. Both end at the inlet landing.
    Line lowRoute() const { return toWorld(LowRoute); }
    Line highRoute() const { return toWorld(HighRoute); }
    P2 crest() const { return worldOf(CrestA, CrestQ); }
    P2 landing() const { return worldOf(LandingA, LandingQ); }
    // Where a rider from the arena's starts comes onto the field: the landward rim, in line with the
    // high route's start.
    P2 entry() const { return worldOf(-Ha - 250, HighRoute.p.front().y); }
    // Which side of the closure line a point is on, near the headland's tip: +1 the bay's side, -1 the
    // inlet's, 0 away from the tip (landward of it).
    int crestSide(double x, double y) const
    {
        if (canonA(x, y) < CrestA - 350)
            return 0;
        return canonQ(x, y) > CrestQ ? 1 : -1;
    }
    // The low shortcut's crest height on the built ground, and whether the water there is too deep.
    double crestHeight() const { const P2 c = crest(); return height(c.x, c.y); }
    double crestDepth(double level) const { return level - crestHeight(); }
    bool closed(double level) const { return crestDepth(level) > kWadeLimit; }
    bool closedAt(int64_t step) const { return closed(T.level(step)); }

    // Water at a point for a tide level: the sea's, the river's or a rock pool's.
    stream::Water water(double x, double y, double tideLevel) const
    {
        const double a = canonA(x, y), q = canonQ(x, y);
        double cx = 0, cy = 0, speed = 0;
        const double own = ownLevel(a, q, cx, cy, speed);
        return waterOf(height(x, y), seaOpen(x, y) ? tideLevel : -1e300, tideLevel, own, cx, cy, speed);
    }
    stream::Water waterAt(double x, double y, int64_t step) const { return water(x, y, T.level(step)); }

    // The water sheet over lattice cells [x0, x1) x [y0, y1) at a tide level, from corners cached at
    // build time: the same answer as stream::waterSheetOf(sheet(level), ...) without any ground query.
    std::vector<stream::WaterVertex> sheetAt(double tideLevel, const genfield::Region& r) const
    {
        std::vector<stream::WaterVertex> out;
        struct Corner
        {
            stream::WaterVertex v;
            bool wet = false;
        };
        auto corner = [&](int64_t i, int64_t j) {
            const double x = genfield::latticeX(L, i), y = genfield::latticeY(L, j);
            if (i < 0 || j < 0 || i > Nx || j > Ny)
            {
                const stream::Water w = water(x, y, tideLevel);
                return Corner{{x, y, w.level, w.depth, w.foam}, w.wet && w.depth > 0.5};
            }
            const size_t k = size_t(j * (Nx + 1) + i);
            const stream::Water w = waterOf(H[k], Sea[k] ? tideLevel : -1e300, tideLevel, Own[k], 0, 0, 0);
            return Corner{{x, y, w.level, w.depth, w.foam}, w.wet && w.depth > 0.5};
        };
        for (int64_t j = r.y0; j < r.y1; ++j)
            for (int64_t i = r.x0; i < r.x1; ++i)
            {
                const Corner c00 = corner(i, j), c10 = corner(i + 1, j), c01 = corner(i, j + 1), c11 = corner(i + 1, j + 1);
                if (!(c00.wet || c10.wet || c01.wet || c11.wet))
                    continue;
                if (genfield::risingDiagonal(i, j))
                    out.insert(out.end(), {c00.v, c11.v, c10.v, c00.v, c01.v, c11.v});
                else
                    out.insert(out.end(), {c00.v, c01.v, c10.v, c10.v, c01.v, c11.v});
            }
        return out;
    }

    // Height of the built triangles (the rendered and colliding mesh) under a point, from corners
    // cached at build time. Outside the field it asks the ground.
    double builtHeight(double x, double y) const
    {
        const double gx = (x - L.originX) / L.cell, gy = (y - L.originY) / L.cell;
        const auto i = static_cast<int64_t>(std::floor(gx)), j = static_cast<int64_t>(std::floor(gy));
        if (i < 0 || j < 0 || i >= Nx || j >= Ny)
            return height(x, y);
        const double tx = std::clamp(gx - double(i), 0.0, 1.0), ty = std::clamp(gy - double(j), 0.0, 1.0);
        auto h = [&](int64_t a, int64_t b) { return H[size_t(b * (Nx + 1) + a)]; };
        const double h00 = h(i, j), h10 = h(i + 1, j), h01 = h(i, j + 1), h11 = h(i + 1, j + 1);
        if (genfield::risingDiagonal(i, j))
            return tx >= ty ? h00 + tx * (h10 - h00) + ty * (h11 - h10) : h00 + ty * (h01 - h00) + tx * (h11 - h01);
        return tx + ty <= 1 ? h00 + tx * (h10 - h00) + ty * (h01 - h00) : h11 + (1 - tx) * (h01 - h11) + (1 - ty) * (h10 - h11);
    }

    // A source for stream::waterSheetOf at one tide level.
    struct Sheet
    {
        const Ground* g = nullptr;
        double level = 0;
        stream::Water water(double x, double y) const { return g->water(x, y, level); }
    };
    Sheet sheet(double level) const { return {this, level}; }

    // The read-only query for #39: tide, depth, salinity, exposure and wave energy at a point now.
    Reading readingAt(double x, double y, int64_t step) const
    {
        Reading r;
        const double a = canonA(x, y), q = canonQ(x, y);
        r.zone = zoneOf(a, q);
        r.tide = T.level(step);
        const stream::Water w = water(x, y, r.tide);
        r.ground = height(x, y);
        r.level = w.level, r.depth = w.depth, r.wet = w.wet;
        r.phase = T.phase(step), r.rising = T.rising(step);
        r.exposure = T.exposure(r.ground);
        r.salinity = salinity(a, q, r, step);
        r.waveEnergy = r.wet ? waveEnergy(a, q, r.depth) : 0;
        return r;
    }

    // ------------------------------------------------------------------------------- Walls
    std::vector<Wall> rimWalls() const
    {
        std::vector<Wall> out;
        const double inset = 25, step = 200;
        // Seaward rim, then both sides; never the landward rim, where riders come in.
        struct Side
        {
            double a0, q0, a1, q1;
        };
        const Side sides[] = {{Ha - inset, -Hq, Ha - inset, Hq}, {-Ha, Hq - inset, Ha, Hq - inset}, {-Ha, -Hq + inset, Ha, -Hq + inset}};
        int index = 0;
        for (const Side& s : sides)
        {
            const double len = detail::hypot2(s.a1 - s.a0, s.q1 - s.q0);
            const int n = int(std::ceil(len / step));
            for (int k = 0; k < n; ++k, ++index)
            {
                const double t0 = double(k) / n, t1 = double(k + 1) / n;
                const double a0 = detail::lerp(s.a0, s.a1, t0), q0 = detail::lerp(s.q0, s.q1, t0);
                const double a1 = detail::lerp(s.a0, s.a1, t1), q1 = detail::lerp(s.q0, s.q1, t1);
                if (!rimNeedsWall(a0, q0, a1, q1))
                    continue;
                out.push_back(wallBetween(Wall::Rim, uint64_t(index), a0, q0, a1, q1));
            }
        }
        return out;
    }

    // Across the shortcut at its crest, from inside the headland's cliff to the seaward rim, so a
    // rider cannot wade round it. Their collision is on only while closed(level).
    std::vector<Wall> closureWalls() const
    {
        std::vector<Wall> out;
        const double a0 = TipA + 260, a1 = Ha - 45;
        const int n = int(std::ceil((a1 - a0) / 100));
        for (int k = 0; k < n; ++k)
            out.push_back(wallBetween(Wall::Closure, uint64_t(1000 + k), detail::lerp(a0, a1, double(k) / n), CrestQ,
                                      detail::lerp(a0, a1, double(k + 1) / n), CrestQ));
        return out;
    }

    // Would this rim segment's wall stand over real water or a real drop? Public for the tests.
    bool rimNeedsWall(double a0, double q0, double a1, double q1) const
    {
        for (int k = 0; k <= 4; ++k)
        {
            const double a = detail::lerp(a0, a1, k / 4.0), q = detail::lerp(q0, q1, k / 4.0);
            const P2 w = worldOf(a, q);
            const double g = height(w.x, w.y);
            // A drop off the diorama, or sea that never leaves (not a dry hollow below low water).
            if (g - B > 60 || (g < T.lowest() - 20 && seaOpen(w.x, w.y)))
                return true;
        }
        return false;
    }

    // ------------------------------------------------------------------------------- Surf and kit
    // Crests, breakers and the foam line across the open bay at one tide level. Each faces the shore.
    std::vector<Surf> surf(double level) const
    {
        std::vector<Surf> out;
        const double energy = Si.wave;
        const double breakDepth = 18 + 30 * energy;
        for (int k = 0; k <= 36; ++k)
        {
            // Radial lines from the bay's centre, across the crescent between the headland and the delta.
            const double ang = detail::lerp(BayA0, BayA1, k / 36.0);
            const double ux = -genfield::dm::cos(ang), uy = genfield::dm::sin(ang); // Outwards: towards the shore.
            const P2 d = dirOf(ux, uy);
            bool crest = false, breaker = false;
            P2 prev{0, 0};
            double prevDepth = -1;
            for (double r = BayR - 1500; r < BayR + 600; r += 10)
            {
                const double a = BayCa + ux * r, q = BayCq + uy * r;
                if (a > Ha - 60 || std::abs(q) > Hq - 60)
                    continue;
                const P2 w = worldOf(a, q);
                const double depth = level - builtHeight(w.x, w.y);
                // Waves steepen and break only where the bed rises towards the shore.
                const bool shoaling = builtHeight(w.x + 80 * d.x, w.y + 80 * d.y) > builtHeight(w.x - 80 * d.x, w.y - 80 * d.y) + 1;
                if (!crest && shoaling && depth < 2.2 * breakDepth && depth > breakDepth)
                {
                    crest = true;
                    out.push_back({Surf::Crest, w.x, w.y, level, d.x, d.y, 1.4, energy * 0.6, k});
                }
                if (!breaker && shoaling && depth <= breakDepth && depth > 6)
                {
                    breaker = true;
                    out.push_back({Surf::Breaker, w.x, w.y, level, d.x, d.y, 1.0 + energy, energy, k});
                }
                if (depth <= 5)
                {
                    // The water's edge: here, or the last wet sample if the ground rose past it.
                    if (depth > 0)
                        out.push_back({Surf::Foam, w.x, w.y, level, d.x, d.y, 0.8, energy * 0.4, k});
                    else if (prevDepth > 0 && prevDepth <= 12)
                        out.push_back({Surf::Foam, prev.x, prev.y, level, d.x, d.y, 0.8, energy * 0.4, k});
                    break;
                }
                prev = w, prevDepth = depth;
            }
        }
        return out;
    }

    // The strandline kit at one step: wrack and kelp on the last high-water line, shells between the
    // last low and high water, driftwood on the highest spring line and in the lee of the rocks, a
    // barnacle band on the cliff foot and grass on the dunes. Ids are stable for a given line.
    std::vector<Item> items(int64_t step) const
    {
        std::vector<Item> out;
        const double high = T.lastHigh(step), low = T.lastLow(step);
        auto rand01 = [&](uint64_t id, uint32_t salt) { return genfield::unit(genfield::mix(id ^ genfield::mix(D.seed ^ salt))); };
        auto add = [&](Item::Kind kind, uint64_t index, double a, double q, double size) {
            const P2 w = worldOf(a, q);
            Item it;
            it.kind = kind;
            it.id = genfield::mix(genfield::mix(D.seed ^ detail::kItems) ^ (uint64_t(kind) << 32) ^ index);
            it.x = w.x, it.y = w.y, it.z = builtHeight(w.x, w.y);
            it.yaw = 360 * rand01(it.id, 1);
            it.size = size * (0.7 + 0.6 * rand01(it.id, 2));
            out.push_back(it);
        };
        for (int k = 0; k <= 60; ++k)
        {
            const double ang = detail::lerp(BayA0, BayA1, k / 60.0);
            const double ux = -genfield::dm::cos(ang), uy = genfield::dm::sin(ang);
            const uint64_t index = uint64_t(k);
            double r = 0;
            if (radialContour(ux, uy, high, r))
            {
                const double j = rand01(index, 3) - 0.5;
                add(Item::Wrack, index, BayCa + ux * (r + 10 * j), BayCq + uy * (r + 10 * j), 1);
                if (k % 3 == 0)
                    add(Item::Kelp, index, BayCa + ux * (r - 15), BayCq + uy * (r - 15), 1);
            }
            if (k % 4 == 1 && radialContour(ux, uy, detail::lerp(low, high, 0.3 + 0.4 * rand01(index, 4)), r))
                add(Item::Shells, index, BayCa + ux * r, BayCq + uy * r, 1);
            if (k % 7 == 2 && radialContour(ux, uy, T.highest(), r))
                add(Item::Driftwood, index, BayCa + ux * (r + 20), BayCq + uy * (r + 20), 1.2);
            if (k % 2 == 0 && radialContour(ux, uy, B + D.land - 30, r))
                add(Item::DuneGrass, index, BayCa + ux * (r + 60 + 80 * rand01(index, 5)), BayCq + uy * (r + 60 + 80 * rand01(index, 5)), 1);
        }
        // Driftwood forks in the lee of the headland's shelf, above spring high water.
        for (int k = 0; k < 3; ++k)
            add(Item::Driftwood, uint64_t(500 + k), LowRoute.p.front().x - 750 - 80 * k, LowRoute.p.front().y + 160 + 40 * k, 1.3);
        // The barnacle band on the cliff foot, both sides of the headland.
        for (int k = 0; k < 24; ++k)
        {
            const double a = detail::lerp(TipA - 1200, TipA, k / 23.0);
            for (int side = -1; side <= 1; side += 2)
            {
                double q = 0;
                if (cliffContour(a, side, detail::lerp(T.msl(), T.highest(), 0.4 + 0.3 * rand01(uint64_t(k * 2 + (side > 0)), 6)), q))
                    add(Item::Barnacles, uint64_t(700 + k * 2 + (side > 0)), a, q, 1);
            }
        }
        return out;
    }

    // Sea stacks out beyond the field: silhouettes only, no collision. World positions and heights.
    struct Silhouette
    {
        double x = 0, y = 0, base = 0, top = 0, radius = 0;
    };
    std::vector<Silhouette> distantStacks() const
    {
        std::vector<Silhouette> out;
        const double spots[][4] = {{Ha + 4200, -1800, 1100, 520}, {Ha + 6500, 900, 1500, 700}, {Ha + 9000, -400, 900, 600}};
        for (const auto& s : spots)
        {
            const P2 w = worldOf(s[0], s[1]);
            out.push_back({w.x, w.y, B, B + s[2], s[3]});
        }
        return out;
    }
    // In-field stacks: world position, radius and top.
    std::vector<Silhouette> stacks() const
    {
        std::vector<Silhouette> out;
        for (const Stack& s : Stacks)
        {
            const P2 w = worldOf(s.a, s.q);
            out.push_back({w.x, w.y, B + D.floor, s.top, s.r});
        }
        return out;
    }

    // The channel (river, estuary, delta finger, creek or lagoon mouth) at a canonical point, if any.
    struct Channel
    {
        bool found = false;
        double tx = 1, ty = 0; // Canonical, downstream.
        double level = 0, bed = 0, halfWidth = 0, along = 0; // along: 0 river head to 1 delta.
        bool fresh = false; // Carries the river's water; creeks and the lagoon's mouth only the tide's.
        Zone zone = Zone::River;
    };
    Channel channelAt(double a, double q) const
    {
        Channel best;
        double bestGap = 1e300;
        for (const Chan& c : Chans)
        {
            if (c.line.outside(a, q, c.hw1 + 20))
                continue;
            const detail::Near n = detail::nearest(c.line, a, q);
            const double u = c.line.s.back() > 0 ? n.t / c.line.s.back() : 0;
            const double hw = detail::lerp(c.hw0, c.hw1, u);
            const double gap = n.distance - hw;
            if (gap > 0 || gap >= bestGap)
                continue;
            bestGap = gap;
            best.found = true;
            best.tx = n.tx, best.ty = n.ty;
            best.bed = B + detail::lerp(c.bed0, c.bed1, u);
            best.halfWidth = hw;
            best.level = best.bed + c.depth * (c.fresh ? Si.river.fill : 0.0);
            best.along = detail::lerp(c.along0, c.along1, u);
            best.zone = c.zone;
            best.fresh = c.fresh;
        }
        return best;
    }

    // True where the sea can reach at spring high water: lattice corners under it, joined to the
    // seaward rim through lower ground. Rock pools, the spring and the river hold their own water.
    bool seaOpen(double x, double y) const
    {
        const double fx = (x - L.originX) / L.cell, fy = (y - L.originY) / L.cell;
        const int64_t i = int64_t(std::floor(fx)), j = int64_t(std::floor(fy));
        for (int64_t dj = 0; dj <= 1; ++dj)
            for (int64_t di = 0; di <= 1; ++di)
            {
                const int64_t a = std::clamp<int64_t>(i + di, 0, Nx), b = std::clamp<int64_t>(j + dj, 0, Ny);
                if (Sea[size_t(b * (Nx + 1) + a)])
                    return true;
            }
        return false;
    }

private:
    void flood()
    {
        Nx = L.patchesX * genfield::cellsPerPatch(L), Ny = L.patchesY * genfield::cellsPerPatch(L);
        const double level = T.highest();
        H.assign(size_t((Nx + 1) * (Ny + 1)), 0);
        Own.assign(H.size(), -1e300);
        for (int64_t j = 0; j <= Ny; ++j)
            for (int64_t i = 0; i <= Nx; ++i)
            {
                const double x = genfield::latticeX(L, i), y = genfield::latticeY(L, j);
                double cx = 0, cy = 0, speed = 0;
                H[size_t(j * (Nx + 1) + i)] = height(x, y);
                Own[size_t(j * (Nx + 1) + i)] = ownLevel(canonA(x, y), canonQ(x, y), cx, cy, speed);
            }
        const std::vector<double>& h = H;
        Sea.assign(h.size(), 0);
        std::vector<int64_t> open;
        for (int64_t j = 0; j <= Ny; ++j)
            for (int64_t i = 0; i <= Nx; ++i)
                if (canonA(genfield::latticeX(L, i), genfield::latticeY(L, j)) > Ha - L.cell - 1 && h[size_t(j * (Nx + 1) + i)] < level)
                    Sea[size_t(j * (Nx + 1) + i)] = 1, open.push_back(j * (Nx + 1) + i);
        while (!open.empty())
        {
            const int64_t k = open.back();
            open.pop_back();
            const int64_t i = k % (Nx + 1), j = k / (Nx + 1);
            const int64_t ni[] = {i + 1, i - 1, i, i}, nj[] = {j, j, j + 1, j - 1};
            for (int m = 0; m < 4; ++m)
            {
                if (ni[m] < 0 || nj[m] < 0 || ni[m] > Nx || nj[m] > Ny)
                    continue;
                const int64_t n = nj[m] * (Nx + 1) + ni[m];
                if (Sea[size_t(n)] || h[size_t(n)] >= level)
                    continue;
                Sea[size_t(n)] = 1;
                open.push_back(n);
            }
        }
    }

    // The river's, the spring's or a rock pool's own water level here, or -1e300 where there is none.
    double ownLevel(double a, double q, double& cx, double& cy, double& speed) const
    {
        double level = -1e300;
        const Channel c = channelAt(a, q);
        if (c.found && c.fresh)
        {
            level = c.level;
            const P2 t = dirOf(c.tx, c.ty);
            cx = t.x, cy = t.y, speed = 30 + 40 * Si.river.fill;
        }
        if (SpringR > 0 && detail::hypot2(a - SpringA, q - SpringQ) < SpringR + 30)
            level = std::max(level, B + D.land - 15);
        for (const Pool& p : RockPools)
            if (detail::hypot2(a - p.a, q - p.q) < p.r)
                level = std::max(level, p.rim);
        return level;
    }

    stream::Water waterOf(double ground, double sea, double tide, double own, double cx, double cy, double speed) const
    {
        stream::Water w;
        w.wadeLimit = kWadeLimit;
        double level = sea;
        if (own > level)
            level = own;
        else
            cx = cy = speed = 0;
        if (level < -1e299)
            level = std::min(tide, ground); // Nowhere for water to come from: dry.
        w.level = level;
        w.depth = level - ground;
        w.wet = w.depth > 0;
        w.currentX = cx, w.currentY = cy, w.speed = w.wet ? speed : 0;
        w.foam = w.wet ? 1 - detail::smoothstep(0, 8, w.depth) : 0;
        return w;
    }

    struct Pool
    {
        double a, q, r, rim;
    };
    struct Stack
    {
        double a, q, r, top;
    };
    struct Chan
    {
        Line line;
        double hw0, hw1, bed0, bed1, depth; // Bed above baseZ.
        double along0, along1;
        bool fresh;
        Zone zone;
    };

    Line toWorld(const Line& c) const
    {
        Line out;
        for (const P2& p : c.p)
            out.p.push_back(worldOf(p.x, p.y));
        out.finish();
        return out;
    }
    P2 dirOf(double ta, double tq) const { return {ta * Dx - tq * Dy, ta * Dy + tq * Dx}; }

    double rampOf(double a) const
    {
        const double t = std::clamp((a + Ha) / D.ramp, 0.0, 1.0), e = 0.2;
        if (t < e)
            return t * t / (2 * e * (1 - e));
        if (t > 1 - e)
            return 1 - (1 - t) * (1 - t) / (2 * e * (1 - e));
        return (t - e / 2) / (1 - e);
    }

    void lay()
    {
        // The bay: a crescent of beach round a centre out to sea.
        BayCa = 2700, BayCq = 450, BayR = 2300;
        BayA0 = genfield::dm::atan2(-500.0 - BayCq, BayCa - 600.0); // Headland end of the sand.
        BayA1 = genfield::dm::atan2(1500.0 - BayCq, BayCa - 900.0); // Delta end.
        // The headland: a ridge from the plain to its tip, with the low route round its foot.
        // The tip stands far enough back from the crest that a horse held at the closure walls, from
        // either side, has room to turn round (tested): its 3 m body pivots about its middle.
        RidgeQ = -1050, TipA = 1000, RidgeTop = 180, CliffRun = 150;
        CrestA = TipA + 600, CrestQ = RidgeQ;
        LandingA = 420, LandingQ = -1520;
        LowRoute = detail::line({{500, -600}, {1150, -600}, {1450, -680}, {CrestA, CrestQ}, {1450, -1420}, {1150, -1520}, {LandingA, LandingQ}});
        HighRoute = detail::line({{-500, -300}, {-900, -700}, {-900, -1050}, {-250, -1050}, {-250, -1180}, {330, -1370}, {LandingA, LandingQ}});
        RampLine = detail::line({{-250, -1180}, {330, -1370}});
        CrestT = detail::nearest(LowRoute, CrestA, CrestQ).t;
        // Rock pools on the bay-side shelf, seaward of the route.
        RockPools = {{850, -470, 70, 0}, {1080, -455, 55, 0}, {1300, -560, 65, 0}};
        for (Pool& p : RockPools)
            p.rim = B + routeZ(detail::nearest(LowRoute, p.a, p.q).t) - 32;
        // The estuary side: spring, river, estuary, delta fingers, creeks, lagoon and spit.
        SpringA = -900, SpringQ = 950, SpringR = 110;
        const double spit = std::clamp(Si.sediment / 80, 0.0, 1.0);
        SpitLine = detail::line({{1100, Hq + 50}, {980, 1750}, {870 - 80 * spit, 1520 - 120 * spit}, {930 - 80 * spit, 1400 - 120 * spit}});
        const double rd = Si.river.depth, rhw = std::max(60.0, Si.river.halfWidth * 0.9);
        Chans.push_back({detail::line({{-850, 980}, {-650, 1080}, {-450, 1140}, {-250, 1150}}), rhw * 0.7, rhw, 250, 165, rd, 0, 0.25, true, Zone::River});
        Chans.push_back({detail::line({{-250, 1150}, {150, 1200}, {500, 1250}, {800, 1250}}), rhw, 260, 165, 52, rd, 0.25, 0.8, true, Zone::Estuary});
        Chans.push_back({detail::line({{780, 1250}, {1050, 1050}, {1350, 900}}), 80, 70, 60, 30, rd * 0.6, 0.8, 1, true, Zone::Distributary});
        Chans.push_back({detail::line({{780, 1250}, {1080, 1270}, {1400, 1260}}), 80, 70, 60, 30, rd * 0.6, 0.8, 1, true, Zone::Distributary});
        Chans.push_back({detail::line({{780, 1250}, {1000, 1420}, {1150, 1480}}), 70, 60, 60, 35, rd * 0.5, 0.8, 1, true, Zone::Distributary});
        Chans.push_back({detail::line({{-100, 1160}, {-150, 900}, {-80, 720}}), 40, 22, 160, 185, 0, 0.35, 0.35, false, Zone::Creek});
        Chans.push_back({detail::line({{250, 1220}, {300, 1450}, {200, 1620}}), 45, 25, 150, 180, 0, 0.5, 0.5, false, Zone::Creek});
        Chans.push_back({detail::line({{450, 1240}, {560, 1050}, {520, 860}}), 40, 22, 140, 175, 0, 0.6, 0.6, false, Zone::Creek});
        Chans.push_back({detail::line({{600, 1260}, {600, 1500}, {560, 1700}}), 90, 120, 100, 92, 0, 0.75, 0.75, false, Zone::Lagoon});
        // Stacks: one off the headland's tip, one in the bay.
        Stacks = {{1820, -180, 110, B + 500}, {1850, 250, 90, B + 430}};
    }

    // Height of the low route's surface above baseZ at arc length t: lowest at the crest, rising to the
    // beach and, more steeply, to the landing, so a rider caught by the tide can always walk out.
    double routeZ(double t) const
    {
        const double total = LowRoute.s.back();
        if (t <= CrestT)
            return D.crest + (158 - D.crest) * (CrestT - t) / std::max(CrestT, 1.0);
        return D.crest + (D.landing - D.crest) * (t - CrestT) / std::max(total - CrestT, 1.0);
    }

    // The designed coast, in canonical coordinates, before the landward ramp and kept relief.
    double shaped(double a, double q) const
    {
        const double msl = B + D.msl, land = B + D.land, floorZ = B + D.floor;
        // 1. The bay's crescent: beach, then seabed sloping to the floor.
        const double r = detail::hypot2(a - BayCa, q - BayCq), d = BayR - r;
        double beach = msl - D.beachSlope * std::min(d, 900.0) - 0.05 * std::max(0.0, d - 900);
        double z = std::max(floorZ, std::min(land, beach));
        // Dunes at the back of the beach.
        z += 35 * detail::bump(d + 1150, 200) * detail::smoothstep(1100, 800, std::abs(q - 300));
        // An offshore shoal bar, out of the water at low springs.
        if (const double bar = detail::bump(d - 520, 220) * detail::smoothstep(1700, 1100, std::abs(q - 500)); bar > 0)
            z = std::max(z, msl - D.beachSlope * d + 38 * bar);
        // A reef base, always under water.
        z = std::max(z, floorZ + 42 * detail::bump(detail::hypot2(a - 1500, q + 150), 260));
        // 2. The inlet: a narrow rocky cut on the headland's far side, deep at its mouth.
        {
            const double axis = -1540, hw = detail::lerp(170, 200, detail::smoothstep(650, 1400, a));
            const double floorIn = B + detail::lerp(150, 20, detail::smoothstep(650, 1400, a));
            const double edge = std::abs(q - axis) - hw;
            if (a > 600 && edge < 40)
                z = std::min(z, detail::lerp(floorIn, z, detail::smoothstep(0, 40, edge)));
        }
        // 3. The stepped shelf along the low route.
        {
            const detail::Near n = detail::nearest(LowRoute, a, q);
            if (n.distance < 600)
            {
                const double top = B + routeZ(n.t);
                double bench = n.distance <= 120 ? top : n.distance <= 230 ? top - 30 : top - 30 - 0.7 * (n.distance - 230);
                z = std::max(z, bench);
            }
        }
        // 4. The headland ridge with sheer cliffs, rising from the plain towards its tip.
        {
            const double along = std::clamp(a, -1600.0, TipA);
            const double dist = detail::hypot2(a - along, q - RidgeQ);
            const double top = B + detail::lerp(D.land, D.ridge, detail::smoothstep(-1100, -300, along));
            const double drop = (top - (B + D.crest - 15)) / CliffRun;
            const double ridge = dist <= RidgeTop ? top : top - (dist - RidgeTop) * drop;
            z = std::max(z, ridge);
        }
        // 5. The inlet's outer wall along the far side.
        z = std::max(z, B + 330 - std::max(0.0, q + 1720) * 2.5);
        // 6. The ramp from the ridge down to the landing, and the landing itself.
        {
            const detail::Near n = detail::nearest(RampLine, a, q);
            const double u = std::clamp(n.t / RampLine.s.back(), 0.0, 1.0);
            const double rz = B + detail::lerp(D.ridge, D.landing, u);
            if (n.distance < 170)
                z = detail::lerp(rz, z, detail::smoothstep(130, 170, n.distance));
            const double l = detail::hypot2(a - LandingA, q - LandingQ);
            if (l < 230)
                z = detail::lerp(B + D.landing, z, detail::smoothstep(170, 230, l));
        }
        // 7. Rock pools in the shelf.
        for (const Pool& p : RockPools)
        {
            const double l = detail::hypot2(a - p.a, q - p.q);
            if (l < p.r)
                z = std::min(z, p.rim - 22 * detail::smooth(1 - l / p.r));
        }
        // 8. The estuary side: salt marsh, mudflats, the delta's flats, the spit and the lagoon.
        {
            const detail::Near e = detail::nearest(Chans[1].line, a, q);
            const double inReach = detail::smoothstep(-700, -400, a) * detail::smoothstep(950, 750, a);
            if (inReach > 0)
            {
                z = std::min(z, detail::lerp(z, B + 200 + 6 * detail::bump(e.distance - 420, 120), inReach * detail::smoothstep(620, 470, e.distance)));
                z = std::min(z, detail::lerp(z, B + 150, inReach * detail::smoothstep(330, 230, e.distance)));
            }
            const double m = detail::hypot2(a - 1000, q - 1250);
            z = std::min(z, detail::lerp(z, B + 112, detail::smoothstep(620, 460, m)));
            const detail::Near s = detail::nearest(SpitLine, a, q);
            z = std::max(z, B + 250 - 40 * detail::smooth(s.t / SpitLine.s.back() - 0.6) - std::max(0.0, s.distance - 110) * 0.3);
            const double lag = detail::hypot2((a - 560) / 1.4, q - 1720);
            z = std::min(z, detail::lerp(z, B + 92, detail::smoothstep(260, 180, lag)));
        }
        // 9. Channels: river, estuary, delta fingers, creeks and the lagoon's mouth.
        for (const Chan& c : Chans)
        {
            if (c.line.outside(a, q, c.hw1 + 200))
                continue;
            const detail::Near n = detail::nearest(c.line, a, q);
            const double u = c.line.s.back() > 0 ? n.t / c.line.s.back() : 0;
            const double hw = detail::lerp(c.hw0, c.hw1, u), bed = B + detail::lerp(c.bed0, c.bed1, u);
            const double half = std::max(hw * 0.5, 1.0);
            const double carve = n.distance <= half ? bed : n.distance <= hw ? bed + 40 * (n.distance - half) / half : bed + 40 + 0.6 * (n.distance - hw);
            z = std::min(z, carve);
        }
        // 10. The spring pool.
        {
            const double l = detail::hypot2(a - SpringA, q - SpringQ);
            if (l < SpringR + 60)
                z = std::min(z, B + D.land - 50 + 35 * detail::smoothstep(SpringR - 50, SpringR + 60, l));
        }
        // 11. Sea stacks: tall, sheer, faceted.
        for (const Stack& s : Stacks)
        {
            const double l = detail::hypot2(a - s.a, q - s.q);
            if (l < s.r + 60)
                z = std::max(z, l <= s.r ? s.top - 30 * (l / s.r) : s.top - 30 - (l - s.r) * 8);
        }
        return z;
    }

    Zone zoneOf(double a, double q) const
    {
        const double g = shaped(a, q);
        for (const Stack& s : Stacks)
            if (detail::hypot2(a - s.a, q - s.q) < s.r + 20)
                return Zone::Stack;
        for (const Pool& p : RockPools)
            if (detail::hypot2(a - p.a, q - p.q) < p.r)
                return Zone::RockPool;
        if (detail::hypot2(a - SpringA, q - SpringQ) < SpringR)
            return Zone::SpringPool;
        const Channel c = channelAt(a, q);
        if (c.found)
            return c.zone;
        if (detail::nearest(RampLine, a, q).distance < 130 || detail::hypot2(a - LandingA, q - LandingQ) < 170)
            return Zone::Ramp;
        const detail::Near route = detail::nearest(LowRoute, a, q);
        if (route.distance < 230 && std::abs(g - (B + routeZ(route.t))) < 35)
            return Zone::Shelf;
        const double ridge = detail::hypot2(a - std::clamp(a, -1100.0, TipA), q - RidgeQ);
        if ((ridge < RidgeTop + CliffRun + 30 && g > B + D.crest + 20) || (q < -1660 && g > B + D.landing))
            return Zone::Rock;
        if (a > 600 && q < -1340 && q > -1740)
            return Zone::Inlet;
        if (detail::nearest(SpitLine, a, q).distance < 180 && g > B + D.msl)
            return Zone::Spit;
        if (detail::hypot2((a - 560) / 1.4, q - 1720) < 240 && g < B + D.msl + 20)
            return Zone::Lagoon;
        const double e = detail::nearest(Chans[1].line, a, q).distance;
        if (a > -700 && a < 950 && e < 330 && q > 600)
            return Zone::Mudflat;
        if (a > -700 && a < 950 && e < 620 && q > 500 && g < B + D.land - 40)
            return Zone::SaltMarsh;
        if (detail::hypot2(a - 1000, q - 1250) < 600 && g < B + D.msl + 20)
            return Zone::TidalFlat;
        if (detail::hypot2(a - 1500, q + 150) < 240)
            return Zone::Reef;
        const double r = detail::hypot2(a - BayCa, q - BayCq), d = BayR - r;
        if (std::abs(d - 520) < 220 && g > B + D.msl - D.beachSlope * 520 + 10)
            return Zone::Shoal;
        if (g < T.lowest() - 10)
            return Zone::Seabed;
        if (g > B + D.land - 30 && std::abs(d + 1150) < 260 && q > -800)
            return Zone::Dune;
        if (g >= B + D.land - 5)
            return Zone::Land;
        return Zone::Beach;
    }

    double salinity(double a, double q, const Reading& r, int64_t step) const
    {
        const Channel c = channelAt(a, q);
        const double flood = (T.phase(step) - 0.5) * 0.3;
        switch (r.zone)
        {
        case Zone::River:
        case Zone::SpringPool:
            return r.tide > r.ground + 1 && c.found && r.tide >= c.level ? detail::clamp01(0.1 + flood) : 0;
        case Zone::Estuary:
        case Zone::Distributary:
            return detail::clamp01(0.1 + 0.85 * c.along + flood - 0.3 * Si.river.fill * (1 - c.along));
        case Zone::Creek:
        case Zone::SaltMarsh:
        case Zone::Mudflat:
            return detail::clamp01(0.55 + 0.3 * detail::smoothstep(-400, 900, a) + flood * 0.5);
        case Zone::Lagoon:
            return 0.8;
        case Zone::Land:
        case Zone::Dune:
        case Zone::Ramp:
            return 0;
        default:
            return r.wet || r.ground < T.highest() ? 1.0 : 0.3;
        }
    }

    double waveEnergy(double a, double q, double depth) const
    {
        double open = 1;
        switch (zoneOf(a, q))
        {
        case Zone::Estuary:
        case Zone::River:
        case Zone::Creek:
        case Zone::SaltMarsh:
        case Zone::Mudflat:
        case Zone::Lagoon:
        case Zone::SpringPool:
        case Zone::RockPool:
            open = 0.08;
            break;
        case Zone::Inlet:
            open = 0.35;
            break;
        case Zone::Distributary:
        case Zone::TidalFlat:
            open = 0.4;
            break;
        default:
            // The lee of the headland, and the bay sheltered by it.
            open = q < -700 ? 0.6 : 1;
            break;
        }
        const double breakDepth = 18 + 30 * Si.wave;
        return detail::clamp01(Si.wave * open * std::clamp(depth / breakDepth, 0.2, 1.0));
    }

    // Distance from the bay's centre along a radial line where the ground first reaches z, walking
    // in from the sea, on sand only.
    bool radialContour(double ux, double uy, double z, double& out) const
    {
        double prev = -1e300;
        for (double r = BayR - 900; r < BayR + 1400; r += 10)
        {
            const double a = BayCa + ux * r, q = BayCq + uy * r;
            if (a > Ha - 60 || a < -Ha + D.ramp || std::abs(q) > Hq - 60)
                continue;
            const P2 w = worldOf(a, q);
            const double g = builtHeight(w.x, w.y);
            if (g >= z && prev < z && prev > -1e299)
            {
                const Zone k = zoneOf(a, q);
                if (k != Zone::Beach && k != Zone::Dune && k != Zone::Shoal && k != Zone::TidalFlat && k != Zone::Spit && k != Zone::Land)
                    return false;
                // Refine between the two samples.
                double lo = r - 10, hi = r;
                for (int it = 0; it < 12; ++it)
                {
                    const double mid = (lo + hi) / 2;
                    const P2 m = worldOf(BayCa + ux * mid, BayCq + uy * mid);
                    (builtHeight(m.x, m.y) >= z ? hi : lo) = mid;
                }
                out = (lo + hi) / 2;
                return true;
            }
            prev = g;
        }
        return false;
    }

    // Where a cliff face at `a` on one side of the ridge (side -1 inlet, +1 bay) passes height z.
    bool cliffContour(double a, int side, double z, double& out) const
    {
        for (double dq = RidgeTop; dq < RidgeTop + CliffRun + 60; dq += 5)
        {
            const double q = RidgeQ + side * dq;
            const P2 w = worldOf(a, q);
            if (builtHeight(w.x, w.y) <= z)
            {
                out = q - side * 6; // On the face, just above.
                return true;
            }
        }
        return false;
    }

    Wall wallBetween(Wall::Kind kind, uint64_t index, double a0, double q0, double a1, double q1) const
    {
        const P2 p0 = worldOf(a0, q0), p1 = worldOf(a1, q1);
        Wall w;
        w.kind = kind;
        w.id = genfield::mix(genfield::mix(D.seed ^ detail::kWalls) ^ (uint64_t(kind) << 40) ^ index);
        w.x = (p0.x + p1.x) / 2, w.y = (p0.y + p1.y) / 2;
        // From 10 cm under the lowest ground under it, so it never floats over a gap, to 170 cm over the
        // highest, so a rider on a plateau beside a drop cannot step over it.
        double low = 1e300, high = -1e300;
        for (int k = 0; k <= 8; ++k)
        {
            const double g = height(detail::lerp(p0.x, p1.x, k / 8.0), detail::lerp(p0.y, p1.y, k / 8.0));
            low = std::min(low, g), high = std::max(high, g);
        }
        w.halfHeight = std::max(kWallHalfHeight, (high - low + 180) / 2);
        w.z = low - 10 + w.halfHeight;
        w.halfLength = detail::hypot2(p1.x - p0.x, p1.y - p0.y) / 2 + 12; // Overlap the next one.
        w.yaw = genfield::dm::atan2(p1.y - p0.y, p1.x - p0.x) * 180 / genfield::dm::kPi;
        return w;
    }

    std::shared_ptr<const genfield::Ground> Base;
    genfield::Layout L;
    Site Si;
    Design D;
    Tide T;
    double Dx = 1, Dy = 0, Cx = 0, Cy = 0, Ha = 2000, Hq = 2000, B = 2, BaseMean = 2;
    double BayCa = 2700, BayCq = 450, BayR = 2300, BayA0 = 0, BayA1 = 0;
    double RidgeQ = -1050, TipA = 1000, RidgeTop = 180, CliffRun = 150;
    double CrestA = 1600, CrestQ = -1050, CrestT = 0, LandingA = 420, LandingQ = -1520;
    double SpringA = -900, SpringQ = 950, SpringR = 110;
    Line LowRoute, HighRoute, RampLine, SpitLine;
    std::vector<Pool> RockPools;
    std::vector<Stack> Stacks;
    std::vector<Chan> Chans;
    std::vector<uint8_t> Sea;
    std::vector<double> H, Own; // Lattice corners: ground, and the river's or a pool's own level.
    int64_t Nx = 0, Ny = 0;
};

// ------------------------------------------------------------------------------------------------

// Empty when the field can hold the coast.
inline std::string fits(const genfield::Field& f)
{
    if (std::string e = genfield::validate(f); !e.empty())
        return e;
    const genfield::Layout& l = f.layout;
    if (l.patchesX * l.patchSize < 4000 || l.patchesY * l.patchSize < 4000)
        return "the tidal coast needs a field of at least 40 x 40 m: use -FieldPatches=4x4";
    return {};
}

struct Built
{
    std::string error;
    std::shared_ptr<const Ground> ground;
    genfield::Field field;
    bool ok() const { return error.empty(); }
};

// Carves the coast into a field's ground (its source, or the preset when it has none).
inline Built build(const genfield::Field& f, const Site& site, const Design& d = {})
{
    Built out;
    if (std::string e = fits(f); !e.empty())
        return out.error = e, out;
    if (!std::isfinite(site.dirX) || !std::isfinite(site.dirY) || (site.dirX == 0 && site.dirY == 0))
        return out.error = "the seaward direction must be finite and non-zero", out;
    std::shared_ptr<const genfield::Ground> base = f.ground;
    if (!base)
        base = std::make_shared<stream::detail::PresetGround>(f);
    auto g = std::make_shared<Ground>(base, f.layout, site, d);
    out.ground = g;
    out.field = f;
    out.field.ground = g;
    return out;
}

// Fingerprints for peers to compare: the carved ground and walls, and the tide at a step.
inline uint64_t groundDigest(const Ground& g)
{
    const genfield::Layout& l = g.layout();
    uint64_t h = genfield::mix(kVersion);
    auto add = [&](double v) { h = genfield::mix(h ^ static_cast<uint64_t>(std::llround(v * 10))); };
    const int64_t nx = l.patchesX * genfield::cellsPerPatch(l), ny = l.patchesY * genfield::cellsPerPatch(l);
    for (int64_t j = 0; j <= ny; j += 2)
        for (int64_t i = 0; i <= nx; i += 2)
            add(g.height(genfield::latticeX(l, i), genfield::latticeY(l, j)));
    for (const std::vector<Wall>& walls : {g.rimWalls(), g.closureWalls()})
        for (const Wall& w : walls)
        {
            h = genfield::mix(h ^ w.id ^ uint64_t(w.kind));
            for (double v : {w.x, w.y, w.z, w.yaw, w.halfLength, w.halfWidth, w.halfHeight})
                add(v);
        }
    add(g.tide().amplitude());
    add(g.tide().msl());
    return h;
}

inline uint64_t tideDigest(const Ground& g, int64_t step)
{
    uint64_t h = genfield::mix(uint64_t(step) ^ (uint64_t(kVersion) << 40));
    h = genfield::mix(h ^ static_cast<uint64_t>(std::llround(g.tide().level(step) * 1000)));
    h = genfield::mix(h ^ static_cast<uint64_t>(std::llround(g.tide().lastHigh(step) * 1000)));
    return genfield::mix(h ^ uint64_t(g.closedAt(step)));
}

// The water's colour over ground `depth` cm deep: pale over sand, darkening monotonically to a deep
// blue. Alpha carries foam.
inline genfield::Rgb waterColour(double depth)
{
    const double t = detail::clamp01(depth / 220);
    auto ramp = [&](double shallow, double mid, double deep) { return t < 0.3 ? detail::lerp(shallow, mid, t / 0.3) : detail::lerp(mid, deep, (t - 0.3) / 0.7); };
    return genfield::Rgb{uint8_t(std::lround(ramp(150, 74, 22))), uint8_t(std::lround(ramp(206, 160, 74))), uint8_t(std::lround(ramp(196, 178, 128)))};
}

} // namespace coast

GENFIELD_EXACT_END
