// Offline checks for the generation field. Run with Tools/GenerationField/build.sh.
#include "Field.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>

using namespace genfield;

static int failures = 0;
#define CHECK(cond)                                                                    \
    do                                                                                 \
        if (!(cond))                                                                   \
        {                                                                              \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                \
        }                                                                              \
    while (0)

static bool sameCells(const Surface& whole, const Surface& part)
{
    for (int64_t j = part.region.y0; j < part.region.y1; ++j)
        for (int64_t i = part.region.x0; i < part.region.x1; ++i)
            for (int k = 0; k < 6; ++k)
                if (!(whole.cell(i, j)[k] == part.cell(i, j)[k]))
                    return false;
    for (int64_t j = part.region.y0; j <= part.region.y1; ++j)
        for (int64_t i = part.region.x0; i <= part.region.x1; ++i)
            if (whole.corner(i, j) != part.corner(i, j))
                return false;
    return true;
}

static Field negativeField(uint64_t seed = 73)
{
    // A 2 × 2 fixture centred on the world origin, so seams and the hill cross negative X and Y.
    Field f;
    f.seed = seed;
    f.layout.originX = -1000, f.layout.originY = -1000;
    f.layout.patchesX = 2, f.layout.patchesY = 2;
    f.layout.hillX = 1000, f.layout.hillY = 1000;
    return f;
}

static void randomIsPinned()
{
    Random r{0};
    CHECK(r.next() == 0xE220A8397B1DCDAFull);
    CHECK(r.next() == 0x6E789E6AA1B965F4ull);
    CHECK(r.next() == 0x06C45D188009454Full);
    static_assert(layerId("Rocks") != layerId("Flowers"));
}

static void splitsMatch(const Field& f, const Region& whole, int64_t seamX, int64_t seamY)
{
    const Surface all = build(f, whole);
    CHECK(all.ok());
    const Region left{whole.x0, whole.y0, seamX, whole.y1}, right{seamX, whole.y0, whole.x1, whole.y1};
    // Built as one region and as two halves in each order.
    const Surface a1 = build(f, left), b1 = build(f, right);
    const Surface b2 = build(f, right), a2 = build(f, left);
    CHECK(sameCells(all, a1) && sameCells(all, b1) && sameCells(all, a2) && sameCells(all, b2));
    CHECK(checksum(a1) == checksum(a2) && checksum(b1) == checksum(b2));
    // The shared edge is the same doubles on both sides.
    for (int64_t j = whole.y0; j <= whole.y1; ++j)
        CHECK(a1.corner(seamX, j) == b1.corner(seamX, j));
    // A seam across the other axis.
    const Region top{whole.x0, whole.y0, whole.x1, seamY}, bottom{whole.x0, seamY, whole.x1, whole.y1};
    CHECK(sameCells(all, build(f, bottom)) && sameCells(all, build(f, top)));
    CHECK(all.vertices.size() == size_t((whole.x1 - whole.x0) * (whole.y1 - whole.y0) * 6));
}

static void halvesMatchTheWhole()
{
    // Negative world coordinates through the hill, split at the patch join and mid-patch.
    const Field centred = negativeField();
    const int64_t n = cellsPerPatch(centred.layout);
    splitsMatch(centred, fixtureRegion(centred), n, n);
    splitsMatch(centred, fixtureRegion(centred), n - 7, n + 3);
    CHECK(build(centred, fixtureRegion(centred)).corner(n, n) > 100); // The seam runs over the hilltop.
    // Negative lattice indices: half of this region lies outside the default fixture.
    const Field f;
    splitsMatch(f, {-n, -n / 2, n, n / 2}, 0, 0);
}

static void trianglesFaceUpAndMatchTheHeightQuery()
{
    const Field f;
    const Surface s = build(f, fixtureRegion(f));
    CHECK(s.ok());
    for (size_t t = 0; t < s.vertices.size(); t += 3)
    {
        const Vertex &p0 = s.vertices[t], &p1 = s.vertices[t + 1], &p2 = s.vertices[t + 2];
        const double ux = p1.x - p2.x, uy = p1.y - p2.y, vx = p0.x - p2.x, vy = p0.y - p2.y;
        CHECK(ux * vy - uy * vx > 0);
        CHECK(p0.nz > 0.7f);
        // Every vertex lies on surfaceHeight, the query callers use to stand things on the ground.
        for (const Vertex* p : {&p0, &p1, &p2})
            CHECK(std::abs(surfaceHeight(f, p->x, p->y) - p->z) < 1e-3);
    }
    // Inside a cell the query follows the facet, not the smooth field.
    Random r{5};
    for (int k = 0; k < 2000; ++k)
    {
        const double x = f.layout.originX + 2000 * r.uniform(), y = f.layout.originY + 1000 * r.uniform();
        const double surface = surfaceHeight(f, x, y), smooth = sample(f, x, y).height;
        CHECK(std::abs(surface - smooth) < 3);
        CHECK(std::abs(surfaceHeight(f, x + 1e-7, y) - surface) < 1e-3);
    }
}

