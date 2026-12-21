#pragma once

// Stream banks: cobbles along the waterline, slabs laid along the bank, ledges fitted to its slope,
// one split boulder on the far bank as a landmark seen from the ford, and the cover around them.
//
// This slice adds no shapes. Bank stones are RockCover's own pieces (rocks::Stone, its footprints,
// embedding and dressing), placed at stations along StreamFord's channel. Trees, understory,
// deadwood and ground cover come from a BiomeRecipes preset, planned with StreamFord's clearances,
// the safe spawns and every bank solid as overrides, so no log or trunk lands in the ford, on a
// landing, on a spawn or against a ledge. Every placement is a pure function of the field, the
// stream design and this preset, keyed by world station, so patches agree in any build order.
//
// Engine-independent: Tools/StreamBanks/build.sh tests it offline.

#include "Features/BiomeRecipes/BiomeRecipes.h"
#include "Features/GenerationField/DetMath.h"
#include "Features/GenerationField/Field.h"
#include "Features/RockCover/RockCover.h"
#include "Features/StreamFord/StreamFord.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

GENFIELD_EXACT_BEGIN

namespace banks
{

inline constexpr uint32_t kVersion = 1;
inline constexpr uint32_t kStations = genfield::layerId("StreamBankStations");

struct Spawn
{
    double x = 0, y = 0; // World X/Y.
};

struct KeepOut
{
    double x = 0, y = 0, radius = 0; // World-space navigation or structure footprint.
};

// Units are cm, degrees and shares 0–1 unless a field says otherwise.
struct Preset
{
    std::string name = "StreamBank";
    std::string cover = "PineForest"; // A BiomeRecipes preset by name: trees, understory, deadwood, ground cover.
    bool pebbles = true;              // Decorative only; turning them off never moves a solid.
    double station = 90;              // Distance between bank stations along the channel, 40–400.
    double cobbles = 0.75;            // Chance per station and bank of a cobble at the waterline.
    double cobbleBurial = 0.35;       // Share of a cobble's height below the lowest ground under it, 0–0.8.
    double slabs = 0.3;               // Chance per station and bank of a slab laid along the bank.
    double slabJitter = 8;            // Most a slab turns off the bank's direction, 0–45.
    double ledges = 0.45;             // Chance per station and bank of a ledge on a steep enough face.
    double ledgeSteepness = 0.03;     // 1 - normal Z above which a ledge may sit (about 14 degrees).
    double clearance = 45;            // Solids keep this far from trails, the landing, spawns and each other.
    double fordMargin = 150;          // No bank solid this close to the line the ford crosses on.
    double spawnRadius = 260;         // Nothing solid inside a safe spawn.
    double landmarkFrom = 500, landmarkTo = 1500; // Along-channel distance of the landmark from the ford.
    double eyeHeight = 170;           // A rider's eye above the ford's water, for the landmark's sightline.
    std::vector<Spawn> spawns;        // Extra safe spawns; the two dry approaches are always added.
    std::vector<KeepOut> keepOuts;    // Other landmarks and structures that also need clear cover.
};

inline Preset bankPreset() { return {}; }

// Empty when the preset is usable; otherwise names the first bad field.
inline std::string validate(const Preset& p)
{
    if (!biome::presetByName(p.cover))
        return "cover must name a BiomeRecipes preset (AlpineMeadow, PineForest or DryGrassland)";
    auto bad = [](double v, double lo, double hi) { return !std::isfinite(v) || v < lo || v > hi; };
    if (bad(p.station, 40, 400))
        return "station must be 40–400 cm";
    if (bad(p.cobbles, 0, 1) || bad(p.slabs, 0, 1) || bad(p.ledges, 0, 1))
        return "cobbles, slabs and ledges are chances from 0 to 1";
    if (bad(p.cobbleBurial, 0, 0.8))
        return "cobbleBurial must be 0–0.8 of a cobble's height";
    if (bad(p.slabJitter, 0, 45))
        return "slabJitter must be 0–45 degrees";
    if (bad(p.ledgeSteepness, 0.01, 0.5))
        return "ledgeSteepness must be 0.01–0.5 (1 - normal Z)";
    if (bad(p.clearance, 0, 300) || bad(p.fordMargin, 0, 1000) || bad(p.spawnRadius, 50, 1000))
        return "clearance must be 0–300, fordMargin 0–1000 and spawnRadius 50–1000 cm";
    if (bad(p.landmarkFrom, 0, 5000) || bad(p.landmarkTo, p.landmarkFrom + 100, 6000))
        return "landmarkFrom must be 0–5000 cm and landmarkTo at least 1 m beyond it";
    if (bad(p.eyeHeight, 50, 400))
        return "eyeHeight must be 50–400 cm";
    for (const Spawn& s : p.spawns)
        if (!std::isfinite(s.x) || !std::isfinite(s.y))
            return "every spawn needs a finite position";
    for (const KeepOut& k : p.keepOuts)
        if (!std::isfinite(k.x) || !std::isfinite(k.y) || !std::isfinite(k.radius) || k.radius <= 0)
            return "every keep-out needs a finite position and positive radius";
    return {};
}

// The stones of every bank, the landmark among them, before any patch takes its share.
struct BankStones
{
    std::string error;
    std::vector<rocks::Stone> stones; // In station order; the landmark first.
    std::optional<rocks::Stone> landmark;
    std::vector<Spawn> spawns;        // The safe spawns used, the dry approaches first.
    double sightClearance = 0;        // Least height of the landmark sightline above the ground, cm.
};

struct PatchBanks
{
    std::string error;
    genfield::PatchId patch;
    std::vector<rocks::Stone> stones; // Bank stones this patch owns.
    biome::PatchPlan cover;           // Trees, understory, deadwood and ground cover.
    bool ok() const { return error.empty() && cover.ok(); }
};

namespace detail
{
inline constexpr double kRadToDeg = 180 / genfield::dm::kPi;

struct Station
{
    double x = 0, y = 0;   // On the centre line.
    double tx = 1, ty = 0; // Downstream tangent of the centre line.
    double s = 0;          // Arc length from the spring.
};

// Stations every `spacing` cm of arc along the centre line, from the spring.
inline std::vector<Station> stations(const stream::Ground& g, double spacing)
{
    const auto& c = g.centreLine();
    std::vector<Station> out;
    double along = 0, next = 0;
    for (size_t i = 0; i + 1 < c.size(); ++i)
    {
        const double dx = c[i + 1].x - c[i].x, dy = c[i + 1].y - c[i].y, len = std::sqrt(dx * dx + dy * dy);
        if (len <= 0)
            continue;
        while (next <= along + len)
        {
            const double t = (next - along) / len;
            out.push_back({c[i].x + dx * t, c[i].y + dy * t, dx / len, dy / len, next});
            next += spacing;
        }
        along += len;
    }
    return out;
}

inline double toSegment(double x, double y, double ax, double ay, double bx, double by)
{
    const double dx = bx - ax, dy = by - ay, len = dx * dx + dy * dy;
    const double t = len > 0 ? std::clamp(((x - ax) * dx + (y - ay) * dy) / len, 0.0, 1.0) : 0;
    const double ex = x - (ax + t * dx), ey = y - (ay + t * dy);
    return std::sqrt(ex * ex + ey * ey);
}

inline void scaleFromFootprint(rocks::Stone& s)
{
    const rocks::Size m = rocks::kModelled[s.shape];
    s.scale[0] = s.footprint.box ? 2 * s.footprint.halfLength / m.x : 2 * s.footprint.radius / m.x;
    s.scale[1] = s.footprint.box ? 2 * s.footprint.halfWidth / m.y : 2 * s.footprint.radius / m.y;
    s.scale[2] = s.footprint.height / m.z;
    s.collision = rocks::collisionOf(s.shape);
}

inline biome::Footprint footprintOf(const rocks::Stone& s)
{
    const rocks::Footprint& f = s.footprint;
    return f.box ? biome::Footprint{true, s.x, s.y, 0, f.halfLength, f.halfWidth, f.yaw} : biome::Footprint{false, s.x, s.y, f.radius, 0, 0, 0};
}

// The two dry approaches on the main trail, beyond the bank allowance, then the preset's own.
inline std::vector<Spawn> spawns(const stream::Ground& g, const Preset& p)
{
    const stream::Design& d = g.design();
    const double r = d.halfWidth + d.bankRun + p.spawnRadius + 150;
    std::vector<Spawn> out = {{g.fordX() - g.acrossX() * r, g.fordY() - g.acrossY() * r},
                              {g.fordX() + g.acrossX() * r, g.fordY() + g.acrossY() * r}};
    out.insert(out.end(), p.spawns.begin(), p.spawns.end());
    return out;
}

class Builder
{
public:
    Builder(const stream::Built& b, const Preset& p) : F(b.field), G(*b.ground), P(p) {}

