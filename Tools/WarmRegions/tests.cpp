// Offline tests for warm regions. They call the same warm::Ride, WarmGround, Succession registry
// and planner the Unreal adapter runs. Build and run with Tools/WarmRegions/build.sh. Each test
// names the bug it would catch.
#include "Features/WarmRegions/WarmRegions.h"
#include <cstdio>
#include <map>
#include <set>

namespace
{
int failures = 0;

void expect(bool ok, const char* what)
{
    if (!ok)
    {
        std::printf("  FAILED: %s\n", what);
        ++failures;
    }
}

const planetground::Snapshot& planet73()
{
    static const planetground::Snapshot s = planetground::simulate(73, 4, 240);
    return s;
}

genfield::Field fieldOf(int px, int py, uint64_t seed = 73)
{
    genfield::Field f;
    f.seed = seed;
    f.layout.patchesX = px, f.layout.patchesY = py;
    return f;
}

struct Grown
{
    std::shared_ptr<const warm::Ride> ride;
    genfield::Field field;
    succession::Registry reg;
    std::vector<succession::PatchLife> lives;
    std::vector<warm::PatchWarm> plans;
};

// Grows a ride through Succession and plans this slice's forms, patches in the given order.
Grown grow(std::shared_ptr<const warm::Ride> ride, uint32_t season = 8, bool reverse = false, const std::vector<warm::WarmPreset>& presets = warm::warmPresets())
{
    Grown g;
    g.ride = ride;
    g.field = warm::warmField(ride);
    g.reg = succession::stock();
    warm::registerWith(g.reg, presets);
    succession::Settings set = succession::route();
    warm::applyTo(set, ride);
    succession::Ledger ledger;
    ledger.seed = g.field.seed;
    ledger.advance(season);
    succession::Grower grower(g.field, g.reg, set, ledger);
    const genfield::Layout& l = g.field.layout;
    std::vector<genfield::PatchId> order;
    for (int64_t y = 0; y < l.patchesY; ++y)
        for (int64_t x = 0; x < l.patchesX; ++x)
            order.push_back({x, y});
    if (reverse)
        std::reverse(order.begin(), order.end());
    for (genfield::PatchId p : order)
        g.lives.push_back(grower.grow(p));
    for (genfield::PatchId p : order)
        g.plans.push_back(warm::plan(g.field, *ride, p, g.lives, season));
    auto byPatch = [](const auto& a, const auto& b) { return a.patch.y != b.patch.y ? a.patch.y < b.patch.y : a.patch.x < b.patch.x; };
    std::sort(g.lives.begin(), g.lives.end(), byPatch);
    std::sort(g.plans.begin(), g.plans.end(), byPatch);
    return g;
}

std::shared_ptr<const warm::Ride> planetRide(int px = 6, int py = 1)
{
    const warm::PlanetRide pr = warm::ridePlanet(*planet73().world, fieldOf(px, py));
    if (!pr.ok())
        std::printf("  planet ride: %s\n", pr.error.c_str());
    return pr.ride;
}

warm::Climate climate(double rain, double sat, double warmth, double sand, double basin = 0, double spring = 0, double pop = 0.8, double karst = 0)
{
    warm::Climate c;
    c.rain = rain, c.saturation = sat, c.warmth = warmth, c.sand = sand, c.basin = basin, c.spring = spring, c.population = pop, c.karst = karst;
    c.relief = 0.1;
    return c;
}

// An authored rain shadow: wet windward forest, then dry scrub, sparse grass, bare dunes and a
// closed, seasonally wet pan.
std::vector<warm::Climate> shadowStations()
{
    return {climate(1.0, 1.0, 0.85, 0.0), climate(0.2, 0.3, 0.85, 0.05), climate(0.12, 0.2, 0.9, 0.2),
            climate(0.06, 0.1, 0.95, 0.75), climate(0.08, 0.5, 0.95, 0.1, 1.0, 0.0)};
}

bool tropical(const std::string& name) { return name == "EmergentTree" || name == "LayeredCanopy" || name == "TreeFern"; }
bool arid(const std::string& name) { return name == "FlatTopThorn" || name == "SwollenTrunk" || name == "ColumnCactus"; }

// ---------------------------------------------------------------------------------------------

// Bug: the transect follows the wind backwards, or ignores the crest, so the "rain shadow" is wet
// on its lee or the windward slope is dry.
void testPlanetRainShadow()
{
    std::printf("planet rain shadow\n");
    const warm::Shadow s = warm::findRainShadow(*planet73().world);
    expect(s.ok(), "seed 73 has a warm rain shadow");
    if (!s.ok())
        return;
    const auto& w = *planet73().world;
    double crestH = w.cells[size_t(s.cells[size_t(s.crest)])].h;
    for (int c : s.cells)
        expect(w.cells[size_t(c)].h <= crestH, "the crest is the highest station");
    for (int k = 0; k < s.crest; ++k)
        expect(warm::windNext(w, s.cells[size_t(k)]) == s.cells[size_t(k + 1)], "windward stations are joined by the planet's own wind");
    for (size_t k = size_t(s.crest) + 1; k < s.cells.size(); ++k)
    {
        expect(w.cells[size_t(s.cells[k])].h < w.cells[size_t(s.cells[k - 1])].h, "the lee descends");
        expect(warm::readCell(w, s.cells[k]).climate.rain < warm::readCell(w, s.cells[0]).climate.rain, "the lee is drier than the windward start");
    }
    expect(warm::readCell(w, s.cells[0]).climate.rain >= 0.6, "the windward start is wet");
    const auto ride = planetRide();
    std::vector<warm::Region> regions;
    for (int64_t x = 0; x < 6; ++x)
        regions.push_back(ride->patchRegion(x));
    expect(regions.front() == warm::Region::Rainforest || regions.front() == warm::Region::CloudForest, "the ride starts in forest");
    expect(regions.back() == warm::Region::Oasis || regions.back() == warm::Region::SaltBasin, "the ride ends at the drainage end");
    bool dunes = false, stone = false;
    for (warm::Region r : regions)
        dunes |= r == warm::Region::DuneDesert, stone |= r == warm::Region::StoneDesert || r == warm::Region::Badlands;
    expect(dunes && stone, "the lee crosses stone desert and dune desert");
    const warm::PlanetRide again = warm::ridePlanet(*planet73().world, fieldOf(6, 1));
    expect(again.ok() && again.ride->digest() == ride->digest(), "the same snapshot gives the same ride");
}

// Bug: cover changes in steps at patch borders, or the lee shows no difference between scrub,
// grass, dunes and pan.
void testGradualCover()
{
    std::printf("gradual cover over the rain shadow\n");
    for (int which = 0; which < 2; ++which)
    {
        const genfield::Field base = fieldOf(which ? 5 : 6, 1);
        const auto ride = which ? warm::Ride::make(base, warm::profileFromStations(shadowStations(), base.layout)) : planetRide();
        const Grown g = grow(ride, 8);
        // Continuous: the density and sand of the forms layer change smoothly along U, across borders.
        const genfield::Layout& l = g.field.layout;
        double worstDensity = 0, worstSand = 0;
        for (double u = 0; u + 50 <= genfield::detail::width(l); u += 50)
        {
            const double xa = l.originX + u, xb = xa + 50;
            const double da = warm::formDensity(ride->climate(xa), 0, 0), db = warm::formDensity(ride->climate(xb), 0, 0);
            worstDensity = std::max(worstDensity, std::abs(da - db));
            worstSand = std::max(worstSand, std::abs(ride->climate(xa).sand - ride->climate(xb).sand));
        }
        std::printf("  %s: largest step per 50 cm: density %.3f, sand %.3f\n", which ? "authored" : "planet", worstDensity, worstSand);
        expect(worstDensity < 0.1, "plant density changes by under 0.1 per 50 cm (a patch-sized step would be 0.3 or more)");
        expect(worstSand < 0.12, "sand supply changes by under 0.12 per 50 cm");
        // The four states of the lee.
        int scrub = -1, grass = -1, bare = -1, pan = -1;
        for (size_t i = 0; i < g.plans.size(); ++i)
        {
            const warm::PatchWarm& p = g.plans[i];
            const succession::PatchLife& life = g.lives[i];
            const size_t shrubs = p.count(warm::Form::ThornScrub) + p.count(warm::Form::SpikyShrub) + p.count(warm::Form::PaddleSucculent);
            const bool dry = p.region == warm::Region::StoneDesert || p.region == warm::Region::Savanna || p.region == warm::Region::Badlands;
            std::printf("  patch %lld %-12s forms %3zu (shrubs %2zu) cover %3zu sand %3.0f%% pan %zu wet %d\n", (long long)p.patch.x, warm::regionName(p.region),
                        p.forms.size(), shrubs, life.cover.size(), 100 * p.sand, p.pans.size(), p.panWet);
            if (dry && shrubs * 3 >= p.forms.size() && shrubs >= 4 && scrub < 0)
                scrub = int(i);
            if (dry && life.cover.size() < 120 && grass < 0)
                grass = int(i);
            if (p.sand >= 0.6 && p.forms.size() + life.cover.size() < 30)
                bare = int(i);
            if (!p.pans.empty())
                pan = int(i);
        }
        expect(scrub >= 0, "a patch of dry scrub");
        expect(grass >= 0, "a patch of sparse grass");
        expect(bare >= 0, "a patch of bare dunes");
        expect(pan >= 0, "a patch with a pan");
        if (which == 1)
            expect(scrub < bare && bare < pan, "scrub, then dunes, then the pan, in the order of the shadow");
        if (pan >= 0)
        {
            // Wet in the rainy quarters, a dry crust in the dry ones.
            const Grown dry = grow(ride, 9);
            expect(g.plans[size_t(pan)].panWet, "the pan holds water in season 8 (spring)");
            expect(!dry.plans[size_t(pan)].panWet, "the pan is a dry crust in season 9 (summer)");
            expect(g.plans[size_t(pan)].pans == dry.plans[size_t(pan)].pans, "the pan stays where it is between seasons");
        }
        // Bare dunes are the least vegetated patch of the ride.
        if (bare >= 0)
            for (size_t i = 0; i < g.plans.size(); ++i)
                if (int(i) != bare)
                    expect(g.plans[i].forms.size() + g.lives[i].cover.size() >= g.plans[size_t(bare)].forms.size() + g.lives[size_t(bare)].cover.size(),
                           "the bare dunes carry the least cover");
    }
}

// Bug: a decorative pool on a dry site, a spring nobody can find, or an oasis without water.
void testSpring()
{
    std::printf("springs and pools\n");
    const auto ride = planetRide();
    const Grown g = grow(ride);
    expect(ride->springs().size() == 1, "the planet ride has exactly one spring");
    for (const warm::Spring& s : ride->springs())
    {
        expect(ride->climate(s.x).spring >= 0.5, "the spring stands where the planet's groundwater surfaces");
        // The split rock is beside the pool, the crack pointing at it.
        bool rock = false;
        for (const warm::SplitRock& k : ride->splitRocks())
            rock |= std::sqrt((k.x - s.x) * (k.x - s.x) + (k.y - s.y) * (k.y - s.y)) < s.pool + 250;
        expect(rock, "a split rock stands within 2.5 m of the pool's edge");
        // Foliage gathers towards the water: more forms per area in each nearer ring.
        int rings[3] = {0, 0, 0};
        for (const warm::PatchWarm& p : g.plans)
            for (const warm::FormItem& f : p.forms)
            {
                const double d = std::sqrt((f.x - s.x) * (f.x - s.x) + (f.y - s.y) * (f.y - s.y));
                if (d < 300)
                    ++rings[0];
                else if (d < 600)
                    ++rings[1];
                else if (d < 900)
                    ++rings[2];
            }
        const double area[3] = {3 * 3, 6 * 6 - 3 * 3, 9 * 9 - 6 * 6};
        std::printf("  forms per m2 by distance: %.2f (0-3 m), %.2f (3-6 m), %.2f (6-9 m)\n", rings[0] / area[0], rings[1] / area[1], rings[2] / area[2]);
        expect(rings[0] / area[0] > rings[1] / area[1] && rings[1] / area[1] > rings[2] / area[2], "foliage thickens towards the spring");
        // Along the seep from the trail, foliage is denser than beside it.
        expect(ride->springPull(0.5 * (s.trailX + s.x), 0.5 * (s.trailY + s.y)) > ride->springPull(0.5 * (s.trailX + s.x) - 250, 0.5 * (s.trailY + s.y)),
               "the seep line from the trail pulls more foliage than ground beside it");
        // The pool sits in a real dip of the ground.
        expect(genfield::surfaceHeight(g.field, s.x, s.y) < genfield::surfaceHeight(g.field, s.x + s.hollow + 50, s.y) - 20, "the pool lies in a hollow");
    }
    // Dry sites never acquire a pool, whatever the seed: no groundwater, no spring.
    int pools = 0, oases = 0;
    for (uint64_t seed = 1; seed <= 24; ++seed)
    {
        const genfield::Field base = fieldOf(5, 1, seed);
        std::vector<warm::Climate> dry = shadowStations();
        for (warm::Climate& c : dry)
            c.saturation = 0, c.spring = 0;
        const auto r = warm::Ride::make(base, warm::profileFromStations(dry, base.layout));
        pools += int(r->springs().size());
        for (int64_t x = 0; x < 5; ++x)
            oases += r->patchRegion(x) == warm::Region::Oasis;
        for (double u = 0; u < 5000; u += 100)
            for (double v = 0; v < 1000; v += 100)
                pools += r->inPool(base.layout.originX + u, base.layout.originY + v) ? 1 : 0;
    }
    expect(pools == 0, "no pool on any dry site over 24 seeds");
    expect(oases == 0, "no oasis without a spring");
    // Wet ground where it rains is not a spring: rain explains the water.
    const genfield::Field base = fieldOf(3, 1);
    const std::vector<warm::Climate> wet = {climate(1, 1, 0.9, 0), climate(0.9, 1, 0.9, 0), climate(1, 1, 0.9, 0)};
    expect(warm::Ride::make(base, warm::profileFromStations(wet, base.layout))->springs().empty(), "a rainforest's wet ground has no spring pool");
    const planet::World& w = *planet73().world;
    for (int i = 0; i < w.size(); ++i)
        if (warm::readCell(w, i).climate.spring >= 0.5)
            expect(w.cells[size_t(i)].ground >= 0.15 && w.cells[size_t(i)].meanRain < 0.06, "a planet spring has groundwater and little rain");
}

// Bug: a pan in open drainage, or no pan at a closed basin's end.
void testPanInClosedBasin()
{
    std::printf("pans only in closed basins\n");
    const genfield::Field base = fieldOf(5, 1);
    std::vector<warm::Climate> open = shadowStations();
    open.back().basin = 0;
    expect(warm::Ride::make(base, warm::profileFromStations(open, base.layout))->pans().empty(), "an open drainage end has no pan");
    const auto closed = warm::Ride::make(base, warm::profileFromStations(shadowStations(), base.layout));
    expect(closed->pans().size() == 1, "a closed basin's end has one pan");
    std::vector<warm::Climate> wet = shadowStations();
    wet.back().rain = 0.9;
    expect(warm::Ride::make(base, warm::profileFromStations(wet, base.layout))->pans().empty(), "a closed basin in heavy rain is not a salt pan");
    // On the planet: the pan's station is a land cell with no lower neighbour.
    const auto ride = planetRide();
    for (const warm::Pan& p : ride->pans())
    {
        const double u = p.x - ride->layout().originX;
        size_t best = 0;
        for (size_t k = 0; k < ride->stations().size(); ++k)
            if (std::abs(warm::stationU(ride->layout(), k, ride->stations().size()) - u) <
                std::abs(warm::stationU(ride->layout(), best, ride->stations().size()) - u))
                best = k;
        const planet::Cell& c = planet73().world->cells[size_t(ride->stations()[best].cell)];
        expect(c.h > 0 && c.down < 0, "the planet pan sits at a closed basin's end");
    }
    // The crust is flat and level with the basin's lowest ground.
    const genfield::Field f = warm::warmField(closed);
    for (const warm::Pan& p : closed->pans())
    {
        double lo = 1e9, hi = -1e9;
        for (double dy = -0.6 * p.ay; dy <= 0.6 * p.ay; dy += 20)
            for (double dx = -0.6 * p.ax; dx <= 0.6 * p.ax; dx += 20)
            {
                const double h = genfield::detail::height(f, p.x + dx, p.y + dy);
                lo = std::min(lo, h), hi = std::max(hi, h);
            }
        expect(hi - lo < 0.01, "the pan's crust is flat");
    }
}

// Bug: a pan that straddles a patch edge floods only in the patch holding its centre, so its water
// stops in a straight line at the edge.
void testPanAcrossPatches()
{
    std::printf("a pan floods every patch it reaches\n");
    int straddles = 0;
    for (int px = 2; px <= 7; ++px)
    {
        const genfield::Field base = fieldOf(px, 1);
        for (int which = 0; which < 2; ++which)
        {
            const auto ride = which ? warm::Ride::make(base, warm::profileFromStations(shadowStations(), base.layout)) : planetRide(px, 1);
            if (!ride)
                continue;
            const genfield::Field f = warm::warmField(ride);
            const std::vector<succession::PatchLife> none;
            for (const warm::Pan& p : ride->pans())
            {
                int reached = 0;
                for (int64_t x = 0; x < px; ++x)
                {
                    const double x0 = f.layout.originX + double(x) * f.layout.patchSize;
                    if (p.x + p.ax < x0 || p.x - p.ax >= x0 + f.layout.patchSize)
                        continue;
                    ++reached;
                    for (uint32_t season : {8u, 9u})
                        expect(warm::plan(f, *ride, {x, 0}, none, season).panWet == warm::Ride::panWet(p, season, 0),
                               "every patch the pan reaches agrees on whether it holds water");
                }
                straddles += reached > 1;
            }
        }
    }
    std::printf("  %d pans straddle a patch edge\n", straddles);
    expect(straddles > 0, "some layout puts a pan across a patch edge, so the check above runs");
}

// Bug: warm families leak into temperate or wrong biomes, or trees grow where no lineage lives.
void testTreeForms()
{
    std::printf("tree forms only where environment and population allow\n");
    const Grown g = grow(planetRide());
    int tropicalTrees = 0, aridTrees = 0, palms = 0;
    for (const succession::PatchLife& life : g.lives)
        for (const succession::Tree& t : life.trees)
        {
            if (!succession::living(t.stage))
                continue;
            const std::string& name = g.reg.families[t.family].name;
            const warm::Climate c = g.ride->climate(t.x);
            const warm::Region r = g.ride->regionAt(t.x);
            if (tropical(name))
            {
                ++tropicalTrees;
                expect(c.rain >= 0.5 && c.warmth >= 0.45, "tropical forms stand only in wet, warm ground");
                expect(r == warm::Region::Rainforest || r == warm::Region::CloudForest || r == warm::Region::SeasonalWoodland, "tropical forms only in B11-B12");
            }
            if (arid(name))
            {
                ++aridTrees;
                expect(c.rain < 0.7, "arid forms only in dry ground");
            }
            if (name == "OasisPalm")
            {
                ++palms;
                expect(r == warm::Region::Oasis, "palms only at the oasis");
            }
            if (r == warm::Region::Temperate)
                expect(!warm::warmFamily(name), "no warm family on temperate ground");
        }
    std::printf("  living tropical %d, arid %d, palms %d\n", tropicalTrees, aridTrees, palms);
    expect(tropicalTrees > 0, "the windward forest grows tropical forms");
    // Arid forms appear on an authored savanna and stone desert with a population.
    const genfield::Field base = fieldOf(3, 1);
    const std::vector<warm::Climate> dry = {climate(0.45, 0.3, 0.85, 0), climate(0.5, 0.4, 0.9, 0), climate(0.2, 0.2, 0.9, 0)};
    const Grown savanna = grow(warm::Ride::make(base, warm::profileFromStations(dry, base.layout)), 40);
    int savannaArid = 0;
    for (const succession::PatchLife& life : savanna.lives)
        for (const succession::Tree& t : life.trees)
            savannaArid += succession::living(t.stage) && arid(savanna.reg.families[t.family].name);
    std::printf("  savanna arid trees %d\n", savannaArid);
    expect(savannaArid > 0, "a populated savanna grows arid forms");
    // The same ground with no planet population: no trees at all.
    std::vector<warm::Climate> empty = dry;
    for (warm::Climate& c : empty)
        c.population = 0;
    const Grown bare = grow(warm::Ride::make(base, warm::profileFromStations(empty, base.layout)), 40);
    int bareTrees = 0;
    for (const succession::PatchLife& life : bare.lives)
    {
        expect(bare.ride->patchRegion(life.patch.x) == warm::Region::Unsettled, "warm ground without a lineage is unsettled");
        for (const succession::Tree& t : life.trees)
            bareTrees += succession::living(t.stage) && !t.deadwoodSite;
    }
    expect(bareTrees == 0, "no tree grows where the planet has no plant population");
    // And the same wet forest without population has no tropical forms either.
    std::vector<warm::Climate> forest = {climate(1, 1, 0.85, 0, 0, 0, 0), climate(1, 1, 0.85, 0, 0, 0, 0)};
    const genfield::Field base2 = fieldOf(2, 1);
    const Grown unsettled = grow(warm::Ride::make(base2, warm::profileFromStations(forest, base2.layout)), 40);
    int forestTrees = 0;
    for (const succession::PatchLife& life : unsettled.lives)
        for (const succession::Tree& t : life.trees)
            forestTrees += succession::living(t.stage) && tropical(unsettled.reg.families[t.family].name);
    expect(forestTrees == 0, "no rainforest forms without a population");
}

// Bug: results depend on which tile is built first, or a tint feeds placement.
void testOrderAndTint()
{
    std::printf("opposite tile orders and tints\n");
    for (int which = 0; which < 2; ++which)
    {
        const genfield::Field base = fieldOf(which ? 5 : 6, which ? 2 : 1);
        const auto ride = which ? warm::Ride::make(base, warm::profileFromStations(shadowStations(), base.layout)) : planetRide();
        const Grown a = grow(ride, 8, false), b = grow(ride, 8, true);
        bool same = a.lives.size() == b.lives.size() && a.plans.size() == b.plans.size();
        for (size_t i = 0; same && i < a.lives.size(); ++i)
            same = a.lives[i].digest() == b.lives[i].digest() && a.plans[i].digest() == b.plans[i].digest() && a.plans[i].forms == b.plans[i].forms &&
                   a.lives[i].solids == b.lives[i].solids;
        expect(same, "forward and reverse tile orders grow the same trees, cover, forms, sand and solids");
        // The warm ground's shared patch edges match exactly, built one patch at a time.
        const genfield::Field& f = a.field;
        const genfield::Surface left = genfield::build(f, genfield::patchRegion(f, 3, 0)), right = genfield::build(f, genfield::patchRegion(f, 4, 0));
        const int64_t n = genfield::cellsPerPatch(f.layout);
        bool edge = left.ok() && right.ok();
        for (int64_t j = 0; edge && j <= n; ++j)
            edge = left.corner(4 * n, j) == right.corner(4 * n, j);
        expect(edge, "the dune patch's edge heights match its neighbour's");
        // Tint one preset (the patch's own colours and BiomeRecipes tint): no solid moves anywhere.
        std::vector<warm::WarmPreset> tinted = warm::warmPresets();
        for (warm::WarmPreset& p : tinted)
            if (p.region == warm::Region::StoneDesert || p.region == warm::Region::Savanna || p.region == warm::Region::Oasis)
                p.palette.leaf = 0xAA2222, p.palette.sand = 0x2222AA, p.palette.rock = 0x22AA22, p.recipe.tint = woods::Tint::Autumn;
        const Grown t = grow(ride, 8, false, tinted);
        bool solids = true, forms = true, art = false;
        for (size_t i = 0; i < a.lives.size(); ++i)
        {
            solids = solids && a.lives[i].solids == t.lives[i].solids && a.plans[i].solids == t.plans[i].solids;
            forms = forms && a.plans[i].forms == t.plans[i].forms;
            const lowpoly::Shape sa = warm::art::patch(a.field, *ride, a.plans[i], &a.lives[i], a.reg);
            const lowpoly::Shape st = warm::art::patch(t.field, *ride, t.plans[i], &t.lives[i], t.reg, tinted);
            bool differs = sa.size() != st.size();
            for (size_t k = 0; !differs && k < sa.size(); ++k)
                differs = sa[k].colour.r != st[k].colour.r || sa[k].colour.g != st[k].colour.g || sa[k].colour.b != st[k].colour.b;
            art = art || differs;
        }
        expect(solids, "a tinted preset leaves every solid (trees, rocks, split rocks) unchanged");
        expect(forms, "a tinted preset leaves every form in place");
        expect(art, "the tint does reach the drawing");
    }
}

// Bug: dunes or hollows on the trail, at the arena join, or too steep to ride.
void testGroundKeepsRoute()
{
    std::printf("warm ground keeps the route and the rim\n");
    const auto ride = planetRide();
    const genfield::Field f = warm::warmField(ride);
    const genfield::Layout& l = f.layout;
    double onPath = 0, onRim = 0, steepest = 1;
    size_t duneSamples = 0;
    for (double u = 0; u <= genfield::detail::width(l); u += 25)
        for (double v = 0; v <= genfield::detail::depth(l); v += 25)
        {
            const double x = l.originX + u, y = l.originY + v;
            const double lift = std::abs(genfield::detail::height(f, x, y) - genfield::detail::height(ride->base(), x, y));
            const genfield::Sample s = genfield::sample(ride->base(), x, y);
            if (s.path >= 0.999 && ride->panWeight(x, y) == 0)
                onPath = std::max(onPath, lift);
            if (u == 0 || v == 0 || u >= genfield::detail::width(l) || v >= genfield::detail::depth(l))
                onRim = std::max(onRim, lift);
            if (ride->relief(x, y) > 5)
                ++duneSamples, steepest = std::min(steepest, genfield::sample(f, x, y).nz);
        }
    std::printf("  lift on the trail %.2f cm, on the rim %.2f cm, steepest dune face nz %.2f over %zu samples\n", onPath, onRim, steepest, duneSamples);
    expect(onPath < 0.01, "no relief on the trail");
    expect(onRim < 0.01, "no relief at the field's rim");
    expect(duneSamples > 0, "the dune desert has dunes");
    expect(steepest > 0.75, "dune faces stay under about 41 degrees, inside the horse's 44 degree walkable floor");
    expect(genfield::validate(f).empty(), "the warm field is valid");
}

// Bug: registering twice duplicates biomes, the stock route changes, or temperate patches pick up a
// warm biome through the openness code.
void testRegistry()
{
    std::printf("Succession registry\n");
    succession::Registry r = succession::stock();
    const uint64_t stock = r.digest();
    warm::registerWith(r);
    const size_t n = r.biomes.size(), families = r.families.size();
    warm::registerWith(r);
    expect(r.biomes.size() == n && r.families.size() == families, "registering twice adds nothing");
    expect(r.validate().empty(), "the registry with warm biomes validates");
    expect(r.digest() != stock, "warm biomes change the registry digest, so a peer without them shows up");
    expect(r.biomes.back().name == "MixedForest", "the stock fallback stays last");
    // A temperate habitat classifies to a stock biome; a coded warm habitat to its own.
    genfield::Field f = fieldOf(1, 1);
    succession::Ledger led;
    led.seed = f.seed;
    succession::Grower g(f, r, succession::Settings{}, led);
    succession::Habitat h;
    h.moisture = 0.3, h.warmth = 0.5, h.openness = 0.3;
    const int temperate = g.classify(h);
    expect(!warm::warmFamily(r.biomes[size_t(temperate)].families.front().first), "an uncoded habitat stays with the stock biomes");
    for (const warm::WarmPreset& p : warm::warmPresets())
    {
        h.openness = warm::regionOpenness(p.region);
        expect(r.biomes[size_t(g.classify(h))].name == p.recipe.name, "each region code selects its own biome");
    }
    // The stock route is unchanged when the warm settings are not applied.
    succession::Grower plain(f, succession::stock(), succession::route(), led), with(f, r, succession::route(), led);
    expect(plain.grow({0, 0}).solids == with.grow({0, 0}).solids, "registering warm biomes leaves the stock route's solids alone");
}

// Bug: a digest that ignores kind or height, so a peer with different forms still matches.
void testDigest()
{
    std::printf("digests\n");
    const Grown g = grow(planetRide());
    warm::PatchWarm p = g.plans[5];
    const uint64_t d = p.digest();
    if (!p.forms.empty())
    {
        warm::PatchWarm k = p;
        k.forms[0].kind = warm::Form(uint8_t((uint8_t(k.forms[0].kind) + 1) % uint8_t(warm::Form::Count)));
        expect(k.digest() != d, "a form's kind changes the digest");
        warm::PatchWarm z = p;
        z.forms[0].z += 5;
        expect(z.digest() != d, "a form's height changes the digest");
    }
    warm::PatchWarm w = p;
    w.panWet = !w.panWet;
    expect(w.digest() != d, "the pan's water changes the digest");
    if (!p.solids.empty())
    {
        warm::PatchWarm s = p;
        s.solids[0].body.ez += 3;
        expect(s.digest() != d, "a split rock's extent changes the digest");
    }
    size_t triangles = 0;
    for (size_t i = 0; i < g.plans.size(); ++i)
        triangles = std::max(triangles, warm::art::patch(g.field, *g.ride, g.plans[i], &g.lives[i], g.reg).size() / 3);
    std::printf("  most triangles in one patch: %zu\n", triangles);
    expect(triangles > 0 && triangles < 40000, "each patch draws under 40,000 triangles");
}
} // namespace

int main()
{
    testPlanetRainShadow();
    testGradualCover();
    testSpring();
    testPanInClosedBasin();
    testPanAcrossPatches();
    testTreeForms();
    testOrderAndTint();
    testGroundKeepsRoute();
    testRegistry();
    testDigest();
    if (failures)
    {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("All warm region checks passed\n");
    return 0;
}
