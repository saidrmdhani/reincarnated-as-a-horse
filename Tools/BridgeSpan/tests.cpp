// Offline checks for BridgeSpan.h. Tools/BridgeSpan/build.sh builds and runs them; no engine needed.
// The planet simulation (Features/Planet, not this slice) trips -Wconversion; quiet it here only.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#include "Features/PlanetGround/PlanetGround.h"
#pragma GCC diagnostic pop
#include "Features/BridgeSpan/BridgeSpan.h"
#include <algorithm>
#include <cstdio>
#include <functional>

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

genfield::Field testField(uint64_t seed = 73, int px = 3, int py = 2)
{
    genfield::Field f;
    f.seed = seed;
    f.preset = genfield::Preset::Hill;
    f.layout.patchesX = px, f.layout.patchesY = py;
    return f;
}

struct Fixture
{
    stream::Built built;
    bridgespan::Design design;
    bridgespan::Site site;
    bool ok = false;
};

Fixture fixture(uint64_t seed = 73, const bridgespan::Design& d = {}, bool fordClosed = false)
{
    Fixture x;
    const genfield::Field f = testField(seed);
    stream::Design sd = stream::authored(f);
    sd.fordClosed = fordClosed;
    x.built = stream::build(f, sd);
    x.design = d;
    if (!x.built.ok())
    {
        std::printf("  stream refused: %s\n", x.built.error.c_str());
        return x;
    }
    const bridgespan::Located l = bridgespan::locate(x.built.field, *x.built.ground, d);
    if (!l.ok())
    {
        std::printf("  site refused: %s\n", l.error.c_str());
        return x;
    }
    x.site = l.site;
    x.ok = true;
    return x;
}

using bridgespan::Kind;
using bridgespan::Part;

std::vector<Part> ofKind(const std::vector<Part>& all, Kind k)
{
    std::vector<Part> out;
    for (const Part& p : all)
        if (p.kind == k)
            out.push_back(p);
    return out;
}

std::vector<Part> placedParts(const bridgespan::Resident& r)
{
    std::vector<Part> out;
    for (const auto& [id, p] : r.placed())
        out.push_back(p);
    return out;
}

std::set<uint64_t> ids(const std::vector<Part>& parts)
{
    std::set<uint64_t> out;
    for (const Part& p : parts)
        out.insert(p.id);
    return out;
}

std::set<streaming::TileKey> tilesOf(const std::vector<Part>& parts)
{
    std::set<streaming::TileKey> out;
    for (const Part& p : parts)
        out.insert(p.tile);
    return out;
}

// ---------------------------------------------------------------------------------------------

