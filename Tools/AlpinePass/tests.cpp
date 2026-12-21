// Offline tests for the alpine pass (#41). Built and run by Tools/AlpinePass/build.sh, no engine.
// Each test names the bug it catches.
#include "Features/AlpinePass/AlpineCover.h"

#include <cstdio>
#include <map>
#include <set>

namespace
{
int Failures = 0, Passes = 0;
void Expect(bool ok, const char* what, const std::string& detail = {})
{
    if (ok)
        ++Passes;
    else
    {
        ++Failures;
        std::printf("FAIL %s %s\n", what, detail.c_str());
    }
}
std::string Num(double v)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.6g", v);
    return b;
}

struct World
{
    planetground::Snapshot snap;
    alpine::Site site;
    alpine::Transect transect;
};

const World& Planet()
{
    static const World w = [] {
        World o;
        o.snap = planetground::simulate(73, 4, 240);
        o.site = alpine::passSite(*o.snap.world);
        o.transect = alpine::planetTransect(*o.snap.world, o.site.low, o.site.high, 320);
        return o;
    }();
    return w;
}

alpine::Ledger Spells(std::initializer_list<alpine::Event> e) { return alpine::Ledger{std::vector<alpine::Event>(e)}; }

double WaterScale(const alpine::Ice& i) { return std::max(1.0, i.water.initial + i.water.input); }

// Contrast ratio of two colours (WCAG): 1 is identical, 21 black on white.
double Contrast(double la, double lb) { return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05); }

// --------------------------------------------------------------------------------------------

// Bug: the seam reads a different place, ticks the shared snapshot, or is not repeatable.
void TestClimateSeam()
{
    const World& w = Planet();
    Expect(w.site.ok(), "seed 73 has a forest cell beside ice", w.site.error);
    Expect(w.transect.ok() && w.transect.steps() == 320, "the transect records 320 steps");
    const uint64_t before = planetground::digest(w.snap);
    const alpine::Transect again = alpine::planetTransect(*w.snap.world, w.site.low, w.site.high, 320);
    Expect(again.digest() == w.transect.digest(), "a transect is repeatable");
    Expect(planetground::digest(w.snap) == before && w.snap.world->step == 240, "the snapshot is never ticked");
    const alpine::Summary lo = alpine::summarize(w.transect.low, 0, 1 << 30), hi = alpine::summarize(w.transect.high, 0, 1 << 30);
    Expect(lo.steps == 320 && hi.steps == 320, "summaries cover every record");
    Expect(lo.meanTemperature > hi.meanTemperature + 3, "the forest end is warmer than the iced end", Num(lo.meanTemperature) + " vs " + Num(hi.meanTemperature));
    Expect(hi.maxSnowCover > 0.3, "the iced end holds ice in the planet's own store", Num(hi.maxSnowCover));
    const alpine::Summary part = alpine::summarize(w.transect.low, 300, 340);
    Expect(part.steps == 41, "summaries respect the step window", std::to_string(part.steps));
    Expect(!alpine::planetTransect(*w.snap.world, -1, 2, 40).ok() && !alpine::planetTransect(*w.snap.world, 1, 2, 3).ok(), "bad transects are refused");
    // The synthetic transect has the same shape: a LocalSky adapter would plug in the same way.
    const alpine::Transect syn = alpine::syntheticTransect();
    Expect(alpine::Pass(syn, {}).ok(), "a planet-free transect builds a pass");
}

