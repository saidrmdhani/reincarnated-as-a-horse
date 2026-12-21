// Offline tests for the biome recipes. They call biome::plan and biome::planArea, the same
// interface the Unreal adapter uses. Build and run with Tools/BiomeRecipes/build.sh.
#include "Features/BiomeRecipes/BiomeRecipes.h"
#include "horsetest.h"
#include <cstdio>
#include <cstdlib>
#include <set>

namespace
{
int failures = 0;

void check(bool ok, const char* what)
{
    if (!ok)
    {
        std::printf("FAIL: %s\n", what);
        ++failures;
    }
}

const biome::Preset kPresets[] = {biome::alpineMeadow(), biome::pineForest(), biome::dryGrassland()};

std::vector<biome::Recipe> recipes(double width)
{
    std::vector<biome::Recipe> out;
    for (const biome::Preset& p : kPresets)
        out.push_back(biome::single(p, {biome::vista()}));
    out.push_back(biome::transect(biome::alpineMeadow(), biome::pineForest(), 0.25 * width, 0.75 * width, {biome::vista()}));
    return out;
}

bool same(const biome::PatchPlan& a, const biome::PatchPlan& b)
{
    if (!(a.patch == b.patch) || a.batches != b.batches || a.solids != b.solids || a.canopy != b.canopy)
        return false;
    for (int l = 0; l < biome::LayerCount; ++l)
        if (!(a.layers[l] == b.layers[l]))
            return false;
    return true;
}

std::vector<biome::PatchPlan> area(const genfield::Field& f, const biome::Recipe& r)
{
    return biome::planArea(f, r, {0, 0}, {f.layout.patchesX - 1, f.layout.patchesY - 1});
}

std::vector<biome::Solid> solidsOf(const std::vector<biome::PatchPlan>& plans)
{
    std::vector<biome::Solid> out;
    for (const auto& p : plans)
        out.insert(out.end(), p.solids.begin(), p.solids.end());
    return out;
}

// Every non-solid piece in the plans, with its layer. Young firs are trees without a solid trunk.
std::vector<std::pair<biome::Layer, biome::Placed>> loose(const std::vector<biome::PatchPlan>& plans)
{
    std::set<uint64_t> solid;
    for (const auto& p : plans)
        for (const auto& s : p.solids)
            solid.insert(s.id);
    std::vector<std::pair<biome::Layer, biome::Placed>> out;
    for (const auto& p : plans)
        for (const auto& b : p.batches)
            for (const auto& i : b.items)
                if (!solid.count(i.id))
                    out.push_back({b.layer, i});
    return out;
}

// Points around a footprint's edge.
std::vector<std::pair<double, double>> outline(const biome::Footprint& fp)
{
    std::vector<std::pair<double, double>> out;
    const double a = fp.yaw * biome::detail::kPi / 180, c = std::cos(a), s = std::sin(a);
    for (int k = 0; k < 16; ++k)
    {
        const double b = k * biome::detail::kPi / 8;
        double u = std::cos(b), v = std::sin(b);
        if (fp.box)
        {
            const double t = std::min(fp.halfLength / std::max(1e-9, std::abs(u)), fp.halfWidth / std::max(1e-9, std::abs(v)));
            u *= t, v *= t;
        }
        else
            u *= fp.radius, v *= fp.radius;
        out.push_back({fp.x + u * c - v * s, fp.y + u * s + v * c});
    }
    return out;
}

double treeSpacing(const biome::Recipe& r) { return std::min(r.from.treeSpacing, r.to ? r.to->treeSpacing : 1e9); }

// One large request equals patches requested one by one, forward and backward, with fresh
// planners or one shared planner.
void ordersAgree()
{
    for (uint64_t seed : {73ull, 911ull})
    {
        genfield::Field f;
        f.seed = seed;
        f.layout.patchesX = 3, f.layout.patchesY = 2;
        for (const biome::Recipe& r : recipes(3000))
        {
            const auto whole = area(f, r);
            biome::Planner backward(f, r);
            for (int k = 5; k >= 0; --k)
            {
                const genfield::PatchId id{k % 3, k / 3};
                check(whole[size_t(k)].ok(), "planned");
                check(same(whole[size_t(k)], biome::plan(f, r, id)), "one patch alone equals the large request");
                check(same(whole[size_t(k)], backward.plan(id)), "patches in reverse order equal the large request");
            }
        }
    }
}

// No two solids overlap anywhere, across joins included, and no id appears twice.
void solidsStayApart()
{
    for (uint64_t seed = 1; seed <= 6; ++seed)
    {
        genfield::Field f;
        f.seed = seed;
        f.layout.patchesX = 3, f.layout.patchesY = 2;
        for (const biome::Recipe& r : recipes(3000))
        {
            const auto plans = area(f, r);
            const auto solids = solidsOf(plans);
            bool apart = true, spaced = true;
            for (size_t i = 0; i < solids.size(); ++i)
                for (size_t k = i + 1; k < solids.size(); ++k)
                {
                    const biome::Solid &a = solids[i], &b = solids[k];
                    apart &= !biome::detail::overlaps(a.footprint, b.footprint, 0);
                    if (a.layer == biome::Trees && b.layer == biome::Trees)
                        spaced &= std::hypot(a.footprint.x - b.footprint.x, a.footprint.y - b.footprint.y) >= treeSpacing(r) - 1e-6;
                }
            check(apart, "no two solid footprints overlap");
            check(spaced, "trunks keep the tree spacing across joins");
            std::set<std::pair<int, uint64_t>> ids;
            bool unique = true;
            for (const auto& p : plans)
                for (const auto& b : p.batches)
                    for (const auto& i : b.items)
                        unique &= ids.insert({int(b.source), i.id}).second;
            check(unique, "no piece appears twice");
            // Nothing loose stands inside a solid, whichever patch owns the solid.
            bool clear = true;
            for (const auto& [layer, i] : loose(plans))
                for (const biome::Solid& s : solids)
                    clear &= biome::detail::distance(s.footprint, i.x, i.y) >= biome::detail::kCoverClearance;
            check(clear, "no grass, stone or shrub inside a solid footprint");
        }
    }
}

// Solid ids name collision components on every peer, so two solids never share one, even inside a
// blend where both presets place a stone or tree from the same cell.
void solidIdsUnique()
{
    const biome::Preset presets[] = {biome::alpineMeadow(), biome::pineForest(), biome::dryGrassland()};
    int dupes = 0;
    for (uint64_t seed = 1; seed <= 40; ++seed)
        if (ht::mine(seed)) // Tools/check shares the 40 seeds out across processes.
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b)
                if (a != b)
                {
                    genfield::Field f;
                    f.seed = seed;
                    f.layout.patchesX = 2, f.layout.patchesY = 2;
                    std::set<uint64_t> ids;
                    for (const biome::Solid& s : solidsOf(area(f, biome::transect(presets[a], presets[b], 200, 1800))))
                        dupes += !ids.insert(s.id).second;
                }
    check(dupes == 0, "no two solids share an id in any transect");
}