// The site sits on the channel, clears the highest flood, and the span is the repeatable kit:
// equal bays, a rail wall per bay per side, one post per bay boundary per side, a cap on every
// post and a lantern head on each end post.
void siteAndKit()
{
    const Fixture x = fixture();
    expect(x.ok, "the authored site is found on the 3 x 2 stream");
    if (!x.ok)
        return;
    const bridgespan::Site& s = x.site;
    const auto f = bridgespan::detail::frame(s);
    const stream::Ground& g = *x.built.ground;
    std::printf("site %016llx at (%.0f, %.0f), axis (%.3f, %.3f), span %.0f cm in %lld bays, deck %.1f, flood %.1f, ramps %.0f / %.0f cm\n",
                (unsigned long long)s.id, f.cx, f.cy, f.ax, f.ay, 2 * bridgespan::detail::cm(s.halfSpan), (long long)s.bays,
                bridgespan::detail::cm(s.deckTop), bridgespan::detail::cm(s.floodTop), bridgespan::detail::cm(s.runA),
                bridgespan::detail::cm(s.runB));
    const auto sec = g.inspect(f.cx, f.cy);
    expect(sec.distance < 1, "the site centre lies on the channel's centre line");
    expect(std::abs(f.ax * g.acrossX() + f.ay * g.acrossY()) > 0.95, "the axis runs across the channel");
    // The deck's underside clears the highest flood by the soffit clearance.
    const double soffit = bridgespan::detail::cm(s.deckTop - s.deckThickness);
    expect(soffit >= bridgespan::detail::cm(s.floodTop) + x.design.soffitClearance - 0.2, "the deck clears the highest flood");
    expect(bridgespan::detail::cm(s.floodTop) >= sec.level + stream::kFloodMax - 0.1, "the flood top is at least the level plus kFloodMax");
    // The water never reaches the deck: sample under the span at the highest flood.
    for (double a = -bridgespan::detail::cm(s.halfSpan); a <= bridgespan::detail::cm(s.halfSpan); a += 10)
    {
        const auto p = f.at(a, 0);
        const auto w = g.water(p.x, p.y);
        if (w.wet && w.level + stream::kFloodMax > soffit)
            return expect(false, "a flood would reach the deck's underside");
    }
    // Ramps no steeper than the design allows.
    for (int side = 0; side < 2; ++side)
    {
        const double run = bridgespan::detail::cm(side ? s.runB : s.runA), foot = bridgespan::detail::cm(side ? s.footB : s.footA);
        expect(std::abs(bridgespan::detail::cm(s.deckTop) - foot) / run <= x.design.rampSlope + 0.021, "each abutment ramp is within rampSlope");
    }
    // Two horses side by side: two capsules (34 cm) on lanes 70 cm either side of the centre fit
    // between the rail walls.
    const double clear = 2 * (bridgespan::detail::cm(s.halfWidth - s.railInset) - bridgespan::detail::cm(s.railThickness) / 2);
    expect(clear >= 2 * (70 + 34) + 40, "the deck is wide enough for two horses to pass");

    bridgespan::Ledger l(s);
    expect(l.build(1, 7) == bridgespan::Verdict::Accepted, "the first build is accepted");
    const auto phys = bridgespan::physical(x.built.field, s, l.state());
    const auto look = bridgespan::cosmetic(x.built.field, s, l.state(), 0);
    const auto bays = size_t(s.bays);
    expect(ofKind(phys, Kind::Deck).size() == bays, "one deck slab per bay");
    expect(ofKind(phys, Kind::Rail).size() == 2 * bays, "one rail wall per bay per side");
    expect(ofKind(phys, Kind::Abutment).size() == 2, "two abutments");
    expect(ofKind(look, Kind::Post).size() == 2 * (bays + 1), "one post per bay boundary per side, shared by neighbouring bays");
    expect(ofKind(look, Kind::Cap).size() == ofKind(look, Kind::Post).size(), "a cap on every post");
    expect(ofKind(look, Kind::Lantern).size() == 8, "a lantern head and roof on each of the four end posts");
    expect(ofKind(look, Kind::Beam).size() == 4 * bays, "a top and middle beam per bay per side");
    // No two posts stand in the same place.
    const auto posts = ofKind(look, Kind::Post);
    bool apart = true;
    for (size_t i = 0; i < posts.size(); ++i)
        for (size_t j = i + 1; j < posts.size(); ++j)
            apart &= std::hypot(posts[i].box.x - posts[j].box.x, posts[i].box.y - posts[j].box.y) > 10;
    expect(apart, "every post stands in its own place");
    // The deck bays tile the span exactly, end to end.
    double covered = 0;
    for (const Part& p : ofKind(phys, Kind::Deck))
        covered += 2 * p.box.hx;
    expect(std::abs(covered - 2 * bridgespan::detail::cm(s.halfSpan)) < 0.01, "the bays cover the whole span without gaps");
    expect(ids(phys).size() + ids(look).size() == phys.size() + look.size() && ids(bridgespan::parts(x.built.field, s, l.state(), 0)).size() ==
                                                                                   phys.size() + look.size(),
           "every part id is unique");
}

// The collision boxes the adapter builds reproduce the walking surface surface() and the probe
// expect: every deck slab's top is the deck top, and each abutment's top face runs from the seat
// at deck height to its foot on the bank.
void boxesMatchSurface()
{
    const Fixture x = fixture();
    if (!x.ok)
        return expect(false, "fixture");
    bridgespan::Ledger l(x.site);
    l.build(1, 1);
    const auto f = bridgespan::detail::frame(x.site);
    const double top = bridgespan::detail::cm(x.site.deckTop), half = bridgespan::detail::cm(x.site.halfSpan);
    const double k = genfield::dm::kPi / 180;
    for (const Part& p : bridgespan::physical(x.built.field, x.site, l.state()))
    {
        const auto& b = p.box;
        // Local +X and +Z of the box in (along the axis, z), with yaw along the axis.
        const double cp = std::cos(b.pitch * k), sp = std::sin(b.pitch * k);
        const double ca = f.along(b.x, b.y);
        auto end = [&](double sign) { return std::pair<double, double>{ca + sign * b.hx * cp - sp * b.hz, b.z + sign * b.hx * sp + cp * b.hz}; };
        const auto [a0, z0] = end(-1);
        const auto [a1, z1] = end(1);
        if (std::abs(std::abs(b.yaw - f.yaw())) > 1e-9 || std::abs(f.down(b.x, b.y)) > (p.kind == Kind::Rail ? half : 0.01))
            return expect(false, "every collision box lies along the axis");
        if (p.kind == Kind::Deck && (std::abs(z0 - top) > 0.01 || std::abs(z1 - top) > 0.01))
            return expect(false, "every deck slab's top is the deck top");
        if (p.kind == Kind::Abutment)
        {
            const bool bankB = p.index == 1;
            const double seat = bankB ? half : -half, footAlong = bankB ? half + bridgespan::detail::cm(x.site.runB) : -half - bridgespan::detail::cm(x.site.runA);
            const double footZ = bridgespan::detail::cm(bankB ? x.site.footB : x.site.footA);
            const auto [seatA, seatZ] = bankB ? std::pair{a0, z0} : std::pair{a1, z1};
            const auto [outA, outZ] = bankB ? std::pair{a1, z1} : std::pair{a0, z0};
            expect(std::abs(seatA - seat) < 0.05 && std::abs(seatZ - top) < 0.05, "each abutment's top meets the deck at its seat");
            expect(std::abs(outA - footAlong) < 0.05 && std::abs(outZ - footZ) < 0.05, "each abutment's top meets the bank at its foot");
        }
    }
}

