// Offline checks for Upheaval.h. Tools/Upheaval/build.sh builds and runs them; no engine needed.
// Each check names the bug it catches. `build/upheaval-tests show` prints the showcase's imprints.
// The planet simulation (Features/Planet, not this slice) trips -Wconversion; quiet it here only.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#include "Features/PlanetGround/PlanetGround.h"
#pragma GCC diagnostic pop
#include "Features/Upheaval/Upheaval.h"
#include <cstdio>
#include <set>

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

double dist(double ax, double ay, double bx, double by) { return std::sqrt((ax - bx) * (ax - bx) + (ay - by) * (ay - by)); }

genfield::Field testField(int px = 4, int py = 4, uint64_t seed = 73)
{
    genfield::Field f;
    f.seed = seed;
    f.layout.patchesX = px, f.layout.patchesY = py;
    return f;
}

// The authored Watercourse network carved into a 4 x 4 test field, as the game builds it.
struct Network
{
    genfield::Field field;     // Its ground is the network.
    std::shared_ptr<const course::Ground> ground;
};

Network network(bool outlet = true)
{
    Network n;
    const genfield::Field f = testField();
    const course::Built b = course::build(f, course::authored(outlet));
    if (!b.ok())
        std::printf("  network refused: %s\n", b.error.c_str());
    n.ground = b.ground;
    n.field = f;
    n.field.ground = b.ground;
    return n;
}

struct Scene
{
    Network net;
    upheaval::Log log;
    std::shared_ptr<const upheaval::Terrain> at(int count) const
    {
        return upheaval::build(net.field, net.ground.get(), upheaval::authoredSite(), log, count);
    }
    genfield::Field field(int count) const { return upheaval::wrap(net.field, at(count)); }
};

Scene showcaseScene()
{
    Scene s;
    s.net = network();
    s.log.events = upheaval::showcase(s.net.field.layout, s.net.ground.get());
    return s;
}

int indexOf(const upheaval::Log& log, upheaval::Kind k, int nth = 0)
{
    for (size_t i = 0; i < log.events.size(); ++i)
        if (log.events[i].kind == k && nth-- == 0)
            return int(i);
    return -1;
}

uint64_t fieldChecksum(const genfield::Field& f)
{
    uint64_t h = genfield::mix(f.seed);
    for (int py = 0; py < f.layout.patchesY; ++py)
        for (int px = 0; px < f.layout.patchesX; ++px)
            h = genfield::mix(h ^ genfield::checksum(genfield::build(f, genfield::patchRegion(f, px, py))));
    return h;
}

// ---------------------------------------------------------------------------------------------

void logRules()
{
    const genfield::Layout l = testField().layout;
    upheaval::Log log;
    upheaval::Event e;
    e.kind = upheaval::Kind::Uplift, e.step = 10, e.x = 2000, e.y = 2000;
    expect(upheaval::append(log, e, l, 0).empty(), "a valid event is accepted");
    upheaval::Event early = e;
    early.step = 5;
    // Catches a log that lets a later append rewrite history before an applied event.
    expect(!upheaval::append(log, early, l, 0).empty(), "an event before the last one is refused");
    expect(!upheaval::append(log, early, l, 8).empty(), "an event in the past is refused");
    upheaval::Event outside = e;
    outside.x = 900;
    expect(!upheaval::append(log, outside, l, 0).empty(), "an event outside the field is refused");
    upheaval::Event huge = e;
    huge.size = 4000;
    expect(!upheaval::append(log, huge, l, 0).empty(), "an oversized event is refused");
    expect(log.events.size() == 1, "refused events leave the log alone");
    expect(upheaval::appliedCount(log, 9) == 0 && upheaval::appliedCount(log, 10) == 1, "an event applies at its own step");

    // Journal round trip. Catches a save that drops a field, so a reload builds other land.
    upheaval::Log full;
    full.events = upheaval::showcase(l, nullptr);
    const std::string text = upheaval::save(full, 77);
    upheaval::Log back;
    int step = -1;
    std::string error;
    expect(upheaval::load(text, l, back, step, error) && back == full && step == 77, "a saved journal loads back exactly");
    expect(upheaval::digest(back) == upheaval::digest(full), "the reloaded log has the same digest");
    expect(!upheaval::load("upheaval 9 step 1\n", l, back, step, error), "a journal from another version is refused");
    expect(!upheaval::load(text + "1 2 3\n", l, back, step, error), "a malformed line is refused");
    expect(!upheaval::load("not a journal", l, back, step, error), "a foreign file is refused");
    // Catches a journal cut short mid-write: the last event's salt loses digits but still parses.
    const size_t endAt = text.rfind("end ");
    const std::string events = text.substr(0, endAt);
    expect(!upheaval::load(events, l, back, step, error), "a journal without its end line is refused");
    expect(!upheaval::load(events.substr(0, events.size() - 4) + "\n" + text.substr(endAt), l, back, step, error),
           "a journal whose last line was cut is refused");
    expect(!upheaval::load(text + "0 90 0 2000 2000 0 200 50 0 1\n", l, back, step, error), "a line after the end is refused");
    std::string farStep = text;
    farStep.replace(farStep.find("step 77"), 7, "step 2147483647");
    expect(!upheaval::load(farStep, l, back, step, error), "a step past the clock's range is refused");
    // Catches a digest that ignores a field peers compare.
    std::set<uint64_t> digests{upheaval::digest(full)};
    for (int k = 0; k < 4; ++k)
    {
        upheaval::Log changed = full;
        upheaval::Event& c = changed.events[2];
        if (k == 0) c.size += 1;
        if (k == 1) c.magnitude += 1;
        if (k == 2) c.kind = upheaval::Kind::Avalanche;
        if (k == 3) c.flags ^= upheaval::kRedirect;
        digests.insert(upheaval::digest(changed));
    }
    expect(digests.size() == 5, "the log digest changes with size, magnitude, kind and flags");
}

