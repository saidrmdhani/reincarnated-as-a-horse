#pragma once
// Strata: plate history made readable in the ground. Plain C++20 on top of Field.h and the Planet
// headers, so Tools/Strata runs it offline and every peer derives the same relief from the same
// replicated inputs.
//
// Three layers, kept apart on purpose:
//   History  What the planet simulation says about a site: the nearest plate boundary and its
//            kind, how far away it is, convergence, uplift, erosion, sediment, rain, temperature,
//            karst, and from those the rock family, strike and dip. Pure data, read once.
//   Design   The local relief numbers that history implies, in centimetres: ridge spacing and
//            height, saddles, bed thickness and benches, ravine depth and width, fault blocks and
//            their throw. Pure data; designers or tests may edit it.
//   Ground   A genfield::Ground that adds that relief to whatever ground it wraps (the test field or
//            PlanetGround's arena framing) and paints substrate and exposed rock bands. Meshes and
//            collision come from Field.h's triangles, so what a rider sees is what a hoof hits.
//
// Coordinates. Relief is a pure function of the planet-field position (x + dx, y + dy), where
// (dx, dy) is the arena framing's offset (0 on the test field). Strike is an angle in world XY,
// degrees from +X. "Along strike" is s = x cos + y sin, "along dip" d = -x sin + y cos. Beds dip by
// `dip` degrees towards +d, so bed surfaces are the planes z = d tan(dip) + n * bedThickness.
//
// Determinism. Every trigonometric call goes through genfield::dm, and the header sits inside
// GENFIELD_EXACT_BEGIN/END, so peers on different compilers round the same. Random choices come
// from genfield::mix keyed by the design's salt, a channel and a lattice index, never call order.
#include "Features/GenerationField/Field.h"
#include "Features/PlanetGround/PlanetGround.h"

#include <array>

GENFIELD_EXACT_BEGIN

