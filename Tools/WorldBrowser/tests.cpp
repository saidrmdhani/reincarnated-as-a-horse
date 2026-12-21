// Offline tests for WorldBrowser.h. Built and run by Tools/WorldBrowser/build.sh. Each test names
// the bug it catches.
#include "Features/WorldBrowser/WorldBrowser.h"

#include <cstdio>
#include <set>

static int failures = 0;
#define WB_EXPECT(cond, ...)                                                                                                                \
    do                                                                                                                                       \
    {                                                                                                                                        \
        if (!(cond))                                                                                                                         \
        {                                                                                                                                    \
            ++failures;                                                                                                                      \
            std::printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond);                                                                      \
            std::printf(__VA_ARGS__);                                                                                                        \
            std::printf("\n");                                                                                                               \
        }                                                                                                                                    \
    } while (0)

static bool contains(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

// Budget stop and resume. Catches: a stop between half-applied steps, a resume that skips or repeats
// a step, and a save that resumes on the wrong world.
static void testBudgetResume()
{
    using namespace worldbrowser;
    const Settings settings{73, 3, 130};
    Session whole(settings);
    while (!whole.done())
        whole.advance(1000);
    WB_EXPECT(whole.step() == 130, "whole run reached %d", whole.step());

    // Stop after 47 steps (a step budget), save, and resume in a fresh session.
    Session part(settings);
    const int taken = part.advance(47);
    WB_EXPECT(taken == 47 && part.step() == 47, "took %d, at %d", taken, part.step());
    const std::string text = saveText(part);
    const Saved saved = readSave(text, settings);
    WB_EXPECT(saved.ok() && saved.step == 47 && saved.digest == part.digest(), "save refused: %s", saved.refused.c_str());

    Session resumed(settings);
    resumed.resume(saved);
    WB_EXPECT(resumed.resuming(), "not marked as resuming");
    while (!resumed.done())
        resumed.advance(9);
    WB_EXPECT(resumed.error().empty(), "resume error: %s", resumed.error().c_str());
    WB_EXPECT(resumed.step() == 130 && resumed.digest() == whole.digest(), "resumed world differs: step %d", resumed.step());

    // A clock budget stops at a completed step, never mid-step: the world equals one stepped exactly
    // that far.
    Session timed(settings);
    double fake = 0;
    const int t = timed.advance(1000, [&] { return fake += 3; }, 20); // 3 ms per step, 20 ms budget.
    WB_EXPECT(t == 7, "clock budget took %d steps", t);
    Session exact(settings);
    exact.advance(t);
    WB_EXPECT(exact.digest() == timed.digest(), "clock-budgeted world differs from %d exact steps", t);

    // Paused sessions take no steps; resuming continues.
    Session paused(settings);
    paused.pause(true);
    WB_EXPECT(paused.advance(10) == 0 && paused.step() == 0, "paused session stepped");
    paused.pause(false);
    WB_EXPECT(paused.advance(10) == 10, "resumed session did not step");

    // A save whose digest does not match this world (tampered or from another build) is refused at
    // its step rather than adopted.
    Saved forged = saved;
    forged.digest ^= 1;
    Session wrong(settings);
    wrong.resume(forged);
    while (!wrong.done())
        wrong.advance(100);
    WB_EXPECT(contains(wrong.error(), "DOES NOT MATCH") && wrong.step() == 47, "forged save adopted: %s at %d", wrong.error().c_str(),
              wrong.step());
}

// Incompatible saves. Catches: a save from another seed, depth, simulation or format resumed as if
// it were this world, and refusals without a reason.
static void testIncompatibleSaves()
{
    using namespace worldbrowser;
    const Settings settings{73, 3, 130};
    Session s(settings);
    s.advance(20);
    const std::string good = saveText(s);
    WB_EXPECT(!readSave("", settings).present, "missing save treated as present");
    auto refusal = [&](const std::string& text, const Settings& want) { return readSave(text, want).refused; };
    auto replace = [](std::string t, const std::string& from, const std::string& to) {
        t.replace(t.find(from), from.size(), to);
        return t;
    };
    WB_EXPECT(contains(refusal("hello world", settings), "NOT A WORLD BROWSER SAVE"), "garbage");
    WB_EXPECT(contains(refusal(replace(good, "WorldBrowser 1", "WorldBrowser 9"), settings), "FORMAT 9"), "format");
    WB_EXPECT(contains(refusal(replace(good, "simulation 2", "simulation 1"), settings), "SIMULATION 1"), "simulation");
    WB_EXPECT(contains(refusal(good, Settings{74, 3, 130}), "SEED 73 DEPTH 3"), "seed: %s", refusal(good, Settings{74, 3, 130}).c_str());
    WB_EXPECT(contains(refusal(good, Settings{73, 4, 130}), "HOST ASKED FOR SEED 73 DEPTH 4"), "depth");
    WB_EXPECT(contains(refusal(good, Settings{73, 3, 10}), "PAST THE TARGET 10"), "past target");
    WB_EXPECT(contains(refusal(replace(good, "digest ", "digest x"), settings), "DAMAGED"), "digest");
    WB_EXPECT(contains(refusal(good.substr(0, 40), settings), "DAMAGED"), "truncated");
    // A different target is compatible: generation continues to the new target.
    WB_EXPECT(readSave(good, Settings{73, 3, 300}).ok(), "raised target refused");
}

// Stale regions on the inventory's controlled hydrology test: seed 73, depth 4, the quake at step
// 875 lowers cell 1496 and reroutes the reach downstream of cell 384. Catches: a reach selected
// before the quake shown on the changed drainage, and refusals that do not say what changed.
static void testStaleRegion()
{
    using namespace worldbrowser;
    Session s({73, 4, 875});
    s.advance(874);
    std::string why;
    const RegionRef ref = selectReach(s.world(), 73, 4, 384, &why);
    WB_EXPECT(ref.valid() && why.empty(), "select failed: %s", why.c_str());
    WB_EXPECT(ref.outlet.size() > 2 && s.world().cells[size_t(ref.outlet.back())].h <= 0, "reach at 384 should reach the sea before the quake");
    WB_EXPECT(checkRegion(ref, s.world(), 73, 4).empty(), "fresh region rejected");
    s.advance(1);
    const std::string stale = checkRegion(ref, s.world(), 73, 4);
    WB_EXPECT(contains(stale, "STALE REGION") && contains(stale, "1496") && contains(stale, "874"), "quake not reported: %s", stale.c_str());
    // Reselecting on the new world is accepted.
    const RegionRef again = selectReach(s.world(), 73, 4, 384);
    WB_EXPECT(again.valid() && checkRegion(again, s.world(), 73, 4).empty(), "reselect rejected");
    // Other refusals.
    WB_EXPECT(contains(checkRegion(again, s.world(), 74, 4), "SEED 73 DEPTH 4"), "seed mismatch accepted");
    RegionRef ahead = again;
    ahead.step = s.step() + 10;
    WB_EXPECT(contains(checkRegion(ahead, s.world(), 73, 4), "AHEAD OF THIS WORLD"), "future region accepted");
    std::string seaWhy;
    int sea = 0;
    while (s.world().cells[size_t(sea)].h > 0)
        ++sea;
    WB_EXPECT(!selectReach(s.world(), 73, 4, sea, &seaWhy).valid() && contains(seaWhy, "SEA"), "sea reach accepted");
    WB_EXPECT(!selectReach(s.world(), 73, 4, 999999, &seaWhy).valid() && contains(seaWhy, "999999"), "missing cell accepted");
}

// Outlets on every land cell end at the sea or a sink, without loops. Catches a cyclic drainage
// graph hanging the browser, and a reach that stops early.
static void testOutlets()
{
    using namespace worldbrowser;
    Session s({73, 3, 240});
    s.advance(240);
    const auto& w = s.world();
    int toSea = 0, land = 0;
    for (int i = 0; i < w.size(); ++i)
    {
        if (w.cells[size_t(i)].h <= 0)
            continue;
        ++land;
        const auto path = outletPath(w, i);
        WB_EXPECT(!path.empty() && path.front() == i && int(path.size()) <= w.size(), "path from %d", i);
        const auto& last = w.cells[size_t(path.back())];
        WB_EXPECT(last.h <= 0 || last.down < 0, "path from %d stops at %d which still drains", i, path.back());
        std::set<int> seen(path.begin(), path.end());
        WB_EXPECT(seen.size() == path.size(), "loop from %d", i);
        toSea += last.h <= 0;
    }
    WB_EXPECT(land > 0 && toSea > land / 4, "only %d of %d land cells reach the sea", toSea, land);
}

// Layers and the provider seam. Catches: technical layers shown by default, a layer that claims
// data before the model has it, and a sibling's provider failing to replace the default.
static void testLayers()
{
    using namespace worldbrowser;
    Layers l = Layers::defaults();
    const char* expected[] = {"coast", "drainage", "basin", "plate", "rainfall", "temperature", "daylight", "life", "biome", "sky"};
    for (const char* id : expected)
        WB_EXPECT(l.find(id), "missing layer %s", id);
    for (const LayerProvider* p : l.visible(false))
        WB_EXPECT(!p->technical() && p->id() != "basin" && p->id() != "plate", "technical layer %s visible by default", p->id().c_str());
    WB_EXPECT(l.visible(true).size() == l.size() && l.visible(false).size() == l.size() - 2, "inspection should add exactly basin and plate");

    Session early({73, 3, 240});
    early.advance(30); // Still in the geological epochs.
    Session late({73, 3, 240});
    late.advance(240);
    int land = 0;
    while (late.world().cells[size_t(land)].h <= 0)
        ++land;
    for (const char* id : {"rainfall", "temperature", "daylight", "sky"})
    {
        WB_EXPECT(!l.find(id)->sample(early.world(), land).supported, "%s supported before climate exists", id);
        const LayerSample s = l.find(id)->sample(late.world(), land);
        WB_EXPECT(s.supported && !s.text.empty() && s.value >= 0 && s.value <= 1, "%s at %d: %s %f", id, land, s.text.c_str(), s.value);
    }
    // Every layer gives text for every cell once the world exists.
    for (const LayerProvider* p : l.visible(true))
        for (int i = 0; i < late.world().size(); i += 37)
            WB_EXPECT(!p->sample(late.world(), i).text.empty(), "%s empty at %d", p->id().c_str(), i);
    // Biome covers land and sea with named classes, and sky reports cloud.
    std::set<int> biomes;
    for (int i = 0; i < late.world().size(); ++i)
        biomes.insert(l.find("biome")->sample(late.world(), i).category);
    WB_EXPECT(biomes.count(0) && biomes.size() >= 4, "only %zu biome classes", biomes.size());
    WB_EXPECT(contains(l.find("sky")->sample(late.world(), land).text, "CLOUD"), "sky text");

    // A sibling slice registers its own biome and a new layer.
    struct Strata final : LayerProvider
    {
        std::string id() const override { return "biome"; }
        std::string label() const override { return "STRATA BIOME"; }
        bool technical() const override { return false; }
        LayerSample sample(const planet::World&, int) const override { return {true, 0.5, 3, "FROM STRATA", Paint::Classes}; }
    };
    const size_t before = l.size();
    l.add(std::make_shared<Strata>());
    WB_EXPECT(l.size() == before && l.find("biome")->label() == "STRATA BIOME", "replacement appended instead of replacing");
    bool used = false;
    for (const LayerProvider* p : l.visible(false))
        used |= p->id() == "biome" && p->sample(late.world(), 0).text == "FROM STRATA";
    WB_EXPECT(used, "replacement not used in the visible list");
}

// Indicators. Catches: tide shown inland, snow on warm ground, a crossing without a bridge, a
// forecast the model cannot make, and two signs sharing a silhouette.
static void testIndicators()
{
    using namespace worldbrowser;
    const Indicators ind = Indicators::defaults();
    Session s({73, 4, 240});
    s.advance(240);
    planet::World w = s.world(); // A copy we can edit.
    int inland = -1, coast = -1, cold = -1, warm = -1;
    for (int i = 0; i < w.size(); ++i)
    {
        const auto& c = w.cells[size_t(i)];
        if (c.h <= 0)
            continue;
        if (inland < 0 && !layers::coastal(w, i))
            inland = i;
        if (coast < 0 && layers::coastal(w, i))
            coast = i;
        if (cold < 0 && c.ice > 0.01 && c.temp < 0)
            cold = i;
        if (warm < 0 && c.temp > 10 && c.water < 1)
            warm = i;
    }
    WB_EXPECT(inland >= 0 && coast >= 0 && cold >= 0 && warm >= 0, "fixture cells %d %d %d %d", inland, coast, cold, warm);
    auto get = [&](int cell, Sign sign) {
        for (const Indicator& i : ind.at(w, cell))
            if (i.sign == sign)
                return i;
        return Indicator{};
    };
    WB_EXPECT(!get(inland, Sign::Tide).supported && contains(get(inland, Sign::Tide).caption, "NO SEA"), "tide inland");
    WB_EXPECT(get(coast, Sign::Tide).supported, "tide on the coast");
    WB_EXPECT(get(cold, Sign::Snow).active && !get(warm, Sign::Snow).active, "snow");
    const Indicator wind = get(warm, Sign::Wind);
    WB_EXPECT(wind.active && wind.bearing >= 0 && wind.bearing < 360 && contains(wind.caption, "WIND BLOWING"), "wind %s", wind.caption.c_str());
    // Wind matches World::weather's rule: within the band it blows east (90°), outside it west.
    const planet::V p = w.grid.points[size_t(warm)];
    const bool band = std::abs(p.z) > .32 && std::abs(p.z) < .72;
    WB_EXPECT(std::abs(wind.bearing - (band ? 90 : 270)) < 1e-6, "wind bearing %f at z %f", wind.bearing, p.z);
    WB_EXPECT(!get(warm, Sign::Crossing).active, "crossing without a bridge");
    WB_EXPECT(w.edit(warm, true) && get(warm, Sign::Crossing).active, "bridge not shown");
    w.cells[size_t(warm)].water = 3;
    WB_EXPECT(get(warm, Sign::Flood).active, "flood not shown");
    // Before the climate exists, nothing claims data.
    Session early({73, 4, 240});
    early.advance(10);
    for (const Indicator& i : ind.at(early.world(), warm))
        WB_EXPECT(i.sign == Sign::Flood || i.sign == Sign::Crossing || !i.supported, "%s supported in the geological epochs", signName(i.sign));
    // No default provider forecasts, and an unsupported forecast is never shown.
    for (const Indicator& i : ind.at(w, warm))
        WB_EXPECT(i.horizonSteps == 0, "%s forecasts", signName(i.sign));
    std::vector<Indicator> withForecast = ind.at(w, warm);
    withForecast.push_back({Sign::Cloud, false, true, 12, 1, 0, "RAIN TOMORROW"});
    for (const Indicator& i : Indicators::shown(withForecast))
        WB_EXPECT(i.caption != "RAIN TOMORROW", "unsupported forecast shown");
    // Shapes are unique.
    std::set<int> shapes;
    for (int i = 0; i < int(Sign::Count); ++i)
        shapes.insert(int(shapeOf(Sign(i))));
    WB_EXPECT(shapes.size() == size_t(Sign::Count), "signs share shapes");
}

// Scales. Catches: zooming that drifts the selected coordinate or rotates the map, and a return that
// loses the rider's yaw.
static void testScales()
{
    using namespace worldbrowser;
    Session s({73, 3, 240});
    s.advance(240);
    const auto& w = s.world();
    Browser b;
    b.openAt(100, 37.5, -142.25);
    WB_EXPECT(b.open() && b.view().scale == Scale::Globe && b.view().focus == 100, "open");
    planet::V east, north;
    tangent(w.grid.points[100], east, north);
    const double rad = 37.5 * 0.017453292519943295;
    const planet::V heading = (north * std::cos(rad) + east * std::sin(rad)).unit();
    for (Scale want : {Scale::Globe, Scale::Regional, Scale::Trail})
    {
        WB_EXPECT(b.view().scale == want, "scale %d", int(b.view().scale));
        const Projection p = projectionOf(w, b.view());
        double x, y;
        WB_EXPECT(p.project(w.grid.points[100], x, y) && std::abs(x) < 1e-9 && std::abs(y) < 1e-9, "focus off centre at %s", scaleName(want));
        // The rider's heading points straight up the screen at every scale.
        const planet::V ahead = (w.grid.points[100] + heading * 0.01).unit();
        p.project(ahead, x, y);
        WB_EXPECT(y > 0 && std::abs(x) < 1e-6 * p.zoom, "heading not up at %s: %f %f", scaleName(want), x, y);
        WB_EXPECT(b.view().bearing == 37.5, "bearing changed");
        b.zoomIn();
    }
    b.zoomIn(); // Trail is the closest.
    WB_EXPECT(b.view().scale == Scale::Trail, "zoomed past trail");
    b.focus(200);
    b.zoomOut();
    WB_EXPECT(b.view().focus == 200 && b.view().scale == Scale::Regional, "zoom out lost focus");
    const double yaw = b.close();
    WB_EXPECT(yaw == -142.25 && !b.open() && b.view().focus == 100 && b.view().bearing == 37.5, "return lost the rider");
    // Bearing from the tangent frame.
    WB_EXPECT(std::abs(bearingOf(w.grid.points[100], heading) - 37.5) < 1e-6, "bearing round trip");
}

// Options, palettes and captions. Catches: high contrast that is not high contrast, colour-only
// signs, captions without text, reduced motion that still animates, and option text that does not
// round-trip.
static void testAccessibility()
{
    using namespace worldbrowser;
    const Palette normal = paletteFor(false), high = paletteFor(true);
    WB_EXPECT(contrast(normal.text, normal.panel) >= 4.5, "normal text contrast %.2f", contrast(normal.text, normal.panel));
    WB_EXPECT(contrast(high.text, high.panel) >= 7 && contrast(high.accent, high.panel) >= 7, "high contrast text");
    WB_EXPECT(contrast(high.dim, high.panel) >= 7, "high contrast secondary text %.2f", contrast(high.dim, high.panel));
    for (size_t i = 0; i < size_t(Sign::Count); ++i)
    {
        WB_EXPECT(contrast(high.sign[i], high.panel) >= 7, "sign %zu %.2f", i, contrast(high.sign[i], high.panel));
        WB_EXPECT(contrast(normal.sign[i], normal.panel) >= 3, "normal sign %zu %.2f", i, contrast(normal.sign[i], normal.panel));
    }
    WB_EXPECT(contrast(high.outlet, high.panel) >= 7 && contrast(high.rider, high.panel) >= 4.5, "map overlays");
    // High contrast ramps span a wider luminance range than the normal ramp.
    const LayerSample lo{true, 0, -1, "x"}, hi{true, 1, -1, "x"};
    WB_EXPECT(contrast(layerColour(lo, true), layerColour(hi, true)) > contrast(layerColour(lo, false), layerColour(hi, false)) &&
                  contrast(layerColour(lo, true), layerColour(hi, true)) >= 7,
              "high contrast ramp");
    // Neighbouring hashed categories alternate light and dark in high contrast.
    const LayerSample a{true, 0, 4, "BASIN 4", Paint::Hashed}, b{true, 0, 5, "BASIN 5", Paint::Hashed};
    WB_EXPECT(contrast(layerColour(a, true), layerColour(b, true)) >= 3, "categories blur");

    Options o;
    Indicator flood{Sign::Flood, true, true, 0, 1, 0, "FLOOD WATER HERE"};
    WB_EXPECT(captionFor(flood, o) == "[TRIANGLE] FLOOD WATER HERE", "caption %s", captionFor(flood, o).c_str());
    o.shapeSigns = false;
    WB_EXPECT(captionFor(flood, o) == "FLOOD WATER HERE", "plain caption");
    WB_EXPECT(transitionSeconds(o) > 0, "motion by default");
    o.reducedMotion = true;
    WB_EXPECT(transitionSeconds(o) == 0, "reduced motion still animates");
    o = {true, true, false, true, 0};
    WB_EXPECT(parseOptions(optionsText(o)) == o, "options round trip");
    WB_EXPECT(!parseOptions("captions=1").has_value() && !parseOptions("captions=1 contrast=1 signs=1 reduced=1 foliage=7"), "bad options accepted");
    // Caption backing: high contrast stays readable on a white sky; the normal style does not claim to.
    WB_EXPECT(captionContrastOnBright(captionStyle({true, true, true, false, 2})) >= 7, "high contrast captions on a bright sky");
    WB_EXPECT(captionContrastOnBright(captionStyle({true, false, true, false, 2})) < 4.5, "normal captions should differ from high contrast");
    WB_EXPECT(captionStyle({true, true, true, false, 2}).scale > captionStyle({}).scale, "high contrast captions not larger");
    // Zoom animation: reduced motion jumps, normal motion eases from the old zoom.
    ZoomAnim z;
    z.retarget(10, 6, transitionSeconds(Options{}));
    WB_EXPECT(z.at(10) == 1 && z.at(10.1) > 1 && z.at(10.1) < 6 && z.at(11) == 6, "eased zoom %f", z.at(10.1));
    Options reduced;
    reduced.reducedMotion = true;
    z.retarget(20, 24, transitionSeconds(reduced));
    WB_EXPECT(z.at(20) == 24, "reduced motion animated the zoom");
    WB_EXPECT(foliageScale(0) < foliageScale(1) && foliageScale(1) < foliageScale(2) && foliageScale(2) == 1, "foliage");
}

// Authority. Catches: a joining client changing the host's generation, and a new world swapped under
// riders standing on the old one.
static void testAuthority()
{
    using namespace worldbrowser;
    const Settings next{74, 4, 240};
    for (Request r : {Request::Pause, Request::Resume, Request::NewWorld})
        WB_EXPECT(contains(authorize(false, r, false, &next), "ONLY THE HOST"), "guest request %d allowed", int(r));
    WB_EXPECT(authorize(true, Request::Pause, true).empty() && authorize(true, Request::Resume, true).empty(), "host pause refused");
    WB_EXPECT(contains(authorize(true, Request::NewWorld, true, &next), "RESTART THE SERVER"), "new world under riders");
    WB_EXPECT(authorize(true, Request::NewWorld, false, &next).empty(), "host new world refused");
    const Settings bad{74, 9, 240};
    WB_EXPECT(contains(authorize(true, Request::NewWorld, false, &bad), "DEPTH"), "bad settings accepted");
    WB_EXPECT(ageText(30) == "150 MILLION YEARS" && ageText(64) == "300 MILLION YEARS, 1 DAYS 0 HOURS", "age %s", ageText(64).c_str());
}

int main()
{
    testBudgetResume();
    testIncompatibleSaves();
    testStaleRegion();
    testOutlets();
    testLayers();
    testIndicators();
    testScales();
    testAccessibility();
    testAuthority();
    if (failures)
    {
        std::printf("%d WorldBrowser check(s) failed\n", failures);
        return 1;
    }
    std::printf("WorldBrowser offline tests passed\n");
    return 0;
}
