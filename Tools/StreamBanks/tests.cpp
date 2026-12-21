// Offline checks for StreamBanks.h. Tools/StreamBanks/build.sh builds and runs them; no engine needed.
// The planet simulation (Features/Planet, not this slice) trips -Wconversion; quiet it here only.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#include "Features/PlanetGround/PlanetGround.h"
#include "Features/GlobeEntry/GlobeEntryFord.h"
#pragma GCC diagnostic pop
#include "Features/StreamBanks/StreamBanks.h"
#include "Features/PineCorridor/PineCorridor.h"
#include <cstdio>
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

genfield::Field testField(uint64_t seed = 73)
{
    genfield::Field f;
    f.seed = seed;
    f.layout.patchesX = 3, f.layout.patchesY = 2;
    return f;
}

stream::Built streamOf(uint64_t seed = 73)
{
    const genfield::Field f = testField(seed);
    stream::Built b = stream::build(f, stream::authored(f));
    if (!b.ok())
        std::printf("  stream refused: %s\n", b.error.c_str());
    return b;
}

std::vector<genfield::PatchId> patches(const genfield::Field& f, bool reversed)
{
    std::vector<genfield::PatchId> out;
    for (int y = 0; y < f.layout.patchesY; ++y)
        for (int x = 0; x < f.layout.patchesX; ++x)
            out.push_back({x, y});
    if (reversed)
        std::reverse(out.begin(), out.end());
    return out;
}

std::vector<banks::PatchBanks> planAll(const stream::Built& b, const banks::Preset& p, bool reversed)
{
    std::vector<banks::PatchBanks> out;
    for (const genfield::PatchId& id : patches(b.field, reversed))
        out.push_back(banks::plan(b, p, id)); // Each call rebuilds the bank stones from scratch.
    if (reversed)
        std::reverse(out.begin(), out.end());
    return out;
}

bool samePlans(const std::vector<banks::PatchBanks>& a, const std::vector<banks::PatchBanks>& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        if (a[i].stones.size() != b[i].stones.size() || !(a[i].cover.batches == b[i].cover.batches) || !(a[i].cover.solids == b[i].cover.solids))
            return false;
        for (size_t k = 0; k < a[i].stones.size(); ++k)
        {
            const rocks::Stone &s = a[i].stones[k], &t = b[i].stones[k];
            if (s.id != t.id || s.x != t.x || s.y != t.y || s.z != t.z || s.yaw != t.yaw || s.shape != t.shape)
                return false;
        }
    }
    return true;
}

void corridorSharesTheBanks()
{
    for (uint64_t seed : {73ull, 5ull, 11ull})
    {
        const auto b = streamOf(seed);
        const auto p = banks::bankPreset();
        const auto stones = banks::bankStones(b, p);
        const auto recipe = banks::reserveBanks(corridor::recipe(*b.ground), b.field.layout, p, stones);
        check(stones.error.empty() && stones.landmark.has_value(), "combined plan has a bank landmark");
        check(biome::validate(recipe).empty(), "combined recipe is valid");
        const auto area = biome::planArea(b.field, recipe, {0, 0}, {2, 1});
        int gate = 0, trees = 0;
        for (const auto& id : patches(b.field, true))
        {
            const auto patch = biome::plan(b.field, recipe, id);
            const auto& expected = area[id.y * 3 + id.x];
            check(patch.solids == expected.solids && patch.batches == expected.batches, "reverse patch loading matches whole corridor");
            for (const auto& batch : patch.batches)
                if (batch.source == biome::Source::Woods && batch.kind == woods::OldFir)
                    gate += int(batch.items.size());
            for (const auto& solid : patch.solids)
            {
                const auto& f = solid.footprint;
                const double radius = biome::detail::reach(f);
                trees += solid.layer == biome::Trees;
                for (const auto& sp : stones.spawns)
                    check(std::hypot(f.x - sp.x, f.y - sp.y) >= p.spawnRadius + radius, "corridor leaves safe starts open");
                for (const auto& rock : stones.stones)
                    if (rock.collision == rocks::Collision::Solid)
                        check(std::hypot(f.x - rock.x, f.y - rock.y) >= radius + rocks::detail::reach(rock.footprint),
                              "corridor solids clear bank stones");
            }
        }
        check(gate == 2 && trees > 2, "the gate and forest survive bank reservations");
    }
}