// Bug: melt, flow, the lake or a spell creates or destroys water.
void TestWaterBalance()
{
    const World& w = Planet();
    for (const alpine::Ledger& l : {alpine::Ledger{}, Spells({{alpine::Spell::Thaw, 40, 6}}), Spells({{alpine::Spell::Advance, 80, 4}}),
                                    Spells({{alpine::Spell::Advance, 160, 10}, {alpine::Spell::Thaw, 160, 10}, {alpine::Spell::Thaw, 7, 0.5}})})
    {
        const alpine::Ice ice = alpine::simulateIce(w.transect, l);
        Expect(ice.ok(), "ice simulates", ice.error);
        Expect(std::abs(ice.water.residual()) < 1e-9 * WaterScale(ice), "water is conserved through advance and thaw",
               Num(ice.water.residual()) + " of " + Num(WaterScale(ice)));
        double stores = 0;
        for (const alpine::Band& b : ice.bands)
        {
            stores += b.snow + b.ice + b.water;
            Expect(b.snow >= 0 && b.ice >= 0 && b.water >= 0, "no band goes negative");
        }
        Expect(stores == ice.water.stores, "the reported stores are the bands' own");
    }
    const alpine::Ice now = alpine::simulateIce(w.transect, {});
    const alpine::Ice thaw = alpine::simulateIce(w.transect, Spells({{alpine::Spell::Thaw, 40, 6}}));
    const alpine::Ice cold = alpine::simulateIce(w.transect, Spells({{alpine::Spell::Advance, 80, 4}}));
    Expect(now.terminus < 1, "there is a glacier now", Num(now.terminus));
    Expect(thaw.snowline > now.snowline, "a thaw raises the snowline", Num(now.snowline) + " -> " + Num(thaw.snowline));
    Expect(thaw.water.outflow > now.water.outflow, "a thaw sends meltwater out of the pass");
    Expect(cold.terminus <= now.terminus && cold.snowline < now.snowline, "an advance lowers the ice and the snow",
           Num(cold.terminus) + " " + Num(cold.snowline));
    Expect(thaw.longReach == now.longReach && cold.longReach == now.longReach, "spells never move the long ice history");
}

// Bug: the server accepts a spell that breaks the ledger, or a peer replays it differently.
void TestLedger()
{
    alpine::Ledger l;
    Expect(alpine::refuse(l, {alpine::Spell::Thaw, 40, 6}).empty(), "a sensible thaw is accepted");
    Expect(!alpine::refuse(l, {alpine::Spell::Thaw, 0, 6}).empty(), "a spell of no steps is refused");
    Expect(!alpine::refuse(l, {alpine::Spell::Thaw, 161, 6}).empty(), "an over-long spell is refused");
    Expect(!alpine::refuse(l, {alpine::Spell::Advance, 10, 0.1}).empty(), "a tiny change is refused");
    Expect(!alpine::refuse(l, {alpine::Spell::Advance, 10, std::nan("")}).empty(), "a NaN change is refused");
    Expect(!alpine::refuse(l, {alpine::Spell::Count, 10, 2}).empty(), "an unknown spell is refused");
    for (int i = 0; i < alpine::kMaxEvents; ++i)
        l.events.push_back({alpine::Spell::Thaw, 1, 1});
    Expect(!alpine::refuse(l, {alpine::Spell::Thaw, 1, 1}).empty(), "a full ledger is refused");
    const alpine::Ledger a = Spells({{alpine::Spell::Thaw, 40, 6}}), b = Spells({{alpine::Spell::Thaw, 40, 6.0000001}});
    Expect(a.digest() != b.digest(), "the ledger digest sees the delta");
    Expect(!alpine::simulateIce(Planet().transect, Spells({{alpine::Spell::Thaw, 999, 6}})).ok(), "a peer refuses a bad replicated ledger");
}

