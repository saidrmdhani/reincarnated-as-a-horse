#pragma once
// WoodlandCover: trees, understory and deadwood planned from the generation field. Plain C++20
// with no Unreal types, so Tools/WoodlandCover/tests.cpp runs it offline and every peer, the
// dedicated server included, plans the same trunks and the same collision.
//
// Callers pick a Preset and ask for one patch at a time. They get stable items with a kind, a
// transform, a crown radius and, for substantial wood, a solid footprint. How each kind's branches
// are built stays in Tools/WoodlandCover/trees.py and the adapter's mesh choice.
//
// Trees keep a minimum spacing without depending on build order. Suitable candidates are bucketed
// into world blocks one spacing wide and resolved greedily, highest priority first, in four phases
// of a 2x2 block colouring. Blocks of one phase are a whole block apart, so they never compete, and a
// block's result depends only on blocks within three of it. Planning a patch reads that fixed halo,
// so two patches built in either order agree at their join, and a candidate only yields to trees
// that actually stand: more candidates mean more trees, so a preset's density controls the stand.
#include "Features/GenerationField/Field.h"
#include <array>

// Placement thresholds must round the same on every peer: no FMA contraction (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace woods
{

enum Kind : uint8_t
{
    YoungFir,
    MatureFir,
    OldFir,      // Landmark firs, placed by the preset rather than scattered.
    LeaningFir,  // Asymmetric: its crown leans away from the trunk's base.
    RoundBroadleaf,
    TallBroadleaf,
    Shrub,
    Reeds,
    Stump,
    FallenLog,
    KindCount
};

inline constexpr int kTreeKinds = 6;

// Unscaled dimensions in centimetres. trees.py builds each mesh to match these numbers.
struct Shape
{
    double trunkRadius, height, crownRadius, crownBase;
};

inline const Shape& shape(Kind k)
{
    static const std::array<Shape, KindCount> shapes = {{
        {9, 450, 110, 60},     // YoungFir
        {22, 900, 210, 150},   // MatureFir
        {34, 1250, 280, 220},  // OldFir
        {20, 800, 190, 180},   // LeaningFir
        {20, 650, 260, 250},   // RoundBroadleaf
        {18, 850, 200, 330},   // TallBroadleaf
        {0, 110, 90, 0},       // Shrub
        {0, 140, 45, 0},       // Reeds
        {30, 45, 30, 0},       // Stump
        {22, 340, 22, 0},      // FallenLog: radius and length
    }};
    return shapes[k];
}

enum class Solid : uint8_t
{
    None,
    Capsule, // Upright: centre (x, y, z), radius, halfHeight.
    Box,     // Lying: centre (x, y, z), half extents (halfLength, radius, radius), yaw.
};

struct Footprint
{
    Solid solid = Solid::None;
    float x = 0, y = 0, z = 0;
    float radius = 0, halfHeight = 0, halfLength = 0, yaw = 0;
    bool operator==(const Footprint&) const = default;
};

struct Item
{
    uint64_t id = 0;
    Kind kind = YoungFir;
    float x = 0, y = 0, z = 0; // Base on the built surface.
    float yaw = 0, scale = 1;  // Degrees about +Z; a log lies along its yaw.
    float crownRadius = 0;     // Scaled, for canopy and spacing reports.
    Footprint footprint;
    bool operator==(const Item&) const = default;
};

struct Circle
{
    double u = 0, v = 0, radius = 0; // Field-local centimetres.
};

// A landmark stands at field-local U on one side of the path (-1 left, +1 right), just off its shoulder.
struct Landmark
{
    double u = 0;
    int side = 1;
};

enum class Tint : uint8_t { Summer, Autumn, Snow };

struct Preset
{
    const char* name = "Showcase";
    // Tree density on ideal ground, from the start of the fixture to its far end (field-local U).
    double openDensity = 0.22, groveDensity = 0.8, groveFrom = 800, groveTo = 1300;
    double treeCell = 160;     // Candidate cell for trees.
    double minSpacing = 300;   // No two trunks closer than this.
    double pathClearance = 80;  // Trunks keep this far beyond the path's shoulder.
    double understoryCell = 110, deadwoodCell = 360;
    double reedWetness = 0.8;  // Reeds only on wetter ground.
    double clearings = 0.18;   // Share of the ground left open by a low-frequency field.
    // Groves: a low-frequency field of this wavelength gathers trees into stands covering about
    // `groveCover` of the ground, thinning the open ground between them by `groveStrength` while
    // keeping the mean density. Young firs gather at a grove's rim. 0 spreads trees evenly.
    double groveSize = 0, groveCover = 0.4, groveStrength = 0;
    // Landmark old firs: the open pair flanking the path at the gateway.
    std::vector<Landmark> landmarks = {{650, -1}, {650, 1}};
    std::vector<Circle> gaps = {{1250, 140, 260}, {420, 860, 230}};
    std::vector<Circle> protect = {{120, 500, 300}, {1500, 500, 160}}; // The path's entry and the hilltop.
    // Visual only: never read by plan(), so tint and detail cannot move a trunk.
    Tint tint = Tint::Summer;
    double crownDetailDistance = 4500;
};

inline Preset showcase() { return {}; }

inline Preset openPair()
{
    Preset p;
    p.name = "OpenPair";
    p.openDensity = p.groveDensity = 0.15;
    return p;
}

inline Preset grove()
{
    Preset p;
    p.name = "Grove";
    p.openDensity = p.groveDensity = 0.85;
    p.clearings = 0.1;
    return p;
}

struct PatchWoods
{
    std::string error;
    genfield::PatchId patch;
    std::vector<Item> items; // Landmarks, trees by id, then understory and deadwood in candidate order.
    double canopy = 0;       // Share of the patch under a crown.
    bool ok() const { return error.empty(); }
    size_t count(Kind k) const
    {
        size_t n = 0;
        for (const Item& i : items)
            n += i.kind == k;
        return n;
    }
};

namespace detail
{
inline const uint32_t kTrees = genfield::layerId("WoodlandTrees"), kUnder = genfield::layerId("WoodlandUnderstory"),
                      kDead = genfield::layerId("WoodlandDeadwood"), kLandmark = genfield::layerId("WoodlandLandmarks"),
                      kClearing = genfield::layerId("WoodlandClearing"), kGrove = genfield::layerId("WoodlandGrove");

// How deep inside a grove: 0 in the open, 1 at its heart. Two octaves, the second turned.
inline double grove(const genfield::Field& f, const Preset& p, double x, double y)
{
    const double n = 0.62 * genfield::detail::noise(f, kGrove, x, y, p.groveSize) +
                     0.38 * genfield::detail::noise(f, kGrove ^ 0x5bd1e995u, 0.8 * x - 0.6 * y, 0.6 * x + 0.8 * y, 0.43 * p.groveSize);
    const double edge = 0.5 + 0.32 * (0.5 - p.groveCover);
    return genfield::detail::smoothstep(edge - 0.07, edge + 0.07, n);
}

inline double localU(const genfield::Field& f, double x) { return x - f.layout.originX; }
// Squared-distance tests: exactly rounded on every platform, unlike std::hypot.
inline bool within(double dx, double dy, double r) { return dx * dx + dy * dy < r * r; }
inline double distance(double dx, double dy) { return std::sqrt(dx * dx + dy * dy); }
inline double localV(const genfield::Field& f, double y) { return y - f.layout.originY; }

// Nothing solid within `clear` of the path's shoulder or the keep-out, or inside a protected circle.
inline bool clearOfRoutes(const genfield::Field& f, const Preset& p, double x, double y, double clear)
{
    const genfield::Layout& l = f.layout;
    const double u = localU(f, x), v = localV(f, y);
    if (std::abs(v - genfield::detail::pathCentre(l, u)) < l.pathHalfWidth + l.pathFeather + clear)
        return false;
    if (within(u - l.keepOutX, v - l.keepOutY, l.keepOutRadius + clear))
        return false;
    for (const Circle& c : p.protect)
        if (within(u - c.u, v - c.v, c.radius + clear))
            return false;
    return true;
}

inline bool inGap(const genfield::Field& f, const Preset& p, double x, double y)
{
    const double u = localU(f, x), v = localV(f, y);
    for (const Circle& c : p.gaps)
        if (within(u - c.u, v - c.v, c.radius))
            return true;
    return genfield::detail::noise(f, kClearing, x, y, 700) > 1 - p.clearings;
}

struct Seed
{
    genfield::Candidate at;
    uint64_t priority = 0;
    Kind kind = YoungFir;
    double scale = 1, yaw = 0;
};

inline Item makeItem(const genfield::Field& f, uint64_t id, Kind kind, double x, double y, double yaw, double scale)
{
    Item i;
    i.id = id, i.kind = kind;
    i.x = float(x), i.y = float(y), i.z = float(genfield::surfaceHeight(f, x, y));
    i.yaw = float(yaw), i.scale = float(scale);
    const Shape& s = shape(kind);
    i.crownRadius = float(s.crownRadius * scale);
    if (kind == FallenLog)
    {
        // Lying along its yaw, its belly 4 cm into the ground.
        i.footprint = {Solid::Box, i.x, i.y, float(i.z + s.trunkRadius * scale - 4), float(s.trunkRadius * scale), 0,
                       float(s.height * scale / 2), i.yaw};
        i.crownRadius = 0;
    }
    else if (s.trunkRadius * scale >= 15)
    {
        const double radius = s.trunkRadius * scale;
        const double trunk = kind == Stump ? s.height * scale : std::min(s.height * scale, s.crownBase * scale + 200);
        const double half = std::max(trunk / 2, radius);
        i.footprint = {Solid::Capsule, i.x, i.y, float(i.z + half - 10), float(radius), float(half), 0, 0};
    }
    return i;
}

// The open pair of old firs, placed beside the path at the preset's gateway.
inline std::vector<Seed> landmarks(const genfield::Field& f, const Preset& p)
{
    std::vector<Seed> out;
    for (size_t k = 0; k < p.landmarks.size(); ++k)
    {
        const Landmark& m = p.landmarks[k];
        const genfield::Layout& l = f.layout;
        const double v = genfield::detail::pathCentre(l, m.u) + m.side * (l.pathHalfWidth + l.pathFeather + 200);
        Seed s;
        s.at.id = genfield::key(f, kLandmark, int64_t(k), 0);
        s.at.x = l.originX + m.u, s.at.y = l.originY + v;
        s.priority = ~uint64_t(0);
        s.kind = OldFir;
        genfield::Random r{s.at.id};
        s.yaw = 360 * r.uniform(), s.scale = 0.95 + 0.1 * r.uniform();
        out.push_back(s);
    }
    return out;
}

// Candidates that may hold a tree, before spacing, for one patch.
inline std::vector<Seed> suitable(const genfield::Field& f, const Preset& p, genfield::PatchId patch, std::string& error)
{
    std::vector<Seed> out;
    const genfield::Placement got = genfield::candidates(f, {kTrees, p.treeCell, 1, 1, 0}, patch);
    if (!got.ok())
        return error = got.error, out;
    for (const genfield::Candidate& c : got.items)
    {
        if (c.at.nz < 0.86 || inGap(f, p, c.x, c.y) || !clearOfRoutes(f, p, c.x, c.y, p.pathClearance))
            continue;
        genfield::Random r{genfield::mix(c.id ^ 0x74726565u)};
        const double u = localU(f, c.x);
        double density = genfield::detail::lerp(p.openDensity, p.groveDensity, genfield::detail::smoothstep(p.groveFrom, p.groveTo, u));
        double rim = 0;
        if (p.groveSize > 0 && p.groveStrength > 0)
        {
            const double g = grove(f, p, c.x, c.y);
            density *= genfield::detail::lerp(1 - p.groveStrength, 1 + p.groveStrength * (1 - p.groveCover) / p.groveCover, g);
            rim = 1 - std::abs(2 * g - 1);
        }
        if (r.uniform() >= density)
            continue;
        Seed s;
        s.at = c;
        s.priority = genfield::mix(c.id) >> 1; // Below every landmark.
        // Firs on drier, higher ground; broadleaves on damp ground.
        const double w = c.at.wetness;
        const double weights[kTreeKinds] = {0.9 * (1.1 - w) * (1 + 2.5 * rim), 1.2 * (1.1 - w), 0, 0.35 * (1.1 - w), 0.9 * w, 0.7 * w};
        double total = 0;
        for (double x : weights)
            total += x;
        double roll = r.uniform() * total;
        int kind = 0;
        while (kind < kTreeKinds - 1 && (roll -= weights[kind]) >= 0)
            ++kind;
        s.kind = Kind(kind);
        s.yaw = 360 * r.uniform();
        s.scale = 0.8 + 0.4 * r.uniform();
        out.push_back(s);
    }
    return out;
}

inline int64_t floorDiv(double value, double size) { return int64_t(std::floor(value / size)); }

// Trees whose trunks stand in patches x0..x1, y0..y1, spaced against every neighbour.
inline std::vector<Item> treesIn(const genfield::Field& f, const Preset& p, int64_t x0, int64_t y0, int64_t x1, int64_t y1,
                                 std::string& error)
{
    const double size = f.layout.patchSize, block = p.minSpacing;
    constexpr int64_t kHalo = 3; // Phases minus one: how far a block's result can reach.
    const int64_t bx0 = floorDiv(double(x0) * size, block) - kHalo, bx1 = floorDiv(double(x1 + 1) * size, block) + kHalo;
    const int64_t by0 = floorDiv(double(y0) * size, block) - kHalo, by1 = floorDiv(double(y1 + 1) * size, block) + kHalo;
    const int64_t wide = bx1 - bx0 + 1, high = by1 - by0 + 1;
    std::vector<std::vector<Seed>> blocks(size_t(wide * high));
    for (int64_t py = floorDiv(double(by0) * block, size); py <= floorDiv(double(by1 + 1) * block, size); ++py)
        for (int64_t px = floorDiv(double(bx0) * block, size); px <= floorDiv(double(bx1 + 1) * block, size); ++px)
            for (const Seed& s : suitable(f, p, {px, py}, error))
            {
                const int64_t bx = floorDiv(localU(f, s.at.x), block), by = floorDiv(localV(f, s.at.y), block);
                if (bx >= bx0 && bx <= bx1 && by >= by0 && by <= by1)
                    blocks[size_t((by - by0) * wide + (bx - bx0))].push_back(s);
            }
    if (!error.empty())
        return {};
    std::vector<Seed> standing = landmarks(f, p);
    const size_t fixed = standing.size();
    for (int phase = 0; phase < 4; ++phase)
        for (int64_t by = by0; by <= by1; ++by)
            for (int64_t bx = bx0; bx <= bx1; ++bx)
            {
                if (int((bx & 1) + 2 * (by & 1)) != phase)
                    continue;
                std::vector<Seed>& here = blocks[size_t((by - by0) * wide + (bx - bx0))];
                std::sort(here.begin(), here.end(), [](const Seed& a, const Seed& b)
                          { return a.priority != b.priority ? a.priority > b.priority : a.at.id < b.at.id; });
                for (const Seed& s : here)
                {
                    bool beaten = false;
                    for (const Seed& o : standing)
                        if (within(o.at.x - s.at.x, o.at.y - s.at.y, p.minSpacing * (o.kind == OldFir ? 1.4 : 1.0)))
                        {
                            beaten = true;
                            break;
                        }
                    if (!beaten)
                        standing.push_back(s);
                }
            }
    // Landmarks first, then scattered trees by id: a stable order whatever the request.
    std::sort(standing.begin() + std::ptrdiff_t(fixed), standing.end(), [](const Seed& a, const Seed& b) { return a.at.id < b.at.id; });
    std::vector<Item> out;
    for (const Seed& s : standing)
    {
        const genfield::PatchId at = genfield::patchAt(f, s.at.x, s.at.y);
        if (at.x >= x0 && at.x <= x1 && at.y >= y0 && at.y <= y1)
            out.push_back(makeItem(f, s.at.id, s.kind, s.at.x, s.at.y, s.yaw, s.scale));
    }
    return out;
}

inline std::vector<Item> trees(const genfield::Field& f, const Preset& p, genfield::PatchId patch, std::string& error)
{
    return treesIn(f, p, patch.x, patch.y, patch.x, patch.y, error);
}

inline double nearestTrunk(const std::vector<Item>& trees, double x, double y)
{
    double best = 1e18;
    for (const Item& t : trees)
        best = std::min(best, distance(t.x - x, t.y - y) - t.footprint.radius);
    return best;
}
} // namespace detail

inline PatchWoods plan(const genfield::Field& f, const Preset& p, genfield::PatchId patch)
{
    PatchWoods out;
    out.patch = patch;
    if (!(p.treeCell >= 50 && p.minSpacing > 0 && p.understoryCell >= 30 && p.deadwoodCell >= 100))
        return out.error = "preset cells must be at least 50, 30 and 100 cm", out;
    if (!(p.groveSize >= 0 && p.groveCover > 0 && p.groveCover < 1 && p.groveStrength >= 0 && p.groveStrength <= 1))
        return out.error = "groveSize >= 0, 0 < groveCover < 1 and groveStrength 0–1", out;
    // Trees in this patch and its neighbours, for understory and deadwood near the edge.
    const std::vector<Item> around = detail::treesIn(f, p, patch.x - 1, patch.y - 1, patch.x + 1, patch.y + 1, out.error);
    if (!out.error.empty())
        return out;
    for (const Item& t : around)
        if (genfield::patchAt(f, t.x, t.y) == patch)
            out.items.push_back(t);
    // Understory: shrubs along forest edges, reeds on damp ground. Neither blocks a horse.
    const genfield::Placement under = genfield::candidates(f, {detail::kUnder, p.understoryCell, 0.05, 0, 0.8}, patch);
    for (const genfield::Candidate& c : under.items)
    {
        genfield::Random r{genfield::mix(c.id ^ 0x756E6465u)};
        const double trunk = detail::nearestTrunk(around, c.x, c.y);
        if (trunk < 40 || !detail::clearOfRoutes(f, p, c.x, c.y, 40))
            continue;
        if (trunk > 120 && trunk < 320 && c.at.wetness < 0.62 && r.uniform() < 0.12)
            // Saplings near their elders: young firs too slender for collision.
            out.items.push_back(detail::makeItem(f, c.id, YoungFir, c.x, c.y, 360 * r.uniform(), 0.55 + 0.4 * r.uniform()));
        else if (c.at.wetness > p.reedWetness && r.uniform() < 0.5)
            out.items.push_back(detail::makeItem(f, c.id, Reeds, c.x, c.y, 360 * r.uniform(), 0.8 + 0.4 * r.uniform()));
        else if (trunk < 260 && r.uniform() < 0.35)
            out.items.push_back(detail::makeItem(f, c.id, Shrub, c.x, c.y, 360 * r.uniform(), 0.7 + 0.5 * r.uniform()));
    }
    // Deadwood among the trees, reusing trunk shapes. A log keeps every point of its length clear.
    const genfield::Placement dead = genfield::candidates(f, {detail::kDead, p.deadwoodCell, 0, 0, 0.88}, patch);
    for (const genfield::Candidate& c : dead.items)
    {
        genfield::Random r{genfield::mix(c.id ^ 0x64656164u)};
        const double trunk = detail::nearestTrunk(around, c.x, c.y);
        if (trunk < 80 || trunk > 520 || r.uniform() > 0.6)
            continue;
        const bool stumpFirst = r.uniform() < 0.5;
        const double yaw = 360 * r.uniform(), scale = 0.8 + 0.45 * r.uniform();
        const double half = shape(FallenLog).height * scale / 2, radians = yaw * 3.14159265358979 / 180;
        bool clear = !stumpFirst;
        for (int k = -4; k <= 4 && clear; ++k)
        {
            const double x = c.x + genfield::dm::cos(radians) * half * k / 4, y = c.y + genfield::dm::sin(radians) * half * k / 4;
            clear = detail::clearOfRoutes(f, p, x, y, 80) && detail::nearestTrunk(around, x, y) > 40 &&
                    genfield::sample(f, x, y).nz > 0.88;
        }
        // A stump where a log would not fit, or where the draw asked for one.
        if (!clear && detail::clearOfRoutes(f, p, c.x, c.y, 60))
            out.items.push_back(detail::makeItem(f, c.id, Stump, c.x, c.y, yaw, 0.8 + 0.4 * r.uniform()));
        if (clear)
            out.items.push_back(detail::makeItem(f, c.id, FallenLog, c.x, c.y, yaw, scale));
    }
    // Canopy: the share of a 25 cm grid under any crown standing in or beside the patch.
    const genfield::Layout& l = f.layout;
    int covered = 0, all = 0;
    for (double gy = 12.5; gy < l.patchSize; gy += 25)
        for (double gx = 12.5; gx < l.patchSize; gx += 25)
        {
            const double x = l.originX + double(patch.x) * l.patchSize + gx, y = l.originY + double(patch.y) * l.patchSize + gy;
            ++all;
            for (const Item& t : around)
                if (t.kind < kTreeKinds && detail::within(t.x - x, t.y - y, t.crownRadius))
                {
                    ++covered;
                    break;
                }
        }
    out.canopy = double(covered) / all;
    return out;
}

} // namespace woods

GENFIELD_EXACT_END
