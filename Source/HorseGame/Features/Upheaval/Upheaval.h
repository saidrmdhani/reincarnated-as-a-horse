#pragma once
// Upheaval: legible, permanent scars after an uplift, a quake, an avalanche, a landslide or a lava
// flow, laid over whatever ground the generation field already has (the test field, planet ground or
// a Watercourse network). Plain C++20 with no Unreal types: Tools/Upheaval/tests.cpp runs it offline
// and UpheavalActor.cpp installs it.
//
// Log      The server keeps one ordered log of events. An event is whole numbers only (kind, step, cue,
//          centre, heading, size, magnitude, flags, salt), so it replicates and saves exactly. The land
//          changes at `step`; for `cue` steps before that a peer shows the approach cue.
// Terrain  Terrain (a genfield::Ground) applies the events whose step has come, in log order, on top of
//          the ground underneath. Each event becomes an Imprint: its shape is derived once from the
//          ground as the earlier events left it (downhill, the channel it reaches, the lake it rises
//          in), then it changes height, materials and weights wherever it reaches. Field.h builds the
//          visible triangles and the collision from the same heights, so visible ground is physical
//          ground, and every peer applying the same log prefix builds the same ground.
// Water    With a Watercourse network underneath, a landslide that reaches a channel dams it: the reach
//          is closed below the dam, or redirected through a spill channel cut round the dam's toe, and
//          water ponds behind it. Terrain::filter dries the stretch in Watercourse's own flow; ponds,
//          lakes and channels at their design levels give the coastline (wetAt) and the travel map.
// Seams    Rock, snow and faults are read straight from the planet snapshot (fromPlanet) in the shape
//          Strata (#34) and AlpinePass (#41) will answer: rock family, hardness and exposure; snow
//          depth; a fault's strike. Replace the readers in fromPlanet when those slices land.
// Order    Every answer is a pure function of (base ground, layout, site, log prefix), so peers, patch
//          orders, late joiners and a reloaded server agree. Rescue and refuges come from the same data.
#include "Features/Watercourse/Watercourse.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <set>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

// Every threshold below must round the same on every peer: no FMA contraction here.
GENFIELD_EXACT_BEGIN