namespace strata
{

// Changing a formula below changes every relief. Bump the version with it.
inline constexpr uint32_t kVersion = 1;

enum class Rock : uint8_t { Granite, Sandstone, Limestone, Shale, Shingle, Count };
enum class Boundary : uint8_t { Interior, Convergent, Divergent, Transform, Count };
// T01 plains, downs, plateau; T02 ridge, peak, saddle; T03 escarpment, terrace, mesa;
// T04 ravine, gorge (slot canyons included), gully; T06 fault scarp, rift, uplifted block.
enum class Landform : uint8_t
{
    Plains, Downs, Plateau,
    Ridge, Peak, Saddle,
    Escarpment, Terrace, Mesa,
    Ravine, Gorge, Gully,
    FaultScarp, Rift, UpliftedBlock,
    Count
};
// T19 ground surfaces and T20 finishes.
enum class Substrate : uint8_t { Loam, Clay, Peat, Sand, Chalk, Gravel, Bedrock, Ash, Count };
enum class Finish : uint8_t { Bare, CrackedMud, DampEdge, WindRipples, LeafLitter, Moss, Lichen, Count };

inline const char* rockName(Rock r)
{
    static const char* n[] = {"Granite", "Sandstone", "Limestone", "Shale", "Shingle"};
    return n[size_t(r)];
}
inline const char* boundaryName(Boundary b)
{
    static const char* n[] = {"interior", "convergent", "divergent", "transform"};
    return n[size_t(b)];
}
inline const char* landformName(Landform l)
{
    static const char* n[] = {"plains", "downs", "plateau", "ridge", "peak", "saddle", "escarpment", "terrace",
                              "mesa", "ravine", "gorge", "gully", "fault scarp", "rift", "uplifted block"};
    return n[size_t(l)];
}
inline const char* substrateName(Substrate s)
{
    static const char* n[] = {"loam", "clay", "peat", "sand", "chalk", "gravel", "bedrock", "ash"};
    return n[size_t(s)];
}
inline const char* finishName(Finish f)
{
    static const char* n[] = {"bare", "cracked mud", "damp edge", "wind ripples", "leaf litter", "moss", "lichen"};
    return n[size_t(f)];
}
inline bool rockFromName(std::string_view name, Rock& out)
{
    for (int i = 0; i < int(Rock::Count); ++i)
        if (name == rockName(Rock(i)))
            return out = Rock(i), true;
    return false;
}

// ---------------------------------------------------------------------------------------------
// History

struct History
{
    Boundary boundary = Boundary::Interior;
    double boundaryKm = 1e9;  // Great-circle distance to the nearest cell of another plate.
    double convergence = 0;   // Closing speed across that boundary, as tectonics() computes it. Negative opens.
    double uplift = 0;        // 0–1: accumulated magma (convergence) and height.
    double erosion = 0;       // 0–1: drainage area and rain.
    double sediment = 0;      // m.
    double elevation = 0;     // m above sea level.
    double rain = 0;          // Mean rain, the simulation's units.
    double temperature = 10;  // °C.
    double ice = 0;
    double magma = 0;
    bool karst = false;       // planet::Cell::karst() at the nearest cell.
    double strike = 0;        // Degrees in world XY: beds and ridges run along it.
    double dip = 0;           // Degrees.
    Rock rock = Rock::Granite;
    uint64_t salt = 0;        // Keys every local choice.
    bool operator==(const History&) const = default;
};

namespace detail
{
inline constexpr double kPi = genfield::dm::kPi;
inline double clamp01(double t) { return std::clamp(t, 0.0, 1.0); }
inline double smooth(double t) { return genfield::detail::smooth(t); }
inline double smoothstep(double a, double b, double x) { return genfield::detail::smoothstep(a, b, x); }
inline double lerp(double a, double b, double t) { return a + (b - a) * t; }
inline double acosOf(double x)
{
    x = std::clamp(x, -1.0, 1.0);
    return genfield::dm::atan2(std::sqrt(std::max(0.0, 1 - x * x)), x);
}
inline uint64_t hashOf(uint64_t salt, uint32_t channel, int64_t i)
{
    return genfield::mix(genfield::mix(salt ^ genfield::mix(uint64_t(channel) + 0x5354524154ull)) ^ uint64_t(i));
}
inline double unitOf(uint64_t salt, uint32_t channel, int64_t i) { return genfield::unit(hashOf(salt, channel, i)); }
// Value noise in [0, 1] along a line.
inline double noise1(uint64_t salt, uint32_t channel, double t)
{
    const double f = std::floor(t);
    const auto i = static_cast<int64_t>(f);
    const double u = t - f, w = u * u * u * (u * (u * 6 - 15) + 10);
    return lerp(unitOf(salt, channel, i), unitOf(salt, channel, i + 1), w);
}
// Value noise in [0, 1] on a plane.
inline double noise2(uint64_t salt, uint32_t channel, double x, double y)
{
    const double fx = std::floor(x), fy = std::floor(y);
    const auto ix = static_cast<int64_t>(fx), iy = static_cast<int64_t>(fy);
    auto fade = [](double t) { return t * t * t * (t * (t * 6 - 15) + 10); };
    const double tx = fade(x - fx), ty = fade(y - fy);
    auto at = [&](int64_t a, int64_t b) { return genfield::unit(genfield::mix(hashOf(salt, channel, a) ^ uint64_t(b))); };
    return lerp(lerp(at(ix, iy), at(ix + 1, iy), tx), lerp(at(ix, iy + 1), at(ix + 1, iy + 1), tx), ty);
}
inline constexpr uint32_t kFault = genfield::layerId("strata.fault"), kFaultAt = genfield::layerId("strata.faultAt"),
                          kWarp = genfield::layerId("strata.warp"), kSaddle = genfield::layerId("strata.saddle"),
                          kDowns = genfield::layerId("strata.downs"), kRavine = genfield::layerId("strata.ravine"),
                          kRavineAt = genfield::layerId("strata.ravineAt"), kRavinePhase = genfield::layerId("strata.ravinePhase"),
                          kRavineReach = genfield::layerId("strata.ravineReach"), kRavineDepth = genfield::layerId("strata.ravineDepth"),
                          kFinish = genfield::layerId("strata.finish");
inline double hardness(Rock r)
{
    static const double h[] = {1.0, 0.6, 0.8, 0.3, 0.2};
    return h[size_t(r)];
}

// The rock family a history implies. Ties fall through in this order: shore and glacial shingle,
// karst limestone, intrusive granite, basin shale, otherwise sandstone.
inline Rock rockOf(const History& h)
{
    if ((h.elevation > 0 && h.elevation < 25) || h.ice > 1)
        return Rock::Shingle;
    if (h.karst && h.rain > 0.02)
        return Rock::Limestone;
    if (h.magma > 0.3 || (h.uplift > 0.55 && h.sediment < 15))
        return Rock::Granite;
    if (h.sediment > 40 && h.elevation < 600)
        return Rock::Shale;
    return Rock::Sandstone;
}

// A tangent direction on the sphere as a direction in world XY on this cube face.
inline double worldAngle(int face, double u, double v, planet::V t)
{
    const double e = 1e-6;
    const planet::V a = planet::cube(face, u + e, v) - planet::cube(face, u - e, v);
    const planet::V b = planet::cube(face, u, v + e) - planet::cube(face, u, v - e);
    // Least squares t ≈ p a + q b.
    const double aa = a.dot(a), ab = a.dot(b), bb = b.dot(b), at = a.dot(t), bt = b.dot(t);
    const double det = aa * bb - ab * ab;
    if (!(std::abs(det) > 0))
        return 0;
    const double p = (at * bb - bt * ab) / det, q = (bt * aa - at * ab) / det;
    return genfield::dm::atan2(q, p) * 180 / kPi;
}

inline double foldAngle(double degrees)
{
    double a = std::fmod(degrees, 180.0);
    return a < 0 ? a + 180 : a;
}
} // namespace detail

// Fills strike, dip and rock from the other fields, for authored histories and the planet reader.
inline History settle(History h)
{
    h.strike = detail::foldAngle(h.strike);
    const double prox = genfield::dm::exp(-h.boundaryKm / 900);
    const double closing = detail::clamp01(std::abs(h.convergence) / 0.6);
    switch (h.boundary)
    {
    case Boundary::Convergent: h.dip = 6 + 34 * prox * closing; break;
    case Boundary::Divergent: h.dip = 4 + 14 * prox; break;
    case Boundary::Transform: h.dip = 5 + 22 * prox; break;
    default: h.dip = 3; break;
    }
    return h;
}

// What the simulation says about the site under planet-field position (x, y) on `face`. `x` and
// `y` are PlanetGround's world coordinates before any arena framing.
inline History fromPlanet(const planetground::Snapshot& snap, int face, double x, double y, const planetground::Scale& scale = {})
{
    History h;
    if (!snap.world || snap.world->size() == 0)
        return h;
    const planet::World& w = *snap.world;
    const planet::Grid& g = w.grid;
    const double S = planetground::cmPerFaceUnit(scale);
    const double u = x / S, v = y / S;
    const planet::V p = planet::cube(face, u, v);
    auto field = [&](double planet::Cell::*m) { return g.field(p, [&](int i) { return w.cells[size_t(i)].*m; }); };
    h.elevation = field(&planet::Cell::h);
    h.sediment = std::max(0.0, field(&planet::Cell::sediment));
    h.rain = std::max(0.0, field(&planet::Cell::meanRain));
    h.temperature = field(&planet::Cell::temp);
    h.ice = std::max(0.0, field(&planet::Cell::ice));
    h.magma = std::max(0.0, field(&planet::Cell::magma));
    const double area = g.field(p, [&](int i) { return double(w.cells[size_t(i)].area); });
    const int home = g.nearest(p);
    const planet::Cell& c = w.cells[size_t(home)];
    h.karst = c.karst();
    h.uplift = detail::clamp01(0.55 * h.magma / 0.4 + 0.45 * h.elevation / 2500);
    h.erosion = detail::clamp01(0.6 * genfield::dm::log(std::max(1.0, area)) / genfield::dm::log(400.0) + 0.4 * h.rain / 0.12);
    h.salt = genfield::mix(uint64_t(snap.seed) ^ genfield::mix(uint64_t(home) + 0x7374726174ull) ^ (uint64_t(face) << 40));
    // The plates as tectonics() last moved them.
    const int last = std::min(w.step, w.geology) - 1;
    int other = -1;
    double best = -2;
    for (int i = 0; i < w.size(); ++i)
        if (w.cells[size_t(i)].plate != c.plate && p.dot(g.points[size_t(i)]) > best)
            best = p.dot(g.points[size_t(i)]), other = i;
    if (last >= 0 && other >= 0)
    {
        const int a = c.plate, b = w.cells[size_t(other)].plate;
        auto axis = [&](int k) { return planet::direction(w.seed, k + 100); };
        auto centre = [&](int k) {
            const planet::V d = planet::direction(w.seed, k);
            return (d + axis(k).cross(d) * (last * .018)).unit();
        };
        const planet::V rel = axis(a).cross(p) - axis(b).cross(p);
        h.convergence = rel.dot((centre(b) - centre(a)).unit());
        h.boundaryKm = detail::acosOf(best) * scale.radiusMetres / 1000;
        const double speed = rel.length();
        h.boundary = std::abs(h.convergence) < 0.35 * speed ? Boundary::Transform
                     : h.convergence > 0                    ? Boundary::Convergent
                                                            : Boundary::Divergent;
        if (h.boundaryKm > 2500)
            h.boundary = Boundary::Interior;
        // Strike runs along the boundary: perpendicular, in the tangent plane, to the way towards it.
        const planet::V q = g.points[size_t(other)];
        const planet::V towards = (q - p * p.dot(q)).unit();
        h.strike = detail::worldAngle(face, u, v, p.cross(towards));
    }
    h.rock = detail::rockOf(h);
    return settle(h);
}

// An authored history for the test field and tests: the same numbers a planet would give.
inline History authored(Rock rock, Boundary boundary, double boundaryKm, double strike, uint64_t salt)
{
    History h;
    h.rock = rock;
    h.boundary = boundary;
    h.boundaryKm = boundaryKm;
    h.convergence = boundary == Boundary::Convergent ? 0.5 : boundary == Boundary::Divergent ? -0.5 : 0.05;
    h.uplift = boundary == Boundary::Convergent ? 0.7 : 0.35;
    h.erosion = 0.6;
    h.sediment = rock == Rock::Shale ? 80 : rock == Rock::Granite ? 5 : 30;
    h.elevation = 450;
    h.rain = 0.06;
    h.temperature = 11;
    h.karst = rock == Rock::Limestone;
    h.strike = strike;
    h.salt = salt;
    return settle(h);
}

// ---------------------------------------------------------------------------------------------
// Design

struct Design
{
    double strike = 0, dip = 0;    // Degrees.
    // Ridges run along strike, repeating along dip. Crests sag into saddles along strike.
    double ridgeSpacing = 6000, ridgeHeight = 0;
    double saddleSpacing = 8000, saddleDepth = 0.5; // Share of the crest lost at a saddle.
    double capHeight = 0;          // Ridge height above which tops flatten into mesas (0: none).
    double roughness = 20;         // Broad swells (downs), cm.
    // Beds. Benches follow dipping beds; risers take `riser` of each bed.
    double bedThickness = 0, benchiness = 0, riser = 0.25;
    // Ravines run along dip, spaced along strike.
    double ravineSpacing = 5000, ravineDepth = 0, ravineWidth = 800, ravineFloor = 150, ravineChance = 0.6;
    // Fault blocks: pairs of scarps parallel to strike, `faultBlock` of `faultSpacing` apart.
    // Positive throw lifts the block (horst, uplifted block); negative drops it (graben, rift).
    double faultSpacing = 9000, faultChance = 0, faultThrow = 0, faultWidth = 80, faultBlock = 0.45, faultShift = 0;
    // An authored block between these along-dip positions instead of the lattice (the test field).
    bool fixedFault = false;
    double faultFrom = 0, faultTo = 0;
    uint64_t salt = 0;
    bool operator==(const Design&) const = default;
};

inline Design design(const History& h)
{
    Design d;
    const double prox = genfield::dm::exp(-h.boundaryKm / 900);
    const double hard = detail::hardness(h.rock);
    const double closing = detail::clamp01(std::abs(h.convergence) / 0.6);
    d.strike = h.strike, d.dip = h.dip, d.salt = h.salt;
    d.ridgeHeight = 60 + 440 * h.uplift * (0.45 + 0.55 * prox);
    d.ridgeSpacing = 4200 + 3600 * (1 - h.uplift);
    d.saddleSpacing = 1.4 * d.ridgeSpacing;
    d.saddleDepth = 0.35 + 0.35 * h.erosion;
    d.roughness = 12 + 40 * h.uplift;
    switch (h.rock)
    {
    case Rock::Sandstone: d.bedThickness = 110, d.benchiness = 0.85, d.riser = 0.2, d.ravineWidth = 560, d.ravineFloor = 140; break;
    case Rock::Limestone: d.bedThickness = 80, d.benchiness = 0.6, d.riser = 0.3, d.ravineWidth = 700, d.ravineFloor = 160; break;
    case Rock::Shale: d.bedThickness = 35, d.benchiness = 0.35, d.riser = 0.5, d.ravineWidth = 1100, d.ravineFloor = 200; break;
    case Rock::Granite: d.ravineWidth = 800, d.ravineFloor = 150; break;
    default: d.ravineWidth = 1200, d.ravineFloor = 260; break;
    }
    // Flat-lying caprock high up weathers into mesas and plateaus.
    if ((h.rock == Rock::Sandstone || h.rock == Rock::Limestone) && h.dip < 10 && h.elevation > 600)
        d.capHeight = 0.6 * d.ridgeHeight;
    d.ravineDepth = (60 + 360 * h.erosion) * (0.45 + 0.55 * hard);
    d.ravineSpacing = 3600 + 3000 * (1 - h.erosion);
    d.ravineChance = 0.35 + 0.5 * h.erosion;
    double chance = 0.05, sign = 0;
    switch (h.boundary)
    {
    case Boundary::Convergent: chance = 0.9 * prox, sign = 1; break;
    case Boundary::Divergent: chance = 0.9 * prox, sign = -1; break;
    case Boundary::Transform: chance = 0.7 * prox, sign = genfield::unit(genfield::mix(h.salt ^ 0x7466ull)) < 0.5 ? 1 : -1; break;
    default: break;
    }
    d.faultChance = std::max(0.05, chance);
    const double size = 60 + 240 * prox * (h.boundary == Boundary::Transform ? 0.5 : closing);
    d.faultThrow = (sign == 0 ? 1 : sign) * size;
    d.faultShift = h.boundary == Boundary::Transform ? 400 * prox : 0;
    d.faultWidth = 50 + 70 * (1 - hard);
    return d;
}

// ---------------------------------------------------------------------------------------------
// Relief

// Every component at one point, so classification reads the same numbers the height adds up.
struct Parts
{
    double s = 0, d = 0;            // Along strike and along dip, cm.
    double ridge = 0;               // Ridge relief, after any cap.
    double crest = 0;               // Ridge profile 0 (trough) to 1 (crest line).
    double crestScale = 1;          // Along-strike crest height share: 1 at a peak, 1 - saddleDepth at a saddle.
    bool capped = false;
    double downs = 0;
    double fault = 0;               // Fault-block displacement, cm.
    double scarp = 1e9;             // Along-dip distance to the nearest scarp line.
    double scarpThrow = 0;          // Throw of the nearest block.
    int block = 0;                  // +1 inside an uplifted block, -1 inside a rift, 0 outside.
    double bench = 0;               // Height the benches add (or remove).
    double bedPhase = 0;            // 0–1 within the bed; risers sit near 1.
    int64_t bed = 0;                // Bed index of the surface.
    double cut = 0;                 // Ravine incision, cm (subtracted).
    double cutDepth = 0, cutHalfWidth = 0, cutFloorHalf = 0, cutDistance = 1e9;
    double total = 0;               // ridge + downs + fault + bench - cut.
};

inline Parts parts(const Design& D, double x, double y)
{
    using namespace detail;
    Parts P;
    const double a = D.strike * kPi / 180, cs = genfield::dm::cos(a), sn = genfield::dm::sin(a);
    P.s = x * cs + y * sn;
    P.d = -x * sn + y * cs;
    // Fault blocks. A block lies within one lattice cell along dip, so neighbouring cells never
    // disagree about it.
    double shiftUp = 0;
    auto block = [&](double d0, double d1, double throwCm) {
        const double w = std::max(1.0, D.faultWidth);
        const double up = smoothstep(d0 - w / 2, d0 + w / 2, P.d) * (1 - smoothstep(d1 - w / 2, d1 + w / 2, P.d));
        P.fault += throwCm * up;
        shiftUp = std::max(shiftUp, up);
        const double edge = std::min(std::abs(P.d - d0), std::abs(P.d - d1));
        if (edge < P.scarp)
            P.scarp = edge, P.scarpThrow = throwCm;
        if (P.d > d0 && P.d < d1)
            P.block = throwCm >= 0 ? 1 : -1;
    };
    if (D.fixedFault)
        block(D.faultFrom, D.faultTo, D.faultThrow);
    else if (D.faultChance > 0 && D.faultThrow != 0 && D.faultSpacing > 0)
    {
        const auto k0 = static_cast<int64_t>(std::floor(P.d / D.faultSpacing));
        for (int64_t k = k0 - 1; k <= k0 + 1; ++k)
            if (unitOf(D.salt, kFault, k) < D.faultChance)
            {
                const double d0 = (double(k) + 0.08 + 0.3 * unitOf(D.salt, kFaultAt, k)) * D.faultSpacing;
                block(d0, d0 + std::clamp(D.faultBlock, 0.1, 0.55) * D.faultSpacing, D.faultThrow);
            }
    }
    // Transform faults shift what lies inside a block along strike.
    const double s = P.s + D.faultShift * shiftUp;
    // Ridges.
    if (D.ridgeHeight > 0 && D.ridgeSpacing > 0)
    {
        const double t = P.d / D.ridgeSpacing + 0.12 * (noise1(D.salt, kWarp, s / 3000) - 0.5);
        const double kr = std::floor(t), f = t - kr;
        P.crest = smooth(1 - std::abs(2 * f - 1));
        const double phase = unitOf(D.salt, kSaddle, static_cast<int64_t>(kr));
        P.crestScale = 1 - D.saddleDepth * 0.5 * (1 + genfield::dm::cos(2 * kPi * (s / D.saddleSpacing + phase)));
        P.ridge = D.ridgeHeight * P.crestScale * P.crest;
        if (D.capHeight > 0 && P.ridge > D.capHeight)
            P.ridge = D.capHeight + 0.08 * (P.ridge - D.capHeight), P.capped = true;
    }
    P.downs = D.roughness * 2 * (noise2(D.salt, kDowns, s / 2600, P.d / 2600) - 0.5);
    double z = P.ridge + P.downs + P.fault;
    // Benches along dipping beds.
    const double tanDip = genfield::dm::tan(std::clamp(D.dip, 0.0, 60.0) * kPi / 180);
    if (D.bedThickness > 0)
    {
        const double q = (z - P.d * tanDip) / D.bedThickness;
        const double kb = std::floor(q), fr = q - kb;
        const double stepped = (kb + smoothstep(1 - std::clamp(D.riser, 0.05, 1.0), 1, fr)) * D.bedThickness + P.d * tanDip;
        P.bench = D.benchiness * (stepped - z);
        z += P.bench;
    }
    // Ravines.
    if (D.ravineDepth > 0 && D.ravineSpacing > 0)
    {
        const double half = std::min(D.ravineWidth / 2, 0.2 * D.ravineSpacing);
        const double floorHalf = std::min(D.ravineFloor, 0.8 * half);
        const auto j0 = static_cast<int64_t>(std::floor(s / D.ravineSpacing));
        for (int64_t j = j0 - 1; j <= j0 + 1; ++j)
        {
            if (unitOf(D.salt, kRavine, j) >= D.ravineChance)
                continue;
            const double centre = (double(j) + 0.5 + 0.3 * (unitOf(D.salt, kRavineAt, j) - 0.5)) * D.ravineSpacing +
                                  0.12 * D.ravineSpacing * genfield::dm::sin(2 * kPi * (P.d / 5200 + unitOf(D.salt, kRavinePhase, j)));
            const double reach = smoothstep(0.3, 0.55, noise1(D.salt ^ uint64_t(j), kRavineReach, P.d / 4200));
            const double depth = D.ravineDepth * reach * (0.75 + 0.25 * unitOf(D.salt, kRavineDepth, j));
            const double dist = std::abs(s - centre);
            const double cut = depth * (1 - smoothstep(floorHalf, half, dist));
            if (cut > P.cut || (P.cut == 0 && dist < P.cutDistance))
                P.cut = cut, P.cutDepth = depth, P.cutHalfWidth = half, P.cutFloorHalf = floorHalf, P.cutDistance = dist;
        }
        z -= P.cut;
    }
    P.total = z;
    // Massive rock has no beds; joints every 1.6 m along dip give its blocks.
    const double q = D.bedThickness > 0 ? (z - P.d * tanDip) / D.bedThickness : P.d / 160;
    P.bed = static_cast<int64_t>(std::floor(q));
    P.bedPhase = q - std::floor(q);
    return P;
}

// The bed a point lies in, as a continuous coordinate: whole numbers are bed boundaries. Massive
// rock without beds uses its joints, every 1.6 m along dip.
inline double bedCoordinate(const Design& D, const Parts& P)
{
    if (D.bedThickness <= 0)
        return P.d / 160;
    return (P.total - P.d * genfield::dm::tan(std::clamp(D.dip, 0.0, 60.0) * detail::kPi / 180)) / D.bedThickness;
}

// ---------------------------------------------------------------------------------------------
// The ground

// How a strata ground sits on the field it wraps.
struct Framing
{
    double dx = 0, dy = 0;     // Planet-field position = field position + (dx, dy).
    bool arena = false;        // Fade relief to the wrapped ground at the fixture rim, lowest point at 0.
    genfield::Layout layout;   // The fixture, for the fade.
    double datum = 0;          // Subtracted from every relief: the lowest relief on the fixture in arena framing.
    double runout = 400;       // cm over which arena relief fades in from the rim: gentle enough to ride up a 1 m block.
};

// 1 well inside the fixture, 0 at and beyond its rim, over `runout`.
inline double fade(const Framing& f, double x, double y)
{
    const genfield::Layout& l = f.layout;
    const double u = x - l.originX, v = y - l.originY;
    const double d = std::min({u, l.patchSize * l.patchesX - u, v, l.patchSize * l.patchesY - v});
    return f.runout > 0 ? detail::smoothstep(0, f.runout, d) : (d > 0 ? 1 : 0);
}

// What strata says about one point: the read-only query other slices use (Watercourse, #35).
struct Point
{
    Landform landform = Landform::Plains;
    Rock rock = Rock::Granite;
    double strike = 0, dip = 0;   // Degrees.
    double exposure = 0;          // 0 covered, 1 bare rock.
    double slope = 0;             // Degrees, of the smooth ground.
    double relief = 0;            // cm strata adds to the wrapped ground here.
    int64_t bed = 0;
    Substrate substrate = Substrate::Loam;
    Finish finish = Finish::Bare;
    std::array<double, size_t(Substrate::Count)> weights{}; // Sum to 1.
    bool operator==(const Point&) const = default;
};

namespace detail
{
// Display-space colours. Paint encoding happens in genfield::detail::paint.
inline void rgbOf(uint32_t c, double out[3])
{
    out[0] = double((c >> 16) & 255), out[1] = double((c >> 8) & 255), out[2] = double(c & 255);
}
inline constexpr uint32_t kSubstrateColour[] = {0x7A6040, 0xA0664A, 0x3E3326, 0xD9C08A, 0xE6E1D0, 0x9A948A, 0, 0x55524F};
// Three bed tones per rock family, repeating up the section.
inline constexpr uint32_t kBands[][3] = {
    {0xB9A9A0, 0xA89890, 0xC8B8AE}, // Granite: speckled pink-grey, weak joints.
    {0xC4673F, 0xD99A62, 0xA9523A}, // Sandstone: red ledges and cream beds.
    {0xD8D2BF, 0xBDB59F, 0xE3DECF}, // Limestone: pale grey and cream.
    {0x5F6168, 0x7A7C83, 0x4C4E55}, // Shale: dark plates.
    {0x8E8A84, 0xA39F98, 0x7A766F}, // Shingle: rounded grey.
};
inline uint32_t band(Rock r, int64_t bed)
{
    const int64_t k = ((bed % 3) + 3) % 3;
    return kBands[size_t(r)][size_t(k)];
}
} // namespace detail

class Ground final : public genfield::Ground
{
public:
    // `inner` is the field strata wraps: its own ground (PlanetGround's arena framing, say) or, with
    // none, its preset (the test field).
    Ground(genfield::Field inner, History history, Design design, Framing framing)
        : Inner(std::move(inner)), H(history), D(design), F(framing)
    {
    }

