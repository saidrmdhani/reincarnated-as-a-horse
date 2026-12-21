#pragma once
// Watercourse: a continuous channel network carved into generation-field ground, from two springs
// through a confluence, rapids, a waterfall and its plunge pool, a braided reach and a meander, to
// a lake that spills out of the field only when the planet simulation supplies an outlet. Beside it
// sit an oxbow, an abandoned channel, a seasonal pool, a dry wash with its alluvial fan, a marsh
// with a reed island and a firm raised edge, levees, a floodplain and a terrace. Plain C++20 with no
// Unreal types: Tools/Watercourse/tests.cpp runs it offline; WatercourseActor.cpp installs it.
//
// Units    Centimetres, Unreal world axes (+Z up). Volumes are cubic metres. A design is laid out in
//          a canonical frame (a downstream, q to the left of it, both from the field centre) and
//          turned to the planet's drainage direction, so it fits a 4 × 4 patch field any way round.
// Reuse    StreamFord's polyline (stream::detail::Line), water answer (stream::Water), plateau ramp,
//          preset-ground wrapper, planet drainage direction and water sheet (stream::waterSheetOf);
//          StreamFordArt::ToSection turns sheets into mesh sections in the engine.
// Levels   Design (bankfull) levels fall monotonically down every reach, never faster than maxFall
//          except over the falls. Every reach that meets at a junction has the same level there, in
//          every water state. The falls drop from the chute's lip into the plunge pool.
// Water    The ground never changes. What is wet comes from a State: a replay of seasons through a
//          water budget (groundwater, springs, pools, evaporation, outflow) that conserves mass:
//          groundwater + stored + outflow + evaporated + soaked = initial + rain, step by step. A
//          closed basin never spills: its surplus soaks into the ground beneath it.
// Order    Every answer is a pure function of (field, hydrology, seed, position, state), so peers and
//          patch orders agree, and a late joiner rebuilds any step without replaying effects.
#include "Features/GenerationField/DetMath.h"
#include "Features/GenerationField/Field.h"
#include "Features/PlanetGround/PlanetGround.h"
#include "Features/StreamFord/StreamFord.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

GENFIELD_EXACT_BEGIN

namespace course
{

inline constexpr uint32_t kVersion = 1;
inline constexpr double kWadeLimit = 35;     // Deepest water a horse should walk through, cm.
inline constexpr double kSoftMargin = 20;    // The soft bog starts this far inside the berm's toe; its walls end there.
inline constexpr double kBlockerHalfWidth = 20, kBlockerHalfHeight = 75;

using stream::detail::P2;
using Line = stream::detail::Line;

// ------------------------------------------------------------------------------------------------
// Seams. What the network reads from the planet, and what Strata (#34) may supply later.

// Rock under the valley. Strata will supply it from its own rock/landform model; until then it comes
// from the planet cell (planet::Cell::stone() and sediment). It steepens the falls and cutbanks.
struct Substrate
{
    double hardness = 0.5; // 0 soft fill, 1 hard bedrock.
    double exposure = 0.3; // Share of bare rock on steep faces.
};

struct Hydrology
{
    double dirX = 1, dirY = 0;   // Downstream direction on the field (unit).
    double groundwater = 0.3;    // planet::Cell::ground.
    double meanRain = 0.05;      // planet::Cell::meanRain.
    double sediment = 40;        // planet::Cell::sediment, m.
    bool outlet = true;          // The simulator drains this basin to the sea.
    Substrate rock;
    std::string source = "authored";
};

// The authored hydrology for the test field: downstream along -X, so riders coming from the arena
// starts meet the lake and floodplain first and see the falls up the valley. `outlet` false makes it
// a closed basin, to test the inland sink.
inline Hydrology authored(bool outlet = true)
{
    Hydrology h;
    h.dirX = -1, h.dirY = 0;
    h.outlet = outlet;
    return h;
}

// What the planet says where a field sits: (x, y) are planet field coordinates on `face`. The
// direction is the cell's drainage (stream::drainage); the outlet is valid only when the cell's
// basin ends in the sea. A pit cell (a closed basin) keeps the authored direction.
inline Hydrology fromPlanet(const planetground::Snapshot& s, int face, double x, double y, const planetground::Scale& scale = {})
{
    Hydrology h = authored();
    h.source = "planet";
    if (!s.world)
        return h.source = "authored (no snapshot)", h;
    const stream::Drainage d = stream::drainage(s, face, x, y, scale);
    const planet::World& w = *s.world;
    const int cell = d.cell >= 0 ? d.cell : w.grid.nearest(planet::cube(face, x / planetground::cmPerFaceUnit(scale), y / planetground::cmPerFaceUnit(scale)));
    const planet::Cell& c = w.cells[size_t(cell)];
    if (d.ok())
        h.dirX = d.dirX, h.dirY = d.dirY;
    h.groundwater = c.ground, h.meanRain = c.meanRain, h.sediment = c.sediment;
    h.outlet = c.basin >= 0 && w.cells[size_t(c.basin)].h <= 0;
    h.rock.hardness = std::clamp(c.stone() * 1.5, 0.0, 1.0);
    h.rock.exposure = std::clamp(1 - c.sediment / (c.sediment + 50), 0.0, 1.0);
    return h;
}

// ------------------------------------------------------------------------------------------------
// The network.

enum class ReachKind : uint8_t
{
    Tributary, // Spring pool to the confluence.
    Rill,      // Seep-fed headwater, narrow at the source.
    Chute,     // Confluence to the lip: rapids and two cascade steps.
    Main,      // Plunge pool to the braided split.
    Braid,     // One arm round the island.
    Meander,   // Rejoin to the lake: cutbanks outside each bend, sandbars inside.
    Spillway,  // Lake to the field edge, only with a valid outlet.
    Abandoned, // An old course to the oxbow; never carries water.
    DryWash,   // An ephemeral gully down the valley side; dry in this version.
};

enum class PoolKind : uint8_t
{
    SpringPool,
    PlungePool,
    Lake,
    Oxbow,
    SeasonalPool,
    Marsh,
};

inline const char* name(ReachKind k)
{
    switch (k)
    {
    case ReachKind::Tributary: return "tributary";
    case ReachKind::Rill: return "rill";
    case ReachKind::Chute: return "chute";
    case ReachKind::Main: return "main";
    case ReachKind::Braid: return "braid";
    case ReachKind::Meander: return "meander";
    case ReachKind::Spillway: return "spillway";
    case ReachKind::Abandoned: return "abandoned";
    case ReachKind::DryWash: return "dry wash";
    }
    return "?";
}

inline const char* name(PoolKind k)
{
    switch (k)
    {
    case PoolKind::SpringPool: return "spring pool";
    case PoolKind::PlungePool: return "plunge pool";
    case PoolKind::Lake: return "lake";
    case PoolKind::Oxbow: return "oxbow";
    case PoolKind::SeasonalPool: return "seasonal pool";
    case PoolKind::Marsh: return "marsh";
    }
    return "?";
}

struct Reach
{
    ReachKind kind = ReachKind::Main;
    Line line;                       // World positions, downstream.
    std::vector<double> halfWidth;   // Water half width at bankfull, per node.
    std::vector<double> depth;       // Bankfull depth at the centre, per node.
    std::vector<double> design;      // Bankfull water level, per node.
    std::vector<double> bed;         // design - depth.
    std::vector<double> outside;     // Meander only: +1 when the outside of the bend is to the left.
    double bankSlope = 0.5;
    double cutSlope = 0.5;           // Outside of a bend.
    double barSlope = 0.5;           // Inside of a bend.
    int upPool = -1, downPool = -1;  // A pool at either end.
    int upJunction = -1, downJunction = -1;
    double bankfullQ = 1;            // m³ per step that fills it to the design level.
    bool perennial = true;           // False: never carries water (abandoned, dry wash).
};

struct Pool
{
    PoolKind kind = PoolKind::Lake;
    Line spine;                      // A point, a segment (a stadium) or an arc (the oxbow).
    double radius = 100;             // Water radius at full, around the spine.
    double depth = 50;
    double full = 0;                 // Spill level, world Z.
    double floor = 0;                // Deepest bed, world Z.
    double islandX = 0, islandY = 0, islandRadius = 0; // Marsh: the reed island.
    std::vector<double> table;       // Volume (m³) at 32 levels from floor to full.
    double capacity = 0;             // m³ at full.
    double area = 0;                 // m² at full.
    int inReach = -1, outReach = -1;
};

struct Junction
{
    double x = 0, y = 0;
    std::vector<int> in, out; // Reaches.
};

struct Falls
{
    int fromReach = -1, toPool = -1;
    double lipX = 0, lipY = 0, footX = 0, footY = 0; // Footprint of the curtain, world.
    double top = 0;                                  // Design level at the lip.
    double dirX = 1, dirY = 0;                       // Downstream.
    double halfWidth = 50;
};

// The marsh's walkable rim. Distances are from the marsh pool's spine.
struct Wetland
{
    int pool = -1;
    double soft = 0;               // Soft (not walkable) inside this distance.
    double toe = 0, crest = 0, rim = 0; // Berm: inner toe, crest line, outer foot.
    double bermTop = 0;            // World Z of the crest.
};

// An invisible wall that keeps horses out of soft bog: a box, Z from the ground up.
struct Blocker
{
    uint64_t id = 0;
    double x = 0, y = 0, z = 0;    // Centre.
    double yaw = 0;                // Degrees, along the long side.
    double halfLength = 0, halfWidth = kBlockerHalfWidth, halfHeight = kBlockerHalfHeight;
};

enum class Footing : uint8_t
{
    Firm,
    Wade,  // Water a horse can walk through.
    Deep,  // Water deeper than kWadeLimit.
    Soft,  // Bog: not walkable, blocked.
};

// ------------------------------------------------------------------------------------------------
// Water state: seasons replayed through a water budget.

enum class Season : uint8_t
{
    Wet,        // Rain at full strength every step.
    Dry,        // No rain: the network dries.
    Cycle,      // A 120-step year from wet to dry and back.
    DryThenWet, // 60 dry steps, then rain: drying and rewetting.
};

inline double wetness(Season s, int step)
{
    switch (s)
    {
    case Season::Wet: return 1;
    case Season::Dry: return 0;
    case Season::Cycle: return 0.5 + 0.5 * genfield::dm::cos(2 * genfield::dm::kPi * double(step % 120) / 120);
    case Season::DryThenWet: return step < 60 ? 0 : 1;
    }
    return 1;
}

struct State
{
    int step = 0;
    double rain = 0;             // Wetness of the step just run, 0–1.
    double groundwater = 0;      // m³.
    std::vector<double> volume;  // Per pool, m³.
    std::vector<double> flow;    // Per reach, m³ this step.
    // Ledger since step 0. `soaked` went into the ground under a closed basin or an isolated pool:
    // still inland, but no longer feeding the springs.
    double rained = 0, outflow = 0, evaporated = 0, soaked = 0;
    double initial = 0;
    double stored() const
    {
        double v = groundwater;
        for (double x : volume)
            v += x;
        return v;
    }
};

// What is wet, from a state: a level per reach node and per pool, and each reach's share of bankfull.
struct Flow
{
    std::vector<std::vector<double>> level; // Per reach, per node; equals the bed where dry.
    std::vector<double> fill;               // Per reach, 0–1 of bankfull discharge.
    std::vector<double> pool;               // Per pool level; the floor when empty.
    bool wet(int reach) const { return fill[size_t(reach)] > 1e-6; }
};

struct Effect
{
    enum Kind : uint8_t
    {
        Ripple,
        Eddy,
        SplashFan,
        Mist,
        FoamStrand,
    } kind = Ripple;
    double x = 0, y = 0, z = 0;
    double dirX = 1, dirY = 0; // Downstream at that point.
    double size = 1, strength = 1;
    int reach = -1, pool = -1;
};

struct Voice
{
    enum Kind : uint8_t
    {
        Trickle,
        Riffle,
        Rapids,
        FallsRoar,
    } kind = Trickle;
    double x = 0, y = 0, z = 0;
    double radius = 1000;  // Audible to this distance, cm.
    double volume = 0.5, pitch = 1;
};

inline const char* name(Effect::Kind k)
{
    static const char* names[] = {"ripple", "eddy", "splash fan", "mist", "foam strand"};
    return names[k];
}

inline const char* name(Voice::Kind k)
{
    static const char* names[] = {"trickle", "riffle", "rapids", "falls"};
    return names[k];
}

// ------------------------------------------------------------------------------------------------

struct Design
{
    uint64_t seed = 73;
    double lowerLift = 110;   // Floodplain height above baseZ at the lake.
    double lowerTilt = 0.012; // Floodplain fall per cm downstream.
    double fallHeight = 100;  // The scarp the waterfall drops over.
    double upperTilt = 0.025; // Upper valley fall per cm downstream.
    double fallA = -220;      // Canonical position of the scarp.
    double cliffWidth = 80, rampWidth = 700; // Scarp run at the falls and away from it.
    double ramp = 800;        // Edge ramp down to baseZ: gentle enough for a horse's body to climb.
    double reliefKeep = 0.3;  // Share of the base ground's own relief kept inside the valley.
    double freeboard = 28;
    double maxFall = 0.03;    // Water fall per cm along a reach, at most (not over the falls).
    double bendAmplitude = 22, bendWavelength = 700;
    double leveeHeight = 16, terraceRise = 40, sideRise = 50;
};

namespace detail
{
using genfield::detail::clamp01;
using genfield::detail::lerp;
using genfield::detail::smooth;
using genfield::detail::smoothstep;

inline constexpr uint32_t kBend = genfield::layerId("watercourse.bend");

inline double bump(double d, double halfWidth) { return smooth(1 - std::abs(d) / halfWidth); }

// Distance from a point to a polyline and the arc length there.
struct Near
{
    double distance = 1e300, s = 0, tx = 1, ty = 0, side = 0; // side > 0: left of downstream.
    size_t segment = 0;
    double along = 0;
};

inline Near nearest(const Line& line, double x, double y)
{
    Near out;
    if (line.p.size() == 1)
    {
        out.distance = std::sqrt((x - line.p[0].x) * (x - line.p[0].x) + (y - line.p[0].y) * (y - line.p[0].y));
        return out;
    }
    const Line::Near n = line.nearest(x, y);
    out.distance = n.distance, out.segment = n.segment, out.along = n.along;
    const P2 a = line.p[n.segment], b = line.p[n.segment + 1];
    const double dx = b.x - a.x, dy = b.y - a.y, len = std::sqrt(dx * dx + dy * dy);
    if (len > 0)
        out.tx = dx / len, out.ty = dy / len;
    out.s = line.s[n.segment] + n.along * len;
    out.side = out.tx * (y - a.y) - out.ty * (x - a.x);
    return out;
}

inline double at(const std::vector<double>& v, const Near& n)
{
    if (v.size() == 1)
        return v[0];
    return lerp(v[n.segment], v[n.segment + 1], n.along);
}
} // namespace detail

// The network and the carved ground. Immutable once built.
class Ground final : public genfield::Ground
{
public:
    Ground(std::shared_ptr<const genfield::Ground> base, const genfield::Layout& layout, const Hydrology& hydrology, const Design& design)
        : Base(std::move(base)), L(layout), H(hydrology), D(design)
    {
        const double n = std::sqrt(H.dirX * H.dirX + H.dirY * H.dirY);
        Dx = n > 0 ? H.dirX / n : 1, Dy = n > 0 ? H.dirY / n : 0;
        Cx = L.originX + L.patchesX * L.patchSize / 2, Cy = L.originY + L.patchesY * L.patchSize / 2;
        lay();
        levels();
        tables();
    }