namespace upheaval
{

inline constexpr uint32_t kVersion = 1;
inline constexpr double kWadeLimit = 35; // Deepest water a horse walks through, cm.
inline constexpr double kClimb = 35;     // Highest rise between lattice corners 50 cm apart a horse climbs.
inline constexpr int kCoolSteps = 40;    // A lava flow glows, crusts over and turns to basalt over this many steps.

using P2 = stream::detail::P2;
using Line = stream::detail::Line;

namespace detail
{
using genfield::detail::clamp01;
using genfield::detail::lerp;
using genfield::detail::smooth;
using genfield::detail::smoothstep;
namespace dm = genfield::dm;

inline constexpr double kDegrees = dm::kPi / 180;
inline constexpr uint32_t kLook = genfield::layerId("upheaval.look");

inline double dist(double ax, double ay, double bx, double by) { return dm::hypot(ax - bx, ay - by); }
inline double bump(double d, double halfWidth) { return smooth(1 - std::abs(d) / halfWidth); }
inline double unitOf(uint64_t salt, uint64_t k) { return genfield::unit(genfield::mix(salt ^ genfield::mix(k + 0x51ED))); }

inline bool insideBy(const genfield::Layout& l, double x, double y, double margin)
{
    const double u = x - l.originX, v = y - l.originY;
    return u >= margin && v >= margin && u <= l.patchesX * l.patchSize - margin && v <= l.patchesY * l.patchSize - margin;
}
} // namespace detail

// ------------------------------------------------------------------------------------------------
// Events and the log.

enum class Kind : uint8_t
{
    Uplift,     // An eruption raises a cone: shield slopes, crater rim, lava dome. Rising in water, a new island.
    Subsidence, // A quake drops a block along an offset scarp and opens a fissure.
    Avalanche,  // A snow slab releases from steep snowy ground, leaves a bare scar and a runout pile with buried trees.
    Landslide,  // A slope fails: a bare scar, a debris lobe with rockfall. Across a channel it dams the reach.
    LavaFlow,   // A lava front runs downhill from a vent and cools to crust and basalt; a geothermal basin stays.
};
inline constexpr int kKinds = 5;

inline const char* name(Kind k)
{
    static const char* names[] = {"uplift", "subsidence", "avalanche", "landslide", "lava flow"};
    return names[size_t(k) < size_t(kKinds) ? size_t(k) : 0];
}

inline bool parseKind(std::string_view s, Kind& out)
{
    static const char* keys[] = {"uplift", "subsidence", "avalanche", "landslide", "lava"};
    for (int i = 0; i < kKinds; ++i)
        if (s == keys[i] || s == name(Kind(i)))
            return out = Kind(i), true;
    return false;
}

// Whether a kind gives warning. A quake strikes without one.
inline bool cueSupported(Kind k) { return k != Kind::Subsidence; }

inline constexpr int32_t kRedirect = 1;   // Landslide: water cuts a spill channel round the dam instead of ponding.
inline constexpr int32_t kUseHeading = 2; // Fall along `heading` even on sloping ground.

struct Event
{
    Kind kind = Kind::Uplift;
    int32_t step = 0;       // The land changes at this step.
    int32_t cue = 0;        // Steps of approach cue before it.
    int32_t x = 0, y = 0;   // World centre, cm: the cone, the fault's midpoint, the release zone, the vent.
    int32_t heading = 0;    // Degrees. A fault's strike; on flat ground the fall or flow direction.
    int32_t size = 400;     // Footprint radius, cm.
    int32_t magnitude = 100; // Height, throw, deposit or lava thickness, cm.
    int32_t flags = 0;
    uint32_t salt = 0;      // Look: props and particles. Never moves the land.
    bool operator==(const Event&) const = default;
};

inline std::string validate(const Event& e, const genfield::Layout& l)
{
    if (int(e.kind) >= kKinds)
        return "unknown kind";
    if (e.step < 0 || e.cue < 0 || e.cue > 600)
        return "step must be 0 or later and the cue at most 600 steps";
    if (e.size < 150 || e.size > 1500)
        return "size must be 150 to 1500 cm";
    if (e.magnitude < 10 || e.magnitude > 600)
        return "magnitude must be 10 to 600 cm";
    if (e.heading < 0 || e.heading >= 360)
        return "heading must be 0 to 359 degrees";
    const double u = e.x - l.originX, v = e.y - l.originY;
    if (u < 200 || v < 200 || u > l.patchesX * l.patchSize - 200 || v > l.patchesY * l.patchSize - 200)
        return "the centre must lie 2 m or more inside the field";
    return {};
}

struct Log
{
    std::vector<Event> events;
    bool operator==(const Log&) const = default;
};

// The server's only way to add to the log: valid, never in the past, never before the last event.
// Returns why it was refused, or empty.
inline std::string append(Log& log, const Event& e, const genfield::Layout& l, int now)
{
    if (std::string why = validate(e, l); !why.empty())
        return why;
    if (e.step < now)
        return "the step has already passed";
    if (!log.events.empty() && e.step < log.events.back().step)
        return "the log is ordered: an event cannot come before the last one";
    if (log.events.size() >= 64)
        return "the log is full (64 events)";
    log.events.push_back(e);
    return {};
}

// Events whose land has changed by `step`. The log is ordered, so they are a prefix.
inline int appliedCount(const Log& log, int step)
{
    int n = 0;
    while (n < int(log.events.size()) && log.events[size_t(n)].step <= step)
        ++n;
    return n;
}

inline uint64_t digest(const Event& e)
{
    uint64_t h = genfield::mix(uint64_t(e.kind) + 1);
    for (int64_t v : {int64_t(e.step), int64_t(e.cue), int64_t(e.x), int64_t(e.y), int64_t(e.heading), int64_t(e.size), int64_t(e.magnitude),
                      int64_t(e.flags), int64_t(e.salt)})
        h = genfield::mix(h ^ uint64_t(v));
    return h;
}

inline uint64_t digest(const Log& log, int count = -1)
{
    const size_t n = count < 0 ? log.events.size() : std::min(log.events.size(), size_t(count));
    uint64_t h = genfield::mix(kVersion ^ (uint64_t(n) << 32));
    for (size_t i = 0; i < n; ++i)
        h = genfield::mix(h ^ digest(log.events[i]));
    return h;
}

// The server's journal: a header with the clock, then one event per line.
inline std::string save(const Log& log, int step)
{
    std::string out = "upheaval " + std::to_string(kVersion) + " step " + std::to_string(step) + "\n";
    for (const Event& e : log.events)
    {
        char line[200];
        std::snprintf(line, sizeof line, "%d %d %d %d %d %d %d %d %d %u\n", int(e.kind), e.step, e.cue, e.x, e.y, e.heading, e.size, e.magnitude,
                      e.flags, e.salt);
        out += line;
    }
    // The end line: a journal cut short or edited by hand is refused, not half-loaded.
    char end[64];
    std::snprintf(end, sizeof end, "end %d %016llx\n", int(log.events.size()), static_cast<unsigned long long>(digest(log)));
    return out + end;
}

// The furthest step a journal may hold: about four months at a step a second.
inline constexpr int kMaxStep = 10000000;

inline bool load(const std::string& text, const genfield::Layout& l, Log& out, int& step, std::string& error)
{
    std::istringstream in(text);
    std::string word, stepWord;
    uint32_t version = 0;
    if (!(in >> word >> version >> stepWord >> step) || word != "upheaval" || stepWord != "step")
        return error = "not an upheaval journal", false;
    if (version != kVersion)
        return error = "journal version " + std::to_string(version) + ", this build reads " + std::to_string(kVersion), false;
    if (step < 0 || step > kMaxStep)
        return error = "a step out of range: " + std::to_string(step), false;
    Log log;
    std::string line;
    std::getline(in, line); // The rest of the header line.
    bool ended = false;
    while (std::getline(in, line))
    {
        if (line.empty())
            continue;
        if (ended)
            return error = "a line after the end: " + line, false;
        int kind = 0, used = 0;
        if (line.rfind("end ", 0) == 0)
        {
            int count = -1;
            unsigned long long want = 0;
            if (std::sscanf(line.c_str(), "end %d %llx %n", &count, &want, &used) != 2 || size_t(used) != line.size())
                return error = "a malformed end line: " + line, false;
            if (count != int(log.events.size()) || want != digest(log))
                return error = "the end line does not match the events above it", false;
            ended = true;
            continue;
        }
        Event e;
        if (std::sscanf(line.c_str(), "%d %d %d %d %d %d %d %d %d %u %n", &kind, &e.step, &e.cue, &e.x, &e.y, &e.heading, &e.size, &e.magnitude, &e.flags,
                        &e.salt, &used) != 10 ||
            size_t(used) != line.size() || kind < 0 || kind >= kKinds)
            return error = "a malformed event line: " + line, false;
        e.kind = Kind(kind);
        if (std::string why = append(log, e, l, 0); !why.empty())
            return error = "event " + std::to_string(log.events.size()) + ": " + why, false;
    }
    if (!ended)
        return error = "no end line: the journal was cut short", false;
    out = log;
    return true;
}

// ------------------------------------------------------------------------------------------------
// Seams: what the land is made of, read from the planet snapshot. Strata (#34) answers rock with
// strata::Point (rock, exposure); AlpinePass (#41) will answer snow. Until they land these read the
// planet cell directly, in the same shape.

enum class Rock : uint8_t
{
    Soil,
    Sandstone,
    Limestone,
    Granite,
    Basalt,
};

inline const char* name(Rock r)
{
    static const char* names[] = {"soil", "sandstone", "limestone", "granite", "basalt"};
    return names[size_t(r) < 5 ? size_t(r) : 0];
}

struct RockPoint
{
    Rock rock = Rock::Sandstone;
    double hardness = 0.5; // 0 soft fill, 1 hard bedrock.
    double exposure = 0.3; // Share of bare rock on steep faces.
};

struct Snow
{
    double depth = 0; // cm of snow and ice on the ground.
    bool cold = false;
};

struct Fault
{
    bool found = false;
    double strikeX = 1, strikeY = 0; // Unit, world XY on the field.
    int step = -1, cell = -1;        // The planet quake that marks it.
};

struct PlanetEvent
{
    int step = 0, cell = -1;
    Kind kind = Kind::Subsidence;
    int ring = 0; // 0 the site's own cell, 1 a neighbour, 2 the next ring.
};

struct Site
{
    RockPoint rock;
    Snow snow;
    Fault fault;
    std::vector<PlanetEvent> history; // Oldest first.
    int cell = -1;
    std::string source = "authored";
};

// The test field: sandstone under the meadow, a snowpack on high ground, no planet history.
inline Site authoredSite()
{
    Site s;
    s.snow = {80, true};
    return s;
}

// The planet's drainage route from a cell: each cell's down link until the sea or a pit.
inline std::vector<int> route(const planet::World& w, int cell, int limit = 64)
{
    std::vector<int> out;
    for (int c = cell; c >= 0 && c < w.size() && int(out.size()) < limit; c = w.cells[size_t(c)].down)
    {
        if (std::find(out.begin(), out.end(), c) != out.end())
            break;
        out.push_back(c);
    }
    return out;
}

// What the planet says at one cell of a snapshot: its rock, snow, the last nearby quake's strike and
// the hazards it recorded within `rings` links (quakes, eruptions, avalanches), oldest first.
inline Site fromPlanet(const planetground::Snapshot& snap, int face, int cell, int rings = 2)
{
    Site s;
    if (!snap.world || cell < 0 || cell >= snap.world->size())
        return s.source = "authored (no planet cell)", s;
    const planet::World& w = *snap.world;
    const planet::Cell& c = w.cells[size_t(cell)];
    s.cell = cell;
    s.source = "planet";
    // Rock (Strata's shape): magma makes basalt, soluble deep beds limestone, ore-rich stone granite.
    s.rock.rock = c.magma > 0.3 ? Rock::Basalt : c.karst() ? Rock::Limestone : c.stone() > 0.5 ? Rock::Granite : c.sediment > 250 ? Rock::Soil : Rock::Sandstone;
    s.rock.hardness = std::clamp(c.stone() * 1.5 + (c.magma > 0.3 ? 0.3 : 0), 0.0, 1.0);
    s.rock.exposure = std::clamp(1 - c.sediment / (c.sediment + 50), 0.0, 1.0);
    // Snow (AlpinePass's shape): the cell's ice store, normalised water units, as centimetres.
    s.snow.depth = std::clamp(c.ice * 100, 0.0, 400.0);
    s.snow.cold = c.temp < 2;
    // Rings of cells round the site, nearest first.
    std::vector<int> ringOf(size_t(w.size()), -1);
    std::vector<int> frontier{cell};
    ringOf[size_t(cell)] = 0;
    for (int r = 1; r <= rings; ++r)
    {
        std::vector<int> next;
        for (int a : frontier)
            for (int b : w.grid.links[size_t(a)])
                if (ringOf[size_t(b)] < 0)
                    ringOf[size_t(b)] = r, next.push_back(b);
        frontier = next;
    }
    for (const planet::Event& e : w.events)
    {
        if (e.cell < 0 || e.cell >= w.size() || ringOf[size_t(e.cell)] < 0)
            continue;
        Kind k;
        if (!std::strcmp(e.kind, "quake"))
            k = Kind::Subsidence;
        else if (!std::strcmp(e.kind, "eruption"))
            k = Kind::Uplift;
        else if (!std::strcmp(e.kind, "avalanche"))
            k = Kind::Avalanche;
        else
            continue;
        s.history.push_back({e.step, e.cell, k, ringOf[size_t(e.cell)]});
    }
    // The last quake's fault runs across the line from the site to it, in the face's frame.
    for (auto it = s.history.rbegin(); it != s.history.rend(); ++it)
        if (it->kind == Kind::Subsidence && it->cell != cell)
        {
            const planetground::Anchor a = planetground::surfaceOf(w.grid.points[size_t(cell)]);
            const planet::V q = w.grid.points[size_t(it->cell)];
            // Project the quake's direction onto the site's face plane.
            const planet::V p = w.grid.points[size_t(cell)];
            const planet::V d = q - p * p.dot(q);
            const planet::V e1 = planet::cube(face, a.u + 1e-3, a.v) - planet::cube(face, a.u, a.v);
            const planet::V e2 = planet::cube(face, a.u, a.v + 1e-3) - planet::cube(face, a.u, a.v);
            const double du = d.dot(e1), dv = d.dot(e2), n = detail::dm::hypot(du, dv);
            if (n > 0)
                s.fault = {true, -dv / n, du / n, it->step, it->cell};
            break;
        }
    return s;
}

// ------------------------------------------------------------------------------------------------
// What an event leaves.

enum class Material : uint8_t
{
    None,
    Scarp,      // Fresh bare rock: a fault scarp or a slide's scar.
    Fissure,
    Debris,     // A landslide's lobe.
    Rockfall,
    Runout,     // An avalanche's snow and debris pile.
    Ash,
    Pumice,
    Clinker,    // A lava flow's rubbly margins.
    Basalt,     // Cooled lava and the crater rim.
    LavaDome,
    Crust,      // A lava flow's surface: glowing, then crusted, then basalt as it cools.
    Geothermal, // A hot mineral pool.
    Sinter,     // Its pale mineral rim.
};
inline constexpr int kMaterials = 14;

inline const char* name(Material m)
{
    static const char* names[] = {"none", "scarp", "fissure", "debris", "rockfall", "runout", "ash", "pumice",
                                  "clinker", "basalt", "lava dome", "crust", "geothermal", "sinter"};
    return names[size_t(m) < size_t(kMaterials) ? size_t(m) : 0];
}

// How bare a material is.
inline double exposureOf(Material m)
{
    static const double v[] = {0, 1, 1, 0.6, 0.9, 0.1, 0.2, 0.4, 0.8, 0.95, 1, 1, 0.5, 0.8};
    return v[size_t(m) < size_t(kMaterials) ? size_t(m) : 0];
}

struct Point
{
    Material material = Material::None;
    Rock rock = Rock::Sandstone;
    double exposure = 0; // 0 meadow, 1 bare rock.
    int event = -1;      // The log index that made it.
};

// 1 when the land changes, falling to 0 over kCoolSteps.
inline double cooling(const Event& e, int step)
{
    if (e.kind != Kind::LavaFlow && e.kind != Kind::Uplift)
        return 0;
    return detail::clamp01(1 - double(step - e.step) / kCoolSteps);
}

// A landslide across a channel.
struct Dam
{
    bool found = false;
    bool redirected = false;
    int reach = -1;
    size_t dry0 = 0, dry1 = 0; // Nodes of the reach left dry, inclusive.
    double crest = 0;          // Lowest top of the dam across the channel.
    double bankfull = 0;       // The reach's design level at the dam.
    double pond = 0;           // Water level behind it.
    P2 upstream, downstream;   // Channel centre where the pond starts and where the spill rejoins.
    Line spill;                // The redirected water's new channel (redirected only).
    double spillTop = 0, spillBottom = 0; // Its bed at each end.
};

struct Prop
{
    enum Shape : uint8_t
    {
        Column,   // A hexagonal basalt column.
        Block,    // A lava block or a rockfall boulder.
        Pebble,   // Clinker, pumice or gravel.
        Trunk,    // A buried tree's broken trunk.
        Slab,     // A snow slab.
        Vent,     // A fumarole's chimney.
    } shape = Block;
    Material material = Material::Rockfall;
    uint64_t id = 0;
    int event = -1;
    double x = 0, y = 0, z = 0;           // Base on the built surface.
    double yaw = 0, tilt = 0;             // Degrees.
    double width = 30, depth = 30, height = 30;
    bool solid = false;                   // Taller than a step: it has collision.
};

// A temporary effect: an event's active burst, an approach cue or an ongoing plume. Never terrain.
struct Burst
{
    enum Kind : uint8_t
    {
        AshColumn,
        Glow,      // A glowing vent or lava front.
        Steam,
        SnowCloud,
        Dust,
    } kind = Dust;
    double x = 0, y = 0, z = 0;
    double radius = 100, height = 300;
    double seconds = 4; // Burst lifetime; ongoing plumes loop.
    int event = -1;
};

inline const char* name(Burst::Kind k)
{
    static const char* names[] = {"ash column", "glow", "steam", "snow cloud", "dust"};
    return names[size_t(k) < 5 ? size_t(k) : 0];
}

struct Imprint
{
    Event e;
    int index = 0;
    double cx = 0, cy = 0;   // Centre.
    double dx = 1, dy = 0;   // Fall, flow or strike direction (unit).
    double base = 0;         // Ground at the centre before.
    double minX = 0, minY = 0, maxX = 0, maxY = 0;
    // Uplift.
    double radius = 0, height = 0, crater = 0, craterDepth = 0, dome = 0, domeHeight = 0;
    bool caldera = false, island = false;
    double water = -1e300; // The level it rose through, when it rose in water.
    // Subsidence: (dx, dy) is the strike, (nx, ny) points into the dropped block.
    double nx = 0, ny = 1, halfLength = 0, throwDepth = 0, blockWidth = 0, fissureDepth = 0;
    // Slides: the bare scar and the deposit lobe, an ellipse whose long axis follows (ax, ay).
    double sx = 0, sy = 0, scarLong = 0, scarWide = 0, scarDepth = 0;
    double lx = 0, ly = 0, ax = 1, ay = 0, lobeLong = 0, lobeWide = 0, lobeHeight = 0;
    // Lava: the flow's centre line from the vent, its half width and thickness, and the basin.
    Line path;
    double halfWidth = 0, thickness = 0, basin = 0, basinDepth = 0;
    Dam dam;
};

// ------------------------------------------------------------------------------------------------
// Travel: which lattice corners a horse can reach from the field's rim, and through what.

struct Travel
{
    genfield::Layout l;
    int64_t nx = 0, ny = 0; // Corners per row and column.
    std::vector<double> z;
    std::vector<uint8_t> walk;  // Dry or wadeable.
    std::vector<uint8_t> reach; // Reached from the rim.
    size_t at(int64_t i, int64_t j) const { return size_t(j * nx + i); }
    bool inside(double x, double y) const
    {
        const double u = x - l.originX, v = y - l.originY;
        return u >= 0 && v >= 0 && u <= l.patchesX * l.patchSize && v <= l.patchesY * l.patchSize;
    }
    // Reachable at the nearest corner.
    bool reachable(double x, double y) const
    {
        if (!inside(x, y))
            return true; // The arena floor round the field.
        const auto i = std::clamp<int64_t>(std::llround((x - l.originX) / l.cell), 0, nx - 1);
        const auto j = std::clamp<int64_t>(std::llround((y - l.originY) / l.cell), 0, ny - 1);
        return reach[at(i, j)] != 0;
    }
    size_t count() const { return size_t(std::count(reach.begin(), reach.end(), uint8_t(1))); }
};

// ------------------------------------------------------------------------------------------------
// The terrain: the ground underneath with every applied event.

class Terrain final : public genfield::Ground
{
public:
    // `base` is the field's ground (null: the layout's preset); `network` is the Watercourse ground
    // when `base` is one, so landslides can find its channels. Events are the applied log prefix.
    Terrain(std::shared_ptr<const genfield::Ground> base, const genfield::Field& field, const course::Ground* network, Site site,
            std::vector<Event> events)
        : Base(std::move(base)), F(field), Network(network), S(std::move(site))
    {
        if (!Base)
            Base = std::make_shared<stream::detail::PresetGround>(field);
        F.ground.reset();
        if (Network)
        {
            // The network's design water: every reach bankfull, every pool full.
            for (const course::Reach& r : Network->reaches())
                Design.level.push_back(r.perennial ? r.design : r.bed), Design.fill.push_back(r.perennial ? 1.0 : 0.0);
            for (const course::Pool& p : Network->pools())
                Design.pool.push_back(p.full);
        }
        for (size_t i = 0; i < events.size(); ++i)
        {
            Imprint m = derive(events[i], int(i));
            Imprints.push_back(std::move(m));
            pondFor(Imprints.back());
        }
        props();
    }