    double height(double x, double y) const override { return base(x, y) + relief(x, y); }

    void weights(double x, double y, genfield::Sample& out) const override
    {
        baseWeights(x, y, out);
        const Parts P = parts(D, x + F.dx, y + F.dy);
        const double exposure = exposureAt(P, slopeAt(x, y));
        out.soil = detail::clamp01(out.soil * (1 - 0.85 * exposure));
        // Ravine floors collect water.
        if (P.cutDepth > 30 && P.cutDistance < P.cutFloorHalf)
            out.wetness = detail::clamp01(out.wetness + 0.25 * detail::clamp01(P.cutDepth / 200));
    }

    bool paintsFaces() const override { return true; }
    void paint(double x, double y, const genfield::Sample& s, double faceNz, genfield::Rgb& colour) const override
    {
        // Track and keep-out keep the field's colours: they are gameplay markings.
        if (s.path >= 0.3 || s.exclusion >= 0.3)
            return;
        const Point p = pointFrom(x, y, s, detail::acosOf(faceNz) * 180 / detail::kPi);
        colour = colourOf(p, s, colour, x, y);
    }

    // The strata query at a field position.
    Point at(double x, double y) const
    {
        genfield::Sample s;
        weights(x, y, s);
        return pointFrom(x, y, s, slopeAt(x, y));
    }