// The look seed varies the timber but never the collision. Changing the physical design does
// change the collision. Each check reads data the bug it names would change.
void physicalApartFromCosmetic()
{
    const Fixture x = fixture();
    if (!x.ok)
        return expect(false, "fixture");
    bridgespan::Ledger l(x.site);
    l.build(1, 1);
    const auto& f = x.built.field;
    const uint64_t phys = bridgespan::digest(bridgespan::physical(f, x.site, l.state()));
    const uint64_t lookA = bridgespan::digest(bridgespan::cosmetic(f, x.site, l.state(), 0));
    const uint64_t lookB = bridgespan::digest(bridgespan::cosmetic(f, x.site, l.state(), 99));
    expect(lookA != lookB, "another look seed varies the cosmetic parts");
    expect(phys == bridgespan::digest(bridgespan::physical(f, x.site, l.state())), "the physical span is the same with any look seed");
    bridgespan::Design wider;
    wider.deckWidth = 420;
    const Fixture y = fixture(73, wider);
    if (!y.ok)
        return expect(false, "wider fixture");
    bridgespan::Ledger m(y.site);
    m.build(1, 1);
    expect(bridgespan::digest(bridgespan::physical(y.built.field, y.site, m.state())) != phys, "a wider deck changes the physical span");
    // No cosmetic part collides: the adapter builds collision from physical() only.
    for (const Part& p : bridgespan::cosmetic(f, x.site, l.state(), 7))
        if (bridgespan::isPhysical(p.kind))
            return expect(false, "a cosmetic part claims to be physical");
}

// Server-owned history: a duplicate build is refused, damage to a missing span is refused, and
// only accepted events enter the ordered history.
void duplicateBuildRejected()
{
    const Fixture x = fixture();
    if (!x.ok)
        return expect(false, "fixture");
    using bridgespan::Verdict;
    bridgespan::Ledger l(x.site);
    expect(l.damage(1, bridgespan::Cause::Test) == Verdict::NothingToDamage, "damage before any build is refused");
    expect(l.build(2, 1) == Verdict::Accepted, "the first build is accepted");
    expect(l.build(2, 2) == Verdict::Duplicate, "a second rider's build at the same moment is a duplicate");
    expect(l.build(3, 1) == Verdict::Duplicate, "the same rider's repeat is a duplicate");
    expect(l.history().size() == 1 && l.state().phase == bridgespan::Phase::Intact && l.state().generation == 1,
           "only the accepted build is recorded: one deck");
    expect(l.damage(5, bridgespan::Cause::Test) == Verdict::Accepted, "a test event destroys the span");
    expect(l.damage(6, bridgespan::Cause::Flood) == Verdict::NothingToDamage, "a flood cannot destroy a missing span");
    expect(l.build(7, 2) == Verdict::Accepted && l.state().phase == bridgespan::Phase::Rebuilt, "a repair rebuilds it");
    expect(l.build(7, 1) == Verdict::Duplicate, "a second repair is a duplicate");
    expect(l.history().size() == 3, "three accepted events in order");
    bool ordered = true;
    for (size_t i = 0; i < l.history().size(); ++i)
        ordered &= l.history()[i].seq == i + 1;
    expect(ordered, "sequence numbers run 1, 2, 3");
    // A late tick never reorders: a restarted server clock is clamped to the last event.
    expect(l.damage(1, bridgespan::Cause::Storm) == Verdict::Accepted && l.history().back().tick == 7, "an earlier clock is clamped");
    // Replay refuses an event out of order or a duplicate build in a recorded history.
    std::vector<bridgespan::Event> swapped = l.history();
    std::swap(swapped[1], swapped[2]);
    std::string why;
    expect(!bridgespan::Ledger::replay(x.site, swapped, &why), "a reordered history is refused");
    std::vector<bridgespan::Event> twice = {l.history()[0], l.history()[0]};
    twice[1].seq = 2;
    expect(!bridgespan::Ledger::replay(x.site, twice, &why) && why.find("duplicate") != std::string::npos,
           "a recorded duplicate build is refused on replay");
}