static void markersHaveOneOwner()
{
    for (const Field& f : {negativeField(), Field{}})
    {
        const Layer markers{layerId("Markers"), 70};
        const PatchId patches[] = {{-1, -1}, {0, -1}, {-1, 0}, {0, 0}};
        std::map<uint64_t, Candidate> forward, backward;
        int count = 0;
        for (const PatchId& p : patches)
        {
            const Placement got = candidates(f, markers, p);
            CHECK(got.ok());
            for (const Candidate& c : got.items)
            {
                ++count;
                CHECK(forward.emplace(c.id, c).second); // Exactly once across all patches.
                CHECK(patchAt(f, c.x, c.y) == p && c.owner == p);
            }
        }
        for (int k = 3; k >= 0; --k)
            for (const Candidate& c : candidates(f, markers, patches[k]).items)
                backward.emplace(c.id, c);
        CHECK(forward.size() == size_t(count) && count > 50);
        CHECK(forward == backward);
        // Identity follows the world cell, not the patch or call order.
        for (const auto& [id, c] : forward)
            CHECK(id == key(f, markers.id, c.cellX, c.cellY));
    }
}

static void layersAreIndependent()
{
    const Field f;
    const Layer rocks{layerId("Rocks"), 200}, flowers{layerId("Flowers"), 40};
    const auto before = candidates(f, rocks, {1, 0}).items;
    const auto petals = candidates(f, flowers, {1, 0}).items;
    const auto after = candidates(f, rocks, {1, 0}).items;
    CHECK(before == after && !before.empty() && petals.size() > before.size());
    std::set<uint64_t> ids;
    for (auto& c : before) ids.insert(c.id);
    for (auto& c : petals) CHECK(!ids.count(c.id));
}

static void placementAvoidsThePathAndKeepOut()
{
    const Field f;
    const Layer dense{layerId("Dense"), 25};
    int seen = 0;
    for (int px = 0; px < 2; ++px)
        for (const Candidate& c : candidates(f, dense, {px, 0}).items)
        {
            ++seen;
            CHECK(c.at.path <= dense.maxPath && c.at.exclusion <= dense.maxExclusion);
            const double u = c.x - f.layout.originX, v = c.y - f.layout.originY;
            CHECK(std::hypot(u - f.layout.keepOutX, v - f.layout.keepOutY) > f.layout.keepOutRadius - 10);
        }
    CHECK(seen > 1000);
    // The keep-out and path really are in the fixture.
    CHECK(sample(f, f.layout.originX + f.layout.keepOutX, f.layout.originY + f.layout.keepOutY).exclusion == 1);
    CHECK(sample(f, f.layout.originX + 1000, f.layout.originY + detail::pathCentre(f.layout, 1000)).path == 1);
}

static void seedAndVersionChangeThePattern()
{
    Field a, b, c;
    b.seed = 74;
    c.version = kVersion + 1;
    const Surface sa = build(a, fixtureRegion(a)), sb = build(b, fixtureRegion(b)), sc = build(c, fixtureRegion(c));
    CHECK(checksum(sa) != checksum(sb) && checksum(sa) != checksum(sc));
    const Layer markers{layerId("Markers"), 70};
    CHECK(!(candidates(a, markers, {0, 0}).items == candidates(b, markers, {0, 0}).items));
    // Same inputs, same answer.
    CHECK(checksum(sa) == checksum(build(a, fixtureRegion(a))));
}