    Parts partsAt(double x, double y) const { return parts(D, x + F.dx, y + F.dy); }
    double relief(double x, double y) const
    {
        const double r = parts(D, x + F.dx, y + F.dy).total - F.datum;
        return F.arena ? fade(F, x, y) * r : r;
    }
    // The height without the arena fade, for distant silhouettes beyond the fixture.
    double unframed(double x, double y) const { return base(x, y) + parts(D, x + F.dx, y + F.dy).total - F.datum; }

    const History& history() const { return H; }
    const Design& design() const { return D; }
    const Framing& framing() const { return F; }
    const genfield::Field& inner() const { return Inner; }

private:
    double base(double x, double y) const { return genfield::detail::height(Inner, x, y); }

    void baseWeights(double x, double y, genfield::Sample& out) const
    {
        if (Inner.ground)
            return Inner.ground->weights(x, y, out);
        const genfield::Sample t = genfield::sample(Inner, x, y);
        out.soil = t.soil, out.wetness = t.wetness, out.path = t.path, out.exclusion = t.exclusion;
    }

    double slopeAt(double x, double y) const
    {
        constexpr double e = 25;
        const double gx = (height(x + e, y) - height(x - e, y)) / (2 * e), gy = (height(x, y + e) - height(x, y - e)) / (2 * e);
        return genfield::dm::atan2(std::sqrt(gx * gx + gy * gy), 1.0) * 180 / detail::kPi;
    }