// One session: riders' edits at given ticks, with a day of weather every 50 ticks.
bridgespan::Ledger session(const bridgespan::Site& s, uint64_t seed, double chance)
{
    bridgespan::Ledger l(s);
    struct Edit
    {
        uint64_t tick;
        uint32_t actor;
    };
    const Edit edits[] = {{3, 1}, {4, 2}, {60, 2}, {130, 1}, {131, 2}, {260, 1}, {300, 2}, {420, 1}, {421, 1}};
    size_t next = 0;
    for (uint64_t tick = 0; tick <= 500; ++tick)
    {
        for (; next < std::size(edits) && edits[next].tick == tick; ++next)
            l.build(tick, edits[next].actor);
        if (tick % 50 == 49 && l.state().standing())
            if (const auto cause = bridgespan::weather(seed, s, tick / 50, chance))
                l.damage(tick, *cause);
    }
    return l;
}

// Replaying in order gives the same state, re-simulating gives the same history, and another
// seed gives other weather.
void replayIsDeterministic()
{
    const Fixture x = fixture();
    if (!x.ok)
        return expect(false, "fixture");
    const bridgespan::Ledger a = session(x.site, 73, 0.45), b = session(x.site, 73, 0.45);
    std::printf("session: %zu events, %u builds, %u damages, phase %s, generation %u\n", a.history().size(), a.state().builds,
                a.state().damages, bridgespan::phaseName(a.state().phase), a.state().generation);
    expect(a.state().damages >= 2 && a.state().builds >= 3, "the session meets disaster damage and repairs");
    expect(a.history() == b.history() && a.digest() == b.digest(), "the same edits and seed give the same history");
    std::string why;
    const auto replayed = bridgespan::Ledger::replay(x.site, a.history(), &why);
    expect(replayed && replayed->state() == a.state() && replayed->digest() == a.digest(), "replaying the history in order gives the same state");
    // Replaying a prefix gives the state at that point; each step's parts follow the state.
    if (replayed)
    {
        bridgespan::Ledger step(x.site);
        uint64_t prefix = genfield::mix(x.site.id ^ bridgespan::kVersion);
        for (const auto& e : a.history())
        {
            step.append(e);
            for (uint64_t v : {e.seq, e.tick, uint64_t(e.action), uint64_t(e.cause), uint64_t(e.actor)})
                prefix = genfield::mix(prefix ^ v);
            uint64_t expected = prefix;
            for (uint64_t v : {uint64_t(step.state().phase), uint64_t(step.state().generation), step.state().debrisSeq})
                expected = genfield::mix(expected ^ v);
            expect(step.digest() == expected, "incremental digest preserves the wire format");
            expect(step.append(e) != bridgespan::Verdict::Accepted && step.digest() == expected, "duplicate leaves digest intact");
            const auto parts = bridgespan::parts(x.built.field, x.site, step.state(), 0);
            const bool deck = !ofKind(parts, Kind::Deck).empty(), debris = !ofKind(parts, Kind::Debris).empty();
            if (deck != step.state().standing() || debris != (step.state().phase == bridgespan::Phase::Missing))
                return expect(false, "the parts follow each replayed state");
        }
    }
    expect(session(x.site, 74, 0.45).history() != a.history(), "another seed meets other weather");
}