    // ------------------------------------------------------------------------------ genfield::Ground
    double height(double x, double y) const override { return heightUpTo(x, y, Imprints.size()); }

    void weights(double x, double y, genfield::Sample& out) const override
    {
        Base->weights(x, y, out);
        const Point p = at(x, y);
        switch (p.material)
        {
        case Material::None: break;
        case Material::Runout: out.wetness = std::max(out.wetness, 0.9); out.soil *= 0.4; break;
        case Material::Ash:
        case Material::Pumice: out.soil *= 0.3; out.wetness *= 0.5; break;
        default: out.soil *= 0.1; out.wetness *= 0.3; break;
        }
        // Nothing grows on fresh rock or lava. Kept at 0.3: higher would paint the field's keep-out tint.
        if (p.material != Material::None)
            out.exclusion = std::max(out.exclusion, 0.3 * p.exposure);
    }

    // ------------------------------------------------------------------------------ Queries
    const std::vector<Imprint>& imprints() const { return Imprints; }
    const std::vector<Prop>& solidsAndProps() const { return Props; }
    const Site& site() const { return S; }
    const course::Ground* network() const { return Network; }
    const std::shared_ptr<const genfield::Ground>& base() const { return Base; }
    const genfield::Layout& layout() const { return F.layout; }

    // Height with only the first `count` events applied.
    // Every change fades out over the last 3 m inside the field's rim, so the field still meets the
    // arena floor wherever an event reaches its edge.
    double heightUpTo(double x, double y, size_t count) const
    {
        const double b = Base->height(x, y);
        double h = b;
        for (size_t i = 0; i < count && i < Imprints.size(); ++i)
        {
            const Imprint& m = Imprints[i];
            if (x < m.minX || x > m.maxX || y < m.minY || y > m.maxY)
                continue;
            h = apply(m, x, y, h);
        }
        return h == b ? b : b + rimFade(x, y) * (h - b);
    }

    double rimFade(double x, double y) const
    {
        const genfield::Layout& l = F.layout;
        const double u = x - l.originX, v = y - l.originY;
        return detail::smoothstep(0, 300, std::min({u, l.patchesX * l.patchSize - u, v, l.patchesY * l.patchSize - v}));
    }

    // Field.h's triangle height under a point: where a hoof stands.
    double surface(double x, double y) const
    {
        genfield::Field f = F;
        f.ground = std::shared_ptr<const genfield::Ground>(std::shared_ptr<const genfield::Ground>(), this);
        return genfield::surfaceHeight(f, x, y);
    }

    // What the ground is made of here: the latest event that reached it.
    Point at(double x, double y) const
    {
        Point p;
        p.rock = S.rock.rock;
        for (size_t i = 0; i < Imprints.size(); ++i)
        {
            const Imprint& m = Imprints[i];
            if (x < m.minX || x > m.maxX || y < m.minY || y > m.maxY)
                continue;
            const Material k = materialOf(m, x, y);
            if (k == Material::None)
                continue;
            p.material = k;
            p.event = int(i);
            const bool volcanic = m.e.kind == Kind::Uplift || m.e.kind == Kind::LavaFlow;
            p.rock = volcanic ? Rock::Basalt : S.rock.rock;
            p.exposure = std::max(exposureOf(k), k == Material::Scarp ? S.rock.exposure : 0.0);
        }
        return p;
    }

    // Whether a horse standing here when event `i` lands is in its way: buried, burnt or on the scarp.
    bool hazard(size_t i, double x, double y) const
    {
        const Imprint& m = Imprints[i];
        if (x < m.minX - 100 || x > m.maxX + 100 || y < m.minY - 100 || y > m.maxY + 100)
            return false;
        switch (m.e.kind)
        {
        case Kind::Uplift: return detail::dist(x, y, m.cx, m.cy) < m.radius * 0.65;
        case Kind::Subsidence:
        {
            const double a = (x - m.cx) * m.dx + (y - m.cy) * m.dy, q = (x - m.cx) * m.nx + (y - m.cy) * m.ny;
            return std::abs(a) < m.halfLength && q > -120 && q < m.blockWidth;
        }
        case Kind::Avalanche:
        case Kind::Landslide: return ellipse(m, x, y) < 1.15 || scar(m, x, y) < 1;
        case Kind::LavaFlow:
            return m.path.p.size() > 1 && lavaDistance(m, x, y) < m.halfWidth * 1.3 + 60;
        }
        return false;
    }

    // Water level at a point at design flow (Watercourse's lakes and channels, this layer's ponds), or
    // -inf where there is none. Ground below it is under water: that is the coastline.
    double waterAt(double x, double y) const
    {
        double level = -1e300;
        if (Network)
        {
            for (size_t i = 0; i < Network->pools().size(); ++i)
            {
                const course::Pool& p = Network->pools()[i];
                if (p.kind == course::PoolKind::Marsh || p.spine.outside(x, y, p.radius * 1.1))
                    continue;
                if (course::detail::nearest(p.spine, x, y).distance < p.radius * 1.05)
                    level = std::max(level, p.full);
            }
            const course::Ground::Channel c = Network->channelAt(x, y, Design, 0);
            if (c.found && c.distance < c.halfWidth && Network->reaches()[size_t(c.reach)].perennial && !dryNode(c.reach, x, y))
                level = std::max(level, c.level);
        }
        for (const Imprint& m : Imprints)
            if (m.dam.found && pondCell(m, x, y))
                level = std::max(level, m.dam.pond);
        return level;
    }

    bool wetAt(double x, double y) const { return height(x, y) < waterAt(x, y); }

    // This layer's own water for a sheet (stream::waterSheetOf): ponds behind dams and redirected
    // spills. A dry corner beside that water takes its level, so sheet edges stay level.
    stream::Water ownWater(double x, double y) const
    {
        stream::Water w;
        w.wadeLimit = kWadeLimit;
        const genfield::Layout& l = F.layout;
        double level = -1e300;
        for (const Imprint& m : Imprints)
        {
            if (!m.dam.found)
                continue;
            for (double ox : {0.0, -l.cell, l.cell})
                for (double oy : {0.0, -l.cell, l.cell})
                    if (pondCell(m, x + ox, y + oy))
                        level = std::max(level, m.dam.pond);
            if (m.dam.redirected && !m.dam.spill.outside(x, y, 160))
            {
                const course::detail::Near n = course::detail::nearest(m.dam.spill, x, y);
                if (n.distance < 140)
                    level = std::max(level, detail::lerp(m.dam.spillTop, m.dam.spillBottom, n.s / m.dam.spill.s.back()) + 12);
            }
        }
        if (level < -1e299)
            return w;
        const double ground = height(x, y);
        w.level = level;
        w.depth = level - ground;
        w.wet = w.depth > 0;
        w.foam = 1 - detail::smoothstep(0, 10, w.depth);
        return w;
    }

    // Dries every dammed stretch in Watercourse's flow: the level drops to the bed there.
    void filter(course::Flow& f) const
    {
        if (!Network)
            return;
        for (const Imprint& m : Imprints)
        {
            const Dam& d = m.dam;
            if (!d.found || size_t(d.reach) >= f.level.size())
                continue;
            const course::Reach& r = Network->reaches()[size_t(d.reach)];
            for (size_t k = d.dry0; k <= d.dry1 && k < r.bed.size(); ++k)
                f.level[size_t(d.reach)][k] = r.bed[k];
        }
    }