// Grass along the join between patches is as dense as anywhere else: no stripe, no missing clumps.
void noBorderStripes()
{
    size_t join = 0, inner = 0;
    for (uint64_t seed = 1; seed <= 24; ++seed)
    {
        genfield::Field f;
        f.seed = seed;
        f.layout.patchesY = 2;
        const auto plans = area(f, biome::single(biome::alpineMeadow()));
        const double jx = f.layout.originX + 1000, y0 = f.layout.originY + 1100, y1 = f.layout.originY + 1900; // Away from the path.
        for (const auto& [layer, i] : loose(plans))
            if (layer == biome::Grass && i.y > y0 && i.y < y1)
            {
                join += std::abs(i.x - jx) < 60;
                inner += std::abs(i.x - (jx - 500)) < 60 || std::abs(i.x - (jx + 500)) < 60;
            }
    }
    const double ratio = double(join) / (double(inner) / 2);
    std::printf("join strip %zu grass, interior strips %.0f on average (ratio %.2f)\n", join, double(inner) / 2, ratio);
    check(ratio > 0.85 && ratio < 1.15, "grass along the join matches the interior");
}

// A rock cluster whose boulder stands just outside the requested patch still drops its gravel
// inside, and the boulder clears the grass on this side.
void clusterOutside()
{
    int found = 0;
    for (uint64_t seed = 1; seed <= 60 && found < 5; ++seed)
    {
        genfield::Field f;
        f.seed = seed;
        const biome::Preset dry = biome::dryGrassland();
        const rocks::PatchStones left = rocks::plan(f, biome::rockPreset(dry), {0, 0}), right = rocks::plan(f, biome::rockPreset(dry), {1, 0});
        const biome::PatchPlan alone = biome::plan(f, biome::single(dry), {1, 0});
        const biome::PatchPlan home = biome::plan(f, biome::single(dry), {0, 0});
        for (const rocks::Stone& big : left.stones)
        {
            if (big.collision != rocks::Collision::Solid || f.layout.originX + 1000 - big.x > 120)
                continue;
            bool standing = false;
            for (const biome::Solid& s : home.solids)
                standing |= s.id == big.id;
            if (!standing)
                continue;
            for (const rocks::Stone& g : right.stones)
            {
                if (g.cluster != big.cluster)
                    continue;
                ++found;
                bool kept = false;
                for (const auto& b : alone.batches)
                    for (const auto& i : b.items)
                        kept |= i.id == g.id;
                const biome::Footprint fp = big.footprint.box ? biome::Footprint{true, big.x, big.y, 0, big.footprint.halfLength, big.footprint.halfWidth, big.footprint.yaw}
                                                             : biome::detail::circle(big.x, big.y, big.footprint.radius);
                const bool covered = biome::detail::distance(fp, g.x, g.y) < biome::detail::kCoverClearance;
                check(kept != covered, "gravel from a cluster across the join is kept unless the boulder covers it");
                bool clear = true;
                for (const auto& [layer, i] : loose({alone}))
                    clear &= biome::detail::distance(fp, i.x, i.y) >= biome::detail::kCoverClearance;
                check(clear, "the neighbour's boulder clears this patch's grass");
                break;
            }
        }
    }
    std::printf("clusters centred outside the requested patch: %d checked\n", found);
    check(found >= 3, "found clusters centred just outside the patch");
}

