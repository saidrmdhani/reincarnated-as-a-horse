// Offline checks for the tidal coast (#36). Each check names the bug it catches.
//   ./Tools/TidalCoast/build.sh            run every check
//   build/tidal-coast-tests --map [step]   print the coast's zones and water as text
#include "Features/TidalCoast/TidalCoast.h"

#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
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

genfield::Field authoredField(int px = 4, int py = 4)
{
    genfield::Field f;
    f.layout.patchesX = px, f.layout.patchesY = py;
    return f;
}

std::shared_ptr<const coast::Ground> buildAuthored(int px = 4, int py = 4, coast::Site site = coast::authored())
{
    const coast::Built b = coast::build(authoredField(px, py), site);
    if (!b.ok())
        std::printf("build failed: %s\n", b.error.c_str());
    return b.ground;
}

struct Lattice
{
    const coast::Ground& g;
    int64_t nx = 0, ny = 0;
    std::vector<double> h;
    explicit Lattice(const coast::Ground& ground, double cell = 50) : g(ground)
    {
        const genfield::Layout& l = g.layout();
        nx = int64_t(l.patchesX * l.patchSize / cell), ny = int64_t(l.patchesY * l.patchSize / cell);
        h.resize(size_t((nx + 1) * (ny + 1)));
        for (int64_t j = 0; j <= ny; ++j)
            for (int64_t i = 0; i <= nx; ++i)
                h[size_t(j * (nx + 1) + i)] = g.height(x(i), y(j));
    }
    double x(int64_t i) const { return g.layout().originX + double(i) * g.layout().patchSize * g.layout().patchesX / double(nx); }
    double y(int64_t j) const { return g.layout().originY + double(j) * g.layout().patchSize * g.layout().patchesY / double(ny); }
    double at(int64_t i, int64_t j) const { return h[size_t(j * (nx + 1) + i)]; }
};

bool insideWall(const coast::Wall& w, double x, double y, double margin)
{
    const double yaw = w.yaw * genfield::dm::kPi / 180, c = std::cos(yaw), s = std::sin(yaw);
    const double dx = x - w.x, dy = y - w.y;
    const double along = dx * c + dy * s, across = -dx * s + dy * c;
    return std::abs(along) <= w.halfLength + margin && std::abs(across) <= w.halfWidth + margin;
}

bool segmentsCross(coast::P2 a, coast::P2 b, coast::P2 c, coast::P2 d)
{
    auto cross = [](coast::P2 o, coast::P2 p, coast::P2 q) { return (p.x - o.x) * (q.y - o.y) - (p.y - o.y) * (q.x - o.x); };
    const double d1 = cross(c, d, a), d2 = cross(c, d, b), d3 = cross(a, b, c), d4 = cross(a, b, d);
    return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0));
}

// ------------------------------------------------------------------------------------------------

// Catches a tide formula that drifts from the planet's own (planet::System::tide).
void tideIsThePlanetsTide()
{
    const planetground::Snapshot snap = planetground::simulate(73, 3, 80);
    const coast::Sky sky = coast::skyOf(snap.world->sky);
    expect(sky.source == "planet", "tide: the planet's sky is read after it has advanced");
    for (int k = 0; k < 20; ++k)
    {
        const planet::V p = planet::direction(9, k);
        const double ours = coast::rawTide(sky, p, 0), theirs = snap.world->sky.tide(p);
        expect(std::abs(ours - theirs) < 1e-12, "tide: step 0 equals planet::System::tide", fmt("%.12f vs %.12f", ours, theirs));
    }
}

// Catches a clock that is not a pure function of the step (a late joiner would see another tide),
// a range that does not cover the shortcut, and a cycle that is not semi-diurnal.
void tideClock()
{
    const coast::Tide a, b;
    for (int64_t s : {0, 1, 77, 131, 132, 1000, 2639, 2640, 99999})
        expect(a.level(s) == b.level(s), "tide: a fresh clock gives the same level at the same step", fmt("step %.0f", double(s)));
    expect(a.highest() - a.lowest() > 150 && a.highest() - a.lowest() < 170, "tide: the authored spring range is about 1.6 m",
           fmt("%.1f", a.highest() - a.lowest()));
    expect(std::abs(a.level(a.springHigh()) - a.highest()) < 1e-9, "tide: springHigh is the window's highest step");
    // Two highs per lunar day: count local maxima over one lunar day.
    int highs = 0;
    for (int s = 1; s <= coast::kLunarDay; ++s)
        highs += a.level(s) > a.level(s - 1) && a.level(s) >= a.level(s + 1);
    expect(highs == 2, "tide: two high waters per lunar day", fmt("%.0f", double(highs)));
    // Springs and neaps: the high waters of a window differ.
    double hiMax = -1e9, hiMin = 1e9;
    for (int s = 1; s < coast::kWindow; ++s)
        if (a.level(s) > a.level(s - 1) && a.level(s) >= a.level(s + 1))
            hiMax = std::max(hiMax, a.level(s)), hiMin = std::min(hiMin, a.level(s));
    expect(hiMax - hiMin > 30, "tide: spring and neap high waters differ", fmt("%.1f", hiMax - hiMin));
    expect(a.exposure(a.lowest() - 1) == 0 && a.exposure(a.highest() + 1) == 1, "tide: exposure is 0 below all water, 1 above it");
    const double mid = a.exposure(a.msl());
    expect(mid > 0.3 && mid < 0.7, "tide: ground at mean sea level is out about half the time", fmt("%.2f", mid));
    expect(a.lastHigh(500) >= a.level(500) && a.lastLow(500) <= a.level(500), "tide: last high and low bracket the level");
}