    const std::string& error() const { return Error; }

    // -------------------------------------------------------------------------------- Ground
    double height(double x, double y) const override
    {
        double z = shaped(x, y);
        for (size_t i = 0; i < Reaches.size(); ++i)
            if (!Reaches[i].line.outside(x, y, ReachReach))
                z = std::min(z, carveReach(int(i), x, y));
        for (size_t i = 0; i < Pools.size(); ++i)
            if (!Pools[i].spine.outside(x, y, Pools[i].radius + PoolReach))
                z = std::min(z, carvePool(int(i), x, y));
        // The reed island stands just above the marsh's water.
        if (Marsh.pool >= 0)
        {
            const Pool& m = Pools[size_t(Marsh.pool)];
            const double r = std::sqrt((x - m.islandX) * (x - m.islandX) + (y - m.islandY) * (y - m.islandY));
            if (r < m.islandRadius)
                z = std::max(z, m.full + 6 - 14 * detail::smooth(r / m.islandRadius));
        }
        return z;
    }

    void weights(double x, double y, genfield::Sample& out) const override
    {
        Base->weights(x, y, out);
        out.path = 0;
        const double edge = nearestWater(x, y);
        out.wetness = std::max(out.wetness, 1 - detail::smoothstep(0, 320, edge));
        out.exclusion = std::max(out.exclusion, stream::kWaterExclusion * (1 - detail::smoothstep(20, 60, edge)));
        // Seep above the spring pool, flooded meadow round the marsh, dry gravel in the wash and fan.
        out.wetness = std::max(out.wetness, detail::bump(dist(x, y, SeepX, SeepY), 260));
        if (Marsh.pool >= 0)
        {
            const double d = detail::nearest(Pools[size_t(Marsh.pool)].spine, x, y).distance;
            out.wetness = std::max(out.wetness, 0.95 * (1 - detail::smoothstep(Marsh.rim, Marsh.rim + 450, d)));
            if (d < Marsh.toe)
                out.exclusion = std::max(out.exclusion, stream::kWaterExclusion);
            // The crest reads as a worn firm edge.
            out.path = std::max(out.path, 0.45 * detail::bump(d - Marsh.crest, (Marsh.rim - Marsh.toe) * 0.45));
        }
        const double gravel = gravelAt(x, y);
        if (gravel > 0)
        {
            out.path = std::max(out.path, 0.65 * gravel);
            out.wetness *= 1 - 0.8 * gravel;
            out.soil *= 1 - 0.7 * gravel;
        }
    }

    // ------------------------------------------------------------------------------- Network
    const std::vector<Reach>& reaches() const { return Reaches; }
    const std::vector<Pool>& pools() const { return Pools; }
    const std::vector<Junction>& junctions() const { return Junctions; }
    const Falls& falls() const { return Fall; }
    const Wetland& wetland() const { return Marsh; }
    const Hydrology& hydrology() const { return H; }
    const Design& design() const { return D; }
    const genfield::Layout& layout() const { return L; }
    int springPool() const { return SpringPool; }
    int rillReach() const { return RillReach; }
    int lake() const { return Lake; }
    int island() const { return Island; } // Index of the left braid arm; the right is +1.
    P2 seep() const { return {SeepX, SeepY}; }
    P2 fanApex() const { return {FanX, FanY}; }
    double fanRadius() const { return FanR; }
    P2 worldOf(double a, double q) const { return {Cx + a * Dx - q * Dy, Cy + a * Dy + q * Dx}; }
    double canonicalA(double x, double y) const { return (x - Cx) * Dx + (y - Cy) * Dy; }
    double canonicalQ(double x, double y) const { return -(x - Cx) * Dy + (y - Cy) * Dx; }

    // 0 at the field's edge, 1 a ramp's width inside it: straight in the middle with eased ends, so the
    // steepest climb is 1.25 times the mean. A horse's chest box reaches about 1.5 m ahead and 0.7 m up,
    // so it stalls on long faces steeper than about 22 degrees (StreamFord's smoothstep was 1.5 times).
    double rampOf(double x, double y) const
    {
        const double u = x - L.originX, v = y - L.originY;
        const double d = std::min({u, L.patchesX * L.patchSize - u, v, L.patchesY * L.patchSize - v});
        const double t = std::clamp(d / D.ramp, 0.0, 1.0), e = 0.2;
        if (t < e)
            return t * t / (2 * e * (1 - e));
        if (t > 1 - e)
            return 1 - (1 - t) * (1 - t) / (2 * e * (1 - e));
        return (t - e / 2) / (1 - e);
    }