    double exposureAt(const Parts& P, double slope) const
    {
        double e = detail::smoothstep(24, 46, slope);
        if (D.bedThickness > 0 && D.benchiness > 0.3)
            e = std::max(e, detail::smoothstep(1 - D.riser, 1 - 0.3 * D.riser, P.bedPhase) * detail::smoothstep(10, 22, slope));
        if (P.cutDepth > 60 && P.cutDistance > P.cutFloorHalf && P.cutDistance < P.cutHalfWidth)
            e = std::max(e, detail::smoothstep(18, 32, slope));
        if (P.scarp < D.faultWidth && std::abs(P.scarpThrow) > 40)
            e = std::max(e, detail::smoothstep(16, 30, slope));
        return detail::clamp01(e);
    }

    Landform classify(const Parts& P, double slope) const
    {
        // Fault scarps first: the step itself.
        if (std::abs(P.scarpThrow) > 40 && P.scarp < 0.75 * std::max(D.faultWidth, 40.0))
            return Landform::FaultScarp;
        if (P.cutDepth > 40 && P.cutDistance < P.cutHalfWidth && P.cut > 20)
        {
            if (P.cutDepth < 100)
                return Landform::Gully;
            // A gorge (slot canyons included) has walls deeper than they are wide.
            return P.cutDepth > 1.1 * std::max(1.0, P.cutHalfWidth - P.cutFloorHalf) ? Landform::Gorge : Landform::Ravine;
        }
        if (P.capped)
            return slope > 30 ? Landform::Escarpment : Landform::Mesa;
        if (D.bedThickness > 0 && D.benchiness > 0.3 && P.bedPhase > 1 - D.riser && slope > 14)
            return D.bedThickness * D.benchiness >= 60 && slope > 26 ? Landform::Escarpment : Landform::Terrace;
        if (P.block != 0 && std::abs(P.scarpThrow) > 40)
            return P.block > 0 ? Landform::UpliftedBlock : Landform::Rift;
        if (P.crest > 0.82 && D.ridgeHeight * P.crestScale > 120)
        {
            if (P.crestScale < 1 - 0.6 * D.saddleDepth)
                return Landform::Saddle;
            return P.crestScale > 0.94 ? Landform::Peak : Landform::Ridge;
        }
        if (H.elevation > 900 && D.ridgeHeight < 200)
            return Landform::Plateau;
        return P.crest > 0.45 && D.ridgeHeight * P.crestScale > 120 ? Landform::Downs
               : D.roughness > 30 && P.crest > 0.25                 ? Landform::Downs
                                                                    : Landform::Plains;
    }