// Bug: the track has a step or slope a horse cannot ride, the collision differs from what is
// drawn, a turn is not flat, or a solid stands on the track.
void TestSwitchback()
{
    const World& w = Planet();
    auto pass = std::make_shared<const alpine::Pass>(w.transect, alpine::Ledger{});
    Expect(pass->ok(), "the pass builds", pass->error());
    const alpine::Layout& l = pass->layout();
    std::vector<alpine::Tile> tiles;
    for (int t = 0; t < int(l.cells.size()); ++t)
        tiles.push_back(alpine::buildTile(*pass, t));
    auto tileAt = [&](double x) -> const alpine::Tile& { return tiles[size_t(std::clamp(int((x - l.originX) / l.tile), 0, int(tiles.size()) - 1))]; };
    const auto& r = pass->route();
    Expect(r.size() >= 10, "the route has its switchbacks");
    double worstGrade = 0, worstStep = 0, worstGap = 0, minNz = 1;
    int switchbacks = 0;
    for (size_t i = 0; i + 1 < r.size(); ++i)
    {
        const double len = std::hypot(r[i + 1].x - r[i].x, r[i + 1].y - r[i].y);
        worstGrade = std::max(worstGrade, std::abs(r[i + 1].z - r[i].z) / len);
        if (i + 2 < r.size())
        {
            const double ax = r[i + 1].x - r[i].x, ay = r[i + 1].y - r[i].y, bx = r[i + 2].x - r[i + 1].x, by = r[i + 2].y - r[i + 1].y;
            switchbacks += (ax * bx + ay * by) / (std::hypot(ax, ay) * std::hypot(bx, by)) < -0.2;
        }
        // March the centre line and both shoulders on the collision mesh in 10 cm steps.
        const double nx = -(r[i + 1].y - r[i].y) / len, ny = (r[i + 1].x - r[i].x) / len;
        for (double side : {-100.0, 0.0, 100.0})
        {
            double prev = std::nan("");
            for (double d = 0; d <= len; d += 10)
            {
                const double x = r[i].x + (r[i + 1].x - r[i].x) * d / len + nx * side, y = r[i].y + (r[i + 1].y - r[i].y) * d / len + ny * side;
                if (!pass->inside(x - 30, y - 30) || !pass->inside(x + 30, y + 30))
                    continue;
                const double z = alpine::meshZ(tileAt(x), x, y);
                if (!std::isnan(prev))
                    worstStep = std::max(worstStep, std::abs(z - prev));
                prev = z;
                worstGap = std::max(worstGap, std::abs(z - pass->surfaceZ(x, y)));
                // Slope across a 50 cm box on the mesh.
                const double zx = alpine::meshZ(tileAt(x + 25), x + 25, y) - alpine::meshZ(tileAt(x - 25), x - 25, y);
                const double zy = alpine::meshZ(tileAt(x), x, y + 25) - alpine::meshZ(tileAt(x), x, y - 25);
                minNz = std::min(minNz, 1 / std::sqrt(1 + (zx / 50) * (zx / 50) + (zy / 50) * (zy / 50)));
            }
        }
    }
    Expect(switchbacks >= 5, "the climb has hairpin turns", std::to_string(switchbacks));
    Expect(worstGrade <= 0.2, "no leg is steeper than 1 in 5", Num(worstGrade));
    Expect(worstStep < 8, "no invisible ledge: no 10 cm move on the track rises more than 8 cm", Num(worstStep));
    Expect(minNz > 0.85, "the track stays walkable on the collision mesh", Num(minNz));
    Expect(worstGap < 12, "the collision mesh follows the surface the pass describes", Num(worstGap));
    Expect(std::abs(r.front().z - l.baseZ) < 1e-9 && std::abs(pass->surfaceZ(r.front().x, r.front().y - 5) - l.baseZ) < 6, "the track meets the arena floor");
    // Turns are flat platforms.
    for (size_t i = 1; i + 1 < r.size(); ++i)
    {
        double lo = 1e9, hi = -1e9;
        for (double a = 0; a < 6.28; a += 0.5)
            for (double rad : {0.0, 90.0, 180.0})
            {
                const double z = pass->surfaceZ(r[i].x + rad * std::cos(a), r[i].y + rad * std::sin(a));
                lo = std::min(lo, z), hi = std::max(hi, z);
            }
        Expect(hi - lo < 15, "a turn is a flat platform", std::to_string(i) + ": " + Num(hi - lo));
    }
    // Readability against snow: Naqeeb's dark bay coat and the track both stand out from snow.
    const double coat = 0.2126 * 0.34 + 0.7152 * 0.13 + 0.0722 * 0.05;
    const double snow = alpine::luminance(alpine::colourOf(alpine::Kind::Snow)), track = alpine::luminance(alpine::colourOf(alpine::Kind::SnowTrack));
    Expect(Contrast(coat, snow) > 4, "Naqeeb's coat stands out from snow", Num(Contrast(coat, snow)));
    Expect(Contrast(coat, track) > 1.8, "Naqeeb's feet stand out from trodden snow", Num(Contrast(coat, track)));
    Expect(Contrast(snow, track) > 1.8, "the track and its turns stand out from snow", Num(Contrast(snow, track)));
    // The ride starts in snow-free forest.
    const alpine::Spot start = pass->at(pass->xOf(0.14), pass->yOf(0.55));
    Expect(start.snow == 0 && start.kind == alpine::Kind::ForestFloor, "the ride starts in snow-free forest", alpine::kindName(start.kind));
}

