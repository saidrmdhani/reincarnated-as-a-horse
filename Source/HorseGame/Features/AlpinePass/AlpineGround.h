#pragma once
// AlpinePass ground: the pass's terrain, track, surfaces and traversable states, built from Ice.
// Plain C++20, see AlpinePass.h.
//
// Layout   The pass is a valley along +X: forest at the low end (local s = 0), the col at the high
//          end (s = 1). Local w runs across it along +Y; w = 1 is the arena side, where the track
//          comes in from the arena floor.
// Climate  A point's climatic fraction is its ground height up the climb: (z - baseZ) / rise. The
//          band at that fraction says how cold it is and how much snow, ice and meltwater it holds,
//          so higher walls are colder than the valley floor beside them.
// Seams    The pass is cut into 10 m tiles along X, each with its own mesh cell (detail). Heights,
//          surfaces and states are functions of world position only, and a finer tile's edge
//          follows the coarser neighbour's edge, so a seam has no crack and both sides agree.
#include "Features/AlpinePass/AlpinePass.h"

GENFIELD_EXACT_BEGIN

namespace alpine
{

struct Layout
{
    double originX = -4500, originY = -4800; // World corner at s = 0, w = 0.
    double length = 9000, width = 3000;
    double baseZ = 2;                        // The arena floor is at 0.
    double rise = 1100;                      // Valley floor climb from forest to col.
    double wall = 650;                       // Valley wall height above the floor.
    double tile = 1000;                      // Tile length along X.
    std::vector<double> cells = {100, 100, 100, 50, 50, 50, 100, 50, 50}; // Mesh cell per tile.
    double trackHalf = 170, trackFeather = 230;
    double turnRadius = 200, turnFeather = 120; // Flat platforms at the turns.
};

inline std::string validate(const Layout& l)
{
    if (!(l.length > 0 && l.width > 0 && l.tile > 0 && l.rise > 0 && l.wall >= 0))
        return "the pass needs a positive size, rise and tile";
    if (std::abs(l.tile * double(l.cells.size()) - l.length) > 1e-6)
        return "tiles must cover the length exactly";
    for (double c : l.cells)
        if (!(c >= 25) || std::fmod(l.tile, c) != 0 || std::fmod(l.width, c) != 0 || std::fmod(100, std::min(c, 100.0)) != 0)
            return "every tile cell must divide the tile and the width";
    return {};
}

// What covers the ground. Inventory codes in brackets.
enum class Kind : uint8_t
{
    ForestFloor, // B15 boreal forest
    Meadow,      // B16 high meadow
    Tundra,      // B17
    PolarDesert, // B17
    Rock,        // T05 scoured rock and ledges
    Track,       // The ride, bare
    SnowTrack,   // The ride under trodden snow
    Snow,        // S09 snow cap
    Drift,       // S09 drift
    ThawPatch,   // S09
    Frost,       // W13
    Slush,       // W13
    FirmIce,     // W11 glacier
    WeakIce,     // W11 glacier margin, W13 thin channel ice
    Meltwater,   // W11 outlet, S09 melt channel
    Lake,        // B15 subalpine lake, open
    FrozenPond,  // W13
    ShoreIce,    // W13
    SnowBridge,  // W11 a crevasse under snow
    Crevasse,    // W11 exposed
    Count
};

enum class Traverse : uint8_t { Walk, Weak, Wade, Blocked };

inline Traverse traverseOf(Kind k)
{
    switch (k)
    {
    case Kind::Slush:
    case Kind::WeakIce:
    case Kind::ShoreIce:
    case Kind::SnowBridge: return Traverse::Weak;
    case Kind::Meltwater:
    case Kind::Lake: return Traverse::Wade;
    case Kind::Crevasse: return Traverse::Blocked;
    default: return Traverse::Walk;
    }
}

inline const char* kindName(Kind k)
{
    static const char* names[] = {"ForestFloor", "Meadow", "Tundra", "PolarDesert", "Rock", "Track", "SnowTrack", "Snow", "Drift", "ThawPatch",
                                  "Frost", "Slush", "FirmIce", "WeakIce", "Meltwater", "Lake", "FrozenPond", "ShoreIce", "SnowBridge", "Crevasse"};
    return k < Kind::Count ? names[size_t(k)] : "?";
}

// Low-poly diorama palette. Safe ice is pale and cold, moving water dark and deep, weak ice in
// between and greyer; trodden snow on the track is darker than the snow beside it, so hooves and
// the track's turns read against it.
inline genfield::Rgb colourOf(Kind k)
{
    static const uint32_t hex[] = {0x3E5233, 0x7E9A4E, 0x8C8A5E, 0x9C958A, 0x7A7670, 0xB89C74, 0xB3A796, 0xEEF2F8, 0xFAFCFF, 0xBFC8B8,
                                   0xB9C9C6, 0xA3B4BF, 0xBDE4F4, 0x7C9DAE, 0x245F80, 0x285D78, 0xB4DCEE, 0x84A6B6, 0xD6E0EA, 0x13283C};
    return k < Kind::Count ? genfield::detail::hex(hex[size_t(k)]) : genfield::Rgb{255, 0, 255};
}

// Relative luminance, 0-1, of an sRGB colour.
inline double luminance(genfield::Rgb c)
{
    auto lin = [](uint8_t v) { const double s = v / 255.0; return s <= 0.04045 ? s / 12.92 : genfield::dm::exp(2.4 * genfield::dm::log((s + 0.055) / 1.055)); };
    return 0.2126 * lin(c.r) + 0.7152 * lin(c.g) + 0.0722 * lin(c.b);
}

struct Point
{
    double x = 0, y = 0, z = 0;
};

struct Crevasse
{
    uint64_t id = 0;
    double x = 0, y = 0, yaw = 0;  // Centre and the slot's direction (across the flow).
    double length = 0, width = 70; // cm.
    bool present = false;          // The glacier is thick enough here.
    bool exposed = false;          // No snow bridge.
};

enum class SolidKind : uint8_t { Serac, CrevasseLip, BlueIceBlock, Iceberg, Count };

// A box that a horse meets. The adapter draws exactly this box and collides with exactly it.
struct Solid
{
    uint64_t id = 0;
    SolidKind kind = SolidKind::Serac;
    double x = 0, y = 0, z = 0; // Centre of the box.
    double yaw = 0;             // Degrees.
    double hx = 0, hy = 0, hz = 0;
    bool operator==(const Solid&) const = default;
};

// What the pass is like at one point.
struct Spot
{
    Kind kind = Kind::Meadow;
    Traverse traverse = Traverse::Walk;
    double ground = 0;   // Ground without snow or ice.
    double surface = 0;  // What a hoof stands on: snow, ice, frozen lake or the bed under water.
    double water = -1;   // Water surface where there is open water, else -1.
    double snow = 0;     // cm of snow.
    double ice = 0;      // cm of glacier ice.
    double fraction = 0; // Climatic fraction.
    double summer = 0;   // Warm-season temperature of the long history, °C.
    double temperature = 0; // Now, °C.
    double track = 0;    // 1 on the track.
};

class Pass
{
public:
    Pass() = default;
    Pass(const Transect& t, const Ledger& ledger, const Layout& layout = {}, const Params& params = {}, uint64_t seed = 41)
        : L(layout), P(params), Seed(seed)
    {
        if (std::string e = validate(L); !e.empty())
        {
            Error = e;
            return;
        }
        I = simulateIce(t, ledger, P);
        if (!I.ok())
        {
            Error = I.error;
            return;
        }
        Ledgered = ledger;
        TransectDigest = t.digest();
        // Landforms from the long ice history, which the ledger never moves.
        sm = sOfFraction(moraineFraction(I.longReach));
        sl = sOfFraction(I.lakeFraction) + 0.035;
        wl = centre(sl) - 0.07;
        st = I.terminus >= 1 ? 1.0 : sOfFraction(I.terminus);
        ss = I.snowline >= 1 ? 1.0 : sOfFraction(I.snowline);
        lakeLevel = rawGround(sl, wl) + 70;
        planRoute();
        planCrevasses();
        planSolids();
    }