void showcasePlan(const Scene& s, bool print)
{
    expect(s.log.events.size() == 6, "the showcase has six events");
    for (size_t i = 0; i < s.log.events.size(); ++i)
        expect(upheaval::validate(s.log.events[i], s.net.field.layout).empty(), "every showcase event is valid");
    for (size_t i = 1; i < s.log.events.size(); ++i)
        expect(s.log.events[i].step >= s.log.events[i - 1].step, "the showcase is ordered");
    const auto t = s.at(int(s.log.events.size()));
    if (print)
        for (const upheaval::Imprint& m : t->imprints())
            std::printf("  %d %-10s step %3d cue %2d at (%5.0f, %5.0f) base %5.1f%s%s%s\n", m.index, upheaval::name(m.e.kind), m.e.step, m.e.cue, m.cx, m.cy,
                        m.base, m.island ? ", island" : "", m.dam.found ? (m.dam.redirected ? ", redirects a reach" : ", closes a reach") : "",
                        m.e.kind == upheaval::Kind::LavaFlow ? ", lava" : "");
}

// Acceptance 1: uplift, subsidence, an avalanche and a cooling flow each change the land, and the same
// event updates exposed rock, travel and collision together.
void eachKindChangesTheLand(const Scene& s)
{
    const auto before = s.at(0);
    const auto after = s.at(int(s.log.events.size()));
    const genfield::Field f = upheaval::wrap(s.net.field, after);
    const genfield::Field f0 = upheaval::wrap(s.net.field, before);

    // Uplift: a cone stands where the ground was low.
    {
        const int i = indexOf(s.log, upheaval::Kind::Uplift, 1);
        const upheaval::Imprint& m = after->imprints()[size_t(i)];
        const double rim = m.cx + m.crater * 1.1;
        expect(after->height(rim, m.cy) - before->height(rim, m.cy) > m.height * 0.5, "uplift raises the crater rim");
        expect(after->height(m.cx, m.cy) < after->height(rim, m.cy) - 30, "the crater sits below its rim");
        expect(after->at(rim, m.cy).rock == upheaval::Rock::Basalt && after->at(rim, m.cy).exposure > 0.5, "the rim is exposed basalt");
        expect(before->at(rim, m.cy).material == upheaval::Material::None, "before the eruption nothing is exposed there");
        // Shield slopes: gentle at the toe, steeper near the rim.
        expect(after->slope(m.cx + m.radius * 0.85, m.cy) < after->slope(m.cx + m.radius * 0.4, m.cy), "shield slopes steepen toward the rim");
    }
    // Subsidence: the block drops by the throw, the scarp is bare and cannot be climbed.
    {
        const int i = indexOf(s.log, upheaval::Kind::Subsidence);
        const upheaval::Imprint& m = after->imprints()[size_t(i)];
        const double bx = m.cx + m.nx * m.blockWidth * 0.3, by = m.cy + m.ny * m.blockWidth * 0.3;
        const double drop = before->height(bx, by) - after->height(bx, by);
        expect(std::abs(drop - m.throwDepth) < 2, "subsidence drops the block by its throw");
        const upheaval::Point scarp = after->at(m.cx + m.nx * 10, m.cy + m.ny * 10);
        expect(scarp.material == upheaval::Material::Scarp && scarp.exposure > 0.5, "the fault scarp is bare rock");
        expect(after->at(m.cx - m.nx * 45, m.cy - m.ny * 45).material == upheaval::Material::Fissure, "a fissure opens along the high side");
        const double hi = after->surface(m.cx - m.nx * 100, m.cy - m.ny * 100), lo = after->surface(m.cx + m.nx * 45, m.cy + m.ny * 45);
        expect(hi - lo > upheaval::kClimb, "the scarp is higher than a horse climbs");
    }
    // Avalanche: a bare scar above, a snow runout pile below, buried trees in it.
    {
        const int i = indexOf(s.log, upheaval::Kind::Avalanche);
        const upheaval::Imprint& m = after->imprints()[size_t(i)];
        expect(after->height(m.sx, m.sy) < before->height(m.sx, m.sy) - 10, "the avalanche leaves a scar where the slab released");
        expect(after->height(m.lx, m.ly) - before->height(m.lx, m.ly) > m.lobeHeight * 0.9, "the runout pile stands where it stopped");
        expect(after->at(m.lx, m.ly).material == upheaval::Material::Runout, "the pile is runout snow");
        expect(after->at(m.sx, m.sy).material == upheaval::Material::Scarp, "the scar is bare rock");
        int trunks = 0;
        for (const upheaval::Prop& p : after->solidsAndProps())
            trunks += p.event == i && p.shape == upheaval::Prop::Trunk;
        expect(trunks >= 3, "buried trees stand out of the runout pile");
    }
    // A cooling lava flow: it thickens the ground along its path, glows, then crusts to basalt.
    {
        const int i = indexOf(s.log, upheaval::Kind::LavaFlow);
        expect(i >= 0, "the showcase pours lava");
        const upheaval::Imprint& m = after->imprints()[size_t(i)];
        const upheaval::P2 mid = m.path.p[m.path.p.size() / 2];
        expect(after->height(mid.x, mid.y) - after->heightUpTo(mid.x, mid.y, size_t(i)) > m.thickness * 0.8, "the flow lies thick along its path");
        expect(after->at(mid.x, mid.y).material == upheaval::Material::Crust, "the flow's surface is crust");
        expect(m.path.s.back() > 300, "the front runs downhill from the vent");
        expect(upheaval::cooling(m.e, m.e.step) == 1 && upheaval::cooling(m.e, m.e.step + upheaval::kCoolSteps) == 0 &&
                   upheaval::cooling(m.e, m.e.step + 10) < 1,
               "the flow cools over kCoolSteps");
        int glowHot = 0, glowCold = 0, steamCold = 0;
        for (const upheaval::Burst& b : after->ambient(m.e.step + 1))
            glowHot += b.event == i && b.kind == upheaval::Burst::Glow;
        for (const upheaval::Burst& b : after->ambient(m.e.step + upheaval::kCoolSteps + 5))
            glowCold += b.event == i && b.kind == upheaval::Burst::Glow, steamCold += b.event == i && b.kind == upheaval::Burst::Steam;
        // Catches particles standing in for land: the glow goes, the basin and its steam stay.
        expect(glowHot == 1 && glowCold == 0, "the front glows while hot and stops once cooled");
        expect(steamCold == 1 && after->at(m.cx, m.cy).material == upheaval::Material::Geothermal, "the geothermal basin and its steam outlast the glow");
    }
    // Collision is the visible surface: every built vertex lies on the terrain's own triangles.
    {
        int off = 0;
        for (int py = 0; py < f.layout.patchesY; ++py)
            for (int px = 0; px < f.layout.patchesX; ++px)
            {
                const genfield::Surface surf = genfield::build(f, genfield::patchRegion(f, px, py));
                for (size_t k = 0; k < surf.vertices.size(); k += 37)
                {
                    const genfield::Vertex& v = surf.vertices[k];
                    off += std::abs(double(v.z) - after->surface(double(v.x), double(v.y))) > 0.05;
                }
            }
        expect(off == 0, "every drawn vertex lies on the collision surface");
        expect(fieldChecksum(f) != fieldChecksum(f0), "the events change the built field");
    }
    // The rim still meets the arena floor: events fade out at the field's edge.
    {
        const genfield::Layout& l = f.layout;
        double worst = 0;
        for (double v = 0; v <= l.patchesY * l.patchSize; v += 50)
            for (double u : {0.0, l.patchesX * l.patchSize})
                worst = std::max(worst, std::abs(after->height(l.originX + u, l.originY + v) - before->height(l.originX + u, l.originY + v)));
        expect(worst < 1e-9, "no event moves the field's rim");
    }
}