    // Is a reach closed or redirected by a dam? 0 open, 1 closed, 2 redirected.
    int reachState(int reach) const
    {
        int state = 0;
        for (const Imprint& m : Imprints)
            if (m.dam.found && m.dam.reach == reach)
                state = m.dam.redirected ? std::max(state, 2) : std::max(state, 1);
        return state;
    }

    // Lattice corners a horse reaches from the rim: dry or wadeable, never a rise steeper than kClimb
    // over one 50 cm lattice step.
    Travel travel() const
    {
        Travel t;
        t.l = F.layout;
        t.nx = int64_t(std::llround(F.layout.patchesX * F.layout.patchSize / F.layout.cell)) + 1;
        t.ny = int64_t(std::llround(F.layout.patchesY * F.layout.patchSize / F.layout.cell)) + 1;
        const size_t n = size_t(t.nx * t.ny);
        t.z.resize(n), t.walk.assign(n, 0), t.reach.assign(n, 0);
        for (int64_t j = 0; j < t.ny; ++j)
            for (int64_t i = 0; i < t.nx; ++i)
            {
                const double x = genfield::latticeX(F.layout, i), y = genfield::latticeY(F.layout, j);
                const double z = height(x, y);
                t.z[t.at(i, j)] = z;
                t.walk[t.at(i, j)] = waterAt(x, y) - z <= kWadeLimit;
            }
        std::deque<std::pair<int64_t, int64_t>> open;
        for (int64_t j = 0; j < t.ny; ++j)
            for (int64_t i = 0; i < t.nx; ++i)
                if ((i == 0 || j == 0 || i == t.nx - 1 || j == t.ny - 1) && t.walk[t.at(i, j)])
                    t.reach[t.at(i, j)] = 1, open.push_back({i, j});
        while (!open.empty())
        {
            const auto [i, j] = open.front();
            open.pop_front();
            const std::pair<int64_t, int64_t> next[4] = {{i + 1, j}, {i - 1, j}, {i, j + 1}, {i, j - 1}};
            for (const auto& [a, b] : next)
            {
                if (a < 0 || b < 0 || a >= t.nx || b >= t.ny || t.reach[t.at(a, b)] || !t.walk[t.at(a, b)])
                    continue;
                if (t.z[t.at(a, b)] - t.z[t.at(i, j)] > kClimb || t.z[t.at(i, j)] - t.z[t.at(a, b)] > kClimb * 3)
                    continue; // Too steep to climb; a drop of more than a metre is not a way out either.
                t.reach[t.at(a, b)] = 1;
                open.push_back({a, b});
            }
        }
        return t;
    }

    // Where a horse in event `i`'s way is taken: the nearest reachable, dry, gentle corner clear of
    // every applied event's hazard, searched outward from the event in rings. Found false only when
    // the whole field is cut off.
    P2 refuge(size_t i, const Travel& t, bool* found = nullptr) const
    {
        const Imprint& m = Imprints[i];
        const double reach = std::max(m.maxX - m.minX, m.maxY - m.minY) / 2;
        const genfield::Layout& l = F.layout;
        for (double r = 150; r < reach + 4000; r += 100)
            for (int k = 0; k < 24; ++k)
            {
                const double a = (k * 15 + (m.e.heading + 180)) * detail::kDegrees;
                const double x = m.cx + r * detail::dm::cos(a), y = m.cy + r * detail::dm::sin(a);
                const double u = x - l.originX, v = y - l.originY;
                if (u < 150 || v < 150 || u > l.patchesX * l.patchSize - 150 || v > l.patchesY * l.patchSize - 150)
                    continue;
                if (!t.reachable(x, y) || wetAt(x, y) || slope(x, y) > 0.45)
                    continue;
                bool clear = true;
                for (size_t k2 = 0; k2 < Imprints.size() && clear; ++k2)
                    clear = !hazard(k2, x, y) && !hazard(k2, x + 120, y) && !hazard(k2, x - 120, y) && !hazard(k2, x, y + 120) && !hazard(k2, x, y - 120);
                if (!clear)
                    continue;
                if (found)
                    *found = true;
                return {x, y};
            }
        if (found)
            *found = false;
        return {l.originX - 300, l.originY + l.patchesY * l.patchSize / 2}; // The arena floor beside the field.
    }

    // Whether the server takes a horse at (x, y) to a refuge when event `i` lands: it is in the
    // event's way, or the event left it somewhere it cannot ride out of.
    bool rescues(size_t i, double x, double y, const Travel& after) const
    {
        if (hazard(i, x, y))
            return true;
        return closeTo(i, x, y) && !after.reachable(x, y);
    }

    // Within event `i`'s bounds grown by a quarter: where it can strand a horse.
    bool closeTo(size_t i, double x, double y) const
    {
        const Imprint& m = Imprints[i];
        const double grow = std::max(m.maxX - m.minX, m.maxY - m.minY) * 0.25;
        return x > m.minX - grow && x < m.maxX + grow && y > m.minY - grow && y < m.maxY + grow;
    }

    double slope(double x, double y) const
    {
        const double gx = (height(x + 50, y) - height(x - 50, y)) / 100, gy = (height(x, y + 50) - height(x, y - 50)) / 100;
        return detail::dm::hypot(gx, gy);
    }

    // The active effect when event `i` lands: seen only by peers that were there.
    std::vector<Burst> bursts(size_t i) const
    {
        const Imprint& m = Imprints[i];
        std::vector<Burst> out;
        auto z = [&](double x, double y) { return height(x, y); };
        switch (m.e.kind)
        {
        case Kind::Uplift:
            out.push_back({Burst::AshColumn, m.cx, m.cy, z(m.cx, m.cy), m.crater * 0.9, 900 + m.height, 8, int(i)});
            out.push_back({Burst::Glow, m.cx, m.cy, z(m.cx, m.cy), m.dome + 40, 120, 6, int(i)});
            if (m.island)
                out.push_back({Burst::Steam, m.cx, m.cy, m.water, m.radius, 400, 8, int(i)});
            break;
        case Kind::Subsidence:
            for (int k = -2; k <= 2; ++k)
            {
                const double x = m.cx + m.dx * m.halfLength * 0.35 * k, y = m.cy + m.dy * m.halfLength * 0.35 * k;
                out.push_back({Burst::Dust, x, y, z(x, y), 120, 180, 4, int(i)});
            }
            break;
        case Kind::Avalanche:
            out.push_back({Burst::SnowCloud, m.lx, m.ly, z(m.lx, m.ly), m.lobeWide * 1.3, 350, 6, int(i)});
            out.push_back({Burst::SnowCloud, (m.sx + m.lx) / 2, (m.sy + m.ly) / 2, z((m.sx + m.lx) / 2, (m.sy + m.ly) / 2), m.lobeWide, 260, 5, int(i)});
            break;
        case Kind::Landslide:
            out.push_back({Burst::Dust, m.lx, m.ly, z(m.lx, m.ly), m.lobeWide * 1.2, 300, 5, int(i)});
            out.push_back({Burst::Dust, m.sx, m.sy, z(m.sx, m.sy), m.scarWide, 200, 4, int(i)});
            break;
        case Kind::LavaFlow:
        {
            const P2 front = m.path.p.back();
            out.push_back({Burst::Glow, front.x, front.y, z(front.x, front.y), m.halfWidth * 1.4, 140, 8, int(i)});
            out.push_back({Burst::AshColumn, m.cx, m.cy, z(m.cx, m.cy), m.basin * 0.6, 500, 6, int(i)});
            break;
        }
        }
        return out;
    }

    // The approach cue while an event is announced but has not landed, from the ground before it.
    static std::vector<Burst> cueOf(const Event& e, double groundZ)
    {
        std::vector<Burst> out;
        if (!cueSupported(e.kind) || e.cue <= 0)
            return out;
        const double x = e.x, y = e.y;
        switch (e.kind)
        {
        case Kind::Uplift: out.push_back({Burst::Steam, x, y, groundZ, e.size * 0.25, 260, 3, -1}); break;
        case Kind::Avalanche: out.push_back({Burst::SnowCloud, x, y, groundZ, e.size * 0.3, 80, 3, -1}); break;
        case Kind::Landslide: out.push_back({Burst::Dust, x, y, groundZ, e.size * 0.3, 70, 3, -1}); break;
        case Kind::LavaFlow: out.push_back({Burst::Glow, x, y, groundZ, 60, 60, 3, -1}); break;
        case Kind::Subsidence: break;
        }
        return out;
    }

    // Ongoing plumes at `step`: steam from geothermal basins and a new island's crater, a glow over
    // lava still cooling. Temporary particles over persistent landforms; derived from the clock alone.
    std::vector<Burst> ambient(int step) const
    {
        std::vector<Burst> out;
        for (size_t i = 0; i < Imprints.size(); ++i)
        {
            const Imprint& m = Imprints[i];
            if (m.e.kind == Kind::LavaFlow)
            {
                out.push_back({Burst::Steam, m.cx, m.cy, height(m.cx, m.cy), m.basin * 0.5, 320, 4, int(i)});
                if (cooling(m.e, step) > 0.4)
                {
                    const P2 front = m.path.p.back();
                    out.push_back({Burst::Glow, front.x, front.y, height(front.x, front.y), m.halfWidth, 80, 3, int(i)});
                }
            }
            else if (m.e.kind == Kind::Uplift && (m.island || cooling(m.e, step) > 0))
                out.push_back({Burst::Steam, m.cx, m.cy, height(m.cx, m.cy), m.crater * 0.5, 260, 4, int(i)});
        }
        return out;
    }

private:
    // -------------------------------------------------------------------------- Shapes
    static double ellipse(const Imprint& m, double x, double y)
    {
        const double a = (x - m.lx) * m.ax + (y - m.ly) * m.ay, q = -(x - m.lx) * m.ay + (y - m.ly) * m.ax;
        return detail::dm::hypot(a / m.lobeLong, q / m.lobeWide);
    }

    static double scar(const Imprint& m, double x, double y)
    {
        const double a = (x - m.sx) * m.dx + (y - m.sy) * m.dy, q = -(x - m.sx) * m.dy + (y - m.sy) * m.dx;
        return detail::dm::hypot(a / m.scarLong, q / m.scarWide);
    }

    // Distance to the lava's centre line, measured to the front as a round cap.
    static double lavaDistance(const Imprint& m, double x, double y) { return course::detail::nearest(m.path, x, y).distance; }

