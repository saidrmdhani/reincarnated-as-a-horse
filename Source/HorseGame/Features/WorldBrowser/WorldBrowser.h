#pragma once
// WorldBrowser: the field atlas as a playable, accessible world browser. Plain C++20 on top of
// Planet's World.h and PlanetGround.h, so Tools/WorldBrowser runs the same code offline that the
// Unreal adapter runs.
//
// Generation  The server owns the settings (seed, depth, target step) and advances one shared
//             simulation in whole steps under a time budget, like `build/planet --ms`. It stops
//             only at a completed step, so a budget stop can be saved and resumed. Clients rebuild
//             the same world from the replicated settings and step and compare digests.
// Save        A small text header: format, simulation version, settings, completed step and the
//             world digest at that step. Resuming replays to the saved step and refuses the save if
//             the digest differs. Unreadable, foreign or incompatible saves are refused with a
//             reason the browser shows; a missing save simply starts fresh.
// Reach       A land cell and its outlet: the downstream path to the sea or a sink. A selected
//             reach is remembered as a RegionRef with a digest of that path, so a reach rerouted by
//             a later quake or flood is rejected as stale instead of shown wrongly.
// Layers      LayerProvider is the seam: Strata (#34), Watercourse (#35) and LocalSky (#40) can
//             register providers with the same id ("biome", "drainage", "sky", ...) to replace the
//             defaults, which read the planet snapshot directly. Technical layers (basin, plate)
//             stay hidden until inspection is switched on.
// Indicators  Local wind, tide, cloud, snow, flood and crossing at one cell, each with a distinct
//             shape. An indicator is shown only when the model has data for it (supported) and it
//             applies here (active). The planet has no forecast model, so nothing is forecast.
// View        Rider, orbit globe, regional map and trail close-up share one focus cell and the
//             rider's bearing; returning gives back the rider's exact yaw.
// Options     Captions, high contrast, shape-coded signs, reduced motion and foliage. Local to each
//             player; never replicated and never part of the generation settings.
#include "Features/PlanetGround/PlanetGround.h"

#include <cinttypes>
#include <cstring>
#include <cstdio>
#include <functional>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

GENFIELD_EXACT_BEGIN

namespace worldbrowser
{

inline constexpr uint32_t kSaveVersion = 1;
inline constexpr const char* kSaveMagic = "WorldBrowser";

// ---------------------------------------------------------------------------------------------
// F01: generation settings, world age and the budgeted session.

struct Settings
{
    uint32_t seed = 73;
    int depth = 4;
    int target = 240; // Absolute step, including the 60 geological epochs.
    bool operator==(const Settings&) const = default;
};

inline std::string validate(const Settings& s)
{
    if (s.depth < 1 || s.depth > 5)
        return "DEPTH MUST BE 1 TO 5";
    if (s.target < 0 || s.target > 2000)
        return "THE TARGET STEP MUST BE 0 TO 2000";
    return {};
}

// Each of the first `geology` steps is five million years of crust; each later step six orbital hours.
inline std::string ageText(int step, int geology = 60)
{
    char out[96];
    if (step <= geology)
        std::snprintf(out, sizeof out, "%d MILLION YEARS", step * 5);
    else
    {
        const int hours = (step - geology) * 6;
        std::snprintf(out, sizeof out, "%d MILLION YEARS, %d DAYS %d HOURS", geology * 5, hours / 24, hours % 24);
    }
    return out;
}

// PlanetGround's digest plus every field the browser shows (weather, life, drainage, bridges), so a
// client whose layers or signs drifted cannot read "matches the host".
inline uint64_t digestOf(const planet::World& w, uint32_t seed)
{
    // planetground::digest only reads through the pointer; the aliasing pointer owns nothing.
    planetground::Snapshot snap{std::shared_ptr<const planet::World>(std::shared_ptr<const planet::World>(), &w), seed,
                                planetground::kSimulationVersion, w.step};
    uint64_t h = planetground::digest(snap);
    for (const planet::Cell& c : w.cells)
    {
        for (double v : {c.air, c.rain, c.light, c.tide, c.water, c.ice, c.plants, c.herd})
        {
            uint64_t bits;
            std::memcpy(&bits, &v, sizeof bits);
            h = genfield::mix(h ^ bits);
        }
        h = genfield::mix(h ^ (uint64_t(uint32_t(c.down)) << 1) ^ uint64_t(c.bridge) ^ (uint64_t(uint32_t(c.basin)) << 33));
    }
    return genfield::mix(h ^ uint64_t(w.events.size()));
}

// What a save file says, once read and checked against the host's settings.
struct Saved
{
    bool present = false;   // False: no save, start fresh without a message.
    std::string refused;    // Non-empty: the save exists but cannot be used, and why.
    int step = 0;
    uint64_t digest = 0;
    bool ok() const { return present && refused.empty(); }
};

class Session
{
public:
    explicit Session(Settings s) : settings_(s), world_(std::make_shared<planet::World>(s.seed, s.depth)) {}

    const Settings& settings() const { return settings_; }
    const planet::World& world() const { return *world_; }
    std::shared_ptr<const planet::World> shared() const { return world_; }
    int step() const { return world_->step; }
    bool done() const { return step() >= settings_.target || !error_.empty(); }
    bool paused() const { return paused_; }
    void pause(bool p) { paused_ = p; }
    double progress() const { return settings_.target <= 0 ? 1 : std::clamp(double(step()) / settings_.target, 0., 1.); }
    const std::string& error() const { return error_; }
    uint64_t digest() const { return digestOf(*world_, settings_.seed); }