// Acceptance 1 (water): a landslide closes the rill and the same event dries its channel below the
// dam, ponds water behind it (the coastline moves), changes travel and raises the collision surface.
void landslideClosesTheRill(const Scene& s)
{
    const int i = indexOf(s.log, upheaval::Kind::Landslide);
    const auto before = s.at(i), after = s.at(i + 1);
    const upheaval::Imprint& m = after->imprints()[size_t(i)];
    expect(m.dam.found && !m.dam.redirected && m.dam.reach == s.net.ground->rillReach(), "the landslide dams the rill");
    expect(after->reachState(m.dam.reach) == 1 && before->reachState(m.dam.reach) == 0, "the rill is closed from this event on");
    expect(m.dam.crest > m.dam.bankfull + 20 && m.dam.crest > m.dam.pond, "the dam stands above bankfull and above its pond");
    // Channels: Watercourse's own flow, filtered, is dry below the dam and wet above it.
    const course::Ground& g = *s.net.ground;
    const course::State st = g.replay(course::Season::Wet, 30);
    course::Flow flow = g.flowOf(st);
    const course::Reach& r = g.reaches()[size_t(m.dam.reach)];
    const upheaval::P2 below = r.line.p[(m.dam.dry0 + r.line.p.size()) / 2 + 1], above = r.line.p[2];
    expect(g.water(below.x, below.y, flow).wet, "before the filter the rill runs below the dam");
    after->filter(flow);
    expect(!g.water(below.x, below.y, flow).wet, "after the filter the rill is dry below the dam");
    expect(g.water(above.x, above.y, flow).wet, "the rill still runs above the dam");
    const course::Ground::Channel c = g.channelAt(below.x, below.y, flow);
    expect(c.found && c.level <= c.bed + 1e-9, "ChannelAt reports the closed stretch at its bed");
    // The other headwater still feeds the confluence.
    const course::Reach& trib = g.reaches()[0];
    const upheaval::P2 t = trib.line.p[trib.line.p.size() - 3];
    expect(g.water(t.x, t.y, flow).wet, "the tributary still reaches the confluence");
    // Coastline: the pond floods ground that was dry.
    int newlyWet = 0;
    for (uint64_t k : after->pondCells(size_t(i)))
    {
        const double x = genfield::latticeX(s.net.field.layout, int64_t(k >> 32)), y = genfield::latticeY(s.net.field.layout, int64_t(uint32_t(k)));
        newlyWet += after->wetAt(x, y) && !before->wetAt(x, y);
    }
    expect(newlyWet >= 8 && m.dam.pond > m.dam.bankfull + 10, "a pond floods ground behind the dam: the coastline moves");
    // Collision: the dam is built ground.
    const genfield::Field f = upheaval::wrap(s.net.field, after);
    expect(genfield::surfaceHeight(f, m.lx, m.ly) > m.dam.bankfull + 20, "the built surface stands over the old channel");
    // Rock: the scar is exposed.
    expect(after->at(m.sx, m.sy).exposure > 0.5 && before->at(m.sx, m.sy).exposure == 0, "the landslide's scar exposes rock");
    // Travel: the dam's heights and the pond's deep water reach the travel map with the same event,
    // and only inside the event's reach.
    const upheaval::Travel t0 = before->travel(), t1 = after->travel();
    int changed = 0, outside = 0, deep = 0;
    for (int64_t j = 0; j < t0.ny; ++j)
        for (int64_t k = 0; k < t0.nx; ++k)
        {
            const size_t a = t0.at(k, j);
            if (t0.z[a] == t1.z[a] && t0.walk[a] == t1.walk[a])
                continue;
            ++changed;
            deep += t0.walk[a] && !t1.walk[a];
            const double x = genfield::latticeX(t0.l, k), y = genfield::latticeY(t0.l, j);
            outside += x < m.minX || x > m.maxX || y < m.minY || y > m.maxY;
        }
    expect(changed > 50 && outside == 0, "the landslide changes the travel map, only where it reached");
    expect(deep > 0, "the pond is too deep to wade where the channel was");
}