// Tile reload through the GroundStreaming streamer: the bridge changes while its tiles are away,
// and when they return they bring only what the bridge holds now.
void reloadBringsNothingStale()
{
    const Fixture x = fixture();
    if (!x.ok)
        return expect(false, "fixture");
    const genfield::Field& field = x.built.field;
    streaming::Config c;
    c.radius = 0, c.margin = 0, c.lookahead = 0, c.maxResident = 4, c.applyPerTick = 8, c.visuals = false;
    c.bounded = true, c.bounds = {0, 0, field.layout.patchesX, field.layout.patchesY};
    streaming::Streamer stream(c, field);
    expect(stream.error().empty(), "the streamer accepts the stream field");
    bridgespan::Ledger l(x.site);
    bridgespan::Resident resident;
    size_t loads = 0, evictions = 0;
    auto current = [&] { return bridgespan::parts(field, x.site, l.state(), 0); };
    auto pump = [&](const std::vector<streaming::Rider>& riders) {
        for (int i = 0; i < 6; ++i)
        {
            for (const streaming::TileKey& k : stream.update(riders).retired)
                resident.evict(k), ++evictions;
            for (streaming::Job& j : stream.dispatch())
                stream.complete(streaming::build(j));
            for (const streaming::Apply& a : stream.apply())
            {
                if (a.retire)
                    resident.evict(a.key), ++evictions;
                else if (a.collision)
                    resident.load(a.key, current()), ++loads;
            }
        }
    };
    const auto f = bridgespan::detail::frame(x.site);
    const auto atA = f.at(-bridgespan::detail::cm(x.site.halfSpan) - 50, 0), atB = f.at(bridgespan::detail::cm(x.site.halfSpan) + 50, 0);
    // Two riders at the abutments and two downstream, where the debris lands.
    const auto debrisA = f.at(-200, 350), debrisB = f.at(200, 350);
    const std::vector<streaming::Rider> atBridge = {
        {1, atA.x, atA.y, 0, 0}, {2, atB.x, atB.y, 0, 0}, {3, debrisA.x, debrisA.y, 0, 0}, {4, debrisB.x, debrisB.y, 0, 0}};
    const std::vector<streaming::Rider> away = {{1, field.layout.originX + 100, field.layout.originY + 100, 0, 0},
                                                {2, field.layout.originX + 100, field.layout.originY + 1900, 0, 0}};
    expect(!(streaming::tileAt(field, away[0].x, away[0].y) == streaming::tileAt(field, atA.x, atA.y)), "riding away leaves the bridge tiles");
    auto onBridgeTiles = [&] { return resident.loaded(streaming::tileAt(field, atA.x, atA.y)) && resident.loaded(streaming::tileAt(field, atB.x, atB.y)); };
    // What the loaded tiles should hold now.
    auto matches = [&] {
        std::set<uint64_t> want;
        for (const Part& p : current())
            if (resident.loaded(p.tile))
                want.insert(p.id);
        return ids(placedParts(resident)) == want;
    };

    pump(atBridge);
    bool onlyAbutments = !resident.placed().empty();
    for (const Part& p : placedParts(resident))
        onlyAbutments &= p.kind == Kind::Abutment || p.kind == Kind::Bank;
    expect(onBridgeTiles() && onlyAbutments, "with both abutment tiles loaded and nothing built, only the abutments stand");
    l.build(10, 1);
    resident.refresh(current());
    const auto gen1 = ids(placedParts(resident));
    l.damage(20, bridgespan::Cause::Flood);
    resident.refresh(current());
    const auto debris1 = ids(ofKind(placedParts(resident), Kind::Debris));
    expect(!debris1.empty() && ofKind(placedParts(resident), Kind::Deck).empty(), "after the flood: debris, no deck");
    // Away: the tiles are evicted; meanwhile the span is rebuilt and lost again.
    pump(away);
    expect(!onBridgeTiles() && resident.placed().empty(), "riding away evicts both abutment tiles");
    l.build(30, 2);
    l.damage(40, bridgespan::Cause::Test);
    pump(atBridge);
    const auto back = placedParts(resident);
    expect(onBridgeTiles() && matches(), "the returning tiles hold exactly the current state");
    bool stale = false;
    for (const Part& p : back)
        stale |= gen1.count(p.id) && p.kind != Kind::Abutment && p.kind != Kind::Bank;
    expect(!stale, "the old bridge does not reappear after tile reload");
    bool oldDebris = false;
    for (const Part& p : ofKind(back, Kind::Debris))
        oldDebris |= debris1.count(p.id) != 0;
    expect(!ofKind(back, Kind::Debris).empty() && !oldDebris, "only the latest damage's debris returns, never stale debris");
    expect(ofKind(back, Kind::Deck).empty() && ofKind(back, Kind::Rail).empty(), "no collision returns for a missing span");
    // Rebuild while loaded, evict, return: one current deck, no debris.
    l.build(50, 1);
    resident.refresh(current());
    pump(away);
    pump(atBridge);
    const auto rebuilt = placedParts(resident);
    expect(matches() && ofKind(rebuilt, Kind::Deck).size() == size_t(x.site.bays) && ofKind(rebuilt, Kind::Debris).empty(),
           "after a rebuild the reloaded tiles hold one deck and no debris");
    bool reused = false;
    for (const Part& p : rebuilt)
        reused |= gen1.count(p.id) && p.kind != Kind::Abutment && p.kind != Kind::Bank;
    expect(!reused && !ofKind(rebuilt, Kind::Deck).empty(), "the rebuilt span has new part ids, never the first span's");
    expect(resident.duplicates() == 0, "no part was ever placed twice");
    expect(loads >= 6 && evictions >= 4, "the streamer really loaded and evicted the tiles");
}