    BankStones run()
    {
        BankStones out;
        out.spawns = spawns(G, P);
        Spawns = out.spawns;
        const stream::Design& d = G.design();
        const double r = d.routeOffset();
        Ford0x = G.fordX() - G.acrossX() * r, Ford0y = G.fordY() - G.acrossY() * r;
        Ford1x = G.fordX() + G.acrossX() * r, Ford1y = G.fordY() + G.acrossY() * r;
        const std::vector<Station> all = stations(G, P.station);
        // Arc length nearest the ford.
        double fordS = 0, best = 1e300;
        for (const Station& st : all)
            if (const double e = (st.x - G.fordX()) * (st.x - G.fordX()) + (st.y - G.fordY()) * (st.y - G.fordY()); e < best)
                best = e, fordS = st.s;
        landmark(all, fordS, out);
        for (size_t k = 0; k < all.size(); ++k)
            for (int side : {-1, 1})
                station(all[k], int64_t(k), side, out);
        return out;
    }

private:
    const genfield::Field& F;
    const stream::Ground& G;
    const Preset& P;
    std::vector<Spawn> Spawns;
    std::vector<rocks::Stone> Solids;
    double Ford0x = 0, Ford0y = 0, Ford1x = 0, Ford1y = 0;
    double EyeX = 0, EyeY = 0, EyeZ = 0, TopX = 0, TopY = 0, TopZ = 0;
    bool HasSight = false;

