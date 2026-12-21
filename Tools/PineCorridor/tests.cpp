// Offline tests for the pine corridor (#29). Tools/PineCorridor/build.sh builds and runs them.
// The planet simulation on main has a conversion warning of its own; keep it out of this build.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#include "World.h"
#pragma GCC diagnostic pop
#include "Features/PineCorridor/PineCorridor.h"
#include <cstdio>
#include <map>
#include <set>

namespace
{
int failures = 0;

void check(bool ok, const char* what)
{
    if (!ok)
    {
        ++failures;
        std::printf("FAIL: %s\n", what);
    }
}

genfield::Field field(uint64_t seed = 73)
{
    genfield::Field f;
    f.seed = seed;
    f.layout.patchesX = 3, f.layout.patchesY = 2;
    return f;
}

struct Ride
{
    corridor::Corridor c;
    std::vector<biome::PatchPlan> plans;
};

Ride ride(uint64_t seed = 73, corridor::Design d = {})
{
    Ride r{corridor::build(field(seed), d), {}};
    if (!r.c.ok())
        std::printf("  corridor refused: %s\n", r.c.error.c_str());
    else
        r.plans = corridor::plan(r.c);
    return r;
}

std::vector<biome::Solid> solidsOf(const std::vector<biome::PatchPlan>& plans)
{
    std::vector<biome::Solid> out;
    for (const auto& p : plans)
        out.insert(out.end(), p.solids.begin(), p.solids.end());
    return out;
}

struct Item
{
    biome::Layer layer;
    biome::Source source;
    uint8_t kind;
    biome::Placed at;
};

std::vector<Item> itemsOf(const std::vector<biome::PatchPlan>& plans)
{
    std::vector<Item> out;
    for (const auto& p : plans)
        for (const auto& b : p.batches)
            for (const auto& i : b.items)
                out.push_back({b.layer, b.source, b.kind, i});
    return out;
}

bool isWoods(const Item& i, woods::Kind k) { return i.source == biome::Source::Woods && i.kind == k; }

double localU(const Ride& r, double x) { return x - r.c.stream.field.layout.originX; }

// M01-M09: young, mature and old firs, both broadleaves, grass, flowers, shrubs and reeds.
void allNineAssets()
{
    for (uint64_t seed : {73ull, 5ull, 11ull})
    {
        const Ride r = ride(seed);
        std::set<int> woodsKinds;
        bool grass = false, flowers = false;
        for (const Item& i : itemsOf(r.plans))
        {
            if (i.source == biome::Source::Woods)
                woodsKinds.insert(i.kind);
            grass |= i.layer == biome::Grass;
            flowers |= i.layer == biome::Flowers;
        }
        for (woods::Kind k : {woods::YoungFir, woods::MatureFir, woods::OldFir, woods::RoundBroadleaf, woods::TallBroadleaf, woods::Shrub, woods::Reeds})
            check(woodsKinds.count(k) == 1, "every woodland asset of the inventory appears (M01-M05, M08, M09)");
        check(grass && flowers, "grass tufts and wildflowers appear (M06, M07)");
    }
}

// Two canopy groups, firs before the gap and mixed woods after it, with no trunk in the gap.
void twoCanopyGroups()
{
    for (uint64_t seed : {73ull, 5ull, 11ull})
    {
        const Ride r = ride(seed);
        const corridor::Design& d = r.c.design;
        int before = 0, after = 0, inGap = 0, firsBefore = 0, broadAfter = 0;
        for (const Item& i : itemsOf(r.plans))
        {
            if (i.layer != biome::Trees)
                continue;
            const double u = localU(r, i.at.x);
            const bool broad = isWoods(i, woods::RoundBroadleaf) || isWoods(i, woods::TallBroadleaf);
            if (u < d.gapU - d.gapHalfWidth)
                ++before, firsBefore += !broad;
            else if (u > d.gapU + d.gapHalfWidth)
                ++after, broadAfter += broad;
            else
                ++inGap;
        }
        check(before >= 5 && after >= 5, "both canopy groups hold trees");
        check(inGap == 0, "no tree stands in the forest gap");
        check(firsBefore >= 0.75 * before, "the first group is at least three quarters firs");
        check(broadAfter >= 0.25 * after, "the second group mixes in broadleaves");
    }
}

// The old-fir pair stands at the gate, one either side of the path, both solid.
void oldFirGate()
{
    for (uint64_t seed : {73ull, 5ull, 11ull})
    {
        const Ride r = ride(seed);
        const genfield::Layout& l = r.c.stream.field.layout;
        std::set<uint64_t> solid;
        for (const biome::Solid& s : solidsOf(r.plans))
            solid.insert(s.id);
        int left = 0, right = 0;
        for (const Item& i : itemsOf(r.plans))
            if (isWoods(i, woods::OldFir))
            {
                const double u = localU(r, i.at.x), v = i.at.y - l.originY;
                check(std::abs(u - r.c.design.gateU) < 1, "old firs stand at the gate's U");
                check(solid.count(i.at.id) == 1, "old firs have solid trunks");
                (v < genfield::detail::pathCentre(l, u) ? left : right)++;
            }
        check(left == 1 && right == 1, "one old fir either side of the path");
    }
}

// Each patch planned alone, in reverse order, matches the whole request.
void anyOrder()
{
    const Ride r = ride(73);
    const genfield::Layout& l = r.c.stream.field.layout;
    std::vector<biome::PatchPlan> reversed;
    for (int k = l.patchesX * l.patchesY - 1; k >= 0; --k)
        reversed.push_back(biome::plan(r.c.stream.field, r.c.recipe, {k % l.patchesX, k / l.patchesX}));
    bool same = true;
    for (const biome::PatchPlan& p : reversed)
        for (const biome::PatchPlan& q : r.plans)
            if (p.patch == q.patch)
                same &= p.solids == q.solids && p.batches == q.batches;
    check(same, "patches planned alone in reverse order match the whole corridor");
    // And the carving itself, rebuilt from the same inputs, gives the same solids.
    check(biome::digest(solidsOf(ride(73).plans)) == biome::digest(solidsOf(r.plans)), "a rebuild gives the same solids");
}

// Stream ground may use a different local origin from the unbounded streaming field. Reservations
// and blend/gate locations must remain fixed in world space across that translation.
void regionalTiles()
{
    const Ride r = ride(73);
    genfield::Field shifted = r.c.stream.field;
    shifted.layout.originX += 2000;
    shifted.layout.originY += 2000;
    const biome::Recipe translated = corridor::regionalRecipe(shifted, *r.c.stream.ground, {});
    const biome::Override& before = r.c.recipe.overrides.front();
    const biome::Override& after = translated.overrides.front();
    check(before.u0 + r.c.stream.field.layout.originX == after.u0 + shifted.layout.originX &&
          before.v0 + r.c.stream.field.layout.originY == after.v0 + shifted.layout.originY,
          "regional stream reservation preserves world coordinates");
    check(translated.blendFrom + shifted.layout.originX == r.c.recipe.blendFrom + r.c.stream.field.layout.originX,
          "regional canopy blend preserves world coordinates");
    const biome::PatchPlan first = corridor::planTile(r.c.stream.field, r.c.recipe, {0, 0});
    check(first.ok() && first.solids == r.plans[0].solids && first.batches == r.plans[0].batches,
          "one streamed tile matches the full field plan");
    const biome::PatchPlan negative = corridor::planTile(shifted, translated, {-1, -1});
    check(negative.ok(), "negative tile coordinates are accepted by the streamed planner");
}

// No solid stands in the ford, its landings, the trails, the raised route, the channel or the gap.
void clearancesHold()
{
    for (uint64_t seed : {73ull, 5ull, 11ull, 29ull})
    {
        const Ride r = ride(seed);
        bool clear = true;
        for (const biome::Solid& s : solidsOf(r.plans))
            for (const biome::Override& o : r.c.recipe.overrides)
                if (o.solids)
                    clear &= biome::detail::toSegment(r.c.stream.field, o, s.footprint.x, s.footprint.y) >=
                             o.halfWidth + biome::detail::reach(s.footprint) - 1e-6;
        check(clear, "no solid footprint reaches into a ford, trail, channel or gap clearance");
    }
}

// Only large trunks, rocks and deadwood block; saplings, shrubs, reeds and ground cover never do.
void onlyLargeTrunksBlock()
{
    const Ride r = ride(73);
    std::set<uint64_t> solid;
    bool layers = true, slender = true;
    for (const biome::Solid& s : solidsOf(r.plans))
    {
        solid.insert(s.id);
        layers &= s.layer == biome::Trees || s.layer == biome::Rocks || s.layer == biome::Deadwood;
        if (s.layer == biome::Trees)
            slender &= s.body.kind == biome::Body::Capsule && s.body.ex >= 10;
    }
    check(layers, "only trees, rocks and deadwood are solid");
    check(slender, "every solid tree is a trunk capsule at least 10 cm thick");
    bool soft = true;
    for (const Item& i : itemsOf(r.plans))
        if (isWoods(i, woods::YoungFir) || isWoods(i, woods::Shrub) || isWoods(i, woods::Reeds) || i.layer == biome::Grass ||
            i.layer == biome::Flowers)
            soft &= solid.count(i.at.id) == 0;
    check(soft, "saplings, shrubs, reeds, grass and flowers never block");
}

// Ground cover off: the same trees with the same ids, the same solids.
void groundCoverOff()
{
    const Ride on = ride(73);
    corridor::Corridor off = on.c;
    for (biome::Preset* p : {&off.recipe.from, &*off.recipe.to})
        p->layers[biome::Grass] = p->layers[biome::Flowers] = false;
    const std::vector<biome::PatchPlan> bare = corridor::plan(off);
    check(solidsOf(bare) == solidsOf(on.plans), "turning ground cover off leaves every solid in place");
    std::vector<uint64_t> a, b;
    for (const Item& i : itemsOf(on.plans))
        if (i.layer == biome::Trees)
            a.push_back(i.at.id);
    for (const Item& i : itemsOf(bare))
        if (i.layer == biome::Trees)
            b.push_back(i.at.id);
    check(a == b, "turning ground cover off keeps every tree's id");
    size_t cover = 0;
    for (const Item& i : itemsOf(bare))
        cover += i.layer == biome::Grass || i.layer == biome::Flowers;
    check(cover == 0, "ground cover really is off");
}

// Reeds line the water: a margin within 2 m of its edge, and none in the water anywhere.
void reedMargin()
{
    for (uint64_t seed : {73ull, 5ull, 11ull})
    {
        const Ride r = ride(seed);
        const stream::Ground& g = *r.c.stream.ground;
        int margin = 0, damp = 0;
        bool dry = true;
        double nearest = 1e9;
        for (const Item& i : itemsOf(r.plans))
            if (isWoods(i, woods::Reeds))
            {
                const auto s = g.inspect(i.at.x, i.at.y);
                const double edge = s.distance - s.halfWidth;
                dry &= !g.water(i.at.x, i.at.y).wet && edge >= 0;
                nearest = std::min(nearest, edge);
                (edge <= 200 ? margin : damp)++;
            }
        check(margin >= 8, "at least eight reeds stand in the stream's margin, within 2 m of the water");
        check(dry, "no reed stands in the water");
        if (seed == 73)
            std::printf("  seed 73: %d reeds in the margin (nearest %.0f cm from the water), %d on damp ground elsewhere\n", margin, nearest,
                        damp);
    }
}

void invalidDesignsRefused()
{
    corridor::Design d;
    d.gapU = 200; // Before the gate.
    check(!corridor::build(field(), d).ok(), "a gap before the gate is refused");
    d = {};
    d.reedWetness = 2;
    check(!corridor::build(field(), d).ok(), "a reed wetness above 1 is refused");
    genfield::Field small;
    check(!corridor::build(small).ok(), "the default 2x1 field is refused: the stream needs 3x2");
}

void printCounts()
{
    const Ride r = ride(73);
    size_t layers[biome::LayerCount] = {};
    for (const auto& p : r.plans)
        for (int k = 0; k < biome::LayerCount; ++k)
            layers[k] += p.count(biome::Layer(k));
    std::printf("  seed 73, 3x2:");
    for (int k = 0; k < biome::LayerCount; ++k)
        std::printf(" %s %zu", biome::layerName(biome::Layer(k)), layers[k]);
    const auto solids = solidsOf(r.plans);
    std::printf(", %zu solids, digest %016llx\n", solids.size(), (unsigned long long)biome::digest(solids));
}
} // namespace

int main()
{
    allNineAssets();
    twoCanopyGroups();
    oldFirGate();
    anyOrder();
    regionalTiles();
    clearancesHold();
    onlyLargeTrunksBlock();
    groundCoverOff();
    reedMargin();
    invalidDesignsRefused();
    printCounts();
    if (failures)
    {
        std::printf("%d pine corridor checks failed\n", failures);
        return 1;
    }
    std::printf("pine corridor tests passed\n");
    return 0;
}
