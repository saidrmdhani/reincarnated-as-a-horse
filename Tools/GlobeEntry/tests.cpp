// Offline checks for GlobeEntry. Run with Tools/GlobeEntry/build.sh.
#include "Features/GlobeEntry/GlobeEntry.h"
#include <cstdio>
#include <map>
#include <set>

using namespace globeentry;

static int failures = 0;
#define CHECK(cond)                                                                       \
    do                                                                                    \
        if (!(cond))                                                                      \
        {                                                                                 \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    while (0)

static const uint32_t kSeeds[] = {73, 74, 75, 76};

struct World
{
    planetground::Snapshot snap;
    Region region;
};

static const World& world(uint32_t seed)
{
    static std::map<uint32_t, World> cache;
    auto it = cache.find(seed);
    if (it == cache.end())
    {
        Settings s;
        s.seed = seed;
        World w;
        w.snap = planetground::simulate(seed, s.depth, s.step);
        w.region = chooseRegion(w.snap, s);
        it = cache.emplace(seed, std::move(w)).first;
    }
    return it->second;
}

// ---------------------------------------------------------------------------------------------
// Edge checks, written against any ground so they can be shown to fail on a broken one.

struct Join
{
    double heightJump = 0;  // |h(+δ) − h(−δ)| at δ = 1 mm, cm.
    double slopeJump = 0;   // |∇h just past the line − ∇h just before it|, from 2 cm differences 2 cm either side.
    double slopeJumpFar = 0; // The same 8 cm either side: a smooth surface grows with distance, a kink does not.
};

static Join join(const genfield::Ground& g, double x0, double y)
{
    auto grad = [&](double x) {
        const double e = 2;
        const double gx = (g.height(x + e, y) - g.height(x - e, y)) / (2 * e), gy = (g.height(x, y + e) - g.height(x, y - e)) / (2 * e);
        return std::pair{gx, gy};
    };
    auto jump = [&](double d) {
        const auto [ax, ay] = grad(x0 - d);
        const auto [bx, by] = grad(x0 + d);
        return std::hypot(bx - ax, by - ay);
    };
    Join j;
    j.heightJump = std::abs(g.height(x0 + 0.1, y) - g.height(x0 - 0.1, y));
    j.slopeJump = jump(2);
    j.slopeJumpFar = jump(8);
    return j;
}

// A V-shaped valley along x = 0: continuous height, a kink in slope.
struct Kinked final : genfield::Ground
{
    double height(double x, double) const override { return 0.2 * std::abs(x); }
    void weights(double, double, genfield::Sample&) const override {}
};

// A 2 cm step at x = 0.
struct Stepped final : genfield::Ground
{
    double height(double x, double y) const override { return 0.01 * y + (x >= 0 ? 2 : 0); }
    void weights(double, double, genfield::Sample&) const override {}
};

// Steep ground: 1 in 1, 45 degrees.
struct Tilted final : genfield::Ground
{
    double height(double x, double) const override { return x; }
    void weights(double, double, genfield::Sample&) const override {}
};

static bool joinIsSmooth(const Join& j) { return j.heightJump < 0.05 && j.slopeJump < 0.02 && j.slopeJump <= 0.6 * j.slopeJumpFar + 0.002; }

// ---------------------------------------------------------------------------------------------

static void regionIsDeterministicPerSeedAndDiffersAcrossSeeds()
{
    std::set<uint64_t> digests;
    std::set<std::pair<int, int>> places;
    for (uint32_t seed : kSeeds)
    {
        const World& w = world(seed);
        CHECK(w.region.ok());
        if (!w.region.ok())
        {
            std::fprintf(stderr, "seed %u: %s\n", seed, w.region.error.c_str());
            continue;
        }
        // A fresh simulation and selection give the same region, bit for bit.
        Settings s;
        s.seed = seed;
        const planetground::Snapshot again = planetground::simulate(seed, s.depth, s.step);
        const Region r2 = chooseRegion(again, s);
        CHECK(r2.ok() && r2.cell == w.region.cell && r2.edge == w.region.edge && digest(r2) == digest(w.region));
        // A client rebuilds it from the replicated cell and edge alone.
        const Region client = regionAt(again, s, w.region.cell, w.region.edge);
        CHECK(client.ok() && digest(client) == digest(w.region));
        // The choice is a temperate watershed: it drains to the sea and collects from upstream.
        const planet::Cell& c = w.snap.world->cells[size_t(w.region.cell)];
        CHECK(c.down >= 0 && c.area >= 2 && c.temp >= 6 && c.temp <= 18 && c.h >= 20);
        CHECK(w.region.faces.a != w.region.faces.b && faceAxis(w.region.faces.a) != faceAxis(w.region.faces.b));
        digests.insert(digest(w.region));
        places.insert({w.region.cell, w.region.edge});
        std::printf("seed %u: cell %d (%.0f m, %.1f C, rain %.3f, upstream %d cells, drains to %d), faces %d -> %d, starts at x %.0f\n", seed,
                    w.region.cell, w.region.elevation, w.region.temperature, w.region.rain, w.region.area, w.region.down, w.region.faces.a,
                    w.region.faces.b, w.region.starts.empty() ? 0.0 : w.region.starts[0].x);
    }
    CHECK(digests.size() == std::size(kSeeds));
    CHECK(places.size() == std::size(kSeeds));
    // Bad input is refused with a reason.
    const World& w = world(73);
    CHECK(!regionAt(w.snap, Settings{}, -1, 0).ok());
    CHECK(!regionAt(w.snap, Settings{}, 0, 99).ok());
    Settings bad;
    bad.scale.radiusMetres = 1234.5;
    CHECK(!chooseRegion(w.snap, bad).ok());
    CHECK(!chooseRegion(planetground::Snapshot{}, Settings{}).ok());
}

static void startsAreDryAndFlat()
{
    for (uint32_t seed : kSeeds)
    {
        const Region& r = world(seed).region;
        if (!r.ok())
            continue;
        const genfield::Field f = fieldFor(r);
        CHECK(r.starts.size() == kStartCount);
        if (r.starts.size() != kStartCount)
            continue;
        for (size_t i = 0; i < r.starts.size(); ++i)
            for (size_t j = 0; j < i; ++j)
                CHECK(std::hypot(r.starts[i].x - r.starts[j].x, r.starts[i].y - r.starts[j].y) >= 2 * kLane);
        for (const Start& s : r.starts)
        {
            // Dry: well above the sea in the simulation itself, not only by the weight.
            const planetground::Readout at = r.ground->readout(s.x, s.y);
            CHECK(at.elevation >= kDryElevation);
            CHECK(genfield::sample(f, s.x, s.y).exclusion < 0.01);
            CHECK(r.ground->faceAt(s.x, s.y) == r.faces.a);
            // Flat: checked here on a finer 25 cm grid than the 50 cm one the code uses.
            double lo = 1e300, hi = -1e300;
            for (double dy = -kFlatRadius; dy <= kFlatRadius; dy += 25)
                for (double dx = -kFlatRadius; dx <= kFlatRadius; dx += 25)
                    if (dx * dx + dy * dy <= kFlatRadius * kFlatRadius)
                    {
                        const double h = genfield::surfaceHeight(f, s.x + dx, s.y + dy);
                        lo = std::min(lo, h), hi = std::max(hi, h);
                    }
            CHECK(hi - lo <= kFlatRange + 5);
            CHECK(std::abs(s.z - genfield::surfaceHeight(f, s.x, s.y)) < 1e-9);
            std::printf("seed %u start (%.0f, %.0f): %.1f m above the sea, %.1f cm of relief within 2 m, face %d\n", seed, s.x, s.y,
                        at.elevation, hi - lo, r.ground->faceAt(s.x, s.y));
        }
        CHECK(checkRoute(f, r.routeFrom, r.routeTo).empty());
        // No boulder reaches a lane: its rotated footprint (up to 1.31 radius) stays clear of a horse's
        // capsule (34 cm) on either lane, from the starts to the route's end.
        int stones = 0;
        for (int64_t tx = streaming::tileAt(f, r.routeFrom - 1000, 0).x; tx <= streaming::tileAt(f, r.routeTo, 0).x; ++tx)
            for (int64_t ty = -2; ty <= 1; ++ty)
                for (const streaming::Boulder& b : streaming::boulders(f, {tx, ty}))
                {
                    ++stones;
                    for (double lane : {-kLane, kLane})
                        CHECK(std::abs(b.y - lane) > 1.31 * b.radius + 34 + 10);
                }
        CHECK(stones > 0);
    }
    // The start rule refuses steep ground: the check can fail.
    genfield::Field steep;
    steep.ground = std::make_shared<Tilted>();
    CHECK(!flatAndDry(steep, 0, 0));
    CHECK(!checkRoute(steep, 0, 1000).empty());
}

static void routeCrossesTheFaceEdgeContinuouslyAtMixedDetail()
{
    for (uint32_t seed : kSeeds)
    {
        const Region& r = world(seed).region;
        if (!r.ok())
            continue;
        const genfield::Field f = fieldFor(r);
        const double S = planetground::cmPerFaceUnit(r.settings.scale);
        // The route leaves face a and reaches face b at x = 0, checked from the raw direction.
        CHECK(planetground::surfaceOf(r.ground->directionAt(-5, 0)).face == r.faces.a);
        CHECK(planetground::surfaceOf(r.ground->directionAt(5, 0)).face == r.faces.b);
        CHECK(r.ground->faceAt(r.routeFrom, 0) == r.faces.a && r.ground->faceAt(r.routeTo, 0) == r.faces.b);
        int checked = 0, smooth = 0;
        double worstHeight = 0, worstSlope = 0, worstFaces = 0;
        for (double y = -2000; y <= 2000; y += 50)
        {
            // Both faces' own planet ground agrees on the edge itself.
            const planet::V p = r.ground->directionAt(0, y);
            double faceCm[2];
            for (int k = 0; k < 2; ++k)
            {
                const int face = k ? r.faces.b : r.faces.a, a = faceAxis(face);
                const double on = axis(p, a);
                faceCm[k] = r.ground->face(face).height(axis(p, (a + 1) % 3) / on * S, axis(p, (a + 2) % 3) / on * S);
            }
            worstFaces = std::max(worstFaces, std::abs(faceCm[0] - faceCm[1]));
            const Join j = join(*r.ground, 0, y);
            worstHeight = std::max(worstHeight, j.heightJump), worstSlope = std::max(worstSlope, j.slopeJump);
            smooth += joinIsSmooth(j);
            ++checked;
        }
        CHECK(worstFaces < 1e-6);
        CHECK(smooth == checked);
        std::printf("seed %u edge: faces agree within %.2g cm, height jump %.2g cm, slope jump %.2g over %d points\n", seed, worstFaces,
                    worstHeight, worstSlope, checked);
        // Mixed detail: the collision tile before the edge against coarser visual tiles after it.
        for (int64_t ty = -2; ty <= 1; ++ty)
        {
            const genfield::Surface before = genfield::build(f, genfield::patchRegion(f, -1, ty));
            CHECK(before.ok());
            std::set<std::pair<float, float>> edgeA;
            for (const genfield::Vertex& v : before.vertices)
                if (v.x == 0.0f)
                    edgeA.insert({v.y, v.z});
            CHECK(edgeA.size() == size_t(genfield::cellsPerPatch(f.layout)) + 1);
            for (int level = 0; level <= streaming::kMaxLevel; ++level)
            {
                std::set<std::pair<float, float>> edgeB;
                for (const genfield::Vertex& v : streaming::visualMesh(f, {0, ty}, level))
                    if (v.x == 0.0f)
                        edgeB.insert({v.y, v.z});
                CHECK(edgeA == edgeB);
            }
        }
    }
    // The join checks fail on a kink and on a step, so a broken join would not pass.
    CHECK(!joinIsSmooth(join(Kinked{}, 0, 0)));
    CHECK(!joinIsSmooth(join(Stepped{}, 0, 0)));
    // And they pass a smooth join that is not the planet: the same check on a control line.
    const Region& r = world(73).region;
    if (r.ok())
        CHECK(joinIsSmooth(join(*r.ground, -3000, 120)));
}

static void residencyStaysBoundedAlongTheRoute()
{
    const Region& r = world(73).region;
    if (!r.ok())
        return;
    const genfield::Field f = fieldFor(r);
    for (bool server : {true, false})
    {
        streaming::Streamer s(streamConfig(server, 0), f);
        CHECK(s.error().empty());
        const double dt = 1.0 / 30, gallop = 772, trot = 348;
        // Rider 1 gallops out 200 m past the edge and back; rider 2 trots behind.
        struct Horse
        {
            uint32_t id;
            double x, y, speed, dir = 1;
        };
        std::vector<Horse> horses{{1, r.starts[0].x, r.starts[0].y, gallop}, {2, r.starts[1].x, r.starts[1].y, trot}};
        std::map<streaming::TileKey, uint64_t> firstSolids;
        size_t maxResident = 0, mixedEdges = 0, revisitsSame = 0, revisitsDiffer = 0, unsupported = 0;
        bool crossed = false;
        for (int tick = 0; tick < 30 * 120; ++tick)
        {
            std::vector<streaming::Rider> riders;
            for (const Horse& h : horses)
                riders.push_back({h.id, h.x, h.y, h.speed * h.dir, 0});
            s.update(riders, 1);
            for (const streaming::Job& j : s.dispatch())
                s.complete(streaming::build(j));
            for (const streaming::Apply& a : s.apply())
                if (a.collision && a.build)
                {
                    const auto [it, fresh] = firstSolids.emplace(a.key, a.build->checksum);
                    if (!fresh)
                        (it->second == a.build->checksum ? revisitsSame : revisitsDiffer)++;
                }
            const streaming::Stats st = s.stats();
            maxResident = std::max(maxResident, st.resident);
            if (tick > 30)
                for (const streaming::Rider& rd : riders)
                    unsupported += !s.canStand(rd.x, rd.y);
            // Mixed detail across the edge: resident neighbours on either side of x = 0 at different levels.
            if (!server)
                for (const auto& [k, t] : s.tiles())
                    if (k.x == -1 && t.level >= 0)
                        if (const streaming::TileState* other = s.tile({0, k.y}); other && other->level >= 0 && other->level != t.level)
                            ++mixedEdges;
            for (Horse& h : horses)
            {
                h.x += h.speed * h.dir * dt;
                if (h.x > 20000)
                    h.dir = -1;
                crossed |= h.x > 0;
            }
            if (horses[0].dir < 0 && horses[0].x < r.starts[0].x)
                break;
        }
        const streaming::Stats st = s.stats();
        CHECK(crossed);
        CHECK(maxResident <= s.config().maxResident);
        CHECK(st.overBudget == 0);
        CHECK(st.evicted > 0);   // Tiles were unloaded...
        CHECK(revisitsSame > 0); // ...and returned with the same solids,
        CHECK(revisitsDiffer == 0);
        CHECK(unsupported == 0); // and nobody stood on missing ground.
        if (!server)
            CHECK(mixedEdges > 0);
        std::printf("%s: max resident %zu of %zu, evicted %llu, revisited %zu tiles with identical solids, mixed-detail edge ticks %zu\n",
                    server ? "server" : "client", maxResident, s.config().maxResident, static_cast<unsigned long long>(st.evicted),
                    revisitsSame, mixedEdges);
    }
}

static void ridgesMatchThePlanet()
{
    for (uint32_t seed : kSeeds)
    {
        const World& w = world(seed);
        const Region& r = w.region;
        if (!r.ok())
            continue;
        const FarSpec spec;
        const Far far = farField(*r.ground, 0, 0, spec);
        CHECK(far.mesh.size() % 3 == 0 && !far.mesh.empty());
        for (const FarPoint& p : far.points)
        {
            CHECK(p.z == r.ground->broadHeight(p.x, p.y) - p.sink);
            CHECK(p.sink >= spec.sink);
        }
        // Independent of the sampler: at a simulation cell's own direction the broad height is
        // that cell's elevation. A wrong, mirrored or shifted chart lands elsewhere.
        const double R = cmPerRadian(r.settings);
        int cells = 0;
        double worst = 0;
        const planet::World& pw = *w.snap.world;
        for (int i = 0; i < pw.size(); ++i)
        {
            const planet::V p = pw.grid.points[size_t(i)];
            if (p.dot(r.basis.centre) < 0.9)
                continue;
            double x = 0, y = 0;
            chartOf(r.basis, R, p, x, y);
            if (std::hypot(x, y) > spec.outer)
                continue;
            const double expect = r.settings.lift + pw.cells[size_t(i)].h * 100 * r.settings.scale.reliefScale - r.ground->datum();
            worst = std::max(worst, std::abs(r.ground->broadHeight(x, y) - expect));
            ++cells;
        }
        CHECK(cells >= 3);
        CHECK(worst < 0.01);
        // The same check on a mirrored chart fails: it samples the wrong side of the centre.
        Basis mirrored = r.basis;
        mirrored.south = mirrored.south * -1;
        const ChartGround wrong(w.snap, r.settings, mirrored);
        double wrongWorst = 0;
        for (int i = 0; i < pw.size(); ++i)
        {
            const planet::V p = pw.grid.points[size_t(i)];
            double x = 0, y = 0;
            chartOf(r.basis, R, p, x, y);
            if (p.dot(r.basis.centre) < 0.9 || std::hypot(x, y) > spec.outer || std::abs(y) < 1000)
                continue;
            const double expect = r.settings.lift + pw.cells[size_t(i)].h * 100 * r.settings.scale.reliefScale - wrong.datum();
            wrongWorst = std::max(wrongWorst, std::abs(wrong.broadHeight(x, y) - expect));
        }
        CHECK(wrongWorst > 100);
        // The near ground covers the far field wherever both exist: streamed tiles hide it.
        const genfield::Field f = fieldFor(r);
        double minGap = 1e300, maxGap = -1e300;
        for (size_t i = 0; i < far.points.size(); i += 7)
        {
            const FarPoint& p = far.points[i];
            const double gap = genfield::detail::height(f, p.x, p.y) - p.z;
            minGap = std::min(minGap, gap - p.sink), maxGap = std::max(maxGap, gap - p.sink);
        }
        CHECK(minGap >= -1e-6);
        CHECK(maxGap <= 100 * r.settings.scale.fineRelief + 1);
        // The highest far point within 3 km resolves into streamed ground at the same place.
        const FarPoint* ridge = nullptr;
        for (const FarPoint& p : far.points)
            if (std::hypot(p.x, p.y) <= 300000 && (!ridge || p.z > ridge->z))
                ridge = &p;
        CHECK(ridge != nullptr);
        if (ridge)
        {
            const streaming::TileKey k = streaming::tileAt(f, ridge->x, ridge->y);
            const streaming::TileBuild b = streaming::build({1, k, f, 1, 0, true, -1, {}, nullptr});
            CHECK(b.hasCollision);
            const double near = genfield::surfaceHeight(f, ridge->x, ridge->y);
            CHECK(near >= ridge->z + ridge->sink - 1 && near <= ridge->z + ridge->sink + 100 * r.settings.scale.fineRelief + 1);
            std::printf("seed %u far field: %zu points, %zu cells match their elevation within %.2g cm, near ground %.0f..%.0f cm above it; "
                        "ridge at (%.0f m, %.0f m) %.0f m above the centre resolves to tile %lld,%lld\n",
                        seed, far.points.size(), size_t(cells), worst, minGap, maxGap, ridge->x / 100, ridge->y / 100,
                        (ridge->z + ridge->sink - r.settings.lift) / 100, static_cast<long long>(k.x), static_cast<long long>(k.y));
        }
    }
}

// The issue asks for a comparison of a sampled location on the small PlanetGround fixture and the
// streamed region at the same version, seed and step. Heights match after the chart's datum;
// weights match except the route's own track; solids and edits differ by design (their ids use
// the chart's cells and a region seed).
static void fixtureAndStreamedRegionAgree()
{
    const World& w = world(73);
    const Region& r = w.region;
    if (!r.ok())
        return;
    const double S = planetground::cmPerFaceUnit(r.settings.scale);
    const Start& s = r.starts[0];
    const planetground::Anchor anchor = planetground::surfaceOf(r.ground->directionAt(s.x, s.y));
    const planetground::Placed fixture = planetground::place(w.snap, anchor, r.settings.scale);
    CHECK(fixture.ok());
    if (!fixture.ok())
        return;
    const genfield::Field chart = fieldFor(r);
    double worstH = 0, worstW = 0;
    int n = 0;
    for (double dy = -400; dy <= 400; dy += 100)
        for (double dx = -400; dx <= 400; dx += 100)
        {
            const planet::V p = r.ground->directionAt(s.x + dx, s.y + dy);
            const planetground::Anchor a = planetground::surfaceOf(p);
            if (a.face != anchor.face)
                continue;
            const genfield::Sample fs = genfield::sample(fixture.field, a.u * S, a.v * S);
            const genfield::Sample cs = genfield::sample(chart, s.x + dx, s.y + dy);
            worstH = std::max(worstH, std::abs((cs.height - r.settings.lift + r.ground->datum()) - (fs.height - fixture.field.layout.baseZ)));
            worstW = std::max({worstW, std::abs(cs.soil - fs.soil), std::abs(cs.wetness - fs.wetness), std::abs(cs.exclusion - fs.exclusion)});
            ++n;
        }
    CHECK(n > 40);
    CHECK(worstH < 1e-4);
    CHECK(worstW < 1e-9);
    std::printf("fixture vs streamed region at seed 73 step %d, %d points: height differs by at most %.2g cm, soil/wetness/exclusion by %.2g; "
                "path differs (the route's track); solid ids and edit keys differ by design (chart cells, region seed)\n",
                r.settings.step, n, worstH, worstW);
}

int main()
{
    regionIsDeterministicPerSeedAndDiffersAcrossSeeds();
    startsAreDryAndFlat();
    routeCrossesTheFaceEdgeContinuouslyAtMixedDetail();
    residencyStaysBoundedAlongTheRoute();
    ridgesMatchThePlanet();
    fixtureAndStreamedRegionAgree();
    if (failures)
    {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("All GlobeEntry tests passed.\n");
    return 0;
}
