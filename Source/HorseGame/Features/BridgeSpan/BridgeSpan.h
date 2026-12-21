#pragma once
// BridgeSpan: a timber bridge over the StreamFord channel with a physical span, cosmetic dressing
// and a server-owned, ordered, saved history. Plain C++20 with no Unreal types.
// Tools/BridgeSpan/tests.cpp runs it offline; BridgeSpanActor.cpp installs it in the game.
//
// Units    Centimetres, Unreal world axes (+Z up), as in Field.h and StreamFord.h.
// Site     locate() reads the carved stream once and fixes everything physical in integer units
//          (mm, millionths): the centre on the channel, the axis from bank A to bank B, the deck's
//          half span and top, both sloped bank abutments and the rail sizes. The site is what is
//          saved and replicated, so every peer and every restart builds from the same numbers.
// Parts    Repeatable deck bays (M17), side rails (M18), capped posts (M19), sloped bank
//          abutments (M20) and lantern heads (M21). physical() is the collision a horse stands on:
//          abutments always, deck bays and rail walls while the span stands. cosmetic() is what a
//          player sees: planks, posts, caps, beams, lanterns and debris, varied by a look seed that
//          never touches the physical span.
// History  The server owns construction and damage. Every accepted event gets the next sequence
//          number; a build while the span stands is a duplicate and is refused, as is damage to a
//          missing span. The phase goes Unbuilt -> Intact -> Missing -> Rebuilt -> Missing ...
//          Replaying the same ordered events always gives the same state; any other order is refused.
// Tiles    Every part has a stable id and one owning tile (streaming::tileAt of its centre). Span
//          parts carry the build generation in their id and debris carries the damage's sequence,
//          so a tile that reloads takes only what the current state holds: never the old bridge,
//          never stale debris, and never a post twice, whichever abutment loads first.
// Saved    save()/load() write and read a versioned text file with a checksum. A truncated,
//          altered or foreign file, a site that no longer matches the channel, or a history that
//          would not replay is refused whole. writeAtomic() writes a temporary file and renames it.
#include "Features/BiomeRecipes/BiomeRecipes.h"
#include "Features/GenerationField/Field.h"
#include "Features/GroundStreaming/GroundStreaming.h"
#include "Features/StreamFord/StreamFord.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

