#pragma once
// StrataCover: stone that shows the geology underfoot. Plain C++20 on top of Strata.h, RockCover
// (#65) and BiomeRecipes (#68), through their public interfaces only.
//
// StonePreset  RockCover's stone settings extended with strata: the rock family, strike and dip,
//              how much of a face must be bare before an outcrop shows, and material weights that
//              tint each stone. One preset per family: granite (blocky and rounded boulders, tors),
//              sandstone (layered ledges, red beds), limestone (pitted slabs, pillars), shale (plates,
//              chips, scree and talus) and shingle (rounded shingle, gravel bars, erratics).
// Outcrops     A strata layer of its own: solid bands on bare faces, long side along the bed's
//              trace on the ground (the strike on gentle slopes) and tilted by dip, so the beds read
//              the same way across a whole hillside.
// Loose stone  biome::plan with only its Rocks and Stones layers on. Pebbles, cobbles and slabs
//              stay decorative (never solid), as #68 guarantees; boulders and ledges stay solid.
// Look         Section, mesh family, weathering, moss, tilt and tint. Drawn from the stone's id and
//              the ground under it in a stream of its own, so changing a tint, a substrate or a
//              section never moves a body. Bodies come only from ids, footprints and the ground.
#include "Features/BiomeRecipes/BiomeRecipes.h"
#include "Features/RockCover/RockCover.h"
#include "Features/Strata/Strata.h"

GENFIELD_EXACT_BEGIN