    static double lavaWidth(const Imprint& m, double x, double y)
    {
        const course::detail::Near n = course::detail::nearest(m.path, x, y);
        const double total = m.path.s.back(), s = m.path.s[n.segment] + (m.path.s[n.segment + 1] - m.path.s[n.segment]) * n.along;
        // Narrow at the vent, widening into the lobed front.
        return m.halfWidth * (0.6 + 0.6 * detail::smoothstep(0, total, s));
    }

    double apply(const Imprint& m, double x, double y, double h) const
    {
        using namespace detail;
        switch (m.e.kind)
        {
        case Kind::Uplift:
        {
            const double r = dist(x, y, m.cx, m.cy) / m.radius;
            if (r >= 1)
                return h;
            const double rc = m.crater / m.radius;
            const double rim = m.height * dm::pow(1 - rc, 1.6);
            double lift = r >= rc ? m.height * dm::pow(1 - r, 1.6) : rim - m.craterDepth * smooth(1 - r / rc);
            lift += m.domeHeight * smooth(1 - dist(x, y, m.cx, m.cy) / m.dome);
            return h + lift;
        }
        case Kind::Subsidence:
        {
            const double a = (x - m.cx) * m.dx + (y - m.cy) * m.dy, q = (x - m.cx) * m.nx + (y - m.cy) * m.ny;
            const double along = smoothstep(m.halfLength, m.halfLength * 0.7, std::abs(a));
            const double across = smoothstep(-22, 22, q) * smoothstep(m.blockWidth, m.blockWidth * 0.55, q);
            const double fissure = bump(q + 45, 30) * smoothstep(m.halfLength * 0.9, m.halfLength * 0.5, std::abs(a));
            return h - m.throwDepth * along * across - m.fissureDepth * fissure;
        }
        case Kind::Avalanche:
        case Kind::Landslide:
        {
            const double s = scar(m, x, y);
            if (s < 1)
                h -= m.scarDepth * smooth(1 - s);
            const double e = ellipse(m, x, y);
            if (e < 1)
                h += m.lobeHeight * dm::pow(smooth(1 - e), 0.7);
            if (m.dam.found && m.dam.redirected && !m.dam.spill.outside(x, y, 120))
            {
                const course::detail::Near n = course::detail::nearest(m.dam.spill, x, y);
                const double t = (m.dam.spill.s[n.segment] + (m.dam.spill.s[n.segment + 1] - m.dam.spill.s[n.segment]) * n.along) / m.dam.spill.s.back();
                const double bed = lerp(m.dam.spillTop, m.dam.spillBottom, t);
                const double w = 40;
                if (n.distance < w + 80)
                    h = std::min(h, bed + (n.distance < w ? 25 * (n.distance / w) * (n.distance / w) : 25 + (n.distance - w) * 1.1));
            }
            return h;
        }
        case Kind::LavaFlow:
        {
            const double r = dist(x, y, m.cx, m.cy);
            if (r < m.basin * 1.25)
                h += 18 * bump(r - m.basin, m.basin * 0.25) - m.basinDepth * smooth(1 - r / m.basin);
            if (m.path.p.size() > 1 && !m.path.outside(x, y, m.halfWidth * 1.3))
            {
                const double d = lavaDistance(m, x, y), w = lavaWidth(m, x, y);
                if (d < w)
                    h += m.thickness * smoothstep(w, w * 0.55, d) * smoothstep(m.basin * 0.6, m.basin * 1.1, r);
            }
            return h;
        }
        }
        return h;
    }

    Material materialOf(const Imprint& m, double x, double y) const
    {
        using namespace detail;
        const double n = unitOf(m.e.salt, uint64_t(std::llround(x / 70)) * 7919u + uint64_t(std::llround(y / 70)));
        switch (m.e.kind)
        {
        case Kind::Uplift:
        {
            const double d = dist(x, y, m.cx, m.cy), r = d / m.radius;
            if (r >= 0.92)
                return Material::None;
            if (d < m.dome)
                return Material::LavaDome;
            if (d < m.crater * 0.85)
                return Material::Ash;
            if (d < m.crater * 1.25)
                return Material::Basalt;
            return r < 0.6 ? (n < 0.55 ? Material::Pumice : Material::Ash) : (n < 0.3 ? Material::Pumice : Material::Ash);
        }
        case Kind::Subsidence:
        {
            const double a = (x - m.cx) * m.dx + (y - m.cy) * m.dy, q = (x - m.cx) * m.nx + (y - m.cy) * m.ny;
            if (std::abs(a) > m.halfLength * 0.85)
                return Material::None;
            if (std::abs(q + 45) < 26 && std::abs(a) < m.halfLength * 0.7)
                return Material::Fissure;
            if (q > -22 && q < 40)
                return Material::Scarp;
            if (q >= 40 && q < 110 && n < 0.5)
                return Material::Debris;
            return Material::None;
        }
        case Kind::Avalanche:
        case Kind::Landslide:
        {
            if (m.dam.found && m.dam.redirected && !m.dam.spill.outside(x, y, 80) && course::detail::nearest(m.dam.spill, x, y).distance < 70)
                return Material::Scarp;
            const double e = ellipse(m, x, y);
            if (e < 0.95)
                return m.e.kind == Kind::Avalanche ? Material::Runout : (e < 0.45 && n < 0.35 ? Material::Rockfall : Material::Debris);
            if (scar(m, x, y) < 0.95)
                return Material::Scarp;
            return Material::None;
        }
        case Kind::LavaFlow:
        {
            const double r = dist(x, y, m.cx, m.cy);
            if (r < m.basin * 0.8)
                return Material::Geothermal;
            if (r < m.basin * 1.2)
                return Material::Sinter;
            if (m.path.p.size() < 2 || m.path.outside(x, y, m.halfWidth * 1.3))
                return Material::None;
            const double d = lavaDistance(m, x, y), w = lavaWidth(m, x, y);
            if (d < w * 0.7)
                return Material::Crust;
            if (d < w * 1.05)
                return Material::Clinker;
            return d < w * 1.25 && n < 0.4 ? Material::Ash : Material::None;
        }
        }
        return Material::None;
    }

    // -------------------------------------------------------------------------- Deriving an imprint
    // Downhill at a point on the ground as the earlier events left it; (0, 0) on flat ground.
    P2 downhill(double x, double y, size_t count, double run = 100) const
    {
        const double gx = (heightUpTo(x + run, y, count) - heightUpTo(x - run, y, count)) / (2 * run);
        const double gy = (heightUpTo(x, y + run, count) - heightUpTo(x, y - run, count)) / (2 * run);
        const double n = detail::dm::hypot(gx, gy);
        return n > 0.08 ? P2{-gx / n, -gy / n} : P2{0, 0};
    }

    Imprint derive(const Event& e, int index) const
    {
        using namespace detail;
        Imprint m;
        m.e = e;
        m.index = index;
        m.cx = e.x, m.cy = e.y;
        const size_t before = size_t(index);
        m.base = heightUpTo(m.cx, m.cy, before);
        const double heading = e.heading * kDegrees;
        m.dx = dm::cos(heading), m.dy = dm::sin(heading);
        const double size = e.size, mag = e.magnitude;
        double reach = size;
        switch (e.kind)
        {
        case Kind::Uplift:
        {
            m.radius = size;
            m.height = mag;
            m.caldera = size >= 700;
            m.crater = size * (m.caldera ? 0.36 : 0.22);
            // Rising through water, the cone clears it by at least 60 cm: a new island.
            const double water = waterAt(m.cx, m.cy);
            if (water > m.base)
            {
                m.water = water;
                m.island = true;
                const double rim = water + 60 - m.base;
                m.height = std::max(mag, rim / dm::pow(1 - m.crater / size, 1.6) + 10);
            }
            m.craterDepth = std::min(m.height * 0.45, 140.0);
            m.dome = m.crater * 0.45;
            m.domeHeight = m.craterDepth * (m.caldera ? 0.5 : 0.35);
            break;
        }
        case Kind::Subsidence:
        {
            if (S.fault.found && !(e.flags & kUseHeading))
                m.dx = S.fault.strikeX, m.dy = S.fault.strikeY;
            m.nx = -m.dy, m.ny = m.dx;
            m.halfLength = size;
            m.throwDepth = mag;
            m.blockWidth = size * 0.8;
            m.fissureDepth = std::min(70.0, mag * 0.6);
            reach = size + 60;
            break;
        }
        case Kind::Avalanche:
        case Kind::Landslide:
        {
            const P2 down = e.flags & kUseHeading ? P2{0, 0} : downhill(m.cx, m.cy, before, 150);
            if (down.x != 0 || down.y != 0)
                m.dx = down.x, m.dy = down.y;
            const bool snow = e.kind == Kind::Avalanche;
            m.sx = m.cx, m.sy = m.cy;
            m.scarLong = size * 0.5, m.scarWide = size * 0.45;
            m.scarDepth = snow ? std::min(30.0, mag * 0.3) : std::min(60.0, mag * 0.5);
            const double runout = size * (snow ? 1.5 : 1.3);
            m.lx = m.cx + m.dx * runout, m.ly = m.cy + m.dy * runout;
            m.ax = m.dx, m.ay = m.dy;
            m.lobeLong = size * 0.6, m.lobeWide = size * 0.55;
            m.lobeHeight = mag;
            if (!snow && Network)
                damFor(m, before);
            reach = runout + std::max(m.lobeLong, m.lobeWide) + 60;
            break;
        }
        case Kind::LavaFlow:
        {
            m.basin = std::min(size * 0.3, 220.0);
            m.basinDepth = 35;
            m.halfWidth = size * 0.35;
            m.thickness = mag;
            // The front follows the ground downhill from the vent, turning gradually.
            const genfield::Layout& l = F.layout;
            double x = m.cx, y = m.cy, ux = m.dx, uy = m.dy;
            const double length = size * 2.6;
            m.path.p.push_back({x, y});
            for (double s = 0; s < length; s += 60)
            {
                const P2 down = downhill(x, y, before, 120);
                if (down.x != 0 || down.y != 0)
                {
                    ux = 0.55 * ux + 0.45 * down.x, uy = 0.55 * uy + 0.45 * down.y;
                    const double n = dm::hypot(ux, uy);
                    ux /= n, uy /= n;
                }
                const double nxp = x + ux * 60, nyp = y + uy * 60;
                const double u = nxp - l.originX, v = nyp - l.originY;
                if (u < 250 || v < 250 || u > l.patchesX * l.patchSize - 250 || v > l.patchesY * l.patchSize - 250)
                    break; // Stops short of the field's rim.
                x = nxp, y = nyp;
                m.path.p.push_back({x, y});
                if (heightUpTo(x, y, before) < waterAt(x, y))
                    break; // Into water: the front stops and steams.
            }
            if (m.path.p.size() < 2)
                m.path.p.push_back({x + ux * 60, y + uy * 60});
            m.path.finish();
            reach = std::max(m.path.s.back() + m.halfWidth * 1.3, m.basin * 1.3) + 60;
            break;
        }
        }
        m.minX = m.cx - reach, m.maxX = m.cx + reach, m.minY = m.cy - reach, m.maxY = m.cy + reach;
        if (e.kind == Kind::LavaFlow)
            for (const P2& p : m.path.p)
            {
                const double w = m.halfWidth * 1.3 + 60;
                m.minX = std::min(m.minX, p.x - w), m.maxX = std::max(m.maxX, p.x + w);
                m.minY = std::min(m.minY, p.y - w), m.maxY = std::max(m.maxY, p.y + w);
            }
        return m;
    }