    const std::string& error() const { return Error; }
    bool ok() const { return Error.empty(); }
    const Layout& layout() const { return L; }
    const Params& params() const { return P; }
    const Ice& ice() const { return I; }
    const Ledger& ledger() const { return Ledgered; }
    uint64_t seed() const { return Seed; }
    const std::vector<Point>& route() const { return Route; }
    const std::vector<Crevasse>& crevasses() const { return Crevasses; }
    const std::vector<Solid>& solids() const { return Solids; }
    double moraineS() const { return sm; }
    double terminusS() const { return st; }
    double snowlineS() const { return ss; }
    double lakeS() const { return sl; }

    // Local coordinates.
    double sOf(double x) const { return (x - L.originX) / L.length; }
    double wOf(double y) const { return (y - L.originY) / L.width; }
    double xOf(double s) const { return L.originX + s * L.length; }
    double yOf(double w) const { return L.originY + w * L.width; }
    bool inside(double x, double y) const
    {
        const double s = sOf(x), w = wOf(y);
        return s >= 0 && s <= 1 && w >= 0 && w <= 1;
    }

    // The valley floor along the climb, monotonic: forest, a gentle rise, the icefall step, the
    // upper valley and the headwall to the col.
    double floorZ(double s) const
    {
        using detail::smooth;
        return L.baseZ + L.rise * (0.25 * smooth(0.12, 0.45, s) + 0.35 * smooth(0.45, 0.66, s) + 0.16 * smooth(0.66, 0.85, s) + 0.24 * smooth(0.85, 0.98, s));
    }
    double sOfFraction(double f) const
    {
        double lo = 0, hi = 1;
        for (int i = 0; i < 48; ++i)
        {
            const double mid = (lo + hi) / 2;
            ((floorZ(mid) - L.baseZ) / L.rise < f ? lo : hi) = mid;
        }
        return hi;
    }
    double centre(double s) const { return 0.40 + 0.05 * genfield::dm::sin(2 * genfield::dm::kPi * 1.3 * s); }
    double channelW(double s) const { return centre(s) - 0.035; }