    // Replaying to a saved step: the steps up to it are not new work.
    bool resuming() const { return resumeStep_ > step(); }
    int resumeStep() const { return resumeStep_; }

    // Adopt a checked save: replay to its step, then compare the digest there.
    void resume(const Saved& s)
    {
        if (!s.ok())
            return;
        resumeStep_ = s.step;
        resumeDigest_ = s.digest;
    }

    // Advances whole steps until the target, `maxSteps`, or until `elapsedMs()` reaches `budgetMs`
    // after a step. Always stops at a completed step. Returns the number of steps taken.
    int advance(int maxSteps, const std::function<double()>& elapsedMs = {}, double budgetMs = 0)
    {
        int taken = 0;
        while (!done() && !paused_ && taken < maxSteps)
        {
            world_->tick();
            ++taken;
            if (step() == resumeStep_ && resumeDigest_ != 0)
            {
                if (digest() != resumeDigest_)
                {
                    char why[160];
                    std::snprintf(why, sizeof why, "THE SAVE DOES NOT MATCH THIS WORLD AT STEP %d", resumeStep_);
                    error_ = why;
                }
                resumeDigest_ = 0;
            }
            if (elapsedMs && budgetMs > 0 && elapsedMs() >= budgetMs)
                break;
        }
        return taken;
    }

private:
    Settings settings_;
    std::shared_ptr<planet::World> world_;
    bool paused_ = false;
    int resumeStep_ = -1;
    uint64_t resumeDigest_ = 0;
    std::string error_;
};

inline std::string saveText(const Session& s)
{
    char out[256];
    std::snprintf(out, sizeof out, "%s %u\nsimulation %u\nseed %u depth %d target %d\nstep %d\ndigest %016" PRIx64 "\n", kSaveMagic,
                  kSaveVersion, planetground::kSimulationVersion, s.settings().seed, s.settings().depth, s.settings().target, s.step(),
                  s.digest());
    return out;
}

// Reads a save for the host's settings. An empty text means no save. A different target step is
// fine (generation continues to the new target); anything else that differs is refused.
inline Saved readSave(const std::string& text, const Settings& wanted)
{
    Saved out;
    if (text.empty())
        return out;
    out.present = true;
    std::istringstream in(text);
    std::string magic, word;
    unsigned format = 0, simulation = 0, seed = 0;
    int depth = 0, target = 0;
    std::string digestHex;
    in >> magic >> format;
    if (!in || magic != kSaveMagic)
    {
        out.refused = "NOT A WORLD BROWSER SAVE";
        return out;
    }
    char why[200];
    if (format != kSaveVersion)
    {
        std::snprintf(why, sizeof why, "SAVE FORMAT %u IS NOT SUPPORTED. THIS BUILD READS FORMAT %u", format, kSaveVersion);
        out.refused = why;
        return out;
    }
    std::string a, b, c, d;
    if (!(in >> a >> simulation >> b >> seed >> c >> depth >> d >> target) || a != "simulation" || b != "seed" || c != "depth" ||
        d != "target")
    {
        out.refused = "THE SAVE IS DAMAGED";
        return out;
    }
    if (simulation != planetground::kSimulationVersion)
    {
        std::snprintf(why, sizeof why, "SAVED BY PLANET SIMULATION %u. THIS BUILD RUNS %u", simulation, planetground::kSimulationVersion);
        out.refused = why;
        return out;
    }
    std::string e, f;
    if (!(in >> e >> out.step >> f >> digestHex) || e != "step" || f != "digest" || digestHex.size() != 16 ||
        digestHex.find_first_not_of("0123456789abcdef") != std::string::npos)
    {
        out.refused = "THE SAVE IS DAMAGED";
        return out;
    }
    out.digest = std::stoull(digestHex, nullptr, 16);
    if (seed != wanted.seed || depth != wanted.depth)
    {
        std::snprintf(why, sizeof why, "THE SAVE IS SEED %u DEPTH %d. THE HOST ASKED FOR SEED %u DEPTH %d", seed, depth, wanted.seed,
                      wanted.depth);
        out.refused = why;
        return out;
    }
    if (out.step < 0 || out.step > wanted.target)
    {
        std::snprintf(why, sizeof why, "THE SAVE IS AT STEP %d, PAST THE TARGET %d", out.step, wanted.target);
        out.refused = why;
        return out;
    }
    if (out.digest == 0)
        out.refused = "THE SAVE IS DAMAGED";
    return out;
}

// Who may change generation. Settings belong to the server: a joining client never changes them.
enum class Request : uint8_t
{
    Pause = 0,
    Resume = 1,
    NewWorld = 2,
};

inline std::string authorize(bool fromHost, Request r, bool groundDependsOnWorld, const Settings* proposed = nullptr)
{
    if (!fromHost)
        return "ONLY THE HOST CHANGES THE WORLD. JOINING NEVER CHANGES GENERATION";
    if (r == Request::NewWorld)
    {
        if (groundDependsOnWorld)
            return "THIS FIELD RIDES ON THIS WORLD. RESTART THE SERVER TO CHANGE IT";
        if (!proposed)
            return "NO SETTINGS GIVEN";
        if (std::string bad = validate(*proposed); !bad.empty())
            return bad;
    }
    return {};
}

// ---------------------------------------------------------------------------------------------
// Reaches and regions.

inline bool validCell(const planet::World& w, int cell) { return cell >= 0 && cell < w.size(); }

// The downstream path from a cell, the cell included, ending at the sea or a sink.
inline std::vector<int> outletPath(const planet::World& w, int cell)
{
    std::vector<int> path;
    for (int c = cell; validCell(w, c) && int(path.size()) <= w.size(); c = w.cells[size_t(c)].down)
    {
        path.push_back(c);
        if (w.cells[size_t(c)].h <= 0)
            break;
    }
    return path;
}

inline uint64_t reachDigest(const planet::World& w, int cell)
{
    uint64_t h = genfield::mix(uint64_t(cell) + 0x9e3779b97f4a7c15ull);
    for (int c : outletPath(w, cell))
        h = genfield::mix(h ^ (uint64_t(uint32_t(c)) << 1) ^ uint64_t(w.cells[size_t(c)].h > 0));
    return h;
}

struct RegionRef
{
    uint32_t seed = 0;
    int depth = 0;
    int step = -1;
    int cell = -1;
    uint64_t reach = 0;
    std::vector<int> outlet; // As it was when selected; for the stale message.
    bool valid() const { return cell >= 0; }
};

// Selects the reach at a land cell. Returns an empty ref and a reason for sea or a bad cell.
inline RegionRef selectReach(const planet::World& w, uint32_t seed, int depth, int cell, std::string* why = nullptr)
{
    char text[120];
    if (!validCell(w, cell))
    {
        std::snprintf(text, sizeof text, "CELL %d DOES NOT EXIST ON THIS WORLD", cell);
        if (why)
            *why = text;
        return {};
    }
    if (w.cells[size_t(cell)].h <= 0)
    {
        if (why)
            *why = "THAT IS SEA. PICK LAND TO FOLLOW A REACH";
        return {};
    }
    return {seed, depth, w.step, cell, reachDigest(w, cell), outletPath(w, cell)};
}

// Empty when the region still describes this world; otherwise why it was rejected.
inline std::string checkRegion(const RegionRef& r, const planet::World& w, uint32_t seed, int depth)
{
    char text[200];
    if (!r.valid())
        return "NO REGION SELECTED";
    if (r.seed != seed || r.depth != depth)
    {
        std::snprintf(text, sizeof text, "THAT REGION IS FROM SEED %u DEPTH %d. THIS WORLD IS SEED %u DEPTH %d", r.seed, r.depth, seed,
                      depth);
        return text;
    }
    if (r.step > w.step)
    {
        std::snprintf(text, sizeof text, "THAT REGION IS FROM STEP %d, AHEAD OF THIS WORLD AT STEP %d", r.step, w.step);
        return text;
    }
    if (!validCell(w, r.cell))
    {
        std::snprintf(text, sizeof text, "CELL %d DOES NOT EXIST ON THIS WORLD", r.cell);
        return text;
    }
    if (reachDigest(w, r.cell) == r.reach)
        return {};
    if (w.cells[size_t(r.cell)].h <= 0)
    {
        std::snprintf(text, sizeof text, "STALE REGION: CELL %d IS UNDER THE SEA SINCE STEP %d", r.cell, r.step);
        return text;
    }
    const std::vector<int> now = outletPath(w, r.cell);
    size_t i = 0;
    while (i < now.size() && i < r.outlet.size() && now[i] == r.outlet[i])
        ++i;
    const int from = i > 0 ? now[i - 1] : r.cell;
    if (i < now.size())
        std::snprintf(text, sizeof text, "STALE REGION: THE REACH FROM CELL %d NOW FLOWS FROM %d TO %d (CHANGED SINCE STEP %d)", r.cell, from,
                      now[i], r.step);
    else
        std::snprintf(text, sizeof text, "STALE REGION: THE REACH FROM CELL %d NOW ENDS AT %d (CHANGED SINCE STEP %d)", r.cell, from, r.step);
    return text;
}

// ---------------------------------------------------------------------------------------------
// F03: layers and the provider seam.

enum class Paint : uint8_t
{
    Ramp,    // Colour by value.
    Classes, // A few ordered classes; category 0 is the sea.
    Hashed   // Many arbitrary ids (basins, plates); colour by category.
};

struct LayerSample
{
    bool supported = false; // False: the model has no data for this layer here (or yet).
    double value = 0;       // 0..1 for colour ramps.
    int category = -1;      // For Classes and Hashed layers; -1 otherwise.
    std::string text;       // What a rider reads in the inspector.
    Paint paint = Paint::Ramp;
};

class LayerProvider
{
public:
    virtual ~LayerProvider() = default;
    virtual std::string id() const = 0;    // Stable key; a registered provider with the same id replaces this one.
    virtual std::string label() const = 0; // Shown in the browser.
    virtual bool technical() const = 0;    // Hidden until inspection is on.
    virtual LayerSample sample(const planet::World& w, int cell) const = 0;
};

namespace layers
{
inline bool afterGeology(const planet::World& w) { return w.step >= w.geology; }

inline bool coastal(const planet::World& w, int cell)
{
    const bool land = w.cells[size_t(cell)].h > 0;
    for (int j : w.grid.links[size_t(cell)])
        if ((w.cells[size_t(j)].h > 0) != land)
            return true;
    return false;
}

inline const char* biomeName(int b)
{
    static const char* names[] = {"OCEAN", "ICE", "TUNDRA", "DESERT", "GRASSLAND", "WOODLAND", "RAINFOREST", "WETLAND", "MOUNTAIN", "BARE GROUND"};
    return b >= 0 && b < 10 ? names[b] : "UNKNOWN";
}

// A coarse biome from the snapshot alone. Strata (#34) and BiomeRecipes can replace it by id.
inline int biomeOf(const planet::Cell& c)
{
    if (c.h <= 0)
        return 0;
    if (c.ice > 0.5 || c.temp < -10)
        return 1;
    if (c.h > 2600)
        return 8;
    if (c.temp < 2)
        return 2;
    if (c.water > 1)
        return 7;
    if (c.meanRain < 0.001 && c.plants < 0.2)
        return c.temp > 20 ? 3 : 9;
    if (c.plants < 0.35)
        return 4;
    return c.meanRain > 0.08 && c.temp > 20 ? 6 : 5;
}

template <class F>
class Lambda final : public LayerProvider
{
public:
    Lambda(std::string id, std::string label, bool technical, F f) : id_(std::move(id)), label_(std::move(label)), technical_(technical), f_(f) {}
    std::string id() const override { return id_; }
    std::string label() const override { return label_; }
    bool technical() const override { return technical_; }
    LayerSample sample(const planet::World& w, int cell) const override { return validCell(w, cell) ? f_(w, cell) : LayerSample{}; }

private:
    std::string id_, label_;
    bool technical_;
    F f_;
};

template <class F>
std::shared_ptr<const LayerProvider> make(std::string id, std::string label, bool technical, F f)
{
    return std::make_shared<Lambda<F>>(std::move(id), std::move(label), technical, f);
}

inline std::string fmt(const char* format, double a, double b = 0, double c = 0)
{
    char out[160];
    std::snprintf(out, sizeof out, format, a, b, c);
    return out;
}
} // namespace layers

class Layers
{
public:
    // Adds a provider, replacing any with the same id in place (so the list order stays stable).
    void add(std::shared_ptr<const LayerProvider> p)
    {
        for (auto& existing : list_)
            if (existing->id() == p->id())
            {
                existing = std::move(p);
                return;
            }
        list_.push_back(std::move(p));
    }
    const LayerProvider* find(const std::string& id) const
    {
        for (const auto& p : list_)
            if (p->id() == id)
                return p.get();
        return nullptr;
    }
    std::vector<const LayerProvider*> visible(bool inspect) const
    {
        std::vector<const LayerProvider*> out;
        for (const auto& p : list_)
            if (inspect || !p->technical())
                out.push_back(p.get());
        return out;
    }
    size_t size() const { return list_.size(); }