// The acceptance check: opposite sides of a cube edge at high and low water. Catches a tide or sea
// level read from face coordinates instead of the point on the sphere: the same beach would
// submerge on one face and not the other.
void cubeEdgeBeach()
{
    const planetground::Snapshot snap = planetground::simulate(74, 4, 240);
    const planetground::Scale scale;
    const double S = planetground::cmPerFaceUnit(scale);
    const planetground::Ground g0(snap, 0, scale, 2, S, 0), g1(snap, 1, scale, 2, 0, S);
    const coast::Sky sky = coast::skyOf(snap.world->sky);
    // Find a coastal stretch of the edge (face 0 u = 1 is face 1 v = 1).
    double coastT = 2;
    for (double t = -0.95; t < 0.95 && coastT > 1; t += 0.0005)
    {
        const double e = g0.height(S, t * S) - 2, n = g0.height(S, (t + 0.0005) * S) - 2;
        if ((e < 0) != (n < 0))
            coastT = t;
    }
    expect(coastT <= 1, "cube edge: seed 74 has a coast on the face 0 / face 1 edge");
    if (coastT > 1)
        return;
    int samples = 0, flips = 0, wetHigh = 0, wetLow = 0, mismatches = 0;
    const coast::Tide reference(sky, planet::cube(0, 1, coastT), 2);
    const int high = reference.springHigh(), low = reference.springLow();
    for (int k = -400; k <= 400; ++k)
    {
        const double t = coastT + k * 2000.0 / S; // 20 m apart along the edge.
        const double h0 = g0.height(S, t * S), h1 = g1.height(t * S, S);
        const coast::Tide t0(sky, planet::cube(0, 1, t), 2), t1(sky, planet::cube(1, t, 1), 2);
        for (int step : {high, low})
        {
            const bool under0 = h0 < t0.level(step), under1 = h1 < t1.level(step);
            mismatches += under0 != under1;
        }
        const bool high0 = h0 < t0.level(high), low0 = h0 < t0.level(low);
        wetHigh += high0, wetLow += low0, flips += high0 != low0;
        ++samples;
        expect(h0 == h1, "cube edge: both faces build the same height at the same point", fmt("t %.6f: %.4f vs %.4f", t, h0, h1));
    }
    expect(mismatches == 0, "cube edge: the same points submerge on both faces at high and at low water", fmt("%.0f mismatches", mismatches));
    expect(flips > 0 && wetHigh > wetLow, "cube edge: some beach is covered at high water and bare at low water",
           fmt("%.0f flip of %.0f; wet high %.0f, low %.0f", flips, samples, wetHigh, wetLow));
    std::printf("cube edge: %d points, %d intertidal, wet at high %d, at low %d, range %.0f cm\n", samples, flips, wetHigh, wetLow,
                reference.highest() - reference.lowest());
}

// Catches a coast that dips under the arena floor, changes between builds, or ignores the field.
void builds()
{
    auto g = buildAuthored();
    expect(g != nullptr, "build: the authored 4 x 4 field holds the coast");
    if (!g)
        return;
    const coast::Built small = coast::build(authoredField(2, 1), coast::authored());
    expect(!small.ok(), "build: a 2 x 1 field is refused with a reason");
    auto again = buildAuthored();
    expect(coast::groundDigest(*g) == coast::groundDigest(*again), "build: two builds give the same digest");
    const Lattice lat(*g);
    double lowest = 1e300;
    for (double v : lat.h)
        lowest = std::min(lowest, v);
    expect(lowest >= g->baseZ() - 1e-9, "build: no ground under baseZ (the arena floor)", fmt("%.2f", lowest));
    // Another seaward direction and a wider field still build, and differ.
    coast::Site turned = coast::authored();
    turned.dirX = 0, turned.dirY = 1;
    auto t = buildAuthored(4, 6, turned);
    expect(t && coast::groundDigest(*t) != coast::groundDigest(*g), "build: another seaward direction builds a different coast");
    // Genfield surfaces built per patch in two orders agree.
    const genfield::Field f = coast::build(authoredField(), coast::authored()).field;
    const genfield::Surface whole = genfield::build(f, genfield::fixtureRegion(f));
    const genfield::Surface last = genfield::build(f, genfield::patchRegion(f, 3, 3));
    const int64_t n = genfield::cellsPerPatch(f.layout), w = 4 * n + 1;
    bool same = true;
    for (int64_t j = 0; j <= n; ++j)
        for (int64_t i = 0; i <= n; ++i)
            same &= whole.heights[size_t((3 * n + j) * w + 3 * n + i)] == last.heights[size_t(j * (n + 1) + i)];
    expect(same, "build: a patch built alone matches the whole field");
}

// A late arrival sees the current tide; the shortcut closes at high water and opens at low water.
void shortcut()
{
    auto g = buildAuthored();
    const coast::Tide& t = g->tide();
    expect(g->closedAt(t.springHigh()), "shortcut: closed at spring high water", fmt("crest depth %.1f", g->crestDepth(t.highest())));
    expect(!g->closedAt(t.springLow()), "shortcut: open at spring low water", fmt("crest depth %.1f", g->crestDepth(t.lowest())));
    int closed = 0, opens = 0;
    for (int s = 0; s < coast::kWindow; ++s)
    {
        closed += g->closedAt(s);
        opens += s > 0 && g->closedAt(s - 1) && !g->closedAt(s);
    }
    expect(closed > 0 && closed < coast::kWindow && opens > 5, "shortcut: it closes and opens again with the tides",
           fmt("closed %.0f of %.0f steps, opens %.0f times", closed, coast::kWindow, opens));
    // The digest a late joiner computes from the step alone matches, and steps differ.
    auto late = buildAuthored();
    for (int s : {0, 50, 51, 1234})
        expect(coast::tideDigest(*g, s) == coast::tideDigest(*late, s), "late join: the tide digest is a function of the step");
    expect(coast::tideDigest(*g, 50) != coast::tideDigest(*g, 51), "late join: consecutive steps differ");
    std::printf("shortcut: closed %d of %d steps; crest %.1f, spring high %.1f, low %.1f\n", closed, coast::kWindow, g->crestHeight(),
                t.highest(), t.lowest());
}