    // Ground without snow or ice, track included.
    double groundZ(double x, double y) const
    {
        return trackAt(x, y).z;
    }
    double fractionAt(double z) const { return detail::clamp01((z - L.baseZ) / L.rise); }

    Spot at(double x, double y) const
    {
        Spot o;
        const double s = sOf(x), w = wOf(y);
        const TrackHit t = trackAt(x, y);
        o.track = t.weight;
        o.ground = groundZ(x, y);
        o.fraction = fractionAt(o.ground);
        o.summer = I.at(o.fraction, &Band::summer);
        o.temperature = I.at(o.fraction, &Band::temperature);
        o.surface = o.ground;
        const double snowWE = I.at(o.fraction, &Band::snow), iceWE = I.at(o.fraction, &Band::ice), wet = I.at(o.fraction, &Band::water);
        // Slope from the ground's own finite differences.
        constexpr double e = 25;
        const double gx = (groundZ(x + e, y) - groundZ(x - e, y)) / (2 * e), gy = (groundZ(x, y + e) - groundZ(x, y - e)) / (2 * e);
        const double nz = 1 / std::sqrt(1 + gx * gx + gy * gy);
        const double steep = detail::smooth(0.82, 0.62, nz); // 1 where snow cannot hold.
        const double drift = driftAt(x, y);
        const double glacier = glacierMask(s, w) * (1 - t.weight);
        o.ice = std::min(260.0, std::max(0.0, iceWE - P.glacierIce * 0.5) * 1.1 * glacier);
        // Ice outside the glacier is old firn and refrozen melt: it lies as hard snow.
        o.snow = std::min(120.0, (snowWE * 2.5 + iceWE * 1.1 * (1 - glacier) * 0.15) * drift * (1 - 0.8 * steep));
        if (o.snow < 0.3)
            o.snow = 0;
        if (t.weight > 0.5)
            o.snow = std::min(o.snow, 6.0);
        o.surface = o.ground + o.snow + o.ice;

        const bool lake = inLake(s, w) && o.ground < lakeLevel;
        const bool channel = std::abs(w - channelW(s)) * L.width < 70 && s < st && t.weight < 0.5 && !lake;
        if (lake)
        {
            const double depth = lakeLevel - o.ground;
            o.snow = 0, o.ice = 0;
            if (I.lakeIce >= 15 && depth >= 15)
                o.kind = Kind::FrozenPond, o.surface = lakeLevel;
            else if (I.lakeIce > 0.5)
                o.kind = Kind::ShoreIce, o.surface = lakeLevel;
            else
                o.kind = Kind::Lake, o.surface = o.ground, o.water = lakeLevel;
        }
        else if (channel && o.ice < 1)
        {
            o.snow = 0;
            if (o.temperature < 0 && iceWE + wet > 0.5)
                o.kind = Kind::WeakIce, o.surface = o.ground + 20;
            else if (wet > 0.05 || I.water.outflow > 0)
                o.kind = Kind::Meltwater, o.water = o.ground + 20;
            else
                o.kind = Kind::Rock;
        }
        else if (o.ice > 30)
            o.kind = o.snow > 20 ? Kind::Snow : (o.ice < 90 ? Kind::WeakIce : Kind::FirmIce);
        else if (o.snow > 4)
        {
            if (t.weight > 0.5)
                o.kind = Kind::SnowTrack;
            else if (wet > 3 && o.temperature > 0)
                o.kind = Kind::Slush;
            else
                o.kind = drift > 1.25 ? Kind::Drift : Kind::Snow;
        }
        else if (o.snow > 0)
            o.kind = t.weight > 0.5 ? Kind::SnowTrack : Kind::ThawPatch;
        else if (t.weight > 0.5)
            o.kind = Kind::Track;
        else if (nz < 0.75)
            o.kind = Kind::Rock;
        else if (o.temperature < 0)
            o.kind = Kind::Frost;
        else if (o.summer >= 6)
            o.kind = Kind::ForestFloor;
        else if (o.summer >= 3)
            o.kind = Kind::Meadow;
        else
            o.kind = o.summer >= 0.5 ? Kind::Tundra : Kind::PolarDesert;

        for (const Crevasse& c : Crevasses)
            if (c.present && inSlot(c, x, y))
            {
                o.kind = c.exposed ? Kind::Crevasse : Kind::SnowBridge;
                break;
            }
        o.traverse = traverseOf(o.kind);
        return o;
    }
    double surfaceZ(double x, double y) const { return at(x, y).surface; }

