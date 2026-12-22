// Offline checks for StormScars.h. Tools/StormScars/build.sh builds and runs them; no engine needed.
// Each test names the bug it catches. The planet simulation (not this slice) trips -Wconversion.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wshadow"
#include "Features/PlanetGround/PlanetGround.h"
#include "Features/Succession/Succession.h"
#pragma GCC diagnostic pop
#include "Features/BridgeSpan/BridgeSpan.h"
#include "Features/StormScars/StormScars.h"
#include "Features/StormScars/StormScarsPlan.h"
#include <chrono>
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

using stormscars::Hazard;
using stormscars::Mark;

// The game's water fixture: seed 73, 3 x 2 patches, the authored stream and BridgeSpan's site.
struct Water
{
    stream::Built built;
    bridgespan::Site site;
    bridgespan::Design design;
    stormscars::Terrain terrain;
};

const Water& water()
{
    // Built once in place: the terrain points into the built field, so the fixture never moves.
    static Water w;
    if (!w.terrain.field)
    {
        genfield::Field f;
        f.layout.patchesX = 3, f.layout.patchesY = 2;
        w.built = stream::build(f, stream::authored(f));
        w.site = bridgespan::locate(w.built.field, *w.built.ground, w.design).site;
        w.terrain = stormscars::terrainFor(w.built.field, w.built.ground.get());
    }
    return w;
}

stormscars::BridgeView bridgeView(const bridgespan::Site& s, const bridgespan::State& st)
{
    const auto f = bridgespan::detail::frame(s);
    stormscars::BridgeView b;
    b.present = true, b.cx = f.cx, b.cy = f.cy, b.ax = f.ax, b.ay = f.ay;
    b.halfSpan = bridgespan::detail::cm(s.halfSpan), b.halfWidth = bridgespan::detail::cm(s.halfWidth), b.deckTop = bridgespan::detail::cm(s.deckTop);
    b.standing = st.standing(), b.debrisSeq = st.debrisSeq, b.generation = st.generation;
    return b;
}

stormscars::Terrain withBridge(const bridgespan::State& st)
{
    const Water& w = water();
    stormscars::Terrain t = w.terrain;
    t.bridge = bridgeView(w.site, st);
    t.keep = {stormscars::keepFor(t.bridge, bridgespan::detail::cm(w.site.runA), bridgespan::detail::cm(w.site.runB), w.design.approach)};
    return t;
}

stormscars::Ledger ledgerWith(const stormscars::Terrain& t, Hazard h, double intensity, uint64_t salt = 1)
{
    stormscars::Ledger l;
    const stormscars::Verdict v = l.propose(stormscars::site(t, h, intensity, l.seed, salt), t.field->layout);
    expect(v == stormscars::Verdict::Accepted, "a sited hazard is accepted");
    return l;
}

bool anyPhysicalIn(const std::vector<stormscars::Piece>& pieces, const stormscars::Keep& k)
{
    // Along the piece's long axis, ends and middle, widened by its half width.
    for (const stormscars::Piece& p : pieces)
        if (p.physical)
            for (double s : {-1.0, -0.5, 0.0, 0.5, 1.0})
            {
                const double a = stormscars::detail::rad(p.box.yaw);
                if (k.contains(p.box.x + genfield::dm::cos(a) * p.box.hx * s, p.box.y + genfield::dm::sin(a) * p.box.hx * s, p.box.hy))
                    return true;
            }
    return false;
}

// Catches: duplicate or overlapping events, events off the field, an unbounded ledger, and a
// history that could be reordered.
void ledgerRefusesBadProposals()
{
    std::puts("ledger: order, overlap, bounds and capacity");
    const stormscars::Terrain& t = water().terrain;
    stormscars::Ledger l;
    const genfield::Layout& lay = t.field->layout;
    const stormscars::Event fire = stormscars::makeEvent(Hazard::Fire, lay.originX + 500, lay.originY + 500, 400, 0, 1);
    expect(l.propose(fire, lay) == stormscars::Verdict::Accepted, "the first fire is accepted");
    expect(l.propose(fire, lay) == stormscars::Verdict::AlreadyActive, "a second fire on the burning ground is refused");
    expect(l.propose(stormscars::makeEvent(Hazard::Gale, lay.originX + 500, lay.originY + 500, 400, 0, 1), lay) == stormscars::Verdict::Accepted,
           "another kind of hazard on the same ground is accepted");
    expect(l.propose(stormscars::makeEvent(Hazard::Fire, lay.originX - 5000, lay.originY, 400, 0, 1), lay) == stormscars::Verdict::OutsideField,
           "a hazard off the field is refused");
    stormscars::Event tiny = fire;
    tiny.radius = 10;
    expect(l.propose(tiny, lay) == stormscars::Verdict::Malformed, "a 1 cm hazard is malformed");
    expect(l.events.size() == 2 && l.events[0].seq == 1 && l.events[1].seq == 2, "accepted events number 1, 2");
    l.advance(500);
    expect(l.propose(fire, lay) == stormscars::Verdict::Accepted, "once the first fire is out, the ground can burn again");
    expect(l.events.back().hour == 500, "an event takes the ledger's hour");
    while (l.events.size() < stormscars::kMaxEvents)
    {
        l.advance(500);
        l.propose(fire, lay);
    }
    l.advance(500);
    expect(l.propose(fire, lay) == stormscars::Verdict::Full, "a full ledger refuses more");
    stormscars::Ledger swapped = l;
    std::swap(swapped.events[3], swapped.events[4]);
    expect(!swapped.validate().empty(), "a reordered history is refused");
    stormscars::Ledger future = ledgerWith(t, Hazard::Fire, 1);
    future.events[0].hour = 9;
    expect(!future.validate().empty(), "an event after the ledger's hour is refused");
}

