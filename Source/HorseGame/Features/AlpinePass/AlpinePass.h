#pragma once
// AlpinePass: a pass from the tree line to moving ice, traced from the planet's temperature and ice
// history (living surface session 05, #41). Plain C++20 with no Unreal types, so
// Tools/AlpinePass/tests.cpp runs it offline and every peer builds the same pass.
//
// Pipeline, every step a pure function of its inputs:
//   planet snapshot -> Transect (two place histories: the forest cell and its iced neighbour)
//   Transect + Ledger -> Ice (band model of snow, ice, meltwater and a lake; mass is conserved)
//   Ice + Layout -> Pass (ground, glacial landforms, switchback track, surfaces, traversable states)
//   Pass -> tile meshes, solids and a generation field that BiomeRecipes, RockCover and Succession read.
//
// Units are centimetres and Unreal world axes (+X forward, +Y right, +Z up). Water is in centimetres
// of water equivalent per unit area of a band.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "Features/GenerationField/DetMath.h"
#include "Features/GenerationField/Field.h"
#include "Features/PlanetGround/PlanetGround.h"

GENFIELD_EXACT_BEGIN

namespace alpine
{

// Changing any formula below changes every pass. Bump it with the change.
inline constexpr uint32_t kVersion = 1;

namespace detail
{
inline double clamp01(double t) { return std::clamp(t, 0.0, 1.0); }
inline double lerp(double a, double b, double t) { return a + (b - a) * t; }
inline double smooth(double a, double b, double x) { return genfield::detail::smoothstep(a, b, x); }
inline uint64_t bits(double v)
{
    uint64_t b;
    std::memcpy(&b, &v, sizeof b);
    return b;
}
inline uint64_t fold(uint64_t h, double v) { return genfield::mix(h ^ bits(v)); }
inline double unitHash(uint64_t seed, int64_t a, int64_t b, uint32_t salt)
{
    return genfield::unit(genfield::mix(genfield::mix(seed ^ salt) ^ genfield::mix(uint64_t(a) * 0x9E3779B1ull ^ uint64_t(b))));
}
// 2D value noise in [0, 1] with a smooth fade, keyed by seed and salt.
inline double noise(uint64_t seed, uint32_t salt, double x, double y)
{
    const double fx = std::floor(x), fy = std::floor(y);
    const auto ix = int64_t(fx), iy = int64_t(fy);
    auto fade = [](double t) { return t * t * (3 - 2 * t); };
    const double tx = fade(x - fx), ty = fade(y - fy);
    const double a = unitHash(seed, ix, iy, salt), b = unitHash(seed, ix + 1, iy, salt);
    const double c = unitHash(seed, ix, iy + 1, salt), d = unitHash(seed, ix + 1, iy + 1, salt);
    return lerp(lerp(a, b, tx), lerp(c, d, tx), ty);
}
inline double gauss(double t) { return genfield::dm::exp(-t * t); }
} // namespace detail

// ---------------------------------------------------------------------------------------------
// Climate seam. A place history has the shape of LocalSky's (#40) Record and Summary, so
// localsky::Tracker can replace planetHistory once both slices merge:
//   record.temperature = r.air.temperature, record.rain = r.air.rain,
//   record.ice = 0.3 * r.air.snowCover / (1 - r.air.snowCover)   (LocalSky's snowCover inverted).

struct PlaceRecord
{
    int step = 0;
    double temperature = 0; // °C at the place.
    double rain = 0;        // Precipitation this step, simulation units (water or snow).
    double ice = 0;         // The cell's ice store, simulation units.
    bool operator==(const PlaceRecord&) const = default;
};

struct PlaceHistory
{
    planetground::Anchor place;
    int cell = -1;
    double elevation = 0; // Metres above sea level.
    std::vector<PlaceRecord> records;
    uint64_t digest() const
    {
        uint64_t h = genfield::mix(uint64_t(cell) ^ (uint64_t(kVersion) << 40));
        h = detail::fold(detail::fold(detail::fold(h, place.u), place.v), elevation);
        for (const PlaceRecord& r : records)
            h = detail::fold(detail::fold(detail::fold(genfield::mix(h ^ uint64_t(r.step)), r.temperature), r.rain), r.ice);
        return h;
    }
};

// The same fields as localsky::Summary.
struct Summary
{
    int steps = 0;
    double minTemperature = 0, maxTemperature = 0, meanTemperature = 0;
    double totalRain = 0, totalSnowfall = 0, maxWind = 0, maxSnowCover = 0;
    int freezeThaw = 0; // Crossings of 0 °C.
    int thaws = 0;      // Times the ice store went.
    int stormSteps = 0; // Not known without LocalSky: always 0 here.
};

inline Summary summarize(const PlaceHistory& h, int from, int to)
{
    Summary s;
    s.minTemperature = 1e9, s.maxTemperature = -1e9;
    const PlaceRecord* prev = nullptr;
    for (const PlaceRecord& r : h.records)
    {
        if (r.step < from || r.step > to)
            continue;
        ++s.steps;
        s.minTemperature = std::min(s.minTemperature, r.temperature);
        s.maxTemperature = std::max(s.maxTemperature, r.temperature);
        s.meanTemperature += r.temperature;
        (r.temperature < 0 ? s.totalSnowfall : s.totalRain) += r.rain;
        const double cover = r.ice / (r.ice + 0.3);
        s.maxSnowCover = std::max(s.maxSnowCover, cover);
        if (prev)
        {
            s.freezeThaw += (prev->temperature < 0) != (r.temperature < 0);
            s.thaws += prev->ice > 1e-6 && r.ice <= 1e-6;
        }
        prev = &r;
    }
    if (s.steps)
        s.meanTemperature /= s.steps;
    else
        s.minTemperature = s.maxTemperature = 0;
    return s;
}

// Two places a pass runs between: the forest cell (low) and its iced neighbour (high).
struct Transect
{
    PlaceHistory low, high;
    std::string error;
    bool ok() const { return error.empty(); }
    int steps() const { return int(std::min(low.records.size(), high.records.size())); }
    uint64_t digest() const { return genfield::mix(low.digest() ^ genfield::mix(high.digest())); }
};

struct Site
{
    int low = -1, high = -1;
    std::string error;
    bool ok() const { return error.empty(); }
};

// The best forest cell beside ice: land at 3-12 °C with plants and some rain, whose iciest
// neighbour holds ice and sits below 0.5 °C. Prefers a big temperature drop, thick ice and rain,
// near a face centre. Ties go to the lower index.
inline Site passSite(const planet::World& w)
{
    Site s;
    double best = -1e18;
    for (int i = 0; i < w.size(); ++i)
    {
        const planet::Cell& c = w.cells[size_t(i)];
        if (c.h <= 0 || c.temp < 3 || c.temp > 12 || c.plants < 0.3 || c.meanRain < 0.01)
            continue;
        int up = -1;
        for (int j : w.grid.links[size_t(i)])
        {
            const planet::Cell& n = w.cells[size_t(j)];
            if (n.h > 0 && n.ice > 0.2 && n.temp < 0.5 && (up < 0 || n.ice > w.cells[size_t(up)].ice))
                up = j;
        }
        if (up < 0)
            continue;
        const planet::Cell& n = w.cells[size_t(up)];
        const planetground::Anchor a = planetground::surfaceOf(w.grid.points[size_t(i)]);
        const double score = (c.temp - n.temp) + 2 * std::min(n.ice, 1.0) + 5 * c.meanRain - 2 * std::max(std::abs(a.u), std::abs(a.v));
        if (score > best)
            best = score, s.low = i, s.high = up;
    }
    if (s.low < 0)
        s.error = "no forest cell on this planet borders ice";
    return s;
}

// Steps a private copy of the snapshot and records both places every step, starting with the
// snapshot itself. The snapshot is never changed.
inline Transect planetTransect(const planet::World& snapshot, int lowCell, int highCell, int steps)
{
    Transect t;
    if (lowCell < 0 || highCell < 0 || lowCell >= snapshot.size() || highCell >= snapshot.size())
        return t.error = "transect cells are out of range", t;
    if (steps < 8 || steps > 4000)
        return t.error = "a transect needs 8-4000 steps", t;
    planet::World w = snapshot;
    PlaceHistory* places[2] = {&t.low, &t.high};
    const int cells[2] = {lowCell, highCell};
    for (int k = 0; k < 2; ++k)
    {
        places[k]->cell = cells[k];
        places[k]->place = planetground::surfaceOf(w.grid.points[size_t(cells[k])]);
        places[k]->elevation = w.cells[size_t(cells[k])].h;
    }
    for (int s = 0; s < steps; ++s)
    {
        if (s > 0)
            w.tick();
        for (int k = 0; k < 2; ++k)
        {
            const planet::V p = planet::cube(places[k]->place.face, places[k]->place.u, places[k]->place.v);
            PlaceRecord r;
            r.step = w.step;
            r.temperature = w.grid.field(p, [&](int j) { return w.cells[size_t(j)].temp; });
            r.rain = std::max(0.0, w.grid.field(p, [&](int j) { return w.cells[size_t(j)].rain; }));
            r.ice = std::max(0.0, w.grid.field(p, [&](int j) { return w.cells[size_t(j)].ice; }));
            places[k]->records.push_back(r);
        }
    }
    return t;
}

// A fixed, planet-free transect for tests: a seasonal cycle with snow in the cold half.
inline Transect syntheticTransect(int steps = 160, double lowMean = 7, double highMean = -2, double swing = 5, double rain = 0.03)
{
    Transect t;
    t.low.cell = 0, t.high.cell = 1, t.low.elevation = 900, t.high.elevation = 1800;
    for (int s = 0; s < steps; ++s)
    {
        const double season = genfield::dm::sin(2 * genfield::dm::kPi * s / 64.0);
        const double wet = s % 3 == 0 ? rain * 2 : rain * 0.5;
        t.low.records.push_back({s, lowMean + swing * season, wet, 0});
        t.high.records.push_back({s, highMean + swing * season, wet, 0.6});
    }
    return t;
}

// ---------------------------------------------------------------------------------------------
// Ledger: climate spells after the snapshot's history. Only the server adds to it.

enum class Spell : uint8_t { Advance, Thaw, Count };

struct Event
{
    Spell kind = Spell::Thaw;
    int steps = 40;     // Six-hour steps the spell lasts.
    double delta = 5;   // °C, always positive: an advance cools by it and a thaw warms by it.
    bool operator==(const Event&) const = default;
};

inline constexpr int kMaxEvents = 32, kMaxSpellSteps = 160;
inline constexpr double kMinDelta = 0.5, kMaxDelta = 10;

struct Ledger
{
    std::vector<Event> events;
    bool operator==(const Ledger&) const = default;
    uint64_t digest() const
    {
        uint64_t h = genfield::mix(0xA1B1E5ull ^ kVersion);
        for (const Event& e : events)
            h = detail::fold(genfield::mix(h ^ (uint64_t(e.kind) << 32) ^ uint64_t(e.steps)), e.delta);
        return h;
    }
};

// Why the ledger cannot take this spell, or empty.
inline std::string refuse(const Ledger& l, const Event& e)
{
    if (e.kind >= Spell::Count)
        return "unknown spell";
    if (e.steps < 1 || e.steps > kMaxSpellSteps)
        return "a spell lasts 1-160 steps";
    if (!std::isfinite(e.delta) || e.delta < kMinDelta || e.delta > kMaxDelta)
        return "a spell changes the temperature by 0.5-10 °C";
    if (l.events.size() >= size_t(kMaxEvents))
        return "the pass has had its 32 spells";
    return {};
}

// ---------------------------------------------------------------------------------------------
// Ice: snow, firn ice, meltwater and a lake in bands up the pass. Band 0 is the forest end, the
// last band the col. A band's climate is the transect interpolated by its climatic fraction.

struct Params
{
    int bands = 40;
    double cmPerUnit = 250;        // Simulation water units to cm of water equivalent.
    double melt = 0.012 * 250;     // cm per °C above 0 per step: the planet's own melt rate.
    double firn = 0.02;            // Share of snow that turns to ice each step.
    double flowStart = 120;        // cm of ice above which a band's ice flows to the band below.
    double flowRate = 0.08;        // Share of the excess that moves each step.
    double drain = 0.6;            // Share of a band's meltwater that runs to the band below.
    double refreeze = 0.5;         // Share of meltwater that freezes when the band is below 0 °C.
    double lakeCapacity = 40;      // cm the lake holds before its outlet spills.
    double lakeFreeze = 4;         // cm of lake water that freezes per °C below 0 per step.
    int spinCycles = 3;            // Repeats of the history, cooled, before the present one.
    double spinCooling = 1.5;      // °C: the old cold that cut the trough and left the moraine.
    double glacierIce = 60;        // cm: a band with this much ice is glacier.
    double snowCover = 2;          // cm: a band with this much snow is snow-covered.
};

struct Band
{
    double snow = 0, ice = 0, water = 0;
    double temperature = 0;        // The latest step.
    double summer = 0;             // Mean of the warmest quarter of the present history.
    double mean = 0;               // Mean over the present history.
    Summary summary;               // LocalSky-shaped summary of this band's present history.
    bool operator==(const Band& o) const { return snow == o.snow && ice == o.ice && water == o.water && temperature == o.temperature; }
};

struct Water
{
    double initial = 0, input = 0;     // What the bands started with and everything that fell since.
    double stores = 0, lake = 0, lakeIce = 0, outflow = 0;
    double residual() const { return initial + input - (stores + lake + lakeIce + outflow); }
};

struct Ice
{
    std::string error;
    std::vector<Band> bands;
    double lake = 0, lakeIce = 0, lakeTemperature = 0;
    Water water;
    double longReach = 1;    // Lowest climatic fraction glacier ever reached before the ledger.
    double terminus = 1;     // Lowest fraction with glacier now (1 = none).
    double snowline = 1;     // Lowest fraction with snow cover now.
    double lakeFraction = 0; // The lake's band, fixed by the long reach.
    int steps = 0;           // Steps simulated, spin-up included.
    bool ok() const { return error.empty(); }
    uint64_t digest() const
    {
        uint64_t h = genfield::mix(kVersion ^ uint64_t(steps));
        for (const Band& b : bands)
            h = detail::fold(detail::fold(detail::fold(h, b.snow), b.ice), b.water);
        for (double v : {lake, lakeIce, water.outflow, longReach, terminus, snowline})
            h = detail::fold(h, v);
        return h;
    }
    // Linear between band centres.
    double at(double f, double Band::*m) const
    {
        if (bands.empty())
            return 0;
        const double x = std::clamp(f, 0.0, 1.0) * double(bands.size()) - 0.5;
        const int i = std::clamp(int(std::floor(x)), 0, int(bands.size()) - 1), j = std::min(i + 1, int(bands.size()) - 1);
        const double t = std::clamp(x - i, 0.0, 1.0);
        return detail::lerp(bands[size_t(i)].*m, bands[size_t(j)].*m, x < 0 ? 0 : t);
    }
};

// Where moraines and the lake sit on the pass, from a fraction of the climb. Clamped so the ride
// keeps its order: forest, moraine and lake, icefall, upper valley, col.
inline double moraineFraction(double longReach) { return std::clamp(longReach, 0.06, 0.2); }

inline Ice simulateIce(const Transect& t, const Ledger& l, const Params& p = {})
{
    Ice out;
    if (!t.ok())
        return out.error = t.error, out;
    const int n = t.steps();
    if (n < 8)
        return out.error = "the transect is too short", out;
    if (p.bands < 4 || p.bands > 256)
        return out.error = "4-256 bands", out;
    const int B = p.bands;
    out.bands.assign(size_t(B), {});
    auto fracOf = [&](int b) { return (b + 0.5) / B; };
    // Start from the planet's ice stores, interpolated.
    for (int b = 0; b < B; ++b)
    {
        Band& band = out.bands[size_t(b)];
        band.ice = detail::lerp(t.low.records[0].ice, t.high.records[0].ice, fracOf(b)) * p.cmPerUnit;
        out.water.initial += band.ice;
    }
    int lakeBand = -1;
    double reach = 1;
    auto step = [&](int k, double offset, bool track) {
        const PlaceRecord& lo = t.low.records[size_t(k)];
        const PlaceRecord& hi = t.high.records[size_t(k)];
        double carry = 0; // Meltwater running down from the band above.
        for (int b = B - 1; b >= 0; --b)
        {
            Band& band = out.bands[size_t(b)];
            const double f = fracOf(b);
            const double T = detail::lerp(lo.temperature, hi.temperature, f) + offset;
            const double fall = std::max(0.0, detail::lerp(lo.rain, hi.rain, f)) * p.cmPerUnit;
            band.temperature = T;
            out.water.input += fall;
            (T < 0 ? band.snow : band.water) += fall;
            band.water += carry;
            const double firn = band.snow * p.firn;
            band.snow -= firn, band.ice += firn;
            double heat = std::max(0.0, T) * p.melt;
            const double fromSnow = std::min(band.snow, heat);
            band.snow -= fromSnow, heat -= fromSnow;
            const double fromIce = std::min(band.ice, heat);
            band.ice -= fromIce;
            band.water += fromSnow + fromIce;
            if (T < 0)
            {
                const double frozen = band.water * p.refreeze;
                band.water -= frozen, band.ice += frozen;
            }
            const double run = band.water * p.drain;
            band.water -= run;
            carry = run;
            // Moving ice: the excess over the flow threshold creeps to the band below, or calves.
            if (band.ice > p.flowStart)
            {
                const double flow = (band.ice - p.flowStart) * p.flowRate;
                band.ice -= flow;
                if (b > 0)
                    out.bands[size_t(b - 1)].ice += flow;
                else
                    carry += flow; // Calved ice melts into the outlet.
            }
            if (b == lakeBand)
            {
                out.lake += carry, carry = 0;
                out.lakeTemperature = T;
                if (T < 0)
                {
                    const double f2 = std::min(out.lake, -T * p.lakeFreeze);
                    out.lake -= f2, out.lakeIce += f2;
                }
                else
                {
                    const double m = std::min(out.lakeIce, T * p.lakeFreeze);
                    out.lakeIce -= m, out.lake += m;
                }
                if (out.lake > p.lakeCapacity)
                    carry = out.lake - p.lakeCapacity, out.lake = p.lakeCapacity;
            }
            if (track && band.ice >= p.glacierIce)
                reach = std::min(reach, f - 0.5 / B);
        }
        out.water.outflow += carry;
        ++out.steps;
    };
    for (int c = 0; c < p.spinCycles; ++c)
        for (int k = 0; k < n; ++k)
            step(k, -p.spinCooling, true);
    // The lake forms behind the moraine the old ice left.
    out.longReach = reach;
    out.lakeFraction = moraineFraction(reach) + 0.04;
    lakeBand = std::clamp(int(out.lakeFraction * B), 0, B - 1);
    std::vector<std::vector<double>> temps(static_cast<size_t>(B));
    for (int k = 0; k < n; ++k)
    {
        step(k, 0, true);
        for (int b = 0; b < B; ++b)
            temps[size_t(b)].push_back(out.bands[size_t(b)].temperature);
    }
    out.longReach = reach;
    for (int b = 0; b < B; ++b)
    {
        Band& band = out.bands[size_t(b)];
        std::vector<double> sorted = temps[size_t(b)];
        double sum = 0;
        for (double v : sorted)
            sum += v;
        band.mean = sum / double(sorted.size());
        std::sort(sorted.begin(), sorted.end());
        const size_t q = std::max<size_t>(1, sorted.size() / 4);
        double warm = 0;
        for (size_t i = sorted.size() - q; i < sorted.size(); ++i)
            warm += sorted[i];
        band.summer = warm / double(q);
        // A LocalSky-shaped summary of the band's own interpolated history.
        PlaceHistory h;
        for (int k = 0; k < n; ++k)
        {
            const double f = fracOf(b);
            const PlaceRecord& lo = t.low.records[size_t(k)];
            const PlaceRecord& hi = t.high.records[size_t(k)];
            h.records.push_back({lo.step, detail::lerp(lo.temperature, hi.temperature, f), detail::lerp(lo.rain, hi.rain, f), detail::lerp(lo.ice, hi.ice, f)});
        }
        band.summary = summarize(h, h.records.front().step, h.records.back().step);
    }
    // The ledger's spells replay the history's climate from where it left off, cooled or warmed.
    int k = 0;
    for (const Event& e : l.events)
    {
        if (std::string why = refuse({}, e); !why.empty())
            return out.error = "ledger: " + why, out;
        const double offset = e.kind == Spell::Advance ? -e.delta : e.delta;
        for (int s = 0; s < e.steps; ++s, k = (k + 1) % n)
            step(k, offset, false);
    }
    out.water.stores = 0;
    for (const Band& b : out.bands)
        out.water.stores += b.snow + b.ice + b.water;
    out.water.lake = out.lake, out.water.lakeIce = out.lakeIce;
    // The glacier and the snow cover, each contiguous down from the col.
    int lowestIce = B, lowestSnow = B;
    for (int b = B - 1; b >= 0 && lowestIce == b + 1; --b)
        if (out.bands[size_t(b)].ice >= p.glacierIce)
            lowestIce = b;
    for (int b = B - 1; b >= 0 && lowestSnow == b + 1; --b)
        if (out.bands[size_t(b)].snow >= p.snowCover)
            lowestSnow = b;
    out.terminus = double(lowestIce) / B;
    out.snowline = double(lowestSnow) / B;
    return out;
}

} // namespace alpine

GENFIELD_EXACT_END