// Catches a rider held at the closed shortcut with no room to turn round: the horse's 312 cm body
// pivots about its middle (its corners reach 162 cm), with its lowest box 46 cm above the hooves, and
// rotation is refused where that box would touch ground or a wall. From either side, everywhere a
// rider can be held (200-450 cm along the route from the crest), the 165 cm circle round it is clear.
void turningRoom()
{
    auto g = buildAuthored();
    const coast::Line route = g->lowRoute();
    const coast::P2 c = g->crest();
    const double crestT = coast::detail::nearest(route, c.x, c.y).t;
    const std::vector<coast::Wall> rim = g->rimWalls(), closure = g->closureWalls();
    auto at = [&](double t) {
        for (size_t k = 0; k + 1 < route.p.size(); ++k)
            if (t <= route.s[k + 1] || k + 2 == route.p.size())
            {
                const double u = std::clamp((t - route.s[k]) / std::max(route.s[k + 1] - route.s[k], 1e-9), 0.0, 1.0);
                return coast::P2{coast::detail::lerp(route.p[k].x, route.p[k + 1].x, u), coast::detail::lerp(route.p[k].y, route.p[k + 1].y, u)};
            }
        return route.p.back();
    };
    int blocked = 0, checked = 0;
    double worst = 1e300;
    for (int side = -1; side <= 1; side += 2)
        for (double d = 200; d <= 450; d += 25)
        {
            const coast::P2 p = at(crestT + side * d);
            const double feet = g->builtHeight(p.x, p.y);
            bool clear = true;
            for (double r = 15; r <= 165; r += 15)
                for (int k = 0; k < 48; ++k)
                {
                    const double ang = 2 * genfield::dm::kPi * k / 48, x = p.x + r * std::cos(ang), y = p.y + r * std::sin(ang);
                    const double rise = g->builtHeight(x, y) - feet;
                    bool wall = false;
                    for (const coast::Wall& w : rim)
                        wall |= insideWall(w, x, y, 0);
                    for (const coast::Wall& w : closure)
                        wall |= insideWall(w, x, y, 0);
                    if (rise > 40 || wall)
                    {
                        clear = false;
                        worst = std::min(worst, r);
                    }
                }
            blocked += !clear;
            ++checked;
        }
    expect(blocked == 0, "turning room: a horse held at the closed shortcut can turn round",
           fmt("%.0f of %.0f hold points blocked, nearest obstacle %.0f cm", blocked, checked, worst));
}

// Catches a low route with a hollow a rider could be trapped in, and walls that leave no way out.
void escape()
{
    auto g = buildAuthored();
    const coast::Line route = g->lowRoute();
    const coast::P2 c = g->crest();
    const double crestT = coast::detail::nearest(route, c.x, c.y).t;
    double prevBay = -1e9, prevInlet = -1e9;
    bool monotone = true;
    for (double d = 0; d <= std::max(crestT, route.s.back() - crestT); d += 25)
    {
        auto at = [&](double t) {
            const coast::Line::Near n{};
            (void)n;
            for (size_t k = 0; k + 1 < route.p.size(); ++k)
                if (t <= route.s[k + 1] || k + 2 == route.p.size())
                {
                    const double u = std::clamp((t - route.s[k]) / std::max(route.s[k + 1] - route.s[k], 1e-9), 0.0, 1.0);
                    return coast::P2{coast::detail::lerp(route.p[k].x, route.p[k + 1].x, u), coast::detail::lerp(route.p[k].y, route.p[k + 1].y, u)};
                }
            return route.p.back();
        };
        if (d <= crestT)
        {
            const coast::P2 p = at(crestT - d);
            const double h = g->height(p.x, p.y);
            monotone &= h >= prevBay - 2;
            prevBay = h;
        }
        if (crestT + d <= route.s.back())
        {
            const coast::P2 p = at(crestT + d);
            const double h = g->height(p.x, p.y);
            monotone &= h >= prevInlet - 2;
            prevInlet = h;
        }
    }
    expect(monotone, "escape: the low route rises from its crest to both ends");
    // Flood fill on a 50 cm lattice: from every wet point near the shortcut, a horse that steps up at
    // most 30 cm per 50 cm and never crosses a wall reaches dry ground, at every tide.
    const Lattice lat(*g);
    const std::vector<coast::Wall> rim = g->rimWalls(), closure = g->closureWalls();
    const coast::Tide& t = g->tide();
    int checkedSteps = 0, trapped = 0;
    for (int s = 0; s < 2 * coast::kCycle; s += 6)
    {
        const double level = t.level(s);
        const bool shut = g->closedAt(s);
        auto blocked = [&](int64_t i, int64_t j) {
            const double x = lat.x(i), y = lat.y(j);
            for (const coast::Wall& w : rim)
                if (insideWall(w, x, y, 10))
                    return true;
            if (shut)
                for (const coast::Wall& w : closure)
                    if (insideWall(w, x, y, 10))
                        return true;
            return false;
        };
        std::vector<char> reach(lat.h.size(), 0);
        std::deque<std::pair<int64_t, int64_t>> open;
        // Seed from dry ground and flood backwards: a wet cell is safe if it can step to a safe cell.
        for (int64_t j = 0; j <= lat.ny; ++j)
            for (int64_t i = 0; i <= lat.nx; ++i)
                if (lat.at(i, j) > level + 5 && !blocked(i, j))
                    reach[size_t(j * (lat.nx + 1) + i)] = 1, open.push_back({i, j});
        while (!open.empty())
        {
            const auto [i, j] = open.front();
            open.pop_front();
            const int di[] = {1, -1, 0, 0}, dj[] = {0, 0, 1, -1};
            for (int k = 0; k < 4; ++k)
            {
                const int64_t a = i + di[k], b = j + dj[k];
                if (a < 0 || b < 0 || a > lat.nx || b > lat.ny || reach[size_t(b * (lat.nx + 1) + a)] || blocked(a, b))
                    continue;
                // From (a, b) the horse steps to (i, j): at most 30 cm up.
                if (lat.at(i, j) - lat.at(a, b) > 30)
                    continue;
                reach[size_t(b * (lat.nx + 1) + a)] = 1;
                open.push_back({a, b});
            }
        }
        for (int64_t j = 0; j <= lat.ny; ++j)
            for (int64_t i = 0; i <= lat.nx; ++i)
            {
                const double x = lat.x(i), y = lat.y(j);
                if (coast::detail::nearest(route, x, y).distance > 250 || lat.at(i, j) > level || blocked(i, j))
                    continue;
                if (!reach[size_t(j * (lat.nx + 1) + i)])
                    ++trapped;
            }
        ++checkedSteps;
    }
    expect(trapped == 0, "escape: every wet point by the shortcut can walk to dry ground at every tide", fmt("%.0f trapped", trapped));
    std::printf("escape: %d tide steps checked over two cycles, %d trapped\n", checkedSteps, trapped);
}