// Catches: a save that does not round-trip, and a damaged or foreign file loading as history.
void savedFileRoundTripsAndRefusesDamage()
{
    std::puts("file: round trip; damaged, cut, foreign or reordered files refused");
    const stormscars::Terrain& t = water().terrain;
    stormscars::Ledger l = ledgerWith(t, Hazard::Flood, 1);
    l.advance(3);
    l.propose(stormscars::site(t, Hazard::Fire, 0.7, l.seed, 2), t.field->layout);
    l.events[0].bridgeSeq = 2, l.events[0].vegetation = true;
    l.events[1].planetStep = 251, l.events[1].planetCell = 1201;
    const std::string text = stormscars::save(l);
    std::string why;
    const auto back = stormscars::load(text, 73, &why);
    expect(back && *back == l && back->digest() == l.digest(), "the saved ledger loads exactly");
    std::string altered = text;
    altered[altered.find("fire")] = 'w';
    expect(!stormscars::load(altered, 73), "an altered file is refused");
    expect(!stormscars::load(text.substr(0, text.size() / 2), 73, &why), "a truncated file is refused");
    expect(!stormscars::load(text, 74), "another seed's file is refused");
    stormscars::Ledger bad = l;
    std::swap(bad.events[0], bad.events[1]);
    expect(!stormscars::load(stormscars::save(bad), 73), "a reordered history is refused on load");
}

int fordState(const stormscars::Terrain& t, const stormscars::Ledger& l, uint32_t h)
{
    return int(stormscars::travel(t, l, h, stormscars::scars(t, l, h)).ford);
}