// Bug: a seam between tiles of different detail cracks, the two sides disagree, or a rebuild in
// another order differs.
void TestSeams(const alpine::Pass& pass, const char* label)
{
    const alpine::Layout& l = pass.layout();
    int seams = 0;
    for (int t = 0; t + 1 < int(l.cells.size()); ++t)
    {
        if (l.cells[size_t(t)] == l.cells[size_t(t + 1)])
            continue;
        ++seams;
        const alpine::Tile a = alpine::buildTile(pass, t), b = alpine::buildTile(pass, t + 1);
        const double x = a.x1;
        double gap = 0;
        for (double y = l.originY; y <= l.originY + l.width; y += 10)
            gap = std::max(gap, std::abs(alpine::meshZ(a, x, y) - alpine::meshZ(b, x, y)));
        Expect(gap < 1e-6, (std::string("no crack at a detail seam: ") + label).c_str(), Num(gap));
    }
    Expect(seams >= 3, "the layout has detail seams", std::to_string(seams));
    // Tiles built in reverse order, as a client streaming back down would, match a forward build
    // vertex for vertex: no tile depends on what was built before it.
    const int n = int(l.cells.size());
    std::vector<alpine::Tile> forward, backward(static_cast<size_t>(n));
    for (int t = 0; t < n; ++t)
        forward.push_back(alpine::buildTile(pass, t));
    for (int t = n - 1; t >= 0; --t)
        backward[size_t(t)] = alpine::buildTile(pass, t);
    bool same = true;
    for (int t = 0; t < n && same; ++t)
    {
        const alpine::Mesh& a = forward[size_t(t)].ground;
        const alpine::Mesh& b = backward[size_t(t)].ground;
        same = a.kinds == b.kinds && a.positions.size() == b.positions.size();
        for (size_t k = 0; same && k < a.positions.size(); ++k)
            same = a.positions[k].x == b.positions[k].x && a.positions[k].y == b.positions[k].y && a.positions[k].z == b.positions[k].z;
    }
    Expect(same, "tiles built in either order are identical");
}