    double waterHalfWidth(double x, double y) const { return G.inspect(x, y).halfWidth; }

    // Solid footprints stay out of the water, and grown by the clearance stay off trails, the
    // landing, the ford's line, every spawn and every other bank solid.
    bool clear(const rocks::Stone& s) const
    {
        for (const KeepOut& k : P.keepOuts)
            if (biome::detail::overlaps(footprintOf(s), {false, k.x, k.y, k.radius, 0, 0, 0}, P.clearance))
                return false;
        // The footprint itself stays out of the water; a shelf may meet the waterline.
        for (const auto& [x, y] : rocks::detail::outline(s, 0))
            if (G.water(x, y).wet)
                return false;
        for (const auto& [x, y] : rocks::detail::outline(s, P.clearance))
        {
            if (genfield::sample(F, x, y).path > 0.02)
                return false;
            if (toSegment(x, y, Ford0x, Ford0y, Ford1x, Ford1y) < P.fordMargin)
                return false;
            for (const Spawn& sp : Spawns)
                if (std::sqrt((x - sp.x) * (x - sp.x) + (y - sp.y) * (y - sp.y)) < P.spawnRadius)
                    return false;
        }
        for (const rocks::Stone& o : Solids)
            if (biome::detail::overlaps(footprintOf(s), footprintOf(o), P.clearance))
                return false;
        return true;
    }

    // True when the line from the rider's eye at the ford to the landmark's top passes over this
    // footprint with room to spare (or never comes near it).
    bool keepsSight(const rocks::Stone& s) const
    {
        if (!HasSight)
            return true;
        const double reach = rocks::detail::reach(s.footprint) + 30;
        const double dx = TopX - EyeX, dy = TopY - EyeY, len = dx * dx + dy * dy;
        const double t = len > 0 ? std::clamp(((s.x - EyeX) * dx + (s.y - EyeY) * dy) / len, 0.0, 1.0) : 0;
        const double px = EyeX + t * dx - s.x, py = EyeY + t * dy - s.y;
        if (std::sqrt(px * px + py * py) > reach)
            return true;
        return EyeZ + t * (TopZ - EyeZ) > s.z + s.footprint.height + 20;
    }