// Evict both abutments and reload them upstream first, then downstream first: the same parts,
// physical digest and approach clearance each way, no duplicate posts and no tree in the deck.
void abutmentOrder()
{
    const Fixture x = fixture();
    if (!x.ok)
        return expect(false, "fixture");
    const genfield::Field& field = x.built.field;
    bridgespan::Ledger l(x.site);
    l.build(1, 1);
    const auto all = bridgespan::parts(field, x.site, l.state(), 0);
    const auto abut = ofKind(all, Kind::Abutment);
    const streaming::TileKey tileA = abut[0].tile, tileB = abut[1].tile;
    expect(!(tileA == tileB), "the two abutments sit in different tiles (the channel runs along the tile edge)");
    const auto owners = tilesOf(all);
    // The planted biome: pine forest with the stream's and the bridge's clearances.
    std::vector<biome::Override> clear = stream::overrides(*x.built.ground);
    const auto bridgeClear = bridgespan::overrides(field, x.site, x.design);
    clear.insert(clear.end(), bridgeClear.begin(), bridgeClear.end());
    const biome::Recipe recipe = biome::single(biome::pineForest(), clear);
    const biome::Footprint deck = bridgespan::footprint(x.site);

    struct Result
    {
        std::set<uint64_t> placed;
        uint64_t phys = 0;
        size_t duplicates = 0, posts = 0, solids = 0, intruders = 0;
        double clearance = 1e300;
        bool operator==(const Result& o) const
        {
            return placed == o.placed && phys == o.phys && duplicates == o.duplicates && posts == o.posts && solids == o.solids &&
                   intruders == o.intruders && clearance == o.clearance;
        }
    };
    auto loadIn = [&](const std::vector<streaming::TileKey>& order) {
        Result r;
        bridgespan::Resident res;
        res.load({9, 9}, all); // A tile that owns nothing, loaded first in both orders.
        for (const auto& t : order)
        {
            res.load(t, all);
            for (const biome::Solid& sol : biome::plan(field, recipe, {t.x, t.y}).solids)
            {
                ++r.solids;
                r.intruders += biome::detail::overlaps(sol.footprint, deck, 0);
                // Clearance from the deck and ramps' edge to the nearest solid's edge.
                const double centre = biome::detail::distance(deck, sol.footprint.x, sol.footprint.y);
                r.clearance = std::min(r.clearance, centre - biome::detail::reach(sol.footprint));
            }
        }
        // Then the rest of the owning tiles, if any (bays across the column edge).
        for (const auto& t : owners)
            res.load(t, all);
        const auto placed = placedParts(res);
        r.placed = ids(placed);
        r.phys = bridgespan::digest(ofKind(placed, Kind::Deck)) ^ bridgespan::digest(ofKind(placed, Kind::Rail)) ^
                 bridgespan::digest(ofKind(placed, Kind::Abutment));
        r.duplicates = res.duplicates();
        r.posts = ofKind(placed, Kind::Post).size();
        return r;
    };
    const Result up = loadIn({tileA, tileB}), down = loadIn({tileB, tileA});
    std::printf("abutment tiles (%lld, %lld) and (%lld, %lld): %zu parts, %zu solids planted, clearance %.0f cm\n", (long long)tileA.x,
                (long long)tileA.y, (long long)tileB.x, (long long)tileB.y, up.placed.size(), up.solids, up.clearance);
    expect(up == down, "upstream first and downstream first give the same parts, collision, solids and clearance");
    expect(up.placed == ids(all), "both orders place every part");
    expect(up.duplicates == 0 && down.duplicates == 0, "no part is placed twice in either order");
    expect(up.posts == 2 * (size_t(x.site.bays) + 1), "no duplicate posts");
    expect(up.intruders == 0, "no tree, rock or log stands in the deck or its ramps");
    expect(up.clearance >= 59, "every solid keeps at least 60 cm from the deck and ramps");
    expect(up.solids > 0, "the forest is planted (so the clearance check reads real solids)");
    // The control: without the bridge's clearances the same forest does reach the footprint.
    size_t without = 0;
    for (const auto& t : {tileA, tileB})
        for (const biome::Solid& sol : biome::plan(field, biome::single(biome::pineForest(), stream::overrides(*x.built.ground)), {t.x, t.y}).solids)
            without += biome::detail::distance(deck, sol.footprint.x, sol.footprint.y) - biome::detail::reach(sol.footprint) < 59;
    std::printf("without the bridge clearances %zu solids would stand within 60 cm of the deck\n", without);
    expect(without > 0, "the control plant without the bridge's clearances reaches the deck");
    // Evict both and reload: the same again.
    expect(loadIn({tileB, tileA}) == up, "reloading after eviction gives the same result");
}

