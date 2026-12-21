#pragma once
// PlanetGround: generation-field ground sampled from a planet simulation snapshot. Plain C++20 on
// top of Field.h and the Planet experiment's headers, so Tools/PlanetGround runs it offline.
//
// Snapshot  An immutable planet::World at one step. Sampling never ticks or edits it, so every
//           patch built from one snapshot sees the same world, including applied edits.
// Surface   A cube face and face coordinates (u, v) in [-1, 1], mapped to the sphere by
//           planet::cube. These are the stable surface coordinates: a point keeps them whichever
//           patch, anchor or snapshot samples it.
// Units     World X = u · S and world Y = v · S in centimetres, with S = radius in cm, so one world
//           centimetre is one real centimetre at the face centre. The stretch grows towards the
//           face edges (about 2.8 times across the face at the corners). +X follows u, +Y follows v
//           and +Z points away from the planet. Faces 0–2 appear mirrored compared with the
//           simulation's right-handed frame, because Unreal is left-handed.
// Height    World Z = baseZ + elevation (m) · 100 · reliefScale + fine relief. Elevation is the
//           simulation's interpolated cell height (sea level 0). Fine relief is value noise on
//           the sphere itself, so it is continuous across cube-face edges. Its amplitude rises
//           with elevation and falls with sediment.
// Weights   soil = cell soil × sediment depth, with depth = sediment / (sediment + 300 m) so the
//           land cells of a typical world spread over 0.25–0.8. wetness = half mean rain / 0.1
//           plus half groundwater / 0.4, the 90th percentiles of land cells. exclusion is 1 below
//           sea level and path 0. Each gets a little fine noise. Height, soil and wetness change
//           between snapshots as the world erodes and its climate moves.
// Identity  Placement candidates come from Field.h. Their ids use world cells, which are face
//           coordinates, so they are tied to the surface. Height and weights may change between
//           snapshots; x, y and id do not.
// Arena     toArena() frames a planet field for the Unreal preview: the same heights and weights,
//           moved to the arena's layout, lowered to sit on the arena floor and faded to it at the
//           fixture's edge, with the fixture's path and keep-out. Its placement ids use arena
//           coordinates and a seed salted by the planet patch, so they are stable for one anchor
//           but not shared between neighbouring anchors. Travel across anchors needs a floating
//           origin and belongs to streaming (#72) and the rideable region (#27).
#include "Features/GenerationField/Field.h"
#include "Features/Planet/World.h"
#include "Foundation/CommandLine.h"

#include <optional>
#include <string_view>

