#pragma once
// AlpinePass cover: what grows and lies on the pass, driven by its ice and temperature history.
// - The pass as a generation field, so RockCover (#65) and Succession (#37, with BiomeRecipes #68
//   and WoodlandCover #66 inside it) plan on it exactly as they do on the test fixture.
// - Treeline, boreal and alpine families and biomes for Succession's registry.
// - Alpine plants (P12) and small ice and snow details (W12, W13, S09) as decorations.
// Plain C++20, see AlpinePass.h.
#include "Features/AlpinePass/AlpineGround.h"
#include "Features/RockCover/RockCover.h"
#include "Features/Succession/Succession.h"

GENFIELD_EXACT_BEGIN

namespace alpine
{

// ---------------------------------------------------------------------------------------------
// The pass as a generation field. Heights and weights use only the long-term geography, so the
// trees and rocks a planner places never move when a spell is added to the ledger.

class FieldGround final : public genfield::Ground
{
public:
    explicit FieldGround(std::shared_ptr<const Pass> pass) : P(std::move(pass)) {}
    double height(double x, double y) const override { return P->inside(x, y) ? P->groundZ(x, y) : P->layout().baseZ; }
    void weights(double x, double y, genfield::Sample& out) const override
    {
        const Layout& l = P->layout();
        if (!P->inside(x, y))
        {
            out.soil = 0, out.wetness = 0, out.path = 0, out.exclusion = 1;
            return;
        }
        const double s = P->sOf(x), w = P->wOf(y);
        const double summer = P->summerAt(x, y);
        const double channel = detail::gauss((w - P->channelW(s)) * l.width / 140);
        const bool lake = P->inLake(s, w) && P->groundZ(x, y) < P->lakeSurface() + 20;
        const double edge = std::min({x - l.originX, l.originX + l.length - x, y - l.originY, l.originY + l.width - y});
        out.soil = detail::clamp01(0.2 + 0.07 * summer);
        out.wetness = detail::clamp01(0.35 + 0.6 * channel + (lake ? 0.5 : 0));
        out.path = P->trackWeight(x, y);
        out.exclusion = lake || channel > 0.5 || P->glacierMask(s, w) > 0.3 || edge < 150 ? 1 : 0;
    }

private:
    std::shared_ptr<const Pass> P;
};

inline genfield::Field fieldOf(std::shared_ptr<const Pass> pass)
{
    genfield::Field f;
    const Layout& l = pass->layout();
    f.seed = pass->seed();
    f.layout.originX = l.originX, f.layout.originY = l.originY;
    f.layout.patchSize = l.tile;
    f.layout.patchesX = int(std::lround(l.length / l.tile)), f.layout.patchesY = int(std::lround(l.width / l.tile));
    f.layout.cell = 50, f.layout.baseZ = l.baseZ, f.layout.runout = 0;
    f.ground = std::make_shared<FieldGround>(std::move(pass));
    return f;
}

// ---------------------------------------------------------------------------------------------
// Rocks (#65). The ice history picks the preset per patch: forest banks below the moraine,
// boulders on it, and scoured ledges where the old glacier ran.

inline rocks::Preset rockPresetFor(const Pass& p, genfield::PatchId patch)
{
    const double s = (double(patch.x) + 0.5) * p.layout().tile / p.layout().length;
    rocks::Preset r = rocks::bank();
    if (std::abs(s - p.moraineS()) < 0.06)
    {
        r.name = "Moraine";
        r.clusterChance = 0.9, r.boulderShare = 0.7, r.slabShare = 0.15, r.minGravel = 8, r.maxGravel = 16;
    }
    else if (s > p.moraineS())
    {
        r.name = "Scoured";
        r.anchorSpacing = 320, r.clusterChance = 0.8, r.ledgeSlope = 0.02, r.boulderShare = 0.2, r.slabShare = 0.5, r.minGravel = 2, r.maxGravel = 6;
    }
    else
        r.name = "ForestBank";
    // Keep every turn of the track clear.
    for (size_t i = 1; i + 1 < p.route().size(); ++i)
        r.protect.push_back({p.route()[i].x, p.route()[i].y, p.layout().turnRadius + 60});
    return r;
}

struct Rocks
{
    std::string error;
    std::vector<rocks::Stone> stones;
    bool ok() const { return error.empty(); }
    size_t buried = 0; // Stones under the snow, left out until it thaws. Solid ones never stay hidden.
};

inline double stoneTop(const rocks::Stone& s) { return s.z + rocks::kModelled[s.shape].z * s.scale[2]; }

inline Rocks planRocks(const Pass& p, const genfield::Field& f)
{
    Rocks out;
    for (int64_t j = 0; j < f.layout.patchesY; ++j)
        for (int64_t i = 0; i < f.layout.patchesX; ++i)
        {
            const genfield::PatchId patch{i, j};
            const rocks::PatchStones ps = rocks::plan(f, rockPresetFor(p, patch), patch);
            if (!ps.ok())
                return out.error = ps.error, out;
            for (const rocks::Stone& s : ps.stones)
            {
                const Spot o = p.at(s.x, s.y);
                // Snow and ice never cover a blocking stone: one whose top is not well clear of the
                // surface waits under the snow, with its collision, until a thaw shows it.
                const double clearance = rocks::collisionOf(s.shape) == rocks::Collision::Solid ? 30 : 2;
                if (stoneTop(s) < o.surface + clearance || o.traverse != Traverse::Walk)
                {
                    ++out.buried;
                    continue;
                }
                out.stones.push_back(s);
            }
        }
    return out;
}

// ---------------------------------------------------------------------------------------------
// Succession (#37): treeline, boreal and alpine families and biomes.

inline std::vector<succession::Family> alpineFamilies()
{
    using G = succession::Group;
    using C = succession::CrownForm;
    using T = succession::TrunkForm;
    using R = succession::RootForm;
    // name, group, crown, trunk, roots, tiers, angle, crownRatio, height, wetOpt, wetWidth, drought, shade, flood, resprout, life, deciduous
    return {
        {"BorealSpruce", G::Conifer, C::Spruce, T::Tapered, R::Exposed, 6, 72, 0.17, 900, 0.55, 0.35, 0.5, 0.8, 0.2, 0.0, 520, false},
        {"Krummholz", G::Conifer, C::BentTreeline, T::Leaning, R::Exposed, 2, 85, 0.45, 240, 0.45, 0.4, 0.6, 0.3, 0.05, 0.2, 600, false},
        {"DwarfBirch", G::Broadleaf, C::Slender, T::Twisted, R::Hidden, 2, 40, 0.35, 280, 0.6, 0.35, 0.5, 0.3, 0.4, 0.6, 240, true},
    };
}

// Warmth for Succession's habitat from the warm-season temperature: 10 °C is the temperate 0.45.
inline double warmthOf(double summer) { return detail::clamp01(0.45 + (summer - 10) * 0.03); }

inline std::vector<succession::Biome> alpineBiomes()
{
    auto preset = [](const char* name, double trees, double spacing, double grass, double flowers, double understory) {
        biome::Preset p;
        p.name = name;
        p.trees = trees, p.treeSpacing = spacing, p.grass = grass, p.flowers = flowers, p.understory = understory;
        p.broadleaf = 0.5, p.clearings = 0.25, p.deadwood = 0.5, p.rocks = 0.6;
        return p;
    };
    std::vector<succession::Biome> b = {
        {"IceCap", "B18", preset("IceCap", 0, 600, 0, 0, 0), {{"Krummholz", 1}}},
        {"Tundra", "B17", preset("Tundra", 0.02, 600, 0.35, 0.2, 0.2), {{"Krummholz", 1}}},
        {"HighMeadow", "B16", preset("HighMeadow", 0.12, 450, 0.9, 1.2, 0.4), {{"Krummholz", 2}, {"DwarfBirch", 1}}},
        {"BorealForest", "B15", preset("BorealForest", 0.75, 330, 0.5, 0.3, 0.8), {{"BorealSpruce", 3}, {"Larch", 1}, {"Fir", 1}, {"DwarfBirch", 0.5}}},
    };
    b[0].maxWarmth = 0.06;
    b[1].minWarmth = 0.06, b[1].maxWarmth = 0.17;
    b[2].minWarmth = 0.17, b[2].maxWarmth = 0.27;
    b[3].minWarmth = 0.27, b[3].maxWarmth = 0.42;
    return b;
}

// Adds the families and biomes through Succession's sibling API. Every peer calls it once.
inline void registerWith(succession::Registry& r)
{
    for (succession::Family& f : alpineFamilies())
        r.addFamily(std::move(f));
    for (succession::Biome& b : alpineBiomes())
        r.addBiome(std::move(b));
}

// The registry the pass grows from: the shared one with the alpine biomes classified first, so a
// cold habitat never falls into a stock biome that ignores warmth.
inline succession::Registry passRegistry(const succession::Registry& shared)
{
    succession::Registry r = shared;
    registerWith(r);
    std::stable_partition(r.biomes.begin(), r.biomes.end(), [](const succession::Biome& b) {
        for (const succession::Biome& a : alpineBiomes())
            if (a.name == b.name)
                return true;
        return false;
    });
    return r;
}

inline succession::Settings passSettings(std::shared_ptr<const Pass> pass)
{
    succession::Settings s;
    s.fieldWeight = 0.3;
    s.overrides = {};
    s.habitat = [pass](double x, double y, succession::Habitat& h) {
        const double summer = pass->summerAt(x, y);
        h.warmth = warmthOf(summer);
        // Cold ground stays open: frost heave, wind and a short season.
        h.openness = detail::clamp01(0.3 + 0.05 * (6 - summer));
    };
    return s;
}

// Track weight above which nothing from the woods stands: about 3.7 m from the centre line.
inline constexpr double kWoodsTrackClear = 0.1;

struct Woods
{
    std::string error;
    std::vector<succession::PatchLife> lives;
    uint64_t registry = 0;
};

inline Woods growWoods(std::shared_ptr<const Pass> pass, const genfield::Field& f, const succession::Registry& shared, uint32_t seasons = 8)
{
    Woods out;
    succession::Ledger ledger;
    ledger.seed = pass->seed();
    ledger.season = seasons;
    const succession::Registry reg = passRegistry(shared);
    out.registry = reg.digest();
    succession::Grower g(f, reg, passSettings(pass), ledger);
    for (int64_t j = 0; j < f.layout.patchesY; ++j)
        for (int64_t i = 0; i < f.layout.patchesX; ++i)
        {
            succession::PatchLife life = g.grow({i, j});
            if (!life.ok())
                return out.error = life.error, out;
            // Succession recruits do not read exclusion: nothing grows on the glacier's long-term
            // footprint, in the lake or in the outlet. Nor on the track or its shoulders, where a
            // trunk would stop the horse and grass would hide the hooves.
            auto excluded = [&](double x, double y) { return genfield::sample(f, x, y).exclusion > 0.5 || pass->trackWeight(x, y) > kWoodsTrackClear; };
            std::erase_if(life.trees, [&](const succession::Tree& t) { return excluded(t.x, t.y); });
            std::erase_if(life.cover, [&](const succession::Cover& c) { return excluded(c.x, c.y); });
            std::erase_if(life.solids, [&](const biome::Solid& s) { return excluded(s.footprint.x, s.footprint.y); });
            for (succession::Batch& b : life.batches)
                std::erase_if(b.items, [&](const biome::Placed& q) { return excluded(q.x, q.y); });
            out.lives.push_back(std::move(life));
        }
    return out;
}

// ---------------------------------------------------------------------------------------------
// Decorations: drawn, never collided with, never taller than a hoof can step over unless they
// stand where no rider goes (cornices on the far crest).

enum class Deco : uint8_t { Cushion, DwarfShrub, Heath, Lichen, AlpineFlower, Floe, Icicle, Cornice, MeltRill, ThawCrack, Count };

inline const char* decoName(Deco d)
{
    static const char* names[] = {"Cushion", "DwarfShrub", "Heath", "Lichen", "AlpineFlower", "Floe", "Icicle", "Cornice", "MeltRill", "ThawCrack"};
    return d < Deco::Count ? names[size_t(d)] : "?";
}

struct DecoItem
{
    Deco kind = Deco::Cushion;
    uint64_t id = 0;
    double x = 0, y = 0, z = 0, yaw = 0, size = 1;
    bool operator==(const DecoItem&) const = default;
};

inline constexpr uint32_t kPlantLayer = genfield::layerId("AlpinePass.Plants");

inline std::vector<DecoItem> decorations(const Pass& p, const genfield::Field& f)
{
    std::vector<DecoItem> out;
    const Ice& ice = p.ice();
    // P12 alpine plants, only where the snow has gone.
    for (int64_t j = 0; j < f.layout.patchesY; ++j)
        for (int64_t i = 0; i < f.layout.patchesX; ++i)
            for (const genfield::Candidate& c : genfield::candidates(f, {kPlantLayer, 90, 0.2, 0.5, 0.6}, {i, j}).items)
            {
                const Spot o = p.at(c.x, c.y);
                if (o.snow > 0 || o.traverse != Traverse::Walk || o.kind == Kind::Track || o.kind == Kind::SnowTrack)
                    continue;
                const double roll = genfield::unit(genfield::mix(c.id ^ 0x91A7ull));
                Deco d;
                if (o.kind == Kind::Rock || o.summer < 0.5)
                    d = Deco::Lichen;
                else if (o.summer < 3)
                    d = roll < 0.6 ? Deco::Cushion : Deco::Lichen;
                else if (o.summer < 6)
                    d = c.at.wetness > 0.5 && roll < 0.5 ? Deco::AlpineFlower : roll < 0.7 ? Deco::Heath : Deco::DwarfShrub;
                else if (roll < 0.25)
                    d = Deco::Heath;
                else
                    continue;
                out.push_back({d, c.id, c.x, c.y, o.surface, 360 * roll, 0.7 + 0.6 * genfield::unit(genfield::mix(c.id ^ 0x51ull))});
            }
    const Layout& l = p.layout();
    // W12 broken floes on the lake while it is open but still cold.
    if (ice.lakeIce < 0.5 && ice.lakeTemperature < 4)
        for (int k = 0; k < 8; ++k)
        {
            const double x = p.xOf(p.lakeS() + 0.05 * (detail::unitHash(p.seed(), k, 0, 0xF1) - 0.5));
            const double y = p.yOf(p.centre(p.lakeS()) - 0.07 + 0.12 * (detail::unitHash(p.seed(), k, 1, 0xF1) - 0.5));
            const Spot o = p.at(x, y);
            if (o.kind == Kind::Lake)
                out.push_back({Deco::Floe, genfield::mix(0xF10Eull ^ uint64_t(k)), x, y, o.water, 360 * detail::unitHash(p.seed(), k, 2, 0xF1),
                               0.6 + 0.8 * detail::unitHash(p.seed(), k, 3, 0xF1)});
        }
    // W12 icicle skirts along the top edges of ice blocks and seracs while it freezes.
    for (const Solid& s : p.solids())
        if ((s.kind == SolidKind::Serac || s.kind == SolidKind::BlueIceBlock) && p.at(s.x, s.y).temperature < 0)
            out.push_back({Deco::Icicle, genfield::mix(s.id ^ 0x1C1Eull), s.x, s.y, s.z + s.hz, s.yaw, s.hy});
    // S09 cornices on the far crest, beyond any track, and melt rills on thawing snow.
    for (double s = 0.55; s < 0.99; s += 0.02)
    {
        const double x = p.xOf(s), y = p.yOf(0.03);
        const Spot o = p.at(x, y);
        if (o.snow > 20)
            out.push_back({Deco::Cornice, genfield::mix(0xC0411Cull ^ uint64_t(std::llround(s * 1000))), x, y, o.surface, 0, o.snow / 60});
    }
    for (double y = l.originY + 150; y < l.originY + l.width; y += 300)
        for (double x = l.originX + 150; x < l.originX + l.length; x += 300)
        {
            const Spot o = p.at(x, y);
            if (o.snow > 4 && o.snow < 60 && o.temperature > 0 && o.track < 0.1 && o.traverse == Traverse::Walk)
                out.push_back({Deco::MeltRill, genfield::mix(0x4177ull ^ uint64_t(std::llround(x)) ^ (uint64_t(std::llround(y)) << 20)), x, y, o.surface, 0, 1});
            // W13 thaw cracks on lake ice in a warm spell.
            if ((o.kind == Kind::FrozenPond || o.kind == Kind::ShoreIce) && ice.lakeTemperature > 0)
                out.push_back({Deco::ThawCrack, genfield::mix(0x7C4Aull ^ uint64_t(std::llround(x)) ^ (uint64_t(std::llround(y)) << 20)), x, y, o.surface, 0, 1});
        }
    return out;
}

// The low-poly triangles of one decoration, in world coordinates, appended to a mesh.
inline void appendDeco(Mesh& m, const DecoItem& d)
{
    const double r = d.yaw * genfield::dm::kPi / 180, cs = genfield::dm::cos(r), sn = genfield::dm::sin(r);
    auto at = [&](double lx, double ly, double lz) { return Point{d.x + (lx * cs - ly * sn) * d.size, d.y + (lx * sn + ly * cs) * d.size, d.z + lz * d.size}; };
    auto tri = [&](Point a, Point b, Point c, uint32_t hex) {
        m.positions.push_back(a), m.positions.push_back(b), m.positions.push_back(c);
        m.colours.push_back(genfield::detail::hex(hex));
        m.kinds.push_back(Kind::Count);
    };
    // A faceted dome of n sides, radius rad and height h, with a lifted centre.
    auto dome = [&](int n, double rad, double h, uint32_t side, uint32_t top, double lift = 0) {
        for (int k = 0; k < n; ++k)
        {
            const double a0 = 2 * genfield::dm::kPi * k / n, a1 = 2 * genfield::dm::kPi * (k + 1) / n;
            const Point b0 = at(rad * genfield::dm::cos(a0), rad * genfield::dm::sin(a0), lift), b1 = at(rad * genfield::dm::cos(a1), rad * genfield::dm::sin(a1), lift);
            const Point m0 = at(rad * 0.6 * genfield::dm::cos(a0), rad * 0.6 * genfield::dm::sin(a0), lift + h * 0.7),
                        m1 = at(rad * 0.6 * genfield::dm::cos(a1), rad * 0.6 * genfield::dm::sin(a1), lift + h * 0.7);
            tri(b0, m1, b1, side), tri(b0, m0, m1, side), tri(m0, at(0, 0, lift + h), m1, top);
        }
    };
    switch (d.kind)
    {
    case Deco::Cushion: dome(6, 14, 8, 0x6F8A3C, 0x8FA94A); break;
    case Deco::DwarfShrub: dome(5, 16, 22, 0x4E5E2E, 0x6B7A35); break;
    case Deco::Heath: dome(6, 18, 10, 0x6A4A5C, 0x8C5F7A); break;
    case Deco::Lichen: dome(5, 16, 1.5, 0xB8A55A, 0xC9B66A); break;
    case Deco::AlpineFlower:
        tri(at(-1, 0, 0), at(1, 0, 0), at(0, 0, 16), 0x5E7A3A);
        dome(5, 5, 3, 0xE8E0F4, 0x7F6FD0, 15);
        break;
    case Deco::Floe: dome(5, 60, 6, 0xCFE6F0, 0xE8F4FA); break;
    case Deco::Icicle:
        for (int k = 0; k < 6; ++k)
        {
            // Just outside the block's +Y face (size is its half-depth), facing out.
            const double lx = 0.8 * (-1 + 2 * (k + 0.5) / 6);
            tri(at(lx + 0.06, 1.05, 0), at(lx - 0.06, 1.05, 0), at(lx, 1.05, -0.35 - 0.2 * (k % 2)), 0xDDF2FB);
        }
        break;
    case Deco::Cornice:
        tri(at(-60, 0, 0), at(60, 0, 0), at(0, -70, 30), 0xF6F9FD);
        tri(at(-60, 0, 0), at(0, -70, 30), at(-40, -50, -10), 0xE7EEF6);
        tri(at(60, 0, 0), at(40, -50, -10), at(0, -70, 30), 0xE7EEF6);
        break;
    case Deco::MeltRill:
        tri(at(-6, -90, 1), at(0, 90, 1), at(6, -90, 1), 0x9DB6C4);
        break;
    case Deco::ThawCrack:
        tri(at(-2, -70, 0.6), at(0, 70, 0.6), at(2, -70, 0.6), 0x3D5F72);
        tri(at(0, 10, 0.6), at(45, 40, 0.6), at(4, 8, 0.6), 0x3D5F72);
        break;
    default: break;
    }
}

} // namespace alpine

GENFIELD_EXACT_END