    // The uncarved valley: base ground, the valley profile, scarp, terrace, levees, berm and fan.
    double shaped(double x, double y) const
    {
        const double base = Base->height(x, y);
        const double p = rampOf(x, y);
        const double keep = genfield::detail::lerp(1.0, D.reliefKeep, p);
        return L.baseZ + (base - L.baseZ) * keep + p * valley(x, y);
    }

    // Where the field's ground is soft, wadeable or deep under a given flow.
    Footing footing(double x, double y, const Flow& f) const
    {
        if (Marsh.pool >= 0 && detail::nearest(Pools[size_t(Marsh.pool)].spine, x, y).distance < Marsh.soft)
            return Footing::Soft;
        const stream::Water w = water(x, y, f);
        if (!w.wet)
            return Footing::Firm;
        return w.depth > kWadeLimit ? Footing::Deep : Footing::Wade;
    }

    // ------------------------------------------------------------------------------- Water
    stream::Water water(double x, double y, const Flow& f) const
    {
        stream::Water best;
        best.wadeLimit = kWadeLimit;
        const double ground = height(x, y);
        double bestLevel = -1e300;
        for (size_t i = 0; i < Reaches.size(); ++i)
        {
            const Reach& r = Reaches[i];
            if (!f.wet(int(i)) || r.line.outside(x, y, MaxHalfWidth + 20))
                continue;
            const detail::Near n = detail::nearest(r.line, x, y);
            const double hw = detail::at(r.halfWidth, n);
            if (n.distance > hw + 10)
                continue;
            const double level = detail::at(f.level[i], n);
            // The water is this reach's: over a deeper carving (a pool's bowl) that one decides.
            if (level - ground <= 0 || ground < carveReach(int(i), x, y) - 1 || level <= bestLevel)
                continue;
            bestLevel = level;
            best.wet = true;
            best.level = level;
            best.depth = level - ground;
            best.currentX = n.tx, best.currentY = n.ty;
            const double fill = f.fill[i];
            best.speed = speedOf(r.kind) * (0.4 + 0.6 * fill);
            const double edgeFoam = 1 - detail::smoothstep(0, 10, best.depth);
            best.foam = std::max(edgeFoam, foamOf(r.kind) * fill);
        }
        for (size_t i = 0; i < Pools.size(); ++i)
        {
            const Pool& p = Pools[i];
            const double level = f.pool[i];
            if (level <= p.floor + 0.5 || p.spine.outside(x, y, p.radius * 1.1 + 10))
                continue;
            const detail::Near n = detail::nearest(p.spine, x, y);
            if (n.distance > p.radius * 1.1 || level - ground <= 0 || level <= bestLevel)
                continue;
            bestLevel = level;
            best.wet = true;
            best.level = level;
            best.depth = level - ground;
            best.currentX = Dx, best.currentY = Dy;
            if (p.inReach >= 0)
            {
                const Reach& in = Reaches[size_t(p.inReach)];
                const P2 e = in.line.p.back(), b = in.line.p[in.line.p.size() - 2];
                const double l = dist(e.x, e.y, b.x, b.y);
                if (l > 0)
                    best.currentX = (e.x - b.x) / l, best.currentY = (e.y - b.y) / l;
            }
            best.speed = p.kind == PoolKind::PlungePool ? 40 : 6;
            best.foam = std::max(1 - detail::smoothstep(0, 10, best.depth), p.kind == PoolKind::PlungePool && f.wet(Fall.fromReach)
                                                                               ? 0.7 * (1 - detail::smoothstep(0, p.radius, dist(x, y, Fall.footX, Fall.footY)))
                                                                               : 0.0);
        }
        return best;
    }

    // water() for a water sheet: a dry point beside running water takes that water's level (still dry),
    // so a sheet's edge triangles stay level and meet the bank instead of slanting down to Z = 0.
    stream::Water sheetWater(double x, double y, const Flow& f) const
    {
        stream::Water w = water(x, y, f);
        if (w.wet)
            return w;
        double best = 1e300;
        for (size_t i = 0; i < Reaches.size(); ++i)
        {
            const Reach& r = Reaches[i];
            if (!f.wet(int(i)) || r.line.outside(x, y, MaxHalfWidth + 120))
                continue;
            const detail::Near n = detail::nearest(r.line, x, y);
            const double gap = n.distance - detail::at(r.halfWidth, n);
            if (gap < 120 && gap < best)
                best = gap, w.level = detail::at(f.level[i], n);
        }
        for (size_t i = 0; i < Pools.size(); ++i)
        {
            const Pool& p = Pools[i];
            if (f.pool[i] <= p.floor + 0.5 || p.spine.outside(x, y, p.radius * 1.1 + 120))
                continue;
            const double gap = detail::nearest(p.spine, x, y).distance - p.radius * 1.1;
            if (gap < 120 && gap < best)
                best = gap, w.level = f.pool[i];
        }
        return w;
    }

    // Whether a point could ever carry a sheet corner: within 120 cm of a bankfull channel or a full pool.
    bool nearWater(double x, double y) const
    {
        for (const Reach& r : Reaches)
            if (!r.line.outside(x, y, MaxHalfWidth + 120))
            {
                const detail::Near n = detail::nearest(r.line, x, y);
                if (n.distance - detail::at(r.halfWidth, n) < 120)
                    return true;
            }
        for (const Pool& p : Pools)
            if (!p.spine.outside(x, y, p.radius * 1.1 + 120) && detail::nearest(p.spine, x, y).distance < p.radius * 1.1 + 120)
                return true;
        return false;
    }

    // A water source for stream::waterSheetOf.
    struct Sheet
    {
        const Ground& g;
        const Flow& f;
        stream::Water water(double x, double y) const { return g.sheetWater(x, y, f); }
    };

    // ------------------------------------------------------------------------------- Read-only query
    // For the tidal coast (#36) and other neighbours: the channel under a point, or the nearest one
    // within `reach` cm. Empty (found false) when there is none.
    struct Channel
    {
        bool found = false;
        int reach = -1;
        ReachKind kind = ReachKind::Main;
        double centreX = 0, centreY = 0;   // Nearest point on the centre line.
        double tangentX = 1, tangentY = 0; // Downstream.
        double halfWidth = 0, depth = 0;   // Bankfull water half width and centre depth, cm.
        double bed = 0, level = 0;         // World Z of the centre bed and of the water now.
        double fill = 0;                   // Share of bankfull discharge now, 0–1.
        double distance = 0;               // From the query point to the centre line.
    };

    Channel channelAt(double x, double y, const Flow& f, double reach = 0) const
    {
        Channel out;
        double best = 1e300;
        for (size_t i = 0; i < Reaches.size(); ++i)
        {
            const Reach& r = Reaches[i];
            if (r.line.outside(x, y, MaxHalfWidth + reach))
                continue;
            const detail::Near n = detail::nearest(r.line, x, y);
            const double hw = detail::at(r.halfWidth, n);
            const double gap = n.distance - hw;
            if (gap > reach || gap >= best)
                continue;
            best = gap;
            out.found = true;
            out.reach = int(i);
            out.kind = r.kind;
            const P2 a = r.line.p[n.segment], b = r.line.p[n.segment + 1];
            out.centreX = detail::lerp(a.x, b.x, n.along), out.centreY = detail::lerp(a.y, b.y, n.along);
            out.tangentX = n.tx, out.tangentY = n.ty;
            out.halfWidth = hw, out.depth = detail::at(r.depth, n), out.bed = detail::at(r.bed, n);
            out.level = detail::at(f.level[i], n);
            out.fill = f.fill[i];
            out.distance = n.distance;
        }
        return out;
    }

    // Distance from the marsh's spine to the centre line of its walls: their corners, which overlap
    // the next wall's, stay inside the soft edge.
    double wallRadius() const { return Marsh.soft - kBlockerHalfWidth - 8; }

    // The walls round the soft bog, every peer the same.
    std::vector<Blocker> blockers() const
    {
        std::vector<Blocker> out;
        if (Marsh.pool < 0)
            return out;
        const Pool& m = Pools[size_t(Marsh.pool)];
        const double r = wallRadius();
        const P2 a = m.spine.p.front(), b = m.spine.p.back();
        const double len = dist(a.x, a.y, b.x, b.y), ux = (b.x - a.x) / len, uy = (b.y - a.y) / len, nx = -uy, ny = ux;
        // A stadium: two straight walls and two half rings of chords.
        std::vector<P2> ring;
        const int arc = 10;
        for (int side : {1, -1})
        {
            const P2 from = side > 0 ? a : b, to = side > 0 ? b : a;
            const double sx = side * nx, sy = side * ny;
            for (int k = 0; k <= 4; ++k)
            {
                const double t = double(k) / 4;
                ring.push_back({detail::lerp(from.x, to.x, t) + sx * r, detail::lerp(from.y, to.y, t) + sy * r});
            }
            // Half ring round `to`, from +side normal to -side normal through the end direction.
            const double ex = side * ux, ey = side * uy;
            for (int k = 1; k < arc; ++k)
            {
                const double phi = genfield::dm::kPi * k / arc, c = genfield::dm::cos(phi), s = genfield::dm::sin(phi);
                ring.push_back({to.x + (sx * c + ex * s) * r, to.y + (sy * c + ey * s) * r});
            }
        }
        for (size_t k = 0; k < ring.size(); ++k)
        {
            const P2 p = ring[k], q = ring[(k + 1) % ring.size()];
            const double l = dist(p.x, p.y, q.x, q.y);
            Blocker bl;
            bl.id = genfield::mix(genfield::mix(D.seed ^ genfield::layerId("watercourse.bog")) ^ uint64_t(k));
            bl.x = (p.x + q.x) / 2, bl.y = (p.y + q.y) / 2;
            bl.yaw = genfield::dm::atan2(q.y - p.y, q.x - p.x) * 180 / genfield::dm::kPi;
            bl.halfLength = l / 2 + kBlockerHalfWidth; // Overlap the next wall at the corners.
            bl.z = std::min(height(bl.x, bl.y), m.full) + kBlockerHalfHeight - 10;
            out.push_back(bl);
        }
        return out;
    }