    static Layers defaults()
    {
        using namespace layers;
        Layers l;
        l.add(make("coast", "COAST", false, [](const planet::World& w, int i) {
            const auto& c = w.cells[size_t(i)];
            const bool shore = coastal(w, i);
            LayerSample s{true, c.h > 0 ? (shore ? 0.6 : 1.0) : (shore ? 0.3 : 0.0), c.h > 0 ? (shore ? 2 : 1) : (shore ? 3 : 0), {},
                          Paint::Classes};
            s.text = c.h > 0 ? (shore ? "SHORE, LAND SIDE" : "INLAND") : (shore ? "SHORE, SEA SIDE" : "OPEN SEA");
            return s;
        }));
        l.add(make("drainage", "DRAINAGE", false, [](const planet::World& w, int i) {
            const auto& c = w.cells[size_t(i)];
            if (c.h <= 0)
                return LayerSample{true, 0, 0, "SEA", Paint::Classes};
            // Land starts above the sea's colour, so a dry ridge never reads as water.
            LayerSample s{true, 0.2 + 0.8 * std::clamp(std::log2(double(c.area)) / 4.0, 0., 1.), 1, {}, Paint::Classes};
            const auto path = outletPath(w, i);
            const bool sea = !path.empty() && w.cells[size_t(path.back())].h <= 0;
            char t[160];
            std::snprintf(t, sizeof t, "%d CELLS UPSTREAM, %s IN %zu", c.area, sea ? "SEA" : "SINK", path.size() - 1);
            s.text = t;
            return s;
        }));
        l.add(make("basin", "BASIN", true, [](const planet::World& w, int i) {
            const auto& c = w.cells[size_t(i)];
            return LayerSample{true, 0, c.basin, fmt("BASIN %.0f", c.basin), Paint::Hashed};
        }));
        l.add(make("plate", "PLATE", true, [](const planet::World& w, int i) {
            const auto& c = w.cells[size_t(i)];
            return LayerSample{true, 0, c.plate, fmt("PLATE %.0f, MAGMA %.2f", c.plate, c.magma), Paint::Hashed};
        }));
        l.add(make("rainfall", "RAINFALL", false, [](const planet::World& w, int i) {
            const auto& c = w.cells[size_t(i)];
            if (!afterGeology(w))
                return LayerSample{false, 0, -1, "NO RAIN BEFORE THE OCEANS FILL"};
            const double v = std::clamp((std::log10(std::max(c.meanRain, 1e-6)) + 5) / 4.5, 0., 1.);
            return LayerSample{true, v, -1, fmt("MEAN %.3f, NOW %.3f", c.meanRain, c.rain)};
        }));
        l.add(make("temperature", "TEMPERATURE", false, [](const planet::World& w, int i) {
            const auto& c = w.cells[size_t(i)];
            if (!afterGeology(w))
                return LayerSample{false, 0, -1, "NO CLIMATE BEFORE THE OCEANS FILL"};
            return LayerSample{true, std::clamp((c.temp + 35) / 70, 0., 1.), -1, fmt("%.1f DEGREES", c.temp)};
        }));
        l.add(make("daylight", "DAYLIGHT", false, [](const planet::World& w, int i) {
            const auto& c = w.cells[size_t(i)];
            if (!afterGeology(w))
                return LayerSample{false, 0, -1, "NO SUN MODEL BEFORE THE OCEANS FILL"};
            return LayerSample{true, std::clamp(c.light, 0., 1.), -1, c.light > 0.01 ? fmt("DAYLIGHT %.0f%%", c.light * 100) : "NIGHT"};
        }));
        l.add(make("life", "LIFE", false, [](const planet::World& w, int i) {
            const auto& c = w.cells[size_t(i)];
            if (c.h <= 0)
                return LayerSample{true, 0, 0, "NO LAND LIFE AT SEA", Paint::Classes};
            if (!afterGeology(w))
                return LayerSample{false, 0, -1, "LIFE BEGINS AFTER THE EPOCHS"};
            return LayerSample{true, 0.2 + 0.8 * std::clamp(c.plants, 0., 1.), 1, fmt("PLANTS %.0f%%, GRAZERS %.2f", c.plants * 100, c.herd),
                               Paint::Classes};
        }));
        l.add(make("biome", "BIOME", false, [](const planet::World& w, int i) {
            const auto& c = w.cells[size_t(i)];
            if (!afterGeology(w))
                return LayerSample{c.h <= 0, 0, c.h <= 0 ? 0 : -1, c.h <= 0 ? "OCEAN" : "BARE CRUST BEFORE LIFE", Paint::Classes};
            const int b = biomeOf(c);
            return LayerSample{true, b / 9.0, b, biomeName(b), Paint::Classes};
        }));
        l.add(make("sky", "SKY", false, [](const planet::World& w, int i) {
            const auto& c = w.cells[size_t(i)];
            if (!afterGeology(w))
                return LayerSample{false, 0, -1, "NO SKY MODEL BEFORE THE OCEANS FILL"};
            const double cloud = std::clamp(c.air, 0., 1.);
            char t[160];
            std::snprintf(t, sizeof t, "CLOUD %.0f%%, %s, %s", cloud * 100, c.rain > 0.05 ? (c.temp < 0 ? "SNOWING" : "RAINING") : "DRY",
                          c.light > 0.01 ? "DAY" : "NIGHT");
            return LayerSample{true, cloud, -1, t};
        }));
        return l;
    }

private:
    std::vector<std::shared_ptr<const LayerProvider>> list_;
};

// ---------------------------------------------------------------------------------------------
// F04: local indicators.

enum class Sign : uint8_t
{
    Wind,
    Tide,
    Cloud,
    Snow,
    Flood,
    Crossing,
    Count
};

// Every sign has its own silhouette, so colour is never the only cue.
enum class Shape : uint8_t
{
    Arrow,
    Wave,
    Circle,
    Star,
    Triangle,
    Square
};

inline Shape shapeOf(Sign s)
{
    switch (s)
    {
    case Sign::Wind: return Shape::Arrow;
    case Sign::Tide: return Shape::Wave;
    case Sign::Cloud: return Shape::Circle;
    case Sign::Snow: return Shape::Star;
    case Sign::Flood: return Shape::Triangle;
    default: return Shape::Square;
    }
}

inline const char* signName(Sign s)
{
    static const char* names[] = {"WIND", "TIDE", "CLOUD", "SNOW", "FLOOD", "CROSSING"};
    return names[size_t(s) < 6 ? size_t(s) : 0];
}

struct Indicator
{
    Sign sign = Sign::Wind;
    bool supported = false; // The model has data for this here.
    bool active = false;    // It applies here now.
    int horizonSteps = 0;   // 0: now. >0 would be a forecast; shown only when supported.
    double value = 0;
    double bearing = 0;     // Degrees clockwise from north, for wind.
    std::string caption;    // Caption text, or why it is unsupported.
};

class IndicatorProvider
{
public:
    virtual ~IndicatorProvider() = default;
    virtual Sign sign() const = 0;
    virtual Indicator sample(const planet::World& w, int cell) const = 0;
};

// Local east and north at a direction (east along the planet's spin).
inline void tangent(planet::V p, planet::V& east, planet::V& north)
{
    planet::V e = planet::V{0, 0, 1}.cross(p);
    if (e.length() < 1e-9)
        e = planet::V{0, 1, 0};
    east = e.unit();
    north = p.cross(east).unit();
}

inline double bearingOf(planet::V p, planet::V direction)
{
    planet::V east, north;
    tangent(p, east, north);
    double b = std::atan2(direction.dot(east), direction.dot(north)) * 57.29577951308232;
    return b < 0 ? b + 360 : b;
}

inline const char* compass(double bearing)
{
    static const char* names[] = {"NORTH", "NORTHEAST", "EAST", "SOUTHEAST", "SOUTH", "SOUTHWEST", "WEST", "NORTHWEST"};
    return names[int(std::floor(std::fmod(bearing + 22.5 + 360, 360) / 45)) % 8];
}

namespace indicators
{
template <class F>
class Lambda final : public IndicatorProvider
{
public:
    Lambda(Sign s, F f) : s_(s), f_(f) {}
    Sign sign() const override { return s_; }
    Indicator sample(const planet::World& w, int cell) const override
    {
        Indicator out = validCell(w, cell) ? f_(w, cell) : Indicator{s_, false, false, 0, 0, 0, "NO CELL"};
        out.sign = s_;
        return out;
    }

private:
    Sign s_;
    F f_;
};
template <class F>
std::shared_ptr<const IndicatorProvider> make(Sign s, F f)
{
    return std::make_shared<Lambda<F>>(s, f);
}

inline Indicator unsupported(Sign s, std::string why) { return {s, false, false, 0, 0, 0, std::move(why)}; }
} // namespace indicators

class Indicators
{
public:
    void add(std::shared_ptr<const IndicatorProvider> p)
    {
        for (auto& existing : list_)
            if (existing->sign() == p->sign())
            {
                existing = std::move(p);
                return;
            }
        list_.push_back(std::move(p));
    }
    std::vector<Indicator> at(const planet::World& w, int cell) const
    {
        std::vector<Indicator> out;
        for (const auto& p : list_)
            out.push_back(p->sample(w, cell));
        return out;
    }
    // What the browser and captions show: supported, active and, for forecasts, explicitly supported.
    static std::vector<Indicator> shown(const std::vector<Indicator>& all)
    {
        std::vector<Indicator> out;
        for (const Indicator& i : all)
            if (i.supported && i.active)
                out.push_back(i);
        return out;
    }

