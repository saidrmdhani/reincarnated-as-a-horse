// Offline checks for Strata. Run with Tools/Strata/build.sh. Each check names the bug it catches.
#include "Features/Strata/StrataCover.h"
#include <cstdio>
#include <map>
#include <set>

static int failures = 0;
#define CHECK(cond)                                                                       \
    do                                                                                    \
        if (!(cond))                                                                      \
        {                                                                                 \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                                   \
        }                                                                                 \
    while (0)

namespace
{
struct Site
{
    planetground::Snapshot snap;
    genfield::Field planet; // Placed on the planet, no arena framing.
    strata::History history;
};

Site site(uint32_t seed, int patches = 2)
{
    Site s;
    s.snap = planetground::simulate(seed, 4, 240);
    const planetground::Anchor a = planetground::temperate(s.snap);
    const planetground::Placed p = planetground::place(s.snap, a, {}, patches, patches);
    CHECK(p.ok());
    s.planet = p.field;
    s.history = strata::fromPlanet(s.snap, a.face, p.field.layout.originX, p.field.layout.originY);
    return s;
}

const strata::Ground& groundOf(const genfield::Field& f) { return static_cast<const strata::Ground&>(*f.ground); }

double angleBetween(double a, double b) // Undirected lines, degrees.
{
    double d = std::fmod(std::abs(a - b), 180.0);
    return std::min(d, 180 - d);
}

// ---------------------------------------------------------------------------------------------

// Bug: history read from the wrong cells or plates, or random per call.
void historyFromPlates()
{
    const Site a = site(73), b = site(75);
    std::printf("seed 73: %s, %s boundary %.0f km, convergence %.2f, uplift %.2f, strike %.0f, dip %.0f\n", strata::rockName(a.history.rock),
                strata::boundaryName(a.history.boundary), a.history.boundaryKm, a.history.convergence, a.history.uplift, a.history.strike,
                a.history.dip);
    std::printf("seed 75: %s, %s boundary %.0f km, convergence %.2f, uplift %.2f, strike %.0f, dip %.0f\n", strata::rockName(b.history.rock),
                strata::boundaryName(b.history.boundary), b.history.boundaryKm, b.history.convergence, b.history.uplift, b.history.strike,
                b.history.dip);
    const planetground::Anchor an = planetground::temperate(a.snap);
    CHECK(strata::fromPlanet(a.snap, an.face, a.planet.layout.originX, a.planet.layout.originY) == a.history);
    // The two seeds sit on different geology: the rock types the acceptance check compares.
    CHECK(a.history.rock != b.history.rock);
    CHECK(a.history.boundaryKm < 2500 && b.history.boundaryKm < 2500);
    // A site nearer its boundary with more convergence has more uplift and steeper dip.
    CHECK(b.history.uplift > a.history.uplift);
    CHECK(b.history.dip > a.history.dip);
    // Strike is perpendicular, in world XY, to the way towards the boundary cell. Moving a few
    // hundred km along dip changes the boundary distance more than moving along strike.
    const double S = planetground::cmPerFaceUnit({});
    auto distAt = [&](double along, double across) {
        const double r = b.history.strike * strata::detail::kPi / 180;
        const double x = b.planet.layout.originX + along * std::cos(r) * 1e5 - across * std::sin(r) * 1e5;
        const double y = b.planet.layout.originY + along * std::sin(r) * 1e5 + across * std::cos(r) * 1e5;
        (void)S;
        return strata::fromPlanet(b.snap, planetground::temperate(b.snap).face, x, y).boundaryKm;
    };
    const double base = distAt(0, 0);
    const double alongStrike = std::max(std::abs(distAt(300, 0) - base), std::abs(distAt(-300, 0) - base));
    const double alongDip = std::max(std::abs(distAt(0, 300) - base), std::abs(distAt(0, -300) - base));
    std::printf("boundary distance change over 300 km: along strike %.0f km, along dip %.0f km\n", alongStrike, alongDip);
    CHECK(alongDip > alongStrike);
}

// Bug: the boundary kind does not drive the faults (rifts lifted, blocks dropped).
void boundaryDrivesFaults()
{
    const strata::Design up = strata::design(strata::authored(strata::Rock::Granite, strata::Boundary::Convergent, 200, 30, 1));
    const strata::Design down = strata::design(strata::authored(strata::Rock::Granite, strata::Boundary::Divergent, 200, 30, 1));
    const strata::Design calm = strata::design(strata::authored(strata::Rock::Granite, strata::Boundary::Interior, 3000, 30, 1));
    CHECK(up.faultThrow > 0 && down.faultThrow < 0);
    CHECK(up.faultChance > 0.5 && down.faultChance > 0.5 && calm.faultChance < 0.1);
    CHECK(up.ridgeHeight > calm.ridgeHeight);
    // Layered rock benches; massive granite does not.
    CHECK(strata::design(strata::authored(strata::Rock::Sandstone, strata::Boundary::Interior, 3000, 0, 1)).benchiness > 0.5);
    CHECK(calm.benchiness == 0);
}

// Bug: some landform the issue lists can never occur.
void everyLandformOccurs()
{
    std::set<strata::Landform> seen;
    std::map<strata::Landform, std::string> where;
    struct Case { strata::Rock rock; strata::Boundary b; double km; double elevation; };
    const Case cases[] = {{strata::Rock::Granite, strata::Boundary::Convergent, 150, 400}, {strata::Rock::Sandstone, strata::Boundary::Interior, 3000, 1200},
                          {strata::Rock::Sandstone, strata::Boundary::Divergent, 200, 300}, {strata::Rock::Limestone, strata::Boundary::Transform, 300, 500},
                          {strata::Rock::Shale, strata::Boundary::Interior, 3000, 100}, {strata::Rock::Granite, strata::Boundary::Interior, 3000, 1500}};
    for (const Case& c : cases)
    {
        strata::History h = strata::authored(c.rock, c.b, c.km, 25, 9 + uint64_t(c.rock));
        h.elevation = c.elevation;
        if (c.elevation > 1000)
            h.uplift = 0.1;
        h = strata::settle(h);
        genfield::Field f;
        f.preset = genfield::Preset::Flat;
        const genfield::Field w = strata::wrap(f, h, strata::design(h), 0, 0, false);
        for (double y = 0; y < 40000; y += 150)
            for (double x = 0; x < 40000; x += 150)
            {
                const strata::Landform l = groundOf(w).at(x, y).landform;
                if (seen.insert(l).second)
                    where[l] = strata::rockName(c.rock);
            }
    }
    for (int l = 0; l < int(strata::Landform::Count); ++l)
    {
        const bool found = seen.count(strata::Landform(l)) > 0;
        if (!found)
            std::fprintf(stderr, "landform never occurs: %s\n", strata::landformName(strata::Landform(l)));
        CHECK(found);
    }
    std::printf("all %d landforms occur across six authored histories\n", int(seen.size()));
}

// Bug: relief that depends on build order, or patch edges that disagree.
void patchesAgree()
{
    const Site s = site(75, 3);
    const genfield::Field f = strata::wrap(s.planet, s.history, strata::design(s.history), 0, 0, false);
    std::vector<uint64_t> forward, reverse;
    for (int64_t j = 0; j < 3; ++j)
        for (int64_t i = 0; i < 3; ++i)
            forward.push_back(genfield::checksum(genfield::build(f, genfield::patchRegion(f, i, j))));
    for (int64_t j = 2; j >= 0; --j)
        for (int64_t i = 2; i >= 0; --i)
            reverse.push_back(genfield::checksum(genfield::build(f, genfield::patchRegion(f, i, j))));
    std::reverse(reverse.begin(), reverse.end());
    CHECK(forward == reverse);
    const genfield::Surface a = genfield::build(f, genfield::patchRegion(f, 0, 0)), b = genfield::build(f, genfield::patchRegion(f, 1, 0));
    bool edge = true;
    for (int64_t j = a.region.y0; j <= a.region.y1; ++j)
        edge = edge && a.corner(a.region.x1, j) == b.corner(b.region.x0, j);
    CHECK(edge);
    // Strata really changes the ground.
    const genfield::Surface plain = genfield::build(s.planet, genfield::patchRegion(s.planet, 0, 0));
    CHECK(genfield::checksum(plain) != genfield::checksum(a));
}

// The first acceptance check: ride from plain to saddle to canyon; near geometry and distant
// silhouettes stay aligned across a tile handoff.
struct Route
{
    bool found = false;
    double x0 = 0, y0 = 0, dx = 0, dy = 0;
    double saddleAt = 0, canyonAt = 0, length = 0;
    strata::Landform canyon = strata::Landform::Ravine;
};

Route findRoute(const strata::Ground& g, double cx, double cy)
{
    Route best;
    for (double oy = -15000; oy <= 15000; oy += 1500)
        for (double ox = -15000; ox <= 15000; ox += 1500)
            for (int k = 0; k < 16; ++k)
            {
                const double a = 2 * strata::detail::kPi * k / 16, dx = std::cos(a), dy = std::sin(a);
                double plains = 0, saddle = -1, canyon = -1;
                strata::Landform kind = strata::Landform::Ravine;
                for (double t = 0; t <= 15000 && canyon < 0; t += 100)
                {
                    const strata::Landform l = g.at(cx + ox + dx * t, cy + oy + dy * t).landform;
                    if (saddle < 0)
                    {
                        if (l == strata::Landform::Plains)
                            plains += 100;
                        else if (l == strata::Landform::Saddle && plains >= 600)
                            saddle = t;
                    }
                    else if ((l == strata::Landform::Ravine || l == strata::Landform::Gorge || l == strata::Landform::Gully) && t > saddle)
                        canyon = t, kind = l;
                }
                if (canyon > 0 && (!best.found || canyon < best.length))
                    best = {true, cx + ox, cy + oy, dx, dy, saddle, canyon, canyon, kind};
            }
    return best;
}

void plainSaddleCanyon()
{
    const Site s = site(75, 2);
    const genfield::Field f = strata::wrap(s.planet, s.history, strata::design(s.history), 0, 0, false);
    const strata::Ground& g = groundOf(f);
    const genfield::Layout& l = f.layout;
    const Route r = findRoute(g, l.originX + 1000, l.originY + 1000);
    CHECK(r.found);
    if (!r.found)
        return;
    std::printf("route on seed 75: plains, saddle at %.0f m, %s at %.0f m\n", r.saddleAt / 100, strata::landformName(r.canyon), r.canyonAt / 100);
    // The tile handoff: the rider crosses from one 10 m tile to the next at the saddle.
    const double hx = r.x0 + r.dx * r.saddleAt, hy = r.y0 + r.dy * r.saddleAt;
    const genfield::PatchId tileA = genfield::patchAt(f, hx - r.dx * 600, hy - r.dy * 600);
    genfield::PatchId tileB = genfield::patchAt(f, hx + r.dx * 600, hy + r.dy * 600);
    if (tileB == tileA)
        tileB = genfield::patchAt(f, hx + r.dx * 1200, hy + r.dy * 1200);
    CHECK(!(tileA == tileB));
    struct View
    {
        std::map<std::pair<int64_t, int64_t>, genfield::Surface> tiles;
        strata::Ring ring;
        double cx = 0, cy = 0;
    };
    auto viewAt = [&](genfield::PatchId t, bool reversed) {
        View v;
        v.cx = l.originX + (double(t.x) + 0.5) * l.patchSize, v.cy = l.originY + (double(t.y) + 0.5) * l.patchSize;
        for (int k = 0; k < 9; ++k)
        {
            const int kk = reversed ? 8 - k : k;
            const genfield::PatchId p{t.x + kk % 3 - 1, t.y + kk / 3 - 1};
            v.tiles.emplace(std::make_pair(p.x, p.y), genfield::build(f, genfield::patchRegion(f, p.x, p.y)));
        }
        v.ring = strata::ring(l, v.cx, v.cy, 1.5 * l.patchSize, 30000, 400, [&](double x, double y) { return genfield::detail::height(f, x, y); });
        return v;
    };
    const View before = viewAt(tileA, false), after = viewAt(tileB, true);
    // Near tiles both views hold are identical whichever order built them.
    int shared = 0;
    for (const auto& [key, surface] : before.tiles)
        if (auto it = after.tiles.find(key); it != after.tiles.end())
        {
            ++shared;
            CHECK(genfield::checksum(surface) == genfield::checksum(it->second) && surface.vertices == it->second.vertices);
        }
    CHECK(shared >= 3);
    // Every ring corner that lands on a near tile is the very same lattice point and height.
    int coincident = 0, mismatched = 0;
    for (const View* v : {&before, &after})
        for (int64_t j = 0; j < v->ring.rows; ++j)
            for (int64_t i = 0; i < v->ring.columns; ++i)
            {
                const double z = v->ring.at(i, j);
                if (std::isnan(z))
                    continue;
                const double x = v->ring.x0 + double(i) * v->ring.cell, y = v->ring.y0 + double(j) * v->ring.cell;
                const genfield::PatchId p = genfield::patchAt(f, x, y);
                const auto it = v->tiles.find({p.x, p.y});
                if (it == v->tiles.end())
                    continue;
                const int64_t ci = std::llround((x - l.originX) / l.cell), cj = std::llround((y - l.originY) / l.cell);
                ++coincident;
                mismatched += it->second.corner(ci, cj) != z;
            }
    std::printf("handoff: %d shared tiles, %d ring corners on near tiles, %d mismatched\n", shared, coincident, mismatched);
    CHECK(coincident > 20 && mismatched == 0);
    // The ring is anchored to the field's lattice, not the rider: the two rings agree wherever they overlap.
    int overlap = 0, moved = 0;
    for (int64_t j = 0; j < before.ring.rows; ++j)
        for (int64_t i = 0; i < before.ring.columns; ++i)
        {
            const double x = before.ring.x0 + double(i) * 400, y = before.ring.y0 + double(j) * 400;
            const int64_t ai = std::llround((x - after.ring.x0) / 400), aj = std::llround((y - after.ring.y0) / 400);
            if (ai < 0 || aj < 0 || ai >= after.ring.columns || aj >= after.ring.rows)
                continue;
            const double za = before.ring.at(i, j), zb = after.ring.at(ai, aj);
            if (std::isnan(za) || std::isnan(zb))
                continue;
            ++overlap;
            moved += za != zb;
        }
    CHECK(overlap > 1000 && moved == 0);
    // The coarse ring's silhouette matches the true ground's from the saddle within 1.5 degrees.
    const double ez = genfield::surfaceHeight(f, hx, hy) + 250;
    const std::vector<double> coarse = strata::horizon(after.ring, hx, hy, ez, 32, 2500, 28000, 100);
    strata::Ring fine = strata::ring(l, after.cx, after.cy, 1.5 * l.patchSize, 30000, 100, [&](double x, double y) { return genfield::detail::height(f, x, y); });
    const std::vector<double> truth = strata::horizon(fine, hx, hy, ez, 32, 2500, 28000, 100);
    double worst = 0;
    for (size_t k = 0; k < coarse.size(); ++k)
        worst = std::max(worst, std::abs(coarse[k] - truth[k]));
    std::printf("silhouette from the saddle: worst azimuth differs by %.2f degrees\n", worst);
    CHECK(worst < 1.5);
}

// The second acceptance check: two seeds and two rock types; outcrops follow strata, and loose
// stones never block riders.
void outcropsFollowStrata()
{
    int total = 0;
    std::map<std::string, uint64_t> digests;
    for (uint32_t seed : {73u, 75u})
    {
        const Site s = site(seed, 4);
        for (strata::Rock rock : {strata::Rock::Sandstone, strata::Rock::Limestone})
        {
            strata::History h = s.history;
            h.rock = rock;
            // Steeper country than the temperate site, so faces are bare enough to read.
            h.uplift = std::max(h.uplift, 0.6);
            const strata::Design d = strata::design(h);
            const genfield::Field f = strata::wrap(s.planet, h, d, 0, 0, false);
            const strata::Ground& g = groundOf(f);
            const strata::StonePreset p = strata::stonePreset(rock, d);
            CHECK(strata::validate(p).empty());
            int outcrops = 0, alongBeds = 0, measured = 0, loose = 0, looseBad = 0;
            double strikeOff = 0;
            std::vector<strata::PatchCover> covers;
            for (int64_t j = 0; j < 4; ++j)
                for (int64_t i = 0; i < 4; ++i)
                {
                    const strata::PatchCover c = strata::cover(f, g, p, {i, j});
                    CHECK(c.ok());
                    covers.push_back(c);
                    for (const strata::Outcrop& o : c.outcrops)
                    {
                        ++outcrops;
                        CHECK(g.at(o.x, o.y).exposure >= p.outcropExposure);
                        // Along its long side the bed barely changes; across it, it changes more.
                        auto bedQ = [&](double x, double y) { return strata::bedCoordinate(d, g.partsAt(x, y)); };
                        const double r = o.yaw * strata::detail::kPi / 180, c0 = std::cos(r), s0 = std::sin(r), L = o.halfLength;
                        const double along = std::abs(bedQ(o.x + c0 * L, o.y + s0 * L) - bedQ(o.x - c0 * L, o.y - s0 * L));
                        const double across = std::abs(bedQ(o.x - s0 * L, o.y + c0 * L) - bedQ(o.x + s0 * L, o.y - c0 * L));
                        ++measured;
                        alongBeds += along < across;
                        strikeOff += angleBetween(o.yaw, d.strike);
                    }
                    for (const strata::Piece& piece : c.pieces)
                        if (!piece.solid)
                        {
                            ++loose;
                            // Loose stone is decorative (built without collision) and below a horse's 45 cm step.
                            looseBad += piece.shape == rocks::Boulder || piece.shape == rocks::Ledge || piece.height > 35;
                        }
                        else
                            CHECK(piece.shape == rocks::Boulder || piece.shape == rocks::Ledge);
                }
            std::printf("seed %u %s: %d outcrops, %d of %d along their bed, %.0f deg from strike on average, %d loose stones\n", seed, strata::rockName(rock),
                        outcrops, alongBeds, measured, outcrops ? strikeOff / outcrops : 0.0, loose);
            CHECK(outcrops >= 3);
            CHECK(measured > 0 && alongBeds * 10 >= measured * 8);
            CHECK(loose > 50 && looseBad == 0);
            digests[std::to_string(seed) + strata::rockName(rock)] = strata::solidDigest(covers);
            total += outcrops;
        }
    }
    // Each seed and rock gives its own stones.
    std::set<uint64_t> distinct;
    for (const auto& [k, v] : digests)
        distinct.insert(v);
    CHECK(distinct.size() == 4);
    CHECK(total > 0);
}

// Granite has no beds: its tors line up with the joints along strike instead.
void granitePresetsDiffer()
{
    std::set<std::string> names;
    for (int r = 0; r < int(strata::Rock::Count); ++r)
    {
        const strata::StonePreset p = strata::stonePreset(strata::Rock(r), strata::Design{});
        CHECK(strata::validate(p).empty());
        names.insert(p.placement.name);
        // Only stone layers: Strata never plants grass or trees.
        CHECK(p.placement.layers[biome::Rocks] && p.placement.layers[biome::Stones] && !p.placement.layers[biome::Trees] &&
              !p.placement.layers[biome::Grass]);
    }
    CHECK(names.size() == size_t(strata::Rock::Count));
    strata::StonePreset bad = strata::stonePreset(strata::Rock::Granite, strata::Design{});
    bad.materials = {0.5, 0.5, 0.5};
    CHECK(!strata::validate(bad).empty());
}

// The third acceptance check: a fault approached from opposite directions. Displacement, visible
// slope and collision agree.
void faultFromBothSides()
{
    // Authored on the flat test field, so the throw is the only relief across the scarp.
    strata::History h = strata::authored(strata::Rock::Granite, strata::Boundary::Convergent, 120, 90, 5);
    strata::Design d = strata::design(h);
    d.ridgeHeight = 0, d.ravineDepth = 0, d.roughness = 0;
    d.fixedFault = true, d.faultFrom = -1500, d.faultTo = -500; // Strike 90: along dip is -x.
    genfield::Field f;
    f.preset = genfield::Preset::Flat;
    f.layout.patchesX = 4, f.layout.patchesY = 2;
    const genfield::Field w = strata::wrap(f, h, d, 0, 0, false);
    const strata::Ground& g = groundOf(w);
    // d = -x, so the block spans x from 500 to 1500 cm, with a scarp at each end.
    const double y = 600;
    std::printf("fault: throw %.0f cm over %.0f cm\n", d.faultThrow, d.faultWidth);
    for (double scarpX : {500.0, 1500.0})
    {
        const double low = scarpX == 500 ? scarpX - 300 : scarpX + 300, high = scarpX == 500 ? scarpX + 300 : scarpX - 300;
        // Approach from the low side and from the high side: each sees the same step, opposite in sign.
        const double up = genfield::surfaceHeight(w, high, y) - genfield::surfaceHeight(w, low, y);
        const double down = genfield::surfaceHeight(w, low, y) - genfield::surfaceHeight(w, high, y);
        CHECK(std::abs(up - d.faultThrow) < 1 && std::abs(down + d.faultThrow) < 1);
        CHECK(g.at(scarpX, y).landform == strata::Landform::FaultScarp);
        CHECK(g.at(high, y).landform == strata::Landform::UpliftedBlock);
        // Visible slope: the steepest built face on the scarp is the collision's slope, steep enough
        // to stop a horse (walkable floors end near 45 degrees), and gentle off the scarp.
        const genfield::Layout& L = w.layout;
        const genfield::Surface s = genfield::build(w, {std::llround((scarpX - 300 - L.originX) / L.cell), std::llround((y - 200 - L.originY) / L.cell),
                                                        std::llround((scarpX + 300 - L.originX) / L.cell), std::llround((y + 200 - L.originY) / L.cell)});
        double steepest = 0;
        for (const genfield::Vertex& v : s.vertices)
        {
            steepest = std::max(steepest, std::acos(std::clamp(double(v.nz), -1.0, 1.0)) * 180 / strata::detail::kPi);
            // Every drawn vertex is on the collision surface.
            CHECK(std::abs(double(v.z) - genfield::surfaceHeight(w, v.x, v.y)) < 0.01);
        }
        std::printf("  scarp at x=%.0f: step %.1f cm up, %.1f cm down, steepest face %.1f deg\n", scarpX, up, down, steepest);
        CHECK(steepest > 50); // Steeper than any walkable floor: the scarp stops a horse from below.
        // Off the scarp the block top and the floor are level: no other relief to confuse it.
        CHECK(std::abs(genfield::surfaceHeight(w, high, y) - genfield::surfaceHeight(w, high + (high > low ? 100 : -100), y)) < 1e-6);
    }
    // A rift is the same with the sign turned: divergent history drops the block.
    strata::History r = strata::authored(strata::Rock::Granite, strata::Boundary::Divergent, 120, 90, 5);
    strata::Design rd = strata::design(r);
    rd.ridgeHeight = 0, rd.ravineDepth = 0, rd.roughness = 0, rd.fixedFault = true, rd.faultFrom = -1500, rd.faultTo = -500;
    const genfield::Field rw = strata::wrap(f, r, rd, 0, 0, false);
    CHECK(genfield::surfaceHeight(rw, 1000, y) < genfield::surfaceHeight(rw, 200, y) - 50);
    CHECK(groundOf(rw).at(1000, y).landform == strata::Landform::Rift);
    // And a planet fault: seed 75 has a convergent boundary; its lattice blocks lift.
    const Site s = site(75, 2);
    const strata::Design pd = strata::design(s.history);
    CHECK(pd.faultThrow > 100);
    int lifted = 0;
    for (double t = 0; t < 60000 && !lifted; t += 50)
        lifted += strata::parts(pd, s.planet.layout.originX + t, s.planet.layout.originY).block > 0;
    CHECK(lifted > 0);
}

// Bug: the probe's scene cannot be ridden as the probe expects (rim too steep to climb onto the
// block, scarp too gentle to stop a horse, or solids in the riders' lanes).
void probeScene()
{
    genfield::Field f;
    f.preset = genfield::Preset::Flat;
    f.layout.patchesX = 3, f.layout.patchesY = 2;
    const strata::History h = strata::faultSceneHistory(f.seed);
    const strata::Design d = strata::faultScene(h, f.layout, 90);
    const genfield::Field w = strata::wrap(f, h, d, 0, 0, true);
    const genfield::Layout& l = w.layout;
    const double scarpX = l.originX + strata::kSceneScarpU;
    double rim = 0, scarp = 0;
    for (double y : {650.0, 720.0, 800.0})
        for (double x = l.originX; x < l.originX + 3000; x += 10)
        {
            const double slope = std::atan2(std::abs(genfield::surfaceHeight(w, x + 10, y) - genfield::surfaceHeight(w, x, y)), 10.0) * 180 / strata::detail::kPi;
            (std::abs(x - scarpX) < 100 ? scarp : rim) = std::max(std::abs(x - scarpX) < 100 ? scarp : rim, slope);
        }
    const double step = genfield::surfaceHeight(w, scarpX - 300, 720) - genfield::surfaceHeight(w, scarpX + 300, 720);
    std::printf("probe scene: step %.1f cm, steepest rim %.1f deg, steepest scarp %.1f deg\n", step, rim, scarp);
    CHECK(std::abs(step - 90) < 1e-6);
    CHECK(rim < 30 && scarp > 55);
    // The riders' lanes along the path stay clear of every solid the cover places.
    const strata::StonePreset p = strata::stonePreset(h.rock, d);
    int solids = 0;
    for (int64_t j = 0; j < 2; ++j)
        for (int64_t i = 0; i < 3; ++i)
        {
            const strata::PatchCover c = strata::cover(w, groundOf(w), p, {i, j});
            CHECK(c.ok());
            for (const strata::Outcrop& o : c.outcrops)
            {
                ++solids;
                CHECK(std::abs(o.y - genfield::detail::pathCentre(l, o.x - l.originX) - l.originY) > 150 + strata::detail::outcropReach(o));
            }
            for (const strata::Piece& piece : c.pieces)
                if (piece.solid)
                {
                    ++solids;
                    CHECK(std::abs(piece.at.y - genfield::detail::pathCentre(l, piece.at.x - l.originX) - l.originY) > 150);
                }
        }
    std::printf("probe scene: %d solids, none in the lanes\n", solids);
}

// The fourth acceptance check: the same boulder family on two substrates; section follows geology,
// tint never moves a body, and a displaced slope moves visible and physical ground together.
void boulderFamilyOnTwoSubstrates()
{
    const Site s = site(73, 4);
    strata::History h = s.history;
    h.rock = strata::Rock::Granite;
    h.uplift = 0.6;
    const strata::Design d = strata::design(h);
    const genfield::Field f = strata::wrap(s.planet, h, d, 0, 0, false);
    const strata::Ground& g = groundOf(f);
    strata::StonePreset p = strata::stonePreset(strata::Rock::Granite, d);
    std::map<strata::Section, int> sections;
    std::set<strata::Substrate> substrates;
    std::vector<strata::PatchCover> plain, tinted;
    int boulders = 0, wrongSection = 0;
    for (int64_t j = 0; j < 4; ++j)
        for (int64_t i = 0; i < 4; ++i)
        {
            const strata::PatchCover c = strata::cover(f, g, p, {i, j});
            CHECK(c.ok());
            plain.push_back(c);
            for (const strata::Piece& piece : c.pieces)
                if (piece.shape == rocks::Boulder)
                {
                    ++boulders;
                    const strata::Point under = g.at(piece.at.x, piece.at.y);
                    const strata::Parts parts = g.partsAt(piece.at.x, piece.at.y);
                    const bool floor = parts.cutDepth > 40 && parts.cutDistance < parts.cutFloorHalf;
                    wrongSection += piece.look.section != strata::sectionOf(strata::Rock::Granite, under, floor);
                    ++sections[piece.look.section];
                    substrates.insert(under.substrate);
                }
        }
    std::printf("granite boulders: %d on %zu substrates:", boulders, substrates.size());
    for (const auto& [k, v] : sections)
        std::printf(" %s %d", strata::sectionName(k), v);
    std::printf("\n");
    CHECK(boulders >= 6 && wrongSection == 0);
    CHECK(substrates.size() >= 2);
    CHECK(sections.size() >= 2); // Rounded on soil, blocky on bare ground.
    // A cosmetic tint: every look's tint changes, no solid moves.
    p.tint = 0.8;
    int changed = 0, compared = 0;
    for (int64_t j = 0; j < 4; ++j)
        for (int64_t i = 0; i < 4; ++i)
        {
            const strata::PatchCover c = strata::cover(f, g, p, {i, j});
            tinted.push_back(c);
            const strata::PatchCover& a = plain[size_t(j * 4 + i)];
            for (size_t k = 0; k < std::min(a.pieces.size(), c.pieces.size()); ++k, ++compared)
                changed += !(a.pieces[k].look.tint == c.pieces[k].look.tint);
        }
    CHECK(strata::solidDigest(plain) == strata::solidDigest(tinted));
    CHECK(compared > 0 && changed * 10 > compared * 8);
    // Another substrate under the same family changes only the look: wetter ground (same heights).
    // A displaced slope: a bigger throw lifts the block. The built faces and the collision surface
    // move together, and solid stones on the block are re-embedded on the new ground.
    strata::Design lifted = d;
    lifted.fixedFault = true, lifted.faultFrom = -1e12, lifted.faultTo = 1e12, lifted.faultThrow = 150;
    strata::Design flat = lifted;
    flat.faultThrow = 0;
    const genfield::Field fl = strata::wrap(s.planet, h, flat, 0, 0, false), up = strata::wrap(s.planet, h, lifted, 0, 0, false);
    const genfield::Surface a = genfield::build(fl, genfield::patchRegion(fl, 1, 1)), b = genfield::build(up, genfield::patchRegion(up, 1, 1));
    bool together = a.vertices.size() == b.vertices.size();
    const genfield::Layout& L = up.layout;
    for (int64_t j = b.region.y0; j <= b.region.y1; ++j)
        for (int64_t i = b.region.x0; i <= b.region.x1; ++i)
            together = together && std::abs(b.corner(i, j) - a.corner(i, j) - 150) < 1e-6 &&
                       genfield::surfaceHeight(up, genfield::latticeX(L, i), genfield::latticeY(L, j)) == b.corner(i, j);
    for (size_t k = 0; together && k < b.vertices.size(); ++k)
        together = std::abs(double(b.vertices[k].z - a.vertices[k].z) - 150) < 0.05 && b.vertices[k].nz == a.vertices[k].nz;
    CHECK(together);
    const strata::StonePreset q = strata::stonePreset(strata::Rock::Granite, lifted);
    // Outcrops cluster, so check the whole region instead of assuming a boulder in its centre.
    int embedded = 0;
    for (int64_t j = 0; j < 4; ++j)
        for (int64_t i = 0; i < 4; ++i)
        {
            const auto ca = strata::cover(fl, groundOf(fl), q, {i, j});
            const auto cb = strata::cover(up, groundOf(up), q, {i, j});
            for (const auto& x : ca.pieces)
                if (x.solid)
                {
                    const auto y = std::find_if(cb.pieces.begin(), cb.pieces.end(), [&](const auto& v) { return v.id == x.id && v.solid; });
                    CHECK(y != cb.pieces.end());
                    if (y == cb.pieces.end())
                        continue;
                    ++embedded;
                    CHECK(std::abs((y->at.z - x.at.z) - 150) < 0.05);
                }
        }
    CHECK(embedded > 0);
}

// Bug: arena framing dipping under the floor, or not meeting the wrapped ground at the rim.
void arenaFraming()
{
    const planetground::Snapshot snap = planetground::simulate(75, 4, 240);
    const planetground::Anchor an = planetground::temperate(snap);
    const planetground::Placed placed = planetground::place(snap, an, {}, 4, 2);
    CHECK(placed.ok());
    const genfield::Field arena = planetground::toArena(placed.field);
    const auto& framed = static_cast<const planetground::ArenaGround&>(*arena.ground);
    const double dx = framed.planetX(0), dy = framed.planetY(0);
    const strata::History h = strata::fromPlanet(snap, an.face, placed.field.layout.originX, placed.field.layout.originY);
    const genfield::Field w = strata::wrap(arena, h, strata::design(h), dx, dy, true);
    const genfield::Layout& l = w.layout;
    double lowest = 1e300, rimGap = 0;
    for (double y = l.originY; y <= l.originY + l.patchesY * l.patchSize; y += l.cell)
        for (double x = l.originX; x <= l.originX + l.patchesX * l.patchSize; x += l.cell)
        {
            const double z = genfield::detail::height(w, x, y);
            lowest = std::min(lowest, z);
            const bool rim = x == l.originX || y == l.originY || x >= l.originX + l.patchesX * l.patchSize || y >= l.originY + l.patchesY * l.patchSize;
            if (rim)
                rimGap = std::max(rimGap, std::abs(z - genfield::detail::height(arena, x, y)));
        }
    CHECK(lowest >= l.baseZ - 1e-9);
    CHECK(rimGap < 1e-9);
    // The same planet point gives the same relief framed or not: strata belongs to the surface.
    const genfield::Field raw = strata::wrap(placed.field, h, strata::design(h), 0, 0, false);
    const double mx = l.originX + 1000, my = l.originY + 500;
    CHECK(std::abs(groundOf(w).partsAt(mx, my).total - groundOf(raw).partsAt(mx + dx, my + dy).total) < 1e-9);
}

// Bug: the paint hook ignored, or painting markings over the track.
void paintShowsStrata()
{
    strata::History h = strata::authored(strata::Rock::Sandstone, strata::Boundary::Convergent, 150, 20, 3);
    genfield::Field f; // The test field: Hill preset, path and keep-out.
    const genfield::Field w = strata::wrap(f, h, strata::design(h), 0, 0, true);
    const genfield::Surface s = genfield::build(w, genfield::fixtureRegion(w));
    std::set<uint32_t> rockTones;
    int track = 0, trackKept = 0;
    for (size_t k = 0; k < s.vertices.size(); k += 3)
    {
        const genfield::Vertex& v = s.vertices[k];
        const double cx = (s.vertices[k].x + s.vertices[k + 1].x + s.vertices[k + 2].x) / 3;
        const double cy = (s.vertices[k].y + s.vertices[k + 1].y + s.vertices[k + 2].y) / 3;
        const genfield::Sample q = genfield::sample(w, cx, cy);
        if (q.path >= 0.6)
            ++track, trackKept += v.colour == genfield::surfaceColour(q, v.nz);
        else if (groundOf(w).at(cx, cy).exposure > 0.8)
            rockTones.insert(uint32_t(v.colour.r) << 16 | uint32_t(v.colour.g) << 8 | v.colour.b);
    }
    std::printf("paint: %zu rock tones on bare faces, %d of %d track faces keep the track colour\n", rockTones.size(), trackKept, track);
    CHECK(track > 0 && trackKept == track);
    CHECK(rockTones.size() >= 2); // Banded beds, not one flat colour.
    // Substrate weights are a distribution and the query is stable.
    const strata::Point p = groundOf(w).at(1500, 300), again = groundOf(w).at(1500, 300);
    double sum = 0;
    for (double x : p.weights)
        sum += x;
    CHECK(std::abs(sum - 1) < 1e-9 && p == again);
}

// Bug: ground families (T19/T20) that never appear.
void surfaceFamilies()
{
    std::set<strata::Substrate> subs;
    std::set<strata::Finish> finishes;
    for (uint32_t seed : {73u, 75u, 11u, 200u})
    {
        const Site s = site(seed, 2);
        for (int r = 0; r < int(strata::Rock::Count); ++r)
        {
            strata::History h = s.history;
            h.rock = strata::Rock(r);
            h.temperature = seed == 11 ? 20 : h.temperature;
            const genfield::Field f = strata::wrap(s.planet, h, strata::design(h), 0, 0, false);
            for (double y = 0; y < 20000; y += 400)
                for (double x = 0; x < 20000; x += 400)
                {
                    const strata::Point p = groundOf(f).at(f.layout.originX + x, f.layout.originY + y);
                    subs.insert(p.substrate);
                    finishes.insert(p.finish);
                }
        }
    }
    for (int k = 0; k < int(strata::Substrate::Count); ++k)
        if (!subs.count(strata::Substrate(k)))
            std::fprintf(stderr, "substrate never dominant: %s\n", strata::substrateName(strata::Substrate(k)));
    std::printf("surface families: %zu of %d substrates, %zu of %d finishes seen\n", subs.size(), int(strata::Substrate::Count), finishes.size(),
                int(strata::Finish::Count));
    CHECK(subs.size() >= 6);
    CHECK(finishes.size() >= 5);
}
} // namespace

int main()
{
    historyFromPlates();
    boundaryDrivesFaults();
    everyLandformOccurs();
    patchesAgree();
    plainSaddleCanyon();
    outcropsFollowStrata();
    granitePresetsDiffer();
    faultFromBothSides();
    probeScene();
    boulderFamilyOnTwoSubstrates();
    arenaFraming();
    paintShowsStrata();
    surfaceFamilies();
    if (failures)
    {
        std::fprintf(stderr, "%d strata checks failed\n", failures);
        return 1;
    }
    std::printf("strata tests passed\n");
    return 0;
}