// Catches a high route that floods, is too steep, or crosses the closure line.
void highRoute()
{
    auto g = buildAuthored();
    const coast::Line route = g->highRoute();
    const coast::Tide& t = g->tide();
    double minClear = 1e300, maxSlope = 0;
    coast::P2 prev = route.p.front();
    double prevH = g->height(prev.x, prev.y);
    for (size_t k = 0; k + 1 < route.p.size(); ++k)
    {
        const coast::P2 a = route.p[k], b = route.p[k + 1];
        const double len = coast::detail::hypot2(b.x - a.x, b.y - a.y);
        for (double d = 0; d <= len; d += 50)
        {
            const coast::P2 p{coast::detail::lerp(a.x, b.x, d / len), coast::detail::lerp(a.y, b.y, d / len)};
            const double h = g->height(p.x, p.y);
            minClear = std::min(minClear, h - t.highest());
            const double run = coast::detail::hypot2(p.x - prev.x, p.y - prev.y);
            if (run > 1)
                maxSlope = std::max(maxSlope, std::atan(std::abs(h - prevH) / run) * 180 / genfield::dm::kPi);
            prev = p, prevH = h;
        }
    }
    expect(minClear > 30, "high route: at least 30 cm above spring high water everywhere", fmt("%.1f", minClear));
    expect(maxSlope < 24, "high route: no climb steeper than 24 degrees", fmt("%.1f", maxSlope));
    const std::vector<coast::Wall> closure = g->closureWalls();
    bool crosses = false;
    for (const coast::Wall& w : closure)
        for (size_t k = 0; k + 1 < route.p.size(); ++k)
        {
            const double yaw = w.yaw * genfield::dm::kPi / 180;
            const coast::P2 a{w.x - std::cos(yaw) * w.halfLength, w.y - std::sin(yaw) * w.halfLength};
            const coast::P2 b{w.x + std::cos(yaw) * w.halfLength, w.y + std::sin(yaw) * w.halfLength};
            crosses |= segmentsCross(a, b, route.p[k], route.p[k + 1]);
        }
    expect(!crosses, "high route: never crosses the closure walls");
    // The low route does cross them, at its crest.
    const coast::Line low = g->lowRoute();
    bool lowCrosses = false;
    for (const coast::Wall& w : closure)
        for (size_t k = 0; k + 1 < low.p.size(); ++k)
        {
            const double yaw = w.yaw * genfield::dm::kPi / 180;
            const coast::P2 a{w.x - std::cos(yaw) * (w.halfLength + 30), w.y - std::sin(yaw) * (w.halfLength + 30)};
            const coast::P2 b{w.x + std::cos(yaw) * (w.halfLength + 30), w.y + std::sin(yaw) * (w.halfLength + 30)};
            lowCrosses |= segmentsCross(a, b, low.p[k], low.p[k + 1]);
        }
    expect(lowCrosses, "low route: crosses the closure walls at its crest");
    std::printf("high route: %.0f cm above spring high water at least, steepest %.1f degrees\n", minClear, maxSlope);
}