// Catches: a hazard that leaves no evidence, evidence that never heals, and travel that does not
// follow the water. One controlled region per event on the game's water fixture.
void eachHazardChangesTravel()
{
    std::puts("travel: every hazard in its own region changes a way across, then heals");
    const stormscars::Terrain t = withBridge({bridgespan::Phase::Intact, 1, 1, 0, 0, 1, 0});
    auto at = [&](const stormscars::Ledger& l, uint32_t h) { return stormscars::scars(t, l, h); };
    auto report = [&](const stormscars::Ledger& l, uint32_t h) { return stormscars::travel(t, l, h, at(l, h)); };

    // H01: high water closes the ford; the raised route stays dry; silt and debris after.
    const stormscars::Ledger flood = ledgerWith(t, Hazard::Flood, 1);
    expect(fordState(t, flood, 0) == int(stormscars::Ford::Open), "the ford is open before the flood");
    const stormscars::Travel peak = report(flood, 4);
    expect(peak.ford == stormscars::Ford::HighWater && peak.fordDepth > 35, "at the flood's peak the ford is too deep to wade");
    expect(peak.flooded > 5 && peak.raisedClear, "flood water covers the banks and the raised route stays dry");
    const auto after = at(flood, 14);
    expect(stormscars::count(after, Mark::FloodWater) == 0 && stormscars::count(after, Mark::SiltStain) > 0 && stormscars::count(after, Mark::DebrisLine) > 0,
           "after the flood: no water, a silt stain and a debris line");
    expect(fordState(t, flood, 14) == int(stormscars::Ford::Open), "the ford reopens when the water recedes");
    expect(at(flood, 200).empty(), "the stain heals");

    // H02: the drought exposes the bed and leaves the last waterline.
    const stormscars::Ledger drought = ledgerWith(t, Hazard::Drought, 1);
    const stormscars::Travel dry = report(drought, 40);
    expect(dry.ford == stormscars::Ford::ExposedBed && dry.exposedBed > 2, "in the drought the ford's bed is dry ground");
    expect(stormscars::count(at(drought, 40), Mark::Waterline) > 0, "the last waterline shows");
    expect(fordState(t, drought, 130) == int(stormscars::Ford::Open) && stormscars::count(at(drought, 130), Mark::Waterline) > 0,
           "the water returns and the waterline stays a while");

    // H03: the surge inundates from the field's edge and leaves wrack.
    const stormscars::Ledger surge = ledgerWith(t, Hazard::Surge, 1);
    expect(report(surge, 2).flooded > 5, "the surge inundates low ground");
    const auto wrack = at(surge, 10);
    expect(stormscars::count(wrack, Mark::SurgeWater) == 0 && stormscars::count(wrack, Mark::Wrack) + stormscars::count(wrack, Mark::WetGround) > 0,
           "after the surge: wrack and wet ground, no water");

    // H04: a strike scar that fades.
    const stormscars::Ledger strike = ledgerWith(t, Hazard::Lightning, 1);
    expect(stormscars::count(at(strike, 1), Mark::StrikeScar) > 0, "the strike leaves a scorched scar");
    expect(stormscars::count(at(strike, 150), Mark::StrikeScar) < stormscars::count(at(strike, 1), Mark::StrikeScar), "the scar fades");

    // H05/H06: fallen timber across the main trail; the raised route stays clear.
    for (Hazard wind : {Hazard::Gale, Hazard::Tornado})
    {
        const stormscars::Ledger l = ledgerWith(t, wind, 1);
        const stormscars::Travel r = report(l, 3);
        expect(r.timberOnTrail >= 1 && r.raisedClear, "wind drops timber on the main trail and never on the raised route");
        expect(report(l, 0).timberOnTrail == 0, "no timber before the wind");
        expect(report(l, 400).timberOnTrail == 0, "the trunk rots away in the end");
    }
    expect(stormscars::count(at(ledgerWith(t, Hazard::Tornado, 1), 3), Mark::TrackScar) > 0, "the tornado leaves a track");

    // H07/B20: burned ground stops at water and wet banks; pioneer grass recovers it.
    const stormscars::Ledger fire = ledgerWith(t, Hazard::Fire, 1);
    const auto burning = at(fire, 4);
    expect(report(fire, 4).burned > 3, "the fire burns ground");
    bool wetBurned = false;
    for (const stormscars::Piece& p : burning)
        wetBurned |= p.mark == Mark::Scorch && (t.designDepth(p.box.x, p.box.y) > -8 || t.at(p.box.x, p.box.y).wetness >= 0.95);
    expect(!wetBurned, "nothing burns in the water or on wet banks");
    expect(stormscars::count(at(fire, 20), Mark::Ash) > 0, "cooling ash after the fire");
    expect(stormscars::count(at(fire, 250), Mark::PioneerGrass) > 0, "pioneer grass returns to the burn");
    expect(at(fire, 500).empty(), "the burn heals");

    // B20: a landslide's scree on the ground, never on the raised route.
    const stormscars::Ledger slide = ledgerWith(t, Hazard::Landslide, 1);
    const auto scree = at(slide, 2);
    expect(stormscars::count(scree, Mark::Scree) > 0 && stormscars::count(scree, Mark::SlideScar) > 0, "the slide leaves scree and a bare scar");
    for (const stormscars::Piece& p : scree)
        if (p.physical)
            expect(p.box.z + p.box.hz - t.ground(p.box.x, p.box.y) < 45, "scree is low enough to jump");
    expect(report(slide, 2).raisedClear, "the raised route stays clear of scree");
}