namespace strata
{

// How a stone breaks in cross-section: what a rider reads from its silhouette.
enum class Section : uint8_t { Blocky, Rounded, Layered, Pitted, Platy, Waterworn, Count };

inline const char* sectionName(Section s)
{
    static const char* n[] = {"blocky", "rounded", "layered", "pitted", "platy", "waterworn"};
    return n[size_t(s)];
}

struct StonePreset
{
    Rock rock = Rock::Granite;
    biome::Preset placement;          // #68: boulders, ledges and loose stone. Only Rocks and Stones are on.
    double strike = 0, dip = 0;       // Degrees: the strata the outcrops and layered sections follow.
    double outcropSpacing = 600;      // cm: candidate cell for outcrops.
    double outcropChance = 0.6;       // Of candidates on bare faces.
    double outcropExposure = 0.35;    // Bare-rock share a face needs before an outcrop shows.
    double outcropLength = 260, outcropWidth = 80, outcropHeight = 70; // cm, varied ±25%.
    double clearance = 45;            // Outcrops keep this far from the track and keep-out.
    std::array<const char*, 3> materialNames{};
    std::array<double, 3> materials{}; // Weights, summing to 1.
    std::array<uint32_t, 3> palette{}; // Display colours of those materials.
    rocks::Mineral mesh = rocks::Granite; // The RockCover mesh family that draws it.
    double tint = 0;                  // Cosmetic shift, −1 (darker) to 1 (lighter). Never moves a body.
};

inline StonePreset stonePreset(Rock rock, const Design& d)
{
    StonePreset p;
    p.rock = rock;
    p.strike = d.strike, p.dip = d.dip;
    biome::Preset& b = p.placement;
    b.name = std::string("Strata") + rockName(rock);
    for (int l = 0; l < biome::LayerCount; ++l)
        b.layers[l] = l == biome::Rocks || l == biome::Stones;
    b.grass = 0, b.flowers = 0, b.trees = 0, b.understory = 0, b.deadwood = 0;
    switch (rock)
    {
    case Rock::Granite: // T13: blocky and rounded granite, balancing stones, tors.
        b.rockSpacing = 320, b.rocks = 1.2, b.boulderShare = 0.55, b.slabShare = 0.1, b.minGravel = 3, b.maxGravel = 7;
        p.outcropSpacing = 800, p.outcropChance = 0.55, p.outcropExposure = 0.3;
        p.outcropLength = 170, p.outcropWidth = 140, p.outcropHeight = 150;
        p.materialNames = {"feldspar", "quartz", "mica"}, p.materials = {0.55, 0.3, 0.15}, p.palette = {0xC9A99A, 0xE2DED6, 0x3E3A3A};
        p.mesh = rocks::Granite;
        break;
    case Rock::Sandstone: // T14: layered sandstone, red ledges, hoodoos, arches.
        b.rockSpacing = 300, b.rocks = 1.1, b.boulderShare = 0.2, b.slabShare = 0.45, b.minGravel = 5, b.maxGravel = 10;
        p.outcropSpacing = 500, p.outcropChance = 0.7, p.outcropExposure = 0.3;
        p.outcropLength = 320, p.outcropWidth = 80, p.outcropHeight = 70;
        p.materialNames = {"quartz", "iron oxide", "clay"}, p.materials = {0.65, 0.25, 0.1}, p.palette = {0xD9A070, 0xB0503A, 0xC8B49A};
        p.mesh = rocks::Sandstone;
        break;
    case Rock::Limestone: // T15: limestone spires, karst pillars, pitted slabs, overhangs.
        b.rockSpacing = 320, b.rocks = 1.0, b.boulderShare = 0.25, b.slabShare = 0.5, b.minGravel = 3, b.maxGravel = 8;
        p.outcropSpacing = 450, p.outcropChance = 0.65, p.outcropExposure = 0.25;
        p.outcropLength = 260, p.outcropWidth = 110, p.outcropHeight = 60;
        p.materialNames = {"calcite", "clay", "chert"}, p.materials = {0.85, 0.1, 0.05}, p.palette = {0xDCD6C4, 0xB8AE98, 0x6F6A64};
        p.mesh = rocks::Sandstone;
        break;
    case Rock::Shale: // T17: shale plates, slate chips, scree fans, talus blocks.
        b.rockSpacing = 260, b.rocks = 1.4, b.boulderShare = 0.1, b.slabShare = 0.5, b.minGravel = 10, b.maxGravel = 18;
        p.outcropSpacing = 400, p.outcropChance = 0.7, p.outcropExposure = 0.22;
        p.outcropLength = 220, p.outcropWidth = 60, p.outcropHeight = 45;
        p.materialNames = {"clay", "silt", "organic"}, p.materials = {0.6, 0.3, 0.1}, p.palette = {0x5C5E66, 0x7C7E84, 0x2E2E33};
        p.mesh = rocks::Slate;
        break;
    default: // T18: rounded shingle, gravel bars, glacial erratics, stacks.
        b.rockSpacing = 280, b.rocks = 1.3, b.boulderShare = 0.15, b.slabShare = 0.0, b.minGravel = 12, b.maxGravel = 20;
        p.outcropSpacing = 1400, p.outcropChance = 0.3, p.outcropExposure = 0.4;
        p.outcropLength = 180, p.outcropWidth = 160, p.outcropHeight = 220;
        p.materialNames = {"granite", "quartzite", "basalt"}, p.materials = {0.4, 0.35, 0.25}, p.palette = {0xA59C95, 0xD8D2CC, 0x4A4848};
        p.mesh = rocks::Granite;
        break;
    }
    return p;
}

inline std::string validate(const StonePreset& p)
{
    if (std::string e = biome::validate(p.placement); !e.empty())
        return e;
    if (!(p.outcropSpacing >= 200) || !(p.outcropChance >= 0 && p.outcropChance <= 1) || !(p.outcropExposure > 0 && p.outcropExposure <= 1))
        return "outcropSpacing must be at least 200 cm, outcropChance 0–1 and outcropExposure in (0, 1]";
    if (!(p.outcropLength > 0 && p.outcropLength <= 400) || !(p.outcropWidth > 0 && p.outcropWidth <= p.outcropLength) ||
        !(p.outcropHeight > 0 && p.outcropHeight <= 300))
        return "outcrop sizes must be positive, width at most length, length at most 400 cm and height at most 300 cm";
    double sum = 0;
    for (double m : p.materials)
        sum += m;
    if (!(std::abs(sum - 1) < 1e-6) || !(p.tint >= -1 && p.tint <= 1))
        return "material weights must sum to 1 and tint lie in [-1, 1]";
    return {};
}

struct Look
{
    Section section = Section::Blocky;
    rocks::Mineral mesh = rocks::Granite;
    bool worn = false, mossy = false;
    double pitch = 0, roll = 0;   // Degrees: the visual tilt, never the collision's.
    genfield::Rgb tint;           // Paint-encoded.
    int64_t bed = 0;
    bool operator==(const Look&) const = default;
};

// The section geology gives a stone: granite rounds into corestones under deep wet soil and stays
// blocky where it is bare and dry; limestone pits where it is wet; anything on a ravine floor is
// worn by water.
inline Section sectionOf(Rock rock, const Point& g, bool ravineFloor)
{
    if (ravineFloor)
        return Section::Waterworn;
    switch (rock)
    {
    case Rock::Granite:
        return g.substrate == Substrate::Loam || g.substrate == Substrate::Clay || g.substrate == Substrate::Peat ? Section::Rounded
                                                                                                                  : Section::Blocky;
    case Rock::Sandstone: return Section::Layered;
    case Rock::Limestone: return g.substrate == Substrate::Peat || g.finish == Finish::Moss || g.finish == Finish::DampEdge ? Section::Pitted : Section::Blocky;
    case Rock::Shale: return Section::Platy;
    default: return Section::Waterworn;
    }
}

namespace detail
{
inline constexpr uint32_t kOutcrops = genfield::layerId("StrataOutcrops"), kLook = genfield::layerId("StrataLook");
}

inline Look lookOf(const StonePreset& p, const Point& g, bool ravineFloor, uint64_t id, bool solid)
{
    Look l;
    genfield::Random r{genfield::mix(id ^ detail::kLook)}; // Visual stream only.
    l.section = sectionOf(p.rock, g, ravineFloor);
    l.bed = g.bed;
    switch (l.section)
    {
    case Section::Layered: l.mesh = rocks::Sandstone; break;
    case Section::Platy: l.mesh = rocks::Slate; break;
    default: l.mesh = p.mesh; break;
    }
    l.worn = l.section == Section::Rounded || l.section == Section::Waterworn || (l.section == Section::Pitted && r.uniform() < 0.5);
    l.mossy = solid && g.finish == Finish::Moss;
    // Layered and platy stones lie with their beds; others take a small random lean.
    if (l.section == Section::Layered || l.section == Section::Platy)
        l.roll = std::min(p.dip, 30.0), l.pitch = 0;
    else
        l.roll = 8 * (r.uniform() - 0.5), l.pitch = 8 * (r.uniform() - 0.5);
    double c[3] = {0, 0, 0};
    for (size_t k = 0; k < 3; ++k)
    {
        double m[3];
        strata::detail::rgbOf(p.palette[k], m);
        for (int i = 0; i < 3; ++i)
            c[i] += p.materials[k] * m[i];
    }
    double b[3];
    strata::detail::rgbOf(strata::detail::band(p.rock, g.bed), b);
    const double shade = 1 + 0.25 * p.tint + 0.08 * (r.uniform() - 0.5);
    for (int i = 0; i < 3; ++i)
        c[i] = std::clamp(strata::detail::lerp(c[i], b[i], 0.35) * shade, 0.0, 255.0);
    l.tint = genfield::detail::paint(c[0], c[1], c[2]);
    return l;
}

// A solid band of rock where the beds come to the surface.
struct Outcrop
{
    uint64_t id = 0;
    double x = 0, y = 0, z = 0;   // Base centre, embedded below the lowest ground under the footprint.
    double yaw = 0;               // Degrees: the long side, along the outcrop trace of its bed.
    double halfLength = 0, halfWidth = 0, height = 0;
    genfield::PatchId owner;
    Look look;
    bool operator==(const Outcrop&) const = default;
};

// A boulder, ledge, slab, cobble or pebble from #68, with the strata look.
struct Piece
{
    uint64_t id = 0;
    rocks::Shape shape = rocks::Pebble;
    bool solid = false;
    biome::Placed at;
    biome::Body body;     // Meaningful when solid.
    double height = 0;    // Footprint height above the base, cm.
    Look look;
};

struct PatchCover
{
    std::string error;
    genfield::PatchId patch;
    std::vector<Outcrop> outcrops;
    std::vector<Piece> pieces;
    bool ok() const { return error.empty(); }
};

namespace detail
{
inline double outcropReach(const Outcrop& o) { return std::sqrt(o.halfLength * o.halfLength + o.halfWidth * o.halfWidth); }

// Raw outcrops (before overlaps resolve) whose centre lies in `patch`.
inline std::vector<Outcrop> rawOutcrops(const genfield::Field& f, const Ground& g, const StonePreset& p, genfield::PatchId patch)
{
    std::vector<Outcrop> out;
    const genfield::Layer layer{kOutcrops, p.outcropSpacing, 0.02, 0.0, 0.0};
    const genfield::Placement got = genfield::candidates(f, layer, patch);
    for (const genfield::Candidate& c : got.items)
    {
        genfield::Random r{genfield::mix(c.id ^ 0x6F757463ull)}; // Body stream: chance, size and jitter.
        const double roll = r.uniform();
        const double size = 0.75 + 0.5 * r.uniform(), jitter = 10 * (r.uniform() - 0.5);
        const Point at = g.at(c.x, c.y);
        if (at.exposure < p.outcropExposure || roll >= p.outcropChance)
            continue;
        Outcrop o;
        o.id = genfield::mix(c.id ^ 0x5354524Full);
        o.x = c.x, o.y = c.y;
        // The long side follows the outcrop trace: where the bed meets the ground. On a gentle
        // slope that is the strike; on a canyon wall it runs along the wall.
        auto bedAt = [&](double x, double y) { return bedCoordinate(g.design(), g.partsAt(x, y)); };
        const double gx = bedAt(c.x + 20, c.y) - bedAt(c.x - 20, c.y), gy = bedAt(c.x, c.y + 20) - bedAt(c.x, c.y - 20);
        const double trace = gx * gx + gy * gy > 1e-12 ? genfield::dm::atan2(gy, gx) * 180 / strata::detail::kPi + 90 : p.strike;
        o.yaw = trace + jitter;
        o.halfLength = p.outcropLength * size / 2, o.halfWidth = p.outcropWidth * size / 2, o.height = p.outcropHeight * size;
        o.owner = patch;
        // Keep the whole footprint, grown by the clearance, off the track and the keep-out.
        rocks::Stone probe;
        probe.x = o.x, probe.y = o.y;
        probe.footprint = {true, 0, o.halfLength, o.halfWidth, o.yaw, o.height};
        bool clear = true;
        for (const auto& [x, y] : rocks::detail::outline(probe, p.clearance))
        {
            const genfield::Sample q = genfield::sample(f, x, y);
            clear = clear && q.path <= 0.02 && q.exclusion <= 0;
        }
        if (!clear)
            continue;
        double low = genfield::surfaceHeight(f, o.x, o.y);
        for (const auto& [x, y] : rocks::detail::outline(probe, 0))
            low = std::min(low, genfield::surfaceHeight(f, x, y));
        o.z = low - 0.2 * o.height;
        o.look = lookOf(p, at, false, o.id, true);
        out.push_back(o);
    }
    return out;
}
} // namespace detail

// One patch's stone. Outcrops outrank #68's solids: a boulder or ledge overlapping an outcrop is
// dropped, and loose stone under an outcrop goes with it. Decisions read the raw neighbours, never
// the survivors, so the answer never depends on which patch was planned first.
inline PatchCover cover(const genfield::Field& f, const Ground& g, const StonePreset& p, genfield::PatchId patch)
{
    PatchCover out;
    out.patch = patch;
    if (std::string e = validate(p); !e.empty())
        return out.error = e, out;
    // Raw outcrops here and one ring around: an outcrop reaches at most ~2.5 m from its centre.
    std::vector<Outcrop> nearby;
    for (int64_t j = patch.y - 1; j <= patch.y + 1; ++j)
        for (int64_t i = patch.x - 1; i <= patch.x + 1; ++i)
            for (const Outcrop& o : detail::rawOutcrops(f, g, p, {i, j}))
                nearby.push_back(o);
    auto overlap = [](const Outcrop& a, double x, double y, double reach) {
        const double dx = a.x - x, dy = a.y - y, r = detail::outcropReach(a) + reach;
        return dx * dx + dy * dy < r * r;
    };
    std::vector<char> beaten(nearby.size(), 0);
    for (size_t i = 0; i < nearby.size(); ++i)
        for (size_t k = 0; k < nearby.size() && !beaten[i]; ++k)
            beaten[i] = k != i && nearby[k].id < nearby[i].id && overlap(nearby[k], nearby[i].x, nearby[i].y, detail::outcropReach(nearby[i]));
    std::vector<const Outcrop*> standing;
    for (size_t i = 0; i < nearby.size(); ++i)
        if (!beaten[i])
        {
            standing.push_back(&nearby[i]);
            if (nearby[i].owner == patch)
                out.outcrops.push_back(nearby[i]);
        }
    const biome::PatchPlan plan = biome::plan(f, biome::single(p.placement), patch);
    if (!plan.ok())
        return out.error = "placement: " + plan.error, out;
    for (const biome::Batch& b : plan.batches)
    {
        if (b.source != biome::Source::Rocks)
            continue;
        const auto shape = rocks::Shape(b.kind);
        const bool solid = b.layer == biome::Rocks;
        for (const biome::Placed& at : b.items)
        {
            Piece piece;
            piece.id = at.id, piece.shape = shape, piece.solid = solid, piece.at = at;
            piece.height = rocks::kModelled[shape].z * at.scale[2];
            double reach = 0.5 * std::max(rocks::kModelled[shape].x * at.scale[0], rocks::kModelled[shape].y * at.scale[1]);
            if (solid)
            {
                const biome::Solid* s = nullptr;
                for (const biome::Solid& t : plan.solids)
                    if (t.id == at.id)
                        s = &t;
                if (!s)
                    continue;
                piece.body = s->body;
                reach = biome::detail::reach(s->footprint);
            }
            bool under = false;
            for (const Outcrop* o : standing)
                under = under || overlap(*o, at.x, at.y, solid ? reach + 30 : 0);
            if (under)
                continue;
            const Point gp = g.at(at.x, at.y);
            const Parts pp = g.partsAt(at.x, at.y);
            const bool floor = pp.cutDepth > 40 && pp.cutDistance < pp.cutFloorHalf;
            piece.look = lookOf(p, gp, floor, at.id, solid);
            out.pieces.push_back(piece);
        }
    }
    return out;
}

// A digest of everything that collides: outcrop and solid ids, kinds, positions, heights and
// extents. Looks are left out on purpose, so a tint never changes it.
inline uint64_t solidDigest(const std::vector<PatchCover>& covers)
{
    auto bits = [](double v) {
        uint64_t b;
        std::memcpy(&b, &v, sizeof b);
        return b;
    };
    uint64_t h = genfield::mix(0x736F6C6964ull);
    for (const PatchCover& c : covers)
    {
        for (const Outcrop& o : c.outcrops)
            for (double v : {o.x, o.y, o.z, o.yaw, o.halfLength, o.halfWidth, o.height})
                h = genfield::mix(h ^ o.id ^ bits(v));
        for (const Piece& p : c.pieces)
            if (p.solid)
                for (double v : {p.body.x, p.body.y, p.body.z, p.body.yaw, p.body.ex, p.body.ey, p.body.ez})
                    h = genfield::mix(h ^ p.id ^ (uint64_t(p.shape) << 56) ^ (uint64_t(p.body.kind) << 60) ^ bits(v));
    }
    return h;
}

} // namespace strata

GENFIELD_EXACT_END