    // ------------------------------------------------------------------------------- Budget
    // Step 0: full pools, a half-full seasonal pool and the springs running after one wet step.
    // The ledger starts here.
    State initial() const
    {
        State s;
        s.groundwater = GroundStore;
        s.volume.resize(Pools.size());
        for (size_t i = 0; i < Pools.size(); ++i)
            s.volume[i] = Pools[i].kind == PoolKind::SeasonalPool ? 0.5 * Pools[i].capacity : Pools[i].capacity;
        s.flow.assign(Reaches.size(), 0);
        advance(s, 1);
        s.step = 0;
        s.rained = s.outflow = s.evaporated = s.soaked = 0;
        s.initial = s.stored();
        return s;
    }

    // One step of the water budget. Moves water; never makes it. See the ledger in State.
    void advance(State& s, double w) const
    {
        w = detail::clamp01(w);
        s.rain = w;
        const double rain = RainPerStep * w;
        s.rained += rain;
        // A share of the rain falls straight into the seasonal pool; the rest recharges the ground.
        const double direct = Seasonal >= 0 ? rain * 0.08 : 0;
        s.groundwater += rain - direct;
        if (Seasonal >= 0)
            s.volume[size_t(Seasonal)] += direct;
        // Springs run while the water table stands above them: half the full store.
        const double springs = std::max(0.0, s.groundwater - 0.5 * GroundStore) * 0.05;
        s.groundwater -= springs;
        std::fill(s.flow.begin(), s.flow.end(), 0.0);
        // Springs: the spring pool, the rill, the marsh's seep and the oxbow's.
        auto fillPool = [&](int pool, double in) {
            if (pool < 0)
                return in;
            double& v = s.volume[size_t(pool)];
            v += in;
            const double cap = Pools[size_t(pool)].capacity;
            if (v <= cap)
                return 0.0;
            const double spill = v - cap;
            v = cap;
            return spill;
        };
        auto spillTo = [&](int pool, double spill) {
            const Pool& p = Pools[size_t(pool)];
            if (p.outReach >= 0)
                return s.flow[size_t(p.outReach)] += spill, void();
            // A closed basin, or an outlet with no room to carve a spillway: the surplus soaks into the
            // ground under it and stays inland, never leaving the field unseen.
            s.soaked += spill;
        };
        const double a = fillPool(SpringPool, springs * 0.45);
        s.flow[size_t(SpringReach)] += a;
        s.flow[size_t(RillReach)] += springs * 0.35;
        if (double m = fillPool(Marsh.pool, springs * 0.15); m > 0)
            spillTo(Marsh.pool, m);
        if (double o = fillPool(Oxbow, springs * 0.05); o > 0)
            spillTo(Oxbow, o);
        if (Seasonal >= 0)
            if (double v = fillPool(Seasonal, 0); v > 0)
                spillTo(Seasonal, v);
        // Down the network in order.
        for (int r : Order)
        {
            const Reach& reach = Reaches[size_t(r)];
            const double q = s.flow[size_t(r)];
            if (reach.downPool >= 0)
            {
                const double spill = fillPool(reach.downPool, q);
                if (spill > 0)
                    spillTo(reach.downPool, spill);
            }
            else if (reach.downJunction >= 0)
            {
                const Junction& j = Junctions[size_t(reach.downJunction)];
                for (int o : j.out)
                    s.flow[size_t(o)] += q / double(j.out.size());
            }
            else if (reach.kind == ReachKind::Spillway)
                s.outflow += q;
        }
        // Evaporation from every pool, stronger in the dry season.
        for (size_t i = 0; i < Pools.size(); ++i)
        {
            double& v = s.volume[i];
            const double e = std::min(v, Pools[i].area * 0.004 * (0.25 + 0.75 * (1 - w)) * (Pools[i].kind == PoolKind::Marsh ? 0.5 : 1));
            v -= e;
            s.evaporated += e;
        }
        ++s.step;
    }

    // The state after `steps` steps of a season, from the initial state.
    State replay(Season season, int steps) const
    {
        State s = initial();
        for (int k = 0; k < steps; ++k)
            advance(s, wetness(season, k));
        return s;
    }

    // Brings a peer's state to `step` as each replicated clock arrives: carries on when the clock moves
    // forward, starts again from the initial state when it went back (or nothing was built yet).
    void catchUp(State& s, Season season, int step) const
    {
        step = std::max(0, step);
        if (s.volume.empty() || s.step > step)
            s = initial();
        while (s.step < step)
            advance(s, wetness(season, s.step));
    }

    // What is wet in a state.
    Flow flowOf(const State& s) const
    {
        Flow f;
        f.pool.resize(Pools.size());
        for (size_t i = 0; i < Pools.size(); ++i)
            f.pool[i] = levelOf(int(i), s.volume[i]);
        f.fill.resize(Reaches.size());
        f.level.resize(Reaches.size());
        for (size_t i = 0; i < Reaches.size(); ++i)
        {
            const Reach& r = Reaches[i];
            const double fill = r.perennial ? detail::clamp01(s.flow[i] / r.bankfullQ) : 0;
            f.fill[i] = fill < 0.05 ? 0 : fill; // A thinner trickle sinks into the bed: the channel reads dry.
            auto& lv = f.level[i];
            lv.resize(r.bed.size());
            const double g = f.fill[i] > 0 ? genfield::dm::pow(f.fill[i], 0.6) : 0;
            for (size_t k = 0; k < lv.size(); ++k)
                lv[k] = r.bed[k] + r.depth[k] * g;
            // Water pools behind any rise in the bed (a riffle), so it never runs uphill.
            for (size_t k = lv.size() - 1; k-- > 0;)
                lv[k] = std::max(lv[k], lv[k + 1]);
        }
        // From the bottom up: a reach into a fuller pool backs up to its level, and every wet reach
        // at a junction meets the junction's level (the highest of the wet reaches leaving it).
        for (auto it = Order.rbegin(); it != Order.rend(); ++it)
        {
            const int r = *it;
            if (!f.wet(r))
                continue;
            const Reach& reach = Reaches[size_t(r)];
            if (reach.downPool >= 0 && f.pool[size_t(reach.downPool)] > f.level[size_t(r)].back())
                meetEnd(r, f.pool[size_t(reach.downPool)], f);
            if (reach.downJunction < 0)
                continue;
            const Junction& j = Junctions[size_t(reach.downJunction)];
            double meet = -1e300;
            for (int o : j.out)
                if (f.wet(o))
                    meet = std::max(meet, f.level[size_t(o)].front());
            if (meet == -1e300)
                continue;
            for (int o : j.out)
                if (f.wet(o))
                    f.level[size_t(o)].front() = meet; // Raising the topmost node keeps it monotone.
            meetEnd(r, meet, f);
        }
        return f;
    }

    double levelOf(int pool, double volume) const
    {
        const Pool& p = Pools[size_t(pool)];
        if (volume <= 0 || p.capacity <= 0)
            return p.floor;
        const size_t n = p.table.size();
        for (size_t k = 1; k < n; ++k)
            if (volume <= p.table[k])
            {
                const double t = (volume - p.table[k - 1]) / std::max(1e-12, p.table[k] - p.table[k - 1]);
                return detail::lerp(levelAt(p, k - 1), levelAt(p, k), t);
            }
        return p.full;
    }

    // ------------------------------------------------------------------------------- Effects and audio
    std::vector<Effect> effects(const Flow& f) const
    {
        std::vector<Effect> out;
        for (size_t i = 0; i < Reaches.size(); ++i)
        {
            const Reach& r = Reaches[i];
            if (!f.wet(int(i)))
                continue;
            const double fill = f.fill[i];
            const double foam = foamOf(r.kind);
            const double spacing = r.kind == ReachKind::Chute ? 45 : 90;
            genfield::Random rnd{genfield::mix(D.seed ^ genfield::layerId("watercourse.fx") ^ uint64_t(i))};
            // Clear of the junctions and the lip, where another body's current takes over.
            for (double s = 60; s < r.line.s.back() - 60; s += spacing)
            {
                const detail::Near n = at(r.line, s);
                const P2 p = pointAt(r.line, n);
                const double hw = detail::at(r.halfWidth, n) * genfield::dm::pow(fill, 0.4);
                const double off = (2 * rnd.uniform() - 1) * hw * 0.6, roll = rnd.uniform();
                Effect e;
                e.x = p.x - n.ty * off, e.y = p.y + n.tx * off;
                e.z = detail::at(f.level[i], n) + 1;
                e.dirX = n.tx, e.dirY = n.ty;
                e.reach = int(i);
                if (foam > 0.25)
                    e.kind = Effect::FoamStrand, e.size = 0.6 + foam, e.strength = foam * fill;
                else if (roll < 0.35)
                    e.kind = Effect::Ripple, e.size = 0.5 + 0.5 * fill, e.strength = 0.5 * fill;
                else
                    continue;
                out.push_back(e);
            }
            // Eddies on the outside of meander bends, against the cutbank.
            if (r.kind == ReachKind::Meander)
                for (size_t k = 2; k + 2 < r.outside.size(); k += 4)
                    if (r.outside[k] != 0 && std::abs(r.outside[k - 2] - r.outside[k + 2]) < 0.5)
                    {
                        const double tx = r.line.p[k + 1].x - r.line.p[k].x, ty = r.line.p[k + 1].y - r.line.p[k].y;
                        const double l = std::sqrt(tx * tx + ty * ty);
                        if (l <= 0)
                            continue;
                        const double off = r.outside[k] * r.halfWidth[k] * 0.55;
                        Effect e;
                        e.kind = Effect::Eddy;
                        e.x = r.line.p[k].x - ty / l * off, e.y = r.line.p[k].y + tx / l * off;
                        e.z = f.level[i][k] + 1, e.dirX = tx / l, e.dirY = ty / l, e.size = 0.8, e.strength = fill, e.reach = int(i);
                        out.push_back(e);
                    }
        }
        // The falls: a splash fan and mist at the foot, eddies at the plunge pool's sides.
        if (Fall.fromReach >= 0 && f.wet(Fall.fromReach))
        {
            const double fill = f.fill[size_t(Fall.fromReach)];
            const double z = f.pool[size_t(Fall.toPool)];
            Effect fan;
            fan.kind = Effect::SplashFan, fan.x = Fall.footX, fan.y = Fall.footY, fan.z = z + 2;
            fan.dirX = Fall.dirX, fan.dirY = Fall.dirY, fan.size = Fall.halfWidth / 50, fan.strength = fill, fan.pool = Fall.toPool;
            out.push_back(fan);
            Effect mist = fan;
            mist.kind = Effect::Mist, mist.z = z + 40, mist.size = 1 + fill;
            out.push_back(mist);
            const Pool& p = Pools[size_t(Fall.toPool)];
            const P2 c = p.spine.p.front();
            for (int side : {-1, 1})
            {
                Effect e;
                e.kind = Effect::Eddy;
                e.x = c.x - Fall.dirY * side * p.radius * 0.6, e.y = c.y + Fall.dirX * side * p.radius * 0.6, e.z = z + 1;
                e.dirX = Fall.dirX, e.dirY = Fall.dirY, e.size = 0.9, e.strength = fill, e.pool = Fall.toPool;
                out.push_back(e);
            }
        }
        // Ripples where a wet reach enters a pool.
        for (size_t i = 0; i < Reaches.size(); ++i)
            if (Reaches[i].downPool >= 0 && f.wet(int(i)) && Reaches[i].kind != ReachKind::Chute)
            {
                const P2 e = Reaches[i].line.p.back();
                const P2 b = Reaches[i].line.p[Reaches[i].line.p.size() - 2];
                const double l = dist(e.x, e.y, b.x, b.y);
                Effect r;
                r.kind = Effect::Ripple, r.x = e.x, r.y = e.y, r.z = f.pool[size_t(Reaches[i].downPool)] + 1;
                r.dirX = (e.x - b.x) / l, r.dirY = (e.y - b.y) / l, r.size = 1.2, r.strength = f.fill[i], r.reach = int(i);
                out.push_back(r);
            }
        return out;
    }