    static Indicators defaults()
    {
        using indicators::make;
        using indicators::unsupported;
        Indicators l;
        l.add(make(Sign::Wind, [](const planet::World& w, int i) {
            if (!layers::afterGeology(w))
                return unsupported(Sign::Wind, "NO WIND MODEL BEFORE THE OCEANS FILL");
            // World::weather's own prevailing wind at this cell.
            const planet::V p = w.grid.points[size_t(i)];
            const planet::V wind = planet::V{0, 0, 1}.cross(p) * (std::abs(p.z) > .32 && std::abs(p.z) < .72 ? 1 : -1);
            if (wind.length() < 1e-9)
                return unsupported(Sign::Wind, "CALM AT THE POLE");
            Indicator out{Sign::Wind, true, true, 0, 1, bearingOf(p, wind), {}};
            out.caption = std::string("WIND BLOWING ") + compass(out.bearing);
            return out;
        }));
        l.add(make(Sign::Tide, [](const planet::World& w, int i) {
            if (!layers::afterGeology(w))
                return unsupported(Sign::Tide, "NO MOONS IN THE MODEL YET");
            const auto& c = w.cells[size_t(i)];
            if (c.h > 0 && !layers::coastal(w, i))
                return unsupported(Sign::Tide, "NO SEA WITHIN REACH");
            Indicator out{Sign::Tide, true, std::abs(c.tide) > 0.15, 0, c.tide, 0, {}};
            out.caption = c.tide > 0 ? "HIGH TIDE PULL" : "LOW TIDE PULL";
            return out;
        }));
        l.add(make(Sign::Cloud, [](const planet::World& w, int i) {
            if (!layers::afterGeology(w))
                return unsupported(Sign::Cloud, "NO SKY MODEL BEFORE THE OCEANS FILL");
            const auto& c = w.cells[size_t(i)];
            Indicator out{Sign::Cloud, true, c.air > 0.3 || c.rain > 0.05, 0, std::clamp(c.air, 0., 1.), 0, {}};
            out.caption = c.rain > 0.05 ? (c.temp < 0 ? "SNOW FALLING" : "RAIN FALLING") : c.air > 0.6 ? "HEAVY CLOUD" : "CLOUD OVERHEAD";
            return out;
        }));
        l.add(make(Sign::Snow, [](const planet::World& w, int i) {
            if (!layers::afterGeology(w))
                return unsupported(Sign::Snow, "NO CLIMATE BEFORE THE OCEANS FILL");
            const auto& c = w.cells[size_t(i)];
            Indicator out{Sign::Snow, true, c.ice > 0.01 && c.temp < 0, 0, std::clamp(c.ice, 0., 1.), 0, {}};
            out.caption = c.ice > 1 ? "DEEP SNOW AND ICE" : "SNOW ON THE GROUND";
            return out;
        }));
        l.add(make(Sign::Flood, [](const planet::World& w, int i) {
            const auto& c = w.cells[size_t(i)];
            if (c.h <= 0)
                return unsupported(Sign::Flood, "AT SEA");
            bool recent = false;
            for (auto it = w.events.rbegin(); it != w.events.rend() && it->step >= w.step - 8; ++it)
                recent |= it->cell == i && std::string(it->kind) == "flood";
            // World::weather floods a crossing or settlement above one unit of standing water.
            Indicator out{Sign::Flood, true, c.water > 1 || recent, 0, std::clamp(c.water, 0., 2.) / 2, 0, {}};
            out.caption = c.water > 1 ? "FLOOD WATER HERE" : "FLOODED RECENTLY";
            return out;
        }));
        l.add(make(Sign::Crossing, [](const planet::World& w, int i) {
            const auto& c = w.cells[size_t(i)];
            if (c.h <= 0)
                return unsupported(Sign::Crossing, "AT SEA");
            // The planet tracks one bridge flag per cell. Fords and banks come from Watercourse (#35).
            Indicator out{Sign::Crossing, true, c.bridge, 0, c.bridge ? 1. : 0., 0, "A BRIDGE CROSSES HERE"};
            return out;
        }));
        return l;
    }

private:
    std::vector<std::shared_ptr<const IndicatorProvider>> list_;
};

// ---------------------------------------------------------------------------------------------
// F02: scales, focus and bearing.

enum class Scale : uint8_t
{
    Rider,
    Globe,
    Regional,
    Trail
};

inline const char* scaleName(Scale s)
{
    switch (s)
    {
    case Scale::Globe: return "ORBIT GLOBE";
    case Scale::Regional: return "REGIONAL MAP";
    case Scale::Trail: return "TRAIL CLOSE-UP";
    default: return "RIDER";
    }
}

// Screen units per planet radius at each scale.
inline double zoomOf(Scale s) { return s == Scale::Trail ? 12 : s == Scale::Regional ? 4 : 1; }

struct View
{
    Scale scale = Scale::Rider;
    int focus = -1;       // The selected cell, kept across scales.
    double bearing = 0;   // The rider's heading, degrees clockwise from north; kept across scales.
    double riderYaw = 0;  // The rider's camera yaw when the browser opened, given back on return.
    int riderCell = -1;
};

// An orthographic, heading-up projection centred on the focus. The same centre and up at every
// scale, so the selected coordinate and bearing hold while zooming.
struct Projection
{
    planet::V centre{1, 0, 0}, right{0, 1, 0}, up{0, 0, 1};
    double zoom = 1;
    // Screen position in planet radii (x right, y up) and whether the point faces the viewer.
    bool project(planet::V p, double& x, double& y) const
    {
        x = p.dot(right) * zoom;
        y = p.dot(up) * zoom;
        return p.dot(centre) > 0;
    }
};

inline Projection projectionOf(const planet::World& w, const View& v)
{
    Projection out;
    out.zoom = zoomOf(v.scale);
    if (!validCell(w, v.focus))
        return out;
    const planet::V c = w.grid.points[size_t(v.focus)];
    planet::V east, north;
    tangent(c, east, north);
    const double b = v.bearing * 0.017453292519943295;
    // Heading-up: the rider's bearing points up the screen.
    out.centre = c;
    out.up = (north * std::cos(b) + east * std::sin(b)).unit();
    out.right = out.up.cross(c).unit();
    return out;
}

class Browser
{
public:
    const View& view() const { return view_; }
    bool open() const { return view_.scale != Scale::Rider; }