// A landslide that redirects its reach: a spill channel round the dam's toe carries the water on.
void landslideRedirects()
{
    Scene s;
    s.net = network();
    s.log.events = upheaval::showcase(s.net.field.layout, s.net.ground.get());
    const int i = indexOf(s.log, upheaval::Kind::Landslide);
    s.log.events[size_t(i)].flags |= upheaval::kRedirect;
    const auto after = s.at(i + 1);
    const upheaval::Imprint& m = after->imprints()[size_t(i)];
    expect(m.dam.found && m.dam.redirected && after->reachState(m.dam.reach) == 2, "the dam redirects the rill");
    const course::Ground& g = *s.net.ground;
    course::Flow flow = g.flowOf(g.replay(course::Season::Wet, 30));
    after->filter(flow);
    const course::Reach& r = g.reaches()[size_t(m.dam.reach)];
    const upheaval::P2 under = r.line.p[(m.dam.dry0 + m.dam.dry1) / 2], further = r.line.p[std::min(m.dam.dry1 + 3, r.line.p.size() - 2)];
    expect(!g.water(under.x, under.y, flow).wet, "the old channel under the dam is dry");
    expect(g.water(further.x, further.y, flow).wet, "below the rejoin the rill runs again");
    // The spill channel is cut: its bed falls from the pond to the rejoin and lies below the dam's crest.
    const upheaval::P2 mid = m.dam.spill.p[2];
    expect(after->height(mid.x, mid.y) < m.dam.crest - 20, "the spill channel cuts round the dam");
    expect(m.dam.spillTop > m.dam.spillBottom && m.dam.pond < m.dam.crest, "the spill falls downstream and the pond spills through it");
    expect(after->at(mid.x, mid.y).material == upheaval::Material::Scarp, "the spill channel's walls are fresh bare ground");
}