    // A digest of everything every peer must agree on: ice, water, the 1 m grid of surfaces and
    // states, crevasses and solids.
    uint64_t digest() const
    {
        uint64_t h = genfield::mix(I.digest() ^ genfield::mix(TransectDigest ^ Ledgered.digest()));
        h = detail::fold(detail::fold(h, sm), st);
        for (const Crevasse& c : Crevasses)
            h = genfield::mix(h ^ c.id ^ (uint64_t(c.present) << 1) ^ uint64_t(c.exposed));
        for (const Solid& o : Solids)
            for (double v : {double(o.kind), o.x, o.y, o.z, o.yaw, o.hx, o.hy, o.hz})
                h = detail::fold(h, v);
        return genfield::mix(h ^ gridDigest());
    }
    uint64_t gridDigest(double cell = 100) const
    {
        uint64_t h = 0x5EA11ull;
        for (double y = L.originY + cell / 2; y < L.originY + L.width; y += cell)
            for (double x = L.originX + cell / 2; x < L.originX + L.length; x += cell)
            {
                const Spot o = at(x, y);
                h = detail::fold(genfield::mix(h ^ (uint64_t(o.kind) << 8) ^ uint64_t(o.traverse)), o.surface);
            }
        return h;
    }

    // Long-term geography: none of these change with the ledger.
    double glacierMask(double s, double w) const
    {
        const double o = (w - centre(s)) / 0.30;
        return detail::smooth(0.25, 0.08, o) * detail::smooth(sm, sm + 0.04, s);
    }
    bool inLake(double s, double w) const
    {
        const double q = ((s - sl) / 0.035) * ((s - sl) / 0.035) + ((w - wl) / 0.1) * ((w - wl) / 0.1);
        return q < 1;
    }
    double summerAt(double x, double y) const { return I.at(fractionAt(groundZ(x, y)), &Band::summer); }
    double trackWeight(double x, double y) const { return trackAt(x, y).weight; }
    double lakeSurface() const { return lakeLevel; }

private:
    struct TrackHit
    {
        double weight = 0, z = 0, distance = 1e18;
    };

    double rawGround(double s, double w) const
    {
        using detail::gauss;
        using detail::smooth;
        const double wc = centre(s), hw = 0.30;
        const double o = (w - wc) / hw, d = std::abs(o);
        const double g = smooth(sm - 0.03, sm + 0.03, s); // Glaciated: a U-shaped trough.
        const double p = detail::lerp(1.5, 3.2, g);
        double shape = d < 1 ? genfield::dm::exp(p * genfield::dm::log(std::max(d, 1e-9))) : 1 + 0.35 * (d - 1);
        double wallH = L.wall * (1 + 0.5 * g);
        if (o > 0)
        {
            // The near side is a broad bench the track climbs, opening to the arena at the entrance.
            shape = d < 1.2 ? 0.5 * d * d : 0.72 + 0.6 * (d - 1.2);
            wallH = 0.5 * L.wall * smooth(0.06, 0.22, s);
        }
        else
            wallH *= 1 - 0.45 * gauss((s - 0.6) / 0.03) * smooth(0.9, 1.3, d); // A hanging valley.
        double z = floorZ(s) + wallH * shape;
        // Terminal moraine across the floor, breached by the outlet, and lateral moraines above it.
        z += 110 * gauss((s - sm) / 0.022) * smooth(1.2, 0.9, d) * (1 - gauss((w - channelW(s)) / 0.03));
        z += 70 * gauss((d - 0.82) / 0.1) * g * smooth(sm, sm + 0.05, s);
        // The lake basin behind the moraine.
        const double q = ((s - sl) / 0.035) * ((s - sl) / 0.035) + ((w - wl) / 0.1) * ((w - wl) / 0.1);
        if (q < 1)
            z -= 160 * (1 - q) * (1 - q);
        // The outlet's bed, from the col down to the forest.
        z -= 35 * gauss((w - channelW(s)) * L.width / 70) * smooth(0.99, 0.9, s);
        // Fine relief.
        z += 25 * (detail::noise(Seed, 0xA1, s * L.length / 380, w * L.width / 380) - 0.5);
        return z;
    }