// Placement thresholds must round the same on every peer: no FMA contraction (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace planetground
{

inline constexpr uint32_t kSimulationVersion = 2; // Matches Planet-v2 journals and checkpoints.

struct Snapshot
{
    std::shared_ptr<const planet::World> world;
    uint32_t seed = 0;
    uint32_t version = kSimulationVersion;
    int step = 0;
};

// Runs a fresh simulation to an absolute step. The result is shared and never changes.
inline Snapshot simulate(uint32_t seed, int depth, int step)
{
    auto world = std::make_shared<planet::World>(seed, depth);
    while (world->step < step)
        world->tick();
    return {world, seed, kSimulationVersion, step};
}

struct Anchor
{
    int face = 0;
    double u = 0, v = 0;
};

struct Scale
{
    double radiusMetres = 6371000; // A whole number of 10 m, so faces hold whole 10 m patches.
    double reliefScale = 1;        // Multiplies simulated elevation.
    double fineRelief = 1;         // Multiplies fine relief.
};

inline double cmPerFaceUnit(const Scale& s) { return s.radiusMetres * 100; }

// The face and face coordinates of a direction.
// -PlanetAnchor=face,u,v from a whole command line. All three numbers or nothing (#82 kept one).
inline std::optional<Anchor> anchorFromCommandLine(std::string_view line)
{
    const auto text = cmdline::value(line, "PlanetAnchor=");
    const auto parts = text ? cmdline::numbers(*text) : std::nullopt;
    if (!parts || parts->size() != 3)
        return std::nullopt;
    return Anchor{int((*parts)[0]), (*parts)[1], (*parts)[2]};
}

inline Anchor surfaceOf(planet::V p)
{
    const double ax = std::abs(p.x), ay = std::abs(p.y), az = std::abs(p.z);
    if (ax >= ay && ax >= az)
        return {p.x > 0 ? 0 : 3, p.y / p.x, p.z / p.x};
    if (ay >= az)
        return {p.y > 0 ? 1 : 4, p.z / p.y, p.x / p.y};
    return {p.z > 0 ? 2 : 5, p.x / p.z, p.y / p.z};
}

namespace detail
{
// Value noise in [0, 1] on a 3D lattice, keyed like genfield::key.
inline double noise3(uint64_t seed, uint32_t channel, double x, double y, double z)
{
    const double fx = std::floor(x), fy = std::floor(y), fz = std::floor(z);
    const auto ix = static_cast<int64_t>(fx), iy = static_cast<int64_t>(fy), iz = static_cast<int64_t>(fz);
    auto fade = [](double t) { return t * t * t * (t * (t * 6 - 15) + 10); };
    const double tx = fade(x - fx), ty = fade(y - fy), tz = fade(z - fz);
    auto at = [&](int64_t a, int64_t b, int64_t c) {
        uint64_t h = genfield::mix(seed ^ genfield::mix(channel));
        h = genfield::mix(h ^ static_cast<uint64_t>(a));
        h = genfield::mix(h ^ static_cast<uint64_t>(b));
        return genfield::unit(genfield::mix(h ^ static_cast<uint64_t>(c)));
    };
    auto lerp = [](double a, double b, double t) { return a + (b - a) * t; };
    const double x00 = lerp(at(ix, iy, iz), at(ix + 1, iy, iz), tx), x10 = lerp(at(ix, iy + 1, iz), at(ix + 1, iy + 1, iz), tx);
    const double x01 = lerp(at(ix, iy, iz + 1), at(ix + 1, iy, iz + 1), tx), x11 = lerp(at(ix, iy + 1, iz + 1), at(ix + 1, iy + 1, iz + 1), tx);
    return lerp(lerp(x00, x10, ty), lerp(x01, x11, ty), tz);
}
inline constexpr uint32_t kFineA = genfield::layerId("planet.fineA"), kFineB = genfield::layerId("planet.fineB"),
                          kSoilJitter = genfield::layerId("planet.soil"), kWetJitter = genfield::layerId("planet.wet");
} // namespace detail

// What the simulation says at one point, for the debug readout.
struct Readout
{
    Anchor surface;
    int cell = -1;
    double elevation = 0, temperature = 0, meanRain = 0, soil = 0, groundwater = 0, plants = 0, sediment = 0;
    double relief = 0; // Fine relief, cm.
};

class Ground final : public genfield::Ground
{
public:
    // hintX and hintY are any world position near where sampling will happen. They only speed up
    // the search for the containing cell; every answer is the same wherever the search starts.
    Ground(Snapshot snapshot, int face, Scale scale, double baseZ, double hintX = 0, double hintY = 0)
        : Snap(std::move(snapshot)), Face(face), Size(scale), Base(baseZ), S(cmPerFaceUnit(scale))
    {
        Hint = Snap.world->grid.nearest(direction(hintX, hintY));
    }

    planet::V direction(double x, double y) const { return planet::cube(Face, x / S, y / S); }

    double height(double x, double y) const override
    {
        const planet::V p = direction(x, y);
        const Spot at = locate(p);
        return Base + read(at, &planet::Cell::h) * 100 * Size.reliefScale + relief(p, at);
    }

    void weights(double x, double y, genfield::Sample& out) const override
    {
        const planet::V p = direction(x, y);
        const Spot at = locate(p);
        const double fine = detail::noise3(Snap.seed, detail::kSoilJitter, p.x * S / 900, p.y * S / 900, p.z * S / 900) - 0.5;
        const double wetFine = detail::noise3(Snap.seed, detail::kWetJitter, p.x * S / 700, p.y * S / 700, p.z * S / 700) - 0.5;
        const double sediment = std::max(0.0, read(at, &planet::Cell::sediment));
        out.soil = genfield::detail::clamp01(read(at, &planet::Cell::soil) * sediment / (sediment + 300) + 0.3 * fine);
        const double rain = read(at, &planet::Cell::meanRain), ground = read(at, &planet::Cell::ground);
        out.wetness = genfield::detail::clamp01(0.5 * rain / 0.1 + 0.5 * ground / 0.4 + 0.3 * wetFine);
        out.exclusion = 1 - genfield::detail::smoothstep(-2, 2, read(at, &planet::Cell::h));
        out.path = 0;
    }

    Readout readout(double x, double y) const
    {
        const planet::V p = direction(x, y);
        const Spot at = locate(p);
        Readout r;
        r.surface = surfaceOf(p);
        r.cell = at.cell[0];
        r.elevation = read(at, &planet::Cell::h);
        r.temperature = read(at, &planet::Cell::temp);
        r.meanRain = read(at, &planet::Cell::meanRain);
        r.soil = read(at, &planet::Cell::soil);
        r.groundwater = read(at, &planet::Cell::ground);
        r.plants = read(at, &planet::Cell::plants);
        r.sediment = read(at, &planet::Cell::sediment);
        r.relief = relief(p, at);
        return r;
    }

    const Snapshot& snapshot() const { return Snap; }
    int face() const { return Face; }

private:
    // The simulation triangle around a direction and its barycentric weights: planet::Grid::field's
    // search, done once per point so every field read shares it.
    struct Spot
    {
        int cell[3] = {0, 0, 0};
        double weight[3] = {1, 0, 0};
    };

    Spot locate(planet::V p) const
    {
        const planet::Grid& g = Snap.world->grid;
        int a = Hint;
        for (;;) // Greedy walk to the nearest cell, as planet::Grid::nearest does from cell 0.
        {
            int best = a;
            for (int b : g.links[size_t(a)])
                if (p.dot(g.points[size_t(b)]) > p.dot(g.points[size_t(best)]))
                    best = b;
            if (best == a)
                break;
            a = best;
        }
        Spot at;
        at.cell[0] = a;
        const planet::V x = g.points[size_t(a)];
        const auto& fan = g.links[size_t(a)];
        for (int b : fan)
            for (int c : fan)
            {
                const auto& lb = g.links[size_t(b)];
                if (b >= c || std::find(lb.begin(), lb.end(), c) == lb.end())
                    continue;
                const planet::V y = g.points[size_t(b)], z = g.points[size_t(c)];
                const double u = p.dot(y.cross(z)), v = p.dot(z.cross(x)), w = p.dot(x.cross(y)), s = u + v + w;
                if (std::abs(s) > 1e-14 && u / s >= -1e-10 && v / s >= -1e-10 && w / s >= -1e-10)
                {
                    at.cell[1] = b, at.cell[2] = c;
                    at.weight[0] = u / s, at.weight[1] = v / s, at.weight[2] = w / s;
                    return at;
                }
            }
        return at;
    }

    double read(const Spot& at, double planet::Cell::*member) const
    {
        const auto& cells = Snap.world->cells;
        return at.weight[0] * cells[size_t(at.cell[0])].*member + at.weight[1] * cells[size_t(at.cell[1])].*member +
               at.weight[2] * cells[size_t(at.cell[2])].*member;
    }

    // Up to about a metre of broad swells and a few centimetres of facets, rougher on high
    // rock and smoother on deep sediment.
    double relief(planet::V p, const Spot& at) const
    {
        const double rugged = genfield::detail::clamp01(read(at, &planet::Cell::h) / 2500);
        const double smooth = genfield::detail::clamp01(read(at, &planet::Cell::sediment) / 60);
        const double amplitude = Size.fineRelief * (40 + 60 * rugged) * (1 - 0.4 * smooth);
        const double a = detail::noise3(Snap.seed, detail::kFineA, p.x * S / 600, p.y * S / 600, p.z * S / 600);
        const double b = detail::noise3(Snap.seed, detail::kFineB, p.x * S / 180, p.y * S / 180, p.z * S / 180);
        return amplitude * (0.8 * a + 0.2 * b);
    }

    Snapshot Snap;
    int Face;
    Scale Size;
    double Base;
    double S;
    int Hint = 0;
};

struct Placed
{
    std::string error;
    genfield::Field field;
    bool ok() const { return error.empty(); }
};

// A generation field whose patch (0, 0) is the whole patch containing the anchor. Patches line up
// with the face lattice, so neighbouring anchors share patches, ids and edges.
inline Placed place(const Snapshot& snapshot, const Anchor& anchor, const Scale& scale = {}, int patchesX = 2, int patchesY = 1)
{
    Placed out;
    if (!snapshot.world || snapshot.world->size() == 0)
        return out.error = "the snapshot has no world", out;
    if (anchor.face < 0 || anchor.face > 5 || !(std::abs(anchor.u) <= 1) || !(std::abs(anchor.v) <= 1))
        return out.error = "the anchor needs a face from 0 to 5 and coordinates within [-1, 1]", out;
    if (!(scale.radiusMetres >= 1000) || std::fmod(scale.radiusMetres, 10) != 0 || !std::isfinite(scale.reliefScale) ||
        !std::isfinite(scale.fineRelief))
        return out.error = "the radius must be a whole number of 10 m, at least 1 km", out;
    genfield::Field& f = out.field;
    f.seed = snapshot.seed;
    f.layout.patchesX = patchesX, f.layout.patchesY = patchesY;
    const double S = cmPerFaceUnit(scale), size = f.layout.patchSize;
    // Keep the patches on this face: the last patch must end at or before the face edge.
    const double last = S - size * std::max(patchesX, patchesY);
    f.layout.originX = std::floor(std::clamp(anchor.u * S, -S, last) / size) * size;
    f.layout.originY = std::floor(std::clamp(anchor.v * S, -S, last) / size) * size;
    f.ground = std::make_shared<Ground>(snapshot, anchor.face, scale, f.layout.baseZ, f.layout.originX, f.layout.originY);
    if (std::string e = genfield::validate(f); !e.empty())
        return out.error = e, out;
    // Refuse a region that is mostly sea: nothing could stand there. A shore is fine; its wet
    // part carries exclusion 1, so placement keeps off it.
    int wet = 0, total = 0;
    const double w = size * f.layout.patchesX, d = size * f.layout.patchesY;
    for (double y = 125; y < d; y += 250)
        for (double x = 125; x < w; x += 250, ++total)
            wet += genfield::sample(f, f.layout.originX + x, f.layout.originY + y).exclusion > 0.5;
    if (wet * 2 > total)
        return out.error = "the region is mostly under the sea (" + std::to_string(wet * 100 / total) + "% of it)", out;
    return out;
}

// A planet field moved onto an arena layout. See "Arena" at the top.
class ArenaGround final : public genfield::Ground
{
public:
    ArenaGround(std::shared_ptr<const genfield::Ground> planet, genfield::Layout arena, double dx, double dy, double datum)
        : Planet(std::move(planet)), L(arena), Dx(dx), Dy(dy), Datum(datum)
    {
    }

    double height(double x, double y) const override
    {
        const double u = x - L.originX, v = y - L.originY;
        const double rise = Planet->height(x + Dx, y + Dy) - Datum;
        return L.baseZ + genfield::detail::inside(L, u, v) * rise * (1 - 0.75 * genfield::detail::pathWeight(L, u, v));
    }

    void weights(double x, double y, genfield::Sample& out) const override
    {
        const double u = x - L.originX, v = y - L.originY;
        Planet->weights(x + Dx, y + Dy, out);
        out.path = genfield::detail::pathWeight(L, u, v);
        out.exclusion = std::max(out.exclusion, genfield::detail::exclusionWeight(L, u, v));
    }

    const genfield::Ground& planet() const { return *Planet; }
    // Arena position to planet field position.
    double planetX(double x) const { return x + Dx; }
    double planetY(double y) const { return y + Dy; }

private:
    std::shared_ptr<const genfield::Ground> Planet;
    genfield::Layout L;
    double Dx, Dy, Datum;
};

// The planet field `placed` (from place()) on the arena's layout, with its patch count. The lowest
// planet height over the fixture sits at the arena's baseZ.
inline genfield::Field toArena(const genfield::Field& placed, const genfield::Layout& arena = {})
{
    if (!placed.ground)
        return placed;
    genfield::Field f;
    f.version = placed.version;
    f.preset = placed.preset;
    f.layout = arena;
    f.layout.patchesX = placed.layout.patchesX, f.layout.patchesY = placed.layout.patchesY;
    f.layout.cell = placed.layout.cell, f.layout.patchSize = placed.layout.patchSize;
    const double dx = placed.layout.originX - f.layout.originX, dy = placed.layout.originY - f.layout.originY;
    const auto px = static_cast<int64_t>(std::floor(placed.layout.originX / placed.layout.patchSize));
    const auto py = static_cast<int64_t>(std::floor(placed.layout.originY / placed.layout.patchSize));
    const int face = placed.ground ? static_cast<const Ground&>(*placed.ground).face() : 0;
    f.seed = uint32_t(genfield::mix(genfield::mix(placed.seed ^ genfield::mix(uint64_t(face) + 1)) ^ genfield::mix(uint64_t(px)) ^
                                    (genfield::mix(uint64_t(py)) << 1)));
    double datum = 1e300;
    const double w = f.layout.patchSize * f.layout.patchesX, d = f.layout.patchSize * f.layout.patchesY;
    for (double y = 0; y <= d; y += f.layout.cell)
        for (double x = 0; x <= w; x += f.layout.cell)
            datum = std::min(datum, placed.ground->height(placed.layout.originX + x, placed.layout.originY + y));
    f.ground = std::make_shared<ArenaGround>(placed.ground, f.layout, dx, dy, datum);
    return f;
}

// A fingerprint of the simulated world, so peers can confirm they hold the same snapshot.
inline uint64_t digest(const Snapshot& s)
{
    uint64_t h = genfield::mix(uint64_t(s.seed) ^ (uint64_t(s.version) << 32) ^ genfield::mix(uint64_t(s.step)));
    if (!s.world)
        return h;
    for (const planet::Cell& c : s.world->cells)
        for (double v : {c.h, c.soil, c.sediment, c.meanRain, c.ground, c.temp})
        {
            uint64_t bits;
            std::memcpy(&bits, &v, sizeof bits);
            h = genfield::mix(h ^ bits);
        }
    return h;
}

// A temperate, moist, low-lying land cell near a face centre, where the cube mapping stretches
// least: the first place to ride. Ties go to the lower index.
inline Anchor temperate(const Snapshot& snapshot)
{
    const planet::World& w = *snapshot.world;
    int best = -1;
    double score = -1e9;
    for (int i = 0; i < w.size(); ++i)
    {
        const planet::Cell& c = w.cells[size_t(i)];
        if (c.h < 20 || c.h > 1500 || c.temp < 6 || c.temp > 18)
            continue;
        const Anchor a = surfaceOf(w.grid.points[size_t(i)]);
        const double s = c.meanRain - std::abs(c.temp - 12) * 0.02 - c.h * 0.0001 - 0.3 * std::max(std::abs(a.u), std::abs(a.v));
        if (s > score)
            score = s, best = i;
    }
    return surfaceOf(w.grid.points[size_t(best < 0 ? 0 : best)]);
}

} // namespace planetground

GENFIELD_EXACT_END