    Point pointFrom(double x, double y, const genfield::Sample& s, double slope) const
    {
        const Parts P = parts(D, x + F.dx, y + F.dy);
        Point p;
        p.rock = H.rock;
        p.strike = D.strike, p.dip = D.dip;
        p.slope = slope;
        p.relief = relief(x, y);
        p.bed = P.bed;
        p.exposure = exposureAt(P, slope);
        p.landform = classify(P, slope);
        auto& w = p.weights;
        const double wet = s.wetness, soil = s.soil, cover = 1 - p.exposure;
        const double floorWet = P.cutDepth > 30 && P.cutDistance < P.cutFloorHalf ? 1 : 0;
        const double volcanic = H.boundary == Boundary::Convergent ? detail::clamp01((H.magma - 0.25) / 0.3) : 0;
        w[size_t(Substrate::Bedrock)] = p.exposure;
        w[size_t(Substrate::Loam)] = cover * (0.25 + 0.85 * soil) * (1 - 0.6 * volcanic);
        w[size_t(Substrate::Clay)] = cover * ((H.rock == Rock::Shale ? 0.6 : 0.05) + 0.25 * wet);
        w[size_t(Substrate::Peat)] = cover * 1.4 * detail::smoothstep(0.78, 0.97, wet) * (H.temperature < 12 ? 1 : 0.35) * (1 - detail::smoothstep(4, 10, slope));
        // Sandstone weathers to sand and granite to coarse grus.
        w[size_t(Substrate::Sand)] = cover * (H.rock == Rock::Sandstone ? 0.65 : H.rock == Rock::Granite ? 0.3 : 0.03) * (1 - wet);
        w[size_t(Substrate::Chalk)] = cover * (H.rock == Rock::Limestone ? 0.65 : 0);
        w[size_t(Substrate::Gravel)] = cover * ((H.rock == Rock::Shingle ? 0.85 : H.rock == Rock::Granite ? 0.2 : 0) + 0.55 * floorWet +
                                                0.3 * detail::smoothstep(20, 34, slope));
        // Ash lies in drifts downwind of old vents, not everywhere.
        const double drift = detail::smoothstep(0.55, 0.8, detail::noise2(D.salt, detail::kFinish, (x + F.dx) / 1800, (y + F.dy) / 1800));
        w[size_t(Substrate::Ash)] = cover * 0.9 * volcanic * drift;
        double sum = 0;
        for (double v : w)
            sum += v;
        size_t top = 0;
        for (size_t k = 0; k < w.size(); ++k)
        {
            w[k] = sum > 0 ? w[k] / sum : (k == 0 ? 1 : 0);
            if (w[k] > w[top])
                top = k;
        }
        p.substrate = Substrate(top);
        if (p.exposure > 0.5)
            p.finish = wet > 0.55 ? Finish::Moss : Finish::Lichen;
        else if (p.substrate == Substrate::Clay && wet < 0.35 && H.temperature > 14)
            p.finish = Finish::CrackedMud;
        else if (p.substrate == Substrate::Sand && wet < 0.4 && slope < 8)
            p.finish = Finish::WindRipples;
        else if (floorWet > 0 || (wet > 0.9 && slope < 6))
            p.finish = Finish::DampEdge;
        else if (soil > 0.6 && wet > 0.4)
            p.finish = Finish::LeafLitter;
        return p;
    }