// Catches: a lost bridge's kit surviving the repair, a kit from someone else's damage, and any
// physical scar in the bridge's deck, ramps or approaches.
void bridgeKitFollowsBridgeSpan()
{
    std::puts("bridge: the kit follows BridgeSpan's damage and repair; nothing physical on the crossing");
    const Water& w = water();
    bridgespan::Ledger bridge(w.site);
    bridge.build(10, 1);
    stormscars::Terrain t = withBridge(bridge.state());
    stormscars::Ledger l = ledgerWith(t, Hazard::Flood, 1);
    expect(stormscars::takesBridge(t, l.events[0]) == std::optional<bool>(true), "a full flood takes the span as a flood");
    expect(bridge.damage(20, bridgespan::Cause::Flood) == bridgespan::Verdict::Accepted, "BridgeSpan accepts the flood's damage");
    l.events[0].bridgeSeq = uint32_t(bridge.state().lastSeq);
    t = withBridge(bridge.state());
    const auto lost = stormscars::scars(t, l, 4);
    expect(stormscars::count(lost, Mark::BrokenDeckEnd) == 4 && stormscars::count(lost, Mark::SnappedPost) == 4, "broken deck ends and snapped posts while the span is lost");
    for (const stormscars::Piece& p : lost)
        if (p.mark == Mark::BrokenDeckEnd || p.mark == Mark::SnappedPost)
            expect(!p.physical, "the kit never collides");

    // Reload: both ledgers from their files, then a rider rebuilds.
    auto loaded = stormscars::load(stormscars::save(l), 73);
    auto bridgeBack = bridgespan::load(bridgespan::save(bridge, 73), w.site, 73);
    expect(loaded && bridgeBack, "both histories reload");
    t = withBridge(bridgeBack->state());
    expect(stormscars::count(stormscars::scars(t, *loaded, 5), Mark::BrokenDeckEnd) == 4, "the kit is back after the reload");
    expect(bridgeBack->build(30, 2) == bridgespan::Verdict::Accepted, "a rider rebuilds");
    t = withBridge(bridgeBack->state());
    for (uint32_t h : {5u, 12u, 100u})
    {
        const auto now = stormscars::scars(t, *loaded, h);
        expect(stormscars::count(now, Mark::BrokenDeckEnd) + stormscars::count(now, Mark::SnappedPost) + stormscars::count(now, Mark::CharredTimber) == 0,
               "no stale kit on the rebuilt crossing");
    }
    // A later test damage BridgeSpan holds is not this slice's: no kit for it.
    expect(bridgeBack->damage(40, bridgespan::Cause::Test) == bridgespan::Verdict::Accepted, "a test event takes the rebuilt span");
    t = withBridge(bridgeBack->state());
    expect(stormscars::count(stormscars::scars(t, *loaded, 6), Mark::BrokenDeckEnd) == 0, "no kit for damage this slice did not cause");

    // No physical scar in the keep-clear rectangle, for any hazard at any hour.
    t = withBridge(bridgeBack->state());
    for (uint8_t k = 0; k < uint8_t(Hazard::Count); ++k)
        for (uint64_t salt = 1; salt <= 4; ++salt)
        {
            stormscars::Ledger one;
            one.propose(stormscars::site(t, Hazard(k), 1, 73, salt), t.field->layout);
            for (uint32_t h : {0u, 1u, 2u, 4u, 8u, 30u, 200u})
                expect(!anyPhysicalIn(stormscars::scars(t, one, h), t.keep[0]), "no physical scar on the bridge's deck, ramps or approaches");
        }
}

// Catches: ids that reroll when history grows, and peers that could disagree.
void scarsAreDeterministic()
{
    std::puts("determinism: same ledger, same scars; a later event never rerolls earlier ones");
    const stormscars::Terrain t = withBridge({});
    stormscars::Ledger l = ledgerWith(t, Hazard::Fire, 0.8);
    l.advance(5);
    const auto before = stormscars::scars(t, l, 5);
    {
        // An independent build of the same field and stream (another peer) places the same scars.
        genfield::Field f;
        f.layout.patchesX = 3, f.layout.patchesY = 2;
        const stream::Built again = stream::build(f, stream::authored(f));
        stormscars::Terrain t2 = stormscars::terrainFor(again.field, again.ground.get());
        t2.bridge = t.bridge, t2.keep = t.keep;
        expect(stormscars::digest(before) == stormscars::digest(stormscars::scars(t2, l, 5)), "another peer's build gives the same digest");
    }
    l.propose(stormscars::site(t, Hazard::Gale, 1, 73, 9), t.field->layout);
    const auto after = stormscars::scars(t, l, 5);
    std::set<uint64_t> ids;
    for (const stormscars::Piece& p : after)
        if (p.event == 1)
            ids.insert(p.id);
    bool kept = true;
    for (const stormscars::Piece& p : before)
        kept &= ids.count(p.id) == 1;
    expect(kept, "the fire's pieces keep their ids when a gale is added");
    std::set<uint64_t> unique;
    for (const stormscars::Piece& p : after)
        unique.insert(p.id);
    expect(unique.size() == after.size(), "every piece id is unique");
    expect(stormscars::digest(stormscars::scars(t, l, 6)) != stormscars::digest(after), "the next hour changes the scars");
}

