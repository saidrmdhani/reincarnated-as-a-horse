#pragma once
// WarmRegions: rainforest, savanna, dune desert and salt basin (issue #38). Plain C++20 with no
// Unreal types, so Tools/WarmRegions/tests.cpp runs it offline and every peer, the dedicated server
// included, shapes the same warm ground from the same inputs.
//
// Climate   Rainfall, groundwater saturation, warmth, sand supply, relief and the plant population
//           come from a planet snapshot (Planet, read the way PlanetGround #71 reads it). A Shadow is
//           a real rain shadow on the planet: wet windward cells, a crest, then a lee that falls to a
//           drainage end. The Ride lays that transect along the field's U, one station per 10 m
//           patch, and interpolates the planet between them, so the ride crosses the planet's own
//           rain shadow in a minute.
// Water     An oasis exists only where the planet holds groundwater that its rain cannot explain
//           (a spring). A salt pan exists only at the end of a closed drainage basin (a planet cell
//           with no lower neighbour on land). Neither is ever decorative: no spring, no pool.
// Ground    WarmGround wraps the field's ground and adds crescent dunes, long dunes, blowouts, the
//           spring hollow and sinkholes, and flattens the pan. The relief fades to nothing on the
//           trail, the keep-out and the field rim, so the route stays clear and the arena join holds.
// Life      Succession (#37) owns population, lineage, ages and collision of trees and cover. This
//           slice registers the warm families and biomes (B11-B14) through its registry, and tells
//           it each patch's warm region. BiomeRecipes presets (#68) place them, using MeadowCover's
//           dry grass (#64), RockCover's stones (#65) and WoodlandCover's trunks and canopies (#66).
// Forms     Only the missing forms are new: emergent trees, layered canopies, tree ferns, vines,
//           flat-topped thorn trees, swollen trunks and column cacti (drawn for Succession's trees),
//           and tufted grass, thorn scrub, spiky shrubs, rosettes, paddle succulents, broad leaves
//           and spring reeds (this slice's own non-solid cover).
//
// Seams for siblings that are not merged yet: groundwater, drainage ends and karst are read
// directly from planet::Cell (`ground`, `down`, `karst()`), where #35 Watercourse will supply
// springs and basins; exposed rock reads elevation and sediment, where #34 Strata will supply rock
// layers. Each is one function below (readCell) so either sibling can replace it.
//
// Units are centimetres and field-local U/V, as in the field. Every random choice draws from a
// stable id with its own salt, never from call order, so tiles built in any order agree.
#include "Features/PlanetGround/PlanetGround.h"
#include "Features/Succession/Succession.h"
#include "Foundation/LowPoly.h"

#include <array>
#include <functional>
#include <memory>