    genfield::Rgb colourOf(const Point& p, const genfield::Sample& s, genfield::Rgb field, double x, double y) const
    {
        using detail::lerp;
        // Back from Paint encoding to display space.
        auto dec = [](uint8_t b) { return 255 * genfield::dm::pow(double(b) / 255, 1 / 1.42); };
        double meadow[3] = {dec(field.r), dec(field.g), dec(field.b)};
        double ground[3] = {0, 0, 0};
        for (size_t k = 0; k < size_t(Substrate::Count); ++k)
        {
            double c[3];
            detail::rgbOf(k == size_t(Substrate::Bedrock) ? detail::band(p.rock, p.bed) : detail::kSubstrateColour[k], c);
            for (int i = 0; i < 3; ++i)
                ground[i] += p.weights[k] * c[i];
        }
        // Where rock shows, each face takes its bed's tone outright, so strata read as crisp bands.
        double rock[3];
        detail::rgbOf(detail::band(p.rock, p.bed), rock);
        double finish[3] = {0, 0, 0};
        double finishAmount = 0;
        const double jitter = genfield::unit(genfield::mix(detail::hashOf(D.salt, detail::kFinish, int64_t(std::floor(x / 50))) ^
                                                           uint64_t(int64_t(std::floor(y / 50)))));
        switch (p.finish)
        {
        case Finish::Moss: detail::rgbOf(0x5C7A3A, finish), finishAmount = 0.35; break;
        case Finish::Lichen: detail::rgbOf(0xB8B07A, finish), finishAmount = 0.18 * jitter; break;
        case Finish::LeafLitter: detail::rgbOf(0x8A5A2E, finish), finishAmount = 0.3; break;
        case Finish::CrackedMud: detail::rgbOf(0x6E4632, finish), finishAmount = jitter < 0.3 ? 0.45 : 0; break;
        case Finish::WindRipples: detail::rgbOf(0xEAD6A6, finish), finishAmount = jitter < 0.5 ? 0.35 : 0; break;
        case Finish::DampEdge: finish[0] = finish[1] = finish[2] = 0, finishAmount = 0.22; break;
        default: break;
        }
        // Vegetation covers bare ground in proportion to soil; rock never grows grass.
        const double bare = detail::clamp01(0.2 + 0.8 * p.exposure + 0.45 * (1 - s.soil) * (1 - p.weights[size_t(Substrate::Loam)]));
        double out[3];
        for (int i = 0; i < 3; ++i)
        {
            double v = lerp(meadow[i], ground[i], bare);
            v = lerp(v, rock[i], detail::smoothstep(0.45, 0.75, p.exposure));
            v = lerp(v, finish[i], finishAmount);
            out[i] = v;
        }
        return genfield::detail::paint(out[0], out[1], out[2]);
    }