// Catches: a cue that points the wrong way, a safe point inside the danger, and a lightning fork
// replayed to a late joiner.
void cuesPointAtDangerAndSafety()
{
    std::puts("danger: directional cues, a path to safety, no replayed flash");
    const stormscars::Terrain t = withBridge({bridgespan::Phase::Intact, 1, 1, 0, 0, 1, 0});
    for (uint8_t k = 0; k < uint8_t(Hazard::Count); ++k)
    {
        if (Hazard(k) == Hazard::Drought)
            continue;
        const stormscars::Ledger l = ledgerWith(t, Hazard(k), 1);
        const stormscars::Event& e = l.events[0];
        const double hour = stormscars::timing(e.kind).rise * 0.5 + 0.01;
        const double lx = e.cx() + 300, ly = e.cy() - 200;
        const uint64_t before = l.digest();
        const auto pieces = stormscars::scars(t, l, uint32_t(hour));
        for (double facing : {0.0, 90.0, 200.0})
        {
            const auto c = stormscars::cues(t, l, hour, lx, ly, facing, pieces);
            expect(c.size() == 1 && c[0].sound != stormscars::Sound::None, "an active hazard nearby gives one cue with a sound");
            if (c.empty())
                continue;
            const double toSource = stormscars::detail::deg(genfield::dm::atan2(c[0].y - ly, c[0].x - lx));
            expect(std::abs(stormscars::detail::wrap(c[0].relative - (toSource - facing))) < 0.01, "the cue's direction is the source's, from the rider's facing");
            expect(c[0].hasSafe && !stormscars::dangerous(t, l, hour, c[0].safeX, c[0].safeY), "a safe point outside the danger");
            expect(c[0].text.find(stormscars::directionWord(c[0].relative)) != std::string::npos, "the text names the direction");
        }
        expect(l.digest() == before, "cues never change the history");
    }
    // A flood's safe ground is dry at its peak.
    const stormscars::Ledger flood = ledgerWith(t, Hazard::Flood, 1);
    const auto c = stormscars::cues(t, flood, 4, t.stream->fordX(), t.stream->fordY(), 0, stormscars::scars(t, flood, 4));
    expect(!c.empty() && c[0].hasSafe && !stormscars::hazardWater(t, flood, 4, c[0].safeX, c[0].safeY).wet, "the way out of a flood leads to dry ground");
    // Lightning: the fork is a one-shot the adapter plays for a strike that arrives live; the
    // ongoing state a late joiner rebuilds never contains it, but does contain the scar.
    const stormscars::Ledger strike = ledgerWith(t, Hazard::Lightning, 1);
    expect(stormscars::strikeFork(t, strike.events[0]).size() == 9, "the fork reaches from the sky to the strike");
    for (double h : {0.0, 0.0005, 0.5})
        expect(stormscars::count(stormscars::effects(t, strike, h, 3), Mark::LightningFork) == 0, "no fork in the ongoing effects");
    expect(stormscars::count(stormscars::scars(t, strike, 0), Mark::StrikeScar) > 0, "the scar is there for a late joiner");
    const stormscars::Ledger burning = ledgerWith(t, Hazard::Fire, 1);
    expect(stormscars::count(stormscars::effects(t, burning, 1.5, 3), Mark::FireFront) > 0, "a fire front while it spreads");
    expect(stormscars::count(stormscars::effects(t, burning, 30, 3), Mark::FireFront) == 0, "nothing live once it has passed");
}