// Bug: a thaw does not expose cracks, a crack does not block, a late joiner differs, or the
// ground itself moves with the weather.
void TestAdvanceThawCrack()
{
    const World& w = Planet();
    const alpine::Pass now(w.transect, {});
    const alpine::Ledger thawL = Spells({{alpine::Spell::Thaw, 40, 6}});
    const alpine::Ledger backL = Spells({{alpine::Spell::Thaw, 40, 6}, {alpine::Spell::Advance, 80, 4}});
    const alpine::Pass thaw(w.transect, thawL), back(w.transect, backL);
    auto exposed = [](const alpine::Pass& p) {
        int n = 0;
        for (const alpine::Crevasse& c : p.crevasses())
            n += c.exposed;
        return n;
    };
    Expect(exposed(thaw) > exposed(now), "a thaw exposes crevasses", std::to_string(exposed(now)) + " -> " + std::to_string(exposed(thaw)));
    Expect(exposed(back) < exposed(thaw), "a new advance bridges them with snow again", std::to_string(exposed(back)));
    for (const alpine::Crevasse& c : thaw.crevasses())
        if (c.exposed)
        {
            Expect(thaw.at(c.x, c.y).traverse == alpine::Traverse::Blocked, "an exposed crevasse blocks");
            int lips = 0;
            for (const alpine::Solid& s : thaw.solids())
                lips += s.kind == alpine::SolidKind::CrevasseLip && (s.id == genfield::mix(c.id ^ 1) || s.id == genfield::mix(c.id ^ 3)) &&
                        std::hypot(s.x - c.x, s.y - c.y) < c.width;
            Expect(lips == 2, "an exposed crevasse has a visible lip on each side", std::to_string(lips));
            // Every way out of the slot runs into a lip or an end cap: no open end to ride in by.
            bool closed = true;
            for (int k = 0; k < 32 && closed; ++k)
            {
                const double a = 2 * 3.14159265358979 * k / 32;
                bool hit = false;
                for (double d = 0; d < c.length / 2 + 80 && !hit; d += 5)
                {
                    const double px = c.x + d * std::cos(a), py = c.y + d * std::sin(a);
                    for (const alpine::Solid& s : thaw.solids())
                    {
                        const double r = s.yaw * 3.14159265358979 / 180, lx = (px - s.x) * std::cos(r) + (py - s.y) * std::sin(r),
                                     ly = -(px - s.x) * std::sin(r) + (py - s.y) * std::cos(r);
                        hit = hit || (s.kind == alpine::SolidKind::CrevasseLip && std::abs(lx) <= s.hx && std::abs(ly) <= s.hy);
                    }
                }
                closed = hit;
            }
            Expect(closed, "an exposed crevasse is walled on every side");
        }
        else if (c.present)
            Expect(thaw.at(c.x, c.y).traverse == alpine::Traverse::Weak, "a snow bridge is weak, not firm");
    // The ground never moves with the weather; only snow, ice and water do.
    const alpine::Layout& l = now.layout();
    bool sameGround = true;
    for (double y = l.originY + 37; y < l.originY + l.width && sameGround; y += 211)
        for (double x = l.originX + 41; x < l.originX + l.length; x += 197)
            sameGround = sameGround && now.groundZ(x, y) == back.groundZ(x, y);
    Expect(sameGround, "the ground is the same before and after spells");
    // A late joiner that rebuilds from the transect and ledger agrees on everything.
    const alpine::Pass rejoin(alpine::planetTransect(*w.snap.world, w.site.low, w.site.high, 320), thawL);
    Expect(rejoin.digest() == thaw.digest(), "a late joiner rebuilds the same pass");
    Expect(now.digest() != thaw.digest() && thaw.digest() != back.digest(), "the digest sees each spell");
    // Return across seams before and after: water balances and seams close in every state.
    for (const alpine::Pass* p : {&now, &thaw, &back})
        Expect(std::abs(p->ice().water.residual()) < 1e-9 * WaterScale(p->ice()), "water balances in every state");
    TestSeams(now, "before");
    TestSeams(thaw, "after a thaw");
    TestSeams(back, "after the return of the ice");
    // Safe ice is visibly unlike moving water; weak ice sits between.
    const double firm = alpine::luminance(alpine::colourOf(alpine::Kind::FirmIce)), flowing = alpine::luminance(alpine::colourOf(alpine::Kind::Meltwater));
    const double pond = alpine::luminance(alpine::colourOf(alpine::Kind::FrozenPond)), lake = alpine::luminance(alpine::colourOf(alpine::Kind::Lake));
    const double weak = alpine::luminance(alpine::colourOf(alpine::Kind::WeakIce));
    Expect(Contrast(firm, flowing) > 4 && Contrast(pond, lake) > 4, "safe ice is visibly unlike open water", Num(Contrast(firm, flowing)));
    Expect(weak < firm && weak > flowing, "weak ice reads between firm ice and water");
    std::set<uint32_t> colours;
    for (int k = 0; k < int(alpine::Kind::Count); ++k)
    {
        const genfield::Rgb c = alpine::colourOf(alpine::Kind(k));
        colours.insert(uint32_t(c.r) << 16 | uint32_t(c.g) << 8 | c.b);
    }
    Expect(colours.size() == size_t(alpine::Kind::Count), "every surface has its own colour");
}