// Collision boxes must round the same on every peer: no FMA contraction (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace bridgespan
{

inline constexpr uint32_t kVersion = 1;    // Geometry rules. A change refuses older saves.
inline constexpr uint32_t kSaveFormat = 1; // The saved file's layout.
inline constexpr uint32_t kLayer = genfield::layerId("BridgeSpan");

// What locate() is asked for. Only the site it returns is saved and replicated.
struct Design
{
    double downstream = 320;     // Site centre from the ford along the straight channel line, cm.
    double deckWidth = 360;      // Outer width of the deck.
    double deckThickness = 22;   // The deck's collision slab.
    double bayTarget = 120;      // Longest deck bay; the span divides into equal bays.
    double soffitClearance = 20; // Between the highest flood and the deck's underside.
    double seatRise = 8;         // Deck top above the highest ground at either seat.
    double rampSlope = 0.2;      // Steepest abutment, rise per run (11 degrees).
    double minRamp = 160;        // Shortest abutment run.
    double approach = 200;       // Kept clear beyond each ramp foot for the approach.
    double railHeight = 105;     // Rail top above the deck.
    double railThickness = 10;
    double railInset = 12; // Post and rail centre line in from the deck edge.
};

inline std::string validate(const Design& d)
{
    const double values[] = {d.deckWidth, d.deckThickness, d.bayTarget, d.soffitClearance, d.rampSlope, d.minRamp, d.approach,
                             d.railHeight, d.railThickness, d.railInset};
    for (double v : values)
        if (!std::isfinite(v) || !(v > 0))
            return "every bridge size must be finite and positive";
    if (!std::isfinite(d.downstream) || !std::isfinite(d.seatRise) || d.seatRise < 0)
        return "downstream must be finite and seatRise at least 0";
    if (d.deckWidth < 300 || d.deckWidth > 800)
        return "deckWidth must be 300 to 800 cm, wide enough for two horses to pass";
    if (d.rampSlope > 0.3)
        return "rampSlope must be at most 0.3 (17 degrees)";
    if (d.bayTarget < 60 || d.bayTarget > 400)
        return "bayTarget must be 60 to 400 cm";
    if (d.railInset * 2 + d.railThickness >= d.deckWidth / 2)
        return "the rails must leave a clear deck";
    return {};
}

// ---------------------------------------------------------------------------------------------
// The saved site. Integer units: millimetres for positions and lengths, millionths for the axis,
// so the file and the replicated copy round-trip exactly.

struct Site
{
    int64_t x = 0, y = 0;         // Centre on the channel, mm.
    int64_t axisX = 0, axisY = 0; // Millionths. From bank A to bank B, across the channel.
    int64_t halfSpan = 0;         // Deck from -halfSpan to +halfSpan along the axis (each seat), mm.
    int64_t halfWidth = 0;        // Deck half width, mm.
    int64_t deckTop = 0;          // World Z of the walking surface, mm.
    int64_t deckThickness = 0;
    int64_t floodTop = 0; // Highest water the span clears (level + stream::kFloodMax), mm.
    int64_t runA = 0, runB = 0;   // Abutment run beyond each seat, mm.
    int64_t footA = 0, footB = 0; // Ground Z at each ramp foot, mm.
    int64_t railHeight = 0, railThickness = 0, railInset = 0;
    int64_t bays = 0;
    uint64_t id = 0; // Stable site id: a hash of every value above.

    static constexpr size_t kValues = 17;
    std::array<int64_t, kValues> pack() const
    {
        return {x, y, axisX, axisY, halfSpan, halfWidth, deckTop, deckThickness, floodTop, runA, runB, footA, footB, railHeight, railThickness,
                railInset, bays};
    }
    bool operator==(const Site&) const = default;
};

inline uint64_t identity(const Site& s)
{
    uint64_t h = genfield::mix(uint64_t(kLayer) << 32 ^ kVersion);
    for (int64_t v : s.pack())
        h = genfield::mix(h ^ static_cast<uint64_t>(v));
    return h;
}

// The site from packed values, or nothing if they are not a whole, sane site.
inline std::optional<Site> unpack(const int64_t* v, size_t n)
{
    if (n != Site::kValues)
        return std::nullopt;
    Site s;
    s.x = v[0], s.y = v[1], s.axisX = v[2], s.axisY = v[3], s.halfSpan = v[4], s.halfWidth = v[5], s.deckTop = v[6];
    s.deckThickness = v[7], s.floodTop = v[8], s.runA = v[9], s.runB = v[10], s.footA = v[11], s.footB = v[12];
    s.railHeight = v[13], s.railThickness = v[14], s.railInset = v[15], s.bays = v[16];
    const int64_t axis2 = s.axisX * s.axisX + s.axisY * s.axisY;
    if (axis2 < 999000000000ll || axis2 > 1001000000000ll || s.halfSpan <= 0 || s.halfWidth <= 0 || s.deckThickness <= 0 || s.runA <= 0 ||
        s.runB <= 0 || s.railHeight <= 0 || s.railThickness <= 0 || s.railInset <= 0 || s.bays < 1 || s.bays > 64)
        return std::nullopt;
    s.id = identity(s);
    return s;
}

namespace detail
{
using stream::detail::P2;

inline int64_t mm(double cm) { return static_cast<int64_t>(std::llround(cm * 10)); }
inline double cm(int64_t mm) { return static_cast<double>(mm) / 10; }

// The site's frame in world X/Y: the centre, the unit axis from bank A to B, and the unit
// downstream direction (the axis turned a quarter clockwise, as StreamFord's across is the
// downstream direction turned a quarter anticlockwise).
struct Frame
{
    double cx = 0, cy = 0, ax = 1, ay = 0, dx = 0, dy = -1;
    P2 at(double along, double down) const { return {cx + ax * along + dx * down, cy + ay * along + dy * down}; }
    double along(double x, double y) const { return (x - cx) * ax + (y - cy) * ay; }
    double down(double x, double y) const { return (x - cx) * dx + (y - cy) * dy; }
    double yaw() const { return genfield::dm::atan2(ay, ax) * 180 / genfield::dm::kPi; }
};

inline Frame frame(const Site& s)
{
    Frame f;
    f.cx = cm(s.x), f.cy = cm(s.y);
    const double ax = double(s.axisX) / 1e6, ay = double(s.axisY) / 1e6, n = std::sqrt(ax * ax + ay * ay);
    f.ax = ax / n, f.ay = ay / n;
    f.dx = f.ay, f.dy = -f.ax;
    return f;
}

// FNV-1a 64, as GroundStreaming's saved edits use.
using streaming::detail::fnv;
} // namespace detail

// Where the deck's walking surface sits along the axis: the deck between the seats, a straight
// ramp from each seat down to its foot, and nothing beyond. Empty outside [foot A, foot B].
inline std::optional<double> spanTop(const Site& s, double along, bool standing)
{
    const double half = detail::cm(s.halfSpan), top = detail::cm(s.deckTop);
    if (std::abs(along) <= half)
        return standing ? std::optional<double>(top) : std::nullopt;
    const bool b = along > 0;
    const double run = detail::cm(b ? s.runB : s.runA), foot = detail::cm(b ? s.footB : s.footA);
    const double past = std::abs(along) - half;
    if (past > run)
        return std::nullopt;
    return top + (foot - top) * (past / run);
}

struct Located
{
    std::string error;
    Site site;
    bool ok() const { return error.empty(); }
};

// Finds the site on a carved stream. `field` must carry `stream` as its ground (stream::build's
// Built::field), so heights are the collision lattice a horse stands on.
inline Located locate(const genfield::Field& field, const stream::Ground& g, const Design& d)
{
    Located out;
    if (std::string e = validate(d); !e.empty())
        return out.error = e, out;
    const stream::Design& sd = g.design();
    const double length = g.length(), t = sd.fordDistance + d.downstream;
    if (!(t >= sd.headRun) || !(t <= length - sd.pondRadius - 100))
        return out.error = "the site must sit on the channel between the spring head and the pond", out;
    // The bent centre line has one node per equal step of the straight line.
    const auto& line = g.centreLine();
    const auto n = static_cast<int64_t>(line.size()) - 1;
    const int64_t i = std::clamp<int64_t>(std::llround(t / length * double(n)), 1, n - 1);
    // The axis is StreamFord's straight across direction, the main trail's, so the approaches run
    // parallel to the ford's trail however the channel bends under the deck.
    const stream::detail::P2 c = line[size_t(i)];
    const double ax = g.acrossX(), ay = g.acrossY();

    Site s;
    s.x = detail::mm(c.x), s.y = detail::mm(c.y);
    s.axisX = std::llround(ax * 1e6), s.axisY = std::llround(ay * 1e6);
    s.halfWidth = detail::mm(d.deckWidth / 2);
    s.deckThickness = detail::mm(d.deckThickness);
    s.railHeight = detail::mm(d.railHeight), s.railThickness = detail::mm(d.railThickness), s.railInset = detail::mm(d.railInset);
    s.halfSpan = 1, s.runA = s.runB = 1; // Placeholders until measured; frame() needs only the centre and axis.
    const detail::Frame fr = detail::frame(s);
    const double hw = detail::cm(s.halfWidth);
    auto ground = [&](double along, double down) {
        const detail::P2 p = fr.at(along, down);
        return genfield::surfaceHeight(field, p.x, p.y);
    };
    auto highest = [&](double along) { return std::max({ground(along, -hw), ground(along, 0), ground(along, hw)}); };
    auto lowest = [&](double along) { return std::min({ground(along, -hw), ground(along, 0), ground(along, hw)}); };

    // The highest flood under the span: the water level where the axis crosses, plus kFloodMax.
    double flood = -1e300;
    for (double a = -300; a <= 300; a += 10)
        for (double w : {-hw, 0.0, hw})
        {
            const detail::P2 p = fr.at(a, w);
            const stream::Ground::Section sec = g.inspect(p.x, p.y);
            if (sec.distance <= sec.halfWidth + 160)
                flood = std::max(flood, sec.level + stream::kFloodMax);
        }
    // Each seat is where the bank, across the whole deck width, stands clear of that flood.
    const stream::Ground::Section here = g.inspect(c.x, c.y);
    double half = here.halfWidth + sd.bankRun;
    while (half < here.halfWidth + sd.bankRun + 300 && (lowest(half) < flood + 10 || lowest(-half) < flood + 10))
        half += 10;
    if (lowest(half) < flood + 10 || lowest(-half) < flood + 10)
        return out.error = "the banks never rise clear of the highest flood within 3 m of the channel", out;
    double top = std::max(highest(half), highest(-half)) + d.seatRise;
    top = std::max(top, flood + d.soffitClearance + d.deckThickness);
    for (double a = -half; a <= half; a += 10) // Nothing under the deck may reach its top.
        top = std::max(top, highest(a) + 2);
    s.halfSpan = detail::mm(half);
    s.deckTop = detail::mm(top);
    s.floodTop = detail::mm(flood);

    // Each abutment: a straight ramp from the deck down to the bank, no steeper than rampSlope.
    for (int side = 0; side < 2; ++side)
    {
        const double sign = side ? 1 : -1;
        double run = d.minRamp;
        // The foot meets the lowest ground across the width, so the ramp's end never stands proud
        // of a cross-sloping bank; on the high side the bank simply covers the ramp.
        for (int k = 0; k < 4; ++k)
            run = std::max(d.minRamp, (top - lowest(sign * (half + run))) / d.rampSlope);
        const double foot = lowest(sign * (half + run));
        const double slope = (top - foot) / run;
        if (!(std::abs(slope) <= d.rampSlope + 0.02))
            return out.error = "an abutment would be steeper than rampSlope: the bank is too uneven here", out;
        // Where the bank rises through the ramp (the abutment is cut into it) the horse walks on
        // the ground instead. Either way the walking surface across the riding width, from the
        // seat to just past the foot, must stay rideable: no rise steeper than 0.5 per run.
        for (double w : {-(hw - 60), 0.0, hw - 60})
        {
            double previous = top;
            for (double a = 10; a <= run + 20; a += 10)
            {
                const double ramp = a <= run ? top + (foot - top) * (a / run) : -1e300;
                const double z = std::max(ground(sign * (half + a), w), ramp);
                if (std::abs(z - previous) > 5)
                    return out.error = "an approach would be too steep to ride: the bank is too uneven here", out;
                previous = z;
            }
        }
        (side ? s.runB : s.runA) = detail::mm(run);
        (side ? s.footB : s.footA) = detail::mm(foot);
    }
    s.bays = std::max<int64_t>(1, static_cast<int64_t>(std::ceil(2 * half / d.bayTarget)));

    // Room: the approaches stay on the field, clear of its edge ramp.
    const genfield::Layout& l = field.layout;
    const double reachA = half + detail::cm(s.runA) + d.approach, reachB = half + detail::cm(s.runB) + d.approach;
    for (double a : {-reachA, reachB})
        for (double w : {-hw, hw})
        {
            const detail::P2 p = fr.at(a, w);
            if (p.x < l.originX + 100 || p.x > l.originX + l.patchesX * l.patchSize - 100 || p.y < l.originY + 100 ||
                p.y > l.originY + l.patchesY * l.patchSize - 100)
                return out.error = "the bridge and its approaches need more room on the field: use at least 3 x 2 patches", out;
        }
    // The return path: neither the ford's main trail nor the raised route may run under the
    // bridge's footprint, so destroying the span never cuts them.
    const double clearance = sd.trailHalfWidth + 20;
    const biome::Footprint box{true, fr.at((reachB - reachA) / 2, 0).x, fr.at((reachB - reachA) / 2, 0).y, 0,
                               (half * 2 + detail::cm(s.runA) + detail::cm(s.runB)) / 2, hw, fr.yaw()};
    auto blocks = [&](const std::vector<stream::detail::P2>& path) {
        for (size_t k = 0; k + 1 < path.size(); ++k)
        {
            const double dx = path[k + 1].x - path[k].x, dy = path[k + 1].y - path[k].y;
            const int steps = std::max(1, static_cast<int>(std::ceil(std::sqrt(dx * dx + dy * dy) / 20)));
            for (int j = 0; j <= steps; ++j)
            {
                const double x = path[k].x + dx * j / steps, y = path[k].y + dy * j / steps;
                if (biome::detail::distance(box, x, y) < clearance)
                    return true;
            }
        }
        return false;
    };
    if (blocks(g.mainTrail()) || blocks(g.raisedRoute()))
        return out.error = "the bridge would stand on the ford's trail or the raised route, the return path", out;
    s.id = identity(s);
    out.site = s;
    return out;
}

// ---------------------------------------------------------------------------------------------
// Parts

// A box: centre, half extents in its own frame and an Unreal rotation in degrees (yaw about +Z,
// then pitch, positive raising local +X, then roll about local +X).
struct Box
{
    double x = 0, y = 0, z = 0;
    double hx = 0, hy = 0, hz = 0;
    double yaw = 0, pitch = 0, roll = 0;
    bool operator==(const Box&) const = default;
};

enum class Kind : uint8_t
{
    // Physical: collision a horse stands on or is stopped by.
    Deck,     // M17 deck bay slab.
    Rail,     // M18 rail wall between two posts, deck to rail top.
    Abutment, // M20 sloped bank ramp. Survives the span's loss.
    // Cosmetic: never collides.
    Plank,   // M17 boards on a bay.
    Post,    // M19 timber post.
    Cap,     // M19 post cap.
    Beam,    // M18 visible top and middle rail beams.
    Lantern, // M21 lantern head on an end post.
    Bank,    // M20 abutment facing.
    Debris,  // Pieces of a lost span on the banks downstream.
    Count
};

inline const char* kindName(Kind k)
{
    static const char* const names[] = {"Deck", "Rail", "Abutment", "Plank", "Post", "Cap", "Beam", "Lantern", "Bank", "Debris"};
    return k < Kind::Count ? names[size_t(k)] : "Unknown";
}

inline bool isPhysical(Kind k) { return k == Kind::Deck || k == Kind::Rail || k == Kind::Abutment; }

// Tints for cosmetic parts. The adapter maps each to a material colour.
enum Tint : uint8_t
{
    TimberLight,
    TimberMid,
    TimberDark,
    Weathered,
    Stone,
    LanternGlow,
    Iron,
    TintCount
};

struct Part
{
    uint64_t id = 0;
    Kind kind = Kind::Deck;
    uint32_t index = 0;
    Box box;
    uint8_t tint = TimberMid;
    streaming::TileKey tile; // The one tile that owns the part.
    bool operator==(const Part&) const = default;
};

// ---------------------------------------------------------------------------------------------
// History

enum class Phase : uint8_t
{
    Unbuilt, // No span has stood here.
    Intact,  // The first span stands.
    Missing, // The span was lost; the abutments remain.
    Rebuilt, // A later span stands.
};

enum class Action : uint8_t
{
    Build,
    Damage,
};

enum class Cause : uint8_t
{
    Rider, // A player's build or repair.
    Test,  // A test event.
    Flood,
    Storm,
};

inline const char* phaseName(Phase p)
{
    static const char* const names[] = {"Unbuilt", "Intact", "Missing", "Rebuilt"};
    return size_t(p) < 4 ? names[size_t(p)] : "Unknown";
}
inline const char* actionName(Action a) { return a == Action::Build ? "build" : "damage"; }
inline const char* causeName(Cause c)
{
    static const char* const names[] = {"rider", "test", "flood", "storm"};
    return size_t(c) < 4 ? names[size_t(c)] : "unknown";
}

struct Event
{
    uint64_t seq = 0;  // 1, 2, 3 ... in the order the server accepted them.
    uint64_t tick = 0; // Server session seconds; never decreases.
    Action action = Action::Build;
    Cause cause = Cause::Rider;
    uint32_t actor = 0; // Player id, or 0 for the world.
    bool operator==(const Event&) const = default;
};

enum class Verdict : uint8_t
{
    Accepted,
    Duplicate,       // A build while a span stands.
    NothingToDamage, // Damage with no span standing.
    OutOfOrder,      // Not the next sequence number, or earlier than the last event.
    Malformed,
    TooFar,  // The adapter's check: the rider is not at the site.
    NoSite,  // The adapter's check: no bridge site on this field.
};

inline const char* verdictName(Verdict v)
{
    static const char* const names[] = {"accepted", "duplicate", "nothing to damage", "out of order", "malformed", "too far", "no site"};
    return size_t(v) < 7 ? names[size_t(v)] : "unknown";
}

struct State
{
    Phase phase = Phase::Unbuilt;
    uint32_t generation = 0; // Accepted builds so far; part of every span part's id.
    uint64_t lastSeq = 0, lastTick = 0;
    uint64_t debrisSeq = 0; // The damage whose debris lies on the banks, or 0.
    uint32_t builds = 0, damages = 0;
    bool standing() const { return phase == Phase::Intact || phase == Phase::Rebuilt; }
    bool operator==(const State&) const = default;
};

// One ordered step. The state changes only when the event is accepted.
inline Verdict advance(State& s, const Event& e)
{
    if (e.action > Action::Damage || e.cause > Cause::Storm)
        return Verdict::Malformed;
    if (e.seq != s.lastSeq + 1 || e.tick < s.lastTick)
        return Verdict::OutOfOrder;
    if (e.action == Action::Build)
    {
        if (s.standing())
            return Verdict::Duplicate;
        s.phase = s.phase == Phase::Unbuilt ? Phase::Intact : Phase::Rebuilt;
        ++s.generation, ++s.builds;
        s.debrisSeq = 0;
    }
    else
    {
        if (!s.standing())
            return Verdict::NothingToDamage;
        s.phase = Phase::Missing;
        ++s.damages;
        s.debrisSeq = e.seq;
    }
    s.lastSeq = e.seq, s.lastTick = e.tick;
    return Verdict::Accepted;
}

// The server's record: the site, the state and every accepted event in order.
class Ledger
{
public:
    explicit Ledger(Site site) : site_(site), historyHash_(genfield::mix(site.id ^ kVersion)) {}

    // Server proposals. Accepted ones are appended with the next sequence number; refused ones
    // change nothing. `tick` is clamped to the last event's, so a restarted clock never reorders.
    Verdict build(uint64_t tick, uint32_t actor, Cause cause = Cause::Rider) { return propose(Action::Build, cause, tick, actor); }
    Verdict damage(uint64_t tick, Cause cause, uint32_t actor = 0) { return propose(Action::Damage, cause, tick, actor); }

    // Replays one recorded event. Anything but the next valid event is refused.
    Verdict append(const Event& e)
    {
        const Verdict v = advance(state_, e);
        if (v == Verdict::Accepted)
        {
            history_.push_back(e);
            for (uint64_t value : {e.seq, e.tick, uint64_t(e.action), uint64_t(e.cause), uint64_t(e.actor)})
                historyHash_ = genfield::mix(historyHash_ ^ value);
        }
        return v;
    }

    // A whole recorded history, or nothing (with the reason) if any event would be refused.
    static std::optional<Ledger> replay(const Site& site, const std::vector<Event>& events, std::string* why = nullptr)
    {
        Ledger l(site);
        for (const Event& e : events)
            if (const Verdict v = l.append(e); v != Verdict::Accepted)
            {
                if (why)
                    *why = "event " + std::to_string(e.seq) + " (" + actionName(e.action) + ") would be refused: " + verdictName(v);
                return std::nullopt;
            }
        return l;
    }

    const Site& site() const { return site_; }
    const State& state() const { return state_; }
    const std::vector<Event>& history() const { return history_; }

    // Site, state and history: equal on every peer that holds the same bridge.
    uint64_t digest() const
    {
        uint64_t h = historyHash_;
        for (uint64_t v : {uint64_t(state_.phase), uint64_t(state_.generation), state_.debrisSeq})
            h = genfield::mix(h ^ v);
        return h;
    }

private:
    Verdict propose(Action action, Cause cause, uint64_t tick, uint32_t actor)
    {
        return append({state_.lastSeq + 1, std::max(tick, state_.lastTick), action, cause, actor});
    }

    Site site_;
    State state_;
    std::vector<Event> history_;
    uint64_t historyHash_;
};

// Disaster weather on the site for one day: a flood or storm takes a standing span with
// probability `chance`. A pure function of the seed, site and day, so a re-simulated session
// meets the same weather, and the result is recorded in the history like any damage.
inline std::optional<Cause> weather(uint64_t seed, const Site& s, uint64_t day, double chance)
{
    const uint64_t h = genfield::mix(genfield::mix(seed ^ s.id) ^ genfield::mix(day ^ 0xF100Du));
    if (!(genfield::unit(h) < chance))
        return std::nullopt;
    return (h & 1) ? Cause::Flood : Cause::Storm;
}

// ---------------------------------------------------------------------------------------------
// Building the parts

namespace detail
{
inline uint8_t pick(genfield::Random& r, uint8_t first, uint8_t count) { return uint8_t(first + std::min<uint64_t>(count - 1u, r.next() % count)); }

inline uint64_t partId(const Site& s, Kind k, uint64_t salt, uint32_t index)
{
    return genfield::mix(genfield::mix(s.id ^ (uint64_t(k) << 56)) ^ genfield::mix(salt) ^ index);
}

// A level box along the axis: from `a0` to `a1`, centred `down` across, from z0 to z1.
inline Box level(const Frame& f, double a0, double a1, double down, double halfDown, double z0, double z1)
{
    const P2 c = f.at((a0 + a1) / 2, down);
    return {c.x, c.y, (z0 + z1) / 2, std::abs(a1 - a0) / 2, halfDown, (z1 - z0) / 2, f.yaw(), 0, 0};
}

inline Part make(const genfield::Field& field, const Site& s, Kind k, uint64_t salt, uint32_t index, const Box& b, uint8_t tint)
{
    return {partId(s, k, salt, index), k, index, b, tint, streaming::tileAt(field, b.x, b.y)};
}
} // namespace detail

// The collision: both abutments always, the deck bays and rail walls while a span stands.
inline std::vector<Part> physical(const genfield::Field& field, const Site& s, const State& st)
{
    using namespace detail;
    const Frame f = frame(s);
    const double half = cm(s.halfSpan), hw = cm(s.halfWidth), top = cm(s.deckTop), thick = cm(s.deckThickness);
    std::vector<Part> out;
    for (int side = 0; side < 2; ++side)
    {
        // The ramp's top runs from the seat (deck top) to the foot; the box hangs 80 cm below it.
        const double sign = side ? 1 : -1, run = cm(side ? s.runB : s.runA), foot = cm(side ? s.footB : s.footA);
        const double rise = top - foot; // Seat above foot.
        const double slopeLen = std::sqrt(run * run + rise * rise), hz = 40;
        // Along +axis the ramp rises on bank A (towards the seat) and falls on bank B.
        const double pitch = genfield::dm::atan2(side ? -rise : rise, run) * 180 / genfield::dm::kPi;
        const double ux = run / slopeLen, uz = (side ? -rise : rise) / slopeLen; // Local +X in (along, z).
        const double midAlong = sign * (half + run / 2), midZ = (top + foot) / 2;
        // Centre = mid point of the top line, less the local +Z (-uz, ux) times hz.
        const double cAlong = midAlong - (-uz) * hz, cZ = midZ - ux * hz;
        const P2 c = f.at(cAlong, 0);
        out.push_back(make(field, s, Kind::Abutment, 0, uint32_t(side), {c.x, c.y, cZ, slopeLen / 2, hw, hz, f.yaw(), pitch, 0}, Stone));
    }
    if (!st.standing())
        return out;
    const auto bays = uint32_t(s.bays);
    const double bay = 2 * half / double(bays);
    const double railLine = hw - cm(s.railInset), railHalf = cm(s.railThickness) / 2, railTop = top + cm(s.railHeight);
    for (uint32_t b = 0; b < bays; ++b)
    {
        const double a0 = -half + bay * b, a1 = b + 1 == bays ? half : -half + bay * (b + 1);
        out.push_back(make(field, s, Kind::Deck, st.generation, b, level(f, a0, a1, 0, hw, top - thick, top), TimberMid));
        for (int side = 0; side < 2; ++side)
            out.push_back(make(field, s, Kind::Rail, st.generation, b * 2 + uint32_t(side),
                               level(f, a0, a1, side ? railLine : -railLine, railHalf, top, railTop), TimberMid));
    }
    return out;
}

// What a player sees. `look` varies the timber without touching physical().
inline std::vector<Part> cosmetic(const genfield::Field& field, const Site& s, const State& st, uint64_t look)
{
    using namespace detail;
    const Frame f = frame(s);
    const double half = cm(s.halfSpan), hw = cm(s.halfWidth), top = cm(s.deckTop);
    const uint64_t seed = genfield::mix(s.id ^ genfield::mix(look ^ 0x100Cu));
    std::vector<Part> out;
    auto jitter = [&](Kind k, uint64_t salt, uint32_t i) { return genfield::Random{genfield::mix(seed ^ partId(s, k, salt, i))}; };
    // Abutment facings: the stone ramp a player sees, a little inside the collision.
    for (const Part& p : physical(field, s, State{}))
    {
        Box b = p.box;
        b.hy -= 2, b.hz -= 1;
        out.push_back(make(field, s, Kind::Bank, 0, p.index, b, Stone));
    }
    if (st.standing())
    {
        const auto bays = uint32_t(s.bays);
        const double bay = 2 * half / double(bays), railLine = hw - cm(s.railInset), railH = cm(s.railHeight);
        const auto boards = uint32_t(std::max(3.0, std::round(bay / 24)));
        uint32_t plank = 0;
        for (uint32_t b = 0; b < bays; ++b)
            for (uint32_t k = 0; k < boards; ++k, ++plank)
            {
                genfield::Random r = jitter(Kind::Plank, st.generation, plank);
                const double a0 = -half + bay * b + bay * k / boards, a1 = a0 + bay / boards - 1.5;
                const double lift = 1 + 1.2 * r.uniform();
                Box box = level(f, a0, a1, (r.uniform() - 0.5) * 6, hw - 4, top - 4, top + lift);
                box.yaw += (r.uniform() - 0.5) * 2.4;
                out.push_back(make(field, s, Kind::Plank, st.generation, plank, box, pick(r, TimberLight, 3)));
            }
        // One post per bay boundary per side: bays + 1 a side, shared by neighbouring bays.
        for (int side = 0; side < 2; ++side)
            for (uint32_t b = 0; b <= bays; ++b)
            {
                const uint32_t i = uint32_t(side) * (bays + 1) + b;
                genfield::Random r = jitter(Kind::Post, st.generation, i);
                const double a = b == bays ? half : -half + bay * b, down = side ? railLine : -railLine;
                const double height = railH + 12 + (r.uniform() - 0.5) * 6;
                Box post = level(f, a - 8, a + 8, down, 8, top - 30, top + height);
                post.roll = (r.uniform() - 0.5) * 2, post.pitch = (r.uniform() - 0.5) * 2;
                out.push_back(make(field, s, Kind::Post, st.generation, i, post, pick(r, TimberMid, 2)));
                Box cap = level(f, a - 11, a + 11, down, 11, top + height, top + height + 6);
                cap.roll = post.roll, cap.pitch = post.pitch;
                out.push_back(make(field, s, Kind::Cap, st.generation, i, cap, TimberDark));
                if (b == 0 || b == bays)
                {
                    // Lantern heads on the four end posts: a glowing box under a small iron roof.
                    const uint32_t li = uint32_t(side) * 2 + (b == bays);
                    out.push_back(make(field, s, Kind::Lantern, st.generation, li * 2,
                                       level(f, a - 7, a + 7, down, 7, top + height + 6, top + height + 26), LanternGlow));
                    out.push_back(make(field, s, Kind::Lantern, st.generation, li * 2 + 1,
                                       level(f, a - 10, a + 10, down, 10, top + height + 26, top + height + 30), Iron));
                }
            }
        // Two visible beams per bay per side: the top rail and a middle rail.
        for (uint32_t b = 0; b < bays; ++b)
            for (int side = 0; side < 2; ++side)
                for (int tier = 0; tier < 2; ++tier)
                {
                    const uint32_t i = (b * 2 + uint32_t(side)) * 2 + uint32_t(tier);
                    genfield::Random r = jitter(Kind::Beam, st.generation, i);
                    const double a0 = -half + bay * b + 8, a1 = (b + 1 == bays ? half : -half + bay * (b + 1)) - 8;
                    const double z = top + (tier ? railH * 0.5 : railH - 6);
                    Box beam = level(f, a0, a1, side ? railLine : -railLine, 5, z - 6, z + 6);
                    beam.pitch = (r.uniform() - 0.5) * 1.2;
                    out.push_back(make(field, s, Kind::Beam, st.generation, i, beam, pick(r, TimberMid, 2)));
                }
    }
    else if (st.debrisSeq != 0)
    {
        // Debris from the damage that took the span: boards and beams on the banks downstream,
        // just above the water's edge. Cosmetic only, so it never blocks the return path.
        genfield::Random r{genfield::mix(s.id ^ genfield::mix(st.debrisSeq ^ 0xDEB815u))};
        const double edge = half * 0.75;
        for (uint32_t k = 0; k < 6; ++k)
        {
            const double side = (k & 1) ? 1 : -1;
            const double along = side * (edge + 30 * r.uniform()), down = 180 + 70 * k + 40 * r.uniform();
            const P2 p = f.at(along, down);
            const double z = genfield::surfaceHeight(field, p.x, p.y);
            const double len = 50 + 60 * r.uniform();
            Box b = {p.x, p.y, z + 4, len / 2, 11, 4, f.yaw() + 360 * r.uniform(), 0, (r.uniform() - 0.5) * 20};
            out.push_back(make(field, s, Kind::Debris, st.debrisSeq, k, b, Weathered));
        }
    }
    return out;
}

inline std::vector<Part> parts(const genfield::Field& field, const Site& s, const State& st, uint64_t look)
{
    std::vector<Part> out = physical(field, s, st);
    for (Part& p : cosmetic(field, s, st, look))
        out.push_back(std::move(p));
    return out;
}

// A fingerprint of parts: ids, kinds, boxes to 0.1 mm, tints and owning tiles.
inline uint64_t digest(const std::vector<Part>& parts)
{
    uint64_t h = genfield::mix(kVersion);
    auto q = [](double v) { return static_cast<uint64_t>(std::llround(v * 100)); };
    for (const Part& p : parts)
    {
        const Box& b = p.box;
        for (uint64_t v : {p.id, uint64_t(p.kind), uint64_t(p.index), uint64_t(p.tint), uint64_t(p.tile.x), uint64_t(p.tile.y), q(b.x), q(b.y),
                           q(b.z), q(b.hx), q(b.hy), q(b.hz), q(b.yaw), q(b.pitch), q(b.roll)})
            h = genfield::mix(h ^ v);
    }
    return h;
}

// The highest walking surface at a world position: the field's ground, an abutment ramp, or the
// deck while it stands. Rails are walls, not surfaces.
inline double surface(const genfield::Field& field, const Site& s, const State& st, double x, double y)
{
    const detail::Frame f = detail::frame(s);
    const double ground = genfield::surfaceHeight(field, x, y);
    if (std::abs(f.down(x, y)) > detail::cm(s.halfWidth))
        return ground;
    const std::optional<double> top = spanTop(s, f.along(x, y), st.standing());
    return top ? std::max(ground, *top) : ground;
}

// ---------------------------------------------------------------------------------------------
// Routes, for probes and tests

// The end of each approach, `lane` cm downstream of the axis. Bank 0 is A, 1 is B.
inline stream::detail::P2 approachEnd(const Site& s, const Design& d, int bank, double lane)
{
    const detail::Frame f = detail::frame(s);
    const double reach = detail::cm(s.halfSpan) + detail::cm(bank ? s.runB : s.runA) + d.approach;
    return f.at(bank ? reach : -reach, lane);
}

enum class Return : uint8_t
{
    Ford,
    RaisedRoute,
};

// With the span gone, the way back across: the ford when it is open, otherwise the raised route.
inline Return returnPath(const stream::Ground& g) { return g.design().fordClosed ? Return::RaisedRoute : Return::Ford; }

// Waypoints from one approach end to the other without the span: to the return path on this bank,
// across it, and along the far bank to the other approach. `lane` keeps riders apart.
inline std::vector<stream::detail::P2> returnRoute(const stream::Ground& g, const Site& s, const Design& d, int fromBank, double lane)
{
    using stream::detail::P2;
    std::vector<P2> out;
    const double sign = fromBank ? 1 : -1; // Bank A lies on StreamFord's -across side.
    const P2 ford{g.fordX() + g.downX() * lane, g.fordY() + g.downY() * lane};
    const double landing = 700;
    out.push_back(approachEnd(s, d, fromBank, lane));
    if (returnPath(g) == Return::Ford)
    {
        out.push_back({ford.x + g.acrossX() * landing * sign, ford.y + g.acrossY() * landing * sign});
        out.push_back({ford.x - g.acrossX() * landing * sign, ford.y - g.acrossY() * landing * sign});
    }
    else
    {
        // The raised route runs from the +across fork round the spring to the -across fork.
        const auto& route = g.raisedRoute();
        const double r = g.design().routeOffset();
        out.push_back({ford.x + g.acrossX() * r * sign, ford.y + g.acrossY() * r * sign});
        const size_t n = route.size();
        for (size_t k = 4; k + 1 < n; k += 4)
            out.push_back(fromBank ? route[k] : route[n - 1 - k]);
        out.push_back({ford.x - g.acrossX() * r * sign, ford.y - g.acrossY() * r * sign});
    }
    out.push_back(approachEnd(s, d, 1 - fromBank, lane));
    return out;
}

// ---------------------------------------------------------------------------------------------
// Clearances for BiomeRecipes, field-local: the deck and both ramps keep every solid, understory
// and ground cover off; the approaches keep solids and understory off. The footprint is reserved
// whatever the span's state, so nothing grows where a rebuilt deck will stand.

inline std::vector<biome::Override> overrides(const genfield::Field& field, const Site& s, const Design& d)
{
    const detail::Frame f = detail::frame(s);
    const genfield::Layout& l = field.layout;
    const double half = detail::cm(s.halfSpan), hw = detail::cm(s.halfWidth);
    const double footA = half + detail::cm(s.runA), footB = half + detail::cm(s.runB);
    auto local = [&](double along) {
        const stream::detail::P2 p = f.at(along, 0);
        return stream::detail::P2{p.x - l.originX, p.y - l.originY};
    };
    const auto a = local(-footA), b = local(footB), ea = local(-footA - d.approach), eb = local(footB + d.approach);
    return {
        {"BridgeSpan", a.x, a.y, b.x, b.y, hw + 60, true, true, true},
        {"BridgeApproachA", ea.x, ea.y, a.x, a.y, hw + 40, true, true, false},
        {"BridgeApproachB", b.x, b.y, eb.x, eb.y, hw + 40, true, true, false},
    };
}

// The deck and both ramps as one ground footprint, for clearance checks.
inline biome::Footprint footprint(const Site& s)
{
    const detail::Frame f = detail::frame(s);
    const double a0 = -detail::cm(s.halfSpan) - detail::cm(s.runA), a1 = detail::cm(s.halfSpan) + detail::cm(s.runB);
    const stream::detail::P2 c = f.at((a0 + a1) / 2, 0);
    return {true, c.x, c.y, 0, (a1 - a0) / 2, detail::cm(s.halfWidth), f.yaw()};
}

// ---------------------------------------------------------------------------------------------
// Tile residency: which parts are placed, given the tiles that are loaded. The adapter (or the
// offline streamer) calls load() when a tile's collision arrives, evict() when it leaves and
// refresh() when the bridge's state changes. Parts always come from the current state, so a
// reload can only ever bring back what the bridge holds now.

class Resident
{
public:
    // Loading a tile that is already loaded (the streamer re-applies a tile whose build changed)
    // replaces its parts rather than adding them again.
    void load(streaming::TileKey tile, const std::vector<Part>& all)
    {
        if (!tiles_.insert(tile).second)
            drop(tile);
        for (const Part& p : all)
            if (p.tile == tile && !placed_.emplace(p.id, p).second)
                ++duplicates_;
    }

    void evict(streaming::TileKey tile)
    {
        tiles_.erase(tile);
        drop(tile);
    }

    void refresh(const std::vector<Part>& all)
    {
        placed_.clear();
        const std::set<streaming::TileKey> tiles = tiles_;
        for (const streaming::TileKey& t : tiles)
            load(t, all);
    }

    bool loaded(streaming::TileKey tile) const { return tiles_.count(tile) != 0; }
    const std::map<uint64_t, Part>& placed() const { return placed_; }
    size_t duplicates() const { return duplicates_; }

private:
    void drop(streaming::TileKey tile)
    {
        for (auto it = placed_.begin(); it != placed_.end();)
            it = it->second.tile == tile ? placed_.erase(it) : std::next(it);
    }

    std::set<streaming::TileKey> tiles_;
    std::map<uint64_t, Part> placed_;
    size_t duplicates_ = 0;
};

// ---------------------------------------------------------------------------------------------
// The saved file, format 1:
//
//   BridgeSpan 1                          magic and format
//   version 1                             geometry version
//   seed 73                               the field seed it was made for
//   site 28300 11000 0 1000000 ...        Site::pack(), 17 integers
//   event 1 12 build rider 2              seq, tick, action, cause, actor
//   event 2 40 damage test 0
//   end 0123456789abcdef                  FNV-1a 64 of every byte before this line
//
// The same ledger always gives the same bytes. Anything that is not a complete file for this
// seed, version and site, or whose events would not replay in order, is refused whole.

namespace detail
{
inline std::string sealText(const std::string& body)
{
    char line[32];
    std::snprintf(line, sizeof line, "end %016llx\n", static_cast<unsigned long long>(fnv(body)));
    return body + line;
}
} // namespace detail

inline std::string save(const Ledger& l, uint64_t seed)
{
    std::string out = "BridgeSpan " + std::to_string(kSaveFormat) + "\nversion " + std::to_string(kVersion) + "\nseed " + std::to_string(seed) +
                      "\nsite";
    for (int64_t v : l.site().pack())
        out += " " + std::to_string(v);
    out += "\n";
    for (const Event& e : l.history())
        out += "event " + std::to_string(e.seq) + " " + std::to_string(e.tick) + " " + actionName(e.action) + " " + causeName(e.cause) + " " +
               std::to_string(e.actor) + "\n";
    return detail::sealText(out);
}

inline std::optional<Ledger> load(const std::string& text, const Site& expected, uint64_t seed, std::string* why = nullptr)
{
    auto refuse = [&](const std::string& reason) {
        if (why)
            *why = reason;
        return std::optional<Ledger>{};
    };
    const size_t end = text.rfind("end ");
    if (end == std::string::npos || (end > 0 && text[end - 1] != '\n'))
        return refuse("no end line: the file is truncated");
    unsigned long long sum = 0;
    char tail = 0;
    if (std::sscanf(text.c_str() + end, "end %16llx%c", &sum, &tail) != 2 || tail != '\n' || end + 21 != text.size())
        return refuse("malformed end line");
    const std::string body = text.substr(0, end);
    if (detail::fnv(body) != sum)
        return refuse("checksum mismatch: the file was altered or partly written");
    std::istringstream in(body);
    std::string word;
    unsigned long long format = 0, version = 0, fileSeed = 0;
    if (!(in >> word >> format) || word != "BridgeSpan")
        return refuse("not a bridge span file");
    if (format != kSaveFormat)
        return refuse("unsupported bridge file format");
    if (!(in >> word >> version) || word != "version" || !(in >> word >> fileSeed) || word != "seed")
        return refuse("missing version or seed");
    if (version != kVersion)
        return refuse("the file was made by another bridge geometry version");
    if (fileSeed != seed)
        return refuse("the file belongs to another field seed");
    if (!(in >> word) || word != "site")
        return refuse("missing site");
    std::array<int64_t, Site::kValues> values{};
    for (int64_t& v : values)
        if (!(in >> v))
            return refuse("malformed site");
    const std::optional<Site> site = unpack(values.data(), values.size());
    if (!site)
        return refuse("malformed site");
    if (!(*site == expected))
        return refuse("the saved site no longer matches the channel");
    std::vector<Event> events;
    while (in >> word)
    {
        Event e;
        std::string action, cause;
        unsigned long long seq = 0, tick = 0, actor = 0;
        if (word != "event" || !(in >> seq >> tick >> action >> cause >> actor) || actor > 0xFFFFFFFFull)
            return refuse("malformed event line");
        e.seq = seq, e.tick = tick, e.actor = uint32_t(actor);
        if (action == "build")
            e.action = Action::Build;
        else if (action == "damage")
            e.action = Action::Damage;
        else
            return refuse("unknown action '" + action + "'");
        bool known = false;
        for (uint8_t c = 0; c <= uint8_t(Cause::Storm); ++c)
            if (cause == causeName(Cause(c)))
                e.cause = Cause(c), known = true;
        if (!known)
            return refuse("unknown cause '" + cause + "'");
        events.push_back(e);
    }
    std::string reason;
    std::optional<Ledger> l = Ledger::replay(*site, events, &reason);
    if (!l)
        return refuse(reason);
    return l;
}

// Writes `text` to `path` through `path`.tmp and a rename, so a crash leaves the old file or the
// new one, never half of either. The engine adapter does the same with Unreal's file API.
inline bool writeAtomic(const std::string& path, const std::string& text)
{
    const std::string temp = path + ".tmp";
    std::FILE* f = std::fopen(temp.c_str(), "wb");
    if (!f)
        return false;
    const bool written = std::fwrite(text.data(), 1, text.size(), f) == text.size() && std::fflush(f) == 0;
    if (std::fclose(f) != 0 || !written)
        return false;
    return std::rename(temp.c_str(), path.c_str()) == 0;
}

inline std::optional<std::string> readFile(const std::string& path)
{
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return std::nullopt;
    std::string out;
    char buffer[4096];
    for (size_t n; (n = std::fread(buffer, 1, sizeof buffer, f)) > 0;)
        out.append(buffer, n);
    std::fclose(f);
    return out;
}

} // namespace bridgespan

GENFIELD_EXACT_END