// No phantom water collision: walls only over real water or a real drop.
void walls()
{
    auto g = buildAuthored();
    const coast::Tide& t = g->tide();
    const std::vector<coast::Wall> rim = g->rimWalls(), closure = g->closureWalls();
    expect(!rim.empty() && !closure.empty(), "walls: the coast plans rim and closure walls");
    int phantom = 0, buried = 0;
    for (const coast::Wall& w : rim)
    {
        const double yaw = w.yaw * genfield::dm::kPi / 180;
        bool justified = false;
        for (int k = -4; k <= 4; ++k)
        {
            const double x = w.x + std::cos(yaw) * w.halfLength * k / 4.5, y = w.y + std::sin(yaw) * w.halfLength * k / 4.5;
            const double h = g->height(x, y);
            // Water that never leaves is checked against the water itself, not the wall's own rule.
            const stream::Water lowest = g->water(x, y, t.lowest());
            justified |= h - g->baseZ() > 60 || (lowest.wet && lowest.depth > 20);
            // Catches a wall sized from its lowest ground only, buried under a plateau beside a drop.
            buried += h > w.z + w.halfHeight - 160 || h < w.z - w.halfHeight - 1;
        }
        phantom += !justified;
        expect(g->canonA(w.x, w.y) > -g->halfAlong() + 100 || std::abs(g->canonQ(w.x, w.y)) > g->halfAcross() - 100,
               "walls: no rim wall across the landward rim");
    }
    expect(phantom == 0, "walls: every rim wall stands over water that never leaves or a drop over 60 cm", fmt("%.0f phantom", phantom));
    expect(buried == 0, "walls: every rim wall reaches from under the ground to 160 cm over its highest point", fmt("%.0f samples out", buried));
    // Closure walls: under each one, whenever they are on, every point is under water or on a cliff face
    // steeper than 45 degrees (the first wall's root in the headland), never walkable dry ground.
    int dryOn = 0;
    for (int s = 0; s < coast::kWindow; s += 3)
    {
        if (!g->closedAt(s))
            continue;
        const double level = t.level(s);
        for (const coast::Wall& w : closure)
        {
            const double yaw = w.yaw * genfield::dm::kPi / 180, ux = std::cos(yaw), uy = std::sin(yaw);
            for (int k = -2; k <= 2; ++k)
            {
                const double x = w.x + ux * w.halfLength * k / 2.5, y = w.y + uy * w.halfLength * k / 2.5;
                const double h = g->height(x, y);
                const double slope = std::abs(g->height(x + 25 * ux, y + 25 * uy) - g->height(x - 25 * ux, y - 25 * uy)) / 50;
                dryOn += h >= level && slope < 1;
            }
        }
    }
    expect(dryOn == 0, "walls: closure walls are on only over water", fmt("%.0f dry", dryOn));
    for (size_t k = 0; k + 1 < closure.size(); ++k)
    {
        const double gap = coast::detail::hypot2(closure[k + 1].x - closure[k].x, closure[k + 1].y - closure[k].y);
        expect(gap < closure[k].halfLength + closure[k + 1].halfLength, "walls: closure walls overlap");
    }
    // The closure line reaches a rim wall at the seaward rim, so the shortcut cannot be waded round.
    const coast::Wall& last = closure.back();
    bool meets = false;
    for (const coast::Wall& w : rim)
        meets |= coast::detail::hypot2(w.x - last.x, w.y - last.y) < w.halfLength + last.halfLength + 30;
    expect(meets, "walls: the closure line meets the seaward rim wall");
    // Water itself has no collision; the sheet covers only cells with water in them.
    const auto sheet = stream::waterSheetOf(g->sheet(t.highest()), g->layout(), genfield::fixtureRegion(coast::build(authoredField(), coast::authored()).field));
    int dryCells = 0;
    for (size_t k = 0; k + 5 < sheet.size(); k += 6)
    {
        bool anyWet = false;
        for (size_t v = k; v < k + 6; ++v)
            anyWet |= sheet[v].depth > 0.5;
        dryCells += !anyWet;
    }
    expect(dryCells == 0, "walls: the water sheet has no cell without water", fmt("%.0f", dryCells));
    std::printf("walls: %zu rim, %zu closure; sheet %zu triangles at spring high water\n", rim.size(), closure.size(), sheet.size() / 3);
    // The cached sheet the game draws is the same as the one from the water query. Catches a cache
    // that drifts from water(): the drawn sea would not match what the readings say.
    const genfield::Field f = coast::build(authoredField(), coast::authored()).field;
    for (int s : {t.springHigh(), t.springLow(), 77})
        expect(g->sheetAt(t.level(s), genfield::fixtureRegion(f)) == stream::waterSheetOf(g->sheet(t.level(s)), g->layout(), genfield::fixtureRegion(f)),
               "walls: the cached water sheet matches the water query");
    // Built heights match the field's own triangles.
    double gap = 0;
    for (int k = 0; k < 500; ++k)
    {
        const double x = f.layout.originX + 4000 * genfield::unit(genfield::mix(uint64_t(k))), y = f.layout.originY + 4000 * genfield::unit(genfield::mix(uint64_t(k) + 999));
        gap = std::max(gap, std::abs(g->builtHeight(x, y) - genfield::surfaceHeight(f, x, y)));
    }
    expect(gap < 1e-9, "walls: built heights match the field's triangles", fmt("%.2e", gap));
}

// Catches sea water drawn where the sea cannot reach: the landward ramp's foot is under the tide
// line but inland, and must stay dry; any other cut-off hollow is a design error.
void seaConnected()
{
    auto g = buildAuthored();
    const coast::Tide& t = g->tide();
    const Lattice lat(*g);
    const double level = t.highest();
    int inland = 0, cut = 0, open = 0;
    std::string where;
    for (int64_t j = 0; j <= lat.ny; ++j)
        for (int64_t i = 0; i <= lat.nx; ++i)
        {
            const double x = lat.x(i), y = lat.y(j);
            const coast::Zone z = g->zoneAt(x, y);
            const bool own = z == coast::Zone::RockPool || z == coast::Zone::SpringPool || z == coast::Zone::River;
            const bool rampFoot = g->canonA(x, y) < -g->halfAlong() + g->design().ramp;
            if (lat.at(i, j) >= level || own)
                continue;
            if (g->seaOpen(x, y))
            {
                ++open;
                continue;
            }
            if (rampFoot)
            {
                inland += g->water(x, y, level).wet;
                continue;
            }
            if (cut++ < 5)
                where += fmt(" (%.0f, %.0f)", g->canonA(x, y), g->canonQ(x, y)) + coast::name(z);
        }
    expect(cut == 0, "sea: every point under spring high water is open to the sea, or a pool, the river or the landward ramp", fmt("%.0f cut off:", cut) + where);
    expect(inland == 0, "sea: the landward ramp's foot stays dry at spring high water", fmt("%.0f wet", inland));
    expect(open > 1000, "sea: the sea covers the bay", fmt("%.0f", open));
}