// Acceptance 2: a new island rises in the lake.
void newIsland(const Scene& s)
{
    const int i = indexOf(s.log, upheaval::Kind::Uplift);
    const auto before = s.at(i), after = s.at(i + 1);
    const upheaval::Imprint& m = after->imprints()[size_t(i)];
    const course::Pool& lake = s.net.ground->pools()[size_t(s.net.ground->lake())];
    expect(m.island && std::abs(m.water - lake.full) < 1e-9, "the uplift rises through the lake's water");
    expect(before->wetAt(m.cx + m.crater * 1.1, m.cy), "the island's site was under water");
    expect(!after->wetAt(m.cx + m.crater * 1.1, m.cy) && after->height(m.cx + m.crater * 1.1, m.cy) > lake.full + 40, "its rim stands clear of the water");
    int ring = 0, wet = 0;
    for (int k = 0; k < 16; ++k)
    {
        const double a = k * 2 * 3.141592653589793 / 16, r = lake.radius * 0.75;
        ++ring;
        wet += after->wetAt(m.cx + r * std::cos(a), m.cy + r * std::sin(a));
    }
    expect(wet * 4 >= ring * 3, "water still rings the island");
    expect(m.radius < lake.radius * 0.75, "the island stands inside the lake");
    // A horse on the island wades off through the shallows or is rescued.
    const upheaval::Travel t = after->travel();
    const double ix = m.cx + m.crater * 1.1, iy = m.cy;
    expect(t.reachable(ix, iy) || after->rescues(size_t(i), ix, iy, t), "a horse on the new island can leave or is rescued");
}

// Acceptance 2: a cold join sees the deposits and changed land with no replayed explosion.
void coldJoin(const Scene& s)
{
    const int n = int(s.log.events.size());
    // A peer that watched every event land (incremental) and one that joins at the end agree.
    upheaval::Witness live, cold;
    int bursts = 0;
    std::shared_ptr<const upheaval::Terrain> t;
    upheaval::witness(live, 0);
    for (int k = 1; k <= n; ++k)
    {
        t = s.at(k);
        for (int fresh : upheaval::witness(live, k))
            bursts += int(t->bursts(size_t(fresh)).size());
    }
    const auto joined = s.at(n);
    expect(upheaval::witness(cold, n).empty(), "a cold join witnesses no event: nothing explodes again");
    expect(bursts >= n, "a peer that was there saw every event's active effect");
    expect(fieldChecksum(upheaval::wrap(s.net.field, t)) == fieldChecksum(upheaval::wrap(s.net.field, joined)), "the late joiner builds the same ground");
    expect(upheaval::propDigest(*t) == upheaval::propDigest(*joined), "and the same deposits and blocks");
    // The joiner sees the island and the closed reach without having seen them happen.
    const upheaval::Imprint& island = joined->imprints()[size_t(indexOf(s.log, upheaval::Kind::Uplift))];
    expect(!joined->wetAt(island.cx + island.crater * 1.1, island.cy), "the late joiner sees the island");
    expect(joined->reachState(s.net.ground->rillReach()) == 1, "the late joiner sees the closed rill");
    // A joiner during the cue of a later event sees that cue, not an explosion.
    upheaval::Witness mid;
    expect(upheaval::witness(mid, 2).empty() && upheaval::witness(mid, 3) == std::vector<int>{2}, "a joiner sees later events land live");
}