    double driftAt(double x, double y) const
    {
        // Wind drifts snow into the lee of the trough walls; open crests are scoured.
        const double n = detail::noise(Seed, 0xD1, (x - L.originX) / 520, (y - L.originY) / 520);
        return 0.7 + 0.7 * n;
    }

    // The track's height at a point along segment i: flat over each turn's platform, an even
    // grade between platforms.
    double segmentZ(size_t i, double along) const
    {
        const Point& a = Route[i];
        const Point& b = Route[i + 1];
        const double len = genfield::dm::hypot(b.x - a.x, b.y - a.y);
        const double fa = i == 0 ? 0 : L.turnRadius, fb = i + 2 == Route.size() ? 0 : L.turnRadius;
        return detail::lerp(a.z, b.z, std::clamp((along - fa) / std::max(1.0, len - fa - fb), 0.0, 1.0));
    }

    // Ground with the track cut and filled into it. Each segment grades the raw ground around it;
    // a soft minimum of distance picks between segments, so stacked switchback legs meet smoothly.
    TrackHit trackAt(double x, double y) const
    {
        TrackHit out;
        const double raw = rawGround(sOf(x), wOf(y));
        out.z = raw;
        if (Route.size() < 2)
            return out;
        double dMin = 1e18;
        std::array<double, 32> dist{}, graded{};
        const size_t n = std::min(Route.size() - 1, dist.size());
        for (size_t i = 0; i < n; ++i)
        {
            const Point& a = Route[i];
            const Point& b = Route[i + 1];
            const double ux = b.x - a.x, uy = b.y - a.y, len = genfield::dm::hypot(ux, uy);
            const double t = std::clamp(((x - a.x) * ux + (y - a.y) * uy) / (len * len), 0.0, 1.0);
            dist[i] = genfield::dm::hypot(x - (a.x + ux * t), y - (a.y + uy * t));
            const double w = 1 - detail::smooth(L.trackHalf, L.trackHalf + L.trackFeather, dist[i]);
            graded[i] = detail::lerp(raw, segmentZ(i, t * len), w);
            out.weight = std::max(out.weight, w);
            dMin = std::min(dMin, dist[i]);
        }
        double sum = 0, wsum = 0;
        for (size_t i = 0; i < n; ++i)
        {
            const double k = genfield::dm::exp(-((dist[i] - dMin) / 60) * ((dist[i] - dMin) / 60));
            sum += k * graded[i], wsum += k;
        }
        out.z = sum / wsum;
        out.distance = dMin;
        // Flat platforms at the turns.
        for (size_t i = 1; i + 1 < Route.size(); ++i)
        {
            const double d = genfield::dm::hypot(x - Route[i].x, y - Route[i].y);
            const double w = 1 - detail::smooth(L.turnRadius, L.turnRadius + L.turnFeather, d);
            if (w > 0)
            {
                out.z = detail::lerp(out.z, Route[i].z, w);
                out.weight = std::max(out.weight, w);
            }
        }
        return out;
    }

    void planRoute()
    {
        // (s, w, anchor) waypoints: in from the arena, along the floor past the moraine and the lake,
        // three legs up the icefall step, the upper valley beside the glacier, and four legs to the
        // col. Anchors sit on the valley floor; the turns between them share an even grade.
        struct Way
        {
            double s, w;
            bool anchor;
        };
        static const Way pts[] = {{0.105, 1.0, true}, {0.13, 0.80, true},  {0.25, 0.68, true},  {0.40, 0.66, true},  {0.44, 0.58, true},
                                  {0.51, 0.84, false}, {0.58, 0.58, false}, {0.65, 0.84, false}, {0.70, 0.74, true},  {0.82, 0.72, true},
                                  {0.865, 0.50, false}, {0.91, 0.76, false}, {0.955, 0.52, false}, {0.985, 0.64, true}};
        Route.clear();
        for (size_t i = 0; i < std::size(pts); ++i)
            Route.push_back({xOf(pts[i].s), yOf(pts[i].w), i == 0 ? L.baseZ : floorZ(pts[i].s) + 20});
        // Spread each climb between anchors evenly over its graded length.
        auto graded = [&](size_t i) {
            const double len = genfield::dm::hypot(Route[i + 1].x - Route[i].x, Route[i + 1].y - Route[i].y);
            return std::max(1.0, len - (i == 0 ? 0 : L.turnRadius) - (i + 2 == Route.size() ? 0 : L.turnRadius));
        };
        for (size_t a = 0; a + 1 < Route.size();)
        {
            size_t b = a + 1;
            while (!pts[b].anchor)
                ++b;
            double total = 0;
            for (size_t i = a; i < b; ++i)
                total += graded(i);
            double run = 0;
            for (size_t i = a; i + 1 < b; ++i)
            {
                run += graded(i);
                Route[i + 1].z = detail::lerp(Route[a].z, Route[b].z, run / total);
            }
            a = b;
        }
    }