    // Least clearance of the eye-to-top line over the ground, short of the boulder itself.
    double sightClearance(double tx, double ty, double tz) const
    {
        double least = 1e300;
        for (int i = 1; i < 48; ++i)
        {
            const double t = i / 48.0 * 0.9;
            const double x = EyeX + (tx - EyeX) * t, y = EyeY + (ty - EyeY) * t;
            least = std::min(least, EyeZ + (tz - EyeZ) * t - genfield::surfaceHeight(F, x, y));
        }
        return least;
    }

    void landmark(const std::vector<Station>& all, double fordS, BankStones& out)
    {
        EyeX = G.fordX(), EyeY = G.fordY();
        EyeZ = G.inspect(EyeX, EyeY).level + P.eyeHeight;
        const double mid = (P.landmarkFrom + P.landmarkTo) / 2;
        std::vector<size_t> order;
        for (size_t k = 0; k < all.size(); ++k)
            if (const double a = std::abs(all[k].s - fordS); a >= P.landmarkFrom && a <= P.landmarkTo)
                order.push_back(k);
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return std::abs(std::abs(all[a].s - fordS) - mid) < std::abs(std::abs(all[b].s - fordS) - mid);
        });
        for (size_t k : order)
        {
            const Station& st = all[k];
            // The far bank: left of downstream.
            const double nx = -st.ty, ny = st.tx;
            const double half = waterHalfWidth(st.x, st.y);
            const uint64_t id = genfield::key(F, kStations, int64_t(k), 2);
            genfield::Random r{genfield::mix(id)};
            rocks::Stone s;
            s.shape = rocks::Boulder;
            s.id = genfield::mix(id ^ 0x4C4D4B);
            s.cluster = s.id;
            const double diameter = 170 + 30 * r.uniform(), height = diameter * 0.8;
            s.yaw = 360 * r.uniform();
            s.footprint = {false, diameter / 2, 0, 0, s.yaw, height};
            const double out1 = half + d().bankRun * 0.5 + diameter / 2;
            s.x = st.x + nx * out1, s.y = st.y + ny * out1;
            scaleFromFootprint(s);
            if (!clear(s))
                continue;
            rocks::detail::embed(F, s, 0.12);
            const double sight = sightClearance(s.x, s.y, s.z + height);
            if (sight < 20)
                continue;
            s.owner = genfield::patchAt(F, s.x, s.y);
            rocks::detail::dress(F, rocks::bank(), s);
            TopX = s.x, TopY = s.y, TopZ = s.z + height, HasSight = true;
            out.sightClearance = sight;
            out.landmark = s;
            out.stones.push_back(s);
            Solids.push_back(s);
            return;
        }
    }

    const stream::Design& d() const { return G.design(); }