// Editing flowers, or turning them off, never moves a tree, a stone, grass or any collision.
void flowersMoveNothing()
{
    for (const biome::Preset& base : kPresets)
    {
        genfield::Field f;
        f.layout.patchesY = 2;
        biome::Preset few = base, many = base, none = base;
        few.flowers = 0.2, many.flowers = 2, many.flowerDrift = 0.8, none.layers[biome::Flowers] = false;
        const auto a = area(f, biome::single(few)), b = area(f, biome::single(many)), c = area(f, biome::single(none));
        check(solidsOf(a) == solidsOf(b) && solidsOf(a) == solidsOf(c), "the same solids whatever the flowers");
        auto rest = [](const std::vector<biome::PatchPlan>& plans) {
            std::vector<biome::Batch> out;
            for (const auto& p : plans)
                for (const auto& bt : p.batches)
                    if (bt.layer != biome::Flowers)
                        out.push_back(bt);
            return out;
        };
        check(rest(a) == rest(b) && rest(a) == rest(c), "every batch but flowers is unchanged");
        size_t fewer = 0, more = 0;
        for (const auto& p : a)
            fewer += p.count(biome::Flowers);
        for (const auto& p : b)
            more += p.count(biome::Flowers);
        check(more > fewer, "more flowers when asked");
    }
}