    genfield::Field Inner;
    History H;
    Design D;
    Framing F;
};

// The lowest relief over a fixture's lattice: the datum an arena framing subtracts.
inline double lowestRelief(const Design& D, const genfield::Layout& l, double dx, double dy)
{
    double low = 1e300;
    const double w = l.patchSize * l.patchesX, d = l.patchSize * l.patchesY;
    for (double y = 0; y <= d; y += l.cell)
        for (double x = 0; x <= w; x += l.cell)
            low = std::min(low, parts(D, l.originX + x + dx, l.originY + y + dy).total);
    return low;
}

// A field whose ground is `inner`'s with strata on top. (dx, dy) maps field positions to the
// planet field (0 on the test field). In arena framing relief fades to the inner ground at the
// rim and its lowest point on the fixture adds nothing, so it never dips under the arena floor.
inline genfield::Field wrap(const genfield::Field& inner, const History& h, const Design& d, double dx, double dy, bool arena)
{
    Framing fr;
    fr.dx = dx, fr.dy = dy, fr.arena = arena, fr.layout = inner.layout;
    if (arena)
        fr.datum = lowestRelief(d, inner.layout, dx, dy);
    genfield::Field out = inner;
    out.ground = std::make_shared<Ground>(inner, h, d, fr);
    return out;
}


// The fault scene the two-rider probe uses on the test field (-StrataFault): one straight scarp
// across the fixture at field U = 1525, with the high side towards the arena starts (-X), and no
// other relief, so the throw is the only step. A convergent granite history, so the block lifts.
// The scarp sits midway between lattice lines, so the whole throw rises within one 50 cm cell
// (about 60 degrees for 90 cm): on a lattice line it would split into two walkable 45 cm faces.
inline constexpr double kSceneScarpU = 1525;
inline History faultSceneHistory(uint64_t salt) { return authored(Rock::Granite, Boundary::Convergent, 120, 90, salt); }
inline Design faultScene(const History& h, const genfield::Layout& l, double throwCm)
{
    Design d = design(h);
    d.ridgeHeight = 0, d.ravineDepth = 0, d.roughness = 0, d.bedThickness = 0, d.benchiness = 0, d.capHeight = 0;
    d.strike = 90, d.dip = h.dip; // Along dip is -X: d = -x.
    d.fixedFault = true;
    d.faultFrom = -(l.originX + kSceneScarpU), d.faultTo = 1e12; // x below the scarp is the block.
    d.faultThrow = throwCm;
    d.faultShift = 0;
    return d;
}

// ---------------------------------------------------------------------------------------------
// Distant silhouettes

struct Ring
{
    // Coarse lattice heights of a square ring around a centre: row-major, `columns` per row, with
    // NaN inside the hole. Corners sit on the field's own lattice (multiples of `cell` from the
    // layout origin), so wherever a ring corner and a near-ground corner meet they are the same
    // point and the same height.
    double x0 = 0, y0 = 0, cell = 400;
    int64_t columns = 0, rows = 0;
    std::vector<double> heights;
    double at(int64_t i, int64_t j) const { return heights[size_t(j * columns + i)]; }
};

// `height` is the function to sample: genfield::detail::height for the near ground's own function,
// or Ground::unframed beyond an arena fixture. `inner` is the half side of the hole, `outer` of the
// ring, both in cm. `cell` must be a whole number of field cells.
template <class HeightFn>
inline Ring ring(const genfield::Layout& l, double cx, double cy, double inner, double outer, double cell, HeightFn&& height)
{
    Ring r;
    r.cell = cell;
    const auto i0 = static_cast<int64_t>(std::floor((cx - outer - l.originX) / cell));
    const auto j0 = static_cast<int64_t>(std::floor((cy - outer - l.originY) / cell));
    const auto i1 = static_cast<int64_t>(std::ceil((cx + outer - l.originX) / cell));
    const auto j1 = static_cast<int64_t>(std::ceil((cy + outer - l.originY) / cell));
    r.x0 = l.originX + double(i0) * cell, r.y0 = l.originY + double(j0) * cell;
    r.columns = i1 - i0 + 1, r.rows = j1 - j0 + 1;
    r.heights.assign(size_t(r.columns * r.rows), std::nan(""));
    for (int64_t j = 0; j < r.rows; ++j)
        for (int64_t i = 0; i < r.columns; ++i)
        {
            const double x = l.originX + double(i0 + i) * cell, y = l.originY + double(j0 + j) * cell;
            if (std::max(std::abs(x - cx), std::abs(y - cy)) < inner - cell)
                continue;
            r.heights[size_t(j * r.columns + i)] = height(x, y);
        }
    return r;
}

// The highest elevation angle (degrees) seen from an eye, per azimuth, over a ring's triangles
// sampled along each ray every `step` cm from `from` to `to`. Bilinear between ring corners.
inline std::vector<double> horizon(const Ring& r, double ex, double ey, double ez, int azimuths, double from, double to, double step)
{
    std::vector<double> out(size_t(azimuths), -90);
    for (int k = 0; k < azimuths; ++k)
    {
        const double a = 2 * detail::kPi * k / azimuths, c = genfield::dm::cos(a), s = genfield::dm::sin(a);
        for (double t = from; t <= to; t += step)
        {
            const double x = ex + c * t, y = ey + s * t;
            const double gx = (x - r.x0) / r.cell, gy = (y - r.y0) / r.cell;
            const auto i = static_cast<int64_t>(std::floor(gx)), j = static_cast<int64_t>(std::floor(gy));
            if (i < 0 || j < 0 || i + 1 >= r.columns || j + 1 >= r.rows)
                continue;
            const double h00 = r.at(i, j), h10 = r.at(i + 1, j), h01 = r.at(i, j + 1), h11 = r.at(i + 1, j + 1);
            if (std::isnan(h00) || std::isnan(h10) || std::isnan(h01) || std::isnan(h11))
                continue;
            const double tx = gx - double(i), ty = gy - double(j);
            const double z = detail::lerp(detail::lerp(h00, h10, tx), detail::lerp(h01, h11, tx), ty);
            out[size_t(k)] = std::max(out[size_t(k)], genfield::dm::atan2(z - ez, t) * 180 / detail::kPi);
        }
    }
    return out;
}

// A digest of what a peer derived: history, design and the built heights. Peers compare it.
inline uint64_t digest(const History& h, const Design& d, const genfield::Surface& s)
{
    auto bits = [](double v) {
        uint64_t b;
        std::memcpy(&b, &v, sizeof b);
        return b;
    };
    uint64_t z = genfield::mix(kVersion ^ (uint64_t(h.rock) << 8) ^ (uint64_t(h.boundary) << 16));
    for (double v : {h.boundaryKm, h.convergence, h.uplift, h.erosion, h.strike, h.dip, d.ridgeHeight, d.ridgeSpacing, d.bedThickness,
                     d.ravineDepth, d.faultThrow, d.faultChance, d.faultFrom, d.faultTo})
        z = genfield::mix(z ^ bits(v));
    z = genfield::mix(z ^ d.salt ^ (d.fixedFault ? 1 : 0));
    return genfield::mix(z ^ genfield::checksum(s));
}

} // namespace strata

GENFIELD_EXACT_END
