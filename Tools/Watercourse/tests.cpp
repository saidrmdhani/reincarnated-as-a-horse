// Offline checks for Watercourse.h. Tools/Watercourse/build.sh builds and runs them; no engine needed.
// Each check names the bug it catches.
// The planet simulation (Features/Planet, not this slice) trips -Wconversion; quiet it here only.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#include "Features/PlanetGround/PlanetGround.h"
#pragma GCC diagnostic pop
#include "Features/Watercourse/Watercourse.h"
#include <algorithm>
#include <cstdio>
#include <deque>
#include <map>
#include <set>
#include <tuple>

namespace
{
int failures = 0;

void expect(bool ok, const char* what)
{
    if (!ok)
    {
        ++failures;
        std::printf("FAIL: %s\n", what);
    }
}

genfield::Field testField(uint64_t seed = 73, int px = 4, int py = 4)
{
    genfield::Field f;
    f.seed = seed;
    f.layout.patchesX = px, f.layout.patchesY = py;
    return f;
}

course::Built built(const genfield::Field& f, const course::Hydrology& h)
{
    course::Built b = course::build(f, h);
    if (!b.ok())
        std::printf("  build refused: %s\n", b.error.c_str());
    return b;
}

double dist(double ax, double ay, double bx, double by) { return std::sqrt((ax - bx) * (ax - bx) + (ay - by) * (ay - by)); }

// Wet lattice points (25 cm) reachable from a start through wet neighbours, plus the falls' curtain.
// Catches: a channel that breaks between reaches, an island that hides a dry gap, a pool cut off.
std::set<std::pair<int64_t, int64_t>> reachable(const course::Ground& g, const course::Flow& f, double sx, double sy, int64_t* cutOff = nullptr)
{
    const genfield::Layout& l = g.layout();
    const double cell = 25;
    auto key = [&](double x, double y) { return std::make_pair(int64_t(std::llround((x - l.originX) / cell)), int64_t(std::llround((y - l.originY) / cell))); };
    auto wet = [&](int64_t i, int64_t j) { return g.water(l.originX + double(i) * cell, l.originY + double(j) * cell, f).wet; };
    std::set<std::pair<int64_t, int64_t>> seen;
    std::deque<std::pair<int64_t, int64_t>> open;
    // Start at the nearest wet point to the source.
    auto start = key(sx, sy);
    for (int r = 0; r < 8 && !wet(start.first, start.second); ++r)
        for (int dj = -r; dj <= r; ++dj)
            for (int di = -r; di <= r; ++di)
                if (wet(key(sx, sy).first + di, key(sx, sy).second + dj))
                    start = {key(sx, sy).first + di, key(sx, sy).second + dj}, r = 99, di = dj = 99;
    if (!wet(start.first, start.second))
        return seen;
    const course::Falls& fl = g.falls();
    const auto lip = key(fl.lipX, fl.lipY), foot = key(fl.footX, fl.footY);
    open.push_back(start);
    seen.insert(start);
    const int64_t nx = int64_t(l.patchesX * l.patchSize / cell), ny = int64_t(l.patchesY * l.patchSize / cell);
    while (!open.empty())
    {
        const auto [i, j] = open.front();
        open.pop_front();
        std::vector<std::pair<int64_t, int64_t>> next = {{i + 1, j}, {i - 1, j}, {i, j + 1}, {i, j - 1}};
        // Water falls over the lip into the pool: the curtain links a wet lip to the pool's foot.
        if (std::abs(i - lip.first) <= 3 && std::abs(j - lip.second) <= 3)
            for (int dj = -3; dj <= 3; ++dj)
                for (int di = -3; di <= 3; ++di)
                    next.push_back({foot.first + di, foot.second + dj});
        for (const auto& n : next)
            if (n.first >= 0 && n.second >= 0 && n.first <= nx && n.second <= ny && !seen.count(n) && wet(n.first, n.second))
                seen.insert(n), open.push_back(n);
    }
    if (cutOff)
        *cutOff = int64_t(seen.size());
    return seen;
}

bool contains(const std::set<std::pair<int64_t, int64_t>>& s, const course::Ground& g, double x, double y)
{
    const genfield::Layout& l = g.layout();
    return s.count({int64_t(std::llround((x - l.originX) / 25)), int64_t(std::llround((y - l.originY) / 25))}) > 0;
}

void builds()
{
    const genfield::Field f = testField();
    const course::Built b = built(f, course::authored());
    expect(b.ok(), "the authored network builds on a 4 x 4 field");
    if (!b.ok())
        return;
    const course::Ground& g = *b.ground;
    // Catches a bed cut through the arena floor, where the water would vanish under the floor plane.
    expect(g.lowestBed() >= f.layout.baseZ + 5, "every bed stays above the arena floor");
    expect(!course::build(testField(73, 3, 2), course::authored()).ok(), "a 3 x 2 field is refused");
    // Catches a design level that rises downstream (water running uphill).
    bool monotone = true, gentle = true;
    for (const course::Reach& r : g.reaches())
        for (size_t k = 1; k < r.design.size(); ++k)
        {
            monotone &= r.design[k] <= r.design[k - 1] + 1e-9;
            if (r.perennial && r.kind != course::ReachKind::Chute && r.kind != course::ReachKind::Spillway)
                gentle &= r.design[k - 1] - r.design[k] <= g.design().maxFall * (r.line.s[k] - r.line.s[k - 1]) + 1e-6 || k + 1 == r.design.size();
        }
    expect(monotone, "design levels never rise downstream");
    expect(gentle, "no reach but the chute and the spillway over the field's rim drops faster than maxFall");
    // Catches a rim ramp too steep to ride onto: a horse's chest box reaches about 150 cm ahead and
    // 68 cm above its hooves, so a longer rise stalls it on the arena side, where riders arrive.
    {
        const course::Flow fl = g.flowOf(g.initial());
        genfield::Field carved = f;
        carved.ground = b.ground;
        const genfield::Layout& l = f.layout;
        double worst = 0;
        for (double y = l.originY + 50; y < l.originY + l.patchesY * l.patchSize - 50; y += 50)
            for (double x = l.originX; x < l.originX + 1200; x += 25)
            {
                bool water = g.channelAt(x, y, fl, 150).found || g.channelAt(x + 150, y, fl, 150).found;
                for (const course::Pool& p : g.pools())
                    water |= course::detail::nearest(p.spine, x + 75, y).distance < p.radius + 250;
                if (!water)
                    worst = std::max(worst, genfield::surfaceHeight(carved, x + 150, y) - genfield::surfaceHeight(carved, x, y));
            }
        std::printf("  arena-side rim: steepest rise %.0f cm over 150 cm\n", worst);
        expect(worst < 55, "riders from the arena can climb the field's rim onto the floodplain");
    }
    std::printf("  %zu reaches, %zu pools, %zu junctions; lowest bed %.1f; falls top %.1f, plunge pool %.1f\n", g.reaches().size(),
                g.pools().size(), g.junctions().size(), g.lowestBed(), g.falls().top, g.pools()[size_t(g.falls().toPool)].full);
}

void tributariesMeet()
{
    const genfield::Field f = testField();
    const course::Built b = built(f, course::authored());
    if (!b.ok())
        return expect(false, "network for the confluence check");
    const course::Ground& g = *b.ground;
    // Both tributaries reach the same terminal by the graph.
    const course::Trace a = course::follow(g, 0), c = course::follow(g, g.rillReach());
    expect(a.terminalPool >= 0 && a.terminalPool == c.terminalPool, "both tributaries end in the same pool");
    expect(a.leavesField && c.leavesField, "with an outlet, both tributaries leave the field by the spillway");
    for (const course::Season season : {course::Season::Wet, course::Season::Cycle})
        for (int step : {0, 10, 40})
        {
            const course::State s = g.replay(season, step);
            const course::Flow fl = g.flowOf(s);
            // Levels meet at every junction where water flows (the confluence, the split and the rejoin).
            for (const course::Junction& j : g.junctions())
            {
                std::vector<double> at;
                for (int r : j.in)
                    if (fl.wet(r))
                        at.push_back(fl.level[size_t(r)].back());
                for (int r : j.out)
                    if (fl.wet(r))
                        at.push_back(fl.level[size_t(r)].front());
                if (at.size() >= 2 && *std::max_element(at.begin(), at.end()) - *std::min_element(at.begin(), at.end()) >= 0.01)
                {
                    std::printf("  junction at (%.0f, %.0f), season %d step %d:", j.x, j.y, int(season), step);
                    for (double v : at)
                        std::printf(" %.2f", v);
                    std::printf("\n");
                }
                if (at.size() >= 2)
                    expect(*std::max_element(at.begin(), at.end()) - *std::min_element(at.begin(), at.end()) < 0.01,
                           "levels meet at a junction");
                // And the surface round it has no step: wet points within 60 cm differ by no more than the
                // steepest allowed fall across 120 cm, plus 5 mm.
                const double allowed = 120 * g.design().maxFall + 0.5;
                double lo = 1e300, hi = -1e300;
                for (int k = 0; k < 16; ++k)
                {
                    const double phi = 2 * genfield::dm::kPi * k / 16;
                    for (double r : {0.0, 30.0, 60.0})
                    {
                        const stream::Water w = g.water(j.x + r * std::cos(phi), j.y + r * std::sin(phi), fl);
                        if (w.wet)
                            lo = std::min(lo, w.level), hi = std::max(hi, w.level);
                    }
                }
                if (!(hi - lo < allowed || lo > hi))
                    std::printf("  junction at (%.0f, %.0f): levels %.1f to %.1f within 60 cm\n", j.x, j.y, lo, hi);
                expect(hi - lo < allowed || lo > hi, "the water surface is continuous across a junction");
            }
            // Wet levels never rise downstream within a reach.
            for (size_t r = 0; r < g.reaches().size(); ++r)
                if (fl.wet(int(r)))
                    for (size_t k = 1; k < fl.level[r].size(); ++k)
                        expect(fl.level[r][k] <= fl.level[r][k - 1] + 1e-9, "a wet level never rises downstream");
            // Follow the water itself, lattice point by lattice point, from each spring.
            if (season == course::Season::Wet)
            {
                const course::Pool& lake = g.pools()[size_t(g.lake())];
                const course::P2 l0 = lake.spine.p.front();
                const auto fromA = reachable(g, fl, g.pools()[size_t(g.springPool())].spine.p.front().x, g.pools()[size_t(g.springPool())].spine.p.front().y);
                const course::P2 rill = g.reaches()[size_t(g.rillReach())].line.p.front();
                const auto fromB = reachable(g, fl, rill.x, rill.y);
                expect(contains(fromA, g, l0.x, l0.y), "water from the spring pool reaches the lake");
                expect(contains(fromB, g, l0.x, l0.y), "water from the rill reaches the lake");
                // Islands do not hide a gap: both braid arms are wet along their whole length.
                for (int arm : {g.island(), g.island() + 1})
                {
                    const course::Reach& r = g.reaches()[size_t(arm)];
                    bool whole = fl.wet(arm);
                    for (size_t k = 0; k < r.line.p.size(); ++k)
                        whole &= g.water(r.line.p[k].x, r.line.p[k].y, fl).wet && contains(fromA, g, r.line.p[k].x, r.line.p[k].y);
                    expect(whole, "a braid arm is wet and connected along its whole length");
                }
                // The island itself is dry land with water on both sides.
                const course::Reach& la = g.reaches()[size_t(g.island())];
                const course::Reach& ra = g.reaches()[size_t(g.island() + 1)];
                const size_t mid = la.line.p.size() / 2;
                const double ix = (la.line.p[mid].x + ra.line.p[mid].x) / 2, iy = (la.line.p[mid].y + ra.line.p[mid].y) / 2;
                expect(!g.water(ix, iy, fl).wet && g.height(ix, iy) > fl.level[size_t(g.island())][mid] + 5, "the island is dry land above both arms");
                // The falls end in the pool: the curtain lands inside it, in deep water below the lip.
                const course::Falls& fa = g.falls();
                const course::Pool& pool = g.pools()[size_t(fa.toPool)];
                const stream::Water foot = g.water(fa.footX + fa.dirX * 30, fa.footY + fa.dirY * 30, fl);
                expect(pool.kind == course::PoolKind::PlungePool && foot.wet && foot.depth > 40, "the falls land in a deep plunge pool");
                expect(fl.pool[size_t(fa.toPool)] < fa.top - 50, "the plunge pool lies well below the lip");
                expect(course::detail::nearest(pool.spine, fa.footX, fa.footY).distance < pool.radius, "the foot of the falls is inside the pool");
            }
        }
}

void inlandSink()
{
    const genfield::Field f = testField();
    const course::Built closed = built(f, course::authored(false));
    const course::Built open = built(f, course::authored(true));
    if (!closed.ok() || !open.ok())
        return expect(false, "networks for the inland sink check");
    const course::Ground& g = *closed.ground;
    bool spill = false;
    for (const course::Reach& r : g.reaches())
        spill |= r.kind == course::ReachKind::Spillway;
    // Catches a spillway carved out of a closed basin.
    expect(!spill, "a closed basin has no spillway");
    expect(!course::follow(g, 0).leavesField, "a closed basin's water never leaves by the network");
    bool openSpill = false;
    for (const course::Reach& r : open.ground->reaches())
        openSpill |= r.kind == course::ReachKind::Spillway;
    expect(openSpill, "a basin with a valid outlet gets a spillway");
    // Over years of wet weather, nothing leaves the closed basin and no water reaches the field edge.
    course::State s = g.initial();
    for (int k = 0; k < 400; ++k)
        g.advance(s, 1);
    expect(s.outflow == 0, "the inland sink never spills out");
    const course::Flow fl = g.flowOf(s);
    const genfield::Layout& l = g.layout();
    bool edgeDry = true;
    for (double t = 0; t <= 1; t += 1.0 / 160)
        for (const auto& [x, y] : {std::pair{l.originX + t * 4000, l.originY + 30}, std::pair{l.originX + t * 4000, l.originY + 3970},
                                   std::pair{l.originX + 30, l.originY + t * 4000}, std::pair{l.originX + 3970, l.originY + t * 4000}})
            edgeDry &= !g.water(x, y, fl).wet;
    expect(edgeDry, "no water at the field's edge from a closed basin");
    const course::Pool& lake = g.pools()[size_t(g.lake())];
    expect(fl.pool[size_t(g.lake())] <= lake.full + 1e-9, "the inland lake never rises over its spill level");
    // With an outlet, the same weather does spill.
    course::State o = open.ground->initial();
    for (int k = 0; k < 400; ++k)
        open.ground->advance(o, 1);
    expect(o.outflow > 0, "with a valid outlet, the lake spills to the field edge");
    std::printf("  closed basin: soaked back %.1f m³, lake %.0f of %.0f m³; open basin: outflow %.1f m³\n", s.soaked,
                s.volume[size_t(g.lake())], lake.capacity, o.outflow);
}

void massConserved()
{
    const genfield::Field f = testField();
    for (bool outlet : {true, false})
    {
        const course::Built b = built(f, course::authored(outlet));
        if (!b.ok())
            return expect(false, "network for the budget");
        const course::Ground& g = *b.ground;
        for (const course::Season season : {course::Season::Wet, course::Season::Dry, course::Season::Cycle, course::Season::DryThenWet})
        {
            course::State s = g.initial();
            bool ledger = true, neverMade = true;
            double before = s.stored();
            for (int k = 0; k < 360; ++k)
            {
                const double w = course::wetness(season, k);
                const double rained = s.rained;
                g.advance(s, w);
                const double after = s.stored();
                // Catches water created by routing, spilling or soaking.
                ledger &= std::abs(after + s.outflow + s.evaporated + s.soaked - (s.initial + s.rained)) < 1e-9 * (1 + s.initial + s.rained);
                // While drying (no rain), the water in the valley never grows.
                if (w == 0)
                    neverMade &= after <= before + 1e-12;
                // While wet, it grows by at most the rain.
                neverMade &= after - before <= s.rained - rained + 1e-12;
                before = after;
                for (double v : s.volume)
                    neverMade &= v >= -1e-12;
                neverMade &= s.groundwater >= -1e-12;
            }
            expect(ledger, "groundwater + stored + outflow + evaporated + soaked = initial + rain at every step");
            expect(neverMade, "drying never creates water and rewetting adds only the rain");
        }
        // Catches a peer whose state drifts as clocks arrive out of step: catchUp (what every client and
        // the server run) through forward jumps, repeats, a rewind and a fresh late joiner must land on the
        // same state as a single replay from the start.
        course::State peer, late;
        bool same = true;
        for (int to : {1, 5, 5, 37, 36, 61, 150, 12, 0, 90})
        {
            g.catchUp(peer, course::Season::DryThenWet, to);
            same &= peer.step == to && course::stateDigest(g, peer) == course::stateDigest(g, g.replay(course::Season::DryThenWet, to));
        }
        g.catchUp(late, course::Season::DryThenWet, 90);
        same &= course::stateDigest(g, late) == course::stateDigest(g, peer);
        // And the digest tells states apart: one step on, or another season, differs.
        same &= course::stateDigest(g, g.replay(course::Season::DryThenWet, 91)) != course::stateDigest(g, peer);
        same &= course::stateDigest(g, g.replay(course::Season::Wet, 90)) != course::stateDigest(g, peer);
        expect(same, "catching up through jumps and a rewind matches a replay from the start, and the digest tells states apart");
        // Drying then rewetting: dry at the end of the drought, wet again after the rain returns.
        const course::Flow dry = g.flowOf(g.replay(course::Season::DryThenWet, 60));
        const course::Flow rewet = g.flowOf(g.replay(course::Season::DryThenWet, 150));
        int dryReaches = 0, wetReaches = 0;
        for (size_t r = 0; r < g.reaches().size(); ++r)
            dryReaches += !dry.wet(int(r)), wetReaches += rewet.wet(int(r));
        expect(!dry.wet(0) && !dry.wet(g.rillReach()), "the springs' channels run dry in the drought");
        expect(rewet.wet(0) && rewet.wet(g.rillReach()), "the springs' channels run again after the rain returns");
        if (outlet)
            std::printf("  drought: %d of %zu reaches dry at step 60; rewetting: %d wet at step 150\n", dryReaches, g.reaches().size(), wetReaches);
    }
}

void wetlandEdge()
{
    const genfield::Field f = testField();
    const course::Built b = built(f, course::authored());
    if (!b.ok())
        return expect(false, "network for the wetland");
    const course::Ground& g = *b.ground;
    const course::Wetland& w = g.wetland();
    const course::Pool& m = g.pools()[size_t(w.pool)];
    const course::Flow fl = g.flowOf(g.initial());
    const std::vector<course::Blocker> walls = g.blockers();
    auto inside = [&](const course::Blocker& wall, double x, double y, double grow) {
        const double c = std::cos(wall.yaw * genfield::dm::kPi / 180), s = std::sin(wall.yaw * genfield::dm::kPi / 180);
        const double u = (x - wall.x) * c + (y - wall.y) * s, v = -(x - wall.x) * s + (y - wall.y) * c;
        return std::abs(u) <= wall.halfLength + grow && std::abs(v) <= wall.halfWidth + grow;
    };
    // Every wall lies on soft ground: no blocker stands on the firm edge.
    bool onSoft = true;
    for (const course::Blocker& bl : walls)
    {
        const double c = std::cos(bl.yaw * genfield::dm::kPi / 180), s = std::sin(bl.yaw * genfield::dm::kPi / 180);
        for (double su : {-1.0, 1.0})
            for (double sv : {-1.0, 1.0})
            {
                const double x = bl.x + su * bl.halfLength * c - sv * bl.halfWidth * s, y = bl.y + su * bl.halfLength * s + sv * bl.halfWidth * c;
                onSoft &= course::detail::nearest(m.spine, x, y).distance <= w.soft + 1e-6;
            }
    }
    expect(onSoft, "every bog wall stands inside the soft ground");
    // The walls close: a ring just inside the soft edge is covered all the way round.
    bool closed = true;
    for (double t = 0; t < 1; t += 1.0 / 720)
    {
        // Walk the stadium boundary at the walls' centre line.
        const course::P2 a = m.spine.p.front(), e = m.spine.p.back();
        const double len = dist(a.x, a.y, e.x, e.y), r = g.wallRadius();
        const double perimeter = 2 * len + 2 * genfield::dm::kPi * r, s = t * perimeter;
        const double ux = (e.x - a.x) / len, uy = (e.y - a.y) / len, nx = -uy, ny = ux;
        double x, y;
        if (s < len)
            x = a.x + ux * s + nx * r, y = a.y + uy * s + ny * r;
        else if (s < len + genfield::dm::kPi * r)
        {
            const double phi = (s - len) / r;
            x = e.x + (nx * std::cos(phi) + ux * std::sin(phi)) * r, y = e.y + (ny * std::cos(phi) + uy * std::sin(phi)) * r;
        }
        else if (s < 2 * len + genfield::dm::kPi * r)
            x = e.x - ux * (s - len - genfield::dm::kPi * r) - nx * r, y = e.y - uy * (s - len - genfield::dm::kPi * r) - ny * r;
        else
        {
            const double phi = (s - 2 * len - genfield::dm::kPi * r) / r;
            x = a.x + (-nx * std::cos(phi) - ux * std::sin(phi)) * r, y = a.y + (-ny * std::cos(phi) - uy * std::sin(phi)) * r;
        }
        bool covered = false;
        for (const course::Blocker& bl : walls)
            covered |= inside(bl, x, y, 0);
        closed &= covered;
    }
    expect(closed, "the bog walls leave no gap a horse could pass");
    // The firm edge: walkable, dry, raised above the water and clear of every wall.
    bool firm = true, clear = true, raised = true;
    for (double t = 0; t < 1; t += 1.0 / 180)
    {
        const double phi = 2 * genfield::dm::kPi * t;
        const course::P2 c = t < 0.5 ? m.spine.p.front() : m.spine.p.back();
        const double x = c.x + w.crest * std::cos(phi), y = c.y + w.crest * std::sin(phi);
        if (std::abs(course::detail::nearest(m.spine, x, y).distance - w.crest) > 2)
            continue; // Inside the stadium's straight part; covered by the other end.
        firm &= g.footing(x, y, fl) == course::Footing::Firm;
        raised &= g.height(x, y) > fl.pool[size_t(w.pool)] + 15;
        for (const course::Blocker& bl : walls)
            clear &= !inside(bl, x, y, 60);
    }
    expect(firm, "the berm's crest is firm footing all the way round");
    expect(raised, "the firm edge stands at least 15 cm above the marsh");
    expect(clear, "no wall comes within 60 cm of the crest");
    // Inside: soft, and the footing agrees with where the walls are.
    const course::P2 centre = m.spine.p.front();
    expect(g.footing(centre.x, centre.y, fl) == course::Footing::Soft, "the marsh's middle is soft");
    expect(m.islandRadius > 0 && g.height(m.islandX, m.islandY) > fl.pool[size_t(w.pool)], "the reed island stands out of the marsh");
    std::printf("  marsh: %zu walls, crest %.0f cm above the water, soft within %.0f cm of its spine\n", walls.size(),
                w.bermTop - fl.pool[size_t(w.pool)], w.soft);
}

void effectsFollowFlow()
{
    const genfield::Field f = testField();
    const course::Built b = built(f, course::authored());
    if (!b.ok())
        return expect(false, "network for effects");
    const course::Ground& g = *b.ground;
    const course::Flow wet = g.flowOf(g.replay(course::Season::Wet, 20));
    const std::vector<course::Effect> fx = g.effects(wet);
    const std::vector<course::Voice> voices = g.voices(wet);
    std::map<int, int> kinds;
    bool aligned = true, onWater = true;
    for (const course::Effect& e : fx)
    {
        ++kinds[e.kind];
        const stream::Water w = g.water(e.x, e.y, wet);
        // Catches foam or mist drawn on dry ground, or pointing upstream.
        onWater &= w.wet || e.kind == course::Effect::Mist || e.kind == course::Effect::SplashFan;
        if (e.reach >= 0 && w.wet)
            aligned &= e.dirX * w.currentX + e.dirY * w.currentY > 0.7;
    }
    expect(onWater, "every ripple, eddy and foam strand sits on water");
    expect(aligned, "foam and ripples point downstream with the local current");
    for (int k : {course::Effect::Ripple, course::Effect::Eddy, course::Effect::SplashFan, course::Effect::Mist, course::Effect::FoamStrand})
        expect(kinds[k] > 0, "every effect kind appears in the wet network");
    std::map<int, int> voiceKinds;
    double fallsRadius = 0, widest = 0;
    for (const course::Voice& v : voices)
    {
        ++voiceKinds[v.kind];
        widest = std::max(widest, v.radius);
        if (v.kind == course::Voice::FallsRoar)
            fallsRadius = v.radius;
    }
    for (int k : {course::Voice::Trickle, course::Voice::Riffle, course::Voice::Rapids, course::Voice::FallsRoar})
        expect(voiceKinds[k] > 0, "every water voice plays in the wet network");
    expect(fallsRadius > 0 && fallsRadius >= widest, "the hidden waterfall carries furthest");
    // Dry: the channels fall silent and still.
    const course::Flow dry = g.flowOf(g.replay(course::Season::Dry, 150));
    int reachFx = 0;
    for (const course::Effect& e : g.effects(dry))
        reachFx += e.reach >= 0 || e.kind == course::Effect::SplashFan || e.kind == course::Effect::Mist;
    expect(reachFx == 0, "no foam, ripples, spray or mist in a dry channel");
    expect(g.voices(dry).empty(), "no water sounds from a dry network");
    // The dry wash never carries effects or sound, even in the wet.
    bool washQuiet = true;
    for (const course::Effect& e : fx)
        washQuiet &= e.reach < 0 || g.reaches()[size_t(e.reach)].perennial;
    expect(washQuiet, "the dry wash and the abandoned channel stay silent and still");
    // A wake trails behind a horse walking upstream, and none on dry ground.
    stream::Water w;
    w.wet = true, w.depth = 20, w.currentX = 1, w.currentY = 0, w.speed = 50;
    const course::Ground::Wake up = course::Ground::wake(w, -200, 0);
    expect(up.on && up.dirX > 0.99, "a wake trails downstream of a horse walking upstream");
    w.wet = false;
    expect(!course::Ground::wake(w, -200, 0).on, "no wake out of the water");
    std::printf("  wet: %zu effects, %zu voices (falls audible to %.0f m)\n", fx.size(), voices.size(), fallsRadius / 100);
}

void determinism()
{
    for (uint64_t seed : {73ull, 5ull})
    {
        const genfield::Field f = testField(seed);
        const course::Built a = built(f, course::authored()), b = built(f, course::authored());
        if (!a.ok() || !b.ok())
            return expect(false, "networks for determinism");
        expect(course::groundDigest(*a.ground) == course::groundDigest(*b.ground), "the same field builds the same network");
        // Patches agree in any build order and share every edge.
        genfield::Field fa = a.field;
        std::vector<uint64_t> forward, reverse;
        for (int j = 0; j < 4; ++j)
            for (int i = 0; i < 4; ++i)
                forward.push_back(genfield::checksum(genfield::build(fa, genfield::patchRegion(fa, i, j))));
        for (int j = 3; j >= 0; --j)
            for (int i = 3; i >= 0; --i)
                reverse.push_back(genfield::checksum(genfield::build(fa, genfield::patchRegion(fa, i, j))));
        std::reverse(reverse.begin(), reverse.end());
        expect(forward == reverse, "patches build the same in reverse order");
        const course::Flow fl = a.ground->flowOf(a.ground->initial());
        const course::Ground::Sheet sheet{*a.ground, fl};
        const auto one = stream::waterSheetOf(sheet, f.layout, genfield::patchRegion(f, 1, 1));
        const auto two = stream::waterSheetOf(sheet, f.layout, genfield::patchRegion(f, 1, 1));
        expect(one == two && !one.empty(), "the water sheet is the same every time");
        // Catches sheet edges that slant down to Z = 0 where a dry corner borders water: every triangle
        // is level within 30 cm, except where the falls drop into the plunge pool.
        const course::Falls& fall = a.ground->falls();
        size_t sunk = 0, steep = 0, triangles = 0;
        for (const auto& wet : {fl, a.ground->flowOf(a.ground->replay(course::Season::Dry, 45))})
        {
            const course::Ground::Sheet each{*a.ground, wet};
            for (int j = 0; j < 4; ++j)
                for (int i = 0; i < 4; ++i)
                {
                    const auto v = stream::waterSheetOf(each, f.layout, genfield::patchRegion(f, i, j));
                    for (size_t t = 0; t + 2 < v.size(); t += 3, ++triangles)
                    {
                        double lo = 1e300, hi = -1e300, cx = 0, cy = 0;
                        for (size_t k = t; k < t + 3; ++k)
                            lo = std::min(lo, v[k].z), hi = std::max(hi, v[k].z), cx += v[k].x / 3, cy += v[k].y / 3;
                        sunk += lo < f.layout.baseZ + 1;
                        const bool atFalls = dist(cx, cy, fall.lipX, fall.lipY) < 250 || dist(cx, cy, fall.footX, fall.footY) < 250;
                        steep += !atFalls && hi - lo > 30;
                    }
                }
        }
        std::printf("  water sheets: %zu triangles, %zu at the floor, %zu tilted over 30 cm away from the falls\n", triangles, sunk, steep);
        expect(triangles > 0 && sunk == 0 && steep == 0, "water sheets stay level to their banks");
    }
    const course::Built s73 = built(testField(73), course::authored()), s5 = built(testField(5), course::authored());
    if (s73.ok() && s5.ok())
        expect(course::groundDigest(*s73.ground) != course::groundDigest(*s5.ground), "another seed carves other bends");
}

void turned()
{
    // Any drainage direction fits a 4 x 4 field.
    for (int k = 0; k < 8; ++k)
    {
        const double phi = 2 * genfield::dm::kPi * k / 8 + 0.3;
        course::Hydrology h = course::authored();
        h.dirX = std::cos(phi), h.dirY = std::sin(phi);
        const course::Built b = course::build(testField(), h);
        expect(b.ok(), "the network fits a 4 x 4 field in any direction");
        if (!b.ok())
            continue;
        const course::Flow fl = b.ground->flowOf(b.ground->replay(course::Season::Wet, 10));
        const course::P2 rill = b.ground->reaches()[size_t(b.ground->rillReach())].line.p.front();
        const course::P2 lake = b.ground->pools()[size_t(b.ground->lake())].spine.p.front();
        expect(contains(reachable(*b.ground, fl, rill.x, rill.y), *b.ground, lake.x, lake.y), "turned, the rill still reaches the lake");
    }
}

void planetSite()
{
    const planetground::Snapshot snap = planetground::simulate(73, 4, 240);
    const planetground::Anchor anchor = planetground::temperate(snap);
    const planetground::Placed placed = planetground::place(snap, anchor, {}, 4, 4);
    expect(placed.ok(), "the temperate site places a 4 x 4 planet field");
    if (!placed.ok())
        return;
    const genfield::Field arena = planetground::toArena(placed.field);
    const auto& framed = static_cast<const planetground::ArenaGround&>(*arena.ground);
    const double cx = arena.layout.originX + 2000, cy = arena.layout.originY + 2000;
    const course::Hydrology h = course::fromPlanet(snap, anchor.face, framed.planetX(cx), framed.planetY(cy));
    expect(h.source == "planet", "the hydrology comes from the planet");
    const course::Built b = built(arena, h);
    expect(b.ok(), "the network carves planet ground");
    if (!b.ok())
        return;
    const course::Flow fl = b.ground->flowOf(b.ground->replay(course::Season::Wet, 10));
    const course::P2 rill = b.ground->reaches()[size_t(b.ground->rillReach())].line.p.front();
    const course::P2 lake = b.ground->pools()[size_t(b.ground->lake())].spine.p.front();
    expect(contains(reachable(*b.ground, fl, rill.x, rill.y), *b.ground, lake.x, lake.y), "on planet ground the rill reaches the lake");
    // A closed planet basin: find a land pit (down < 0 on land) and check the hydrology says so.
    const planet::World& w = *snap.world;
    int pit = -1, sea = -1;
    for (int i = 0; i < w.size() && (pit < 0 || sea < 0); ++i)
    {
        const planet::Cell& c = w.cells[size_t(i)];
        if (c.h > 0 && c.basin >= 0 && w.cells[size_t(c.basin)].h > 0 && pit < 0)
            pit = i;
        if (c.h > 0 && c.basin >= 0 && w.cells[size_t(c.basin)].h <= 0 && sea < 0)
            sea = i;
    }
    if (pit >= 0)
    {
        const planetground::Anchor a = planetground::surfaceOf(w.grid.points[size_t(pit)]);
        const course::Hydrology ph = course::fromPlanet(snap, a.face, a.u * 637100000, a.v * 637100000);
        expect(!ph.outlet, "a planet cell in a closed basin gives no outlet");
    }
    if (sea >= 0)
    {
        const planetground::Anchor a = planetground::surfaceOf(w.grid.points[size_t(sea)]);
        const course::Hydrology ph = course::fromPlanet(snap, a.face, a.u * 637100000, a.v * 637100000);
        expect(ph.outlet, "a planet cell draining to the sea gives an outlet");
    }
    std::printf("  planet seed 73: drainage (%.2f, %.2f), outlet %s, groundwater %.2f, rain %.3f, rock hardness %.2f; %s pit, %s sea cell\n",
                h.dirX, h.dirY, h.outlet ? "yes" : "no", h.groundwater, h.meanRain, h.rock.hardness, pit >= 0 ? "found a" : "no",
                sea >= 0 ? "found a" : "no");
}

void query()
{
    const course::Built b = built(testField(), course::authored());
    if (!b.ok())
        return;
    const course::Ground& g = *b.ground;
    const course::Flow fl = g.flowOf(g.replay(course::Season::Wet, 10));
    const course::Reach& m = g.reaches()[size_t(g.falls().fromReach)];
    const course::P2 p = m.line.p[m.line.p.size() / 2];
    const course::Ground::Channel c = g.channelAt(p.x + 10, p.y, fl);
    expect(c.found && c.kind == course::ReachKind::Chute && c.level > c.bed && c.halfWidth > 0, "the channel query finds the chute under a point");
    expect(!g.channelAt(g.layout().originX + 20, g.layout().originY + 20, fl).found, "the channel query is empty far from water");
    expect(g.channelAt(g.layout().originX + 20, g.layout().originY + 20, fl, 1e6).found, "with a long reach it finds the nearest channel");
}
} // namespace

int main()
{
    builds();
    tributariesMeet();
    inlandSink();
    massConserved();
    wetlandEdge();
    effectsFollowFlow();
    determinism();
    turned();
    planetSite();
    query();
    if (failures)
    {
        std::printf("%d watercourse checks failed\n", failures);
        return 1;
    }
    std::printf("watercourse tests passed\n");
    return 0;
}