// With any one layer missing, a preset still plans safe ground: nothing solid on the path or in
// the keep-out, nothing overlapping, and the other layers still there.
void missingLayerIsSafe()
{
    genfield::Field f;
    f.layout.patchesY = 2;
    for (const biome::Preset& base : kPresets)
        for (int missing = 0; missing < biome::LayerCount; ++missing)
        {
            biome::Preset p = base;
            p.layers[missing] = false;
            const auto plans = area(f, biome::single(p));
            size_t grass = 0;
            for (const auto& plan : plans)
            {
                check(plan.ok(), "plans with a layer missing");
                check(plan.count(biome::Layer(missing)) == 0, "the missing layer stays empty");
                grass += plan.count(biome::Grass);
            }
            check(missing == biome::Grass || grass > 100, "grass remains");
            const auto solids = solidsOf(plans);
            bool safe = true;
            for (size_t i = 0; i < solids.size(); ++i)
            {
                const biome::Solid& s = solids[i];
                for (const auto& [x, y] : outline(s.footprint))
                {
                    const genfield::Sample q = genfield::sample(f, x, y);
                    if (q.path > 0.02 || q.exclusion > 0)
                        std::printf("  solid %016llx layer %s touches path %.2f exclusion %.2f\n", (unsigned long long)s.id,
                                    biome::layerName(s.layer), q.path, q.exclusion);
                    safe &= q.path <= 0.02 && q.exclusion == 0;
                }
                for (size_t k = i + 1; k < solids.size(); ++k)
                    safe &= !biome::detail::overlaps(s.footprint, solids[k].footprint, 0);
            }
            check(safe, "solids stay off the path and keep-out and apart with a layer missing");
        }
}

// Invalid weights are refused with a reason that names the field.
void invalidWeightsRejected()
{
    genfield::Field f;
    for (const biome::Preset& p : kPresets)
        check(biome::validate(p).empty(), "the three presets are valid");
    auto refuses = [&](biome::Preset p, const char* field) {
        const biome::PatchPlan out = biome::plan(f, biome::single(p), {0, 0});
        const bool named = !out.ok() && out.error.find(field) != std::string::npos;
        if (!named)
            std::printf("  expected an error naming %s, got '%s'\n", field, out.error.c_str());
        check(named, "invalid weight refused with its name");
    };
    biome::Preset p = biome::alpineMeadow();
    p.grass = 3;
    refuses(p, "grass");
    p = biome::alpineMeadow(), p.trees = -0.1;
    refuses(p, "trees");
    p = biome::alpineMeadow(), p.treeSpacing = std::nan("");
    refuses(p, "treeSpacing");
    p = biome::alpineMeadow(), p.boulderShare = 0.7, p.slabShare = 0.5;
    refuses(p, "slabShare");
    p = biome::alpineMeadow(), p.grassSpacing = 4;
    refuses(p, "grassSpacing");
    p = biome::alpineMeadow(), p.minGravel = 9, p.maxGravel = 3;
    refuses(p, "maxGravel");
    std::printf("  e.g. %s\n", biome::validate(p).c_str());
    biome::Recipe r = biome::transect(biome::alpineMeadow(), biome::pineForest(), 900, 400);
    check(!biome::plan(f, r, {0, 0}).ok(), "a backwards transect is refused");
    r = biome::single(biome::alpineMeadow(), {{"Zero", 0, 0, 100, 100, 0}});
    check(!biome::plan(f, r, {0, 0}).ok(), "an override without width is refused");
}

// The authored sightline stays open in every preset and in the blend; without it something stands there.
void overrideKeepsVistaOpen()
{
    genfield::Field f;
    f.layout.patchesY = 2;
    const biome::Override o = biome::vista();
    bool blockedWithout = false;
    for (biome::Recipe r : recipes(2000))
    {
        const auto plans = area(f, r);
        bool open = true;
        for (const biome::Solid& s : solidsOf(plans))
            open &= biome::detail::toSegment(f, o, s.footprint.x, s.footprint.y) >= o.halfWidth + biome::detail::reach(s.footprint);
        for (const auto& [layer, i] : loose(plans))
            if (layer == biome::Trees || layer == biome::Understory)
                open &= biome::detail::toSegment(f, o, i.x, i.y) >= o.halfWidth;
        check(open, "nothing tall stands in the sightline");
        size_t grass = 0;
        for (const auto& [layer, i] : loose(plans))
            grass += layer == biome::Grass && biome::detail::toSegment(f, o, i.x, i.y) < o.halfWidth;
        check(grass > 20, "the sightline keeps its grass");
        r.overrides.clear();
        for (const auto& [layer, i] : loose(area(f, r)))
            blockedWithout |= (layer == biome::Trees || layer == biome::Understory) && biome::detail::toSegment(f, o, i.x, i.y) < o.halfWidth;
        for (const biome::Solid& s : solidsOf(area(f, r)))
            blockedWithout |= biome::detail::toSegment(f, o, s.footprint.x, s.footprint.y) < o.halfWidth;
    }
    check(blockedWithout, "without the override something stands in the sightline");
}