    std::vector<Voice> voices(const Flow& f) const
    {
        std::vector<Voice> out;
        auto add = [&](Voice::Kind k, const Reach& r, int i, double s, double radius, double volume, double pitch) {
            const detail::Near n = at(r.line, s);
            const P2 p = pointAt(r.line, n);
            out.push_back({k, p.x, p.y, detail::at(f.level[size_t(i)], n), radius, volume * (0.3 + 0.7 * f.fill[size_t(i)]), pitch});
        };
        for (size_t i = 0; i < Reaches.size(); ++i)
        {
            const Reach& r = Reaches[i];
            if (!f.wet(int(i)))
                continue;
            const double len = r.line.s.back();
            switch (r.kind)
            {
            case ReachKind::Tributary:
            case ReachKind::Rill: add(Voice::Trickle, r, int(i), len * 0.2, 900, 0.35, 1.35); break;
            case ReachKind::Chute: add(Voice::Rapids, r, int(i), len * 0.6, 2200, 0.8, 0.85); break;
            case ReachKind::Braid:
            case ReachKind::Main: add(Voice::Riffle, r, int(i), len * 0.5, 1400, 0.5, 1.1); break;
            case ReachKind::Meander: add(Voice::Riffle, r, int(i), len * 0.3, 1200, 0.35, 1.0); break;
            case ReachKind::Spillway: add(Voice::Riffle, r, int(i), std::min(len * 0.5, 600.0), 1200, 0.4, 1.05); break;
            default: break;
            }
        }
        // The falls announce themselves from well beyond sight: the widest radius in the network.
        if (Fall.fromReach >= 0 && f.wet(Fall.fromReach))
        {
            const double fill = f.fill[size_t(Fall.fromReach)];
            out.push_back({Voice::FallsRoar, Fall.footX, Fall.footY, f.pool[size_t(Fall.toPool)] + 50, 4500, 0.6 + 0.4 * fill, 0.7});
        }
        return out;
    }

    // Wake behind a horse moving through water: along the horse's motion relative to the current.
    struct Wake
    {
        bool on = false;
        double dirX = 0, dirY = 0, strength = 0;
    };

    static Wake wake(const stream::Water& w, double vx, double vy)
    {
        Wake out;
        if (!w.wet || w.depth < 3)
            return out;
        const double rx = vx - w.currentX * w.speed, ry = vy - w.currentY * w.speed, n = std::sqrt(rx * rx + ry * ry);
        if (n < 30)
            return out;
        out.on = true;
        out.dirX = -rx / n, out.dirY = -ry / n; // The wake trails behind the relative motion.
        out.strength = detail::clamp01(n / 600) * detail::clamp01(w.depth / 25);
        return out;
    }

    // Lowest bed anywhere in the network, for the arena floor check.
    double lowestBed() const { return LowestBed; }
    double groundStore() const { return GroundStore; }
    double rainPerStep() const { return RainPerStep; }

private:
    static double dist(double ax, double ay, double bx, double by) { return std::sqrt((ax - bx) * (ax - bx) + (ay - by) * (ay - by)); }

    static double speedOf(ReachKind k)
    {
        switch (k)
        {
        case ReachKind::Chute: return 160;
        case ReachKind::Rill: return 35;
        case ReachKind::Tributary: return 45;
        case ReachKind::Braid: return 70;
        case ReachKind::Main: return 80;
        case ReachKind::Meander: return 50;
        case ReachKind::Spillway: return 90;
        default: return 0;
        }
    }

    static double foamOf(ReachKind k)
    {
        switch (k)
        {
        case ReachKind::Chute: return 0.85;
        case ReachKind::Main: return 0.35;
        case ReachKind::Braid: return 0.3;
        case ReachKind::Spillway: return 0.3;
        default: return 0.05;
        }
    }

    static detail::Near at(const Line& line, double s)
    {
        detail::Near n;
        size_t k = 0;
        while (k + 2 < line.s.size() && line.s[k + 1] < s)
            ++k;
        const double len = line.s[k + 1] - line.s[k];
        n.segment = k;
        n.along = len > 0 ? detail::clamp01((s - line.s[k]) / len) : 0;
        n.s = s;
        const P2 a = line.p[k], b = line.p[k + 1];
        if (len > 0)
            n.tx = (b.x - a.x) / len, n.ty = (b.y - a.y) / len;
        return n;
    }

    static P2 pointAt(const Line& line, const detail::Near& n)
    {
        const P2 a = line.p[n.segment], b = line.p[n.segment + 1];
        return {detail::lerp(a.x, b.x, n.along), detail::lerp(a.y, b.y, n.along)};
    }

    static double levelAt(const Pool& p, size_t k) { return detail::lerp(p.floor, p.full, double(k) / double(p.table.size() - 1)); }

    // ---- Valley shape in the canonical frame.
    double valley(double x, double y) const
    {
        const double a = canonicalA(x, y), q = canonicalQ(x, y), aq = std::abs(q);
        // Floodplain, tilting gently to the lake, and the upper valley above the scarp.
        const double lower = D.lowerLift + D.lowerTilt * (1200 - a);
        const double upper = D.lowerLift + D.lowerTilt * (1200 - D.fallA) + D.fallHeight + D.upperTilt * std::max(0.0, D.fallA - a);
        const double w = detail::lerp(D.cliffWidth, D.rampWidth, detail::smoothstep(220, 600, aq));
        const double up = detail::smoothstep(D.fallA + w / 2, D.fallA - w / 2, a);
        double z = detail::lerp(lower, upper, up);
        // Terrace above the floodplain, then the valley sides.
        z += D.terraceRise * detail::smoothstep(1120, 1220, aq) * (1 - up);
        z += D.sideRise * detail::smoothstep(1300, 1550, aq);
        // Levees beside the meander.
        if (MeanderReach >= 0)
        {
            const Reach& m = Reaches[size_t(MeanderReach)];
            if (!m.line.outside(x, y, 260))
            {
                const detail::Near n = detail::nearest(m.line, x, y);
                const double hw = detail::at(m.halfWidth, n);
                z += D.leveeHeight * detail::bump(n.distance - hw - 110, 70) * detail::smoothstep(30, 120, n.s) *
                     detail::smoothstep(m.line.s.back() - 30, m.line.s.back() - 150, n.s);
            }
        }
        // The marsh's firm raised edge, once the marsh's level is known.
        if (Marsh.pool >= 0 && Marsh.bermTop > 0)
        {
            const double d = detail::nearest(Pools[size_t(Marsh.pool)].spine, x, y).distance;
            const double t = std::min(1.0, 1.5 * detail::bump(d - Marsh.crest, (Marsh.rim - Marsh.toe) / 2));
            z = std::max(z, detail::lerp(z, Marsh.bermTop, t));
        }
        // The alluvial fan where the wash leaves the valley side.
        const double r = dist(x, y, FanX, FanY);
        if (r < FanR)
        {
            const double fa = canonicalA(x, y) - canonicalA(FanX, FanY), fq = canonicalQ(x, y) - canonicalQ(FanX, FanY);
            const double spread = detail::smoothstep(-0.3, 0.4, (fa + fq * 0.6) / std::max(1.0, r)); // Opens down-valley and towards the river.
            z += 28 * (1 - r / FanR) * spread;
        }
        return z;
    }

    double carveReach(int i, double x, double y) const
    {
        const Reach& r = Reaches[size_t(i)];
        const detail::Near n = detail::nearest(r.line, x, y);
        const double hw = detail::at(r.halfWidth, n), depth = detail::at(r.depth, n), level = detail::at(r.design, n);
        double slope = r.bankSlope, centre = 0, bar = 0;
        if (!r.outside.empty())
        {
            // Outside a bend the deepest line moves out under a steep cutbank; inside, a sandbar.
            const double o = detail::at(r.outside, n);
            const bool outer = o * n.side > 0;
            slope = detail::lerp(r.bankSlope, outer ? r.cutSlope : r.barSlope, std::abs(o));
            centre = o * hw * 0.3;
            bar = outer ? 0 : std::abs(o);
        }
        // Distance from the deepest line: lateral offset shifted by `centre`, plus any run past an end.
        const double along = std::max(0.0, n.distance * n.distance - n.side * n.side);
        const double off = r.line.p.size() > 1 ? std::sqrt(along + (n.side - centre) * (n.side - centre)) : n.distance;
        if (off <= hw)
            return level - depth * (1 - detail::smooth(off / hw)) + bar * detail::smoothstep(0.25, 0.9, off / hw) * depth * 0.85;
        return level + (off - hw) * slope;
    }