static void invalidInputFailsCleanly()
{
    const Field f;
    for (const Region r : {Region{0, 0, 0, 10}, Region{5, 0, 4, 10}, Region{0, 3, 10, 3}, Region{0, 0, 2048, 1024}})
    {
        const Surface s = build(f, r);
        CHECK(!s.ok() && s.vertices.empty() && s.heights.empty());
    }
    Field bad = f;
    bad.layout.cell = 0;
    CHECK(!validate(bad).empty() && !build(bad, {0, 0, 1, 1}).ok());
    bad = f, bad.layout.cell = 30; // 1000 cm is not a whole number of 30 cm cells.
    CHECK(!validate(bad).empty());
    bad = f, bad.layout.patchesX = 0;
    CHECK(!validate(bad).empty());
    bad = f, bad.layout.patchSize = std::nan("");
    CHECK(!validate(bad).empty() && !candidates(bad, Layer{1, 100}, {0, 0}).ok());
    CHECK(!candidates(f, Layer{1, 0}, {0, 0}).ok() && !candidates(f, Layer{1, 2}, {0, 0}).ok());
}

static void beyondTheEdgeIsFlat()
{
    const Field f;
    for (double x : {-1e6, -5000.0, f.layout.originX - 20, f.layout.originX + 2020, 1e6})
    {
        const Sample s = sample(f, x, f.layout.originY + 500);
        CHECK(s.height == f.layout.baseZ && s.nz == 1);
    }
    // The outer edge meets flat ground; the join between the patches does not.
    const Surface s = build(f, fixtureRegion(f));
    const int64_t n = cellsPerPatch(f.layout);
    for (int64_t j = 0; j <= n; ++j)
        CHECK(s.corner(0, j) == f.layout.baseZ && s.corner(2 * n, j) == f.layout.baseZ);
    CHECK(s.corner(n, n / 2) > f.layout.baseZ);
}

static void presetsAndRideability()
{
    // Sweep seeds: no facet steeper than the horse can climb, the hill is always there, the path
    // stays flatter than the meadow around it.
    double steepest = 1, lowestTop = 1e9, highestTop = 0;
    std::set<uint64_t> digests;
    for (uint64_t seed = 0; seed < 200; ++seed)
    {
        Field f;
        f.seed = seed;
        const Surface s = build(f, fixtureRegion(f));
        CHECK(s.ok());
        digests.insert(checksum(s));
        for (const Vertex& v : s.vertices)
            steepest = std::min(steepest, double(v.nz));
        const double top = surfaceHeight(f, f.layout.originX + f.layout.hillX, f.layout.originY + f.layout.hillY);
        lowestTop = std::min(lowestTop, top), highestTop = std::max(highestTop, top);
        Field flat = f;
        flat.preset = Preset::Flat;
        const Surface fs = build(flat, fixtureRegion(flat));
        for (double h : fs.heights)
            CHECK(h == f.layout.baseZ);
    }
    const double degrees = std::acos(steepest) * 180 / 3.14159265358979;
    std::printf("seed sweep: 200 seeds, %zu distinct surfaces, steepest facet %.1f deg, hill top %.0f-%.0f cm\n",
                digests.size(), degrees, lowestTop, highestTop);
    CHECK(digests.size() == 200);
    CHECK(degrees < 30); // The walkable limit is 44.8 degrees.
    CHECK(lowestTop > 90 && highestTop < 140);
}

// genfield::dm returns the same bits everywhere: its pinned digest must match, and it must stay
// within a few ulps of the C library on the ranges the generators use.
static long long ulpsApart(double a, double b)
{
    if (a == b)
        return 0;
    long long x, y;
    std::memcpy(&x, &a, sizeof x), std::memcpy(&y, &b, sizeof y);
    if ((x < 0) != (y < 0))
        return 1LL << 60;
    return x > y ? x - y : y - x;
}

static void detMathIsPinnedAndAccurate()
{
    CHECK(dm::goldenHash() == dm::kGoldenHash);
    long long worst = 0, worstPow = 0;
    for (int i = -20000; i <= 20000; ++i)
    {
        const double t = i * 0.00137, wide = i * 79.3, pos = 1e-9 + (i + 20000) * 0.000731;
        for (const auto& [mine, theirs] : {std::pair{dm::sin(t), std::sin(t)}, {dm::cos(t), std::cos(t)}, {dm::sin(wide), std::sin(wide)},
                                           {dm::cos(wide), std::cos(wide)}, {dm::exp(t * 8), std::exp(t * 8)}, {dm::log(pos), std::log(pos)},
                                           {dm::log2(pos * 37), std::log2(pos * 37)}, {dm::hypot(t, wide), std::hypot(t, wide)},
                                           {dm::atan2(t, 1.3 - t * 0.7), std::atan2(t, 1.3 - t * 0.7)}})
            if (std::fabs(theirs) > 1e-300)
                worst = std::max(worst, ulpsApart(mine, theirs));
        worstPow = std::max(worstPow, ulpsApart(dm::pow(pos * 0.03, 1.42), std::pow(pos * 0.03, 1.42)));
    }
    CHECK(worst <= 4);
    CHECK(worstPow <= 64);
    CHECK(dm::atan2(1, 0) == 0.5 * dm::kPi && dm::atan2(0, -1) == dm::kPi && dm::pow(-2, 3) == -8 && dm::log2(8) == 3);
    CHECK(dm::sin(0) == 0 && dm::cos(0) == 1 && dm::exp(0) == 1 && dm::log(1) == 0 && dm::hypot(3, 4) == 5);
}