// Along one transect the second preset takes over gradually: trees rise from meadow to forest,
// and the dry grass share rises from meadow to grassland.
void transectChangesGradually()
{
    genfield::Field f;
    f.layout.patchesX = 6, f.layout.patchesY = 2;
    const double from = 1000, to = 5000;
    const auto forest = area(f, biome::transect(biome::alpineMeadow(), biome::pineForest(), from, to));
    // Without sun-cured patches the meadow end is purely lush, so the share shows the blend alone.
    biome::Preset meadow = biome::alpineMeadow();
    meadow.dryPatches = 0;
    const auto dry = area(f, biome::transect(meadow, biome::dryGrassland(), from, to));
    constexpr int bins = 6;
    double trees[bins] = {}, lush[bins] = {}, dried[bins] = {};
    auto bin = [&](double x) { return std::clamp(int((x - f.layout.originX) / 1000), 0, bins - 1); };
    for (const auto& p : forest)
        for (const auto& b : p.batches)
            if (b.layer == biome::Trees || b.layer == biome::Deadwood)
                for (const auto& i : b.items)
                    trees[bin(i.x)] += 1;
    for (const auto& p : dry)
        for (const auto& b : p.batches)
            if (b.layer == biome::Grass)
                for (const auto& i : b.items)
                    (b.variant ? dried : lush)[bin(i.x)] += 1;
    std::printf("transect meadow to forest, trees and deadwood per 10 m band:");
    for (double t : trees)
        std::printf(" %.0f", t);
    std::printf("\ntransect meadow to grassland, dry grass share:");
    bool rising = true;
    double previous = -1;
    for (int k = 0; k < bins; ++k)
    {
        const double share = dried[k] / std::max(1.0, dried[k] + lush[k]);
        std::printf(" %.2f", share);
        rising &= share >= previous - 0.02;
        previous = share;
    }
    std::printf("\n");
    check(rising, "the dry share never falls along the transect");
    check(dried[0] == 0 && lush[bins - 1] == 0, "each end is purely one preset");
    check(trees[0] + trees[1] < trees[2] + trees[3] && trees[2] + trees[3] < trees[4] + trees[5], "trees thicken toward the forest");
}

void printCounts()
{
    genfield::Field f;
    f.layout.patchesY = 2;
    for (const biome::Recipe& r : recipes(2000))
    {
        const auto plans = area(f, r);
        std::printf("%s%s%s, 2x2:", r.from.name.c_str(), r.to ? " to " : "", r.to ? r.to->name.c_str() : "");
        for (int l = 0; l < biome::LayerCount; ++l)
        {
            size_t n = 0;
            for (const auto& p : plans)
                n += p.count(biome::Layer(l));
            std::printf(" %s %zu", biome::layerName(biome::Layer(l)), n);
        }
        std::printf(", %zu solids\n", solidsOf(plans).size());
    }
}
} // namespace

// Registered with horsetest so Tools/check can deal the tests out across processes.
TEST(ordersAgreeTest) { ordersAgree(); }
TEST(solidsStayApartTest) { solidsStayApart(); }
SPLIT_TEST(solidIdsUniqueTest) { solidIdsUnique(); }
TEST(noBorderStripesTest) { noBorderStripes(); }
TEST(clusterOutsideTest) { clusterOutside(); }
TEST(flowersMoveNothingTest) { flowersMoveNothing(); }
TEST(missingLayerIsSafeTest) { missingLayerIsSafe(); }
TEST(invalidWeightsRejectedTest) { invalidWeightsRejected(); }
TEST(overrideKeepsVistaOpenTest) { overrideKeepsVistaOpen(); }
TEST(transectChangesGraduallyTest) { transectChangesGradually(); }
TEST(printCountsTest) { printCounts(); }

int main()
{
    ht::runAll();
    if (failures)
    {
        std::printf("%d biome recipe checks failed\n", failures);
        return 1;
    }
    std::printf("biome recipe tests passed\n");
    return 0;
}
