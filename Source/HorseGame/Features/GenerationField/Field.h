#pragma once
// GenerationField: the small, engine-independent ground that every world-generation module samples.
// Plain C++20 with no Unreal types. Tools/GenerationField/tests.cpp runs it offline, and the Unreal
// adapter (GenerationField.cpp) builds the same surface on the server and on every client.
//
// Units   Centimetres, the same as Unreal units.
// Axes    Unreal world axes: +X forward, +Y right, +Z up. Every height is a world Z.
// Origin  Layout::originX/originY is the world position of the minimum corner of patch (0, 0).
//         Patch (i, j) covers [originX + i*patchSize, originX + (i+1)*patchSize) on X and the
//         same on Y. Indices may be negative. Each patch owns its half-open square exactly once.
// Lattice Mesh corners sit at originX + i*cell, originY + j*cell for integer i, j. A shared edge
//         is computed from the same integers on both sides, so neighbouring patches match bit for
//         bit whichever is built first.
// Bounds  sample() answers at any world position, including beyond a tile edge. The layout's
//         patchesX × patchesY rectangle is the built fixture. Its relief fades to flat ground at
//         baseZ over `runout` inside the outer edge, so the fixture meets the arena floor.
//
// Everything here is a pure function of (Field, position). Nothing mutates a world.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "DetMath.h"

// Every placement threshold below must round the same on every peer: no FMA contraction here.
GENFIELD_EXACT_BEGIN