    void station(const Station& st, int64_t k, int side, BankStones& out)
    {
        const double nx = -st.ty * side, ny = st.tx * side;
        const double half = waterHalfWidth(st.x, st.y);
        const double wx = st.x + nx * half, wy = st.y + ny * half; // The waterline at normal level.
        const uint64_t base = genfield::key(F, kStations, k, side);
        genfield::Random r{genfield::mix(base)};
        const double tangentYaw = genfield::dm::atan2(st.ty, st.tx) * kRadToDeg;
        auto finish = [&](rocks::Stone& s, double sink) {
            scaleFromFootprint(s);
            rocks::detail::embed(F, s, sink);
            s.owner = genfield::patchAt(F, s.x, s.y);
            rocks::detail::dress(F, rocks::bank(), s);
            out.stones.push_back(s);
        };
        // Cobbles straddle the waterline, partly buried, with a few pebbles round them.
        const double cobbleRoll = r.uniform();
        const double cobbleSize = 24 + 16 * r.uniform(), cobbleOut = -15 + 45 * r.uniform(), cobbleAlong = -30 + 60 * r.uniform();
        const double cobbleYaw = 360 * r.uniform();
        if (cobbleRoll < P.cobbles)
        {
            rocks::Stone s;
            s.shape = rocks::Cobble;
            s.id = s.cluster = genfield::mix(base ^ 1);
            s.x = wx + nx * cobbleOut + st.tx * cobbleAlong, s.y = wy + ny * cobbleOut + st.ty * cobbleAlong;
            s.yaw = cobbleYaw;
            s.footprint = {false, cobbleSize / 2, 0, 0, s.yaw, cobbleSize * 0.6};
            finish(s, P.cobbleBurial);
            if (P.pebbles)
            {
                genfield::Random pr{genfield::mix(base ^ 0x7065)};
                const int count = 2 + int(pr.uniform() * 3);
                for (int j = 0; j < count; ++j)
                {
                    rocks::Stone q;
                    q.shape = rocks::Pebble;
                    q.id = genfield::mix(base ^ uint64_t(16 + j));
                    q.cluster = s.id;
                    const double a = 2 * genfield::dm::kPi * pr.uniform(), dist = 25 + 35 * pr.uniform(), size = 8 + 6 * pr.uniform();
                    q.x = s.x + genfield::dm::cos(a) * dist, q.y = s.y + genfield::dm::sin(a) * dist;
                    q.yaw = 360 * pr.uniform();
                    q.footprint = {false, size / 2, 0, 0, q.yaw, size * 0.6};
                    finish(q, 0.3);
                }
            }
        }
        // Slabs lie along the bank, just above the waterline, off the trail.
        const double slabRoll = r.uniform();
        const double slabLength = 80 + 50 * r.uniform(), slabWidth = slabLength * (0.55 + 0.25 * r.uniform());
        const double slabOut = 50 + 50 * r.uniform(), slabTurn = P.slabJitter * (2 * r.uniform() - 1), slabHeight = 12 + 8 * r.uniform();
        if (slabRoll < P.slabs)
        {
            rocks::Stone s;
            s.shape = rocks::Slab;
            s.id = s.cluster = genfield::mix(base ^ 2);
            s.x = wx + nx * slabOut, s.y = wy + ny * slabOut;
            s.yaw = tangentYaw + slabTurn;
            s.footprint = {true, 0, slabLength / 2, slabWidth / 2, s.yaw, slabHeight};
            if (genfield::sample(F, s.x, s.y).path <= 0.3)
                finish(s, 0.25);
        }
        // Ledges sit on the bank face where it is steep enough, their long side along the contour.
        const double ledgeRoll = r.uniform();
        const double ledgeLength = 160 + 80 * r.uniform(), ledgeWidth = 70 + 30 * r.uniform();
        const double ledgeOut = ledgeWidth / 2 + 5 + 35 * r.uniform(); // On the bank face, just above the water.
        const double ledgeHeight = 50 + 25 * r.uniform();
        if (ledgeRoll < P.ledges)
        {
            rocks::Stone s;
            s.shape = rocks::Ledge;
            s.id = s.cluster = genfield::mix(base ^ 3);
            s.x = wx + nx * ledgeOut, s.y = wy + ny * ledgeOut;
            const genfield::Sample q = genfield::sample(F, s.x, s.y);
            if (1 - q.nz <= P.ledgeSteepness)
                return;
            s.yaw = genfield::dm::atan2(q.ny, q.nx) * kRadToDeg + 90;
            s.footprint = {true, 0, ledgeLength / 2, ledgeWidth / 2, s.yaw, ledgeHeight};
            scaleFromFootprint(s);
            if (!clear(s) || !keepsSight(s))
                return;
            finish(s, 0.15);
            Solids.push_back(out.stones.back());
        }
    }
};
} // namespace detail

// Every bank stone along the stream. Deterministic: the same field, stream and preset give the
// same stones, whichever patch asks first.
inline BankStones bankStones(const stream::Built& b, const Preset& p)
{
    BankStones out;
    if (!b.ok() || !b.ground)
        return out.error = b.ok() ? "the stream has no ground" : b.error, out;
    if (std::string e = validate(p); !e.empty())
        return out.error = e, out;
    BankStones built = detail::Builder(b, p).run();
    if (!built.landmark)
        built.error = "no far-bank station between landmarkFrom and landmarkTo keeps the landmark clear and in sight of the ford";
    return built;
}