    double carvePool(int i, double x, double y) const
    {
        const Pool& p = Pools[size_t(i)];
        const double d = detail::nearest(p.spine, x, y).distance;
        if (d <= p.radius)
            return p.full - p.depth * (1 - detail::smooth(d / p.radius) * detail::smooth(d / p.radius));
        return p.full + (d - p.radius) * (p.kind == PoolKind::PlungePool ? 0.9 : 0.35);
    }

    double nearestWater(double x, double y) const
    {
        double edge = 1e300;
        for (const Reach& r : Reaches)
            if (r.perennial && !r.line.outside(x, y, MaxHalfWidth + 400))
            {
                const detail::Near n = detail::nearest(r.line, x, y);
                edge = std::min(edge, n.distance - detail::at(r.halfWidth, n));
            }
        for (const Pool& p : Pools)
            if (!p.spine.outside(x, y, p.radius + 400) && p.kind != PoolKind::SeasonalPool)
                edge = std::min(edge, detail::nearest(p.spine, x, y).distance - p.radius);
        return edge;
    }

    double gravelAt(double x, double y) const
    {
        double g = 0;
        if (WashReach >= 0)
        {
            const Reach& w = Reaches[size_t(WashReach)];
            if (!w.line.outside(x, y, 200))
            {
                const detail::Near n = detail::nearest(w.line, x, y);
                g = std::max(g, 1 - detail::smoothstep(detail::at(w.halfWidth, n) * 0.7, detail::at(w.halfWidth, n) * 1.3, n.distance));
            }
        }
        const double r = dist(x, y, FanX, FanY);
        if (r < FanR * 0.8)
            g = std::max(g, 0.7 * (1 - detail::smoothstep(FanR * 0.4, FanR * 0.8, r)));
        // Sandbars on the inside of meander bends, just above low water.
        if (MeanderReach >= 0)
        {
            const Reach& m = Reaches[size_t(MeanderReach)];
            if (!m.line.outside(x, y, MaxHalfWidth))
            {
                const detail::Near n = detail::nearest(m.line, x, y);
                const double o = detail::at(m.outside, n), hw = detail::at(m.halfWidth, n);
                if (o * n.side < 0 && std::abs(o) > 0.5)
                    g = std::max(g, detail::bump(std::abs(n.side) - hw * 0.85, hw * 0.35) * (std::abs(o) - 0.5) * 2);
            }
        }
        return g;
    }

    // ---- Layout.
    Line curve(std::vector<P2> canonical, double amplitude, uint32_t salt, double spacing = 25) const
    {
        // Densify, bend sideways with seeded noise (tapered at both ends) and turn into the world.
        Line canon;
        canon.p = std::move(canonical);
        canon.finish();
        const double total = canon.s.back();
        const int n = std::max(2, int(std::ceil(total / spacing)));
        Line out;
        for (int k = 0; k <= n; ++k)
        {
            const double s = total * k / n;
            const detail::Near at0 = at(canon, s);
            const P2 c = pointAt(canon, at0);
            const double taper = detail::smooth(s / 200) * detail::smooth((total - s) / 200);
            const double bend = amplitude * (2 * stream::detail::noise1(D.seed ^ salt, s / D.bendWavelength) - 1) * taper;
            out.p.push_back(worldOf(c.x - at0.ty * bend, c.y + at0.tx * bend));
        }
        out.finish();
        return out;
    }

    int addReach(ReachKind kind, Line line, double hw0, double hw1, double d0, double d1, double slope)
    {
        Reach r;
        r.kind = kind;
        r.line = std::move(line);
        const size_t n = r.line.p.size();
        for (size_t k = 0; k < n; ++k)
        {
            const double t = n > 1 ? r.line.s[k] / r.line.s.back() : 0;
            r.halfWidth.push_back(detail::lerp(hw0, hw1, detail::smooth(t)));
            r.depth.push_back(detail::lerp(d0, d1, detail::smooth(t)));
        }
        r.bankSlope = r.cutSlope = r.barSlope = slope;
        r.perennial = kind != ReachKind::Abandoned && kind != ReachKind::DryWash;
        Reaches.push_back(std::move(r));
        return int(Reaches.size()) - 1;
    }

    int addPool(PoolKind kind, std::vector<P2> canonicalSpine, double radius, double depth)
    {
        Pool p;
        p.kind = kind;
        for (const P2& c : canonicalSpine)
            p.spine.p.push_back(worldOf(c.x, c.y));
        p.spine.finish();
        p.radius = radius, p.depth = depth;
        Pools.push_back(std::move(p));
        return int(Pools.size()) - 1;
    }

    int junction(double a, double q, std::vector<int> in, std::vector<int> out)
    {
        Junction j;
        const P2 w = worldOf(a, q);
        j.x = w.x, j.y = w.y, j.in = std::move(in), j.out = std::move(out);
        Junctions.push_back(j);
        const int id = int(Junctions.size()) - 1;
        for (int r : Junctions.back().in)
            Reaches[size_t(r)].downJunction = id;
        for (int r : Junctions.back().out)
            Reaches[size_t(r)].upJunction = id;
        return id;
    }