namespace genfield
{

// Changing any formula below changes every generated pattern. Bump the version with it, so saved
// seeds and tests say which generation they belong to.
inline constexpr uint32_t kVersion = 1;

enum class Preset : uint8_t
{
    Flat, // Level ground at baseZ. Path and keep-out weights stay, for placement tests.
    Hill, // Gentle relief, a low rideable hill in the second patch and a flattened path.
};

struct Layout
{
    // World placement. The default puts the fixture 10 m ahead of the arena's starts, clear of
    // the fixed rail at the origin, with the path along world Y = 600.
    double originX = 1000, originY = 100;
    double patchSize = 1000; // One 10 × 10 m patch.
    int patchesX = 2, patchesY = 1;
    double cell = 50;  // Mesh lattice spacing. patchSize must be a whole number of cells.
    double baseZ = 2;  // Flat ground, 2 cm above the arena floor to avoid z-fighting.
    double runout = 150;
    double relief = 14; // Peak height of the gentle noise relief.
    // Features, in field-local centimetres from the origin.
    double hillX = 1500, hillY = 500, hillRadius = 420, hillHeight = 105;
    double pathY = 500, pathHalfWidth = 90, pathFeather = 60, pathBend = 120;
    double keepOutX = 350, keepOutY = 250, keepOutRadius = 150;
};

struct Sample;
struct Rgb;

// An outside source of ground, such as a planet snapshot (PlanetGround). When a Field has one, the
// source supplies every height and weight, and the preset, runout and fixture features are unused.
// Surfaces, colours and placement candidates still come from Field.h, so callers do not change.
// A source must be immutable and a pure function of position.
struct Ground
{
    virtual ~Ground() = default;
    virtual double height(double x, double y) const = 0;               // World Z, cm.
    virtual void weights(double x, double y, Sample& out) const = 0;   // soil, wetness, path, exclusion.
    // Optional: repaint one face of a built surface. build() calls it with the face centre, its
    // sample and face normal Z, after surfaceColour has filled `colour`. Colour never changes a
    // height, so collision and checksums are the same with or without it. The default keeps it.
    virtual void paint(double /*x*/, double /*y*/, const Sample& /*s*/, double /*faceNz*/, Rgb& /*colour*/) const {}
};

struct Field
{
    uint64_t seed = 73;
    uint32_t version = kVersion;
    Preset preset = Preset::Hill;
    Layout layout;
    std::shared_ptr<const Ground> ground; // Optional. Null uses the preset.
};

struct Rgb
{
    uint8_t r = 0, g = 0, b = 0;
    bool operator==(const Rgb&) const = default;
};

struct Sample
{
    double height = 0;               // World Z of the smooth field.
    double nx = 0, ny = 0, nz = 1;   // Unit normal of the smooth field.
    double soil = 0;                 // 0 thin and dry, 1 deep and fertile.
    double wetness = 0;              // 0 dry, 1 waterlogged.
    double path = 0;                 // 1 on the path, fading to 0 at its shoulder.
    double exclusion = 0;            // 1 inside the marked keep-out area. Place nothing above 0.5.
};

// ---------------------------------------------------------------------------------------------
// Randomness. Every choice draws from a stream keyed by what it is, never from call order.

inline uint64_t mix(uint64_t z)
{
    z += 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

// SplitMix64, pinned by the tests so a refactor cannot silently change shared seeds.
struct Random
{
    uint64_t state = 0;
    uint64_t next()
    {
        state += 0x9E3779B97F4A7C15ull;
        uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    double uniform() { return static_cast<double>(next() >> 11) * 0x1.0p-53; } // [0, 1)
};

// A stable 32-bit layer id from a name, so modules need no shared registry: layerId("Flowers").
constexpr uint32_t layerId(std::string_view name)
{
    uint32_t h = 2166136261u;
    for (char c : name)
        h = (h ^ static_cast<uint8_t>(c)) * 16777619u;
    return h;
}

inline uint64_t key(const Field& f, uint32_t layer, int64_t x, int64_t y)
{
    uint64_t h = mix(f.seed);
    h = mix(h ^ f.version);
    h = mix(h ^ layer);
    h = mix(h ^ static_cast<uint64_t>(x));
    return mix(h ^ static_cast<uint64_t>(y));
}

inline double unit(uint64_t h) { return static_cast<double>(h >> 11) * 0x1.0p-53; }

namespace detail
{
inline double clamp01(double t) { return std::clamp(t, 0.0, 1.0); }
inline double smooth(double t) { t = clamp01(t); return t * t * (3 - 2 * t); }
inline double smoothstep(double a, double b, double x) { return a == b ? (x < a ? 0 : 1) : smooth((x - a) / (b - a)); }
inline double lerp(double a, double b, double t) { return a + (b - a) * t; }

// Channels for the field's own noise. Placement layers use layerId() names instead.
inline constexpr uint32_t kReliefA = layerId("genfield.reliefA"), kReliefB = layerId("genfield.reliefB"),
                          kSoil = layerId("genfield.soil"), kWet = layerId("genfield.wet");

// Value noise in [0, 1] on a world-space lattice of the given wavelength.
inline double noise(const Field& f, uint32_t channel, double x, double y, double wavelength)
{
    const double gx = x / wavelength, gy = y / wavelength;
    const double fx0 = std::floor(gx), fy0 = std::floor(gy);
    const auto ix = static_cast<int64_t>(fx0), iy = static_cast<int64_t>(fy0);
    auto fade = [](double t) { return t * t * t * (t * (t * 6 - 15) + 10); };
    const double tx = fade(gx - fx0), ty = fade(gy - fy0);
    const double a = unit(key(f, channel, ix, iy)), b = unit(key(f, channel, ix + 1, iy));
    const double c = unit(key(f, channel, ix, iy + 1)), d = unit(key(f, channel, ix + 1, iy + 1));
    return lerp(lerp(a, b, tx), lerp(c, d, tx), ty);
}

inline double width(const Layout& l) { return l.patchesX * l.patchSize; }
inline double depth(const Layout& l) { return l.patchesY * l.patchSize; }

// 1 well inside the fixture, 0 on and beyond its outer edge.
inline double inside(const Layout& l, double u, double v)
{
    const double d = std::min({u, width(l) - u, v, depth(l) - v});
    return l.runout > 0 ? smoothstep(0, l.runout, d) : (d > 0 ? 1 : 0);
}

// The path's centre line bends smoothly towards +Y at the join and returns by the far edge.
inline double pathCentre(const Layout& l, double u)
{
    const double t = clamp01(u / width(l));
    return l.pathY + l.pathBend * 16 * t * t * (1 - t) * (1 - t);
}

inline double pathWeight(const Layout& l, double u, double v)
{
    const double d = std::abs(v - pathCentre(l, u));
    return 1 - smoothstep(l.pathHalfWidth, l.pathHalfWidth + l.pathFeather, d);
}

inline double exclusionWeight(const Layout& l, double u, double v)
{
    const double d = dm::hypot(u - l.keepOutX, v - l.keepOutY);
    return 1 - smoothstep(l.keepOutRadius - 20, l.keepOutRadius, d);
}

inline double height(const Field& f, double x, double y)
{
    if (f.ground)
        return f.ground->height(x, y);
    const Layout& l = f.layout;
    if (f.preset == Preset::Flat)
        return l.baseZ;
    const double u = x - l.originX, v = y - l.originY;
    const double relief = l.relief * (0.7 * noise(f, kReliefA, x, y, 420) + 0.3 * noise(f, kReliefB, x, y, 170));
    const double hill = l.hillHeight * smooth(1 - dm::hypot(u - l.hillX, v - l.hillY) / l.hillRadius);
    return l.baseZ + inside(l, u, v) * (relief * (1 - 0.75 * pathWeight(l, u, v)) + hill);
}

inline Rgb hex(uint32_t c) { return {uint8_t(c >> 16), uint8_t(c >> 8), uint8_t(c)}; }

// Blend in display space, then store Pine Valley's Paint encoding: byte = 255 (c / 255)^1.42.
inline Rgb paint(double r, double g, double b)
{
    auto enc = [](double c) { return static_cast<uint8_t>(std::lround(255 * dm::pow(clamp01(c / 255), 1.42))); };
    return {enc(r), enc(g), enc(b)};
}
} // namespace detail

inline std::string validate(const Field& f)
{
    const Layout& l = f.layout;
    auto finite = [](double v) { return std::isfinite(v); };
    if (!finite(l.originX) || !finite(l.originY) || !finite(l.baseZ))
        return "origin and baseZ must be finite";
    if (!finite(l.patchSize) || l.patchSize <= 0)
        return "patchSize must be positive";
    if (l.patchesX < 1 || l.patchesY < 1 || l.patchesX > 64 || l.patchesY > 64)
        return "patchesX and patchesY must be between 1 and 64";
    if (!finite(l.cell) || l.cell <= 0)
        return "cell must be positive";
    const double cells = l.patchSize / l.cell;
    if (std::abs(cells - std::round(cells)) > 1e-9 || cells > 4096)
        return "patchSize must be a whole number of cells, at most 4096";
    if (!(l.runout >= 0) || !(l.hillRadius > 0) || !(l.keepOutRadius > 20) || !(l.pathHalfWidth >= 0) || !(l.pathFeather > 0))
        return "feature sizes must be positive";
    return {};
}

inline Sample sample(const Field& f, double x, double y)
{
    const Layout& l = f.layout;
    const double u = x - l.originX, v = y - l.originY;
    Sample s;
    s.height = detail::height(f, x, y);
    constexpr double e = 10;
    const double dx = (detail::height(f, x + e, y) - detail::height(f, x - e, y)) / (2 * e);
    const double dy = (detail::height(f, x, y + e) - detail::height(f, x, y - e)) / (2 * e);
    const double n = std::sqrt(dx * dx + dy * dy + 1);
    s.nx = -dx / n, s.ny = -dy / n, s.nz = 1 / n;
    if (f.ground)
    {
        f.ground->weights(x, y, s);
        return s;
    }
    s.path = detail::pathWeight(l, u, v);
    s.exclusion = detail::exclusionWeight(l, u, v);
    s.soil = detail::noise(f, detail::kSoil, x, y, 600);
    const double low = f.preset == Preset::Hill ? 1 - detail::clamp01((s.height - l.baseZ) / l.hillHeight) : 1;
    s.wetness = detail::clamp01(0.45 * low + 0.55 * detail::noise(f, detail::kWet, x, y, 500) - 0.25 * s.path);
    return s;
}

// The broad matte colour for a face with this sample and face normal Z (1 is level).
inline Rgb surfaceColour(const Sample& s, double faceNz = 1)
{
    using detail::lerp;
    auto c = [](uint32_t h, int k) { return double((h >> (16 - 8 * k)) & 255); };
    double col[3];
    for (int k = 0; k < 3; ++k)
    {
        double v = lerp(c(0xA3A24C, k), c(0x6C9A3E, k), s.soil);             // dry to lush meadow
        v = lerp(v, c(0x4F7D47, k), detail::smoothstep(0.55, 0.9, s.wetness)); // damp hollows
        v = lerp(v, c(0x8A7048, k), detail::smoothstep(0.95, 0.88, faceNz));   // bare earth on steep faces
        v = lerp(v, c(0xC4674A, k), detail::smoothstep(0.3, 0.6, s.exclusion)); // marked keep-out
        // Crisp bands: each facet is meadow, shoulder or track, never a half-tone between them.
        if (s.path >= 0.6)
            v = c(0xE8B775, k); // pale track
        else if (s.path >= 0.3)
            v = c(0xC79751, k); // worn shoulder
        col[k] = v;
    }
    return detail::paint(col[0], col[1], col[2]);
}

// ---------------------------------------------------------------------------------------------
// Surfaces. Collision and rendering both use these triangles, so they cannot disagree.

// Mesh lattice cells [x0, x1) × [y0, y1). Cell (i, j) spans originX + i*cell to originX + (i+1)*cell.
struct Region
{
    int64_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool operator==(const Region&) const = default;
};

inline int64_t cellsPerPatch(const Layout& l) { return std::llround(l.patchSize / l.cell); }

inline Region patchRegion(const Field& f, int64_t px, int64_t py)
{
    const int64_t n = cellsPerPatch(f.layout);
    return {px * n, py * n, (px + 1) * n, (py + 1) * n};
}

// Every patch the fixture builds.
inline Region fixtureRegion(const Field& f)
{
    const int64_t n = cellsPerPatch(f.layout);
    return {0, 0, f.layout.patchesX * n, f.layout.patchesY * n};
}

struct Vertex
{
    float x = 0, y = 0, z = 0;
    float nx = 0, ny = 0, nz = 1;
    Rgb colour;
    bool operator==(const Vertex&) const = default;
};

struct Surface
{
    std::string error; // Empty on success. On failure everything else is empty.
    Region region;
    // Lattice corner heights, row-major: (region.x1 - region.x0 + 1) per row, Y-major.
    std::vector<double> heights;
    // Flat-shaded triangles: six vertices per cell, in row-major cell order. Each triangle faces
    // up under Unreal's convention, (P1 - P2) × (P0 - P2) pointing to +Z.
    std::vector<Vertex> vertices;
    bool ok() const { return error.empty(); }
    int64_t columns() const { return region.x1 - region.x0 + 1; }
    double corner(int64_t i, int64_t j) const { return heights[size_t((j - region.y0) * columns() + (i - region.x0))]; }
    // The six vertices of global cell (i, j).
    const Vertex* cell(int64_t i, int64_t j) const { return &vertices[size_t(((j - region.y0) * (region.x1 - region.x0) + (i - region.x0)) * 6)]; }
};

inline constexpr int64_t kMaxCells = 1 << 20;

inline double latticeX(const Layout& l, int64_t i) { return l.originX + static_cast<double>(i) * l.cell; }
inline double latticeY(const Layout& l, int64_t j) { return l.originY + static_cast<double>(j) * l.cell; }

// Which diagonal splits cell (i, j). Alternating by global parity keeps facets broad and the
// split identical in every region that contains the cell.
inline bool risingDiagonal(int64_t i, int64_t j) { return ((i + j) & 1) == 0; }

inline Surface build(const Field& f, const Region& r)
{
    Surface out;
    if (std::string e = validate(f); !e.empty())
        return out.error = e, out;
    if (r.x1 <= r.x0 || r.y1 <= r.y0)
        return out.error = "region must have positive width and depth", out;
    if ((r.x1 - r.x0) > kMaxCells / (r.y1 - r.y0))
        return out.error = "region exceeds 1,048,576 cells", out;
    const Layout& l = f.layout;
    out.region = r;
    const int64_t w = r.x1 - r.x0, h = r.y1 - r.y0;
    out.heights.reserve(size_t((w + 1) * (h + 1)));
    for (int64_t j = r.y0; j <= r.y1; ++j)
        for (int64_t i = r.x0; i <= r.x1; ++i)
            out.heights.push_back(detail::height(f, latticeX(l, i), latticeY(l, j)));
    out.vertices.reserve(size_t(w * h * 6));
    struct P { double x, y, z; };
    auto emit = [&](P a, P b, P c) {
        // Face normal by Unreal's (P1 - P2) × (P0 - P2); swap to face up.
        auto normal = [](P p0, P p1, P p2) {
            const double ux = p1.x - p2.x, uy = p1.y - p2.y, uz = p1.z - p2.z;
            const double vx = p0.x - p2.x, vy = p0.y - p2.y, vz = p0.z - p2.z;
            return P{uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx};
        };
        P n = normal(a, b, c);
        if (n.z < 0)
            std::swap(b, c), n = normal(a, b, c);
        const double len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        n = {n.x / len, n.y / len, n.z / len};
        const double cx = (a.x + b.x + c.x) / 3, cy = (a.y + b.y + c.y) / 3;
        const Sample at = sample(f, cx, cy);
        Rgb colour = surfaceColour(at, n.z);
        if (f.ground)
            f.ground->paint(cx, cy, at, n.z, colour);
        for (const P& p : {a, b, c})
            out.vertices.push_back({float(p.x), float(p.y), float(p.z), float(n.x), float(n.y), float(n.z), colour});
    };
    for (int64_t j = r.y0; j < r.y1; ++j)
        for (int64_t i = r.x0; i < r.x1; ++i)
        {
            const P p00{latticeX(l, i), latticeY(l, j), out.corner(i, j)};
            const P p10{latticeX(l, i + 1), latticeY(l, j), out.corner(i + 1, j)};
            const P p01{latticeX(l, i), latticeY(l, j + 1), out.corner(i, j + 1)};
            const P p11{latticeX(l, i + 1), latticeY(l, j + 1), out.corner(i + 1, j + 1)};
            if (risingDiagonal(i, j))
                emit(p00, p11, p10), emit(p00, p01, p11);
            else
                emit(p00, p01, p10), emit(p10, p01, p11);
        }
    return out;
}

// Height of the built triangles, the surface a hoof stands on, at any world position.
inline double surfaceHeight(const Field& f, double x, double y)
{
    const Layout& l = f.layout;
    const double gx = (x - l.originX) / l.cell, gy = (y - l.originY) / l.cell;
    const auto i = static_cast<int64_t>(std::floor(gx)), j = static_cast<int64_t>(std::floor(gy));
    const double tx = std::clamp(gx - double(i), 0.0, 1.0), ty = std::clamp(gy - double(j), 0.0, 1.0);
    auto h = [&](int64_t a, int64_t b) { return detail::height(f, latticeX(l, a), latticeY(l, b)); };
    const double h00 = h(i, j), h10 = h(i + 1, j), h01 = h(i, j + 1), h11 = h(i + 1, j + 1);
    if (risingDiagonal(i, j))
        return tx >= ty ? h00 + tx * (h10 - h00) + ty * (h11 - h10) : h00 + ty * (h01 - h00) + tx * (h11 - h01);
    return tx + ty <= 1 ? h00 + tx * (h10 - h00) + ty * (h01 - h00) : h11 + (1 - tx) * (h01 - h11) + (1 - ty) * (h10 - h11);
}

// Patch (i, j) that owns a world position.
struct PatchId
{
    int64_t x = 0, y = 0;
    bool operator==(const PatchId&) const = default;
};

inline PatchId patchAt(const Field& f, double x, double y)
{
    const Layout& l = f.layout;
    PatchId p{static_cast<int64_t>(std::floor((x - l.originX) / l.patchSize)), static_cast<int64_t>(std::floor((y - l.originY) / l.patchSize))};
    // Resolve rounding at an edge with the same arithmetic the patch bounds use.
    auto lo = [&](int64_t k, double o) { return o + static_cast<double>(k) * l.patchSize; };
    while (x < lo(p.x, l.originX)) --p.x;
    while (x >= lo(p.x + 1, l.originX)) ++p.x;
    while (y < lo(p.y, l.originY)) --p.y;
    while (y >= lo(p.y + 1, l.originY)) ++p.y;
    return p;
}

// ---------------------------------------------------------------------------------------------
// Placement candidates. A layer scatters one candidate per world-space cell of `spacing`
// centimetres. Its identity comes from the seed, version, layer and the cell's world coordinates,
// and it belongs to the one patch that contains its position. Layers draw from separate streams,
// so adding flowers cannot move a rock.

struct Layer
{
    uint32_t id = 0;        // layerId("Rocks"), for example.
    double spacing = 100;   // Candidate cell size in centimetres.
    double maxPath = 0.2;   // Reject candidates on the track.
    double maxExclusion = 0.5;
    double minNz = 0.8;     // Reject faces steeper than about 37 degrees.
};

struct Candidate
{
    uint64_t id = 0;           // Stable identity. Also seeds the caller's own choices for it.
    int64_t cellX = 0, cellY = 0;
    double x = 0, y = 0, z = 0; // World position on the built surface.
    PatchId owner;
    Sample at;
    bool operator==(const Candidate& o) const { return id == o.id && x == o.x && y == o.y && z == o.z && owner == o.owner; }
};

struct Placement
{
    std::string error;
    std::vector<Candidate> items;
    bool ok() const { return error.empty(); }
};

inline Placement candidates(const Field& f, const Layer& layer, PatchId patch)
{
    Placement out;
    if (std::string e = validate(f); !e.empty())
        return out.error = e, out;
    if (!std::isfinite(layer.spacing) || layer.spacing < 5)
        return out.error = "layer spacing must be at least 5 cm", out;
    const Layout& l = f.layout;
    const double x0 = l.originX + double(patch.x) * l.patchSize, x1 = l.originX + double(patch.x + 1) * l.patchSize;
    const double y0 = l.originY + double(patch.y) * l.patchSize, y1 = l.originY + double(patch.y + 1) * l.patchSize;
    const auto cx0 = static_cast<int64_t>(std::floor(x0 / layer.spacing)), cx1 = static_cast<int64_t>(std::floor(x1 / layer.spacing));
    const auto cy0 = static_cast<int64_t>(std::floor(y0 / layer.spacing)), cy1 = static_cast<int64_t>(std::floor(y1 / layer.spacing));
    for (int64_t cy = cy0; cy <= cy1; ++cy)
        for (int64_t cx = cx0; cx <= cx1; ++cx)
        {
            Candidate c;
            c.id = key(f, layer.id, cx, cy);
            Random rng{c.id};
            c.cellX = cx, c.cellY = cy;
            c.x = (double(cx) + 0.1 + 0.8 * rng.uniform()) * layer.spacing;
            c.y = (double(cy) + 0.1 + 0.8 * rng.uniform()) * layer.spacing;
            if (c.x < x0 || c.x >= x1 || c.y < y0 || c.y >= y1)
                continue; // Another patch owns it.
            c.owner = patch;
            c.at = sample(f, c.x, c.y);
            if (c.at.path > layer.maxPath || c.at.exclusion > layer.maxExclusion || c.at.nz < layer.minNz)
                continue;
            c.z = surfaceHeight(f, c.x, c.y);
            out.items.push_back(c);
        }
    return out;
}

// A digest of a surface's corner heights, for comparing peers and processes.
inline uint64_t checksum(const Surface& s)
{
    uint64_t h = mix(uint64_t(s.region.x0) ^ mix(uint64_t(s.region.y0) ^ mix(uint64_t(s.region.x1) ^ mix(uint64_t(s.region.y1)))));
    for (double v : s.heights)
    {
        uint64_t bits;
        static_assert(sizeof bits == sizeof v);
        std::memcpy(&bits, &v, sizeof bits);
        h = mix(h ^ bits);
    }
    return h;
}

} // namespace genfield

GENFIELD_EXACT_END