void streamedRegionalOwnership()
{
    globeentry::Settings settings;
    const auto snapshot = planetground::simulate(settings.seed, settings.depth, settings.step);
    const auto region = globeentry::chooseRegion(snapshot, settings);
    check(region.ok(), "regional fixture chooses a region");
    if (!region.ok())
        return;
    stream::Built built = globeentry::buildFord(region, false, 0);
    check(built.ok() && bool(built.ground), "regional fixture has a ford");
    if (!built.ok() || !built.ground)
        return;
    // The ford construction layout starts at -2 tiles; the streamed field starts at 0.
    built.field = globeentry::fieldWithFord(region, built.ground);
    const auto preset = banks::bankPreset();
    const auto stones = banks::bankStones(built, preset);
    check(stones.error.empty(), "regional banks have a visible landmark");
    std::set<uint64_t> seen;
    bool negative = false, ownerMatches = true;
    for (const auto& stone : stones.stones)
    {
        ownerMatches &= stone.owner == genfield::patchAt(built.field, stone.x, stone.y);
        negative |= stone.owner.x < 0 || stone.owner.y < 0;
        const auto tile = banks::stonesForPatch(stones, stone.owner);
        bool found = false;
        for (const auto& item : tile)
            found |= item.id == stone.id;
        ownerMatches &= found;
        seen.insert(stone.id);
    }
    check(ownerMatches && seen.size() == stones.stones.size(), "regional tiles own every bank stone once using the streamed origin");
    check(negative, "regional bank tiles include negative coordinates");
    auto off = preset;
    off.pebbles = false;
    const auto noPebbles = banks::bankStones(built, off);
    std::set<uint64_t> solids, solidsWithout;
    for (const auto& s : stones.stones)
        if (s.collision == rocks::Collision::Solid)
            solids.insert(s.id);
    for (const auto& s : noPebbles.stones)
        if (s.collision == rocks::Collision::Solid)
            solidsWithout.insert(s.id);
    check(solids == solidsWithout, "regional pebble toggle leaves bank solids unchanged");
}

void ordersAgree()
{
    for (uint64_t seed : {73ull, 5ull, 11ull})
    {
        const stream::Built b = streamOf(seed);
        const auto forward = planAll(b, banks::bankPreset(), false), backward = planAll(b, banks::bankPreset(), true);
        bool ok = true;
        for (const auto& p : forward)
            ok &= p.ok();
        check(ok, "every patch plans");
        check(samePlans(forward, backward), "patches planned in reverse order match, both sides of every bend");
        check(banks::digest(forward) == banks::digest(backward), "the solid digest is the same in either order");
        // Every stone has exactly one owner.
        std::set<uint64_t> ids;
        bool unique = true;
        size_t total = 0;
        for (const auto& p : forward)
            for (const rocks::Stone& s : p.stones)
                unique &= ids.insert(s.id).second, ++total;
        check(unique && total == banks::bankStones(b, banks::bankPreset()).stones.size(), "every bank stone belongs to exactly one patch");
    }
}

std::vector<rocks::Stone> stonesOf(const stream::Built& b, const banks::Preset& p = banks::bankPreset())
{
    return banks::bankStones(b, p).stones;
}