    bool inSlot(const Crevasse& c, double x, double y) const
    {
        const double r = c.yaw * genfield::dm::kPi / 180, cs = genfield::dm::cos(r), sn = genfield::dm::sin(r);
        const double dx = x - c.x, dy = y - c.y;
        const double along = dx * cs + dy * sn, across = -dx * sn + dy * cs;
        return std::abs(along) <= c.length / 2 && std::abs(across) <= c.width / 2;
    }

    void planCrevasses()
    {
        Crevasses.clear();
        int row = 0;
        for (double s = 0.47; s <= 0.61; s += 0.014, ++row)
            for (int k = 0; k < 2; ++k)
            {
                Crevasse c;
                c.id = genfield::mix(Seed ^ genfield::mix(0xC4E7A55Eull + uint64_t(row) * 8 + uint64_t(k)));
                const double j = detail::unitHash(Seed, row, k, 0xC1);
                const double w = centre(s) - 0.17 + 0.12 * k + 0.05 * (j - 0.5);
                c.x = xOf(s + 0.004 * (detail::unitHash(Seed, row, k, 0xC2) - 0.5));
                c.y = yOf(w);
                c.yaw = 90 + 24 * (detail::unitHash(Seed, row, k, 0xC3) - 0.5); // Across the flow.
                c.length = 260 + 220 * detail::unitHash(Seed, row, k, 0xC4);
                c.width = 70;
                // Sample without crevasses: the slot itself does not change the ice it sits in.
                const Spot o = at(c.x, c.y);
                c.present = o.ice >= 90 && o.track < 0.01;
                c.exposed = c.present && o.snow < 25;
                Crevasses.push_back(c);
            }
    }

    void addBox(SolidKind kind, uint64_t id, double x, double y, double yaw, double hx, double hy, double height, double sink)
    {
        // The base follows the lowest surface under the footprint, so no edge floats.
        double lo = 1e18, hi = -1e18;
        const double r = yaw * genfield::dm::kPi / 180, cs = genfield::dm::cos(r), sn = genfield::dm::sin(r);
        for (int a = -1; a <= 1; ++a)
            for (int b = -1; b <= 1; ++b)
            {
                const double lx = a * hx, ly = b * hy;
                const double z = surfaceZ(x + lx * cs - ly * sn, y + lx * sn + ly * cs);
                lo = std::min(lo, z), hi = std::max(hi, z);
            }
        Solid o;
        o.id = id, o.kind = kind, o.x = x, o.y = y, o.yaw = yaw, o.hx = hx, o.hy = hy;
        const double base = lo - sink, top = hi + height;
        o.z = (base + top) / 2, o.hz = (top - base) / 2;
        Solids.push_back(o);
    }

    void planSolids()
    {
        Solids.clear();
        // Exposed crevasses get ice lips on both sides and both ends, taller than a step, so the
        // slot reads and no horse can enter it from any direction.
        for (const Crevasse& c : Crevasses)
            if (c.exposed)
            {
                const double r = c.yaw * genfield::dm::kPi / 180, ax = genfield::dm::cos(r), ay = genfield::dm::sin(r), nx = -ay, ny = ax;
                for (int side = -1; side <= 1; side += 2)
                {
                    const double off = c.width / 2 + 15, end = c.length / 2 + 15;
                    addBox(SolidKind::CrevasseLip, genfield::mix(c.id ^ uint64_t(side + 2)), c.x + nx * off * side, c.y + ny * off * side, c.yaw, c.length / 2,
                           15, 60, 10);
                    addBox(SolidKind::CrevasseLip, genfield::mix(c.id ^ uint64_t(side + 6)), c.x + ax * end * side, c.y + ay * end * side, c.yaw, 15,
                           c.width / 2 + 30, 60, 10);
                }
            }
        // Seracs where the glacier breaks over the step, on the far side of the trough.
        int n = 0;
        for (double s = 0.475; s <= 0.605; s += 0.026)
            for (double w = 0.14; w <= 0.30; w += 0.06, ++n)
            {
                const double x = xOf(s + 0.006 * (detail::unitHash(Seed, n, 0, 0x5E) - 0.5)), y = yOf(w + 0.02 * (detail::unitHash(Seed, n, 1, 0x5E) - 0.5));
                const Spot o = at(x, y);
                if (o.ice < 120 || o.track > 0)
                    continue;
                const double size = 60 + 50 * detail::unitHash(Seed, n, 2, 0x5E);
                addBox(SolidKind::Serac, genfield::mix(0x5E7Aull ^ uint64_t(n) ^ Seed), x, y, 360 * detail::unitHash(Seed, n, 3, 0x5E), size, size * 0.8,
                       size * 1.6, 15);
            }
        // A blue ice block where the tongue ends.
        if (st < 1 && st > sm)
        {
            const double x = xOf(st + 0.01), y = yOf(centre(st) - 0.08);
            if (at(x, y).track < 0.01)
                addBox(SolidKind::BlueIceBlock, genfield::mix(0xB1CEull ^ Seed), x, y, 20, 80, 60, 140, 15);
        }
        // Icebergs calve into the lake when the tongue reaches it.
        if (st < sl + 0.1)
            for (int k = 0; k < 3; ++k)
            {
                const double x = xOf(sl + 0.02 * (k - 1)), y = yOf(wl + 0.04 * (detail::unitHash(Seed, k, 0, 0x1B) - 0.5));
                if (!inLake(sOf(x), wOf(y)) || at(x, y).track > 0)
                    continue;
                const double size = 50 + 30 * detail::unitHash(Seed, k, 1, 0x1B);
                addBox(SolidKind::Iceberg, genfield::mix(0x1CEBull ^ uint64_t(k) ^ Seed), x, y, 90 * k, size, size * 0.7, 70, 40);
            }
    }