    void lay()
    {
        const double hard = H.rock.hardness;
        // Headwaters: a seep above a spring pool, and a rill from the far valley side.
        SeepX = worldOf(-1290, -520).x, SeepY = worldOf(-1290, -520).y;
        SpringPool = addPool(PoolKind::SpringPool, {{-1150, -450}}, 95, 35);
        SpringReach = addReach(ReachKind::Tributary, curve({{-1150 + 80, -450 + 35}, {-900, -250}, {-600, 0}}, D.bendAmplitude, 11), 45, 70, 18, 30, 0.45);
        RillReach = addReach(ReachKind::Rill, curve({{-1130, 560}, {-880, 300}, {-600, 0}}, D.bendAmplitude, 12), 45, 62, 10, 26, 0.45);
        Reaches[size_t(SpringReach)].upPool = SpringPool;
        Pools[size_t(SpringPool)].outReach = SpringReach;
        // The chute narrows towards the lip.
        const double lipA = D.fallA - D.cliffWidth / 2 - 20;
        ChuteReach = addReach(ReachKind::Chute, curve({{-600, 0}, {lipA, 0}}, 0, 13), 70, 55, 30, 26, detail::lerp(0.6, 0.9, hard));
        junction(-600, 0, {SpringReach, RillReach}, {ChuteReach});
        // The plunge pool under the scarp, its upstream edge under the lip.
        const double poolR = 150, poolA = D.fallA + D.cliffWidth / 2 + poolR - 45;
        Plunge = addPool(PoolKind::PlungePool, {{poolA, 0}}, poolR, 72);
        Reaches[size_t(ChuteReach)].downPool = Plunge;
        Pools[size_t(Plunge)].inReach = ChuteReach;
        MainReach = addReach(ReachKind::Main, curve({{poolA + poolR - 20, 0}, {250, 0}}, 0, 14), 70, 75, 32, 34, 0.5);
        Reaches[size_t(MainReach)].upPool = Plunge;
        Pools[size_t(Plunge)].outReach = MainReach;
        // Braided reach round an island.
        std::vector<P2> left, right;
        for (int k = 0; k <= 12; ++k)
        {
            const double t = k / 12.0, a = detail::lerp(250, 640, t), bulge = 135 * genfield::dm::sin(genfield::dm::kPi * t);
            left.push_back({a, bulge}), right.push_back({a, -bulge});
        }
        Island = addReach(ReachKind::Braid, curve(left, 0, 15, 20), 48, 48, 22, 22, 0.45);
        addReach(ReachKind::Braid, curve(right, 0, 16, 20), 48, 48, 22, 22, 0.45);
        junction(250, 0, {MainReach}, {Island, Island + 1});
        // The meander: one full wave, with cutbanks outside each bend and sandbars inside.
        std::vector<P2> wave;
        for (int k = 0; k <= 32; ++k)
        {
            const double t = k / 32.0, a = detail::lerp(640, 990, t);
            wave.push_back({a, 135 * genfield::dm::sin(2 * genfield::dm::kPi * t) * detail::smooth(std::min(t, 1 - t) * 6)});
        }
        MeanderReach = addReach(ReachKind::Meander, curve(wave, 0, 17, 18), 62, 70, 36, 40, 0.4);
        junction(640, 0, {Island, Island + 1}, {MeanderReach});
        {
            Reach& m = Reaches[size_t(MeanderReach)];
            m.cutSlope = detail::lerp(0.8, 1.2, hard), m.barSlope = 0.18;
            m.outside.assign(m.line.p.size(), 0);
            for (size_t k = 1; k + 1 < m.line.p.size(); ++k)
            {
                const P2 a = m.line.p[k - 1], b = m.line.p[k], c = m.line.p[k + 1];
                const double cross = (b.x - a.x) * (c.y - b.y) - (b.y - a.y) * (c.x - b.x);
                const double l1 = dist(a.x, a.y, b.x, b.y), l2 = dist(b.x, b.y, c.x, c.y);
                const double curvature = l1 > 0 && l2 > 0 ? cross / (l1 * l2 * (l1 + l2) / 2) : 0;
                // Turning left (positive): the outside is to the right.
                m.outside[k] = -std::clamp(curvature * 40, -1.0, 1.0);
            }
        }
        // The lake at the foot of the valley.
        const double lakeR = 210;
        Lake = addPool(PoolKind::Lake, {{990 + lakeR - 40, 0}}, lakeR, 70);
        Reaches[size_t(MeanderReach)].downPool = Lake;
        Pools[size_t(Lake)].inReach = MeanderReach;
        if (H.outlet)
        {
            // Out of the far side of the lake, down the field's edge ramp.
            const double start = 990 + 2 * lakeR - 70;
            Line probe;
            for (double a = start; a < 3000; a += 25)
            {
                const P2 w = worldOf(a, 0);
                if (w.x < L.originX + 40 || w.y < L.originY + 40 || w.x > L.originX + L.patchesX * L.patchSize - 40 ||
                    w.y > L.originY + L.patchesY * L.patchSize - 40 || shaped(w.x, w.y) < L.baseZ + 25)
                    break; // The field's edge, or low on its ramp where the water runs out over the rim.
                probe.p.push_back(w);
            }
            if (probe.p.size() >= 3)
            {
                std::vector<P2> canon;
                for (const P2& w : probe.p)
                    canon.push_back({canonicalA(w.x, w.y), canonicalQ(w.x, w.y)});
                SpillReach = addReach(ReachKind::Spillway, curve(canon, 0, 18), 55, 55, 20, 20, 0.45);
                Reaches[size_t(SpillReach)].upPool = Lake;
                Pools[size_t(Lake)].outReach = SpillReach;
            }
        }
        // Old courses: an oxbow lake cut off from the meander, an abandoned channel to it.
        std::vector<P2> arc;
        for (int k = 0; k <= 10; ++k)
        {
            const double phi = genfield::dm::kPi * (0.15 + 0.7 * k / 10.0);
            arc.push_back({820 + 150 * genfield::dm::cos(phi), -620 + 150 * genfield::dm::sin(phi) - 150});
        }
        Oxbow = addPool(PoolKind::Oxbow, arc, 48, 30);
        addReach(ReachKind::Abandoned, curve({{735, -200}, {790, -340}, {805, -560}}, 0, 19), 45, 45, 14, 14, 0.35);
        // A seasonal pool on the floodplain, filled only by rain.
        Seasonal = addPool(PoolKind::SeasonalPool, {{330, -560}}, 115, 26);
        // The dry wash comes down the valley side and spreads its fan onto the floodplain.
        WashReach = addReach(ReachKind::DryWash, curve({{-760, -1330}, {-420, -1120}, {-60, -900}}, D.bendAmplitude, 20), 50, 65, 24, 18, 0.5);
        FanX = worldOf(-40, -880).x, FanY = worldOf(-40, -880).y, FanR = 420;
        // The marsh: a stadium of soft ground with a reed island, ringed by a firm raised edge.
        const int marsh = addPool(PoolKind::Marsh, {{480, 730}, {920, 730}}, 170, 28);
        Marsh.pool = marsh;
        Marsh.toe = 170 + 30;
        Marsh.soft = Marsh.toe - kSoftMargin;
        Marsh.crest = Marsh.toe + 70;
        Marsh.rim = Marsh.toe + 140;
        const P2 islandAt = worldOf(700, 735);
        Pools[size_t(marsh)].islandX = islandAt.x, Pools[size_t(marsh)].islandY = islandAt.y, Pools[size_t(marsh)].islandRadius = 65;
        MaxHalfWidth = 0;
        for (const Reach& r : Reaches)
            for (double hw : r.halfWidth)
                MaxHalfWidth = std::max(MaxHalfWidth, hw);
        ReachReach = MaxHalfWidth + 700;
        PoolReach = 700;
        // Every reach at a junction shares its bed there: the deepest reach's depth, eased in over 150 cm.
        for (const Junction& j : Junctions)
        {
            double deepest = 0;
            for (int r : j.in)
                deepest = std::max(deepest, Reaches[size_t(r)].depth.back());
            for (int r : j.out)
                deepest = std::max(deepest, Reaches[size_t(r)].depth.front());
            for (int r : j.in)
            {
                Reach& in = Reaches[size_t(r)];
                for (size_t k = 0; k < in.depth.size(); ++k)
                    in.depth[k] = detail::lerp(in.depth[k], deepest, detail::smoothstep(in.line.s.back() - 150, in.line.s.back(), in.line.s[k]));
            }
            for (int r : j.out)
            {
                Reach& out = Reaches[size_t(r)];
                for (size_t k = 0; k < out.depth.size(); ++k)
                    out.depth[k] = detail::lerp(out.depth[k], deepest, 1 - detail::smoothstep(0, 150, out.line.s[k]));
            }
        }
        // Downstream order for routing.
        Order = {SpringReach, RillReach, ChuteReach, MainReach, Island, Island + 1, MeanderReach};
        if (SpillReach >= 0)
            Order.push_back(SpillReach);
        // Falls.
        Fall.fromReach = ChuteReach, Fall.toPool = Plunge;
        const P2 lip = worldOf(D.fallA - D.cliffWidth / 2, 0), foot = worldOf(D.fallA + D.cliffWidth / 2 + 10, 0);
        Fall.lipX = lip.x, Fall.lipY = lip.y, Fall.footX = foot.x, Fall.footY = foot.y;
        Fall.dirX = Dx, Fall.dirY = Dy;
        Fall.halfWidth = 50;
        // Budget sizes from the planet: more groundwater and rain, stronger springs.
        GroundStore = 40 * std::clamp(H.groundwater / 0.3, 0.4, 2.5);
        RainPerStep = 1.2 * std::clamp(0.4 + 0.6 * H.meanRain / 0.05, 0.4, 2.5);
    }

    // Design levels: bankfull water below the banks by the freeboard, falling monotonically down
    // each reach, the same at every junction, and the falls dropping into the plunge pool.
    void levels()
    {
        auto bankAt = [&](const Reach& r, size_t k) {
            const double hw = r.halfWidth[k] + 60;
            const P2 p = r.line.p[k];
            const double tx = k + 1 < r.line.p.size() ? r.line.p[k + 1].x - p.x : p.x - r.line.p[k - 1].x;
            const double ty = k + 1 < r.line.p.size() ? r.line.p[k + 1].y - p.y : p.y - r.line.p[k - 1].y;
            const double l = std::sqrt(tx * tx + ty * ty), nx = -ty / l, ny = tx / l;
            double low = 1e300;
            for (double side : {-1.0, -0.5, 0.0, 0.5, 1.0})
                low = std::min(low, shaped(p.x + nx * hw * side, p.y + ny * hw * side));
            return low;
        };
        for (Reach& r : Reaches)
        {
            r.design.resize(r.line.p.size());
            for (size_t k = 0; k < r.design.size(); ++k)
            {
                // Dry reaches follow the ground; wet ones sit a freeboard below their banks.
                r.design[k] = bankAt(r, k) - (r.perennial ? D.freeboard : 0) + (r.perennial ? 0 : 0);
                if (!r.perennial || r.kind == ReachKind::Spillway)
                    r.design[k] = shaped(r.line.p[k].x, r.line.p[k].y) - (r.perennial ? 6 : 2);
            }
            for (size_t k = 1; k < r.design.size(); ++k)
                r.design[k] = std::min(r.design[k], r.design[k - 1]);
        }
        auto forward = [&](Reach& r) {
            for (size_t k = 1; k < r.design.size(); ++k)
                r.design[k] = std::min(r.design[k], r.design[k - 1]);
        };
        auto backward = [&](Reach& r) {
            for (size_t k = r.design.size() - 1; k-- > 0;)
                r.design[k] = std::min(r.design[k], r.design[k + 1] + D.maxFall * (r.line.s[k + 1] - r.line.s[k]));
        };
        // Every reach at a junction takes the lowest level there; levels below it follow.
        auto junctions = [&] {
            for (const Junction& j : Junctions)
            {
                double meet = 1e300;
                for (int r : j.in)
                    meet = std::min(meet, Reaches[size_t(r)].design.back());
                for (int r : j.out)
                    meet = std::min(meet, Reaches[size_t(r)].design.front());
                for (int r : j.in)
                    Reaches[size_t(r)].design.back() = meet;
                for (int r : j.out)
                {
                    Reaches[size_t(r)].design.front() = meet;
                    forward(Reaches[size_t(r)]);
                }
            }
        };
        // Levels only ever fall, so a few rounds settle every constraint together.
        for (int round = 0; round < 6; ++round)
        {
            junctions();
            // The plunge pool, and so the main reach, sits at least most of a fall below the lip.
            Reach& main = Reaches[size_t(MainReach)];
            main.design.front() = std::min(main.design.front(), Reaches[size_t(ChuteReach)].design.back() - 0.6 * D.fallHeight);
            forward(main);
            junctions();
            // Upstream from the bottom: no drop steeper than maxFall, except the chute's cascade.
            for (auto it = Order.rbegin(); it != Order.rend(); ++it)
            {
                Reach& r = Reaches[size_t(*it)];
                if (r.kind == ReachKind::Spillway)
                    continue; // It follows the ground off the plateau, below.
                if (*it != ChuteReach)
                {
                    backward(r);
                    continue;
                }
                // Two 12 cm cascade steps, then rapids to the lip.
                const double total = r.line.s.back();
                for (size_t k = r.design.size() - 1; k-- > 0;)
                {
                    const double s = r.line.s[k];
                    const double step = (s < total * 0.35 ? 12 : 0) + (s < total * 0.65 ? 12 : 0);
                    r.design[k] = std::max(std::min(r.design[k], r.design.back() + step + 0.05 * (total - s)), r.design[k + 1]);
                }
            }
        }
        junctions();
        for (Reach& r : Reaches)
        {
            r.bed.resize(r.design.size());
            for (size_t k = 0; k < r.bed.size(); ++k)
                r.bed[k] = r.design[k] - r.depth[k];
        }
        // Pools: spill at their outflow's level, or below their rim when closed.
        auto rimOf = [&](const Pool& p) {
            double low = 1e300;
            const double r = p.radius + 90;
            for (const P2& c : p.spine.p)
                for (int k = 0; k < 16; ++k)
                {
                    const double phi = 2 * genfield::dm::kPi * k / 16;
                    const double x = c.x + r * genfield::dm::cos(phi), y = c.y + r * genfield::dm::sin(phi);
                    if (detail::nearest(p.spine, x, y).distance >= r - 1)
                        low = std::min(low, shaped(x, y));
                }
            return low;
        };
        for (size_t i = 0; i < Pools.size(); ++i)
        {
            Pool& p = Pools[i];
            double full = rimOf(p) - D.freeboard;
            if (p.outReach >= 0 && int(i) != Lake)
                full = Reaches[size_t(p.outReach)].design.front();
            if (p.inReach >= 0 && int(i) != Plunge)
                full = std::min(full, Reaches[size_t(p.inReach)].design.back());
            if (p.kind == PoolKind::Marsh)
                full = rimOf(p) - 12;
            p.full = full;
            p.floor = full - p.depth;
        }
        // The lake without an outlet is an inland sink: it holds water below its rim.
        Pool& lake = Pools[size_t(Lake)];
        if (lake.outReach < 0)
            lake.full = std::min(lake.full, rimOf(lake) - D.freeboard), lake.floor = lake.full - lake.depth;
        // The spillway leaves the lake at its full level and runs down to the field's edge, its bed
        // never nearer the arena floor than 8 cm.
        if (SpillReach >= 0)
        {
            Reach& r = Reaches[size_t(SpillReach)];
            r.design.front() = std::min(r.design.front(), lake.full);
            lake.full = r.design.front(), lake.floor = lake.full - lake.depth;
            for (size_t k = 1; k < r.design.size(); ++k)
                r.design[k] = std::min(r.design[k], r.design[k - 1]);
            for (size_t k = 0; k < r.design.size(); ++k)
            {
                r.depth[k] = std::clamp(r.design[k] - (L.baseZ + 8), 3.0, r.depth[k]);
                r.bed[k] = r.design[k] - r.depth[k];
            }
        }
        // A pool low on the field's edge ramp (the lake) gets shallower rather than cut through the floor.
        for (Pool& p : Pools)
        {
            p.depth = std::clamp(p.full - (L.baseZ + 8), 10.0, p.depth);
            p.floor = p.full - p.depth;
        }
        Fall.top = Reaches[size_t(ChuteReach)].design.back();
        if (Marsh.pool >= 0)
            Marsh.bermTop = Pools[size_t(Marsh.pool)].full + 30;
        LowestBed = 1e300;
        for (const Reach& r : Reaches)
            for (double b : r.bed)
                LowestBed = std::min(LowestBed, b);
        for (const Pool& p : Pools)
            LowestBed = std::min(LowestBed, p.floor);
        if (LowestBed < L.baseZ + 5)
            Error = "the network's bed would reach " + std::to_string(int(LowestBed)) + " cm, at or below the arena floor";
    }