void slabsFollowTheBank()
{
    const stream::Built b = streamOf();
    const banks::Preset p = banks::bankPreset();
    int slabs = 0, along = 0;
    for (const rocks::Stone& s : stonesOf(b))
    {
        if (s.shape != rocks::Slab)
            continue;
        ++slabs;
        const stream::Ground::Section c = b.ground->inspect(s.x, s.y);
        const double bank = genfield::dm::atan2(c.ty, c.tx) * 180 / genfield::dm::kPi;
        double off = std::fmod(std::abs(s.yaw - bank), 180.0);
        off = std::min(off, 180 - off); // A slab's long side has no front.
        along += off <= p.slabJitter + 6; // The nearest section's tangent differs a little from the station's.
    }
    check(slabs >= 8, "the banks hold slabs");
    check(along == slabs, "every slab lies along the bank");
}

void ledgesFitTheSlope()
{
    const stream::Built b = streamOf();
    int ledges = 0, fitted = 0;
    for (const rocks::Stone& s : stonesOf(b))
    {
        if (s.shape != rocks::Ledge)
            continue;
        ++ledges;
        const genfield::Sample q = genfield::sample(b.field, s.x, s.y);
        const double contour = genfield::dm::atan2(q.ny, q.nx) * 180 / genfield::dm::kPi + 90;
        double off = std::fmod(std::abs(s.yaw - contour), 180.0);
        fitted += std::min(off, 180 - off) < 1e-6 && 1 - q.nz > banks::bankPreset().ledgeSteepness;
    }
    std::printf("  seed 73: %d ledges\n", ledges);
    check(ledges >= 2, "steep bank faces hold ledges");
    check(fitted == ledges, "every ledge runs along the contour of a steep enough face");
}

void noSolidInTheWay()
{
    for (uint64_t seed : {73ull, 5ull, 11ull, 29ull})
    {
        const stream::Built b = streamOf(seed);
        const banks::Preset p = banks::bankPreset();
        const banks::BankStones stones = banks::bankStones(b, p);
        check(stones.error.empty(), "the bank stones plan");
        const auto plans = planAll(b, p, false);
        const stream::Ground& g = *b.ground;
        const stream::Design& d = g.design();
        const double r = d.routeOffset();
        const double ax = g.fordX() - g.acrossX() * r, ay = g.fordY() - g.acrossY() * r;
        const double bx = g.fordX() + g.acrossX() * r, by = g.fordY() + g.acrossY() * r;
        bool fordClear = true, spawnsClear = true, approachClear = true, logs = false;
        for (const auto& pb : plans)
            for (const biome::Solid& s : banks::solids(pb))
            {
                const double reach = biome::detail::reach(s.footprint);
                logs |= s.layer == biome::Deadwood;
                // The ford and its landings: the crossing line out to the raised route on both sides.
                fordClear &= banks::detail::toSegment(s.footprint.x, s.footprint.y, ax, ay, bx, by) >= d.trailHalfWidth + reach;
                for (const banks::Spawn& sp : stones.spawns)
                    spawnsClear &= std::sqrt((s.footprint.x - sp.x) * (s.footprint.x - sp.x) + (s.footprint.y - sp.y) * (s.footprint.y - sp.y)) >=
                                   p.spawnRadius;
                // The dry approach: nothing solid on the main trail itself.
                approachClear &= g.trail(s.footprint.x, s.footprint.y) < 0.02 || s.layer != biome::Deadwood;
            }
        check(fordClear, "no log, trunk or ledge stands in the ford or on its landings");
        check(spawnsClear, "no solid inside a safe spawn");
        check(approachClear, "no log on the dry approach");
        if (seed == 73)
            check(logs, "the banks hold deadwood");
    }
}