// Both approaches ride smoothly onto the deck: the walking surface along each lane never steps
// more than 5 cm in 10 cm, and with the span missing the deck's gap is open.
void approachesSmooth()
{
    for (bool closed : {false, true})
    {
        const Fixture x = fixture(73, {}, closed);
        if (!x.ok)
            return expect(false, "fixture");
        bridgespan::Ledger l(x.site);
        l.build(1, 1);
        const auto f = bridgespan::detail::frame(x.site);
        const double a0 = bridgespan::detail::cm(x.site.halfSpan + x.site.runA) + x.design.approach;
        const double a1 = bridgespan::detail::cm(x.site.halfSpan + x.site.runB) + x.design.approach;
        double worst = 0;
        for (double lane : {-70.0, 0.0, 70.0})
        {
            double prev = 0;
            for (double a = -a0; a <= a1; a += 10)
            {
                const auto p = f.at(a, lane);
                const double z = bridgespan::surface(x.built.field, x.site, l.state(), p.x, p.y);
                if (a > -a0)
                    worst = std::max(worst, std::abs(z - prev));
                prev = z;
            }
        }
        std::printf("approach steps: worst %.1f cm per 10 cm\n", worst);
        expect(worst <= 5, "both approaches and the deck ride without a step");
        // Missing: the middle of the deck is the channel again.
        l.damage(2, bridgespan::Cause::Test);
        const auto mid = f.at(0, 0);
        expect(bridgespan::surface(x.built.field, x.site, l.state(), mid.x, mid.y) < bridgespan::detail::cm(x.site.deckTop) - 50,
               "with the span lost the deck's collision is gone");
        // The return path: the ford, or the raised route when the ford is closed. The route stays
        // dry (or wadeable at the ford) and never needs the span.
        expect(bridgespan::returnPath(*x.built.ground) == (closed ? bridgespan::Return::RaisedRoute : bridgespan::Return::Ford),
               "the return path is the ford, or the raised route when the ford is closed");
        for (int bank = 0; bank < 2; ++bank)
        {
            const auto route = bridgespan::returnRoute(*x.built.ground, x.site, x.design, bank, bank ? 70 : -70);
            bool fine = true, crossed = false;
            for (size_t k = 0; k + 1 < route.size(); ++k)
                for (int j = 0; j <= 40; ++j)
                {
                    const double px = route[k].x + (route[k + 1].x - route[k].x) * j / 40, py = route[k].y + (route[k + 1].y - route[k].y) * j / 40;
                    const auto w = x.built.ground->water(px, py);
                    fine &= closed ? !w.wet : w.wadeable();
                    fine &= std::abs(f.along(px, py)) > bridgespan::detail::cm(x.site.halfSpan) || std::abs(f.down(px, py)) > bridgespan::detail::cm(x.site.halfWidth);
                    crossed |= w.wet;
                }
            const double startSide = f.along(route.front().x, route.front().y), endSide = f.along(route.back().x, route.back().y);
            expect(fine && startSide * endSide < 0, "the return route reaches the other bank without the span, dry or wadeable");
            expect(crossed != closed, "the open ford's route wades and the raised route stays dry");
        }
    }
}

// Destroy, restart, rebuild, restart: the saved file brings back the same ledger each time.
void survivesRestart()
{
    const Fixture x = fixture();
    if (!x.ok)
        return expect(false, "fixture");
    const std::string path = "build/bridge-span-test.txt";
    std::remove(path.c_str());
    bridgespan::Ledger l(x.site);
    l.build(5, 1);
    l.damage(9, bridgespan::Cause::Test);
    expect(bridgespan::writeAtomic(path, bridgespan::save(l, 73)), "saved after destruction");
    // Restart: a new stream build and a new site, then the file.
    auto restart = [&](const bridgespan::Ledger& before, const char* what) {
        const Fixture y = fixture();
        const auto text = bridgespan::readFile(path);
        std::string why;
        const auto loaded = text ? bridgespan::load(*text, y.site, 73, &why) : std::nullopt;
        if (!loaded)
            std::printf("  refused: %s\n", why.c_str());
        expect(loaded && loaded->state() == before.state() && loaded->history() == before.history() && loaded->digest() == before.digest(), what);
        if (loaded)
            expect(bridgespan::digest(bridgespan::parts(y.built.field, y.site, loaded->state(), 0)) ==
                       bridgespan::digest(bridgespan::parts(x.built.field, x.site, before.state(), 0)),
                   "the restarted bridge has the same parts");
        return loaded;
    };
    auto afterLoss = restart(l, "a restart after destruction keeps the span missing");
    if (!afterLoss)
        return;
    expect(afterLoss->state().phase == bridgespan::Phase::Missing, "missing after the restart");
    afterLoss->build(12, 2);
    expect(bridgespan::writeAtomic(path, bridgespan::save(*afterLoss, 73)), "saved after repair");
    const auto afterRepair = restart(*afterLoss, "a restart after repair keeps the rebuilt span");
    expect(afterRepair && afterRepair->state().phase == bridgespan::Phase::Rebuilt && afterRepair->state().generation == 2,
           "rebuilt, generation 2, after the second restart");
    expect(bridgespan::save(*afterLoss, 73) == *bridgespan::readFile(path), "the same ledger saves the same bytes");
    // A crash mid-write leaves a stray temporary file; the saved file still loads.
    if (std::FILE* tmp = std::fopen((path + ".tmp").c_str(), "wb"))
        std::fputs("BridgeSpan 1\nversion 1\nseed 73\nsite 1 2", tmp), std::fclose(tmp);
    restart(*afterLoss, "a stray half-written temporary file does not affect loading");
    std::remove((path + ".tmp").c_str());
    std::remove(path.c_str());
}