// Bug: snow hides a rock or ice block that blocks, or covers a solid with its overlay; rocks or
// trees move with the weather; trees ignore the tree line.
void TestCover()
{
    const World& w = Planet();
    size_t solidRocks = 0;
    for (const alpine::Ledger& l : {alpine::Ledger{}, Spells({{alpine::Spell::Thaw, 40, 6}}), Spells({{alpine::Spell::Advance, 120, 6}})})
    {
        auto pass = std::make_shared<const alpine::Pass>(w.transect, l);
        const genfield::Field f = alpine::fieldOf(pass);
        Expect(genfield::validate(f).empty(), "the pass is a valid generation field", genfield::validate(f));
        const alpine::Rocks rocks = alpine::planRocks(*pass, f);
        Expect(rocks.ok(), "rocks plan", rocks.error);
        // Read the drawn snow from the tile meshes, not from the classifier the planners use.
        std::vector<alpine::Tile> tiles;
        for (int t = 0; t < int(pass->layout().cells.size()); ++t)
            tiles.push_back(alpine::buildTile(*pass, t));
        auto drawn = [&](double x, double y) {
            const int t = std::clamp(int((x - pass->layout().originX) / pass->layout().tile), 0, int(tiles.size()) - 1);
            return alpine::meshZ(tiles[size_t(t)], x, y);
        };
        for (const rocks::Stone& s : rocks.stones)
        {
            const alpine::Spot o = pass->at(s.x, s.y);
            if (rocks::collisionOf(s.shape) == rocks::Collision::Solid)
            {
                ++solidRocks;
                Expect(alpine::stoneTop(s) >= drawn(s.x, s.y) + 30, "no drawn snow covers a blocking rock");
                Expect(pass->trackWeight(s.x, s.y) < 0.3, "no blocking rock stands on the track");
            }
        }
        for (const alpine::Solid& s : pass->solids())
        {
            Expect(s.z + s.hz >= drawn(s.x, s.y) + 30, "every ice solid stands clear of the drawn snow");
            Expect(pass->trackWeight(s.x, s.y) < 0.01, "no ice solid stands on the track");
        }
    }
    Expect(solidRocks > 0, "the pass has ledges and boulders");
    // The same stone under two weathers sits in exactly the same place.
    auto now = std::make_shared<const alpine::Pass>(w.transect, alpine::Ledger{});
    auto thaw = std::make_shared<const alpine::Pass>(w.transect, Spells({{alpine::Spell::Thaw, 40, 6}}));
    const alpine::Rocks a = alpine::planRocks(*now, alpine::fieldOf(now)), b = alpine::planRocks(*thaw, alpine::fieldOf(thaw));
    std::map<uint64_t, const rocks::Stone*> byId;
    for (const rocks::Stone& s : b.stones)
        byId[s.id] = &s;
    size_t shared = 0;
    bool moved = false;
    for (const rocks::Stone& s : a.stones)
        if (auto it = byId.find(s.id); it != byId.end())
            ++shared, moved = moved || !s.sameBody(*it->second);
    Expect(shared > 0 && !moved, "rocks never move with the weather", std::to_string(shared));
    Expect(b.stones.size() >= a.stones.size() && b.buried <= a.buried, "a thaw uncovers rocks", std::to_string(a.buried) + " -> " + std::to_string(b.buried));

    // Trees through Succession, following the habitat.
    succession::Registry shared0 = succession::stock();
    alpine::registerWith(shared0);
    Expect(shared0.validate().empty(), "the alpine families and biomes pass Succession's validation", shared0.validate());
    Expect(shared0.family("Krummholz") >= 0 && shared0.biomeIndex("BorealForest") >= 0, "the registry has the alpine families and biomes");
    const genfield::Field f = alpine::fieldOf(now);
    const alpine::Woods woods = alpine::growWoods(now, f, succession::stock());
    Expect(woods.error.empty(), "the woods grow", woods.error);
    const succession::Registry reg = alpine::passRegistry(succession::stock());
    size_t trees = 0, conifers = 0, krumm = 0;
    bool habitatOk = true, offIce = true;
    for (const succession::PatchLife& life : woods.lives)
        for (const succession::Tree& t : life.trees)
        {
            if (!succession::living(t.stage))
                continue;
            ++trees;
            const std::string& fam = reg.families[t.family].name;
            const double summer = now->summerAt(t.x, t.y);
            if (fam == "BorealSpruce")
                ++conifers, habitatOk = habitatOk && alpine::warmthOf(summer) >= 0.27 - 0.06;
            if (fam == "Krummholz")
                ++krumm;
            offIce = offIce && now->glacierMask(now->sOf(t.x), now->wOf(t.y)) <= 0.3 && !now->inLake(now->sOf(t.x), now->wOf(t.y));
        }
    Expect(trees > 0 && conifers > 0, "boreal forest grows at the low end", std::to_string(trees) + " trees, " + std::to_string(conifers) + " spruce");
    Expect(habitatOk, "spruce grows only where it is warm enough");
    Expect(offIce, "no tree grows on the glacier or in the lake");
    bool clearTrack = true;
    for (const succession::PatchLife& life : woods.lives)
    {
        for (const biome::Solid& s : life.solids)
            clearTrack = clearTrack && now->trackWeight(s.footprint.x, s.footprint.y) <= alpine::kWoodsTrackClear;
        for (const succession::Tree& t : life.trees)
            clearTrack = clearTrack && now->trackWeight(t.x, t.y) <= alpine::kWoodsTrackClear;
    }
    Expect(clearTrack, "no trunk stands on the track or its shoulders");
    const alpine::Woods again = alpine::growWoods(thaw, alpine::fieldOf(thaw), succession::stock());
    bool sameTrees = again.lives.size() == woods.lives.size();
    for (size_t i = 0; sameTrees && i < woods.lives.size(); ++i)
        sameTrees = woods.lives[i].trees == again.lives[i].trees;
    Expect(sameTrees, "a thaw does not move trees");
    std::printf("  trees %zu (spruce %zu, krummholz %zu), rocks %zu shown %zu buried\n", trees, conifers, krumm, a.stones.size(), a.buried);
    // Plants show only on bare ground.
    const std::vector<alpine::DecoItem> decos = alpine::decorations(*thaw, alpine::fieldOf(thaw));
    std::map<alpine::Deco, int> counts;
    bool bare = true;
    for (const alpine::DecoItem& d : decos)
    {
        ++counts[d.kind];
        if (d.kind <= alpine::Deco::AlpineFlower)
            bare = bare && thaw->at(d.x, d.y).snow == 0;
    }
    Expect(bare, "alpine plants show only where the snow has gone");
    Expect(counts[alpine::Deco::Cushion] + counts[alpine::Deco::Heath] + counts[alpine::Deco::Lichen] + counts[alpine::Deco::DwarfShrub] > 0, "the high meadow has plants");
    alpine::Mesh m;
    for (const alpine::DecoItem& d : decos)
        alpine::appendDeco(m, d);
    Expect(m.positions.size() == m.colours.size() * 3, "decorations make whole triangles");
}