// Wrack on the last high-water line, shells between the waters, driftwood high up.
void strandline()
{
    auto g = buildAuthored();
    const coast::Tide& t = g->tide();
    int wrack = 0, bad = 0;
    std::set<std::pair<int64_t, int64_t>> springLine, neapLine;
    int springStep = t.springHigh(), neapStep = -1;
    double neapHigh = 1e9;
    for (int s = 1; s < coast::kWindow; ++s)
        if (t.level(s) > t.level(s - 1) && t.level(s) >= t.level(s + 1) && t.level(s) < neapHigh)
            neapHigh = t.level(s), neapStep = s;
    for (int s : {springStep, springStep + 40, neapStep, neapStep + 70})
    {
        const double high = t.lastHigh(s), low = t.lastLow(s);
        for (const coast::Item& it : g->items(s))
        {
            const double h = g->builtHeight(it.x, it.y);
            const coast::Zone z = g->zoneAt(it.x, it.y);
            switch (it.kind)
            {
            case coast::Item::Wrack:
                ++wrack;
                if (std::abs(h - high) > 8 || (z != coast::Zone::Beach && z != coast::Zone::Dune && z != coast::Zone::Shoal && z != coast::Zone::TidalFlat &&
                       z != coast::Zone::Spit && z != coast::Zone::Land))
                    std::printf("  wrack at (%.0f, %.0f) h %.1f high %.1f %s\n", g->canonA(it.x, it.y), g->canonQ(it.x, it.y), h, high, coast::name(z));
                bad += std::abs(h - high) > 8;
                bad += z != coast::Zone::Beach && z != coast::Zone::Dune && z != coast::Zone::Shoal && z != coast::Zone::TidalFlat &&
                       z != coast::Zone::Spit && z != coast::Zone::Land;
                (s == springStep ? springLine : neapLine).insert({std::llround(it.x / 10), std::llround(it.y / 10)});
                if (s == neapStep)
                    neapLine.insert({std::llround(it.x / 10), std::llround(it.y / 10)});
                break;
            case coast::Item::Shells:
                bad += h < low - 8 || h > high + 8;
                break;
            case coast::Item::Driftwood:
                bad += h < t.highest() - 8;
                if (h < t.highest() - 8)
                    std::printf("  driftwood at (%.0f, %.0f) h %.1f\n", g->canonA(it.x, it.y), g->canonQ(it.x, it.y), h);
                break;
            case coast::Item::Barnacles:
                bad += h < t.msl() - 10 || h > t.highest() + 10;
                if (h < t.msl() - 10 || h > t.highest() + 10)
                    std::printf("  barnacles at (%.0f, %.0f) h %.1f\n", g->canonA(it.x, it.y), g->canonQ(it.x, it.y), h);
                break;
            default:
                break;
            }
        }
    }
    expect(wrack > 40, "strandline: wrack lies along the beach", fmt("%.0f", wrack));
    expect(bad == 0, "strandline: wrack on the last high-water line, shells between the waters, driftwood high, barnacles on the band",
           fmt("%.0f misplaced", bad));
    expect(springLine != neapLine, "strandline: the wrack moves between a spring and a neap high water");
    // Ids are stable for the same step.
    const auto a = g->items(springStep), b = g->items(springStep);
    bool same = a.size() == b.size();
    for (size_t k = 0; same && k < a.size(); ++k)
        same = a[k].id == b[k].id && a[k].x == b[k].x;
    expect(same, "strandline: the same step places the same items");
}

// Depth colours darken with depth; breakers face the shore; stacks stand out against the sky.
void seaArt()
{
    auto g = buildAuthored();
    const coast::Tide& t = g->tide();
    double prevLum = 1e9;
    bool darker = true;
    for (double d = 0; d <= 240; d += 5)
    {
        const genfield::Rgb c = coast::waterColour(d);
        const double lum = 0.2126 * c.r + 0.7152 * c.g + 0.0722 * c.b;
        darker &= lum <= prevLum + 1e-9;
        prevLum = lum;
    }
    expect(darker, "art: water colour darkens with depth");
    expect(coast::waterColour(10).g > coast::waterColour(150).g + 40, "art: shallows read clearly paler than deep water");
    int breakers = 0, wrongWay = 0, foam = 0;
    std::vector<double> rHigh(64, 1e300), rLow(64, 1e300);
    for (int step : {t.springHigh(), t.springLow()})
        for (const coast::Surf& s : g->surf(t.level(step)))
        {
            const double ahead = g->builtHeight(s.x + 80 * s.dirX, s.y + 80 * s.dirY), behind = g->builtHeight(s.x - 80 * s.dirX, s.y - 80 * s.dirY);
            const double depth = t.level(step) - g->builtHeight(s.x, s.y);
            if (s.kind == coast::Surf::Breaker)
            {
                ++breakers;
                if (ahead <= behind)
                    ++wrongWay, std::printf("  breaker at (%.0f, %.0f) ahead %.1f behind %.1f\n", g->canonA(s.x, s.y), g->canonQ(s.x, s.y), ahead, behind);
                (step == t.springHigh() ? rHigh : rLow)[size_t(s.line)] = g->canonA(s.x, s.y);
                expect(depth > 0 && depth <= 18 + 30 * g->site().wave + 1, "art: breakers stand in water shallower than the breaking depth",
                       fmt("%.1f", depth));
            }
            if (s.kind == coast::Surf::Foam)
                ++foam, expect(depth > 0 && depth <= 12.01, "art: the foam line is at the water's edge", fmt("%.1f", depth));
        }
    expect(breakers > 30 && foam > 30, "art: the bay has a breaker line and a foam line", fmt("%.0f breakers, %.0f foam", breakers, foam));
    expect(wrongWay == 0, "art: every breaker faces up the beach, towards the shore", fmt("%.0f face out to sea", wrongWay));
    int both = 0, landward = 0;
    for (size_t k = 0; k < rHigh.size(); ++k)
        if (rHigh[k] < 1e299 && rLow[k] < 1e299)
            ++both, landward += rHigh[k] < rLow[k];
    expect(both > 10 && landward == both, "art: on every line the breakers stand further up the beach at high water", fmt("%.0f of %.0f", landward, both));
    // Stacks: in-field ones stand in water at every tide and rise well above it; distant ones show
    // above the horizon from a rider on the dunes.
    for (const auto& s : g->stacks())
    {
        double foot = -1e300;
        for (int k = 0; k < 8; ++k)
        {
            const double ang = k * genfield::dm::kPi / 4;
            foot = std::max(foot, g->builtHeight(s.x + (s.radius + 70) * std::cos(ang), s.y + (s.radius + 70) * std::sin(ang)));
        }
        expect(foot < t.lowest(), "art: each sea stack stands in water at low water", fmt("foot %.1f", foot));
        expect(g->builtHeight(s.x, s.y) > t.highest() + 200, "art: each sea stack rises 2 m over spring high water");
    }
    const coast::P2 eye = g->worldOf(-500, 300);
    const double eyeZ = g->builtHeight(eye.x, eye.y) + 220;
    for (const auto& s : g->distantStacks())
    {
        bool clear = true;
        for (double u = 0.02; u < 1; u += 0.01)
        {
            const double x = coast::detail::lerp(eye.x, s.x, u), y = coast::detail::lerp(eye.y, s.y, u), z = coast::detail::lerp(eyeZ, s.top, u);
            if (std::abs(g->canonA(x, y)) < g->halfAlong() && std::abs(g->canonQ(x, y)) < g->halfAcross())
                clear &= g->builtHeight(x, y) < z;
        }
        expect(clear && s.top > t.highest() + 600, "art: distant stacks rise above the horizon from the dunes");
    }
}

