// Offline tests for succession. They call the same succession::Grower the Unreal adapter runs, and
// stream tiles through GroundStreaming's own Streamer and edit record for the reload test.
// Build and run with Tools/Succession/build.sh. Each test names the bug it would catch.
#include "Features/Succession/Succession.h"
#include <cstdio>
#include <fstream>
#include <set>

namespace
{
int failures = 0;

void expect(bool ok, const char* what)
{
    if (!ok)
    {
        std::printf("  FAILED: %s\n", what);
        ++failures;
    }
}

genfield::Field fieldOf(int px, int py)
{
    genfield::Field f;
    f.layout.patchesX = px, f.layout.patchesY = py;
    return f;
}

succession::Ledger ledgerAt(uint32_t season)
{
    succession::Ledger l;
    l.seed = 73;
    l.season = season;
    return l;
}

std::vector<succession::PatchLife> growAll(succession::Grower& g)
{
    std::vector<succession::PatchLife> out;
    const genfield::Layout& l = g.field().layout;
    for (int64_t y = 0; y < l.patchesY; ++y)
        for (int64_t x = 0; x < l.patchesX; ++x)
            out.push_back(g.grow({x, y}));
    return out;
}

std::map<uint64_t, succession::Cover> coverById(const succession::PatchLife& life)
{
    std::map<uint64_t, succession::Cover> out;
    for (const auto& c : life.cover)
        out.emplace(c.id, c);
    return out;
}

void disturbAt(succession::Ledger& l, uint32_t season, succession::Disturb kind, double x, double y, double radius, double intensity, double heading = 0)
{
    const uint32_t now = l.season;
    l.season = season;
    succession::Disturbance d;
    d.kind = kind, d.x = x, d.y = y, d.radius = radius, d.intensity = intensity, d.heading = heading;
    expect(l.disturb(d).empty(), "a valid disturbance is recorded");
    l.season = now;
}

// Catches: a sibling's family or biome that cannot be registered, or a registry digest that
// ignores a change (peers with different families would then agree on a digest).
void registryTakesSiblingFamiliesAndBiomes()
{
    std::puts("registry: stock is valid, siblings can add families and biomes, the digest sees changes");
    succession::Registry r = succession::stock();
    expect(r.validate().empty(), "the stock registry validates");
    expect(r.families.size() == 12 && r.biomes.size() == 6, "12 stock families and 6 stock biomes");
    const uint64_t before = r.digest();
    succession::Family palm;
    palm.name = "DatePalm", palm.group = succession::Group::Broadleaf, palm.crown = succession::CrownForm::Spreading;
    palm.height = 1200, palm.wetOptimum = 0.3, palm.drought = 0.9;
    r.addFamily(palm);
    succession::Biome oasis{"Oasis", "B07", succession::prairiePreset(), {{"DatePalm", 1}}, 0.35, 0.62, 0.8, 2, -1, 2};
    oasis.preset.name = "Oasis";
    r.addBiome(oasis);
    expect(r.validate().empty(), "a sibling family and biome validate");
    expect(r.biomes.back().name == "MixedForest", "the fallback biome stays last");
    expect(r.digest() != before, "adding a family changes the digest");
    succession::Habitat hot;
    hot.moisture = 0.5, hot.warmth = 0.9;
    succession::Grower g(fieldOf(1, 1), r, succession::Settings{}, ledgerAt(0));
    expect(g.error().empty(), "a grower accepts the extended registry");
    expect(g.classify(hot) == r.biomeIndex("Oasis"), "the sibling's biome is selected by its window");
    succession::Registry broken = succession::stock();
    broken.biomes[0].families = {{"NoSuchTree", 1}};
    expect(!broken.validate().empty(), "a biome naming an unknown family is refused");
}

// Catches: lineage traits that vary with habitat (family resemblance lost), or growth that ignores
// habitat (wet bank and dry slope trees identical).
void relatedTreesKeepResemblance()
{
    std::puts("lineage: related trees on a wet bank and a dry slope share traits but not growth");
    const succession::Registry r = succession::stock();
    succession::Grower g(fieldOf(1, 1), r, succession::Settings{}, ledgerAt(0));
    const uint64_t lineage = g.lineageAt(1500, 600, r.biomeIndex("MixedForest"));
    for (const char* name : {"OakLike", "Fir", "WillowLike"})
    {
        const succession::Family& f = r.families[size_t(r.family(name))];
        const auto t = g.traits(lineage, f);
        const auto bank = succession::grow(f, t.crownRatio, 0.85, 0.8, 0.02, 0.9, 200, false);
        const auto slope = succession::grow(f, t.crownRatio, 0.25, 0.3, 0.12, 0.45, 200, false);
        expect(std::abs(bank.height - slope.height) > 0.15 * std::max(bank.height, slope.height), "height answers to habitat");
        expect(bank.crownBase / bank.height < slope.crownBase / slope.height, "shade prunes the lower boughs higher");
        expect(bank.understorey != slope.understorey, "the understorey differs between bank and slope");
    }
    // On a field: two patches of one mixed forest, one stand spanning a wet and a dry band.
    succession::Settings s;
    s.standSize = 4800;
    s.fieldWeight = 0.3;
    s.bands = {{0, 1000, 0.56, 0.45, 0.2}, {1000, 2000, 0.42, 0.45, 0.2}};
    s.overrides.clear();
    succession::Grower field(fieldOf(2, 1), r, s, ledgerAt(4));
    std::vector<succession::Tree> trees;
    for (const auto& life : growAll(field))
    {
        expect(life.ok() && r.biomes[size_t(life.founding)].name == "MixedForest", "both bands found a mixed forest");
        for (const auto& t : life.trees)
            if (!t.deadwoodSite && succession::living(t.stage) && t.stage >= succession::Stage::Adult)
                trees.push_back(t);
    }
    bool compared = false;
    for (const auto& a : trees)
        for (const auto& b : trees)
            if (a.lineage == b.lineage && a.moisture - b.moisture > 0.08)
            {
                compared = true;
                expect(a.family == b.family && a.crown == b.crown && a.trunk == b.trunk && a.tiers == b.tiers && a.branchAngle == b.branchAngle,
                       "one lineage shares family, crown, trunk, tiers and branch angle");
                expect(a.growth != b.growth, "wet and dry members grow differently");
            }
    expect(compared, "the field holds a lineage spanning the wet and dry bands");
}

// Catches: a biome label that follows short weather, and a long-term change that rerolls placement.
void shortWeatherCannotRelabel()
{
    std::puts("climate: a dry season never relabels a biome; a long drought does, without moving a site");
    const genfield::Field f = fieldOf(6, 1);
    succession::Ledger brief = ledgerAt(12);
    brief.addSpell({4, 5, -0.6, 0.1});
    succession::Grower g(f, succession::stock(), succession::route(), brief);
    for (int64_t x = 0; x < 6; ++x)
        for (uint32_t s = 0; s <= 12; ++s)
            expect(g.biomeAt({x, 0}, s) == g.foundingBiome({x, 0}), "one dry season leaves every label");
    const auto names = [&](succession::Grower& gr) {
        std::vector<std::string> out;
        for (int64_t x = 0; x < 6; ++x)
            out.push_back(gr.registry().biomes[size_t(gr.foundingBiome({x, 0}))].name);
        return out;
    };
    expect(names(g) == std::vector<std::string>{"Clearing", "MixedForest", "Prairie", "Mediterranean", "Marsh", "Riverside"},
           "the route crosses meadow, woodland, grassland, scrub, wetland and riverside");
    succession::Ledger longDry = ledgerAt(80);
    longDry.addSpell({4, 80, -0.35, 0});
    succession::Grower dry(f, succession::stock(), succession::route(), longDry);
    const int prairie = dry.registry().biomeIndex("Prairie");
    expect(dry.biomeAt({1, 0}, 80) == prairie, "twenty years of drought turn the woodland's label to prairie");
    expect(dry.foundingBiome({1, 0}) == g.foundingBiome({1, 0}), "the founding biome stays");
    const succession::PatchLife wet = g.grow({1, 0}), parched = dry.grow({1, 0});
    std::set<uint64_t> sitesWet, sitesDry;
    for (const auto& t : wet.trees)
        sitesWet.insert(t.site);
    for (const auto& t : parched.trees)
        sitesDry.insert(t.site);
    const biome::PatchPlan& a = g.founding({1, 0});
    const biome::PatchPlan& b = dry.founding({1, 0});
    expect(a.batches == b.batches && a.solids == b.solids, "placement is the founding plan whatever the climate since");
    for (uint64_t site : sitesDry)
        expect(sitesWet.count(site) || parched.findTree(site) == nullptr, "no tree site appears that placement did not plan");
}

// Catches: results that depend on which patch was grown first, or on reusing a grower.
void orderNeverChangesAPatch()
{
    std::puts("identity: patches grown in any order, by any grower, are identical");
    const genfield::Field f = fieldOf(3, 2);
    succession::Ledger l = ledgerAt(30);
    l.addSpell({10, 16, -0.4, 0});
    disturbAt(l, 20, succession::Disturb::Windthrow, 2500, 600, 600, 1, 80);
    disturbAt(l, 25, succession::Disturb::Burn, 1500, 1500, 500, 0.8);
    succession::Grower forward(f, succession::stock(), succession::route(), l);
    succession::Grower backward(f, succession::stock(), succession::route(), l);
    std::vector<uint64_t> a, b(6);
    for (int64_t y = 0; y < 2; ++y)
        for (int64_t x = 0; x < 3; ++x)
            a.push_back(forward.grow({x, y}).digest());
    for (int64_t y = 1; y >= 0; --y)
        for (int64_t x = 2; x >= 0; --x)
            b[size_t(y * 3 + x)] = backward.grow({x, y}).digest();
    expect(a == b, "forward and backward orders agree");
    for (int64_t x = 0; x < 3; ++x)
    {
        succession::Grower alone(f, succession::stock(), succession::route(), l);
        expect(alone.grow({x, 1}).digest() == a[size_t(3 + x)], "a fresh grower agrees with a reused one");
    }
    expect(forward.grow({1, 0}).digest() == a[1], "growing again gives the same patch");
}

// Catches: logs or snags placed on the trail, solids overlapping across a biome join, or cover left
// inside a solid (a horse would clip grass through a log).
void solidsKeepTrailsClear()
{
    std::puts("routes: every solid keeps the trail clear and no two solids overlap, across biome joins");
    const genfield::Field f = fieldOf(6, 1);
    succession::Ledger l = ledgerAt(24);
    disturbAt(l, 10, succession::Disturb::Windthrow, 2500, 600, 900, 1, 90);
    disturbAt(l, 12, succession::Disturb::Windthrow, 4400, 600, 900, 1, 270);
    disturbAt(l, 20, succession::Disturb::Burn, 4500, 600, 600, 0.9);
    succession::Grower g(f, succession::stock(), succession::route(), l);
    std::vector<biome::Solid> all;
    std::vector<succession::Cover> cover;
    size_t logs = 0;
    for (const auto& life : growAll(g))
    {
        all.insert(all.end(), life.solids.begin(), life.solids.end());
        cover.insert(cover.end(), life.cover.begin(), life.cover.end());
        logs += life.logs + life.stumpsForLogs;
    }
    expect(logs > 0, "the gale left fallen trees to check");
    const woods::Preset wp = biome::woodsPreset(succession::mixedForestPreset());
    for (size_t i = 0; i < all.size(); ++i)
    {
        const biome::Solid& s = all[i];
        if (s.layer == biome::Trees || s.layer == biome::Deadwood)
        {
            const double reach = s.footprint.box ? s.footprint.halfLength : 0;
            const double a = s.footprint.yaw * 3.14159265358979 / 180;
            for (int k = -2; k <= 2; ++k)
                expect(woods::detail::clearOfRoutes(f, wp, s.footprint.x + std::cos(a) * reach * k / 2, s.footprint.y + std::sin(a) * reach * k / 2, 0),
                       "a trunk, snag or log keeps off the trail and the keep-out");
        }
        for (size_t j = i + 1; j < all.size(); ++j)
            expect(!biome::detail::overlaps(s.footprint, all[j].footprint, 0) || s.id == all[j].id, "no two solids overlap");
    }
    size_t inside = 0;
    for (const auto& c : cover)
        for (const auto& s : all)
            inside += biome::detail::distance(s.footprint, c.x, c.y) < biome::detail::kCoverClearance;
    expect(inside == 0, "no ground cover grows inside a solid");
    std::set<uint64_t> ids;
    for (const auto& s : all)
        expect(ids.insert(s.id).second, "solid ids are unique: they name collision components");
}

// Catches: decay that skips stages, snags that never fall, gaps that never recruit, or recruits
// that reuse the dead tree's id.
void decayAndRegrowth()
{
    std::puts("decay: felled trees rot to logs and stumps, then bare soil, then recruits with new ids");
    const genfield::Field f = fieldOf(6, 1);
    auto at = [&](uint32_t season) {
        succession::Ledger l = ledgerAt(season);
        disturbAt(l, 6, succession::Disturb::Windthrow, 2500, 600, 900, 1, 90);
        disturbAt(l, 6, succession::Disturb::Burn, 4500, 600, 700, 0.9);
        return l;
    };
    succession::Grower before(f, succession::stock(), succession::route(), at(5));
    succession::Grower felled(f, succession::stock(), succession::route(), at(8));
    succession::Grower rotted(f, succession::stock(), succession::route(), at(40));
    succession::Grower regrown(f, succession::stock(), succession::route(), at(90));
    const auto woodBefore = before.grow({1, 0}), woodFelled = felled.grow({1, 0}), woodRotted = rotted.grow({1, 0}), woodRegrown = regrown.grow({1, 0});
    size_t adults = 0;
    for (const auto& t : woodBefore.trees)
        adults += !t.deadwoodSite && (t.stage == succession::Stage::Adult || t.stage == succession::Stage::OldCrown);
    expect(adults > 0, "the wood has adults before the gale");
    expect(woodFelled.count(succession::Stage::RottingLog) >= adults, "every adult lies as a log (or a stump where a log would block a route)");
    for (const auto& t : woodFelled.trees)
        if (t.stage == succession::Stage::RottingLog && !t.deadwoodSite)
        {
            expect(t.rootsShown && t.roots == succession::RootForm::RootBall, "an uprooted tree shows its root ball");
            expect(woodBefore.findTree(t.id) != nullptr, "a fallen tree keeps the standing tree's id");
        }
    expect(woodRotted.count(succession::Stage::NurseStump) > 0, "logs end as nurse stumps");
    bool fungus = false;
    for (const auto& t : woodFelled.trees)
        fungus |= t.fungus != succession::Fungus::None;
    expect(fungus, "rotting wood carries fungus");
    size_t recruits = 0;
    for (const auto& t : woodRegrown.trees)
        if (t.generation > 0)
        {
            ++recruits;
            expect(woodBefore.findTree(t.id) == nullptr, "a recruit has a new id");
        }
    expect(recruits > 0, "the gap recruits a new generation");
    // Fire in the scrub: resprouters come back from the base with their id; others char.
    // The clustered grove on seed 81 puts living trees inside the burn radius.
    auto scrub = [&](uint32_t season) {
        auto field = f;
        auto ledger = at(season);
        field.seed = ledger.seed = 81;
        succession::Grower grower(field, succession::stock(), succession::route(), ledger);
        return grower.grow({3, 0});
    };
    const auto scrubBefore = scrub(5), scrubAfter = scrub(8);
    size_t standing = 0;
    for (const auto& t : scrubBefore.trees)
        standing += !t.deadwoodSite && succession::living(t.stage);
    expect(standing > 0, "the scrub has living trees before the fire");
    size_t charred = 0, resprouts = 0;
    for (const auto& t : scrubAfter.trees)
    {
        charred += t.stage == succession::Stage::CharredSnag;
        if (t.stage == succession::Stage::Resprout)
        {
            ++resprouts;
            expect(scrubBefore.findTree(t.id) != nullptr, "a resprout is the same plant");
        }
    }
    expect(charred + resprouts > 0, "the burn chars or resprouts the trees it reaches");
}

// Catches: grazing that is not recorded, a second bite on the same spot, bites off the meadow or on
// the trail accepted, or an eaten plant that comes back.
void grazingIsAuthoritative()
{
    std::puts("grazing: accepted on the meadow, refused twice, on the trail and outside; the eaten plant stays gone");
    const genfield::Field f = fieldOf(6, 1);
    succession::Ledger l = ledgerAt(5); // Season 5 is summer: flowers show.
    succession::Grower g(f, succession::stock(), succession::route(), l);
    // A spot in the meadow away from the path.
    const double x = 1600, y = 900;
    const succession::GrazeResult bite = g.graze(x, y);
    expect(bite.accepted, "a bite on the meadow is accepted");
    expect(bite.eaten != 0, "a summer meadow bite eats a flower clump");
    expect(succession::Grower::applyGraze(l, bite).empty(), "the ledger records the bite");
    expect(l.disturbances.size() == 1 && l.removals.size() == 1, "one graze and one removal");
    succession::Grower after(f, succession::stock(), succession::route(), l);
    const succession::GrazeResult again = after.graze(x + 30, y);
    expect(!again.accepted && again.reason == "already grazed here this season", "a second bite on the spot is refused");
    expect(succession::Grower::applyGraze(l, bite) != "", "replaying the same bite cannot remove the plant twice");
    const double pathY = f.layout.originY + genfield::detail::pathCentre(f.layout, 600);
    expect(!after.graze(f.layout.originX + 600, pathY).accepted, "a bite on the trail is refused");
    expect(!after.graze(-500, -500).accepted, "a bite outside the living surface is refused");
    expect(after.grow({0, 0}).findCover(bite.eaten) == nullptr, "the eaten plant is gone");
    l.advance(40);
    succession::Grower later(f, succession::stock(), succession::route(), l);
    expect(later.grow({0, 0}).findCover(bite.eaten) == nullptr, "and stays gone forty seasons later");
    // Grass near the bite was cropped, then recovers.
    const auto cropped = after.grow({0, 0});
    size_t grazed = 0;
    for (const auto& c : cropped.cover)
        grazed += c.grazed;
    expect(grazed > 0, "the bite crops the grass around it");
    size_t stillGrazed = 0;
    for (const auto& c : later.grow({0, 0}).cover)
        stillGrazed += c.grazed;
    expect(stillGrazed == 0, "cropped grass recovers");
}

// Catches: ledgers that do not round-trip, partial loads, and a crash between the two writes
// losing the history (the ledger is the record; a stale removed-plant file is only reported).
void ledgerSavesWhole()
{
    std::puts("persistence: the ledger and GroundStreaming's edit file round-trip; bad files are refused whole");
    succession::Ledger l = ledgerAt(9);
    l.addSpell({2, 6, -0.25, 0.05});
    disturbAt(l, 3, succession::Disturb::Graze, 1234.5, 678.25, 140, 0.6);
    disturbAt(l, 7, succession::Disturb::Flood, 5500.125, 600, 800, 0.7, 45);
    l.season = 7;
    l.remove(0x0123456789abcdefull, {0, 0});
    l.season = 9;
    l.remove(0xfedcba9876543210ull, {2, 0});
    const std::string text = succession::saveLedger(l), removed = succession::saveRemoved(l);
    expect(text == succession::saveLedger(l), "the same ledger gives the same bytes");
    std::string why;
    const auto back = succession::loadLedger(text, removed, 73, &why);
    expect(back && *back == l, "the ledger round-trips exactly");
    expect(back && back->digest() == l.digest(), "and so does its digest");
    expect(!succession::loadLedger(text.substr(0, text.size() - 5), removed, 73), "a truncated ledger is refused");
    std::string altered = text;
    altered[altered.find("season 9")] = 'S';
    expect(!succession::loadLedger(altered, removed, 73), "an altered ledger is refused");
    expect(!succession::loadLedger(text, removed, 74), "another seed's ledger is refused");
    succession::Ledger fewer = l;
    fewer.removed = streaming::EditRecord{};
    fewer.removed.remove({0, 0}, 0x0123456789abcdefull);
    std::string note;
    const auto stale = succession::loadLedger(text, succession::saveRemoved(fewer), 73, &why, &note);
    expect(stale && *stale == l, "a stale removed-plant file cannot lose the ledger's history");
    expect(note == "the removed-plant file lists different plants from the ledger", "but is reported for rewriting");
    const auto lost = succession::loadLedger(text, "", 73, &why, &note);
    expect(lost && *lost == l && note.find("was refused") != std::string::npos, "a missing removed-plant file is reported too");
    succession::loadLedger(text, removed, 73, &why, &note);
    expect(note.empty(), "a matching removed-plant file reports nothing");
    succession::Ledger full = ledgerAt(0);
    succession::Disturbance d;
    for (size_t i = 0; i < succession::kMaxDisturbances; ++i)
        full.disturb(d);
    expect(!full.disturb(d).empty(), "a full ledger refuses another disturbance");
    d.radius = -1;
    expect(!ledgerAt(0).disturb(d).empty(), "a negative radius is refused");
    expect(!ledgerAt(0).advance(succession::kMaxSeason + 1).empty(), "history beyond the limit is refused");
}

// The acceptance test for #37 with #72: advance one meadow through drought and recovery, save it,
// restart, stream it out and back through GroundStreaming, and compare.
// Catches: survivors that change id, dead or eaten plants that return after a reload or a tile
// eviction, and shelter or cover that differ across the join depending on build order.
void meadowDroughtRecoveryReload()
{
    std::puts("reload: a meadow through drought and recovery keeps survivors' ids and its losses across a restart and tile streaming");
    const genfield::Field f = fieldOf(6, 1);
    const succession::Settings settings = succession::route();
    const genfield::PatchId meadow{0, 0};
    succession::Ledger l = ledgerAt(9);
    const auto lifeAt = [&](const succession::Ledger& led) {
        succession::Grower g(f, succession::stock(), settings, led);
        return g.grow(meadow);
    };
    const succession::PatchLife green = lifeAt(l);
    expect(green.ok() && green.cover.size() > 500, "the meadow is grassy before the drought");
    // Two dry years.
    l.addSpell({9, 17, -0.4, 0.05});
    l.season = 16; // The last dry season.
    const succession::PatchLife parched = lifeAt(l);
    const auto before = coverById(green), dry = coverById(parched);
    size_t survivors = 0, lost = 0;
    for (const auto& [id, c] : dry)
    {
        const auto it = before.find(id);
        expect(it != before.end(), "every plant alive after the drought was alive before it (no new ids during drought)");
        if (it != before.end())
        {
            ++survivors;
            expect(it->second.x == c.x && it->second.y == c.y && it->second.site == c.site, "a survivor keeps its place and site");
        }
    }
    for (const auto& [id, c] : before)
        lost += !dry.count(id);
    expect(survivors > 0 && lost > 0, "the drought leaves survivors and losses");
    expect(parched.lost >= lost, "the patch counts its losses");
    size_t dried = 0;
    for (const auto& c : parched.cover)
        dried += c.dry || c.kind == succession::CoverKind::DryStalks;
    expect(dried > parched.cover.size() / 2, "the drought dries most of what survives");
    // A horse grazes during the drought: the server records it.
    {
        succession::Grower g(f, succession::stock(), settings, l);
        const succession::GrazeResult bite = g.graze(1600, 900);
        expect(bite.accepted, "the parched meadow can still be grazed");
        expect(succession::Grower::applyGraze(l, bite).empty(), "the graze is recorded");
    }
    // Recovery. In the first green spring a horse eats a flower: the reload must keep it gone.
    l.advance(5);
    {
        succession::Grower g(f, succession::stock(), settings, l);
        const succession::PatchLife spring = g.grow(meadow);
        succession::GrazeResult bite;
        for (const succession::Cover& c : spring.cover)
            if (c.layer == biome::Flowers && c.showing && !bite.eaten && std::abs(c.x - 1600) > 300)
                bite = g.graze(c.x, c.y);
        expect(bite.accepted && bite.eaten != 0, "a flowering meadow can be grazed, flower and all");
        expect(succession::Grower::applyGraze(l, bite).empty(), "the bite is recorded");
    }
    l.advance(15);
    succession::Grower recovered(f, succession::stock(), settings, l);
    const succession::PatchLife green2 = recovered.grow(meadow);
    const auto after = coverById(green2);
    expect(green2.cover.size() > green.cover.size() * 8 / 10, "the meadow recovers most of its cover");
    size_t recruits = 0;
    for (const auto& [id, c] : before)
        if (!dry.count(id))
            expect(!after.count(id), "a plant lost to the drought never returns");
    for (const auto& [id, c] : after)
    {
        if (c.generation > 0)
            ++recruits, expect(!before.count(id), "a recruit has a new id");
        else
            expect(dry.count(id) == 1, "a first-generation plant now survived the drought");
    }
    expect(recruits > 0, "recolonisation brings new plants");
    expect(l.removals.size() == 1, "the bite removed one plant");
    for (const succession::Removal& r : l.removals)
        expect(!after.count(r.id), "the eaten plant stays gone");

    // What the server grew before it saved: every tile, from the grower that lived through it.
    std::map<std::pair<int64_t, int64_t>, uint64_t> expected;
    for (int64_t x = 0; x < 6; ++x)
        expected[{x, 0}] = recovered.grow({x, 0}).digest();
    // Save both files as the server does, restart, load.
    const std::string ledgerText = succession::saveLedger(l), removedText = succession::saveRemoved(l);
    {
        std::ofstream("build/succession-ledger-test.txt.tmp", std::ios::binary) << ledgerText;
        expect(std::rename("build/succession-ledger-test.txt.tmp", "build/succession-ledger-test.txt") == 0, "the ledger is written atomically");
    }
    std::ifstream file("build/succession-ledger-test.txt", std::ios::binary);
    const std::string read((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    std::string why;
    const auto loaded = succession::loadLedger(read, removedText, 73, &why);
    expect(loaded.has_value(), "the saved meadow loads");
    if (!loaded)
        return;
    expect(*loaded == l, "the restarted ledger is the saved one");

    // Stream the field through GroundStreaming: out to the far end (the meadow evicts) and back.
    streaming::Config config;
    config.bounded = true, config.bounds = {0, 0, 6, 1};
    config.radius = 1, config.margin = 0, config.maxResident = 4, config.visuals = false;
    streaming::Streamer stream(config, f);
    stream.edits().assign(loaded->removed.all());
    succession::Grower restarted(f, succession::stock(), settings, *loaded);
    std::map<std::pair<int64_t, int64_t>, int> applied;
    bool removalsTravel = true;
    const double y = f.layout.originY + 500;
    std::vector<double> route;
    for (double x = 1100; x <= 6900; x += 200)
        route.push_back(x);
    for (double x = 6900; x >= 1100; x -= 200)
        route.push_back(x);
    for (double x : route)
    {
        for (int i = 0; i < 50; ++i)
        {
            stream.update({{1, x, y, 0, 0}});
            for (const streaming::Job& j : stream.dispatch())
            {
                // The job carries GroundStreaming's copy of the removed ids for its tile, and the
                // restarted tile grows none of them.
                removalsTravel &= j.removed == l.removed.removed(j.key);
                const succession::PatchLife tile = restarted.grow({j.key.x, j.key.y});
                for (uint64_t id : j.removed)
                    removalsTravel &= !tile.findCover(id) && !tile.findTree(id);
                stream.complete(streaming::build(j));
            }
            for (const streaming::Apply& a : stream.apply())
                if (!a.retire && a.collision)
                {
                    const genfield::PatchId p{a.key.x, a.key.y};
                    const std::pair<int64_t, int64_t> k{p.x, p.y};
                    ++applied[k];
                    expect(restarted.grow(p).digest() == expected[k], "a streamed tile grows after a restart what the server grew before saving");
                }
            if (stream.stats().pending() == 0)
                break;
        }
    }
    expect(removalsTravel, "streaming jobs carry the removed ids and the restarted tiles grow none of them");
    expect(!l.removed.removed({0, 0}).empty(), "the meadow tile has a removed id to carry");
    expect(applied[{0, 0}] >= 2, "the meadow tile was evicted and streamed back");
    expect(applied.size() == 6, "every tile streamed");
    // Shelter and cover across the meadow-woodland join, in either order.
    succession::Grower ab(f, succession::stock(), settings, *loaded), ba(f, succession::stock(), settings, *loaded);
    const auto a0 = ab.grow({0, 0}), a1 = ab.grow({1, 0});
    const auto b1 = ba.grow({1, 0}), b0 = ba.grow({0, 0});
    expect(a0.digest() == b0.digest() && a1.digest() == b1.digest(), "both sides of the join agree in either order");
    expect(a0.shelter == b0.shelter && a1.shelter == b1.shelter, "shelter agrees across the join");
    expect(a0.cover == b0.cover && a1.cover == b1.cover, "ground cover agrees across the join");
    const double join = f.layout.originX + f.layout.patchSize;
    size_t nearJoin = 0;
    for (const auto* life : {&a0, &a1})
        for (const auto& c : life->cover)
            nearJoin += std::abs(c.x - join) < 100;
    expect(nearJoin > 20, "cover grows right up to the join from both sides");
}

// Catches: missing seasonal looks (P19) or drifting particles (P20) that ignore the season.
void seasonsChangeLooksOnly()
{
    std::puts("seasons: leaves, flowers and drifting particles follow the season without moving anything");
    const genfield::Field f = fieldOf(6, 1);
    std::map<int, succession::PatchLife> wood, meadowLife;
    for (uint32_t s : {8u, 9u, 10u, 11u})
    {
        succession::Grower g(f, succession::stock(), succession::route(), ledgerAt(s));
        wood[int(s % 4)] = g.grow({1, 0});
        meadowLife[int(s % 4)] = g.grow({0, 0});
    }
    auto leaves = [](const succession::PatchLife& life, succession::Leaf l) {
        size_t n = 0;
        for (const auto& t : life.trees)
            n += t.leaf == l;
        return n;
    };
    expect(leaves(wood[2], succession::Leaf::Autumn) > 0, "deciduous crowns turn in autumn");
    expect(leaves(wood[3], succession::Leaf::Bare) + leaves(wood[3], succession::Leaf::Frost) > 0, "winter strips or frosts them");
    auto drifts = [](const succession::PatchLife& life, succession::DriftKind k) {
        for (const auto& d : life.drift)
            if (d.kind == k && d.rate > 0)
                return true;
        return false;
    };
    expect(drifts(wood[2], succession::DriftKind::FallingLeaves), "leaves fall in autumn");
    expect(!drifts(wood[1], succession::DriftKind::FallingLeaves), "but not in summer");
    expect(drifts(meadowLife[0], succession::DriftKind::Pollen), "flowers shed pollen in spring");
    expect(!drifts(meadowLife[3], succession::DriftKind::Pollen), "but not in winter");
    expect(meadowLife[1].solids == meadowLife[3].solids && wood[0].solids == wood[2].solids, "seasons never move a solid");
    size_t pods = meadowLife[2].count(succession::CoverKind::SeedPod), showing = 0;
    for (const auto& c : meadowLife[3].cover)
        showing += c.layer == biome::Flowers && c.showing;
    expect(pods > 0 && showing == 0, "flowers set seed in autumn and rest in winter");
}
} // namespace

int main()
{
    registryTakesSiblingFamiliesAndBiomes();
    relatedTreesKeepResemblance();
    shortWeatherCannotRelabel();
    orderNeverChangesAPatch();
    solidsKeepTrailsClear();
    decayAndRegrowth();
    grazingIsAuthoritative();
    ledgerSavesWhole();
    meadowDroughtRecoveryReload();
    seasonsChangeLooksOnly();
    if (failures)
        return std::printf("%d succession checks failed\n", failures), 1;
    std::puts("succession tests passed");
}