// Acceptance 3: reload reproduces the same affected tiles.
void reload(const Scene& s)
{
    const int n = int(s.log.events.size());
    const auto t = s.at(n);
    const genfield::Field f = upheaval::wrap(s.net.field, t);
    const auto tiles = upheaval::tileDigests(f, *t);
    expect(tiles.size() >= 4 && tiles.size() < size_t(f.layout.patchesX * f.layout.patchesY), "the events touch some patches, not all");
    upheaval::Log back;
    int step = 0;
    std::string error;
    expect(upheaval::load(upheaval::save(s.log, 99), f.layout, back, step, error), "the journal reloads");
    const auto t2 = upheaval::build(s.net.field, s.net.ground.get(), upheaval::authoredSite(), back, upheaval::appliedCount(back, step));
    const genfield::Field f2 = upheaval::wrap(s.net.field, t2);
    expect(upheaval::tileDigests(f2, *t2) == tiles, "every affected tile matches after reload");
    // A fresh network (the reloaded server carves it again) gives the same tiles too.
    const Network again = network();
    const auto t3 = upheaval::build(again.field, again.ground.get(), upheaval::authoredSite(), back, n);
    expect(upheaval::tilesDigest(upheaval::tileDigests(upheaval::wrap(again.field, t3), *t3)) == upheaval::tilesDigest(tiles),
           "a freshly carved network reproduces them");
    // Patch order never matters: reverse-order builds give the same checksums.
    bool same = true;
    for (auto it = tiles.rbegin(); it != tiles.rend(); ++it)
        same &= genfield::checksum(genfield::build(f, genfield::patchRegion(f, it->patch.x, it->patch.y))) == it->checksum;
    expect(same, "affected tiles build the same in any order");
    // Untouched tiles keep the network's own ground.
    const genfield::Field base = s.net.field;
    int untouchedSame = 0, untouched = 0;
    for (int py = 0; py < f.layout.patchesY; ++py)
        for (int px = 0; px < f.layout.patchesX; ++px)
        {
            bool affected = false;
            for (const auto& d : tiles)
                affected |= d.patch.x == px && d.patch.y == py;
            if (affected)
                continue;
            ++untouched;
            untouchedSame += genfield::checksum(genfield::build(f, genfield::patchRegion(f, px, py))) ==
                             genfield::checksum(genfield::build(base, genfield::patchRegion(base, px, py)));
        }
    expect(untouched > 0 && untouched == untouchedSame, "tiles no event reaches are unchanged");
}

// Acceptance 3: a reachable retreat or a personal rescue, for every event.
void retreatOrRescue(const Scene& s, const char* label)
{
    char what[200];
    for (size_t i = 0; i < s.log.events.size(); ++i)
    {
        const auto t = s.at(int(i) + 1);
        const upheaval::Travel travel = t->travel();
        bool found = false;
        const upheaval::P2 r = t->refuge(i, travel, &found);
        std::snprintf(what, sizeof what, "%s event %zu (%s) has a refuge", label, i, upheaval::name(s.log.events[i].kind));
        expect(found, what);
        std::snprintf(what, sizeof what, "%s event %zu's refuge is reachable, dry, gentle and clear", label, i);
        bool clear = true;
        for (size_t k = 0; k <= i; ++k)
            clear &= !t->hazard(k, r.x, r.y);
        expect(travel.reachable(r.x, r.y) && !t->wetAt(r.x, r.y) && t->slope(r.x, r.y) <= 0.45 && clear, what);
        // Every corner near the event is either still reachable or rescued.
        const upheaval::Imprint& m = t->imprints()[i];
        int stranded = 0;
        const genfield::Layout& l = t->layout();
        for (int64_t j = 0; j < travel.ny; j += 2)
            for (int64_t k = 0; k < travel.nx; k += 2)
            {
                const double x = genfield::latticeX(l, k), y = genfield::latticeY(l, j);
                if (x < m.minX || x > m.maxX || y < m.minY || y > m.maxY || !travel.walk[travel.at(k, j)])
                    continue;
                stranded += !travel.reachable(x, y) && !t->rescues(i, x, y, travel);
            }
        std::snprintf(what, sizeof what, "%s event %zu strands nobody (%d stranded)", label, i, stranded);
        expect(stranded == 0, what);
    }
}