    // A landslide's lobe reaching a channel settles across it as a dam.
    void damFor(Imprint& m, size_t before) const
    {
        using namespace detail;
        // Walk from the scar along the fall line to the first channel.
        course::Ground::Channel c;
        for (double s = 0; s <= m.lobeLong + (m.lx - m.cx) * m.dx + (m.ly - m.cy) * m.dy + 200 && !c.found; s += 25)
        {
            c = Network->channelAt(m.cx + m.dx * s, m.cy + m.dy * s, Design, 0);
            if (c.found && !Network->reaches()[size_t(c.reach)].perennial)
                c = {};
        }
        if (!c.found)
            return;
        const course::Reach& r = Network->reaches()[size_t(c.reach)];
        // The lobe centres on the channel, its long axis across it.
        double ax = -c.tangentY, ay = c.tangentX;
        if (ax * m.dx + ay * m.dy < 0)
            ax = -ax, ay = -ay;
        m.ax = ax, m.ay = ay;
        m.lx = c.centreX, m.ly = c.centreY;
        m.lobeLong = std::max(m.lobeLong, c.halfWidth + 160);
        m.lobeWide = std::max(m.lobeWide, 150.0);
        // High enough to stand 40 cm over bankfull at the channel's centre.
        const double ground = heightUpTo(c.centreX, c.centreY, before);
        m.lobeHeight = std::max(m.lobeHeight, c.level - ground + 40);
        Dam& d = m.dam;
        d.found = true;
        d.reach = c.reach;
        d.redirected = (m.e.flags & kRedirect) != 0;
        d.bankfull = c.level;
        // Arc length of the dam on the reach.
        const course::detail::Near at = course::detail::nearest(r.line, c.centreX, c.centreY);
        const double sDam = r.line.s[at.segment] + (r.line.s[at.segment + 1] - r.line.s[at.segment]) * at.along;
        auto node = [&](double s) {
            size_t k = 0;
            while (k + 1 < r.line.s.size() && r.line.s[k + 1] <= s)
                ++k;
            return k;
        };
        auto pointAt = [&](double s) {
            s = std::clamp(s, 0.0, r.line.s.back());
            const size_t k = std::min(node(s), r.line.p.size() - 2);
            const double t = (s - r.line.s[k]) / std::max(1e-9, r.line.s[k + 1] - r.line.s[k]);
            return P2{lerp(r.line.p[k].x, r.line.p[k + 1].x, t), lerp(r.line.p[k].y, r.line.p[k + 1].y, t)};
        };
        const double sUp = std::max(0.0, sDam - m.lobeWide - 120), sDown = std::min(r.line.s.back(), sDam + m.lobeWide + 120);
        d.upstream = pointAt(sUp);
        d.downstream = pointAt(sDown);
        d.dry0 = node(sDam - m.lobeWide);
        d.dry1 = d.redirected ? std::min(node(sDown), r.bed.size() - 1) : r.bed.size() - 1;
        const auto levelAt = [&](double s) {
            const size_t k = std::min(node(s), r.design.size() - 2);
            const double t = std::clamp((s - r.line.s[k]) / std::max(1e-9, r.line.s[k + 1] - r.line.s[k]), 0.0, 1.0);
            return lerp(r.design[k], r.design[k + 1], t);
        };
        if (d.redirected)
        {
            // The spill leaves the channel above the dam, swings past the lobe's far toe and rejoins below it.
            const double off = m.lobeLong * 0.9 + 60;
            const P2 a = d.upstream, b = d.downstream;
            const P2 a2{a.x + ax * off * 0.5, a.y + ay * off * 0.5}, b2{b.x + ax * off * 0.5, b.y + ay * off * 0.5};
            const P2 mid{c.centreX + ax * off, c.centreY + ay * off};
            d.spill.p = {a, a2, mid, b2, b};
            d.spill.finish();
            d.spillTop = levelAt(sUp) - 12;
            d.spillBottom = levelAt(sDown) - 20;
            d.pond = d.spillTop + 12;
        }
        else
            d.pond = levelAt(sUp) + 35;
        m.lobeHeight = std::max(m.lobeHeight, d.pond - ground + 30);
    }

    // The pond behind a dam: lattice cells reached from above the dam with ground under the pond level,
    // after the dam is in place. The level drops in 5 cm steps until the pond is held: it may not reach
    // past the dam's crest line or the 9 m it is searched over. If nothing holds, it stays in the channel.
    void pondFor(Imprint& m)
    {
        Dam& d = m.dam;
        if (!d.found)
            return;
        const genfield::Layout& l = F.layout;
        const size_t count = size_t(m.index) + 1;
        auto key = [&](int64_t i, int64_t j) { return (uint64_t(uint32_t(i)) << 32) | uint32_t(j); };
        const auto i0 = int64_t(std::llround((d.upstream.x - l.originX) / l.cell)), j0 = int64_t(std::llround((d.upstream.y - l.originY) / l.cell));
        const double limit = 900;
        const double ux = d.downstream.x - d.upstream.x, uy = d.downstream.y - d.upstream.y;
        std::vector<uint64_t> cells;
        for (double level = d.pond; level > d.bankfull; level -= 5)
        {
            cells.clear();
            bool leaks = false;
            std::deque<std::pair<int64_t, int64_t>> open{{i0, j0}};
            std::set<uint64_t> seen{key(i0, j0)};
            while (!open.empty() && !leaks)
            {
                const auto [i, j] = open.front();
                open.pop_front();
                const double x = genfield::latticeX(l, i), y = genfield::latticeY(l, j);
                if (heightUpTo(x, y, count) >= level)
                    continue;
                // Water under this level past the crest line or the search radius runs away.
                if ((x - m.lx) * ux + (y - m.ly) * uy > 0 || detail::dist(x, y, d.upstream.x, d.upstream.y) > limit || !detail::insideBy(l, x, y, 100))
                {
                    leaks = true;
                    break;
                }
                cells.push_back(key(i, j));
                for (const auto& [a, b] : {std::pair{i + 1, j}, std::pair{i - 1, j}, std::pair{i, j + 1}, std::pair{i, j - 1}})
                    if (seen.insert(key(a, b)).second)
                        open.push_back({a, b});
            }
            if (!leaks)
            {
                d.pond = level;
                break;
            }
            cells.clear();
            d.pond = d.bankfull;
        }
        std::sort(cells.begin(), cells.end());
        Ponds[size_t(m.index)] = cells;
        // The lowest top of the dam across the channel's line, for the record.
        d.crest = 1e300;
        for (double q = -100; q <= 100; q += 25)
            d.crest = std::min(d.crest, heightUpTo(m.lx + m.ax * q, m.ly + m.ay * q, count));
    }

public:
    // Lattice corners under a dam's pond.
    const std::vector<uint64_t>& pondCells(size_t imprint) const
    {
        static const std::vector<uint64_t> none;
        const auto it = Ponds.find(imprint);
        return it == Ponds.end() ? none : it->second;
    }

private:
    bool pondCell(const Imprint& m, double x, double y) const
    {
        const genfield::Layout& l = F.layout;
        const auto i = int64_t(std::llround((x - l.originX) / l.cell)), j = int64_t(std::llround((y - l.originY) / l.cell));
        const std::vector<uint64_t>& cells = pondCells(size_t(m.index));
        return std::binary_search(cells.begin(), cells.end(), (uint64_t(uint32_t(i)) << 32) | uint32_t(j));
    }

    bool dryNode(int reach, double x, double y) const
    {
        for (const Imprint& m : Imprints)
            if (m.dam.found && m.dam.reach == reach)
            {
                const course::Reach& r = Network->reaches()[size_t(reach)];
                const course::detail::Near n = course::detail::nearest(r.line, x, y);
                const size_t k = n.along > 0.5 ? n.segment + 1 : n.segment;
                if (k >= m.dam.dry0 && k <= m.dam.dry1)
                    return true;
            }
        return false;
    }