void cobblesBuriedNothingFloats()
{
    const stream::Built b = streamOf();
    const banks::Preset p = banks::bankPreset();
    int cobbles = 0, buried = 0, grounded = 0, total = 0;
    for (const rocks::Stone& s : stonesOf(b))
    {
        double low = genfield::surfaceHeight(b.field, s.x, s.y);
        for (const auto& [x, y] : rocks::detail::outline(s, 0))
            low = std::min(low, genfield::surfaceHeight(b.field, x, y));
        ++total;
        grounded += s.z <= low + 1e-9;
        if (s.shape == rocks::Cobble)
            ++cobbles, buried += std::abs((low - s.z) - p.cobbleBurial * s.footprint.height) < 1e-6;
    }
    check(cobbles >= 12, "the waterline holds cobbles");
    check(buried == cobbles, "every cobble is buried by cobbleBurial of its height");
    check(grounded == total, "no stone floats: every base is at or below the lowest ground under it");
}

void pebblesNeverMoveSolids()
{
    const stream::Built b = streamOf();
    banks::Preset with = banks::bankPreset(), without = with;
    without.pebbles = false;
    const auto a = planAll(b, with, false), c = planAll(b, without, false);
    check(banks::digest(a) == banks::digest(c), "turning pebbles off leaves solid collision unchanged");
    size_t pa = 0, pc = 0;
    for (const auto& pb : a)
        for (const rocks::Stone& s : pb.stones)
            pa += s.shape == rocks::Pebble;
    for (const auto& pb : c)
        for (const rocks::Stone& s : pb.stones)
            pc += s.shape == rocks::Pebble;
    check(pa > 0 && pc == 0, "the pebble switch removes pebbles");
}

void landmarkInSight()
{
    for (uint64_t seed : {73ull, 5ull, 11ull, 29ull})
    {
        const stream::Built b = streamOf(seed);
        const banks::BankStones stones = banks::bankStones(b, banks::bankPreset());
        check(stones.landmark.has_value(), "a split boulder stands on the far bank");
        if (!stones.landmark)
            continue;
        const rocks::Stone& s = *stones.landmark;
        check(s.shape == rocks::Boulder && s.collision == rocks::Collision::Solid, "the landmark is a solid split boulder");
        check(stones.sightClearance >= 20, "the ground stays below the sightline from the ford");
        // No other bank solid blocks the line to its top.
        const double ex = b.ground->fordX(), ey = b.ground->fordY();
        const double ez = b.ground->inspect(ex, ey).level + banks::bankPreset().eyeHeight, tz = s.z + s.footprint.height;
        bool open = true;
        for (const rocks::Stone& o : stones.stones)
        {
            if (o.id == s.id || o.collision != rocks::Collision::Solid)
                continue;
            for (int i = 1; i < 60; ++i)
            {
                const double t = i / 60.0;
                const double x = ex + (s.x - ex) * t, y = ey + (s.y - ey) * t, z = ez + (tz - ez) * t;
                if (biome::detail::distance(banks::detail::footprintOf(o), x, y) <= 0 && z <= o.z + o.footprint.height)
                    open = false;
            }
        }
        check(open, "no bank solid blocks the landmark from the ford");
        if (seed == 73)
            std::printf("  seed 73: landmark %.0f cm across, sightline at least %.0f cm above the ground\n", 2 * s.footprint.radius,
                        stones.sightClearance);
    }
}

void crossingGravelIsDecorative()
{
    const stream::Built b = streamOf();
    const stream::Ground& g = *b.ground;
    int onCrossing = 0;
    bool decorative = true;
    for (const rocks::Stone& s : stonesOf(b))
        if (g.trail(s.x, s.y) > 0.3 || g.water(s.x, s.y).wet)
        {
            ++onCrossing;
            decorative &= s.shape <= rocks::Slab && s.collision == rocks::Collision::Decorative;
        }
    check(decorative, "every stone on the trail or in the water is decorative gravel without collision");
    std::printf("  seed 73: %d decorative stones on the trail or in the water\n", onCrossing);
}