// Reserve bank footprints in the caller's recipe before any patch is planned. The recipe
// owns the channel policy (e.g. allowing reeds) and any route-specific openings.
inline biome::Recipe reserveBanks(biome::Recipe recipe, const genfield::Layout& l, const Preset& p, const BankStones& stones)
{
    auto& out = recipe.overrides;
    for (const Spawn& s : stones.spawns)
        out.push_back({"SafeSpawn", s.x - l.originX, s.y - l.originY, s.x - l.originX, s.y - l.originY, p.spawnRadius, true, true, false});
    for (const KeepOut& k : p.keepOuts)
        out.push_back({"BankKeepOut", k.x - l.originX, k.y - l.originY, k.x - l.originX, k.y - l.originY, k.radius, true, true, true});
    for (const rocks::Stone& s : stones.stones)
        if (s.collision == rocks::Collision::Solid)
        {
            const double u = s.x - l.originX, v = s.y - l.originY;
            out.push_back({"BankSolid", u, v, u, v, rocks::detail::reach(s.footprint) + biome::detail::kCoverClearance, true, true, true});
        }
    return recipe;
}

inline biome::Recipe coverRecipe(const stream::Built& b, const Preset& p, const BankStones& stones)
{
    return reserveBanks(biome::single(*biome::presetByName(p.cover), stream::overrides(*b.ground)), b.field.layout, p, stones);
}

// The owner is computed against b.field's layout, which must be the layout used by the
// streaming system (it may differ from the finite layout used to construct the ford).
// Reuse the whole-bank plan for every request; no placement depends on tile load order.
inline std::vector<rocks::Stone> stonesForPatch(const BankStones& stones, genfield::PatchId patch)
{
    std::vector<rocks::Stone> out;
    if (stones.error.empty())
        for (const rocks::Stone& s : stones.stones)
            if (s.owner == patch)
                out.push_back(s);
    return out;
}

// One patch's bank stones and cover.
inline PatchBanks plan(const stream::Built& b, const Preset& p, const BankStones& stones, genfield::PatchId patch)
{
    PatchBanks out;
    out.patch = patch;
    if (!stones.error.empty())
        return out.error = stones.error, out;
    out.stones = stonesForPatch(stones, patch);
    out.cover = biome::plan(b.field, coverRecipe(b, p, stones), patch);
    if (!out.cover.ok())
        out.error = out.cover.error;
    return out;
}

inline PatchBanks plan(const stream::Built& b, const Preset& p, genfield::PatchId patch) { return plan(b, p, bankStones(b, p), patch); }

// Collision for a patch: the cover's solids and the bank's solid stones, as BiomeRecipes solids.
inline std::vector<biome::Solid> solids(const PatchBanks& pb)
{
    std::vector<biome::Solid> out = pb.cover.solids;
    for (const rocks::Stone& s : pb.stones)
    {
        if (s.collision != rocks::Collision::Solid)
            continue;
        const rocks::Footprint& f = s.footprint;
        biome::Solid o;
        o.id = s.id, o.layer = biome::Rocks, o.owner = s.owner;
        o.footprint = detail::footprintOf(s);
        o.body = f.box ? biome::Body{biome::Body::Box, s.x, s.y, s.z + f.height / 2, f.yaw, f.halfLength, f.halfWidth, f.height / 2}
                       : biome::Body{biome::Body::Sphere, s.x, s.y, s.z + f.height - f.radius, 0, f.radius, f.radius, f.radius};
        out.push_back(o);
    }
    return out;
}

// A digest of every solid's id and body to the millimetre, for comparing peers.
inline uint64_t digest(const std::vector<PatchBanks>& plans)
{
    uint64_t h = genfield::mix(kVersion);
    auto mm = [](double v) { return uint64_t(int64_t(std::llround(v * 10))); };
    for (const PatchBanks& pb : plans)
        for (const biome::Solid& s : solids(pb))
        {
            h = genfield::mix(h ^ s.id);
            h = genfield::mix(h ^ mm(s.body.x) ^ (mm(s.body.y) << 21) ^ (mm(s.body.z) << 42));
            h = genfield::mix(h ^ mm(s.body.ex) ^ (mm(s.body.ey) << 21) ^ (mm(s.body.ez) << 42) ^ uint64_t(s.body.kind) << 60);
        }
    return h;
}

} // namespace banks

GENFIELD_EXACT_END