    // -------------------------------------------------------------------------- Props
    void props()
    {
        using namespace detail;
        for (size_t i = 0; i < Imprints.size(); ++i)
        {
            const Imprint& m = Imprints[i];
            const uint64_t salt = genfield::mix(m.e.salt ^ genfield::mix(uint64_t(i) + 77));
            auto u = [&](uint64_t k) { return unitOf(salt, k); };
            auto add = [&](Prop p, uint64_t k) {
                p.id = genfield::mix(salt ^ genfield::mix(k + 1));
                p.event = int(i);
                p.solid = p.height > 35;
                Props.push_back(p);
            };
            switch (m.e.kind)
            {
            case Kind::Uplift:
            {
                // Basalt columns on the crater rim, pumice down the slopes.
                const int clusters = m.caldera ? 4 : 2;
                for (int c = 0; c < clusters; ++c)
                {
                    const double a = (u(uint64_t(c)) + c) * 2 * dm::kPi / clusters;
                    const double r0 = m.crater * 1.12;
                    for (int k = 0; k < 5; ++k)
                    {
                        const double a2 = a + (k - 2) * 0.09, rr = r0 + (u(uint64_t(c * 10 + k + 100)) - 0.5) * 40;
                        Prop p{Prop::Column, Material::Basalt};
                        p.x = m.cx + rr * dm::cos(a2), p.y = m.cy + rr * dm::sin(a2);
                        p.width = p.depth = 34;
                        p.height = 50 + 70 * u(uint64_t(c * 10 + k + 200)) * (k == 2 ? 1.3 : 1);
                        p.yaw = 30 * u(uint64_t(c * 10 + k + 300));
                        add(p, uint64_t(c * 10 + k));
                    }
                }
                for (int k = 0; k < 14; ++k)
                {
                    const double a = u(uint64_t(k + 500)) * 2 * dm::kPi, r = m.radius * (0.35 + 0.5 * u(uint64_t(k + 600)));
                    Prop p{Prop::Pebble, Material::Pumice};
                    p.x = m.cx + r * dm::cos(a), p.y = m.cy + r * dm::sin(a);
                    p.width = 14 + 12 * u(uint64_t(k + 700)), p.depth = p.width * 0.8, p.height = p.width * 0.6;
                    p.yaw = 360 * u(uint64_t(k + 800));
                    add(p, uint64_t(k + 1000));
                }
                break;
            }
            case Kind::Subsidence:
                for (int k = 0; k < 8; ++k)
                {
                    const double a = (u(uint64_t(k)) * 1.6 - 0.8) * m.halfLength, q = 50 + 50 * u(uint64_t(k + 50));
                    Prop p{Prop::Block, Material::Scarp};
                    p.x = m.cx + m.dx * a + m.nx * q, p.y = m.cy + m.dy * a + m.ny * q;
                    p.width = 18 + 14 * u(uint64_t(k + 100)), p.depth = p.width * 0.8, p.height = p.width * 0.7;
                    p.yaw = 360 * u(uint64_t(k + 150)), p.tilt = 20 * u(uint64_t(k + 200));
                    add(p, uint64_t(k));
                }
                break;
            case Kind::Avalanche:
                // Broken trunks standing out of the pile, and slabs.
                for (int k = 0; k < 6; ++k)
                {
                    const double a = (u(uint64_t(k)) - 0.5) * 1.4 * m.lobeLong, q = (u(uint64_t(k + 20)) - 0.5) * 1.4 * m.lobeWide;
                    Prop p{Prop::Trunk, Material::None};
                    p.x = m.lx + m.ax * a - m.ay * q, p.y = m.ly + m.ay * a + m.ax * q;
                    p.width = p.depth = 22, p.height = 60 + 60 * u(uint64_t(k + 40));
                    p.yaw = dm::atan2(m.ay, m.ax) / kDegrees, p.tilt = 25 + 30 * u(uint64_t(k + 60));
                    add(p, uint64_t(k));
                }
                for (int k = 0; k < 7; ++k)
                {
                    const double a = (u(uint64_t(k + 80)) - 0.5) * 1.5 * m.lobeLong, q = (u(uint64_t(k + 90)) - 0.5) * 1.5 * m.lobeWide;
                    Prop p{Prop::Slab, Material::Runout};
                    p.x = m.lx + m.ax * a - m.ay * q, p.y = m.ly + m.ay * a + m.ax * q;
                    p.width = 50 + 40 * u(uint64_t(k + 100)), p.depth = p.width * 0.7, p.height = 14;
                    p.yaw = 360 * u(uint64_t(k + 110)), p.tilt = 15 * u(uint64_t(k + 120));
                    add(p, uint64_t(k + 50));
                }
                break;
            case Kind::Landslide:
                for (int k = 0; k < 9; ++k)
                {
                    const double a = (u(uint64_t(k)) - 0.5) * 1.3 * m.lobeLong, q = (u(uint64_t(k + 20)) - 0.5) * 1.3 * m.lobeWide;
                    Prop p{Prop::Block, Material::Rockfall};
                    p.x = m.lx + m.ax * a - m.ay * q, p.y = m.ly + m.ay * a + m.ax * q;
                    p.width = 25 + (k < 3 ? 45 : 15) * u(uint64_t(k + 40)), p.depth = p.width * 0.8, p.height = p.width * 0.75;
                    p.yaw = 360 * u(uint64_t(k + 60)), p.tilt = 15 * u(uint64_t(k + 80));
                    add(p, uint64_t(k));
                }
                break;
            case Kind::LavaFlow:
            {
                // Dark blocks along the flow's margins, clinker on its surface, vents round the basin.
                const double total = m.path.s.back();
                for (int k = 0; k < 10; ++k)
                {
                    const double s = total * (0.15 + 0.8 * u(uint64_t(k)));
                    size_t seg = 0;
                    while (seg + 2 < m.path.s.size() && m.path.s[seg + 1] < s)
                        ++seg;
                    const P2 a = m.path.p[seg], b = m.path.p[seg + 1];
                    const double t = std::clamp((s - m.path.s[seg]) / std::max(1e-9, m.path.s[seg + 1] - m.path.s[seg]), 0.0, 1.0);
                    const double len = std::max(1e-9, dist(a.x, a.y, b.x, b.y));
                    const double side = (k % 2 ? 1 : -1) * m.halfWidth * (0.75 + 0.25 * u(uint64_t(k + 30)));
                    Prop p{Prop::Block, Material::Basalt};
                    p.x = lerp(a.x, b.x, t) - (b.y - a.y) / len * side, p.y = lerp(a.y, b.y, t) + (b.x - a.x) / len * side;
                    p.width = 30 + 30 * u(uint64_t(k + 40)), p.depth = p.width * 0.85, p.height = p.width * 0.7;
                    p.yaw = 360 * u(uint64_t(k + 50)), p.tilt = 12 * u(uint64_t(k + 60));
                    add(p, uint64_t(k));
                }
                for (int k = 0; k < 16; ++k)
                {
                    const double s = total * u(uint64_t(k + 200));
                    size_t seg = 0;
                    while (seg + 2 < m.path.s.size() && m.path.s[seg + 1] < s)
                        ++seg;
                    const P2 a = m.path.p[seg], b = m.path.p[seg + 1];
                    const double len = std::max(1e-9, dist(a.x, a.y, b.x, b.y));
                    const double side = (u(uint64_t(k + 220)) - 0.5) * 1.4 * m.halfWidth;
                    Prop p{Prop::Pebble, Material::Clinker};
                    p.x = a.x - (b.y - a.y) / len * side, p.y = a.y + (b.x - a.x) / len * side;
                    p.width = 12 + 14 * u(uint64_t(k + 240)), p.depth = p.width, p.height = p.width * 0.6;
                    p.yaw = 360 * u(uint64_t(k + 260));
                    add(p, uint64_t(k + 100));
                }
                for (int k = 0; k < 3; ++k)
                {
                    const double a = (k + u(uint64_t(k + 300))) * 2 * dm::kPi / 3;
                    Prop p{Prop::Vent, Material::Sinter};
                    p.x = m.cx + m.basin * 1.05 * dm::cos(a), p.y = m.cy + m.basin * 1.05 * dm::sin(a);
                    p.width = p.depth = 26, p.height = 30;
                    add(p, uint64_t(k + 300));
                }
                break;
            }
            }
        }
        // Seat each prop on the final surface. One a later event buried or replaced goes.
        std::vector<Prop> kept;
        for (Prop p : Props)
        {
            const Point under = at(p.x, p.y);
            if (under.event != p.event || wetAt(p.x, p.y))
                continue;
            p.z = surface(p.x, p.y);
            kept.push_back(p);
        }
        Props = std::move(kept);
    }