    // Volume against level for every pool, from the carved ground on a 25 cm grid.
    void tables()
    {
        for (size_t i = 0; i < Pools.size(); ++i)
        {
            Pool& p = Pools[i];
            p.table.assign(32, 0);
            double minX = p.spine.minX - p.radius * 1.2, maxX = p.spine.maxX + p.radius * 1.2;
            double minY = p.spine.minY - p.radius * 1.2, maxY = p.spine.maxY + p.radius * 1.2;
            const double cell = 25, area = cell * cell / 1e4;
            for (double y = std::floor(minY / cell) * cell; y <= maxY; y += cell)
                for (double x = std::floor(minX / cell) * cell; x <= maxX; x += cell)
                {
                    if (detail::nearest(p.spine, x, y).distance > p.radius * 1.1)
                        continue;
                    if (p.islandRadius > 0 && dist(x, y, p.islandX, p.islandY) < p.islandRadius)
                        continue;
                    const double g = height(x, y);
                    for (size_t k = 0; k < p.table.size(); ++k)
                        p.table[k] += std::max(0.0, levelAt(p, k) - g) / 100 * area;
                    if (g < p.full)
                        p.area += area;
                }
            for (size_t k = 1; k < p.table.size(); ++k)
                p.table[k] = std::max(p.table[k], p.table[k - 1] + 1e-9); // Strictly rising, so it inverts.
            p.capacity = p.table.back();
        }
        for (size_t i = 0; i < Reaches.size(); ++i)
        {
            const ReachKind k = Reaches[i].kind;
            const double share = int(i) == SpringReach ? 0.45 : int(i) == RillReach ? 0.35 : k == ReachKind::Braid ? 0.4 : 0.8;
            Reaches[i].bankfullQ = 1.35 * share * RainPerStep * 0.92;
        }
    }

    // Bring a reach's last node to `meet`: a backwater raises the water behind it, a drawdown
    // lowers it over the last 150 cm. The level stays above the bed and never rises downstream.
    void meetEnd(int r, double meet, Flow& f) const
    {
        auto& lv = f.level[size_t(r)];
        const Reach& reach = Reaches[size_t(r)];
        const double delta = meet - lv.back(), total = reach.line.s.back();
        if (delta < 0)
            for (size_t k = 0; k < lv.size(); ++k)
                lv[k] = std::max(reach.bed[k] + 0.5, lv[k] + delta * detail::smoothstep(total - 150, total, reach.line.s[k]));
        lv.back() = meet;
        for (size_t k = lv.size() - 1; k-- > 0;)
            lv[k] = std::max(lv[k], lv[k + 1]);
    }

    std::shared_ptr<const genfield::Ground> Base;
    genfield::Layout L;
    Hydrology H;
    Design D;
    double Dx = 1, Dy = 0, Cx = 0, Cy = 0;
    std::vector<Reach> Reaches;
    std::vector<Pool> Pools;
    std::vector<Junction> Junctions;
    std::vector<int> Order;
    Falls Fall;
    Wetland Marsh;
    int SpringPool = -1, SpringReach = -1, RillReach = -1, ChuteReach = -1, Plunge = -1, MainReach = -1, Island = -1;
    int MeanderReach = -1, Lake = -1, SpillReach = -1, Oxbow = -1, Seasonal = -1, WashReach = -1;
    double SeepX = 0, SeepY = 0, FanX = 0, FanY = 0, FanR = 400;
    double MaxHalfWidth = 0, ReachReach = 0, PoolReach = 0, LowestBed = 0;
    double GroundStore = 40, RainPerStep = 1.2;
    std::string Error;
};

// ------------------------------------------------------------------------------------------------

// Empty when the field can hold the network.
inline std::string fits(const genfield::Field& f)
{
    if (std::string e = genfield::validate(f); !e.empty())
        return e;
    const genfield::Layout& l = f.layout;
    if (l.patchesX * l.patchSize < 4000 || l.patchesY * l.patchSize < 4000)
        return "the watercourse needs a field of at least 40 x 40 m: use -FieldPatches=4x4";
    return {};
}

struct Built
{
    std::string error;
    std::shared_ptr<const Ground> ground;
    genfield::Field field; // The input field with the network's ground.
    bool ok() const { return error.empty(); }
};

// Carves the network into a field's ground (its source, or the preset when it has none).
inline Built build(const genfield::Field& f, const Hydrology& h, const Design& d = {})
{
    Built out;
    if (std::string e = fits(f); !e.empty())
        return out.error = e, out;
    if (!std::isfinite(h.dirX) || !std::isfinite(h.dirY) || (h.dirX == 0 && h.dirY == 0))
        return out.error = "the drainage direction must be finite and non-zero", out;
    std::shared_ptr<const genfield::Ground> base = f.ground;
    if (!base)
        base = std::make_shared<stream::detail::PresetGround>(f);
    auto g = std::make_shared<Ground>(base, f.layout, h, d);
    if (!g->error().empty())
        return out.error = g->error(), out;
    out.ground = g;
    out.field = f;
    out.field.ground = g;
    return out;
}

// Fingerprints for peers to compare: the carved ground over the field, and a water state.
inline uint64_t groundDigest(const Ground& g)
{
    const genfield::Layout& l = g.layout();
    uint64_t h = genfield::mix(kVersion);
    auto add = [&](double v) { h = genfield::mix(h ^ static_cast<uint64_t>(std::llround(v * 10))); };
    const int64_t nx = l.patchesX * genfield::cellsPerPatch(l), ny = l.patchesY * genfield::cellsPerPatch(l);
    for (int64_t j = 0; j <= ny; j += 2)
        for (int64_t i = 0; i <= nx; i += 2)
            add(g.height(genfield::latticeX(l, i), genfield::latticeY(l, j)));
    for (const Blocker& b : g.blockers())
    {
        h = genfield::mix(h ^ b.id);
        for (double v : {b.x, b.y, b.z, b.yaw, b.halfLength, b.halfWidth, b.halfHeight})
            add(v);
    }
    return h;
}

inline uint64_t stateDigest(const Ground& g, const State& s)
{
    uint64_t h = genfield::mix(uint64_t(s.step) ^ (uint64_t(kVersion) << 40));
    auto add = [&](double v) { h = genfield::mix(h ^ static_cast<uint64_t>(std::llround(v * 1000))); };
    add(s.groundwater);
    for (double v : s.volume)
        add(v);
    const Flow f = g.flowOf(s);
    for (double v : f.fill)
        add(v);
    for (double v : f.pool)
        add(v);
    return h;
}

// Total water reached by following the network from each spring: the terminal pool or the outlet.
struct Trace
{
    std::vector<int> path; // Reaches, downstream.
    int terminalPool = -1;
    bool leavesField = false;
};

inline Trace follow(const Ground& g, int reach)
{
    Trace t;
    std::vector<bool> seen(g.reaches().size(), false);
    while (reach >= 0 && !seen[size_t(reach)])
    {
        seen[size_t(reach)] = true;
        t.path.push_back(reach);
        const Reach& r = g.reaches()[size_t(reach)];
        if (r.kind == ReachKind::Spillway)
            return t.leavesField = true, t;
        if (r.downJunction >= 0)
        {
            reach = g.junctions()[size_t(r.downJunction)].out.front();
            continue;
        }
        if (r.downPool >= 0)
        {
            const Pool& p = g.pools()[size_t(r.downPool)];
            t.terminalPool = r.downPool;
            reach = p.outReach;
            continue;
        }
        break;
    }
    return t;
}

} // namespace course

GENFIELD_EXACT_END