// Corrupt or foreign files are refused whole, each with its reason.
void corruptRefused()
{
    const Fixture x = fixture();
    if (!x.ok)
        return expect(false, "fixture");
    bridgespan::Ledger l(x.site);
    l.build(5, 1);
    l.damage(9, bridgespan::Cause::Flood);
    l.build(15, 2);
    const std::string good = bridgespan::save(l, 73);
    std::string why;
    expect(bridgespan::load(good, x.site, 73, &why).has_value(), "the good file loads");
    auto refused = [&](const std::string& text, const bridgespan::Site& site, uint64_t seed, const char* reason, const char* what) {
        why.clear();
        const bool no = !bridgespan::load(text, site, seed, &why);
        expect(no && why.find(reason) != std::string::npos, what);
        if (!no || why.find(reason) == std::string::npos)
            std::printf("  got: %s\n", why.c_str());
    };
    refused(good.substr(0, good.size() / 2), x.site, 73, "truncated", "a truncated file is refused");
    refused(good.substr(0, good.size() - 1), x.site, 73, "end line", "a file missing its last byte is refused");
    std::string altered = good;
    altered[altered.find("event 2 9") + 8] = '8';
    refused(altered, x.site, 73, "checksum", "an altered file is refused");
    refused(good, x.site, 74, "seed", "a file for another seed is refused");
    // Re-sealed bodies: well-formed files whose content is wrong.
    auto body = [&](std::string text) { return text.substr(0, text.rfind("end ")); };
    auto reseal = [&](std::string b) { return bridgespan::detail::sealText(b); };
    std::string other = body(good);
    other.replace(other.find("version 1"), 9, "version 9");
    refused(reseal(other), x.site, 73, "geometry version", "a file from another geometry version is refused");
    other = body(good);
    other.replace(0, 12, "BridgeSpan 7");
    refused(reseal(other), x.site, 73, "format", "a file in another format is refused");
    std::string ordered = body(good);
    ordered.replace(ordered.find("event 3 15"), 10, "event 5 15");
    refused(reseal(ordered), x.site, 73, "out of order", "a gap in the sequence is refused");
    std::string dup = body(good);
    dup.replace(dup.find("event 2 9 damage flood 0"), 24, "event 2 9 build rider 0");
    refused(reseal(dup), x.site, 73, "duplicate", "a recorded duplicate build is refused");
    refused(reseal(body(good) + "event 4 20 explode rider 1\n"), x.site, 73, "unknown action", "an unknown action is refused");
    // The channel moved: the site found now differs from the saved one.
    bridgespan::Design moved;
    moved.downstream = 360;
    const Fixture y = fixture(73, moved);
    expect(y.ok, "the moved site is found");
    if (y.ok)
        refused(good, y.site, 73, "no longer matches", "a saved site that no longer matches the channel is refused");
    refused("", x.site, 73, "truncated", "an empty file is refused");
}

// Sites that cannot hold a bridge are refused with a reason.
void badSitesRefused()
{
    const genfield::Field f = testField();
    const stream::Built b = stream::build(f, stream::authored(f));
    auto refused = [&](bridgespan::Design d, const char* what) {
        const auto l = bridgespan::locate(b.field, *b.ground, d);
        expect(!l.ok(), what);
    };
    bridgespan::Design d;
    d.downstream = 0; // On the ford itself.
    refused(d, "a bridge on the ford's trail is refused (it would cut the return path)");
    d = {};
    d.downstream = 2000;
    refused(d, "a site past the pond is refused");
    d = {};
    d.deckWidth = 200;
    refused(d, "a deck too narrow for two horses is refused");
    d = {};
    d.rampSlope = 0.5;
    refused(d, "a ramp steeper than 0.3 is refused");
    d = {};
    d.downstream = -400; // Upstream, where the raised route runs beside the channel.
    refused(d, "a site whose approaches cross the raised route is refused");
}

void packRoundTrip()
{
    const Fixture x = fixture();
    if (!x.ok)
        return expect(false, "fixture");
    const auto v = x.site.pack();
    const auto back = bridgespan::unpack(v.data(), v.size());
    expect(back && *back == x.site, "a packed site unpacks to the same site, id included");
    auto bad = v;
    bad[2] = bad[3] = 5; // Not a unit axis.
    expect(!bridgespan::unpack(bad.data(), bad.size()), "a malformed site is refused");
    expect(!bridgespan::unpack(v.data(), v.size() - 1), "a short site is refused");
}

} // namespace

int main()
{
    siteAndKit();
    physicalApartFromCosmetic();
    boxesMatchSurface();
    duplicateBuildRejected();
    replayIsDeterministic();
    reloadBringsNothingStale();
    abutmentOrder();
    approachesSmooth();
    survivesRestart();
    corruptRefused();
    badSitesRefused();
    packRoundTrip();
    if (failures)
    {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("all bridge span checks passed\n");
    return 0;
}