void drillScene()
{
    Scene s;
    s.net.field = testField(2, 1);
    s.log.events = upheaval::drill(s.net.field.layout, 40);
    for (const upheaval::Event& e : s.log.events)
        expect(upheaval::validate(e, s.net.field.layout).empty(), "every drill event is valid on a 2 x 1 field");
    const auto t = upheaval::build(s.net.field, nullptr, upheaval::authoredSite(), s.log, 1);
    const upheaval::P2 stand = upheaval::standPoint(s.net.field.layout);
    // Catches a drill whose slide misses the rider it should rescue.
    expect(t->hazard(0, stand.x, stand.y), "the drill's landslide buries the stand point");
    expect(t->height(stand.x, stand.y) - t->heightUpTo(stand.x, stand.y, 0) > 60, "the stand point lies under the debris lobe");
    const upheaval::Travel travel = t->travel();
    bool found = false;
    const upheaval::P2 r = t->refuge(0, travel, &found);
    expect(found && dist(r.x, r.y, stand.x, stand.y) > 200, "the drill's refuge is clear of the lobe");
    expect(upheaval::Terrain::cueOf(s.log.events[0], 0).size() == 1 && upheaval::Terrain::cueOf(s.log.events[1], 0).empty(),
           "a landslide gives an approach cue; a quake gives none");
    // A horse standing well away from the slide is not taken anywhere.
    // The probe's watcher stands clear of both events and can always ride out, so its rescue is refused.
    const upheaval::P2 watch = upheaval::watchPoint(s.net.field.layout);
    expect(!t->rescues(0, watch.x, watch.y, travel), "a horse out of the way is left alone");
    const auto both = upheaval::build(s.net.field, nullptr, upheaval::authoredSite(), s.log, 2);
    const upheaval::Travel after = both->travel();
    expect(after.reachable(watch.x, watch.y) && !both->wetAt(watch.x, watch.y), "the watch point stays reachable and dry after both drill events");
    expect(!both->hazard(0, watch.x, watch.y) && !both->hazard(1, watch.x, watch.y) && !both->rescues(1, watch.x, watch.y, after),
           "neither drill event takes the watcher anywhere");
    expect(!after.reachable(stand.x, stand.y) || both->hazard(0, stand.x, stand.y), "the stand point is buried or cut off");
    retreatOrRescue(s, "drill");
}

void determinism(const Scene& s)
{
    const int n = int(s.log.events.size());
    const auto a = s.at(n), b = s.at(n);
    expect(fieldChecksum(upheaval::wrap(s.net.field, a)) == fieldChecksum(upheaval::wrap(s.net.field, b)), "two builds of one log agree");
    // The salt changes looks (props, materials' mottling), never the land.
    Scene salted = s;
    for (upheaval::Event& e : salted.log.events)
        e.salt ^= 0x5bd1e995u;
    const auto c = salted.at(n);
    expect(fieldChecksum(upheaval::wrap(s.net.field, a)) == fieldChecksum(upheaval::wrap(s.net.field, c)), "the salt never moves the land");
    expect(upheaval::propDigest(*a) != upheaval::propDigest(*c), "the salt changes the props");
    // Props: solid exactly when taller than a step, seated on the surface, never in water.
    int bad = 0, solids = 0;
    for (const upheaval::Prop& p : a->solidsAndProps())
    {
        bad += p.solid != (p.height > 35) || std::abs(p.z - a->surface(p.x, p.y)) > 1e-6 || a->wetAt(p.x, p.y);
        solids += p.solid;
    }
    expect(bad == 0 && solids >= 8, "props sit on the surface, out of water, and the tall ones are solid");
    // Another field seed (another network) moves the events with it.
    Scene other;
    genfield::Field f = testField(4, 4, 5);
    const course::Built built = course::build(f, course::authored());
    other.net.ground = built.ground;
    other.net.field = f;
    other.net.field.ground = built.ground;
    other.log.events = upheaval::showcase(f.layout, built.ground.get());
    expect(upheaval::digest(other.log) != upheaval::digest(s.log) || fieldChecksum(other.field(n)) != fieldChecksum(s.field(n)), "another seed gives other scars");
    // Without a network the showcase still plans every kind on a plain field.
    const genfield::Field plain = testField(3, 2);
    const auto plan = upheaval::showcase(plain.layout, nullptr);
    std::set<int> kinds;
    for (const upheaval::Event& e : plan)
        kinds.insert(int(e.kind)), expect(upheaval::validate(e, plain.layout).empty(), "the plain showcase is valid");
    expect(kinds.size() == size_t(upheaval::kKinds), "the plain showcase has every kind");
    const upheaval::Log plainLog{plan};
    const auto pt = upheaval::build(plain, nullptr, upheaval::authoredSite(), plainLog, int(plan.size()));
    expect(pt->imprints().size() == plan.size() && !pt->imprints()[1].dam.found, "on plain ground nothing is dammed");
}