// Catches: hazards that do not reach the living surface, or burn the wrong trees.
void fireBurnsTheLivingSurface()
{
    std::puts("succession: a fire and a gale become the living surface's own disturbances");
    genfield::Field f;
    f.layout.patchesX = 6, f.layout.patchesY = 1;
    const stormscars::Terrain t = stormscars::terrainFor(f, nullptr);
    succession::Ledger base;
    base.seed = 73, base.season = 8;
    succession::Grower unburnt(f, succession::stock(), succession::route(), base);
    // The forest (patch 1) takes a gale; the fire is centred on the living tree farthest from it,
    // wherever the field grows trees.
    const double gx = f.layout.originX + 1500, gy = f.layout.originY + 500;
    double fx = 0, fy = 0, far_ = -1;
    for (int64_t x = 0; x < 6; ++x)
        for (const succession::Tree& tr : unburnt.grow({x, 0}).trees)
            if (succession::living(tr.stage) && genfield::dm::hypot(tr.x - gx, tr.y - gy) > far_)
                far_ = genfield::dm::hypot(tr.x - gx, tr.y - gy), fx = tr.x, fy = tr.y;
    expect(far_ > 1900, "a living tree well away from the gale to burn");
    const stormscars::Event fire = stormscars::makeEvent(Hazard::Fire, fx, fy, 700, 0, 1);
    const stormscars::Event gale = stormscars::makeEvent(Hazard::Gale, gx, gy, 1200, 90, 1);
    succession::Ledger hit = base;
    for (const stormscars::Event& e : {fire, gale})
        for (const stormscars::Vegetation& v : stormscars::vegetation(e))
        {
            succession::Disturbance d;
            d.kind = succession::Disturb(v.kind), d.x = v.x, d.y = v.y, d.radius = v.radius, d.intensity = v.intensity, d.heading = v.heading;
            expect(hit.disturb(d).empty(), "Succession records the disturbance");
        }
    expect(hit.disturbances.size() == 2 && hit.disturbances[0].kind == succession::Disturb::Burn && hit.disturbances[1].kind == succession::Disturb::Windthrow,
           "fire burns and wind throws");
    hit.advance(1);
    succession::Grower burnt(f, succession::stock(), succession::route(), hit);
    size_t charred = 0, thrown = 0, living = 0;
    for (int64_t x = 0; x < 6; ++x)
        for (const succession::Tree& tr : burnt.grow({x, 0}).trees)
        {
            charred += tr.cause == succession::Cause::Burn || tr.stage == succession::Stage::Resprout;
            thrown += tr.cause == succession::Cause::Windthrow;
            living += succession::living(tr.stage);
        }
    expect(charred > 0, "trees in the burn are charred or resprouting");
    std::printf("  burn: %zu charred or resprouting, %zu thrown, %zu living\n", charred, thrown, living);
    // Ground cover where the fire burned: gone after the fire, back 24 seasons on.
    auto coverInBurn = [&](succession::Grower& g) {
        size_t n = 0;
        for (int64_t x = 0; x < 6; ++x)
            for (const succession::Cover& c : g.grow({x, 0}).cover)
                n += genfield::dm::hypot(c.x - fire.cx(), c.y - fire.cy()) < 600;
        return n;
    };
    const size_t before = coverInBurn(unburnt), justAfter = coverInBurn(burnt);
    hit.advance(24);
    succession::Grower later(f, succession::stock(), succession::route(), hit);
    const size_t recovered = coverInBurn(later);
    std::printf("  cover in the burn: %zu before, %zu after the fire, %zu 24 seasons on\n", before, justAfter, recovered);
    expect(before >= 20 && justAfter < before, "the fire burns the ground cover");
    expect(recovered * 10 >= before * 9, "24 seasons on, the burn's cover is back");
}

// Catches: a planet event mapped to the wrong hazard, off the field, or differently on a rerun.
void planetEventsReachTheField()
{
    std::puts("planet: hazards near the anchor, read from the simulation");
    const auto start = std::chrono::steady_clock::now();
    const planetground::Snapshot snap = planetground::simulate(73, 4, 240);
    const planetground::Anchor a = planetground::temperate(snap);
    const int cell = snap.world->grid.nearest(planet::cube(a.face, a.u, a.v));
    planet::World one = *snap.world, two = *snap.world;
    const auto reports = stormscars::scanPlanet(one, cell, 240 + 800);
    const auto rerun = stormscars::scanPlanet(two, cell, 240 + 800);
    bool same = rerun.size() == reports.size();
    for (size_t i = 0; same && i < reports.size(); ++i)
        same = rerun[i].step == reports[i].step && rerun[i].cell == reports[i].cell && rerun[i].kind == reports[i].kind &&
               rerun[i].variant == reports[i].variant && rerun[i].intensity == reports[i].intensity;
    expect(same, "a rerun scans the same hazards, step by step");
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::printf("  cell %d: %zu hazards in 800 steps (%.0f ms with the snapshot)\n", cell, reports.size(), ms);
    const stormscars::Terrain& t = water().terrain;
    stormscars::Ledger l;
    for (const stormscars::Report& r : reports)
    {
        stormscars::Event e = stormscars::localize(r, t, 73);
        expect(e.origin == stormscars::Origin::Planet && e.planetStep == r.step, "a planet hazard keeps its step and origin");
        const uint32_t hour = uint32_t((r.step - 240) * 6);
        if (hour > l.hour)
            l.advance(hour - l.hour);
        const stormscars::Verdict v = l.propose(e, t.field->layout);
        expect(v == stormscars::Verdict::Accepted || v == stormscars::Verdict::AlreadyActive, "a planet hazard lands on the field");
    }
    // Catches: a restart replaying the simulation and recording its hazards (and their peaks) twice.
    expect(!l.events.empty(), "the anchor's hazards reach the ledger");
    for (const stormscars::Report& r : rerun)
        expect(stormscars::recorded(l, stormscars::localize(r, t, 73)), "a replayed planet hazard is already recorded");
    stormscars::Report fresh = reports.front();
    fresh.step += 1;
    expect(!stormscars::recorded(l, stormscars::localize(fresh, t, 73)), "a new planet hazard is not");
    // The mapping itself, on synthetic events.
    planet::World& w = one;
    const char* kinds[] = {"storm", "tornado", "hurricane", "fire", "tsunami", "quake", "eruption", "avalanche"};
    const Hazard first[] = {Hazard::Lightning, Hazard::Tornado, Hazard::Gale, Hazard::Fire, Hazard::Surge, Hazard::Landslide, Hazard::Landslide, Hazard::Landslide};
    for (size_t i = 0; i < 8; ++i)
    {
        const auto r = stormscars::fromPlanetEvent(w, {300, cell, kinds[i]});
        expect(!r.empty() && r[0].kind == first[i], "each planet hazard maps to its local hazard");
    }
    expect(stormscars::fromPlanetEvent(w, {300, cell, "build"}).empty(), "a rider's bridge edit is not a hazard");
}
} // namespace