    std::shared_ptr<const genfield::Ground> Base;
    genfield::Field F; // The field's layout and seed, without a ground.
    const course::Ground* Network = nullptr;
    course::Flow Design;
    Site S;
    std::vector<Imprint> Imprints;
    std::vector<Prop> Props;
    std::map<size_t, std::vector<uint64_t>> Ponds;
};

// ------------------------------------------------------------------------------------------------
// Building and comparing.

// The field with the first `count` events of a log over the ground it already has. `network` is the
// Watercourse ground when `field.ground` is one.
inline std::shared_ptr<const Terrain> build(const genfield::Field& field, const course::Ground* network, const Site& site, const Log& log, int count)
{
    std::vector<Event> events(log.events.begin(), log.events.begin() + std::clamp(count, 0, int(log.events.size())));
    return std::make_shared<Terrain>(field.ground, field, network, site, std::move(events));
}

inline genfield::Field wrap(const genfield::Field& field, std::shared_ptr<const Terrain> terrain)
{
    genfield::Field f = field;
    f.ground = std::move(terrain);
    return f;
}

// Patches any applied event reaches.
inline std::vector<genfield::PatchId> affectedPatches(const Terrain& t)
{
    const genfield::Layout& l = t.layout();
    std::vector<genfield::PatchId> out;
    for (int64_t py = 0; py < l.patchesY; ++py)
        for (int64_t px = 0; px < l.patchesX; ++px)
        {
            const double x0 = l.originX + double(px) * l.patchSize, y0 = l.originY + double(py) * l.patchSize;
            for (const Imprint& m : t.imprints())
                if (m.maxX >= x0 && m.minX <= x0 + l.patchSize && m.maxY >= y0 && m.minY <= y0 + l.patchSize)
                {
                    out.push_back({px, py});
                    break;
                }
        }
    return out;
}

// The checksum of every affected patch's built surface, in patch order: what a reload must reproduce.
struct TileDigest
{
    genfield::PatchId patch;
    uint64_t checksum = 0;
    bool operator==(const TileDigest&) const = default;
};

inline std::vector<TileDigest> tileDigests(const genfield::Field& f, const Terrain& t)
{
    std::vector<TileDigest> out;
    for (const genfield::PatchId& p : affectedPatches(t))
        out.push_back({p, genfield::checksum(genfield::build(f, genfield::patchRegion(f, p.x, p.y)))});
    return out;
}

inline uint64_t tilesDigest(const std::vector<TileDigest>& tiles)
{
    uint64_t h = genfield::mix(tiles.size());
    for (const TileDigest& d : tiles)
        h = genfield::mix(h ^ genfield::mix(uint64_t(d.patch.x) * 131 + uint64_t(d.patch.y)) ^ d.checksum);
    return h;
}

// A digest of the props, solid shapes included: kind, place and extents.
inline uint64_t propDigest(const Terrain& t)
{
    uint64_t h = genfield::mix(t.solidsAndProps().size());
    for (const Prop& p : t.solidsAndProps())
        for (double v : {double(p.shape), double(p.solid), p.x, p.y, p.z, p.yaw, p.tilt, p.width, p.depth, p.height})
        {
            uint64_t bits;
            std::memcpy(&bits, &v, sizeof bits);
            h = genfield::mix(h ^ bits);
        }
    return h;
}

// Which events a peer saw land, and so plays their active effect for. The first time a peer applies
// the log (a cold join, or a server reloading its journal) it saw none of them land: they are already
// part of the ground. After that every newly applied event is fresh.
struct Witness
{
    bool synced = false;
    int seen = 0;
};

inline std::vector<int> witness(Witness& w, int applied)
{
    std::vector<int> fresh;
    if (w.synced)
        for (int i = w.seen; i < applied; ++i)
            fresh.push_back(i);
    w.synced = true;
    w.seen = std::max(w.seen, applied);
    return fresh;
}

// ------------------------------------------------------------------------------------------------
// Scripts: what the server puts in the log.

namespace detail
{
// Clear of any water, the marsh and other picks by `gap` cm.
inline bool clearOf(const course::Ground* g, const std::vector<P2>& taken, double x, double y, double gap)
{
    for (const P2& p : taken)
        if (dist(x, y, p.x, p.y) < gap)
            return false;
    if (!g)
        return true;
    for (const course::Reach& r : g->reaches())
        if (!r.line.outside(x, y, gap + 100) && course::detail::nearest(r.line, x, y).distance < gap)
            return false;
    for (const course::Pool& p : g->pools())
        if (course::detail::nearest(p.spine, x, y).distance < p.radius + gap)
            return false;
    return true;
}
} // namespace detail

// The authored sequence. With a Watercourse network: a new island in its lake, a landslide that closes
// the rill, a quake on the floodplain, an avalanche on the high valley side, then an eruption and a lava
// flow that cools to basalt round a geothermal basin. Without one, the same kinds spread over the field.
inline std::vector<Event> showcase(const genfield::Layout& l, const course::Ground* g, int start = 4, int spacing = 8)
{
    using namespace detail;
    std::vector<Event> out;
    std::vector<P2> taken;
    auto ground = [&](double x, double y) { return g ? g->height(x, y) : l.baseZ; };
    // Candidates over the field, on a 2 m grid, at least 4 m inside its rim.
    std::vector<P2> grid;
    for (double v = 400; v <= l.patchesY * l.patchSize - 400; v += 200)
        for (double u = 400; u <= l.patchesX * l.patchSize - 400; u += 200)
            grid.push_back({l.originX + u, l.originY + v});
    auto pick = [&](double gap, auto score, double margin = 400) {
        P2 best{-1e300, -1e300};
        double bestScore = -1e300;
        for (const P2& p : grid)
            if (insideBy(l, p.x, p.y, margin) && clearOf(g, taken, p.x, p.y, gap))
                if (const double s = score(p); s > bestScore)
                    bestScore = s, best = p;
        if (best.x < -1e299)
            best = {l.originX + l.patchesX * l.patchSize / 2, l.originY + l.patchesY * l.patchSize / 2};
        taken.push_back(best);
        return best;
    };
    auto event = [&](Kind k, int step, int cue, P2 at, int heading, int size, int magnitude, int flags = 0) {
        Event e;
        e.kind = k, e.step = step, e.cue = cue, e.x = int32_t(std::llround(at.x)), e.y = int32_t(std::llround(at.y));
        e.heading = ((heading % 360) + 360) % 360, e.size = size, e.magnitude = magnitude, e.flags = flags;
        e.salt = uint32_t(genfield::mix(uint64_t(out.size()) * 2654435761u + uint64_t(k)));
        out.push_back(e);
    };
    const double cx = l.originX + l.patchesX * l.patchSize / 2, cy = l.originY + l.patchesY * l.patchSize / 2;
    int step = start;
    // 1. Uplift: a new island in the lake, or a low cone a third of the way in.
    if (g && g->lake() >= 0)
    {
        const course::Pool& lake = g->pools()[size_t(g->lake())];
        const P2 c = lake.spine.p[lake.spine.p.size() / 2];
        event(Kind::Uplift, step, 6, c, 0, int(std::max(150.0, std::round(lake.radius * 0.6))), 80);
        taken.push_back(c);
    }
    else
        event(Kind::Uplift, step, 6, pick(500, [&](P2 p) { return -dist(p.x, p.y, l.originX + l.patchesX * l.patchSize * 0.35, cy); }), 0, 300, 120);
    step += spacing;
    // 2. Landslide: closes the rill (or the first headwater), sliding in from its right bank.
    if (g && g->rillReach() >= 0)
    {
        const course::Reach& r = g->reaches()[size_t(g->rillReach())];
        const size_t k = r.line.p.size() / 2;
        const P2 a = r.line.p[k - 1], b = r.line.p[k + 1], c = r.line.p[k];
        const double len = dist(a.x, a.y, b.x, b.y), tx = (b.x - a.x) / len, ty = (b.y - a.y) / len;
        // From whichever bank stands higher.
        const double side = ground(c.x - ty * 350, c.y + tx * 350) >= ground(c.x + ty * 350, c.y - tx * 350) ? 1 : -1;
        const P2 from{c.x - ty * 330 * side, c.y + tx * 330 * side};
        const int heading = int(std::llround(detail::dm::atan2(c.y - from.y, c.x - from.x) / kDegrees));
        event(Kind::Landslide, step, 5, from, heading, 220, 80, kUseHeading);
        taken.push_back(c);
    }
    else
    {
        const P2 p = pick(500, [&](P2 q) { return ground(q.x, q.y) - 0.01 * dist(q.x, q.y, cx, cy); });
        event(Kind::Landslide, step, 5, p, 90, 260, 90);
    }
    step += spacing;
    // 3. Subsidence: a quake on open ground nearest the arena side.
    event(Kind::Subsidence, step, 0, pick(450, [&](P2 p) { return -(p.x - l.originX) - 0.3 * std::abs(p.y - cy); }), 0, 380, 110, kUseHeading);
    step += spacing;
    // 4. Avalanche: from the highest open ground.
    {
        const P2 p = pick(500, [&](P2 q) { return ground(q.x, q.y); });
        event(Kind::Avalanche, step, 6, p, 270, 260, 80);
    }
    step += spacing;
    // 5–6. An eruption far from water, then lava from its flank.
    {
        const P2 p = pick(700, [&](P2 q) { return dist(q.x, q.y, cx, cy) + ground(q.x, q.y); }, 640);
        event(Kind::Uplift, step, 8, p, 0, 520, 230);
        const double toward = detail::dm::atan2(cy - p.y, cx - p.x);
        const P2 vent{p.x + detail::dm::cos(toward) * 330, p.y + detail::dm::sin(toward) * 330};
        if (insideBy(l, vent.x, vent.y, 300))
            event(Kind::LavaFlow, step + 3, 2, vent, int(std::llround(toward / kDegrees)), 280, 45);
    }
    return out;
}

// The probe's drill on a plain field: a landslide announced from the first step that buries the
// stand point at `step`, then a quake beside the path. Stand at standPoint() to be rescued.
inline P2 standPoint(const genfield::Layout& l) { return {l.originX + 700, l.originY + 330}; }
// Where the probe's second rider watches from: clear of both drill events, so a rescue there is refused.
inline P2 watchPoint(const genfield::Layout& l) { return {l.originX + 1800, l.originY + 800}; }

inline std::vector<Event> drill(const genfield::Layout& l, int step = 40)
{
    std::vector<Event> out;
    const P2 s = standPoint(l);
    Event slide;
    slide.kind = Kind::Landslide;
    slide.step = step, slide.cue = step;
    slide.size = 260, slide.magnitude = 90, slide.heading = 270, slide.flags = kUseHeading;
    // The lobe lands on the stand point: it falls toward -Y from 1.3 sizes up the slope.
    slide.x = int32_t(std::llround(s.x)), slide.y = int32_t(std::llround(s.y + 260 * 1.3));
    slide.salt = 11;
    out.push_back(slide);
    Event quake;
    quake.kind = Kind::Subsidence;
    quake.step = step + 8, quake.cue = 0;
    quake.size = 300, quake.magnitude = 100, quake.heading = 0, quake.flags = kUseHeading;
    quake.x = int32_t(std::llround(l.originX + std::min(1500.0, l.patchesX * l.patchSize - 400))), quake.y = int32_t(std::llround(l.originY + 300));
    quake.salt = 12;
    out.push_back(quake);
    return out;
}

// The planet's recorded hazards near the site, most recent last, mapped onto the field: up to `limit`
// of them, each at a stable place keyed by its planet step and cell. An eruption also pours lava.
inline std::vector<Event> fromHistory(const Site& site, const genfield::Layout& l, uint64_t seed, int start = 4, int spacing = 8, size_t limit = 5)
{
    std::vector<Event> out;
    const size_t first = site.history.size() > limit ? site.history.size() - limit : 0;
    int step = start;
    for (size_t i = first; i < site.history.size(); ++i)
    {
        const PlanetEvent& h = site.history[i];
        if (h.kind == Kind::Avalanche && !(site.snow.depth > 20 || site.snow.cold))
            continue; // No snow here now.
        const uint64_t k = genfield::mix(seed ^ genfield::mix(uint64_t(h.step) * 4099 + uint64_t(h.cell)));
        Event e;
        e.kind = h.kind;
        e.step = step, e.cue = cueSupported(h.kind) ? 6 : 0;
        e.x = int32_t(std::llround(l.originX + 500 + detail::unitOf(k, 1) * (l.patchesX * l.patchSize - 1000)));
        e.y = int32_t(std::llround(l.originY + 500 + detail::unitOf(k, 2) * (l.patchesY * l.patchSize - 1000)));
        e.heading = int32_t(detail::unitOf(k, 3) * 359.0);
        e.size = h.kind == Kind::Uplift ? 450 : 300;
        e.magnitude = h.kind == Kind::Uplift ? 200 : h.kind == Kind::Subsidence ? 100 : 80;
        e.salt = uint32_t(k);
        out.push_back(e);
        step += spacing;
        if (h.kind == Kind::Uplift)
        {
            Event lava = e;
            lava.kind = Kind::LavaFlow;
            lava.step = step - spacing + 3, lava.cue = 2, lava.size = 260, lava.magnitude = 40, lava.salt = uint32_t(k >> 32);
            const double a = e.heading * detail::kDegrees;
            lava.x = int32_t(std::llround(std::clamp(e.x + 280 * detail::dm::cos(a), l.originX + 300, l.originX + l.patchesX * l.patchSize - 300)));
            lava.y = int32_t(std::llround(std::clamp(e.y + 280 * detail::dm::sin(a), l.originY + 300, l.originY + l.patchesY * l.patchSize - 300)));
            out.push_back(lava);
        }
    }
    return out;
}

} // namespace upheaval

GENFIELD_EXACT_END