// Placement thresholds must round the same on every peer: no FMA contraction (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace warm
{

// Changing a rule below changes every warm region. Bump with it.
inline constexpr uint32_t kVersion = 1;

namespace detail
{
using genfield::detail::clamp01;
using genfield::detail::lerp;
using genfield::detail::smoothstep;
inline double smooth01(double t)
{
    t = clamp01(t);
    return t * t * (3 - 2 * t);
}
inline double chance(uint64_t id, uint64_t salt) { return genfield::unit(genfield::mix(id ^ salt)); }
inline double length(double x, double y) { return std::sqrt(x * x + y * y); }
inline constexpr double kPi = 3.14159265358979323846;
inline constexpr uint32_t kDuneLayer = genfield::layerId("WarmDunes"), kFormLayer = genfield::layerId("WarmForms"),
                          kFeatureLayer = genfield::layerId("WarmFeatures");
} // namespace detail

// ---------------------------------------------------------------------------------------------
// Climate. Every value is 0-1.

struct Climate
{
    double rain = 0;        // Mean rain / 0.1 (PlanetGround's wetness divisor), capped at 1.
    double saturation = 0;  // Groundwater / 0.4.
    double warmth = 0;      // (temperature - 5 C) / 25 C.
    double sand = 0;        // Loose sediment the wind can move: sediment depth times aridity.
    double relief = 0;      // Elevation / 2500 m.
    double population = 1;  // The planet's plant population where a lineage lives, 0 where none does.
    double basin = 0;       // 1 at the end of a closed drainage basin on land.
    double spring = 0;      // Groundwater the local rain cannot explain.
    double karst = 0;       // Soluble ground that drains underground.
    bool operator==(const Climate&) const = default;
};

inline Climate mixClimate(const Climate& a, const Climate& b, double t)
{
    using detail::lerp;
    return {lerp(a.rain, b.rain, t),     lerp(a.saturation, b.saturation, t), lerp(a.warmth, b.warmth, t),
            lerp(a.sand, b.sand, t),     lerp(a.relief, b.relief, t),         lerp(a.population, b.population, t),
            lerp(a.basin, b.basin, t),   lerp(a.spring, b.spring, t),         lerp(a.karst, b.karst, t)};
}

inline double aridity(double rain) { return detail::clamp01(1 - rain / 0.5); }

// ---------------------------------------------------------------------------------------------
// The planet seam: what one planet cell says. #35 (springs, closed basins) and #34 (exposed rock)
// can replace this function when they land.

struct CellReading
{
    Climate climate;
    double elevation = 0, temperature = 0, meanRain = 0, groundwater = 0, sediment = 0;
};

inline CellReading readCell(const planet::World& w, int i)
{
    const planet::Cell& c = w.cells[size_t(i)];
    CellReading r;
    r.elevation = c.h, r.temperature = c.temp, r.meanRain = c.meanRain, r.groundwater = c.ground, r.sediment = c.sediment;
    Climate& k = r.climate;
    k.rain = detail::clamp01(c.meanRain / 0.1);
    k.saturation = detail::clamp01(c.ground / 0.4);
    k.warmth = detail::clamp01((c.temp - 5) / 25);
    const double depth = std::max(0.0, c.sediment) / (std::max(0.0, c.sediment) + 300);
    k.sand = c.h > 0 ? depth * aridity(k.rain) : 0;
    k.relief = detail::clamp01(c.h / 2500);
    k.population = c.h > 0 && c.lineage != 0 ? detail::clamp01(c.plants) : 0;
    k.basin = c.h > 0 && c.down < 0 ? 1 : 0;
    // Groundwater above 0.15 surfacing where rain is under 0.06 per tick: a spring, not wet ground.
    k.spring = c.h > 0 ? detail::smoothstep(0.15, 0.35, c.ground) * detail::clamp01((0.6 - k.rain) / 0.3) : 0;
    k.karst = c.h > 0 && c.karst() ? 1 : 0;
    return r;
}

// The planet's climate at a direction, interpolated over its triangle like PlanetGround does.
inline Climate readAt(const planet::World& w, planet::V p)
{
    Climate out;
    double Climate::*members[] = {&Climate::rain,       &Climate::saturation, &Climate::warmth, &Climate::sand,  &Climate::relief,
                                  &Climate::population, &Climate::basin,      &Climate::spring, &Climate::karst};
    for (double Climate::*m : members)
        out.*m = w.grid.field(p, [&](int j) { return readCell(w, j).climate.*m; });
    return out;
}

// The cell the planet's air moves to next from cell a (planet::World::weather's own rule).
inline int windNext(const planet::World& w, int a)
{
    const planet::V p = w.grid.points[size_t(a)];
    const planet::V wind = planet::V{0, 0, 1}.cross(p) * (std::abs(p.z) > .32 && std::abs(p.z) < .72 ? 1 : -1);
    int next = a;
    for (int j : w.grid.links[size_t(a)])
        if (wind.dot(w.grid.points[size_t(j)]) > wind.dot(w.grid.points[size_t(next)]))
            next = j;
    return next;
}

// ---------------------------------------------------------------------------------------------
// A rain shadow on the planet: up to two windward cells whose air reaches the crest, the crest,
// and up to three lee cells, each lower than the last, ending where the drainage ends if it can.

struct Shadow
{
    std::string error;
    std::vector<int> cells; // Windward first, lee last.
    int crest = -1;         // Index into cells.
    double score = 0;
    bool ok() const { return error.empty(); }
};

inline Shadow findRainShadow(const planet::World& w)
{
    Shadow best;
    best.score = -1e300;
    auto land = [&](int i) { return w.cells[size_t(i)].h > 0; };
    auto read = [&](int i) { return readCell(w, i).climate; };
    for (int crest = 0; crest < w.size(); ++crest)
    {
        if (!land(crest))
            continue;
        const double crestH = w.cells[size_t(crest)].h;
        // The wettest windward cell whose air reaches the crest, and one more upwind of it.
        int w1 = -1;
        for (int j : w.grid.links[size_t(crest)])
            if (land(j) && w.cells[size_t(j)].h < crestH && windNext(w, j) == crest && (w1 < 0 || read(j).rain > read(w1).rain))
                w1 = j;
        if (w1 < 0 || read(w1).rain < 0.6 || read(w1).warmth < 0.5)
            continue;
        int w0 = -1;
        for (int j : w.grid.links[size_t(w1)])
            if (land(j) && j != crest && windNext(w, j) == w1 && w.cells[size_t(j)].h < w.cells[size_t(w1)].h &&
                (w0 < 0 || read(j).rain > read(w0).rain))
                w0 = j;
        std::vector<int> windward;
        if (w0 >= 0 && read(w0).warmth >= 0.5)
            windward.push_back(w0);
        windward.push_back(w1);
        // Every descending lee path of one to three cells.
        std::vector<int> lee;
        std::function<void(int)> walk = [&](int from) {
            if (!lee.empty())
            {
                double leeRain = 0, sand = 0, spring = 0, warmth = 0;
                for (int c : lee)
                {
                    const Climate k = read(c);
                    leeRain += k.rain / double(lee.size());
                    sand = std::max(sand, k.sand), spring = std::max(spring, k.spring), warmth += k.warmth / double(lee.size());
                }
                const Climate last = read(lee.back());
                if (leeRain < 0.5 && last.warmth >= 0.45)
                {
                    const double score = 2 * read(windward.back()).rain - 2 * leeRain + 1.5 * sand + 1.0 * last.basin + 1.0 * spring +
                                         0.5 * warmth + 0.15 * double(lee.size() + windward.size());
                    if (score > best.score)
                    {
                        best.score = score;
                        best.cells = windward;
                        best.crest = int(windward.size());
                        best.cells.push_back(crest);
                        best.cells.insert(best.cells.end(), lee.begin(), lee.end());
                    }
                }
            }
            if (lee.size() >= 3)
                return;
            for (int j : w.grid.links[size_t(from)])
                if (land(j) && w.cells[size_t(j)].h < w.cells[size_t(from)].h && j != w1 && (windward.size() < 2 || j != windward[0]) &&
                    std::find(lee.begin(), lee.end(), j) == lee.end())
                {
                    lee.push_back(j);
                    walk(j);
                    lee.pop_back();
                }
        };
        walk(crest);
    }
    if (best.cells.empty())
    {
        Shadow none;
        none.error = "the planet has no warm rain shadow: no wet windward slope with a drier, warm lee";
        return none;
    }
    return best;
}

// ---------------------------------------------------------------------------------------------
// Profile: the climate along field U, piecewise linear between samples.

struct Profile
{
    std::vector<double> u;      // Field-local U, increasing.
    std::vector<Climate> at;
    Climate operator()(double x) const
    {
        if (u.empty())
            return {};
        if (x <= u.front())
            return at.front();
        if (x >= u.back())
            return at.back();
        const size_t i = size_t(std::upper_bound(u.begin(), u.end(), x) - u.begin()) - 1;
        return mixClimate(at[i], at[i + 1], (x - u[i]) / (u[i + 1] - u[i]));
    }
    uint64_t digest() const
    {
        uint64_t h = genfield::mix(kVersion ^ (uint64_t(u.size()) << 32));
        for (size_t i = 0; i < u.size(); ++i)
            for (double v : {u[i], at[i].rain, at[i].saturation, at[i].warmth, at[i].sand, at[i].relief, at[i].population, at[i].basin, at[i].spring, at[i].karst})
                h = genfield::mix(h ^ uint64_t(std::llround(v * 1e6)));
        return h;
    }
};

// Station k sits at the centre of the k-th of n equal stretches of the field's width.
inline double stationU(const genfield::Layout& l, size_t k, size_t n) { return (double(k) + 0.5) / double(n) * genfield::detail::width(l); }

// Climates given per station, for tests and authored rides.
inline Profile profileFromStations(const std::vector<Climate>& stations, const genfield::Layout& l)
{
    Profile p;
    for (size_t k = 0; k < stations.size(); ++k)
        p.u.push_back(stationU(l, k, stations.size())), p.at.push_back(stations[k]);
    return p;
}

// The planet along the shadow: stations at stretch centres, the great circle between them sampled
// eight times per patch through the planet's own interpolation.
inline Profile profileFromPlanet(const planet::World& w, const Shadow& s, const genfield::Layout& l)
{
    Profile p;
    if (!s.ok() || s.cells.empty())
        return p;
    const size_t n = s.cells.size();
    const int samples = std::max(2, l.patchesX * 8);
    const double width = genfield::detail::width(l);
    for (int i = 0; i <= samples; ++i)
    {
        const double x = width * i / samples;
        planet::V at = w.grid.points[size_t(s.cells.front())];
        if (x >= stationU(l, n - 1, n))
            at = w.grid.points[size_t(s.cells.back())];
        else if (x > stationU(l, 0, n))
        {
            size_t k = 0;
            while (k + 2 < n && x > stationU(l, k + 1, n))
                ++k;
            const double t = (x - stationU(l, k, n)) / (stationU(l, k + 1, n) - stationU(l, k, n));
            at = (w.grid.points[size_t(s.cells[k])] * (1 - t) + w.grid.points[size_t(s.cells[k + 1])] * t).unit();
        }
        p.u.push_back(x);
        p.at.push_back(readAt(w, at));
    }
    return p;
}

// ---------------------------------------------------------------------------------------------
// Regions. Inventory B11-B14. Temperate patches are left to Succession's stock biomes.

enum class Region : uint8_t
{
    Temperate,        // Too cool for this slice.
    Unsettled,        // Warm, but no plant lineage has reached it on the planet: bare ground.
    Rainforest,       // B11
    CloudForest,      // B11
    SeasonalWoodland, // B12
    Savanna,          // B12
    StoneDesert,      // B14
    Badlands,         // B14
    DuneDesert,       // B13
    SaltBasin,        // B14
    Oasis,            // B13
    Count
};

inline const char* regionName(Region r)
{
    static const char* names[] = {"Temperate",   "Unsettled", "Rainforest", "CloudForest", "SeasonalWoodland", "Savanna",
                                  "StoneDesert", "Badlands",  "DuneDesert", "SaltBasin",   "Oasis"};
    return r < Region::Count ? names[uint8_t(r)] : "Unknown";
}
inline const char* regionCode(Region r)
{
    static const char* codes[] = {"-", "-", "B11", "B11", "B12", "B12", "B14", "B14", "B13", "B14", "B13"};
    return r < Region::Count ? codes[uint8_t(r)] : "-";
}

inline Region classify(const Climate& c)
{
    if (c.warmth < 0.45)
        return Region::Temperate;
    if (c.population < 0.05)
        return Region::Unsettled;
    if (c.rain < 0.35)
    {
        if (c.spring >= 0.5)
            return Region::Oasis;
        if (c.basin >= 0.5)
            return Region::SaltBasin;
        if (c.sand >= 0.4)
            return Region::DuneDesert;
        return c.relief >= 0.4 ? Region::Badlands : Region::StoneDesert;
    }
    if (c.rain >= 0.7)
        return c.relief >= 0.3 || c.warmth < 0.6 ? Region::CloudForest : Region::Rainforest;
    return c.rain >= 0.5 ? Region::SeasonalWoodland : Region::Savanna;
}

// Succession classifies a patch by its habitat window. A warm patch carries its region as an
// openness code outside the stock range (stock windows end at 2), so stock biomes never claim a
// warm patch and warm biomes never claim a temperate one. Openness is read only for classification.
inline constexpr double kCodeBase = 10;
inline double regionOpenness(Region r) { return kCodeBase + double(uint8_t(r)); }

// ---------------------------------------------------------------------------------------------
// Water and landforms. Inventory T08 (sand sheets, crescent dunes, long dunes, blowouts) and T09
// (dry lake bed, salt pan, sinkhole, shallow playa).

struct Spring
{
    uint64_t id = 0;
    double x = 0, y = 0;     // World.
    double strength = 0;     // The planet's spring weight, 0.5-1.
    double pool = 120;       // Visible water radius, cm.
    double hollow = 230;     // Radius of the dip that holds it.
    double depth = 34;       // Depth of the dip at the centre.
    int side = 1;            // Which side of the trail, +1 towards +V.
    double trailX = 0, trailY = 0; // Where the seep line leaves the trail's shoulder.
};

struct SplitRock
{
    uint64_t id = 0;
    double x = 0, y = 0, yaw = 0; // The crack runs along yaw, pointing at the spring.
    double halfLength = 55, halfWidth = 34, height = 150, gap = 28;
};

struct Pan
{
    uint64_t id = 0;
    double x = 0, y = 0;
    double ax = 330, ay = 170; // Semi-axes along U and V.
    double level = 0;          // World Z of the flat crust.
    double saturation = 0;     // Groundwater under it: how wet the wet season makes it.
};

struct Sinkhole
{
    uint64_t id = 0;
    double x = 0, y = 0, radius = 170, depth = 45;
};

enum class DuneKind : uint8_t { Crescent, Long, Blowout };
inline const char* duneName(DuneKind k)
{
    static const char* n[] = {"crescent dune", "long dune", "blowout"};
    return n[uint8_t(k)];
}

struct Dune
{
    uint64_t id = 0;
    DuneKind kind = DuneKind::Crescent;
    double x = 0, y = 0, yaw = 0;           // yaw: the wind's heading, degrees from +X.
    double length = 300, width = 380, height = 45;
    // Half the footprint; a blowout's rim ring reaches out to 1.4 times its radius.
    double reach() const { return kind == DuneKind::Blowout ? 0.7 * width : 0.5 * std::max(length, width); }
};

// ---------------------------------------------------------------------------------------------
// The ride: a profile laid on one field, with its water and landforms. Immutable and shared.

struct StationInfo
{
    int cell = -1; // Planet cell, or -1 for an authored station.
    CellReading reading;
};

class Ride
{
public:
    // `base` is the field before WarmGround wraps it: its own ground, or the fixture preset.
    static std::shared_ptr<const Ride> make(const genfield::Field& base, Profile profile, std::vector<StationInfo> stations = {})
    {
        auto r = std::shared_ptr<Ride>(new Ride);
        r->L = base.layout;
        r->Seed = base.seed;
        r->P = std::move(profile);
        r->Stations = std::move(stations);
        r->Base = base;
        r->place();
        return r;
    }

    const genfield::Layout& layout() const { return L; }
    uint64_t seed() const { return Seed; }
    const Profile& profile() const { return P; }
    const std::vector<StationInfo>& stations() const { return Stations; }
    const std::vector<Spring>& springs() const { return Springs; }
    const std::vector<SplitRock>& splitRocks() const { return Rocks; }
    const std::vector<Pan>& pans() const { return Pans; }
    const std::vector<Sinkhole>& sinkholes() const { return Sinks; }
    const std::vector<Dune>& dunes() const { return Dunes; }
    const genfield::Field& base() const { return Base; }

    bool matches(const genfield::Field& f) const
    {
        const genfield::Layout& a = f.layout;
        return f.seed == Seed && a.originX == L.originX && a.originY == L.originY && a.patchesX == L.patchesX && a.patchesY == L.patchesY &&
               a.patchSize == L.patchSize && a.cell == L.cell;
    }

    Climate climate(double x) const { return P(x - L.originX); }
    Region patchRegion(int64_t px) const { return classify(P((double(px) + 0.5) * L.patchSize)); }
    Region regionAt(double x) const { return patchRegion(int64_t(std::floor((x - L.originX) / L.patchSize))); }

    // 0-1: foliage gathers within 6 m of a spring and along the seep line from the trail.
    double springPull(double x, double y) const
    {
        double best = 0;
        for (const Spring& s : Springs)
        {
            const double d = detail::length(x - s.x, y - s.y);
            best = std::max(best, detail::smooth01(1 - d / 600));
            // The seep: a band 1.2 m wide from the trail's shoulder to the pool.
            const double dx = s.x - s.trailX, dy = s.y - s.trailY, len = detail::length(dx, dy);
            const double t = std::clamp(((x - s.trailX) * dx + (y - s.trailY) * dy) / (len * len), 0.0, 1.0);
            const double off = detail::length(x - (s.trailX + t * dx), y - (s.trailY + t * dy));
            best = std::max(best, (0.45 + 0.45 * t) * detail::smooth01(1 - off / 120));
        }
        return best;
    }
    // True inside open water.
    bool inPool(double x, double y, double margin = 0) const
    {
        for (const Spring& s : Springs)
            if (detail::length(x - s.x, y - s.y) < s.pool + margin)
                return true;
        return false;
    }
    // 0 outside, 1 on the crust; the ellipse distance is under 1 inside.
    double panWeight(double x, double y, double* ellipse = nullptr) const
    {
        double best = 0, e = 1e9;
        for (const Pan& p : Pans)
        {
            const double d = detail::length((x - p.x) / p.ax, (y - p.y) / p.ay);
            e = std::min(e, d);
            best = std::max(best, detail::smoothstep(1.05, 0.85, d));
        }
        if (ellipse)
            *ellipse = e;
        return best;
    }

    // Landform relief added to the base ground before masking: dunes up, hollows down.
    double relief(double x, double y) const
    {
        double up = 0, down = 0;
        for (const Dune& d : Dunes)
        {
            const double r = d.reach();
            if (std::abs(x - d.x) > r || std::abs(y - d.y) > r)
                continue;
            const double yaw = d.yaw * detail::kPi / 180, c = genfield::dm::cos(yaw), s = genfield::dm::sin(yaw);
            const double a = (x - d.x) * c + (y - d.y) * s, b = -(x - d.x) * s + (y - d.y) * c; // a downwind, b across.
            if (d.kind == DuneKind::Crescent)
            {
                // A body with the lee middle carved out, leaving two horns pointing downwind.
                const double body = detail::smooth01(1 - detail::length(a / (0.5 * d.length), b / (0.5 * d.width)));
                const double carve = detail::smooth01(1 - detail::length((a - 0.42 * d.length) / (0.5 * d.length), b / (0.3 * d.width)));
                up += d.height * std::max(0.0, body - carve);
            }
            else if (d.kind == DuneKind::Long)
                up += d.height * detail::smooth01(1 - std::abs(b) / (0.5 * d.width)) * detail::smooth01(1 - (a / (0.5 * d.length)) * (a / (0.5 * d.length)));
            else
            {
                const double q = detail::length(a, b) / (0.5 * d.width);
                down += d.height * detail::smooth01(1 - q);
                up += 0.5 * d.height * detail::smooth01(1 - std::abs(q - 1.1) / 0.3);
            }
        }
        for (const Spring& s : Springs)
            down += s.depth * detail::smooth01(1 - detail::length(x - s.x, y - s.y) / s.hollow);
        for (const Sinkhole& k : Sinks)
            down += k.depth * detail::smooth01(1 - detail::length(x - k.x, y - k.y) / k.radius);
        return std::min(up, 70.0) - down;
    }

    // How much of the ground shows sand, 0-1: the climate's supply and any dune.
    double sandCover(double x, double y) const
    {
        const Climate c = climate(x);
        double s = detail::clamp01((c.sand - 0.15) / 0.35);
        for (const Dune& d : Dunes)
            if (d.kind != DuneKind::Blowout && detail::length(x - d.x, y - d.y) < 0.55 * d.reach())
                s = std::max(s, 0.9);
        return s * (1 - springPull(x, y)) * (1 - panWeight(x, y));
    }

    // Whether the wet season floods the pan: the pan's groundwater and the ledger's climate now.
    static bool panWet(const Pan& p, uint32_t season, double moistureAnomaly)
    {
        const int quarter = int(season % uint32_t(succession::kSeasonsPerYear));
        return (quarter == 0 || quarter == 3) && p.saturation + moistureAnomaly >= 0.3;
    }

    uint64_t digest() const
    {
        auto mm = [](double cm) { return uint64_t(std::llround(cm * 10)); };
        uint64_t h = genfield::mix(P.digest() ^ Seed);
        // Every field that shapes ground or collision, each mixed in on its own.
        auto add = [&](std::initializer_list<uint64_t> values) {
            for (uint64_t v : values)
                h = genfield::mix(h ^ v);
        };
        for (const Spring& s : Springs)
            add({s.id, mm(s.x), mm(s.y), mm(s.pool), mm(s.hollow), mm(s.depth), mm(s.trailX), mm(s.trailY)});
        for (const SplitRock& k : Rocks)
            add({k.id, mm(k.x), mm(k.y), mm(k.yaw), mm(k.halfLength), mm(k.halfWidth), mm(k.height), mm(k.gap)});
        for (const Pan& p : Pans)
            add({p.id, mm(p.x), mm(p.y), mm(p.ax), mm(p.ay), mm(p.level), mm(p.saturation * 1000)});
        for (const Sinkhole& k : Sinks)
            add({k.id, mm(k.x), mm(k.y), mm(k.radius), mm(k.depth)});
        for (const Dune& d : Dunes)
            add({d.id, uint64_t(d.kind), mm(d.x), mm(d.y), mm(d.yaw), mm(d.length), mm(d.width), mm(d.height)});
        return h;
    }

private:
    Ride() = default;

    double baseHeight(double x, double y) const { return genfield::detail::height(Base, x, y); }
    double basePath(double x, double y) const { return genfield::sample(Base, x, y).path; }

    // Indices of profile samples where `value` peaks at 0.5 or more; a plateau counts once.
    template <class F>
    std::vector<size_t> peaks(F value) const
    {
        std::vector<size_t> out;
        for (size_t i = 0; i < P.u.size(); ++i)
        {
            const double v = value(P.at[i]);
            if (v < 0.5 || (i > 0 && value(P.at[i - 1]) >= v) || (i + 1 < P.u.size() && value(P.at[i + 1]) > v))
                continue;
            out.push_back(i);
        }
        return out;
    }

    // The side of the trail with more room at u, and the trail's centre there.
    int roomySide(double u, double& centre) const
    {
        centre = genfield::detail::pathCentre(L, u);
        const double depth = genfield::detail::depth(L);
        return centre >= depth - centre ? -1 : 1;
    }

    void place()
    {
        const double width = genfield::detail::width(L), depth = genfield::detail::depth(L);
        auto idAt = [&](uint64_t kind, double u) { return genfield::key(Base, detail::kFeatureLayer, int64_t(kind), int64_t(std::llround(u))); };
        // Springs: where the planet's groundwater surfaces in dry, warm ground.
        for (size_t i : peaks([](const Climate& c) { return c.warmth >= 0.45 && c.rain < 0.6 ? c.spring : 0.0; }))
        {
            Spring s;
            const double u = std::clamp(P.u[i], 300.0, width - 300);
            double centre = 0;
            s.side = roomySide(u, centre);
            const double v = centre + s.side * 300;
            if (v < s.hollow * 0.6 || v > depth - s.hollow * 0.6)
                continue; // No room beside the trail on this field.
            s.id = idAt(1, u);
            s.x = L.originX + u, s.y = L.originY + v, s.strength = P.at[i].spring;
            if (basePath(s.x, s.y) > 0 || genfield::sample(Base, s.x, s.y).exclusion > 0)
                continue;
            s.trailX = s.x, s.trailY = L.originY + centre + s.side * 150;
            Springs.push_back(s);
            // A split rock on the upwind side of the pool, its crack pointing at the water.
            SplitRock k;
            k.id = genfield::mix(s.id ^ 0x53706C6974ull);
            k.x = s.x - (s.pool + 140), k.y = s.y - s.side * 30, k.yaw = 0;
            Rocks.push_back(k);
        }
        // Pans: at the end of a closed basin, in dry ground (a closed basin in rain is a lake).
        for (size_t i : peaks([](const Climate& c) { return c.warmth >= 0.45 && c.rain < 0.6 ? c.basin : 0.0; }))
        {
            Pan p;
            const double u = std::clamp(P.u[i], p.ax + 60, width - p.ax - 60);
            double centre = 0;
            int side = roomySide(u, centre);
            for (const Spring& s : Springs)
                if (std::abs(s.x - L.originX - u) < 1000)
                    side = -s.side;
            // A pan is flat: it may reach across the trail's far shoulder, but not the spring's side.
            const double v = centre + side * 120;
            if (v < p.ay + 40 || v > depth - p.ay - 40)
                continue;
            p.id = idAt(2, u);
            p.x = L.originX + u, p.y = L.originY + v, p.saturation = P.at[i].saturation;
            double level = 1e300;
            for (double dy = -p.ay; dy <= p.ay; dy += 25)
                for (double dx = -p.ax; dx <= p.ax; dx += 25)
                    if (detail::length(dx / p.ax, dy / p.ay) <= 1)
                        level = std::min(level, baseHeight(p.x + dx, p.y + dy));
            p.level = level + 1;
            Pans.push_back(p);
        }
        // Sinkholes: soluble ground in a dry climate, kept clear of the water.
        for (size_t i : peaks([](const Climate& c) { return c.warmth >= 0.45 ? c.karst * aridity(c.rain) : 0.0; }))
        {
            Sinkhole k;
            const double u = std::clamp(P.u[i] + 250, 300.0, width - 300);
            double centre = 0;
            const int side = roomySide(u, centre);
            const double v = centre + side * (150 + 60 + k.radius);
            if (v < k.radius || v > depth - k.radius)
                continue;
            k.id = idAt(3, u);
            k.x = L.originX + u, k.y = L.originY + v;
            if (clearOfWater(k.x, k.y, k.radius + 100))
                Sinks.push_back(k);
        }
        // Dunes on a 2.6 m lattice of world cells, each with its own id.
        const double cell = 260;
        const auto cx0 = int64_t(std::floor(L.originX / cell)), cx1 = int64_t(std::floor((L.originX + width) / cell));
        const auto cy0 = int64_t(std::floor(L.originY / cell)), cy1 = int64_t(std::floor((L.originY + depth) / cell));
        for (int64_t cy = cy0; cy <= cy1; ++cy)
            for (int64_t cx = cx0; cx <= cx1; ++cx)
            {
                Dune d;
                d.id = genfield::key(Base, detail::kDuneLayer, cx, cy);
                d.x = (double(cx) + 0.2 + 0.6 * detail::chance(d.id, 0x78)) * cell;
                d.y = (double(cy) + 0.2 + 0.6 * detail::chance(d.id, 0x79)) * cell;
                const double u = d.x - L.originX, v = d.y - L.originY;
                if (u < 0 || u >= width || v < 0 || v >= depth)
                    continue;
                const Climate c = P(u);
                double keep = 0;
                if (c.sand >= 0.7)
                    d.kind = DuneKind::Long, keep = 0.75;
                else if (c.sand >= 0.3)
                    d.kind = DuneKind::Crescent, keep = 0.95 * detail::smoothstep(0.3, 0.5, c.sand);
                else if (c.sand >= 0.15 && c.rain >= 0.3)
                    d.kind = DuneKind::Blowout, keep = 0.35;
                if (c.warmth < 0.45 || detail::chance(d.id, 0x6B656570) >= keep)
                    continue;
                const double size = detail::chance(d.id, 0x73697A65);
                d.yaw = 24 * (detail::chance(d.id, 0x796177) - 0.5); // The wind blows along +U.
                if (d.kind == DuneKind::Crescent)
                    d.length = 280 + 80 * size, d.width = 320 + 100 * size, d.height = 26 + 14 * size;
                else if (d.kind == DuneKind::Long)
                    d.length = 600 + 160 * size, d.width = 240 + 60 * size, d.height = 32 + 14 * size;
                else
                    d.length = d.width = 300 + 100 * size, d.height = 16;
                // Keep the trail, the field's rim and the water clear. WarmGround's mask fades what
                // reaches the trail's shoulder or the rim.
                const double r = d.reach(), centre = genfield::detail::pathCentre(L, u);
                if (std::abs(v - centre) < 150 + 0.25 * r || u < 0.4 * r || u > width - 0.4 * r || v < 0.4 * r || v > depth - 0.4 * r)
                    continue;
                if (!clearOfWater(d.x, d.y, r + 60) || genfield::sample(Base, d.x, d.y).exclusion > 0)
                    continue;
                Dunes.push_back(d);
            }
    }

    bool clearOfWater(double x, double y, double r) const
    {
        for (const Spring& s : Springs)
            if (detail::length(x - s.x, y - s.y) < r + s.hollow)
                return false;
        for (const SplitRock& k : Rocks)
            if (detail::length(x - k.x, y - k.y) < r + 80)
                return false;
        for (const Pan& p : Pans)
            if (detail::length((x - p.x) / (p.ax + r), (y - p.y) / (p.ay + r)) < 1)
                return false;
        for (const Sinkhole& k : Sinks)
            if (detail::length(x - k.x, y - k.y) < r + k.radius)
                return false;
        return true;
    }

    genfield::Layout L;
    uint64_t Seed = 0;
    Profile P;
    std::vector<StationInfo> Stations;
    genfield::Field Base;
    std::vector<Spring> Springs;
    std::vector<SplitRock> Rocks;
    std::vector<Pan> Pans;
    std::vector<Sinkhole> Sinks;
    std::vector<Dune> Dunes;
};

// The ride for a planet snapshot on a field: the rain shadow it finds, laid along U.
struct PlanetRide
{
    std::string error;
    Shadow shadow;
    std::shared_ptr<const Ride> ride;
    bool ok() const { return error.empty() && ride != nullptr; }
};

inline PlanetRide ridePlanet(const planet::World& w, const genfield::Field& base)
{
    PlanetRide out;
    out.shadow = findRainShadow(w);
    if (!out.shadow.ok())
        return out.error = out.shadow.error, out;
    std::vector<StationInfo> info;
    for (int c : out.shadow.cells)
        info.push_back({c, readCell(w, c)});
    out.ride = Ride::make(base, profileFromPlanet(w, out.shadow, base.layout), std::move(info));
    return out;
}

// ---------------------------------------------------------------------------------------------
// The warm ground: the base ground plus landforms, faded out on the trail, keep-out and rim.

class WarmGround final : public genfield::Ground
{
public:
    explicit WarmGround(std::shared_ptr<const Ride> ride) : R(std::move(ride)) {}

    // How much of the landform relief a point keeps.
    double mask(double x, double y, const genfield::Sample& base) const
    {
        const genfield::Layout& l = R->layout();
        const double u = x - l.originX, v = y - l.originY;
        const double edge = std::min({u, genfield::detail::width(l) - u, v, genfield::detail::depth(l) - v});
        const double path = 1 - base.path;
        return path * path * detail::smoothstep(0, 150, edge) * (1 - detail::clamp01(base.exclusion));
    }

    double height(double x, double y) const override
    {
        const genfield::Field& b = R->base();
        const double h = genfield::detail::height(b, x, y);
        const double pan = R->panWeight(x, y);
        double relief = R->relief(x, y);
        if (relief != 0)
            relief *= mask(x, y, baseWeights(x, y));
        const double raised = h + relief;
        if (pan <= 0)
            return raised;
        double level = raised;
        for (const Pan& p : R->pans())
            if (detail::length((x - p.x) / p.ax, (y - p.y) / p.ay) < 1.1)
                level = p.level;
        return detail::lerp(raised, level, pan);
    }

    void weights(double x, double y, genfield::Sample& out) const override
    {
        const genfield::Sample s = baseWeights(x, y);
        out.path = s.path, out.exclusion = s.exclusion;
        const double sand = R->sandCover(x, y);
        out.soil = s.soil * (1 - 0.8 * sand);
        out.wetness = std::max(s.wetness * (1 - 0.6 * sand), 0.95 * R->springPull(x, y));
    }

    const Ride& ride() const { return *R; }

private:
    genfield::Sample baseWeights(double x, double y) const { return genfield::sample(R->base(), x, y); }
    std::shared_ptr<const Ride> R;
};

// The field with warm ground, keeping the base field's seed, preset and layout.
inline genfield::Field warmField(const std::shared_ptr<const Ride>& ride)
{
    genfield::Field f = ride->base();
    f.ground = std::make_shared<WarmGround>(ride);
    return f;
}

// ---------------------------------------------------------------------------------------------
// Succession registration. Inventory P07, P09 and P10 tree forms; B11-B14 presets.

// The art each warm family is drawn with. Succession grows them; this slice draws them.
enum class TreeForm : uint8_t { Emergent, Layered, TreeFern, FlatTopThorn, SwollenTrunk, ColumnCactus, OasisPalm, Count };

struct WarmFamily
{
    succession::Family family;
    TreeForm form;
    bool tropical; // P07 forms; otherwise arid (P09, P10) or the oasis palm.
};

inline std::vector<WarmFamily> warmFamilies()
{
    using G = succession::Group;
    using C = succession::CrownForm;
    using T = succession::TrunkForm;
    using R = succession::RootForm;
    // name, group, crown, trunk, roots, tiers, angle, crownRatio, height, wetOpt, wetWidth, drought, shade, flood, resprout, life, deciduous
    return {
        {{"EmergentTree", G::Broadleaf, C::Spreading, T::Straight, R::Buttress, 4, 70, 0.32, 2600, 0.88, 0.18, 0.1, 0.4, 0.3, 0.2, 1200, false}, TreeForm::Emergent, true},
        {{"LayeredCanopy", G::Broadleaf, C::Round, T::Straight, R::Buttress, 3, 75, 0.42, 1400, 0.82, 0.2, 0.2, 0.8, 0.3, 0.4, 800, false}, TreeForm::Layered, true},
        {{"TreeFern", G::Broadleaf, C::Slender, T::Straight, R::Hidden, 1, 40, 0.5, 420, 0.88, 0.18, 0.1, 0.95, 0.3, 0.3, 300, false}, TreeForm::TreeFern, true},
        {{"FlatTopThorn", G::Broadleaf, C::Spreading, T::Forked, R::Exposed, 2, 80, 0.85, 650, 0.3, 0.22, 0.9, 0.2, 0.1, 0.8, 700, true}, TreeForm::FlatTopThorn, false},
        {{"SwollenTrunk", G::Broadleaf, C::Round, T::Straight, R::RootBall, 2, 70, 0.5, 900, 0.35, 0.2, 0.95, 0.2, 0.05, 0.5, 2400, true}, TreeForm::SwollenTrunk, false},
        {{"ColumnCactus", G::Broadleaf, C::Columnar, T::Straight, R::Hidden, 1, 10, 0.12, 450, 0.1, 0.16, 1.0, 0.1, 0.0, 0.2, 900, false}, TreeForm::ColumnCactus, false},
        {{"OasisPalm", G::Riparian, C::Slender, T::Leaning, R::RootBall, 1, 30, 0.4, 900, 0.72, 0.25, 0.6, 0.4, 0.6, 0.5, 600, false}, TreeForm::OasisPalm, false},
    };
}

inline const WarmFamily* warmFamily(std::string_view name)
{
    static const std::vector<WarmFamily> all = warmFamilies();
    for (const WarmFamily& f : all)
        if (f.family.name == name)
            return &f;
    return nullptr;
}

// Colours. Visual only: a palette never moves a piece or a collision.
struct Palette
{
    uint32_t leaf = 0x3E6B2A, leafDry = 0x8A7A3A, bark = 0x5A4030, sand = 0xD9B97A, sandShade = 0xC29B5C;
    uint32_t crust = 0xE8E2D2, crustShade = 0xCFC6B2, water = 0x4F8A8C, rock = 0x9A7B5E, rockShade = 0x7D624A;
    uint32_t grass = 0xB9A15A, succulent = 0x5F8A5A, flower = 0xD8C040;
};

struct WarmPreset
{
    Region region = Region::Savanna;
    biome::Preset recipe;                                    // BiomeRecipes placement (#68).
    std::vector<std::pair<std::string, double>> families;   // Succession's eligible families.
    Palette palette;
};

inline std::vector<WarmPreset> warmPresets()
{
    std::vector<WarmPreset> out;
    auto add = [&](Region r, biome::Preset p, std::vector<std::pair<std::string, double>> fam, Palette pal = {}) {
        p.name = regionName(r);
        out.push_back({r, std::move(p), std::move(fam), pal});
    };
    biome::Preset p;
    // B11: dense, layered, little light on the ground.
    p = {}, p.grass = 0.45, p.flowers = 0.3, p.flowerDrift = 0.1, p.shadeTolerance = 0.4, p.rocks = 0.3;
    p.trees = 0.95, p.treeSpacing = 230, p.clearings = 0.1, p.broadleaf = 1, p.understory = 1, p.deadwood = 0.8, p.understoryCell = 80;
    add(Region::Rainforest, p, {{"LayeredCanopy", 3}, {"EmergentTree", 1}, {"TreeFern", 1.5}}, {0x2F5E24});
    p = {}, p.grass = 0.6, p.flowers = 0.4, p.flowerDrift = 0.15, p.shadeTolerance = 0.5, p.rocks = 0.6, p.boulderShare = 0.35;
    p.trees = 0.8, p.treeSpacing = 260, p.clearings = 0.15, p.broadleaf = 1, p.understory = 1, p.deadwood = 1, p.understoryCell = 70;
    add(Region::CloudForest, p, {{"TreeFern", 3}, {"LayeredCanopy", 2}, {"EmergentTree", 0.5}}, {0x3D6E3A});
    // B12: grass with trees in rain-fed stands, then thinly scattered.
    p = {}, p.dryGrass = true, p.grass = 1.0, p.grassSpacing = 30, p.flowers = 0.35, p.soilAffinity = 0.5, p.shadeTolerance = 0.6, p.rocks = 0.5;
    p.trees = 0.35, p.treeSpacing = 420, p.clearings = 0.35, p.broadleaf = 1, p.understory = 0.6, p.deadwood = 0.5;
    add(Region::SeasonalWoodland, p, {{"FlatTopThorn", 2}, {"SwollenTrunk", 1}, {"LayeredCanopy", 1}}, {0x6B7A2E});
    p = {}, p.dryGrass = true, p.grass = 1.2, p.grassSpacing = 32, p.flowers = 0.2, p.flowerDrift = 0.1, p.soilAffinity = 0.5, p.shadeTolerance = 0.7;
    p.rocks = 0.4, p.trees = 0.15, p.treeSpacing = 550, p.clearings = 0.6, p.broadleaf = 1, p.understory = 0.3, p.deadwood = 0.3;
    add(Region::Savanna, p, {{"FlatTopThorn", 3}, {"SwollenTrunk", 1}}, {0x7A7F35});
    // B14: stone, scrub and crust.
    p = {}, p.dryGrass = true, p.grass = 0.25, p.grassSpacing = 60, p.flowers = 0.05, p.flowerDrift = 0.05, p.soilAffinity = 0.8, p.shadeTolerance = 0.8;
    p.rocks = 2, p.boulderShare = 0.25, p.slabShare = 0.5, p.minGravel = 8, p.maxGravel = 18;
    p.trees = 0.15, p.treeSpacing = 550, p.clearings = 0.6, p.broadleaf = 1, p.understory = 0.2, p.deadwood = 0.15;
    add(Region::StoneDesert, p, {{"ColumnCactus", 3}, {"FlatTopThorn", 1}});
    p = {}, p.dryGrass = true, p.grass = 0.12, p.grassSpacing = 70, p.flowers = 0, p.soilAffinity = 0.9, p.shadeTolerance = 0.8;
    p.rocks = 2, p.rockSpacing = 240, p.boulderShare = 0.45, p.slabShare = 0.45, p.minGravel = 10, p.maxGravel = 24;
    p.trees = 0.02, p.treeSpacing = 600, p.clearings = 0.9, p.broadleaf = 1, p.understory = 0.1, p.deadwood = 0.1;
    add(Region::Badlands, p, {{"ColumnCactus", 1}}, {0x6B7A2E, 0x8A7A3A, 0x5A4030, 0xC8875A, 0xAA6E48});
    // B13: bare sand and the spring that breaks it.
    p = {}, p.dryGrass = true, p.grass = 0.06, p.grassSpacing = 80, p.flowers = 0, p.soilAffinity = 0.9, p.shadeTolerance = 0.9;
    p.rocks = 0.05, p.trees = 0.02, p.treeSpacing = 600, p.clearings = 0.9, p.broadleaf = 1, p.understory = 0.05, p.deadwood = 0.05;
    add(Region::DuneDesert, p, {{"ColumnCactus", 1}, {"FlatTopThorn", 0.5}});
    p = {}, p.dryGrass = true, p.grass = 0.1, p.grassSpacing = 70, p.flowers = 0, p.soilAffinity = 0.9, p.shadeTolerance = 0.9;
    p.rocks = 0.3, p.trees = 0.02, p.treeSpacing = 600, p.clearings = 0.9, p.broadleaf = 1, p.understory = 0.1, p.deadwood = 0.1;
    add(Region::SaltBasin, p, {{"FlatTopThorn", 1}});
    p = {}, p.grass = 1.0, p.flowers = 0.4, p.flowerDrift = 0.2, p.soilAffinity = 0.3, p.shadeTolerance = 0.6, p.rocks = 0.6;
    p.trees = 0.85, p.treeSpacing = 280, p.clearings = 0.15, p.broadleaf = 1, p.understory = 0.7, p.deadwood = 0.3, p.reedWetness = 0.5;
    add(Region::Oasis, p, {{"OasisPalm", 4}, {"FlatTopThorn", 0.5}});
    // Warm ground no lineage has reached: a little grass, no trees.
    p = {}, p.dryGrass = true, p.grass = 0.08, p.grassSpacing = 80, p.flowers = 0, p.rocks = 0.6, p.trees = 0, p.understory = 0, p.deadwood = 0;
    add(Region::Unsettled, p, {{"ColumnCactus", 1}});
    return out;
}

inline const WarmPreset* presetFor(const std::vector<WarmPreset>& presets, Region r)
{
    for (const WarmPreset& p : presets)
        if (p.region == r)
            return &p;
    return nullptr;
}

// Adds the warm families and biomes to a Succession registry through its own API. Idempotent.
inline void registerWith(succession::Registry& reg, const std::vector<WarmPreset>& presets = warmPresets())
{
    for (const WarmFamily& f : warmFamilies())
        reg.addFamily(f.family);
    for (const WarmPreset& p : presets)
    {
        succession::Biome b{p.recipe.name, regionCode(p.region), p.recipe, p.families};
        b.minMoisture = b.minWarmth = -1, b.maxMoisture = b.maxWarmth = 2;
        b.minOpen = regionOpenness(p.region) - 0.3, b.maxOpen = regionOpenness(p.region) + 0.3;
        reg.addBiome(std::move(b));
    }
}

// Authored overrides that keep Succession's trees and cover out of the water and off the rock.
inline std::vector<biome::Override> overridesFor(const Ride& r)
{
    std::vector<biome::Override> out;
    const genfield::Layout& l = r.layout();
    for (const Spring& s : r.springs())
        out.push_back({"Spring", s.x - l.originX, s.y - l.originY, s.x - l.originX, s.y - l.originY, s.pool + 40, true, true, true});
    for (const SplitRock& k : r.splitRocks())
        out.push_back({"SplitRock", k.x - l.originX, k.y - l.originY, k.x - l.originX, k.y - l.originY, 140, true, true, true});
    for (const Pan& p : r.pans())
        out.push_back({"Pan", p.x - l.originX - (p.ax - p.ay), p.y - l.originY, p.x - l.originX + (p.ax - p.ay), p.y - l.originY, p.ay, true, true, true});
    for (const Sinkhole& k : r.sinkholes())
        out.push_back({"Sinkhole", k.x - l.originX, k.y - l.originY, k.x - l.originX, k.y - l.originY, k.radius, true, true, true});
    return out;
}

// Succession's settings for a ride: the planet's moisture and warmth at every site, each patch's
// warm region as its openness code, and the water kept clear. Pure: the ride is immutable.
inline void applyTo(succession::Settings& s, std::shared_ptr<const Ride> ride)
{
    s.bands.clear();
    s.moisture = 0.5, s.warmth = 0.45, s.openness = 0.3, s.fieldWeight = 0.3;
    // The fixture's sightline to its hill would cut a lane through the rainforest; the trail
    // stays clear on its own. The water and rocks are kept clear instead.
    s.overrides = overridesFor(*ride);
    s.habitat = [ride](double x, double y, succession::Habitat& h) {
        const Climate c = ride->climate(x);
        const double local = h.moisture - 0.5; // The field's own wetness, as Succession added it.
        h.moisture = detail::clamp01(0.55 * c.rain + 0.45 * c.saturation + local + 0.6 * ride->springPull(x, y));
        h.warmth = c.warmth;
        const Region r = ride->regionAt(x);
        if (r != Region::Temperate)
            h.openness = regionOpenness(r);
    };
}

// ---------------------------------------------------------------------------------------------
// This slice's own cover: the warm forms Succession has no kind for. Never solid.

enum class Form : uint8_t { TuftedGrass, ThornScrub, SpikyShrub, Rosette, PaddleSucculent, BroadLeaf, Reed, Count };
inline const char* formName(Form f)
{
    static const char* n[] = {"tufted grass", "thorn scrub", "spiky shrub", "rosette", "paddle succulent", "broad leaves", "reeds"};
    return f < Form::Count ? n[uint8_t(f)] : "unknown";
}

struct FormItem
{
    uint64_t id = 0;
    Form kind = Form::TuftedGrass;
    double x = 0, y = 0, z = 0, yaw = 0, scale = 1;
    bool operator==(const FormItem&) const = default;
};

// The weight of each form in a climate, before density.
inline std::array<double, size_t(Form::Count)> formWeights(const Climate& c, double pull)
{
    using detail::smoothstep;
    std::array<double, size_t(Form::Count)> w{};
    const double r = c.rain;
    w[size_t(Form::TuftedGrass)] = smoothstep(0.08, 0.3, r) * smoothstep(0.8, 0.5, r);
    w[size_t(Form::ThornScrub)] = smoothstep(0.05, 0.2, r) * smoothstep(0.55, 0.35, r);
    w[size_t(Form::SpikyShrub)] = smoothstep(0.0, 0.08, r) * smoothstep(0.35, 0.15, r);
    w[size_t(Form::Rosette)] = smoothstep(0.35, 0.1, r);
    w[size_t(Form::PaddleSucculent)] = smoothstep(0.3, 0.08, r) * smoothstep(0.55, 0.75, c.warmth);
    w[size_t(Form::BroadLeaf)] = smoothstep(0.55, 0.8, r);
    w[size_t(Form::Reed)] = 3 * smoothstep(0.4, 0.8, pull);
    if (pull > 0.3) // Spring water: lush grass and broad leaves gather too.
        w[size_t(Form::TuftedGrass)] += pull, w[size_t(Form::BroadLeaf)] += 0.6 * pull;
    return w;
}

// Plants per candidate, 0-1: rain, the planet's population, bare sand and the spring's pull.
inline double formDensity(const Climate& c, double sand, double pull)
{
    const double warm = detail::smoothstep(0.3, 0.55, c.warmth);
    const double veg = 0.14 + 0.45 * detail::smoothstep(0.03, 0.55, c.rain);
    return warm * detail::clamp01(detail::clamp01(c.population * 4) * veg * (1 - 0.92 * sand) + 0.95 * pull);
}

struct PatchWarm
{
    std::string error;
    genfield::PatchId patch;
    Region region = Region::Temperate;
    std::vector<FormItem> forms;
    std::vector<biome::Solid> solids; // Split rock halves owned by this patch, by id.
    std::vector<uint64_t> springs, pans, sinkholes, dunes; // Ids of the features in this patch.
    bool panWet = false;     // The pan holds shallow water this season (playa).
    double sand = 0;         // Share of the patch showing sand.
    bool ok() const { return error.empty(); }
    size_t count(Form f) const
    {
        size_t n = 0;
        for (const FormItem& i : forms)
            n += i.kind == f;
        return n;
    }
    uint64_t digest(uint64_t seed = 0) const
    {
        auto mm = [](double cm) { return uint64_t(std::llround(cm * 10)); };
        uint64_t h = genfield::mix(seed ^ uint64_t(patch.x) ^ (uint64_t(patch.y) << 32) ^ (uint64_t(region) << 56) ^ (uint64_t(panWet) << 60));
        for (const FormItem& f : forms)
            h = genfield::mix(genfield::mix(h ^ f.id) ^ uint64_t(f.kind) ^ (mm(f.z) << 8) ^ (mm(f.scale * 100) << 40));
        for (const auto* ids : {&springs, &pans, &sinkholes, &dunes})
            for (uint64_t id : *ids)
                h = genfield::mix(h ^ id);
        return genfield::mix(h ^ biome::digest(solids, seed) ^ mm(sand * 1000));
    }
};

// The two halves of a split rock, as solid boxes standing on the ground.
inline std::vector<biome::Solid> splitRockSolids(const genfield::Field& field, const SplitRock& k)
{
    std::vector<biome::Solid> out;
    const double yaw = k.yaw * detail::kPi / 180, ax = -genfield::dm::sin(yaw), ay = genfield::dm::cos(yaw); // Across the crack.
    for (int side : {-1, 1})
    {
        const double off = side * (0.5 * k.gap + k.halfWidth);
        biome::Solid s;
        s.id = genfield::mix(k.id ^ uint64_t(side + 2));
        s.layer = biome::Rocks;
        const double x = k.x + ax * off, y = k.y + ay * off, z = genfield::surfaceHeight(field, x, y);
        s.footprint = {true, x, y, 0, k.halfLength, k.halfWidth, k.yaw};
        s.body = {biome::Body::Box, x, y, z + 0.5 * k.height - 8, k.yaw, k.halfLength, k.halfWidth, 0.5 * k.height};
        s.owner = genfield::patchAt(field, x, y);
        out.push_back(s);
    }
    return out;
}

// Plans one patch of warm forms. `field` is the warm field; `lives` is Succession's grown patches
// (any order, any subset that includes this patch's neighbours), so forms keep clear of its solids.
inline PatchWarm plan(const genfield::Field& field, const Ride& ride, genfield::PatchId patch, const std::vector<succession::PatchLife>& lives,
                      uint32_t season = 0, double moistureAnomaly = 0)
{
    PatchWarm out;
    out.patch = patch;
    if (std::string e = genfield::validate(field); !e.empty())
        return out.error = e, out;
    if (!ride.matches(field))
        return out.error = "the ride was made for another field", out;
    const genfield::Layout& l = field.layout;
    if (patch.x < 0 || patch.y < 0 || patch.x >= l.patchesX || patch.y >= l.patchesY)
        return out.error = "patch outside the field", out;
    out.region = ride.patchRegion(patch.x);
    const double x0 = l.originX + double(patch.x) * l.patchSize, y0 = l.originY + double(patch.y) * l.patchSize;
    auto inside = [&](double x, double y) { return x >= x0 && x < x0 + l.patchSize && y >= y0 && y < y0 + l.patchSize; };
    for (const Spring& s : ride.springs())
        if (inside(s.x, s.y))
            out.springs.push_back(s.id);
    // A pan can straddle a patch edge: every patch it reaches floods with it, or its water would
    // stop in a straight line at the edge.
    for (const Pan& p : ride.pans())
    {
        if (inside(p.x, p.y))
            out.pans.push_back(p.id);
        const double nx = std::clamp(p.x, x0, x0 + l.patchSize), ny = std::clamp(p.y, y0, y0 + l.patchSize);
        if (detail::length((nx - p.x) / p.ax, (ny - p.y) / p.ay) < 1.05)
            out.panWet = out.panWet || Ride::panWet(p, season, moistureAnomaly);
    }
    for (const Sinkhole& k : ride.sinkholes())
        if (inside(k.x, k.y))
            out.sinkholes.push_back(k.id);
    for (const Dune& d : ride.dunes())
        if (inside(d.x, d.y))
            out.dunes.push_back(d.id);
    std::vector<biome::Solid> rocks;
    for (const SplitRock& k : ride.splitRocks())
        for (const biome::Solid& s : splitRockSolids(field, k))
        {
            rocks.push_back(s);
            if (s.owner == patch)
                out.solids.push_back(s);
        }
    std::sort(out.solids.begin(), out.solids.end(), [](const biome::Solid& a, const biome::Solid& b) { return a.id < b.id; });
    // Succession's solids and the split rocks nearby: forms keep 25 cm clear of every footprint.
    std::vector<const biome::Solid*> around;
    for (const succession::PatchLife& life : lives)
        if (std::abs(life.patch.x - patch.x) <= 1 && std::abs(life.patch.y - patch.y) <= 1)
            for (const biome::Solid& s : life.solids)
                around.push_back(&s);
    for (const biome::Solid& s : rocks)
        around.push_back(&s);
    int sandy = 0, all = 0;
    for (double gy = 25; gy < l.patchSize; gy += 50)
        for (double gx = 25; gx < l.patchSize; gx += 50, ++all)
            sandy += ride.sandCover(x0 + gx, y0 + gy) >= 0.5;
    out.sand = double(sandy) / all;
    const genfield::Placement got = genfield::candidates(field, {detail::kFormLayer, 85, 0.15, 0.5, 0.7}, patch);
    if (!got.ok())
        return out.error = got.error, out;
    for (const genfield::Candidate& c : got.items)
    {
        if (ride.inPool(c.x, c.y, 25) || ride.panWeight(c.x, c.y) > 0.3)
            continue;
        bool blocked = false;
        for (const biome::Solid* s : around)
            if (biome::detail::distance(s->footprint, c.x, c.y) < 25)
            {
                blocked = true;
                break;
            }
        if (blocked)
            continue;
        const Climate k = ride.climate(c.x);
        const double pull = ride.springPull(c.x, c.y);
        if (detail::chance(c.id, 0x64656E73) >= formDensity(k, ride.sandCover(c.x, c.y), pull))
            continue;
        const auto w = formWeights(k, pull);
        double total = 0;
        for (double v : w)
            total += v;
        if (!(total > 0))
            continue;
        double pick = detail::chance(c.id, 0x6B696E64) * total;
        size_t kind = 0;
        while (kind + 1 < w.size() && pick >= w[kind])
            pick -= w[kind++];
        FormItem f;
        f.id = c.id, f.kind = Form(kind), f.x = c.x, f.y = c.y, f.z = c.z;
        f.yaw = 360 * detail::chance(c.id, 0x796177), f.scale = 0.7 + 0.6 * detail::chance(c.id, 0x7363616C);
        out.forms.push_back(f);
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// Art: flat-shaded triangles in world space, for LowPolyMesh. Colours come from the palette only.

namespace art
{
using lowpoly::Vec;

inline lowpoly::Paint shade(uint32_t hex, double light)
{
    const lowpoly::Paint p = lowpoly::paint(hex);
    auto f = [&](uint8_t v) { return uint8_t(std::clamp(std::lround(v * light), 0L, 255L)); };
    return {f(p.r), f(p.g), f(p.b)};
}

// A low-poly ellipsoid: two rings between the poles.
inline void blob(lowpoly::Shape& s, Vec c, double rx, double ry, double rz, int sides, double turn, uint32_t hex)
{
    const lowpoly::Paint top = shade(hex, 1.0), side = shade(hex, 0.86), under = shade(hex, 0.7);
    const Vec up = c + Vec{0, 0, rz}, down = c - Vec{0, 0, rz};
    auto ring = [&](double z, double k, int i) {
        const double a = (turn + 360.0 * i / sides) * detail::kPi / 180;
        return c + Vec{rx * k * std::cos(a), ry * k * std::sin(a), z};
    };
    for (int i = 0; i < sides; ++i)
    {
        const Vec a = ring(0.45 * rz, 0.85, i), b = ring(0.45 * rz, 0.85, i + 1);
        const Vec p = ring(-0.35 * rz, 1.0, i), q = ring(-0.35 * rz, 1.0, i + 1);
        lowpoly::outward(s, up, a, b, c, top);
        lowpoly::outward(s, a, p, q, c, side);
        lowpoly::outward(s, a, q, b, c, side);
        lowpoly::outward(s, down, p, q, c, under);
    }
}

inline void tube(lowpoly::Shape& s, Vec low, double wide, Vec high, double narrow, int sides, uint32_t hex, bool lid = false)
{
    lowpoly::tube(s, low, wide, high, narrow, sides, 0, shade(hex, 0.9), lid);
}

// A flat blade: a thin triangle from a base to a tip, wide `w`, facing across `dir`.
inline void blade(lowpoly::Shape& s, Vec base, Vec tip, double w, double yawDeg, uint32_t hex, double light = 1)
{
    const double a = yawDeg * detail::kPi / 180;
    const Vec side{-std::sin(a) * w * 0.5, std::cos(a) * w * 0.5, 0};
    const lowpoly::Paint p = shade(hex, light);
    lowpoly::face(s, base - side, tip, base + side, p);
    lowpoly::face(s, base + side, tip, base - side, shade(hex, light * 0.8));
}

inline Vec around(Vec c, double r, double deg, double dz = 0)
{
    const double a = deg * detail::kPi / 180;
    return c + Vec{r * std::cos(a), r * std::sin(a), dz};
}

inline uint32_t leafColour(const Palette& pal, succession::Leaf leaf)
{
    switch (leaf)
    {
    case succession::Leaf::DroughtBrown:
    case succession::Leaf::Autumn: return pal.leafDry;
    case succession::Leaf::Ash: return 0x2A2622;
    case succession::Leaf::FreshGrowth: return 0x6FA040;
    default: return pal.leaf;
    }
}

// One of Succession's living trees, in its warm form, at its own height and crown radius.
inline void tree(lowpoly::Shape& s, const succession::Tree& t, TreeForm form, const Palette& pal)
{
    const Vec at{t.x, t.y, t.z - 4};
    const double H = std::max(30.0, t.height), C = std::max(15.0, t.crownRadius);
    const uint32_t leaf = leafColour(pal, t.leaf);
    const double turn = t.yaw;
    switch (form)
    {
    case TreeForm::Emergent:
    {
        const double r = std::max(6.0, 0.035 * H);
        tube(s, at, r, at + Vec{0, 0, 0.78 * H}, 0.6 * r, 6, pal.bark);
        for (int i = 0; i < 4; ++i) // Buttress fins.
        {
            const Vec foot = around(at, 3.2 * r, turn + 90 * i), top = at + Vec{0, 0, 0.16 * H};
            lowpoly::face(s, foot, top, around(at, 0.4 * r, turn + 90 * i + 20), shade(pal.bark, 0.8));
            lowpoly::face(s, foot, around(at, 0.4 * r, turn + 90 * i + 20), top, shade(pal.bark, 0.7));
        }
        blob(s, at + Vec{0, 0, 0.86 * H}, C, 0.9 * C, 0.13 * H, 7, turn, leaf);
        blob(s, around(at + Vec{0, 0, 0.8 * H}, 0.45 * C, turn + 140), 0.55 * C, 0.5 * C, 0.08 * H, 6, turn, leaf);
        for (int i = 0; i < 3; ++i) // Hanging vines from the crown's rim.
        {
            const Vec top = around(at + Vec{0, 0, 0.8 * H}, 0.8 * C, turn + 120 * i + 30);
            blade(s, top, top - Vec{0, 0, 0.32 * H}, 9, turn + 120 * i, 0x2C4A22, 0.85);
        }
        break;
    }
    case TreeForm::Layered:
    {
        const double r = std::max(5.0, 0.03 * H);
        tube(s, at, r, at + Vec{0, 0, 0.9 * H}, 0.6 * r, 6, pal.bark);
        const double tiers[3][2] = {{0.46, 1.0}, {0.66, 0.8}, {0.86, 0.6}};
        for (const auto& k : tiers)
            blob(s, at + Vec{0, 0, k[0] * H}, k[1] * C, k[1] * 0.92 * C, 0.06 * H + 8, 7, turn + 25 * k[0], leaf);
        for (int i = 0; i < 2; ++i)
        {
            const Vec top = around(at + Vec{0, 0, 0.44 * H}, 0.85 * C, turn + 180 * i + 60);
            blade(s, top, top - Vec{0, 0, 0.25 * H}, 8, turn + 180 * i, 0x2C4A22, 0.85);
        }
        break;
    }
    case TreeForm::TreeFern:
    {
        tube(s, at, std::max(4.0, 0.025 * H), at + Vec{0, 0, 0.82 * H}, std::max(3.0, 0.02 * H), 5, pal.bark);
        const Vec crown = at + Vec{0, 0, 0.84 * H};
        for (int i = 0; i < 7; ++i)
        {
            const double a = turn + 360.0 * i / 7;
            const Vec mid = around(crown, 0.55 * C, a, 0.08 * H), tip = around(crown, 1.05 * C, a, -0.12 * H);
            blade(s, crown, mid, 0.35 * C, a, leaf, 1.0);
            blade(s, mid, tip, 0.28 * C, a, leaf, 0.9);
        }
        break;
    }
    case TreeForm::FlatTopThorn:
    {
        const double r = std::max(5.0, 0.04 * H);
        const Vec fork = at + Vec{0, 0, 0.42 * H};
        tube(s, at, r, fork, 0.85 * r, 6, pal.bark);
        for (int i = 0; i < 3; ++i)
            tube(s, fork, 0.7 * r, around(fork, 0.45 * C, turn + 120 * i, 0.3 * H), 0.4 * r, 5, pal.bark);
        blob(s, at + Vec{0, 0, 0.8 * H}, C, 0.92 * C, 0.07 * H + 6, 8, turn, leaf);
        break;
    }
    case TreeForm::SwollenTrunk:
    {
        const double r = std::max(10.0, 0.11 * H);
        tube(s, at, r, at + Vec{0, 0, 0.35 * H}, 1.25 * r, 7, pal.bark);
        tube(s, at + Vec{0, 0, 0.35 * H}, 1.25 * r, at + Vec{0, 0, 0.68 * H}, 0.45 * r, 7, pal.bark);
        const Vec top = at + Vec{0, 0, 0.66 * H};
        for (int i = 0; i < 5; ++i)
        {
            const Vec end = around(top, 0.7 * C, turn + 72 * i, 0.22 * H);
            tube(s, top, 0.22 * r, end, 0.1 * r, 4, pal.bark);
            blob(s, end, 0.32 * C, 0.3 * C, 0.06 * H + 5, 5, turn + 72 * i, leaf);
        }
        break;
    }
    case TreeForm::ColumnCactus:
    {
        const double r = std::max(6.0, 0.08 * H);
        tube(s, at, r, at + Vec{0, 0, H}, 0.85 * r, 8, pal.succulent, true);
        for (int i = 0; i < 2; ++i)
        {
            const double a = turn + 180 * i;
            const double z = (0.35 + 0.15 * i) * H;
            const Vec elbow = around(at + Vec{0, 0, z}, 2.6 * r, a);
            tube(s, around(at + Vec{0, 0, z}, 0.5 * r, a), 0.6 * r, elbow, 0.6 * r, 6, pal.succulent);
            tube(s, elbow, 0.6 * r, elbow + Vec{0, 0, 0.3 * H}, 0.5 * r, 6, pal.succulent, true);
        }
        break;
    }
    case TreeForm::OasisPalm:
    {
        const double r = std::max(5.0, 0.03 * H);
        const double lean = 0.12 * H, a = turn * detail::kPi / 180;
        const Vec mid = at + Vec{0.4 * lean * std::cos(a), 0.4 * lean * std::sin(a), 0.5 * H};
        const Vec top = at + Vec{lean * std::cos(a), lean * std::sin(a), 0.95 * H};
        tube(s, at, 1.3 * r, mid, r, 6, pal.bark);
        tube(s, mid, r, top, 0.8 * r, 6, pal.bark);
        for (int i = 0; i < 8; ++i)
        {
            const double d = turn + 45.0 * i;
            const Vec m = around(top, 0.5 * C, d, 0.06 * H), tip = around(top, 1.1 * C, d, -0.16 * H);
            blade(s, top, m, 0.3 * C, d, leaf, 1.0);
            blade(s, m, tip, 0.22 * C, d, leaf, 0.88);
        }
        break;
    }
    default: break;
    }
}

inline void form(lowpoly::Shape& s, const FormItem& f, const Palette& pal)
{
    const Vec at{f.x, f.y, f.z - 2};
    const double k = f.scale, y = f.yaw;
    switch (f.kind)
    {
    case Form::TuftedGrass:
        for (int i = 0; i < 5; ++i)
            blade(s, around(at, 4 * k, y + 72 * i), around(at, 16 * k, y + 72 * i, 38 * k), 7 * k, y + 72 * i, pal.grass, 1.0 - 0.04 * i);
        break;
    case Form::ThornScrub:
        blob(s, at + Vec{0, 0, 22 * k}, 42 * k, 36 * k, 22 * k, 6, y, 0x6E6440);
        for (int i = 0; i < 4; ++i)
            blade(s, at, around(at, 40 * k, y + 90 * i + 45, 40 * k), 4 * k, y + 90 * i, pal.bark, 0.8);
        break;
    case Form::SpikyShrub:
        for (int i = 0; i < 7; ++i)
            blade(s, around(at, 3 * k, y + 51 * i), around(at, 30 * k, y + 51 * i, (30 + 8 * (i % 3)) * k), 8 * k, y + 51 * i, 0x7D8A4A, 0.95);
        break;
    case Form::Rosette:
        for (int i = 0; i < 8; ++i)
            blade(s, at + Vec{0, 0, 2}, around(at, 24 * k, y + 45 * i, 6 * k), 10 * k, y + 45 * i, pal.succulent, 1.0 - 0.03 * (i % 2));
        break;
    case Form::PaddleSucculent:
        for (int i = 0; i < 3; ++i)
        {
            const Vec base = around(at, 6 * k, y + 120 * i, 0);
            blob(s, base + Vec{0, 0, (20 + 6 * i) * k}, 14 * k, 4 * k, 18 * k, 6, y + 120 * i, pal.succulent);
        }
        break;
    case Form::BroadLeaf:
        for (int i = 0; i < 4; ++i)
            blade(s, at, around(at, 42 * k, y + 90 * i + 20, 26 * k), 26 * k, y + 90 * i, 0x2E5A25, 0.95);
        break;
    case Form::Reed:
        for (int i = 0; i < 6; ++i)
            blade(s, around(at, 5 * k, y + 60 * i), around(at, 10 * k, y + 60 * i, (90 + 15 * (i % 3)) * k), 5 * k, y + 60 * i, 0x6C8A3C, 1.0);
        break;
    default: break;
    }
}

// Sand, crust and water facets laid 2.5 cm over the field's own lattice cells, split by the same
// diagonal, so they follow the triangles a hoof stands on.
inline void ground(lowpoly::Shape& s, const genfield::Field& field, const Ride& ride, genfield::PatchId patch, const Palette& pal, bool panWet)
{
    const genfield::Layout& l = field.layout;
    const int64_t n = genfield::cellsPerPatch(l);
    auto corner = [&](int64_t i, int64_t j) {
        const double x = genfield::latticeX(l, i), y = genfield::latticeY(l, j);
        return Vec{x, y, genfield::detail::height(field, x, y) + 2.5};
    };
    for (int64_t j = patch.y * n; j < (patch.y + 1) * n; ++j)
        for (int64_t i = patch.x * n; i < (patch.x + 1) * n; ++i)
        {
            const double cx = genfield::latticeX(l, i) + 0.5 * l.cell, cy = genfield::latticeY(l, j) + 0.5 * l.cell;
            double ellipse = 9;
            const double pan = ride.panWeight(cx, cy, &ellipse);
            uint32_t hex = 0, alt = 0;
            if (pan >= 0.5)
                hex = panWet && ellipse < 0.72 ? pal.water : pal.crust, alt = panWet && ellipse < 0.72 ? pal.water : pal.crustShade;
            else if (ride.sandCover(cx, cy) >= 0.45 && genfield::sample(field, cx, cy).path < 0.3)
                hex = pal.sand, alt = pal.sandShade;
            else
                continue;
            const Vec p00 = corner(i, j), p10 = corner(i + 1, j), p01 = corner(i, j + 1), p11 = corner(i + 1, j + 1);
            // Crust cracks alternate by cell. Flat sand is one tone; a dune's facets brighten toward
            // its crest on the sun's side (+X, +Y) and darken on the far side, so a 30 cm rise reads
            // from the saddle.
            auto put = [&](Vec a, Vec b, Vec c) {
                const Vec nrm = lowpoly::unit(lowpoly::cross(c - a, b - a));
                lowpoly::Paint p;
                if (hex == pal.sand)
                {
                    const double lift = std::clamp(ride.relief((a.x + b.x + c.x) / 3, (a.y + b.y + c.y) / 3), 0.0, 40.0) / 40;
                    const bool lit = nrm.x + nrm.y >= 0;
                    p = lift < 0.08 ? lowpoly::paint(hex) : shade(lit ? hex : alt, lit ? 1.0 + 0.12 * lift : 1.0 - 0.18 * lift);
                }
                else
                {
                    const bool crack = hex == pal.crust && (genfield::mix(uint64_t(i) * 73 + uint64_t(j)) & 3) == 0;
                    p = lowpoly::paint(crack ? alt : hex);
                }
                if (lowpoly::dot(nrm, Vec{0, 0, 1}) < 0)
                    std::swap(b, c);
                lowpoly::face(s, a, b, c, p);
            };
            if (genfield::risingDiagonal(i, j))
                put(p00, p11, p10), put(p00, p01, p11);
            else
                put(p00, p01, p10), put(p10, p01, p11);
        }
}

// Everything this slice draws for one patch: ground facets, water, split rocks, the warm forms and
// the warm families' living trees from Succession.
inline lowpoly::Shape patch(const genfield::Field& field, const Ride& ride, const PatchWarm& plan, const succession::PatchLife* life,
                            const succession::Registry& reg, const std::vector<WarmPreset>& presets = warmPresets())
{
    lowpoly::Shape s;
    const WarmPreset* preset = presetFor(presets, plan.region);
    const Palette pal = preset ? preset->palette : Palette{};
    ground(s, field, ride, plan.patch, pal, plan.panWet);
    const genfield::Layout& l = field.layout;
    const double x0 = l.originX + double(plan.patch.x) * l.patchSize, y0 = l.originY + double(plan.patch.y) * l.patchSize;
    auto inside = [&](double x, double y) { return x >= x0 && x < x0 + l.patchSize && y >= y0 && y < y0 + l.patchSize; };
    for (const Spring& sp : ride.springs())
        if (inside(sp.x, sp.y))
        {
            // The pool's surface sits inside the hollow, below its rim.
            const double z = genfield::detail::height(field, sp.x, sp.y) + 0.45 * sp.depth;
            const Vec c{sp.x, sp.y, z};
            for (int i = 0; i < 12; ++i)
                lowpoly::face(s, c, around(c, sp.pool * 1.05, 30.0 * (i + 1)), around(c, sp.pool * 1.05, 30.0 * i),
                              lowpoly::paint(i % 3 ? pal.water : 0x5E9C9A));
        }
    for (const biome::Solid& so : plan.solids)
    {
        // A split rock half: a tapered block, faceted.
        const biome::Body& b = so.body;
        const double a = b.yaw * detail::kPi / 180, c = std::cos(a), sn = std::sin(a);
        auto pt = [&](double u, double v, double z) { return Vec{b.x + u * c - v * sn, b.y + u * sn + v * c, z}; };
        const double zl = b.z - b.ez, zh = b.z + b.ez;
        const Vec lo[4] = {pt(-b.ex, -b.ey, zl), pt(b.ex, -b.ey, zl), pt(b.ex, b.ey, zl), pt(-b.ex, b.ey, zl)};
        const Vec hi[4] = {pt(-0.7 * b.ex, -0.75 * b.ey, zh), pt(0.8 * b.ex, -0.6 * b.ey, zh - 12), pt(0.75 * b.ex, 0.7 * b.ey, zh - 4),
                           pt(-0.8 * b.ex, 0.65 * b.ey, zh - 10)};
        const Vec mid{b.x, b.y, b.z};
        for (int i = 0; i < 4; ++i)
        {
            const lowpoly::Paint p = lowpoly::paint(i % 2 ? pal.rock : pal.rockShade);
            lowpoly::outward(s, lo[i], lo[(i + 1) % 4], hi[(i + 1) % 4], mid, p);
            lowpoly::outward(s, lo[i], hi[(i + 1) % 4], hi[i], mid, p);
        }
        lowpoly::outward(s, hi[0], hi[1], hi[2], mid, lowpoly::paint(pal.rock));
        lowpoly::outward(s, hi[0], hi[2], hi[3], mid, lowpoly::paint(pal.rock));
    }
    for (const Sinkhole& k : ride.sinkholes())
        if (inside(k.x, k.y))
        {
            const Vec c{k.x, k.y, genfield::detail::height(field, k.x, k.y) + 1.5};
            for (int i = 0; i < 8; ++i)
                lowpoly::face(s, c, around(c, 0.45 * k.radius, 45.0 * (i + 1), 6), around(c, 0.45 * k.radius, 45.0 * i, 6), lowpoly::paint(0x3A2E24));
        }
    for (const FormItem& f : plan.forms)
        form(s, f, pal);
    if (life)
        for (const succession::Tree& t : life->trees)
            if (succession::living(t.stage) && t.family < reg.families.size())
                if (const WarmFamily* wf = warmFamily(reg.families[t.family].name))
                    tree(s, t, wf->form, pal);
    return s;
}
} // namespace art

} // namespace warm

GENFIELD_EXACT_END