// Catches: a probe script whose expectations the core itself does not meet on the fixture, so
// the engine probe could only fail (or be loosened until it passes for the wrong reason). This
// replays the probe's steps, with BridgeSpan's ledger applying each peak as the server does.
void probePlanHolds()
{
    std::puts("plan: the two-client probe's script holds in the core");
    const Water& w = water();
    bridgespan::Ledger bridge(w.site);
    bridge.build(1, 1);
    stormscars::Ledger l;
    l.seed = 73;
    const auto& steps = stormscars::plan::steps();
    for (size_t i = 0; i < steps.size(); ++i)
    {
        const stormscars::plan::Step& step = steps[i];
        if (step.rebuild)
            expect(bridge.build(100 + i, 2) == bridgespan::Verdict::Accepted, "a rider repairs the span");
        stormscars::Terrain t = withBridge(bridge.state());
        for (Hazard h : step.propose)
            expect(l.propose(stormscars::site(t, h, 1, l.seed, l.events.size() + 1), t.field->layout) == stormscars::Verdict::Accepted,
                   "each scripted hazard is accepted");
        l.advance(step.advance);
        // The server's peak pass: BridgeSpan damage once per hazard.
        for (stormscars::Event& e : l.events)
            if (e.bridgeSeq == 0 && l.hour >= e.hour + uint32_t(std::ceil(stormscars::timing(e.kind).rise)))
            {
                e.bridgeSeq = stormscars::kBridgeUntouched;
                if (const auto asFlood = stormscars::takesBridge(t, e))
                    if (bridge.damage(200 + e.seq, *asFlood ? bridgespan::Cause::Flood : bridgespan::Cause::Storm) == bridgespan::Verdict::Accepted)
                        e.bridgeSeq = uint32_t(bridge.state().lastSeq);
            }
        t = withBridge(bridge.state());
        const std::string why = stormscars::plan::judge(i, t, l, stormscars::scars(t, l, l.hour), !bridge.state().standing());
        if (!why.empty())
            std::printf("  step %zu (%s) at hour %u: %s\n", i, step.name, l.hour, why.c_str());
        expect(why.empty(), "every scripted step holds");
    }
}

// Catches: a gale, tornado or surge sited on a large field with a radius the ledger refuses.
void sitedRadiusFitsLargeField()
{
    genfield::Field f;
    f.layout.patchesX = 16, f.layout.patchesY = 16;
    const stormscars::Terrain t = stormscars::terrainFor(f, nullptr);
    for (uint8_t k = 0; k < uint8_t(Hazard::Count); ++k)
    {
        stormscars::Ledger l;
        const stormscars::Event e = stormscars::site(t, Hazard(k), 1, l.seed, 1);
        expect(e.r() <= stormscars::kMaxRadius, "a sited radius is at most 50 m");
        expect(l.propose(e, f.layout) == stormscars::Verdict::Accepted, "a hazard sited on a 16 x 16 field is accepted");
    }
}