// The planet seams: rock, snow, faults and the recorded hazards, and the route a quake changed.
void planetSeams()
{
    // Seed 73, depth 4: a quake at step 874 at cell 1496 turns cell 384's drainage into it.
    auto w = std::make_shared<planet::World>(73, 4);
    while (w->step < 874)
        w->tick();
    const std::vector<int> before = upheaval::route(*w, 384);
    w->tick();
    const std::vector<int> after = upheaval::route(*w, 384);
    expect(before.size() > 2 && after != before && after.size() >= 2 && after[1] == 1496, "the planet's quake at step 875 redirects cell 384 into cell 1496");
    const planetground::Snapshot snap{w, 73, planetground::kSimulationVersion, w->step};
    const planetground::Anchor a = planetground::surfaceOf(w->grid.points[1496]);
    const upheaval::Site site = upheaval::fromPlanet(snap, a.face, 1496, 1);
    bool quake = false;
    for (const upheaval::PlanetEvent& e : site.history)
        quake |= e.kind == upheaval::Kind::Subsidence && e.cell == 1496 && e.step == 874;
    expect(quake, "the site's history holds the quake that made it");
    expect(site.source == "planet" && site.cell == 1496, "the site reads the planet cell");
    for (size_t i = 1; i < site.history.size(); ++i)
        expect(site.history[i].step >= site.history[i - 1].step, "the history is oldest first");
    // A neighbour reads that quake as its fault, with a unit strike.
    const upheaval::Site next = upheaval::fromPlanet(snap, a.face, 384, 1);
    expect(next.fault.found && std::abs(std::hypot(next.fault.strikeX, next.fault.strikeY) - 1) < 1e-9, "a neighbour of a quake reads its fault strike");
    // Rock and snow follow the cell: a magma-rich cell is basalt, a frozen one has snow.
    int basalt = -1, snowy = -1;
    for (int c = 0; c < w->size() && (basalt < 0 || snowy < 0); ++c)
    {
        if (w->cells[size_t(c)].h > 0 && w->cells[size_t(c)].magma > 0.3 && basalt < 0)
            basalt = c;
        if (w->cells[size_t(c)].h > 0 && w->cells[size_t(c)].ice > 1 && snowy < 0)
            snowy = c;
    }
    expect(basalt >= 0 && upheaval::fromPlanet(snap, 0, basalt).rock.rock == upheaval::Rock::Basalt, "a magma-rich cell reads as basalt");
    expect(snowy >= 0 && upheaval::fromPlanet(snap, 0, snowy).snow.depth > 50, "an icy cell reads deep snow");
    // The history becomes valid local events on a field.
    const genfield::Layout l = testField().layout;
    const auto planned = upheaval::fromHistory(site, l, 73);
    expect(!planned.empty(), "the planet's history plans local events");
    upheaval::Log log;
    bool valid = true;
    for (const upheaval::Event& e : planned)
        valid &= upheaval::append(log, e, l, 0).empty();
    expect(valid, "every planned event is valid and ordered");
    std::printf("  planet site 1496: %zu hazards recorded, rock %s, snow %.0f cm, %zu planned events\n", site.history.size(), upheaval::name(site.rock.rock),
                site.snow.depth, planned.size());
    // Terrain on planet ground: the temperate site at step 240 with its own history.
    const planetground::Snapshot early = planetground::simulate(73, 4, 240);
    const planetground::Placed placed = planetground::place(early, planetground::temperate(early), {}, 4, 4);
    expect(placed.ok(), "planet ground places a 4 x 4 field");
    if (placed.ok())
    {
        const genfield::Field arena = planetground::toArena(placed.field);
        const upheaval::Log showcaseLog{upheaval::showcase(arena.layout, nullptr)};
        const auto t = upheaval::build(arena, nullptr, upheaval::authoredSite(), showcaseLog, int(showcaseLog.events.size()));
        const genfield::Field f = upheaval::wrap(arena, t);
        double worst = 0;
        for (double v = 0; v <= arena.layout.patchesY * arena.layout.patchSize; v += 100)
            worst = std::max(worst, std::abs(t->height(arena.layout.originX, arena.layout.originY + v) - arena.layout.baseZ));
        expect(worst < 1e-6, "on planet ground the rim still meets the arena floor");
        expect(fieldChecksum(f) != fieldChecksum(arena), "the events change planet ground");
    }
}

} // namespace

int main(int argc, char** argv)
{
    const bool show = argc > 1 && std::string(argv[1]) == "show";
    logRules();
    const Scene s = showcaseScene();
    showcasePlan(s, show);
    eachKindChangesTheLand(s);
    landslideClosesTheRill(s);
    landslideRedirects();
    newIsland(s);
    coldJoin(s);
    reload(s);
    retreatOrRescue(s, "showcase");
    drillScene();
    determinism(s);
    planetSeams();
    if (failures)
    {
        std::printf("%d upheaval check(s) failed\n", failures);
        return 1;
    }
    std::printf("upheaval: all checks passed\n");
    return 0;
}