void invalidRejected()
{
    banks::Preset p = banks::bankPreset();
    check(banks::validate(p).empty(), "the bank preset is valid");
    p.cover = "Jungle";
    check(!banks::validate(p).empty(), "an unknown cover preset is refused");
    p = banks::bankPreset();
    p.cobbleBurial = 0.95;
    check(banks::validate(p).find("cobbleBurial") != std::string::npos, "a cobble buried too deep is refused by name");
    p = banks::bankPreset();
    p.landmarkTo = p.landmarkFrom;
    check(!banks::validate(p).empty(), "an empty landmark range is refused");
    const genfield::Field f = testField();
    stream::Built broken;
    broken.error = "no stream";
    check(!banks::bankStones(broken, banks::bankPreset()).error.empty(), "a refused stream yields an error, not stones");
}

void landmarkKeepOuts()
{
    const auto b = streamOf();
    auto p = banks::bankPreset();
    const auto baseline = banks::bankStones(b, p);
    check(baseline.landmark.has_value(), "baseline has a landmark for keep-out check");
    if (!baseline.landmark)
        return;
    p.keepOuts.push_back({baseline.landmark->x, baseline.landmark->y, 260});
    const auto moved = banks::bankStones(b, p);
    check(!moved.landmark || !biome::detail::overlaps(banks::detail::footprintOf(*moved.landmark),
                                                      {false, p.keepOuts[0].x, p.keepOuts[0].y, p.keepOuts[0].radius, 0, 0, 0}, p.clearance),
          "the landmark moves or the bank plan refuses rather than occupying the keep-out");
    for (const auto& stone : moved.stones)
        if (stone.collision == rocks::Collision::Solid)
            check(!biome::detail::overlaps(banks::detail::footprintOf(stone),
                                          {false, p.keepOuts[0].x, p.keepOuts[0].y, p.keepOuts[0].radius, 0, 0, 0}, p.clearance),
                  "bank solid clears the navigation keep-out");
    const auto recipe = banks::reserveBanks(corridor::recipe(*b.ground), b.field.layout, p, moved);
    const auto it = std::find_if(recipe.overrides.begin(), recipe.overrides.end(), [](const auto& k) { return k.name == "BankKeepOut"; });
    check(it != recipe.overrides.end() && it->u0 == p.keepOuts[0].x - b.field.layout.originX && it->v0 == p.keepOuts[0].y - b.field.layout.originY,
          "cover keep-out uses field-local coordinates");
}

void printCounts()
{
    const stream::Built b = streamOf();
    const auto plans = planAll(b, banks::bankPreset(), false);
    size_t shapes[rocks::ShapeCount] = {}, solidCount = 0, trees = 0, deadwood = 0, grass = 0;
    for (const auto& pb : plans)
    {
        for (const rocks::Stone& s : pb.stones)
            ++shapes[s.shape];
        solidCount += banks::solids(pb).size();
        trees += pb.cover.count(biome::Trees), deadwood += pb.cover.count(biome::Deadwood), grass += pb.cover.count(biome::Grass);
    }
    std::printf("Seed 73, 3 x 2: %zu pebbles, %zu cobbles, %zu slabs, %zu boulders, %zu ledges; cover %zu trees, %zu deadwood, %zu grass; "
                "%zu solids, digest %016llx\n",
                shapes[rocks::Pebble], shapes[rocks::Cobble], shapes[rocks::Slab], shapes[rocks::Boulder], shapes[rocks::Ledge], trees, deadwood,
                grass, solidCount, static_cast<unsigned long long>(banks::digest(plans)));
}
} // namespace

int main()
{
    corridorSharesTheBanks();
    streamedRegionalOwnership();
    ordersAgree();
    slabsFollowTheBank();
    ledgesFitTheSlope();
    noSolidInTheWay();
    cobblesBuriedNothingFloats();
    pebblesNeverMoveSolids();
    landmarkInSight();
    crossingGravelIsDecorative();
    invalidRejected();
    landmarkKeepOuts();
    printCounts();
    if (failures)
    {
        std::printf("%d stream bank checks failed\n", failures);
        return 1;
    }
    std::printf("stream bank tests passed\n");
    return 0;
}