// Catches: a scar key that misses a change in the pieces (a stale look on some peer), one that
// changes every hour after every scar has healed or for the peak bookkeeping (a rebuild per hour).
void scarKeyFollowsThePieces()
{
    const Water& w = water();
    const stormscars::Terrain& t = w.terrain;
    stormscars::Ledger l;
    l.propose(stormscars::site(t, Hazard::Flood, 1, l.seed, 1), t.field->layout);
    l.advance(3);
    l.propose(stormscars::site(t, Hazard::Fire, 1, l.seed, 2), t.field->layout);
    l.advance(2);
    l.propose(stormscars::site(t, Hazard::Lightning, 1, l.seed, 3), t.field->layout);
    l.propose(stormscars::site(t, Hazard::Gale, 1, l.seed, 4), t.field->layout);
    expect(l.events.size() == 4, "four hazards for the key check");
    int missed = 0, quiet = 0;
    uint64_t lastDigest = stormscars::digest(stormscars::scars(t, l, 0)), lastKey = stormscars::scarInputs(l, 0);
    for (uint32_t h = 1; h <= 440; ++h)
    {
        const uint64_t d = stormscars::digest(stormscars::scars(t, l, h)), k = stormscars::scarInputs(l, h);
        missed += d != lastDigest && k == lastKey;
        quiet += h > 420 && k != lastKey;
        lastDigest = d, lastKey = k;
    }
    expect(missed == 0, "every change in the pieces changes the scar key");
    expect(quiet == 0, "hours after every scar has healed keep the scar key");
    l.hour = 30;
    const uint64_t before = stormscars::scarInputs(l, 30);
    for (stormscars::Event& e : l.events)
        e.bridgeSeq = stormscars::kBridgeUntouched, e.vegetation = true;
    expect(stormscars::scarInputs(l, 30) == before, "the peak bookkeeping keeps the scar key");
    l.events[0].bridgeSeq = 2;
    expect(stormscars::scarInputs(l, 30) != before, "bridge damage the kit shows changes the scar key");
    l.events[0].bridgeSeq = 0;

    // Within one hour: a new hazard, or any field scars() reads on a showing one, moves the key.
    const uint64_t sameHour = stormscars::scarInputs(l, 30);
    const uint64_t sameDigest = stormscars::digest(stormscars::scars(t, l, 30));
    stormscars::Ledger more = l;
    more.propose(stormscars::site(t, Hazard::Lightning, 1, more.seed, 5), t.field->layout);
    expect(more.events.size() == l.events.size() + 1, "a same-hour strike is accepted");
    expect(stormscars::digest(stormscars::scars(t, more, 30)) != sameDigest, "a same-hour strike changes the pieces");
    expect(stormscars::scarInputs(more, 30) != sameHour, "a same-hour strike changes the scar key");
    size_t showing = l.events.size();
    for (size_t i = 0; i < l.events.size(); ++i)
    {
        const stormscars::Phase p = stormscars::momentAt(l.events[i], 30).phase;
        if (p != stormscars::Phase::Pending && p != stormscars::Phase::Healed)
            showing = i;
    }
    expect(showing < l.events.size(), "a hazard shows at hour 30");
    if (showing == l.events.size())
        return;
    auto moved = [&](auto change) {
        stormscars::Ledger c = l;
        change(c.events[showing]);
        return stormscars::scarInputs(c, 30) != sameHour;
    };
    expect(moved([](stormscars::Event& e) { e.x += 10; }), "x moves the scar key");
    expect(moved([](stormscars::Event& e) { e.y += 10; }), "y moves the scar key");
    expect(moved([](stormscars::Event& e) { e.radius += 10; }), "radius moves the scar key");
    expect(moved([](stormscars::Event& e) { e.intensity += 1; }), "intensity moves the scar key");
    expect(moved([](stormscars::Event& e) { e.heading += 1; }), "heading moves the scar key");
    expect(moved([](stormscars::Event& e) { e.variant = stormscars::Variant(uint8_t(e.variant) + 1); }), "variant moves the scar key");
}

// Catches: a restarted server staging its scenario again.
void scenarioStagesOnce()
{
    const Water& w = water();
    stormscars::Ledger l;
    l.propose(stormscars::site(w.terrain, Hazard::Flood, 1, l.seed, 1, stormscars::Variant::Plain, stormscars::Origin::Scenario), w.terrain.field->layout);
    l.propose(stormscars::site(w.terrain, Hazard::Gale, 1, l.seed, 2, stormscars::Variant::Plain, stormscars::Origin::Test), w.terrain.field->layout);
    const std::vector<Hazard> left = stormscars::scenarioLeft(l, {Hazard::Flood, Hazard::Gale, Hazard::Flood});
    expect(left == std::vector<Hazard>{Hazard::Gale, Hazard::Flood}, "a held scenario flood is not staged again; a test gale does not count");
    expect(stormscars::scenarioLeft(l, {Hazard::Flood}).empty(), "a fully staged scenario leaves nothing");
}

int main()
{
    ledgerRefusesBadProposals();
    savedFileRoundTripsAndRefusesDamage();
    eachHazardChangesTravel();
    bridgeKitFollowsBridgeSpan();
    scarsAreDeterministic();
    cuesPointAtDangerAndSafety();
    fireBurnsTheLivingSurface();
    planetEventsReachTheField();
    probePlanHolds();
    sitedRadiusFitsLargeField();
    scarKeyFollowsThePieces();
    scenarioStagesOnce();
    if (failures)
    {
        std::printf("%d failure(s)\n", failures);
        return 1;
    }
    std::puts("all StormScars checks passed");
    return 0;
}
