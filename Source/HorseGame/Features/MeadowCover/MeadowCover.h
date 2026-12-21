#pragma once
// MeadowCover: grass and wildflowers planned from the generation field. Plain C++20 with no Unreal
// types, so Tools/MeadowCover/tests.cpp runs it offline and every peer plans the same instances.
//
// Callers choose a Preset and ask for one patch at a time. They get back batched instance
// transforms keyed by an opaque clump index. Which blades a clump has, and which mesh draws it,
// stay inside the adapter (MeadowCoverActor.cpp) and the art script (Tools/MeadowCover/clumps.py).
//
// Grass and flowers draw from separate field layers, so turning flowers off, or changing their
// density, leaves every grass instance where it was.
#include "Features/GenerationField/Field.h"

// Placement thresholds must round the same on every peer: no FMA contraction (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace meadow
{

// Clumps the art script exports. Grass clumps come in a lush and a dry colouring of the same blades.
enum Clump : uint8_t
{
    FineGrass,   // short, dense, upright
    ArchedGrass, // tall, curving outward
    BroadGrass,  // low and wide
    SeedGrass,   // thin stems with seed heads, commoner when dry
    WhiteFlowers,
    YellowFlowers,
    ClumpCount
};

inline constexpr int kGrassClumps = 4;

struct Preset
{
    const char* name = "Lush";
    bool dry = false;          // Selects the dry colouring of every grass clump.
    double grassSpacing = 24;  // Candidate cell for grass, cm.
    double grassDensity = 0.9; // Chance a candidate grows on ideal ground.
    double moisture = 1.0;     // How strongly wetness raises density (0 ignores it).
    double flowerSpacing = 32; // Candidate cell for flowers, cm.
    double flowerDensity = 0.7;
    double driftSize = 260;    // Wavelength of flower drifts, cm.
    double driftCover = 0.32;  // Share of the meadow inside a drift.
    double clumpWeights[kGrassClumps] = {0.38, 0.27, 0.25, 0.10};
    double minScale = 0.75, maxScale = 1.3;
    bool flowers = true;
    // Grass gathers in drifts: a two-octave field of this wavelength, raised in wet hollows and
    // lowered on dry crests, thins the gaps by `clumpContrast` and keeps tall clumps in the drifts.
    // 0 lays grass evenly.
    double clumpSize = 900;    // cm.
    double clumpContrast = 0.72; // 0–1.
    double dryPatches = 0.2;    // Share of a lush meadow sun-cured to the dry colouring, by patch.
    // Flowers bloom in clusters: elliptical patches on a jittered lattice of this spacing, each mostly
    // one colour. 0 keeps the plain drift field.
    double flowerClusterSpacing = 560; // cm.
};

inline Preset lush() { return {}; }

inline Preset dry()
{
    Preset p;
    p.name = "Dry";
    p.dry = true;
    p.grassSpacing = 34;
    p.grassDensity = 0.75;
    p.moisture = 1.6;
    p.flowerDensity = 0.25;
    p.driftCover = 0.12;
    p.clumpWeights[0] = 0.3, p.clumpWeights[1] = 0.12, p.clumpWeights[2] = 0.18, p.clumpWeights[3] = 0.4;
    p.minScale = 0.6, p.maxScale = 1.05;
    return p;
}

struct Instance
{
    uint64_t id = 0; // The field candidate's stable id.
    float x = 0, y = 0, z = 0;
    float yaw = 0;   // Degrees about +Z.
    float scale = 1;
    bool dry = false; // Grass in the dry colouring.
    bool operator==(const Instance&) const = default;
};

struct PatchCover
{
    std::string error;
    genfield::PatchId patch;
    std::vector<Instance> clumps[ClumpCount]; // Batched by clump, each in candidate order.
    bool ok() const { return error.empty(); }
    size_t count() const
    {
        size_t n = 0;
        for (const auto& c : clumps)
            n += c.size();
        return n;
    }
};

// No hard exclusion and no track. The shoulders thin by weight in suitability().
inline genfield::Layer grassLayer(const Preset& p) { return {genfield::layerId("MeadowGrass"), p.grassSpacing, 0.55, 0.0, 0.82}; }

namespace detail
{
inline uint32_t pick(genfield::Random& r, const double* weights, int n)
{
    double total = 0;
    for (int i = 0; i < n; ++i)
        total += weights[i];
    double roll = r.uniform() * total;
    for (int i = 0; i < n; ++i)
        if ((roll -= weights[i]) < 0)
            return uint32_t(i);
    return uint32_t(n - 1);
}

inline Instance place(const genfield::Candidate& c, genfield::Random& r, const Preset& p)
{
    Instance out;
    out.id = c.id;
    out.x = float(c.x), out.y = float(c.y), out.z = float(c.z);
    out.yaw = float(360 * r.uniform());
    out.scale = float(p.minScale + (p.maxScale - p.minScale) * r.uniform());
    return out;
}

inline constexpr uint32_t kClump = genfield::layerId("MeadowClump"), kSun = genfield::layerId("MeadowSun"),
                          kCluster = genfield::layerId("MeadowCluster");

// Two octaves of value noise, the second turned by atan(3/4) so the lattice never reads as squares.
inline double drift(const genfield::Field& f, uint32_t channel, double x, double y, double wavelength)
{
    const double a = genfield::detail::noise(f, channel, x, y, wavelength);
    const double b = genfield::detail::noise(f, channel ^ 0x5bd1e995u, 0.8 * x - 0.6 * y, 0.6 * x + 0.8 * y, 0.41 * wavelength);
    return 0.62 * a + 0.38 * b;
}

// How deep inside a grass drift: 0 in a thin patch, 1 at the heart of a drift. Wet hollows gather
// grass and dry crests shed it.
inline double grassDrift(const genfield::Field& f, const genfield::Sample& s, const Preset& p, double x, double y)
{
    if (!(p.clumpSize > 0))
        return 1;
    return genfield::detail::smoothstep(0.34, 0.62, drift(f, kClump, x, y, p.clumpSize) + 0.45 * (s.wetness - 0.5));
}

// The strongest flower cluster covering (x, y): 0 outside, 1 at a cluster's heart. `white` is the
// colour of that cluster.
inline double flowerCluster(const genfield::Field& f, const Preset& p, double x, double y, bool& white)
{
    const double size = p.flowerClusterSpacing;
    const auto ci = int64_t(std::floor(x / size)), cj = int64_t(std::floor(y / size));
    double best = 0;
    for (int64_t j = cj - 1; j <= cj + 1; ++j)
        for (int64_t i = ci - 1; i <= ci + 1; ++i)
        {
            genfield::Random r{genfield::key(f, kCluster, i, j)};
            if (r.uniform() >= std::min(1.0, 1.9 * p.driftCover))
                continue;
            const double cx = (double(i) + 0.15 + 0.7 * r.uniform()) * size, cy = (double(j) + 0.15 + 0.7 * r.uniform()) * size;
            const double radius = size * (0.2 + 0.24 * r.uniform()), aspect = 1.2 + 1.3 * r.uniform();
            // A unit direction from two draws: cheap, exact and the same everywhere.
            double ax = r.uniform() - 0.5, ay = r.uniform() - 0.5;
            const double n = std::sqrt(ax * ax + ay * ay) + 1e-9;
            ax /= n, ay /= n;
            const bool w = r.uniform() < 0.55;
            const double du = (x - cx) * ax + (y - cy) * ay, dv = -(x - cx) * ay + (y - cy) * ax;
            const double d = std::sqrt(du * du / (aspect * aspect) + dv * dv) / radius;
            const double in = 1 - genfield::detail::smoothstep(0.3, 1.0, d);
            if (in > best)
                best = in, white = w;
        }
    return best;
}

// The sun field's level above which a share of the meadow is sun-cured (measured on the field's
// two-octave noise and wetness).
inline double sunThreshold(double share) { return 0.5 + 0.35 * (0.5 - share); }

// Ground suits grass: wetter is denser, steep faces and the path shoulder thin it out.
inline double suitability(const genfield::Sample& s, const Preset& p)
{
    const double wet = genfield::dm::pow(0.35 + 0.65 * s.wetness, p.moisture);
    const double slope = genfield::detail::smoothstep(0.82, 0.95, s.nz);
    const double shoulder = 1 - genfield::detail::smoothstep(0.05, 0.55, s.path);
    return wet * slope * shoulder;
}
} // namespace detail

inline PatchCover plan(const genfield::Field& f, const Preset& p, genfield::PatchId patch)
{
    PatchCover out;
    out.patch = patch;
    if (!(p.grassSpacing >= 10 && p.flowerSpacing >= 10 && p.driftSize > 0 && p.minScale > 0 && p.maxScale >= p.minScale))
        return out.error = "preset spacing must be at least 10 cm and scales positive", out;
    if (!(p.clumpSize >= 0 && p.clumpContrast >= 0 && p.clumpContrast <= 1 && p.dryPatches >= 0 && p.dryPatches <= 1 &&
          (p.flowerClusterSpacing == 0 || p.flowerClusterSpacing >= 100)))
        return out.error = "clumpSize >= 0, clumpContrast and dryPatches 0–1, flowerClusterSpacing 0 or at least 100 cm", out;
    // Grass. Each candidate's own stream decides whether it grows, its clump, yaw and scale.
    const genfield::Placement grass = genfield::candidates(f, grassLayer(p), patch);
    if (!grass.ok())
        return out.error = grass.error, out;
    for (const genfield::Candidate& c : grass.items)
    {
        genfield::Random r{genfield::mix(c.id ^ 0x6D656164u)};
        const double inDrift = detail::grassDrift(f, c.at, p, c.x, c.y);
        const double clumping = 1 - p.clumpContrast * (1 - inDrift);
        if (r.uniform() >= p.grassDensity * detail::suitability(c.at, p) * clumping)
            continue;
        // Tall clumps gather in the drifts and stay off the path's shoulder; short ones fill the gaps.
        const double tall = genfield::detail::lerp(0.35, 1.5, inDrift) * (1 - genfield::detail::smoothstep(0.0, 0.25, c.at.path));
        const double weights[kGrassClumps] = {p.clumpWeights[FineGrass], p.clumpWeights[ArchedGrass] * tall, p.clumpWeights[BroadGrass],
                                              p.clumpWeights[SeedGrass] * tall};
        const uint32_t clump = detail::pick(r, weights, kGrassClumps);
        Instance i = detail::place(c, r, p);
        i.scale *= float(genfield::detail::lerp(0.8, 1.15, inDrift));
        // Sun-cured patches: their own field, drier ground, and a dithered rim.
        const double sun = detail::drift(f, detail::kSun, c.x, c.y, 1.5 * (p.clumpSize > 0 ? p.clumpSize : 900)) + 0.35 * (0.5 - c.at.wetness);
        i.dry = p.dry || (p.dryPatches > 0 && sun + 0.06 * (r.uniform() - 0.5) > detail::sunThreshold(p.dryPatches));
        out.clumps[clump].push_back(i);
    }
    if (!p.flowers)
        return out;
    // Flowers gather in drifts: a low-frequency field picks the drifts, a second picks their colour,
    // so each drift is mostly one colour and drifts cross patch edges without a seam.
    const genfield::Layer flowerLayer{genfield::layerId("MeadowFlowers"), p.flowerSpacing, 0.3, 0.0, 0.85};
    const genfield::Placement flowers = genfield::candidates(f, flowerLayer, patch);
    if (!flowers.ok())
        return out.error = flowers.error, out;
    const uint32_t driftChannel = genfield::layerId("MeadowDrift"), colourChannel = genfield::layerId("MeadowDriftColour");
    for (const genfield::Candidate& c : flowers.items)
    {
        genfield::Random r{genfield::mix(c.id ^ 0x666C6F77u)};
        double inside = 0;
        bool white = false;
        if (p.flowerClusterSpacing > 0)
        {
            inside = detail::flowerCluster(f, p, c.x, c.y, white);
            const double stray = r.uniform(); // A few strays of the other colour mix into each cluster.
            white = stray < 0.08 ? !white : white;
        }
        else
        {
            const double drift = genfield::detail::noise(f, driftChannel, c.x, c.y, p.driftSize);
            inside = genfield::detail::smoothstep(1 - p.driftCover - 0.08, 1 - p.driftCover + 0.08, drift);
            white = genfield::detail::noise(f, colourChannel, c.x, c.y, p.driftSize * 0.9) < 0.5;
        }
        const double bloom = p.flowerClusterSpacing > 0 ? std::min(1.0, 1.5 * inside) * (0.7 + 0.3 * c.at.wetness) : inside * (0.5 + 0.5 * c.at.wetness);
        if (r.uniform() >= p.flowerDensity * bloom)
            continue;
        out.clumps[white ? WhiteFlowers : YellowFlowers].push_back(detail::place(c, r, p));
    }
    return out;
}

} // namespace meadow

GENFIELD_EXACT_END
