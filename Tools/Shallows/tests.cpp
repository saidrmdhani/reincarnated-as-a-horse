// Offline checks for Shallows (#39). Each check names the bug it catches.
//   ./Tools/Shallows/build.sh                 run every check
//   build/shallows-tests --map [warmth]       print the authored coast's colonies as text
//   build/shallows-tests --at a q [a q ...]   print the habitat at canonical coast points
#include "Features/Shallows/Shallows.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <set>

namespace
{
int Failures = 0;

void expect(bool ok, const char* what, const std::string& detail = {})
{
    if (!ok)
    {
        ++Failures;
        std::printf("FAIL %s %s\n", what, detail.c_str());
    }
}

std::string fmt(const char* f, double a = 0, double b = 0, double c = 0, double d = 0)
{
    char buf[256];
    std::snprintf(buf, sizeof buf, f, a, b, c, d);
    return buf;
}

std::shared_ptr<const coast::Ground> buildAuthored(int px = 4, int py = 4)
{
    genfield::Field f;
    f.layout.patchesX = px, f.layout.patchesY = py;
    const coast::Built b = coast::build(f, coast::authored());
    if (!b.ok())
        std::printf("build failed: %s\n", b.error.c_str());
    return b.ground;
}

std::vector<shallows::Colony> flatten(const std::vector<shallows::PatchPlan>& plans)
{
    std::vector<shallows::Colony> out;
    for (const auto& p : plans)
        out.insert(out.end(), p.colonies.begin(), p.colonies.end());
    return out;
}

// Catches: the niche table drifting out of Kind's order, so a kind draws with another's rules.
void table()
{
    const char* names[] = {"fan palm", "feather palm", "leaning palm", "mangrove", "rush", "cattail", "reed plume", "water lily",
                           "ribbon kelp", "reef fan", "sponge colony", "duckweed", "floating leaf", "seagrass", "branching algae"};
    for (int k = 0; k < shallows::kKinds; ++k)
        expect(std::strcmp(shallows::name(shallows::Kind(k)), names[k]) == 0, "table order", names[k]);
    int p08 = 0, p15 = 0, p16 = 0;
    for (const auto& n : shallows::niches())
    {
        p08 += std::strcmp(n.code, "P08") == 0, p15 += std::strcmp(n.code, "P15") == 0, p16 += std::strcmp(n.code, "P16") == 0;
        expect(n.salt0 <= n.salt1 && n.warm0 <= n.warm1 && n.depth0 < n.depth1, "niche windows ordered", n.name);
        expect(!shallows::isReed(shallows::Kind(&n - shallows::niches().data())) || n.maxCurrent < shallows::kFastCurrent, "reeds stop short of fast water",
               n.name);
    }
    expect(p08 == 4 && p15 == 6 && p16 == 5, "inventory P08 4, P15 6, P16 5", fmt("%g %g %g", p08, p15, p16));
    expect(shallows::familySeams().size() == size_t(shallows::kKinds), "every kind has a Succession seam");
}

// Catches: a plan that depends on the order patches are planned in, on a planner's cache, or on
// what was planned before (a revisit would then scatter a different set over the same ground).
void orderIndependent()
{
    auto g = buildAuthored();
    const shallows::Settings s;
    const auto all = shallows::planAll(g, s);
    const auto again = shallows::planAll(g, s);
    expect(shallows::digest(all) == shallows::digest(again), "two plans agree");
    // Every patch alone, on a fresh planner, in reverse order.
    for (int k = int(all.size()) - 1; k >= 0; --k)
    {
        shallows::Planner fresh(g, s);
        const auto one = fresh.plan(all[size_t(k)].px, all[size_t(k)].py);
        expect(one.colonies == all[size_t(k)].colonies, "a patch planned alone matches", fmt("patch %g,%g", one.px, one.py));
    }
    // A planner that planned the neighbours first, then this patch twice.
    shallows::Planner warm(g, s);
    for (const auto& p : all)
        if (p.px != 2 || p.py != 1)
            warm.plan(p.px, p.py);
    const auto first = warm.plan(2, 1), second = warm.plan(2, 1);
    expect(first.colonies == second.colonies && first.colonies == all[size_t(1 * 4 + 2)].colonies, "a re-planned patch is unchanged");
    // Ids are unique across the whole field and nothing stands twice on one spot.
    std::set<uint64_t> ids;
    const auto cs = flatten(all);
    for (const auto& c : cs)
        expect(ids.insert(c.id).second, "unique colony ids", fmt("id %g", double(c.id & 0xffff)));
    for (size_t i = 0; i < cs.size(); ++i)
        for (size_t j = i + 1; j < cs.size(); ++j)
            if (shallows::niche(cs[i].kind).size == shallows::niche(cs[j].kind).size)
                expect(genfield::dm::hypot(cs[i].x - cs[j].x, cs[i].y - cs[j].y) > 0.1 * shallows::kSpacing[size_t(shallows::niche(cs[i].kind).size)],
                       "no stacked duplicates");
    // Another seed is another scatter; the same seed is the same.
    shallows::Settings other = s;
    other.seed = 74;
    expect(shallows::digest(shallows::planAll(g, other)) != shallows::digest(all), "the seed changes the scatter");
}

// Catches: a kit that appends colonies on every visit, or rebuilds from a plan that moved, when a
// rider leaves the low-tide shelf and comes back. Rides the low route out and back twice through
// the same Ring the Unreal kit uses and replays its rebuilds.
void revisitShelf()
{
    auto g = buildAuthored();
    const shallows::Settings s;
    shallows::Planner planner(g, s);
    const genfield::Layout& l = g->layout();
    shallows::Ring ring(l);
    std::map<std::pair<int, int>, std::vector<uint64_t>> shown;
    int rebuilds = 0, shelfRebuilds = 0;
    const coast::P2 shelf = g->lowRoute().p[2];
    const std::pair<int, int> shelfPatch{int((shelf.x - l.originX) / l.patchSize), int((shelf.y - l.originY) / l.patchSize)};
    auto visit = [&](double x, double y) {
        for (auto [px, py] : ring.update(x, y))
        {
            ++rebuilds;
            shelfRebuilds += std::pair<int, int>{px, py} == shelfPatch;
            std::vector<uint64_t>& ids = shown[{px, py}];
            ids.clear();
            for (const auto& c : planner.plan(px, py).colonies)
            {
                lowpoly::Shape tris;
                shallows::shape(tris, c, c.z, ring.at(px, py));
                if (!tris.empty())
                    ids.push_back(c.id);
            }
        }
    };
    const coast::P2 entry = g->entry();
    const coast::Line route = g->lowRoute();
    for (int lap = 0; lap < 2; ++lap)
    {
        for (int k = 0; k <= 40; ++k)
            visit(entry.x + (route.p[0].x - entry.x) * k / 40, entry.y + (route.p[0].y - entry.y) * k / 40);
        for (const coast::P2& p : route.p)
            visit(p.x, p.y);
        for (int k = 0; k <= 40; ++k)
            visit(route.p[0].x + (entry.x - route.p[0].x) * k / 40, route.p[0].y + (entry.y - route.p[0].y) * k / 40);
    }
    expect(shelfRebuilds >= 4, "the shelf patch streamed in and out twice", fmt("%g rebuilds", shelfRebuilds));
    // Back on the shelf: what shows is the plan, once each.
    visit(shelf.x, shelf.y);
    const auto& ids = shown[shelfPatch];
    std::set<uint64_t> unique(ids.begin(), ids.end());
    const auto plan = shallows::Planner(g, s).plan(shelfPatch.first, shelfPatch.second);
    expect(unique.size() == ids.size(), "no duplicated scatter on the shelf", fmt("%g shown, %g unique", double(ids.size()), double(unique.size())));
    expect(ids.size() == plan.colonies.size() && !ids.empty(), "the shelf shows exactly its plan",
           fmt("%g shown, %g planned", double(ids.size()), double(plan.colonies.size())));
    // Nothing on the shelf depends on the tide: the low-tide revisit and the high-tide one agree.
    for (const auto& c : plan.colonies)
        if (shallows::niche(c.kind).anchor == shallows::Anchor::Rooted)
            expect(shallows::shownZ(*g, c, g->tide().springLow()) == shallows::shownZ(*g, c, g->tide().springHigh()), "shelf colony fixed over the tide");
}

// Catches: rooted plants that ride the tide (floating mangroves) or sit below the built ground
// (sinking reeds), and floating leaves left hanging in the air or under water as it moves.
void anchoredThroughATide()
{
    genfield::Field f;
    f.layout.patchesX = 4, f.layout.patchesY = 4;
    const coast::Built built = coast::build(f, coast::authored());
    auto g = built.ground;
    const auto cs = flatten(shallows::planAll(g, {}));
    int rooted = 0, floating = 0, floated = 0, stranded = 0;
    for (const auto& c : cs)
    {
        const bool isRooted = shallows::niche(c.kind).anchor == shallows::Anchor::Rooted;
        rooted += isRooted, floating += !isRooted;
        // The field's own surface (the mesh horses stand on), sampled independently of the coast's cache.
        expect(std::abs(c.z - genfield::surfaceHeight(built.field, c.x, c.y)) < 0.5, "root on the field's surface", shallows::name(c.kind));
        lowpoly::Shape tris;
        shallows::shape(tris, c, c.z, shallows::Detail::Near);
        double lo = 1e300, hi = -1e300;
        for (const auto& v : tris)
            lo = std::min(lo, v.at.z), hi = std::max(hi, v.at.z);
        expect(lo >= c.z - 0.01, "nothing below the root", fmt("%g below ", c.z - lo) + shallows::name(c.kind));
        if (shallows::niche(c.kind).size == shallows::Class::Large)
            expect(hi > g->tide().highest() + 150, "crowns stand above the highest spring tide", shallows::name(c.kind));
        else if (shallows::niche(c.kind).emergent && shallows::isReed(c.kind))
            expect(hi > g->tide().msl() || g->water(c.x, c.y, g->tide().msl()).depth < c.height * 0.8, "reeds stand out of mean water", shallows::name(c.kind));
    }
    // A whole cycle from the spring low, every step.
    const int64_t start = g->tide().springLow();
    for (int64_t step = start; step <= start + coast::kCycle; ++step)
        for (const auto& c : cs)
        {
            const double z = shallows::shownZ(*g, c, step);
            if (shallows::niche(c.kind).anchor == shallows::Anchor::Rooted)
            {
                if (z != c.z)
                    expect(false, "rooted colony moved with the tide", fmt("step %g", double(step)));
                continue;
            }
            const stream::Water w = g->waterAt(c.x, c.y, step);
            const double ground = genfield::surfaceHeight(built.field, c.x, c.y);
            if (w.wet)
                ++floated, expect(std::abs(z - w.level) < 0.01 && z >= ground - 0.5, "floating leaf on the water", fmt("step %g", double(step)));
            else
                ++stranded, expect(std::abs(z - ground) < 0.5, "stranded leaf on the mud", fmt("step %g", double(step)));
        }
    expect(rooted > 300 && floating > 0 && floated > 0, "anchoring check is not vacuous", fmt("%g rooted, %g floating", rooted, floating));
    std::printf("anchoring: %d rooted, %d floating colonies; %d floating and %d stranded showings over a cycle\n", rooted, floating, floated, stranded);
}

// Catches: reeds choking the river's or a creek's fast thread, so the water reads blocked and the
// current has nowhere to run.
void fastChannelOpen()
{
    auto g = buildAuthored();
    const auto cs = flatten(shallows::planAll(g, {}));
    const genfield::Layout& l = g->layout();
    const shallows::Climate climate;
    int fast = 0, lined = 0;
    std::vector<const shallows::Colony*> reeds;
    for (const auto& c : cs)
        if (shallows::isReed(c.kind))
        {
            reeds.push_back(&c);
            const shallows::Habitat h = shallows::habitatAt(*g, climate, c.x, c.y);
            expect(h.current < shallows::kFastCurrent, "reed rooted in slow water", fmt("%g cm/s", h.current));
        }
    for (double y = l.originY; y <= l.originY + l.patchesY * l.patchSize; y += 25)
        for (double x = l.originX; x <= l.originX + l.patchesX * l.patchSize; x += 25)
        {
            const shallows::Habitat h = shallows::habitatAt(*g, climate, x, y);
            if (h.current < shallows::kFastCurrent)
                continue;
            ++fast;
            bool near = false;
            for (const auto* r : reeds)
            {
                const double d = genfield::dm::hypot(r->x - x, r->y - y);
                // A clump's stems lean out to 0.85 of its radius.
                expect(d > r->radius * 0.85, "fast water clear of reed stems", fmt("at %g,%g", x, y));
                near |= d < 250;
            }
            lined += near;
        }
    expect(fast > 100, "the coast has fast channels to keep open", fmt("%g fast points", fast));
    expect(lined > 10, "reeds line the fast channels", fmt("%g lined", lined));
}

// Catches: life placed on a seed with none, or in a patch marked barren, and a barren patch that
// leaks into a neighbour's plan beyond its own crowding.
void lifeAndBarren()
{
    auto g = buildAuthored();
    shallows::Settings s;
    const auto all = shallows::planAll(g, s);
    shallows::Settings dead = s;
    dead.life.inhabited = false;
    expect(shallows::census(shallows::planAll(g, dead)).total == 0, "an uninhabited seed has no colonies");
    shallows::Settings still = s;
    still.life.vigour = 0;
    expect(shallows::census(shallows::planAll(g, still)).total == 0, "no vigour, no colonies");
    // Bar the lagoon's and the shelf's patches in turn.
    for (auto [bx, by] : {std::pair<int, int>{3, 1}, std::pair<int, int>{2, 3}})
    {
        shallows::Settings barren = s;
        barren.life.barren = {{bx, by}};
        const auto plans = shallows::planAll(g, barren);
        expect(!all[size_t(by * 4 + bx)].colonies.empty(), "the barred patch had life", fmt("%g,%g", bx, by));
        std::set<uint64_t> before;
        for (const auto& c : flatten(all))
            before.insert(c.id);
        const genfield::Layout& l = g->layout();
        for (const auto& p : plans)
        {
            if (p.px == bx && p.py == by)
                expect(p.colonies.empty(), "a barren patch has no colonies", fmt("%g,%g", bx, by));
            for (const auto& c : p.colonies)
            {
                const double x0 = l.originX + bx * l.patchSize, y0 = l.originY + by * l.patchSize;
                const double gap = std::max({x0 - c.x, c.x - (x0 + l.patchSize), y0 - c.y, c.y - (y0 + l.patchSize), 0.0});
                expect(before.count(c.id) || gap < 300, "a barren patch only frees its own border", fmt("%g cm away", gap));
            }
        }
    }
}

// Catches: kinds placed against their light, salinity and current, and a warm lagoon and cold
// marsh that look alike from the overlook.
void nicheAndSilhouettes()
{
    auto g = buildAuthored();
    const shallows::Climate climate;
    const auto cs = flatten(shallows::planAll(g, {}));
    for (const auto& c : cs)
    {
        const shallows::Habitat h = shallows::habitatAt(*g, climate, c.x, c.y);
        expect(shallows::fit(c.kind, h) > 0, "every colony fits its niche", shallows::name(c.kind));
        if (std::strcmp(shallows::niche(c.kind).code, "P16") == 0)
            expect(h.salinity >= 0.5 && h.light >= 0.1, "marine life in lit salt water", shallows::name(c.kind));
        if (shallows::niche(c.kind).anchor == shallows::Anchor::Floating)
            expect(h.salinity <= 0.3 && h.current <= 12, "floating leaves on still fresh water", shallows::name(c.kind));
    }
    // Silhouettes: emergent colonies around the lagoon against those in the cold marsh.
    struct Sil
    {
        int n = 0, tropical = 0, reeds = 0;
        double height = 0, ratio = 0;
    } warm, cold;
    for (const auto& c : cs)
    {
        if (!shallows::niche(c.kind).emergent)
            continue;
        const coast::Zone z = g->zoneAt(c.x, c.y);
        const bool lagoonSide = z == coast::Zone::Lagoon || z == coast::Zone::Spit || z == coast::Zone::TidalFlat ||
                                (z == coast::Zone::Beach && g->canonQ(c.x, c.y) > 1300);
        const bool marshSide = z == coast::Zone::SaltMarsh || z == coast::Zone::Mudflat || z == coast::Zone::Creek || z == coast::Zone::Estuary;
        if (!lagoonSide && !marshSide)
            continue;
        lowpoly::Shape tris;
        shallows::shape(tris, c, c.z, shallows::Detail::Far);
        double x0 = 1e300, x1 = -1e300, y0 = 1e300, y1 = -1e300, top = -1e300;
        for (const auto& v : tris)
            x0 = std::min(x0, v.at.x), x1 = std::max(x1, v.at.x), y0 = std::min(y0, v.at.y), y1 = std::max(y1, v.at.y), top = std::max(top, v.at.z);
        Sil& s = lagoonSide ? warm : cold;
        ++s.n;
        s.tropical += shallows::isTropical(c.kind), s.reeds += shallows::isReed(c.kind);
        s.height += top - c.z, s.ratio += std::max(x1 - x0, y1 - y0) / std::max(top - c.z, 1.0);
    }
    expect(warm.n >= 6 && cold.n >= 40, "both shores have silhouettes", fmt("%g warm, %g cold", warm.n, cold.n));
    expect(warm.tropical * 2 >= warm.n && cold.tropical == 0, "palms and mangroves on the lagoon, none in the marsh",
           fmt("%g/%g warm tropical, %g cold", warm.tropical, warm.n, cold.tropical));
    expect(cold.reeds == cold.n, "the cold marsh is reeds", fmt("%g/%g", cold.reeds, cold.n));
    const double wh = warm.height / std::max(warm.n, 1), ch = cold.height / std::max(cold.n, 1);
    const double wr = warm.ratio / std::max(warm.n, 1), cr = cold.ratio / std::max(cold.n, 1);
    expect(wh > 1.6 * ch && wr > 2 * cr, "warm crowns read taller and broader than marsh spikes", fmt("height %g vs %g, width/height %g vs %g", wh, ch, wr, cr));
    std::printf("silhouettes: lagoon %d emergent (%d tropical) %.0f cm tall, w/h %.2f; marsh %d (%d reeds) %.0f cm, w/h %.2f\n", warm.n, warm.tropical, wh,
                wr, cold.n, cold.reeds, ch, cr);
    // A cold site grows kelp and no tropical fringe or reef; a hot one no kelp.
    shallows::Settings cool, hot;
    cool.climate.warmth = 0.2, hot.climate.warmth = 0.95;
    const auto cc = shallows::census(shallows::planAll(g, cool)), hc = shallows::census(shallows::planAll(g, hot)),
               ac = shallows::census(shallows::planAll(g, {}));
    expect(cc.trunks == 0 && cc.kinds[size_t(shallows::Kind::ReefFan)] == 0 && cc.kinds[size_t(shallows::Kind::RibbonKelp)] > 20, "a cold coast: kelp, no palms",
           fmt("%g trunks, %g kelp", cc.trunks, cc.kinds[size_t(shallows::Kind::RibbonKelp)]));
    expect(hc.kinds[size_t(shallows::Kind::RibbonKelp)] == 0 && hc.kinds[size_t(shallows::Kind::Mangrove)] > ac.kinds[size_t(shallows::Kind::Mangrove)],
           "a hot coast: mangroves spread, no kelp");
    expect(ac.kinds[size_t(shallows::Kind::ReefFan)] > 5 && ac.kinds[size_t(shallows::Kind::Mangrove)] > 3 && ac.kinds[size_t(shallows::Kind::LeaningPalm)] > 3,
           "B10: mangrove fringe, leaning palms and a reef edge");
    for (int k = 0; k < shallows::kKinds; ++k)
        expect(ac.kinds[size_t(k)] + cc.kinds[size_t(k)] + hc.kinds[size_t(k)] > 0, "every kind grows somewhere", shallows::name(shallows::Kind(k)));
}

// Catches: dense reeds that stack stems past the overdraw budget, a near ring that costs too many
// triangles, and far detail that still draws floating and small kinds.
void overdrawBudget()
{
    auto g = buildAuthored();
    const auto plans = shallows::planAll(g, {});
    std::map<std::pair<int64_t, int64_t>, std::pair<int, int>> perMetre;
    size_t nearMax = 0, nearAll = 0, farAll = 0;
    for (const auto& p : plans)
    {
        size_t nearTris = 0;
        for (const auto& c : p.colonies)
        {
            lowpoly::Shape n, f;
            shallows::shape(n, c, c.z, shallows::Detail::Near);
            shallows::shape(f, c, c.z, shallows::Detail::Far);
            nearTris += n.size() / 3, farAll += f.size() / 3;
            if (shallows::niche(c.kind).anchor == shallows::Anchor::Floating || shallows::niche(c.kind).size == shallows::Class::Small)
                expect(f.empty(), "far detail drops floating and small kinds", shallows::name(c.kind));
            if (shallows::isReed(c.kind))
            {
                auto& cell = perMetre[{int64_t(std::floor(c.x / 100)), int64_t(std::floor(c.y / 100))}];
                ++cell.first, cell.second += shallows::art::stemsOf(c.kind);
            }
        }
        nearAll += nearTris, nearMax = std::max(nearMax, nearTris);
    }
    int worstClumps = 0, worstStems = 0;
    for (const auto& [k, v] : perMetre)
        worstClumps = std::max(worstClumps, v.first), worstStems = std::max(worstStems, v.second);
    expect(worstClumps <= 2 && worstStems <= shallows::kMaxReedStemsPerSquareMetre, "reed density within the overdraw budget",
           fmt("%g clumps, %g stems a square metre", worstClumps, worstStems));
    expect(nearMax <= 30000, "near triangles per patch", fmt("%g", double(nearMax)));
    expect(farAll * 4 <= nearAll, "far detail is under a quarter of near", fmt("%g far, %g near", double(farAll), double(nearAll)));
    std::printf("budget: worst %d reed clumps and %d stems a square metre; near %zu triangles (worst patch %zu), far %zu\n", worstClumps, worstStems, nearAll,
                nearMax, farAll);
}

// Catches: trunks with collision across the riding routes, and reeds standing on them.
void routesClear()
{
    auto g = buildAuthored();
    const shallows::Settings s;
    shallows::Planner planner(g, s);
    for (const auto& c : flatten(planner.planAll()))
    {
        const double d = planner.routeDistance(c.x, c.y);
        if (shallows::hasTrunk(c.kind))
            expect(d >= shallows::kRouteClearLarge, "trunks clear of the routes", fmt("%g cm", d));
        else if (shallows::niche(c.kind).emergent && shallows::niche(c.kind).size == shallows::Class::Medium)
            expect(d >= shallows::kRouteClearReeds, "reeds clear of the routes", fmt("%g cm", d));
    }
}

void timing()
{
    auto g = buildAuthored(8, 8);
    const auto t0 = std::chrono::steady_clock::now();
    const auto c = shallows::census(shallows::planAll(g, {}));
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("plan of an 8 x 8 coast: %d colonies in %.0f ms\n", c.total, ms);
    expect(ms < 4000, "plan time", fmt("%g ms", ms));
}

void printMap(const shallows::Settings& s)
{
    auto g = buildAuthored();
    const auto plans = shallows::planAll(g, s);
    const auto c = shallows::census(plans);
    std::printf("%d colonies\n", c.total);
    for (int k = 0; k < shallows::kKinds; ++k)
        std::printf("  %-16s %d\n", shallows::name(shallows::Kind(k)), c.kinds[size_t(k)]);
    const char* glyph = "FPLMrcRwKfsdlga";
    for (double q = 1950; q >= -1950; q -= 100)
    {
        std::string row;
        for (double a = -1950; a <= 1950; a += 50)
        {
            char ch = ' ';
            const coast::P2 w0 = g->worldOf(a, q);
            for (const auto& p : plans)
                for (const auto& col : p.colonies)
                    if (std::abs(g->canonA(col.x, col.y) - a) <= 25 && std::abs(g->canonQ(col.x, col.y) - q) <= 50)
                        if (ch == ' ' || shallows::niche(col.kind).size < shallows::Class::Small)
                            ch = glyph[size_t(col.kind)];
            if (ch == ' ')
                ch = g->water(w0.x, w0.y, g->tide().msl()).wet ? '.' : ' ';
            row += ch;
        }
        std::printf("%5.0f %s\n", q, row.c_str());
    }
}
} // namespace