    Layout L;
    Params P;
    Ice I;
    Ledger Ledgered;
    uint64_t Seed = 41, TransectDigest = 0;
    std::string Error;
    double sm = 0.3, sl = 0.4, wl = 0.3, st = 1, ss = 1, lakeLevel = 0;
    std::vector<Point> Route;
    std::vector<Crevasse> Crevasses;
    std::vector<Solid> Solids;
};

// ---------------------------------------------------------------------------------------------
// Tile meshes. Flat-shaded triangles, one colour each, in world coordinates.

struct Mesh
{
    std::vector<Point> positions; // Three per triangle.
    std::vector<genfield::Rgb> colours;
    std::vector<Kind> kinds;      // One per triangle.
    size_t triangles() const { return kinds.size(); }
};

struct Tile
{
    int index = 0;
    double cell = 100;
    double x0 = 0, x1 = 0;
    Mesh ground; // Collides: the same triangles are drawn and walked on.
    size_t surface = 0; // Triangles before this are the top surface; the rest are the skirts.
    Mesh water;  // Open water surfaces, drawn only.
};

inline double tileCell(const Layout& l, int t) { return t < 0 || t >= int(l.cells.size()) ? 0 : l.cells[size_t(t)]; }

// The height a tile uses at a lattice vertex. A vertex on a seam with a coarser neighbour lies on
// the neighbour's edge, interpolated between its vertices, so the two meshes meet with no crack.
inline double vertexZ(const Pass& p, int t, double x, double y, bool leftEdge, bool rightEdge)
{
    const Layout& l = p.layout();
    double coarse = tileCell(l, t);
    if (leftEdge)
        coarse = std::max(coarse, tileCell(l, t - 1));
    if (rightEdge)
        coarse = std::max(coarse, tileCell(l, t + 1));
    if ((leftEdge || rightEdge) && coarse > tileCell(l, t))
    {
        const double v = (y - l.originY) / coarse;
        const double j0 = std::floor(v + 1e-9);
        const double t0 = v - j0;
        const double ya = l.originY + j0 * coarse, yb = std::min(ya + coarse, l.originY + l.width);
        if (t0 < 1e-9)
            return p.surfaceZ(x, ya);
        return detail::lerp(p.surfaceZ(x, ya), p.surfaceZ(x, yb), t0);
    }
    return p.surfaceZ(x, y);
}

inline Tile buildTile(const Pass& p, int t)
{
    Tile out;
    const Layout& l = p.layout();
    out.index = t, out.cell = tileCell(l, t);
    out.x0 = l.originX + t * l.tile, out.x1 = out.x0 + l.tile;
    const int nx = int(std::lround(l.tile / out.cell)), ny = int(std::lround(l.width / out.cell));
    std::vector<double> z(size_t((nx + 1) * (ny + 1)));
    auto X = [&](int i) { return out.x0 + i * out.cell; };
    auto Y = [&](int j) { return l.originY + j * out.cell; };
    for (int j = 0; j <= ny; ++j)
        for (int i = 0; i <= nx; ++i)
            z[size_t(j * (nx + 1) + i)] = vertexZ(p, t, X(i), Y(j), i == 0, i == nx);
    auto Z = [&](int i, int j) { return z[size_t(j * (nx + 1) + i)]; };
    auto tri = [](Mesh& m, Point a, Point b, Point c, Kind k, genfield::Rgb col) {
        m.positions.push_back(a), m.positions.push_back(b), m.positions.push_back(c);
        m.colours.push_back(col), m.kinds.push_back(k);
    };
    auto shade = [&](Kind k, double cx, double cy) {
        // A small per-facet variation, keyed by position, gives the low-poly facets.
        genfield::Rgb c = colourOf(k);
        const double v = 0.94 + 0.08 * detail::unitHash(p.seed(), int64_t(std::floor(cx / 50)), int64_t(std::floor(cy / 50)), 0xFA);
        auto ch = [&](uint8_t u) { return uint8_t(std::clamp(u * v, 0.0, 255.0)); };
        return genfield::Rgb{ch(c.r), ch(c.g), ch(c.b)};
    };
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i)
        {
            const Point a{X(i), Y(j), Z(i, j)}, b{X(i + 1), Y(j), Z(i + 1, j)}, c{X(i + 1), Y(j + 1), Z(i + 1, j + 1)}, d{X(i), Y(j + 1), Z(i, j + 1)};
            // Counter-clockwise seen from above in Unreal's left-handed frame: a, c, b.
            for (const auto& [p0, p1, p2] : {std::array<Point, 3>{a, c, b}, std::array<Point, 3>{a, d, c}})
            {
                const double cx = (p0.x + p1.x + p2.x) / 3, cy = (p0.y + p1.y + p2.y) / 3;
                const Spot o = p.at(cx, cy);
                tri(out.ground, p0, p1, p2, o.kind, shade(o.kind, cx, cy));
                if (o.water >= 0)
                {
                    const Point w0{p0.x, p0.y, o.water}, w1{p1.x, p1.y, o.water}, w2{p2.x, p2.y, o.water};
                    tri(out.water, w0, w1, w2, o.kind, colourOf(o.kind));
                }
            }
        }
    out.surface = out.ground.triangles();
    // Skirts down to the arena floor along the pass's outer edges: a diorama's cut side.
    const genfield::Rgb side = genfield::detail::hex(0x6B645C);
    auto skirt = [&](Point a, Point b) {
        const Point a0{a.x, a.y, 0}, b0{b.x, b.y, 0};
        tri(out.ground, a, b0, b, Kind::Rock, side);
        tri(out.ground, a, a0, b0, Kind::Rock, side);
    };
    for (int i = 0; i < nx; ++i)
    {
        skirt({X(i + 1), Y(0), Z(i + 1, 0)}, {X(i), Y(0), Z(i, 0)});
        skirt({X(i), Y(ny), Z(i, ny)}, {X(i + 1), Y(ny), Z(i + 1, ny)});
    }
    if (t == 0)
        for (int j = 0; j < ny; ++j)
            skirt({X(0), Y(j), Z(0, j)}, {X(0), Y(j + 1), Z(0, j + 1)});
    if (t + 1 == int(l.cells.size()))
        for (int j = 0; j < ny; ++j)
            skirt({X(nx), Y(j + 1), Z(nx, j + 1)}, {X(nx), Y(j), Z(nx, j)});
    return out;
}