// Ground paint: a pale soil track whose edge blends across facets, and contact shade that darkens
// only around an occluder and agrees on both sides of a patch join.
static void groundPaintFramesTheTrackAndShadesContact()
{
    const Field f;
    const Layout& l = f.layout;
    auto lum = [](Rgb c) { return 0.3 * c.r + 0.59 * c.g + 0.11 * c.b; };
    const double cy = l.originY + detail::pathCentre(l, 1000);
    const Surface s = build(f, fixtureRegion(f));
    double track = 0, meadow = 0;
    int trackN = 0, meadowN = 0, blended = 0;
    for (size_t t = 0; t < s.vertices.size(); t += 3)
    {
        const Vertex* v = &s.vertices[t];
        blended += !(v[0].colour == v[1].colour) || !(v[1].colour == v[2].colour);
        for (int k = 0; k < 3; ++k)
        {
            const Sample at = sample(f, v[k].x, v[k].y);
            if (at.path == 1 && at.exclusion == 0)
            {
                track += lum(v[k].colour), ++trackN;
                CHECK(v[k].family == kFamilySoil);
            }
            else if (at.path == 0 && at.exclusion == 0)
            {
                meadow += lum(v[k].colour), ++meadowN;
                CHECK(v[k].family == kFamilyGrass);
            }
            CHECK(v[k].contact >= 0 && v[k].contact <= 1 && v[k].drain >= 0 && v[k].drain <= 1);
        }
    }
    CHECK(trackN > 0 && meadowN > 0 && track / trackN > meadow / meadowN + 40); // a clear pale track
    CHECK(blended > int(s.vertices.size() / 3) / 4);                          // colour flows across facets
    // A post beside the path, straddling the join between the two patches.
    const std::vector<Occluder> post{{l.originX + 1000, cy + 300, 8, 8, 60, 0.5}};
    const Surface a = build(f, patchRegion(f, 0, 0), post), b = build(f, patchRegion(f, 1, 0), post);
    const Surface plain = build(f, patchRegion(f, 1, 0));
    float near = 0, far = 0;
    for (size_t k = 0; k < b.vertices.size(); ++k)
    {
        const double d = std::hypot(b.vertices[k].x - post[0].x, b.vertices[k].y - post[0].y);
        if (d < 30)
        {
            near = std::max(near, b.vertices[k].contact - plain.vertices[k].contact);
            CHECK(lum(b.vertices[k].colour) <= lum(plain.vertices[k].colour));
        }
        else if (d > 200)
            far = std::max(far, std::abs(b.vertices[k].contact - plain.vertices[k].contact));
    }
    CHECK(near > 0.3f && far == 0);
    std::map<std::pair<float, float>, float> join;
    for (const Vertex& v : a.vertices)
        if (v.x == float(l.originX + 1000))
            join[{v.x, v.y}] = v.contact;
    int matched = 0;
    for (const Vertex& v : b.vertices)
        if (auto it = join.find({v.x, v.y}); it != join.end())
        {
            CHECK(it->second == v.contact);
            ++matched;
        }
    CHECK(matched > 0);
}

int main()
{
    detMathIsPinnedAndAccurate();
    randomIsPinned();
    halvesMatchTheWhole();
    trianglesFaceUpAndMatchTheHeightQuery();
    markersHaveOneOwner();
    layersAreIndependent();
    placementAvoidsThePathAndKeepOut();
    seedAndVersionChangeThePattern();
    invalidInputFailsCleanly();
    beyondTheEdgeIsFlat();
    presetsAndRideability();
    groundPaintFramesTheTrackAndShadesContact();
    if (failures)
    {
        std::fprintf(stderr, "%d checks failed\n", failures);
        return 1;
    }
    std::puts("generation field tests passed");
    return 0;
}