// Bug: the snowline jumps at a tile edge after a thaw.
// Bug: a decoration's triangles face away from the camera (culled) or have no area.
void TestDecoFacing()
{
    bool facing = true, area = true;
    for (int k = 0; k < int(alpine::Deco::Count); ++k)
        for (double yaw : {0.0, 37.0, 200.0})
        {
            alpine::Mesh m;
            const alpine::DecoItem d{alpine::Deco(k), 1, 100, 200, 50, yaw, 1};
            alpine::appendDeco(m, d);
            const double r = yaw * 3.14159265358979 / 180, oy[2] = {-std::sin(r), std::cos(r)}; // The item's +Y: icicles hang outside it.
            for (size_t t = 0; t + 2 < m.positions.size(); t += 3)
            {
                const alpine::Point& p0 = m.positions[t];
                const alpine::Point& p1 = m.positions[t + 1];
                const alpine::Point& p2 = m.positions[t + 2];
                const double ax = p1.x - p2.x, ay = p1.y - p2.y, az = p1.z - p2.z, bx = p0.x - p2.x, by = p0.y - p2.y, bz = p0.z - p2.z;
                const double nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
                area = area && std::sqrt(nx * nx + ny * ny + nz * nz) > 1e-9;
                const bool flat = std::abs(nz) > 1e-9 && std::abs(nx) + std::abs(ny) < 1e-9 * std::abs(nz);
                if (alpine::Deco(k) == alpine::Deco::Icicle)
                    facing = facing && nx * oy[0] + ny * oy[1] > 0;
                else if (flat)
                    facing = facing && nz > 0;
            }
        }
    Expect(facing, "flat decorations face up and icicles face out");
    Expect(area, "every decoration triangle has area");
}

void TestSnowlineAcrossTiles()
{
    const World& w = Planet();
    const alpine::Pass thaw(w.transect, Spells({{alpine::Spell::Thaw, 20, 3}}));
    const alpine::Layout& l = thaw.layout();
    // Along the valley floor, the snow depth changes smoothly across every tile edge.
    double worst = 0;
    for (int t = 1; t < int(l.cells.size()); ++t)
    {
        const double x = l.originX + t * l.tile;
        for (double w2 = 0.3; w2 <= 0.7; w2 += 0.05)
        {
            const double y = thaw.yOf(w2);
            worst = std::max(worst, std::abs(thaw.at(x - 1, y).snow - thaw.at(x + 1, y).snow));
        }
    }
    Expect(worst < 6, "the snowline meets the neighbouring tile", Num(worst));
}
} // namespace

int main()
{
    TestClimateSeam();
    TestWaterBalance();
    TestLedger();
    TestSwitchback();
    TestAdvanceThawCrack();
    TestCover();
    TestSnowlineAcrossTiles();
    TestDecoFacing();
    std::printf("alpine-pass tests: %d passed, %d failed\n", Passes, Failures);
    return Failures ? 1 : 0;
}