// The height of a tile's ground mesh under (x, y), from its triangles: what the collision says.
inline double meshZ(const Tile& tile, double x, double y)
{
    const double c = tile.cell;
    const Mesh& m = tile.ground;
    double best = -1e18;
    for (size_t k = 0; k < tile.surface; ++k)
    {
        const Point& a = m.positions[k * 3];
        const Point& b = m.positions[k * 3 + 1];
        const Point& d = m.positions[k * 3 + 2];
        if (std::max({a.x, b.x, d.x}) < x - 1e-6 || std::min({a.x, b.x, d.x}) > x + 1e-6 || std::max({a.y, b.y, d.y}) < y - 1e-6 ||
            std::min({a.y, b.y, d.y}) > y + 1e-6 || std::max({a.x, b.x, d.x}) - std::min({a.x, b.x, d.x}) > c * 1.5 + 1e-6)
            continue;
        const double det = (b.y - d.y) * (a.x - d.x) + (d.x - b.x) * (a.y - d.y);
        if (std::abs(det) < 1e-9)
            continue;
        const double l1 = ((b.y - d.y) * (x - d.x) + (d.x - b.x) * (y - d.y)) / det;
        const double l2 = ((d.y - a.y) * (x - d.x) + (a.x - d.x) * (y - d.y)) / det;
        const double l3 = 1 - l1 - l2;
        if (l1 < -1e-9 || l2 < -1e-9 || l3 < -1e-9)
            continue;
        best = std::max(best, l1 * a.z + l2 * b.z + l3 * d.z);
    }
    return best;
}

} // namespace alpine

GENFIELD_EXACT_END