    void openAt(int riderCell, double bearing, double riderYaw)
    {
        view_ = {Scale::Globe, riderCell, bearing, riderYaw, riderCell};
    }
    void zoomIn()
    {
        if (view_.scale == Scale::Globe)
            view_.scale = Scale::Regional;
        else if (view_.scale == Scale::Regional)
            view_.scale = Scale::Trail;
    }
    void zoomOut()
    {
        if (view_.scale == Scale::Trail)
            view_.scale = Scale::Regional;
        else if (view_.scale == Scale::Regional)
            view_.scale = Scale::Globe;
    }
    void focus(int cell) { view_.focus = cell; }
    // Back to the rider. Returns the yaw to restore.
    double close()
    {
        view_.scale = Scale::Rider;
        view_.focus = view_.riderCell;
        return view_.riderYaw;
    }

private:
    View view_;
};

// ---------------------------------------------------------------------------------------------
// F05: options, palettes and captions.

struct Options
{
    bool captions = false;
    bool highContrast = false;
    bool shapeSigns = true;
    bool reducedMotion = false;
    int foliage = 2; // 0 sparse, 1 half, 2 full.
    bool operator==(const Options&) const = default;
};

inline double foliageScale(int foliage) { return foliage <= 0 ? 0.25 : foliage == 1 ? 0.5 : 1.0; }
inline const char* foliageName(int foliage) { return foliage <= 0 ? "SPARSE" : foliage == 1 ? "HALF" : "FULL"; }

// Seconds for a scale change. Reduced motion cuts instantly.
inline double transitionSeconds(const Options& o) { return o.reducedMotion ? 0 : 0.35; }

struct Rgb
{
    uint8_t r = 0, g = 0, b = 0;
    bool operator==(const Rgb&) const = default;
};

inline double luminance(Rgb c)
{
    auto lin = [](uint8_t v) {
        const double s = v / 255.0;
        return s <= 0.04045 ? s / 12.92 : std::pow((s + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * lin(c.r) + 0.7152 * lin(c.g) + 0.0722 * lin(c.b);
}

// WCAG contrast ratio, 1 to 21.
inline double contrast(Rgb a, Rgb b)
{
    const double x = luminance(a) + 0.05, y = luminance(b) + 0.05;
    return x > y ? x / y : y / x;
}

struct Palette
{
    Rgb panel, text, dim, accent, outlet, rider;
    Rgb sign[size_t(Sign::Count)];
};

inline Palette paletteFor(bool highContrast)
{
    Palette p;
    if (highContrast)
    {
        p.panel = {0, 0, 0};
        p.text = {255, 255, 255};
        p.dim = {230, 230, 230};
        p.accent = {255, 236, 0};
        p.outlet = {0, 230, 255};
        p.rider = {255, 90, 200};
        const Rgb signs[] = {{255, 255, 255}, {0, 230, 255}, {210, 210, 210}, {190, 240, 255}, {255, 160, 0}, {255, 236, 0}};
        for (size_t i = 0; i < 6; ++i)
            p.sign[i] = signs[i];
    }
    else
    {
        // TrailMenu's dark panel and lime accent.
        p.panel = {12, 18, 16};
        p.text = {244, 244, 236};
        p.dim = {170, 172, 164};
        p.accent = {196, 255, 40};
        p.outlet = {255, 206, 72};
        p.rider = {255, 120, 160};
        const Rgb signs[] = {{220, 230, 235}, {90, 180, 230}, {200, 200, 205}, {225, 240, 255}, {240, 120, 60}, {235, 200, 120}};
        for (size_t i = 0; i < 6; ++i)
            p.sign[i] = signs[i];
    }
    return p;
}

inline Rgb mixRgb(Rgb a, Rgb b, double t)
{
    t = std::clamp(t, 0., 1.);
    auto m = [&](uint8_t x, uint8_t y) { return uint8_t(std::lround(x + (y - x) * t)); };
    return {m(a.r, b.r), m(a.g, b.g), m(a.b, b.b)};
}

// A cell's colour on the map for one layer. High contrast uses a dark-to-bright ramp and
// alternating light and dark categories, so neighbours never blur into one tone.
inline Rgb layerColour(const LayerSample& s, bool highContrast)
{
    if (!s.supported)
        return highContrast ? Rgb{40, 40, 40} : Rgb{70, 72, 70};
    if (s.paint == Paint::Classes && s.category == 0)
        return highContrast ? Rgb{0, 40, 120} : Rgb{24, 64, 104}; // The sea.
    if (s.paint == Paint::Hashed)
    {
        if (highContrast)
            return (s.category & 1) ? Rgb{255, 255, 255} : Rgb{0, 120, 255};
        const uint64_t h = genfield::mix(uint64_t(uint32_t(s.category)) * 0x9e37ull + 7);
        return {uint8_t(80 + (h & 127)), uint8_t(80 + ((h >> 8) & 127)), uint8_t(80 + ((h >> 16) & 127))};
    }
    if (highContrast)
        return mixRgb({0, 30, 110}, {255, 236, 0}, s.value);
    return mixRgb({28, 52, 84}, {176, 214, 120}, s.value);
}

inline std::string captionFor(const Indicator& i, const Options& o)
{
    // With shape signs on, the caption names the sign's silhouette too, for riders who read the HUD
    // without the drawing.
    static const char* shapes[] = {"ARROW", "WAVE", "CIRCLE", "STAR", "TRIANGLE", "SQUARE"};
    std::string out = o.shapeSigns ? std::string("[") + shapes[size_t(shapeOf(i.sign))] + "] " : std::string();
    return out + i.caption;
}

// Riding captions: a backing behind white text. High contrast makes the backing opaque and the text
// larger, so captions stay readable over a bright sky or snow.
struct CaptionStyle
{
    Rgb text, back;
    double backAlpha = 0.55;
    double scale = 1;
};

inline CaptionStyle captionStyle(const Options& o)
{
    if (o.highContrast)
        return {{255, 255, 255}, {0, 0, 0}, 1.0, 1.25};
    return {{244, 244, 236}, {12, 18, 16}, 0.55, 1.0};
}

// Caption contrast over the brightest scene the route has (a white sky).
inline double captionContrastOnBright(const CaptionStyle& s) { return contrast(s.text, mixRgb({255, 255, 255}, s.back, s.backAlpha)); }

// The map's zoom between scales. Reduced motion (seconds 0) jumps straight to the target.
struct ZoomAnim
{
    double from = 1, to = 1, start = 0, seconds = 0;
    double at(double now) const
    {
        if (seconds <= 0 || now >= start + seconds)
            return to;
        const double t = std::clamp((now - start) / seconds, 0., 1.);
        return from + (to - from) * t * t * (3 - 2 * t);
    }
    void retarget(double now, double target, double secs)
    {
        from = at(now);
        to = target;
        start = now;
        seconds = secs;
    }
};

inline std::string optionsText(const Options& o)
{
    char out[128];
    std::snprintf(out, sizeof out, "captions=%d contrast=%d signs=%d reduced=%d foliage=%d", o.captions, o.highContrast, o.shapeSigns,
                  o.reducedMotion, o.foliage);
    return out;
}

inline std::optional<Options> parseOptions(const std::string& text)
{
    Options o;
    int a, b, c, d, f;
    if (std::sscanf(text.c_str(), "captions=%d contrast=%d signs=%d reduced=%d foliage=%d", &a, &b, &c, &d, &f) != 5)
        return std::nullopt;
    if (f < 0 || f > 2)
        return std::nullopt;
    o.captions = a != 0;
    o.highContrast = b != 0;
    o.shapeSigns = c != 0;
    o.reducedMotion = d != 0;
    o.foliage = f;
    return o;
}

} // namespace worldbrowser

GENFIELD_EXACT_END