// The #39 query: depth, salinity, exposure and wave energy.
void readings()
{
    auto g = buildAuthored();
    const coast::Tide& t = g->tide();
    const int s = t.springHigh();
    auto at = [&](double a, double q) {
        const coast::P2 w = g->worldOf(a, q);
        return g->readingAt(w.x, w.y, s);
    };
    const coast::Reading sea = at(1700, 900), land = at(-1200, 0), beach = at(300, 300), inlet = at(1500, -1520);
    expect(sea.wet && std::abs(sea.depth - (sea.level - sea.ground)) < 1e-9 && sea.salinity == 1, "reading: open sea is wet and salt");
    expect(!land.wet && land.salinity == 0 && land.exposure == 1 && land.waveEnergy == 0, "reading: land is dry, fresh and out of the water");
    expect(beach.exposure > 0 && beach.exposure < 1, "reading: the intertidal beach is out part of the time", fmt("%.2f", beach.exposure));
    expect(at(1700, 900).exposure == 0 || at(1950, 900).exposure == 0, "reading: the deep seabed is never out");
    // Salinity rises down the estuary.
    const coast::Ground::Channel head = g->channelAt(-200, 1150), mouth = g->channelAt(700, 1250);
    expect(head.found && mouth.found && head.along < mouth.along, "reading: the estuary runs from the river to the delta");
    const coast::Reading up = at(-200, 1150), down = at(700, 1250), spring = at(-900, 950);
    expect(up.salinity < down.salinity && spring.salinity == 0, "reading: salinity rises from the spring to the estuary mouth",
           fmt("%.2f, %.2f, %.2f", spring.salinity, up.salinity, down.salinity));
    expect(sea.waveEnergy > inlet.waveEnergy && inlet.waveEnergy > down.waveEnergy, "reading: open bay surf is stronger than the inlet's and the estuary's",
           fmt("%.2f, %.2f, %.2f", sea.waveEnergy, inlet.waveEnergy, down.waveEnergy));
    expect(at(1700, 900).phase == t.phase(s) && t.phase(s) > 0.99, "reading: phase is 1 at spring high water");
    // Zones named in the inventory exist on the coast.
    std::set<coast::Zone> seen;
    const Lattice lat(*g, 100);
    for (int64_t j = 0; j <= lat.ny; ++j)
        for (int64_t i = 0; i <= lat.nx; ++i)
            seen.insert(g->zoneAt(lat.x(i), lat.y(j)));
    for (coast::Zone z : {coast::Zone::Dune, coast::Zone::Beach, coast::Zone::TidalFlat, coast::Zone::Shoal, coast::Zone::Seabed, coast::Zone::Reef,
                          coast::Zone::Rock, coast::Zone::Shelf, coast::Zone::RockPool, coast::Zone::Inlet, coast::Zone::River, coast::Zone::SpringPool,
                          coast::Zone::Estuary, coast::Zone::Creek, coast::Zone::Distributary, coast::Zone::Mudflat, coast::Zone::SaltMarsh,
                          coast::Zone::Lagoon, coast::Zone::Spit, coast::Zone::Stack, coast::Zone::Ramp})
        expect(seen.count(z) == 1, "zones: the coast has every landform", coast::name(z));
}