int main(int argc, char** argv)
{
    shallows::Settings s;
    if (argc > 1 && std::strcmp(argv[1], "--map") == 0)
    {
        if (argc > 2)
            s.climate.warmth = std::atof(argv[2]);
        return printMap(s), 0;
    }
    if (argc > 3 && std::strcmp(argv[1], "--at") == 0)
    {
        auto g = buildAuthored();
        for (int i = 2; i + 1 < argc; i += 2)
        {
            const coast::P2 w = g->worldOf(std::atof(argv[i]), std::atof(argv[i + 1]));
            const shallows::Habitat h = shallows::habitatAt(*g, s.climate, w.x, w.y);
            std::printf("a %s q %s: %s ground %.0f depth %.0f lo %.0f hi %.0f expo %.2f salt %.2f cur %.0f wave %.2f light %.2f warm %.2f fresh %d\n", argv[i],
                        argv[i + 1], coast::name(h.zone), h.ground, h.depth, h.depthLow, h.depthHigh, h.exposure, h.salinity, h.current, h.wave, h.light,
                        h.warmth, int(h.freshNear));
        }
        return 0;
    }
    table();
    orderIndependent();
    revisitShelf();
    anchoredThroughATide();
    fastChannelOpen();
    lifeAndBarren();
    nicheAndSilhouettes();
    overdrawBudget();
    routesClear();
    timing();
    std::printf(Failures ? "%d FAILED\n" : "all shallows checks passed\n", Failures);
    return Failures ? 1 : 0;
}
