#pragma once
// RockCover: pebbles, gravel, worn slabs, split boulders and ledges planned from the generation
// field. Plain C++20 with no Unreal types, so Tools/RockCover/tests.cpp runs it offline and the
// server and every client plan identical stones and identical solid footprints.
//
// Clusters grow from a coarse anchor layer. An anchor may hold one large piece (slab, boulder or
// ledge) and scatters cobbles and pebbles around it, so small pieces gather near large ones. A
// cluster may cross a patch edge: each stone belongs to the patch that contains its position, and
// its identity and transform come only from its anchor, never from the build order.
//
// Footprints are authoritative. Solid stones collide through their footprint, not their mesh, so
// changing tint, moss or weathering never moves a barrier. Those visual choices draw from their own
// stream and do not touch any transform.
#include "Features/GenerationField/Field.h"
#include <optional>

// Placement thresholds must round the same on every peer: no FMA contraction (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace rocks
{

enum Shape : uint8_t
{
    Pebble,  // 10 cm, decorative, allowed on the track
    Cobble,  // 30 cm, decorative, kept to the shoulders
    Slab,    // a worn slab 15 cm high, decorative: hooves step over it
    Boulder, // a split boulder, solid
    Ledge,   // a shelf along the slope, solid
    ShapeCount
};

enum class Collision : uint8_t { Decorative, Solid };
enum Mineral : uint8_t { Granite, Sandstone, Slate, MineralCount };

// The mesh size each shape is modelled at, in cm (length X, width Y, height Z). Stone::scale
// multiplies these, so a mesh scaled by it fills the footprint.
struct Size { double x, y, z; };
inline constexpr Size kModelled[ShapeCount] = {{10, 10, 6}, {30, 30, 18}, {100, 70, 15}, {150, 150, 110}, {300, 100, 70}};

inline Collision collisionOf(Shape s) { return s == Boulder || s == Ledge ? Collision::Solid : Collision::Decorative; }

// A circle (radius) or an oriented box (half extents rotated by yaw), standing on the ground.
struct Footprint
{
    bool box = false;
    double radius = 0;
    double halfLength = 0, halfWidth = 0;
    double yaw = 0;    // Degrees about +Z, the same as the stone's.
    double height = 0; // Above the base.
    bool operator==(const Footprint&) const = default;
};

struct Stone
{
    uint64_t id = 0;      // Stable: anchor id and slot.
    uint64_t cluster = 0; // The anchor's id.
    Shape shape = Pebble;
    Collision collision = Collision::Decorative;
    double x = 0, y = 0, z = 0; // World position of the base centre, embedded into the ground.
    double yaw = 0;
    double scale[3] = {1, 1, 1}; // Relative to kModelled[shape].
    Footprint footprint;
    genfield::PatchId owner;
    // Visual only.
    Mineral mineral = Granite;
    bool worn = false; // Weathered, rounded silhouette.
    bool mossy = false;

    bool sameBody(const Stone& o) const
    {
        return id == o.id && shape == o.shape && x == o.x && y == o.y && z == o.z && yaw == o.yaw && scale[0] == o.scale[0] &&
               scale[1] == o.scale[1] && scale[2] == o.scale[2] && footprint == o.footprint && owner == o.owner;
    }
};

struct Protect
{
    double x = 0, y = 0, radius = 0; // World circle where nothing solid may stand: a start or a landing.
};

struct Preset
{
    const char* name = "Bank";
    double anchorSpacing = 280;  // Coarse cell for cluster anchors, cm.
    double clusterChance = 0.75; // On level ground. Slopes raise it.
    double clusterRadius = 200;  // How far gravel scatters from its anchor.
    double ledgeSlope = 0.035;   // 1 - normal Z above which an anchor may hold a ledge.
    double boulderShare = 0.45, slabShare = 0.3; // Of the anchors on level ground; the rest hold gravel only.
    int minGravel = 6, maxGravel = 14;
    double pebbleShare = 0.65;   // Of the gravel.
    double clearance = 45;       // Solid footprints keep this far from the track and keep-out.
    double mossWetness = 0.6;    // Wetter stones grow moss.
    double mineralSize = 900;    // Wavelength of mineral regions, cm.
    // Outcrops: a low-frequency field of this wavelength gathers anchors into rocky ground covering
    // about `outcropCover` of the field, where broad shelves (ledges and slabs) crop out even on
    // gentle slopes. Outside, anchors are rare and hold gravel only. 0 scatters anchors evenly.
    double outcropSize = 0;      // cm.
    double outcropCover = 0.3;   // share, 0–1.
    double outcropStrength = 0.95; // 0–1. How completely the open ground between outcrops empties.
    std::vector<Protect> protect;
};

// A scattered stony bank: the default for the test field.
inline Preset bank() { return {}; }

// Sparse stones in open meadow.
inline Preset meadow()
{
    Preset p;
    p.name = "Meadow";
    p.clusterChance = 0.35;
    p.boulderShare = 0.25, p.slabShare = 0.25;
    p.minGravel = 2, p.maxGravel = 6;
    return p;
}

struct PatchStones
{
    std::string error;
    genfield::PatchId patch;
    std::vector<Stone> stones; // In anchor order, large piece first.
    bool ok() const { return error.empty(); }
    size_t count(Shape s) const
    {
        size_t n = 0;
        for (const Stone& t : stones)
            n += t.shape == s;
        return n;
    }
};

namespace detail
{
inline constexpr uint32_t kAnchors = genfield::layerId("RockAnchors"), kMineral = genfield::layerId("RockMineral"),
                          kOutcrop = genfield::layerId("RockOutcrop");

// How deep inside an outcrop: 0 in open meadow, 1 at its heart. Two octaves, the second turned so
// outcrops never line up with the lattice.
inline double outcrop(const genfield::Field& f, const Preset& p, double x, double y)
{
    if (!(p.outcropSize > 0))
        return 0;
    const double n = 0.62 * genfield::detail::noise(f, kOutcrop, x, y, p.outcropSize) +
                     0.38 * genfield::detail::noise(f, kOutcrop ^ 0x5bd1e995u, 0.8 * x - 0.6 * y, 0.6 * x + 0.8 * y, 0.43 * p.outcropSize);
    const double edge = 0.5 + 0.32 * (0.5 - p.outcropCover); // Measured: the two-octave field's level for that share.
    return genfield::detail::smoothstep(edge - 0.05, edge + 0.05, n);
}

// Points around a footprint's edge and centre, grown by `grow` cm.
inline std::vector<std::pair<double, double>> outline(const Stone& s, double grow)
{
    std::vector<std::pair<double, double>> pts{{s.x, s.y}};
    const Footprint& f = s.footprint;
    const double a = f.yaw * 3.14159265358979323846 / 180, c = genfield::dm::cos(a), si = genfield::dm::sin(a);
    if (f.box)
    {
        const double hl = f.halfLength + grow, hw = f.halfWidth + grow;
        for (int i = -2; i <= 2; ++i)
            for (int j = -2; j <= 2; ++j)
                if (std::abs(i) == 2 || std::abs(j) == 2)
                {
                    const double u = hl * i / 2, v = hw * j / 2;
                    pts.push_back({s.x + u * c - v * si, s.y + u * si + v * c});
                }
    }
    else
        for (int k = 0; k < 12; ++k)
        {
            const double b = k * 3.14159265358979323846 / 6;
            pts.push_back({s.x + (f.radius + grow) * genfield::dm::cos(b), s.y + (f.radius + grow) * genfield::dm::sin(b)});
        }
    return pts;
}

// Distance between footprints, conservatively as circles bounding each.
inline double reach(const Footprint& f) { return f.box ? genfield::dm::hypot(f.halfLength, f.halfWidth) : f.radius; }

struct Anchor
{
    genfield::Candidate at;
    bool clustered = false;
    std::optional<Stone> large;
};

inline Anchor anchor(const genfield::Field& f, const Preset& p, const genfield::Candidate& c)
{
    Anchor a{c, false, std::nullopt};
    genfield::Random r{genfield::mix(c.id ^ 0x726F636Bu)}; // Body stream: shape, size, yaw.
    const double slope = 1 - c.at.nz;
    const double crop = outcrop(f, p, c.x, c.y);
    // Keep the mean chance: open ground loses `outcropStrength` of it, outcrops gain what it loses.
    const double gather = p.outcropSize > 0 ? genfield::detail::lerp(1 - p.outcropStrength, 1 + p.outcropStrength * (1 - p.outcropCover) / p.outcropCover, crop) : 1;
    a.clustered = r.uniform() < std::min(1.0, p.clusterChance * gather * (1 + 8 * slope));
    const double roll = r.uniform();
    if (!a.clustered)
        return a;
    if (p.outcropSize > 0 && crop < 0.5)
        return a; // Gravel only between outcrops.
    const double ledgeSlope = p.outcropSize > 0 ? genfield::detail::lerp(p.ledgeSlope, 0.3 * p.ledgeSlope, crop) : p.ledgeSlope;
    // Outcrop hearts favour broad slabs over loose gravel.
    const double slabShare = p.outcropSize > 0 ? std::min(1 - p.boulderShare, p.slabShare + 0.3 * crop) : p.slabShare;
    Stone s;
    s.cluster = c.id;
    s.id = genfield::mix(c.id ^ 0x4C61726Bu);
    s.x = c.x, s.y = c.y;
    if (slope > ledgeSlope && roll < 0.8)
    {
        s.shape = Ledge;
        const double length = 240 + 160 * r.uniform(), width = 80 + 40 * r.uniform(), height = 55 + 30 * r.uniform();
        // The long side follows the contour: perpendicular to the downhill direction.
        s.yaw = genfield::dm::atan2(c.at.ny, c.at.nx) * 180 / 3.14159265358979323846 + 90;
        s.footprint = {true, 0, length / 2, width / 2, s.yaw, height};
    }
    else if (roll < p.boulderShare)
    {
        s.shape = Boulder;
        const double d = 120 + 70 * r.uniform(), h = d * (0.6 + 0.25 * r.uniform());
        s.yaw = 360 * r.uniform();
        s.footprint = {false, d / 2, 0, 0, s.yaw, h};
    }
    else if (roll < p.boulderShare + slabShare)
    {
        s.shape = Slab;
        const double length = 80 + 50 * r.uniform(), width = length * (0.55 + 0.25 * r.uniform());
        s.yaw = 360 * r.uniform();
        s.footprint = {true, 0, length / 2, width / 2, s.yaw, 12 + 8 * r.uniform()};
    }
    else
        return a; // Gravel only.
    s.collision = collisionOf(s.shape);
    const Size m = kModelled[s.shape];
    s.scale[0] = s.footprint.box ? 2 * s.footprint.halfLength / m.x : 2 * s.footprint.radius / m.x;
    s.scale[1] = s.footprint.box ? 2 * s.footprint.halfWidth / m.y : 2 * s.footprint.radius / m.y;
    s.scale[2] = s.footprint.height / m.z;
    // Refuse a solid piece whose grown footprint touches the track, keep-out or a protected circle.
    auto clear = [&](const Stone& t) {
        for (const auto& [x, y] : outline(t, p.clearance))
        {
            const genfield::Sample q = genfield::sample(f, x, y);
            if (q.path > 0.02 || q.exclusion > 0)
                return false;
            for (const Protect& pr : p.protect)
                if (genfield::dm::hypot(x - pr.x, y - pr.y) < pr.radius)
                    return false;
        }
        return true;
    };
    if (s.shape == Ledge)
    {
        // A ledge too close to the track slides up to 1.6 m away from it, staying on the slope.
        const double side = s.y - f.layout.originY >= genfield::detail::pathCentre(f.layout, s.x - f.layout.originX) ? 1 : -1;
        bool placed = false;
        for (int k = 0; k <= 2 && !placed; ++k)
        {
            Stone t = s;
            t.y = c.y + side * 80 * k;
            placed = 1 - genfield::sample(f, t.x, t.y).nz > 0.6 * ledgeSlope && clear(t);
            if (placed)
                s = t;
        }
        if (!placed)
            return a;
    }
    else if (s.collision == Collision::Solid && !clear(s))
        return a;
    // Decorative slabs stay off the track itself and out of the keep-out.
    if (s.shape == Slab)
        for (const auto& [x, y] : outline(s, 0))
        {
            const genfield::Sample q = genfield::sample(f, x, y);
            if (q.path > 0.3 || q.exclusion > 0)
                return a;
        }
    a.large = s;
    return a;
}

// Rest the base on the lowest ground under the footprint, sunk a little, so no edge floats.
inline void embed(const genfield::Field& f, Stone& s, double sink)
{
    double low = genfield::surfaceHeight(f, s.x, s.y);
    for (const auto& [x, y] : outline(s, 0))
        low = std::min(low, genfield::surfaceHeight(f, x, y));
    s.z = low - sink * s.footprint.height;
}

inline void dress(const genfield::Field& f, const Preset& p, Stone& s)
{
    genfield::Random v{genfield::mix(s.id ^ 0x76697375u)}; // Visual stream only.
    const double region = genfield::detail::noise(f, kMineral, s.x, s.y, p.mineralSize);
    s.mineral = region < 0.45 ? Granite : region < 0.75 ? Sandstone : Slate;
    s.worn = v.uniform() < 0.55;
    const double wet = genfield::sample(f, s.x, s.y).wetness;
    s.mossy = s.shape >= Slab && wet > p.mossWetness && v.uniform() < 0.8;
}

inline bool overlaps(const Stone& a, const Stone& b) { return genfield::dm::hypot(a.x - b.x, a.y - b.y) < reach(a.footprint) + reach(b.footprint); }
} // namespace detail

inline std::string validate(const Preset& p)
{
    if (!(p.anchorSpacing >= 100) || !(p.clusterRadius > 0) || p.clusterRadius > p.anchorSpacing * 2 || p.minGravel < 0 ||
        p.maxGravel < p.minGravel || p.maxGravel > 64 || !(p.clearance >= 0))
        return "preset needs anchorSpacing >= 100, 0 < clusterRadius <= 2 anchorSpacing and 0 <= minGravel <= maxGravel <= 64";
    if (!(p.outcropSize >= 0) || !(p.outcropCover > 0 && p.outcropCover < 1) || !(p.outcropStrength >= 0 && p.outcropStrength <= 1))
        return "preset needs outcropSize >= 0, 0 < outcropCover < 1 and outcropStrength 0–1";
    return {};
}

inline PatchStones plan(const genfield::Field& f, const Preset& p, genfield::PatchId patch)
{
    PatchStones out;
    out.patch = patch;
    if (std::string e = validate(p); !e.empty())
        return out.error = e, out;
    if (std::string e = genfield::validate(f); !e.empty())
        return out.error = e, out;
    const genfield::Layout& l = f.layout;
    // Anchors whose gravel can reach this patch, plus the anchors that could overlap those: the
    // decision for each is made from the same neighbours whichever patch asks.
    // 220 cm bounds every footprint's reach and a ledge may slide 160 cm from its anchor: a piece
    // that hides gravel lies within clusterRadius + 380 of the patch, and the pieces that can beat
    // it lie within another 760.
    // genfield::candidates returns only anchors inside the asked patch's box, so every anchor within
    // `margin` of this patch lies in a patch at most ceil(margin / patchSize) away.
    const double margin = p.clusterRadius + 3 * 380 + p.clearance;
    const int64_t ring = static_cast<int64_t>(std::ceil(margin / l.patchSize));
    std::vector<detail::Anchor> anchors;
    const genfield::Layer layer{detail::kAnchors, p.anchorSpacing, 1.0, 1.0, 0.0};
    const double x0 = l.originX + double(patch.x) * l.patchSize, x1 = x0 + l.patchSize;
    const double y0 = l.originY + double(patch.y) * l.patchSize, y1 = y0 + l.patchSize;
    for (int64_t j = patch.y - ring; j <= patch.y + ring; ++j)
        for (int64_t i = patch.x - ring; i <= patch.x + ring; ++i)
        {
            const genfield::Placement got = genfield::candidates(f, layer, {i, j});
            if (!got.ok())
                return out.error = got.error, out;
            for (const genfield::Candidate& c : got.items)
                if (c.x > x0 - margin && c.x < x1 + margin && c.y > y0 - margin && c.y < y1 + margin)
                    anchors.push_back(detail::anchor(f, p, c));
        }
    // Two large pieces must not overlap: the one with the lower id wins. Decide against the raw
    // pieces, not the survivors, so the answer depends only on nearby anchors and never on order.
    std::vector<char> beaten(anchors.size(), 0);
    for (size_t i = 0; i < anchors.size(); ++i)
        if (anchors[i].large)
            for (size_t k = 0; k < anchors.size() && !beaten[i]; ++k)
                beaten[i] = k != i && anchors[k].large && anchors[k].large->id < anchors[i].large->id &&
                            detail::overlaps(*anchors[i].large, *anchors[k].large);
    for (size_t i = 0; i < anchors.size(); ++i)
        if (beaten[i])
            anchors[i].large.reset();
    std::vector<const Stone*> solids;
    for (const detail::Anchor& a : anchors)
        if (a.large && a.large->collision == Collision::Solid)
            solids.push_back(&*a.large);
    auto inside = [&](double x, double y) { return x >= x0 && x < x1 && y >= y0 && y < y1; };
    for (detail::Anchor& a : anchors)
    {
        if (!a.clustered)
            continue;
        if (a.large && inside(a.large->x, a.large->y))
        {
            Stone s = *a.large;
            s.owner = patch;
            detail::embed(f, s, s.shape == Ledge ? 0.25 : s.shape == Boulder ? 0.18 : 0.4);
            detail::dress(f, p, s);
            out.stones.push_back(s);
        }
        genfield::Random r{genfield::mix(a.at.id ^ 0x67726176u)}; // Gravel bodies.
        int n = p.minGravel + static_cast<int>(r.uniform() * (p.maxGravel - p.minGravel + 1));
        if (p.outcropSize > 0 && !a.large)
            n = std::max(1, n / 3); // A lone anchor in the open is a few stones, not a field of them.
        for (int k = 0; k < n; ++k)
        {
            Stone s;
            s.cluster = a.at.id;
            s.id = genfield::mix(a.at.id ^ (0x9E37ull * uint64_t(k + 1)));
            s.shape = r.uniform() < p.pebbleShare ? Pebble : Cobble;
            // Denser close to the anchor: the square root spreads evenly, the extra power gathers.
            const double d = p.clusterRadius * genfield::dm::pow(r.uniform(), 0.8), b = 2 * 3.14159265358979323846 * r.uniform();
            s.x = a.at.x + d * genfield::dm::cos(b), s.y = a.at.y + d * genfield::dm::sin(b);
            s.yaw = 360 * r.uniform();
            const double size = 0.7 + 0.7 * r.uniform();
            const Size m = kModelled[s.shape];
            s.scale[0] = s.scale[1] = size, s.scale[2] = size * (0.7 + 0.5 * r.uniform());
            s.footprint = {false, m.x * size / 2, 0, 0, s.yaw, m.z * s.scale[2]};
            if (!inside(s.x, s.y))
                continue; // Another patch owns it.
            const genfield::Sample q = genfield::sample(f, s.x, s.y);
            if (q.exclusion > 0 || (s.shape == Cobble && q.path > 0.6))
                continue;
            bool hidden = false;
            for (const Stone* solid : solids)
                hidden |= genfield::dm::hypot(s.x - solid->x, s.y - solid->y) < detail::reach(solid->footprint) * 0.8;
            if (hidden)
                continue;
            s.owner = patch;
            detail::embed(f, s, 0.3);
            detail::dress(f, p, s);
            out.stones.push_back(s);
        }
    }
    return out;
}

// The boulder the two-rider probe stops at: the solid boulder in patch (0, 0) nearest the path at
// field U = 700. Every peer finds the same one.
inline std::optional<Stone> probeBoulder(const genfield::Field& f, const Preset& p)
{
    const PatchStones s = plan(f, p, {0, 0});
    std::optional<Stone> best;
    const double tx = f.layout.originX + 700, ty = f.layout.originY + genfield::detail::pathCentre(f.layout, 700);
    for (const Stone& t : s.stones)
        if (t.shape == Boulder && (!best || genfield::dm::hypot(t.x - tx, t.y - ty) < genfield::dm::hypot(best->x - tx, best->y - ty)))
            best = t;
    return best;
}

} // namespace rocks

GENFIELD_EXACT_END