// The coast on planet ground: the site, a build, and a direction snapped to an axis.
void planetCoast()
{
    const planetground::Snapshot snap = planetground::simulate(73, 4, 240);
    const planetground::Placed placed = planetground::place(snap, planetground::temperate(snap), {}, 4, 4);
    expect(placed.ok(), "planet: the temperate site places a 4 x 4 field", placed.error);
    if (!placed.ok())
        return;
    const genfield::Field arena = planetground::toArena(placed.field);
    const auto& framed = static_cast<const planetground::ArenaGround&>(*arena.ground);
    const double cx = arena.layout.originX + arena.layout.patchSize * 2, cy = arena.layout.originY + arena.layout.patchSize * 2;
    const coast::Site site = coast::fromPlanet(snap, planetground::temperate(snap).face, framed.planetX(cx), framed.planetY(cy));
    expect(site.sky.source == "planet" && (site.dirX == 0) != (site.dirY == 0), "planet: the site reads the sky and snaps the seaward axis");
    const coast::Built b = coast::build(arena, site);
    expect(b.ok(), "planet: the coast builds on planet ground", b.error);
    if (!b.ok())
        return;
    const coast::Built again = coast::build(arena, site);
    expect(coast::groundDigest(*b.ground) == coast::groundDigest(*again.ground), "planet: the build is repeatable");
    expect(b.ground->closedAt(b.ground->tide().springHigh()) && !b.ground->closedAt(b.ground->tide().springLow()),
           "planet: the shortcut still closes and opens");
    std::printf("planet: seaward (%.0f, %.0f), site factor %.2f, range %.0f cm, river fill %.2f\n", site.dirX, site.dirY, b.ground->tide().siteFactor(),
                b.ground->tide().highest() - b.ground->tide().lowest(), site.river.fill);
}

// Where Watercourse's river meets the coast: its channel query feeds the estuary.
void watercourseMouth()
{
    genfield::Field f = authoredField();
    const course::Built w = course::build(f, course::authored());
    expect(w.ok(), "river mouth: the watercourse builds offline", w.error);
    if (!w.ok())
        return;
    course::State state;
    w.ground->catchUp(state, course::Season::Wet, 30);
    const course::Flow flow = w.ground->flowOf(state);
    // Find the spillway where it leaves the field (the authored network drains along -X).
    course::Ground::Channel exit;
    for (double x = f.layout.originX; x <= f.layout.originX + 1000 && !exit.found; x += 25)
        for (double y = f.layout.originY; y <= f.layout.originY + 4000 && !exit.found; y += 25)
        {
            const course::Ground::Channel c = w.ground->channelAt(x, y, flow, 0);
            if (c.found && c.kind == course::ReachKind::Spillway)
                exit = c;
        }
    expect(exit.found, "river mouth: ChannelAt finds the watercourse's spillway by the field's rim");
    const coast::RiverMouth mouth = coast::fromChannel(exit);
    expect(mouth.source == "watercourse" && mouth.fill > 0 && mouth.halfWidth > 0, "river mouth: ChannelAt gives a fill, width and depth");
    coast::Site site = coast::authored();
    site.river = mouth;
    auto withRiver = buildAuthored(4, 4, site);
    coast::Site dry = site;
    dry.river.fill = 0.05;
    auto low = buildAuthored(4, 4, dry);
    const coast::Ground::Channel a = withRiver->channelAt(-500, 1140), b = low->channelAt(-500, 1140);
    expect(a.found && b.found && a.level > b.level + 5, "river mouth: a fuller river stands higher in the estuary", fmt("%.1f vs %.1f", a.level, b.level));
    std::printf("river mouth: watercourse spillway half width %.0f, depth %.0f, fill %.2f\n", exit.halfWidth, exit.depth, exit.fill);
}

void printMap(int step)
{
    auto g = buildAuthored();
    const double level = g->tide().level(step);
    std::printf("step %d: level %.1f (range %.1f to %.1f), shortcut %s\n", step, level, g->tide().lowest(), g->tide().highest(),
                g->closedAt(step) ? "closed" : "open");
    const char* glyph = "LDbtsSRr#PIRpEcdmMlKkH";
    for (double q = 1950; q >= -1950; q -= 100)
    {
        std::string row;
        for (double a = -1950; a <= 1950; a += 50)
        {
            const coast::P2 w = g->worldOf(a, q);
            const coast::Zone z = g->zoneAt(w.x, w.y);
            const bool wet = g->water(w.x, w.y, level).wet;
            char c = glyph[size_t(z)];
            row += wet ? char(std::tolower(c) == c ? '~' : '~') : c;
        }
        std::printf("%5.0f %s\n", q, row.c_str());
    }
}
} // namespace

int main(int argc, char** argv)
{
    if (argc > 1 && std::strcmp(argv[1], "--route") == 0)
    {
        auto g = buildAuthored();
        const coast::Line r = std::strcmp(argc > 2 ? argv[2] : "high", "low") == 0 ? g->lowRoute() : g->highRoute();
        for (size_t k = 0; k + 1 < r.p.size(); ++k)
            for (double d = 0; d < r.s[k + 1] - r.s[k]; d += 50)
            {
                const double u = d / (r.s[k + 1] - r.s[k]);
                const double x = coast::detail::lerp(r.p[k].x, r.p[k + 1].x, u), y = coast::detail::lerp(r.p[k].y, r.p[k + 1].y, u);
                std::printf("%zu a %6.0f q %6.0f h %6.1f %s\n", k, g->canonA(x, y), g->canonQ(x, y), g->height(x, y), coast::name(g->zoneAt(x, y)));
            }
        return 0;
    }
    if (argc > 3 && std::strcmp(argv[1], "--at") == 0)
    {
        auto g = buildAuthored();
        const coast::P2 w = g->worldOf(std::atof(argv[2]), std::atof(argv[3]));
        std::printf("h %.1f %s\n", g->height(w.x, w.y), coast::name(g->zoneAt(w.x, w.y)));
        return 0;
    }
    if (argc > 1 && std::strcmp(argv[1], "--map") == 0)
        return printMap(argc > 2 ? std::atoi(argv[2]) : 0), 0;
    tideIsThePlanetsTide();
    tideClock();
    cubeEdgeBeach();
    builds();
    shortcut();
    escape();
    turningRoom();
    highRoute();
    walls();
    seaConnected();
    strandline();
    seaArt();
    readings();
    planetCoast();
    watercourseMouth();
    if (Failures)
    {
        std::printf("%d tidal coast checks failed\n", Failures);
        return 1;
    }
    std::printf("tidal coast: all checks passed\n");
    return 0;
}
