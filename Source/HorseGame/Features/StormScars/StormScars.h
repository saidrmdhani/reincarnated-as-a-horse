#pragma once
// StormScars: what floods, droughts, surges, lightning, gales, tornadoes, fires and landslides leave
// behind, and how the land recovers (P0 session 05, #43). Plain C++20 on top of Field.h and
// StreamFord.h, so Tools/StormScars runs it offline. See Tools/StormScars/README.md.
//
// Ledger    The server's ordered record of hazards: each accepted event gets the next sequence
//           number and the ledger's hour. Only simulated hazards enter it (the planet, a scenario
//           or a test event). Riders' edits (bridge builds, grazing) stay in their own slices'
//           ledgers, and cosmetic weather (Weather presets) never writes here.
// Clock     Whole hours. A hazard rises, peaks, recedes, leaves a scar and heals on fixed
//           timings per kind. Everything persistent is a pure function of (terrain, ledger, hour),
//           so every peer derives the same scars and collision from the replicated ledger.
// Units     Centimetres on Unreal world axes. Event positions are stored in whole millimetres,
//           headings in millidegrees and intensities in thousandths, so files and replication
//           round-trip exactly.
// Effects   Live pieces (a fire front, a funnel, a lightning fork) also take the hour's fraction.
//           They never collide and are never digested; a late joiner sees the current state of an
//           ongoing hazard but no one-shot effect from before it joined.
#include "Features/GenerationField/Field.h"
#include "Features/StreamFord/StreamFord.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

GENFIELD_EXACT_BEGIN

namespace stormscars
{

inline constexpr uint32_t kVersion = 1;
inline constexpr uint32_t kSaveFormat = 1;
inline constexpr uint32_t kLayer = genfield::layerId("StormScars");
inline constexpr size_t kMaxEvents = 192;      // About 9 KB replicated; a late joiner gets it in one update.
inline constexpr uint32_t kMaxHour = 1u << 20; // Over a century of hours.
inline constexpr double kFloodRise = stream::kFloodMax; // A flood stays inside the banks, so the raised route stays dry.
inline constexpr double kDroughtDrop = 50;              // Deeper than the ford (22 cm) and most of the channel (45 cm).
inline constexpr uint32_t kBridgeUntouched = 0xffffffffu; // An event that did not take the bridge.
inline constexpr double kMaxRadius = 5000;                  // cm: the largest radius a ledger accepts.

enum class Hazard : uint8_t { Flood, Drought, Surge, Lightning, Gale, Tornado, Fire, Landslide, Count };
enum class Variant : uint8_t { Plain, Tsunami, Hurricane, Quake, Avalanche, Eruption, Count };
enum class Origin : uint8_t { Planet, Scenario, Test, Count };

inline const char* hazardName(Hazard h)
{
    static const char* const names[] = {"flood", "drought", "surge", "lightning", "gale", "tornado", "fire", "landslide"};
    return h < Hazard::Count ? names[size_t(h)] : "unknown";
}
inline const char* variantName(Variant v)
{
    static const char* const names[] = {"plain", "tsunami", "hurricane", "quake", "avalanche", "eruption"};
    return v < Variant::Count ? names[size_t(v)] : "unknown";
}
inline const char* originName(Origin o)
{
    static const char* const names[] = {"planet", "scenario", "test"};
    return o < Origin::Count ? names[size_t(o)] : "unknown";
}
inline std::optional<Hazard> hazardFrom(std::string_view name)
{
    for (uint8_t k = 0; k < uint8_t(Hazard::Count); ++k)
        if (name == hazardName(Hazard(k)))
            return Hazard(k);
    return std::nullopt;
}

namespace detail
{
using stream::detail::Line;
using stream::detail::P2;
using genfield::detail::clamp01;
using genfield::detail::lerp;
using genfield::detail::smoothstep;

inline int64_t mm(double cm) { return static_cast<int64_t>(std::llround(cm * 10)); }
inline double cm(int64_t mm) { return static_cast<double>(mm) / 10; }
inline double rad(double deg) { return deg * genfield::dm::kPi / 180; }
inline double deg(double r) { return r * 180 / genfield::dm::kPi; }
inline double wrap(double d)
{
    d = std::fmod(d, 360.0);
    if (d > 180)
        d -= 360;
    if (d <= -180)
        d += 360;
    return d;
}
inline uint64_t fnv(const std::string& text)
{
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : text)
        h = (h ^ c) * 1099511628211ull;
    return h;
}
inline uint64_t hash(uint64_t a, uint64_t b = 0, uint64_t c = 0, uint64_t d = 0)
{
    return genfield::mix(genfield::mix(genfield::mix(genfield::mix(a ^ kLayer) ^ b) ^ c) ^ d);
}
inline double unitOf(uint64_t h) { return genfield::unit(h); }
} // namespace detail

// ---------------------------------------------------------------------------------------------
// Events and the ledger

struct Event
{
    uint32_t seq = 0, hour = 0;
    Hazard kind = Hazard::Flood;
    Variant variant = Variant::Plain;
    Origin origin = Origin::Test;
    int64_t x = 0, y = 0, radius = 0; // mm.
    int32_t heading = 0;              // Millidegrees, 0 to 359999: wind, flow, travel or downhill.
    int32_t intensity = 500;          // Thousandths.
    int32_t planetStep = -1, planetCell = -1;
    // Effects decided once, at the hazard's peak, so a reload or a rebuild never re-applies them.
    uint32_t bridgeSeq = 0;  // 0 undecided, kBridgeUntouched, or the BridgeSpan damage's sequence number.
    bool vegetation = false; // The living surface has its disturbance.

    double cx() const { return detail::cm(x); }
    double cy() const { return detail::cm(y); }
    double r() const { return detail::cm(radius); }
    double headingDeg() const { return heading / 1000.0; }
    double power() const { return intensity / 1000.0; }
    double hx() const { return genfield::dm::cos(detail::rad(headingDeg())); }
    double hy() const { return genfield::dm::sin(detail::rad(headingDeg())); }
    bool operator==(const Event&) const = default;
};

// Quantizes a proposal to the stored units.
inline Event makeEvent(Hazard kind, double x, double y, double radius, double headingDeg, double intensity, Variant v = Variant::Plain,
                       Origin o = Origin::Test)
{
    Event e;
    e.kind = kind, e.variant = v, e.origin = o;
    e.x = detail::mm(x), e.y = detail::mm(y), e.radius = detail::mm(radius);
    double h = std::fmod(headingDeg, 360.0);
    if (h < 0)
        h += 360;
    e.heading = static_cast<int32_t>(std::llround(h * 1000)) % 360000;
    e.intensity = static_cast<int32_t>(std::llround(std::clamp(intensity, 0.0, 1.0) * 1000));
    return e;
}

enum class Verdict : uint8_t { Accepted, Malformed, OutsideField, AlreadyActive, Full };
inline const char* verdictName(Verdict v)
{
    static const char* const names[] = {"accepted", "malformed", "outside the field", "already active here", "the ledger is full"};
    return size_t(v) < 5 ? names[size_t(v)] : "unknown";
}

// Phase timings in hours: rising, peak, receding and scar, each after the last.
struct Timing
{
    double rise = 1, peak = 1, recede = 1, scar = 100;
    double riseEnd() const { return rise; }
    double peakEnd() const { return rise + peak; }
    double recedeEnd() const { return rise + peak + recede; }
    double end() const { return rise + peak + recede + scar; }
};
inline Timing timing(Hazard h)
{
    switch (h)
    {
    case Hazard::Flood: return {2, 4, 6, 150};
    case Hazard::Drought: return {24, 72, 24, 120};
    case Hazard::Surge: return {1, 3, 4, 110};
    case Hazard::Lightning: return {1, 0, 0, 200};
    case Hazard::Gale: return {2, 4, 2, 300};
    case Hazard::Tornado: return {1, 0, 1, 240};
    case Hazard::Fire: return {3, 6, 3, 400};
    case Hazard::Landslide: return {1, 0, 1, 1000};
    default: return {};
    }
}

enum class Phase : uint8_t { Pending, Rising, Peak, Receding, Scar, Healed };
inline const char* phaseName(Phase p)
{
    static const char* const names[] = {"pending", "rising", "peak", "receding", "scar", "healed"};
    return size_t(p) < 6 ? names[size_t(p)] : "unknown";
}

struct Moment
{
    Phase phase = Phase::Pending;
    double age = 0;      // Hours since the event.
    double level = 0;    // How much of the hazard is present: 0 to 1 (water rise, front reach).
    double danger = 0;   // 0 to 1: rising and peak are dangerous, receding fades.
    double evidence = 0; // 1 until the scar starts, then fades to 0 as it heals.
    double scar = 0;     // 0 to 1 through the scar phase.
};

inline Moment momentAt(const Event& e, double hour)
{
    Moment m;
    if (hour < e.hour)
        return m;
    const Timing t = timing(e.kind);
    m.age = hour - e.hour;
    if (m.age < t.riseEnd())
        m.phase = Phase::Rising, m.level = t.rise > 0 ? m.age / t.rise : 1, m.danger = 0.4 + 0.6 * m.level, m.evidence = 1;
    else if (m.age < t.peakEnd())
        m.phase = Phase::Peak, m.level = 1, m.danger = 1, m.evidence = 1;
    else if (m.age < t.recedeEnd())
    {
        const double f = t.recede > 0 ? (m.age - t.peakEnd()) / t.recede : 1;
        m.phase = Phase::Receding, m.level = 1 - f, m.danger = 1 - f, m.evidence = 1;
    }
    else if (m.age < t.end())
    {
        m.phase = Phase::Scar, m.scar = (m.age - t.recedeEnd()) / t.scar, m.evidence = 1 - m.scar;
    }
    else
        m.phase = Phase::Healed, m.scar = 1;
    return m;
}

// A hazard's centre on the field, with a metre of margin.
inline bool insideField(const Event& e, const genfield::Layout& layout)
{
    const double w = layout.patchesX * layout.patchSize, d = layout.patchesY * layout.patchSize;
    const double u = e.cx() - layout.originX, v = e.cy() - layout.originY;
    return u >= -100 && u <= w + 100 && v >= -100 && v <= d + 100;
}

class Ledger
{
public:
    uint64_t seed = 73;
    uint32_t hour = 0;
    std::vector<Event> events;

    // A proposal at the current hour. `layout` bounds where an event may centre.
    Verdict propose(Event e, const genfield::Layout& layout)
    {
        if (e.kind >= Hazard::Count || e.variant >= Variant::Count || e.origin >= Origin::Count || e.radius < 500 || e.radius > 50000 ||
            e.heading < 0 || e.heading >= 360000 || e.intensity < 0 || e.intensity > 1000)
            return Verdict::Malformed;
        if (!insideField(e, layout))
            return Verdict::OutsideField;
        for (const Event& o : events)
            if (o.kind == e.kind && momentAt(o, hour).danger > 0 &&
                genfield::dm::hypot(o.cx() - e.cx(), o.cy() - e.cy()) < std::max(o.r(), e.r()))
                return Verdict::AlreadyActive;
        if (events.size() >= kMaxEvents)
            return Verdict::Full;
        e.seq = events.empty() ? 1 : events.back().seq + 1;
        e.hour = hour;
        e.bridgeSeq = 0, e.vegetation = false;
        events.push_back(e);
        return Verdict::Accepted;
    }

    std::string advance(uint32_t hours)
    {
        if (hours > kMaxHour || hour + hours > kMaxHour)
            return "the ledger holds at most " + std::to_string(kMaxHour) + " hours";
        hour += hours;
        return {};
    }

    Event* find(uint32_t seq)
    {
        for (Event& e : events)
            if (e.seq == seq)
                return &e;
        return nullptr;
    }

    uint64_t digest() const
    {
        uint64_t h = detail::hash(seed, hour, kVersion);
        for (const Event& e : events)
            for (uint64_t v : {uint64_t(e.seq), uint64_t(e.hour), uint64_t(e.kind), uint64_t(e.variant), uint64_t(e.origin), uint64_t(e.x),
                               uint64_t(e.y), uint64_t(e.radius), uint64_t(e.heading), uint64_t(e.intensity), uint64_t(uint32_t(e.planetStep)),
                               uint64_t(uint32_t(e.planetCell)), uint64_t(e.bridgeSeq), uint64_t(e.vegetation)})
                h = genfield::mix(h ^ v);
        return h;
    }

    // Checks a whole received or loaded ledger: sequence numbers rise by one, hours never go back
    // and never pass the ledger's hour, and every field is in range.
    std::string validate() const
    {
        if (hour > kMaxHour)
            return "hour out of range";
        if (events.size() > kMaxEvents)
            return "too many events";
        uint32_t last = 0, lastHour = 0;
        for (const Event& e : events)
        {
            if (e.seq != last + 1 || e.hour < lastHour || e.hour > hour)
                return "event " + std::to_string(e.seq) + " is out of order";
            if (e.kind >= Hazard::Count || e.variant >= Variant::Count || e.origin >= Origin::Count || e.radius < 500 || e.radius > 50000 ||
                e.heading < 0 || e.heading >= 360000 || e.intensity < 0 || e.intensity > 1000)
                return "event " + std::to_string(e.seq) + " is malformed";
            last = e.seq, lastHour = e.hour;
        }
        return {};
    }
    bool operator==(const Ledger&) const = default;
};

// ---------------------------------------------------------------------------------------------
// Saved file: "StormScars 1", version, seed, hour, one line per event, then the FNV-1a 64 of every
// byte before "end". Refused whole if anything is wrong.

inline std::string save(const Ledger& l)
{
    std::string out = "StormScars " + std::to_string(kSaveFormat) + "\nversion " + std::to_string(kVersion) + "\nseed " +
                      std::to_string(l.seed) + "\nhour " + std::to_string(l.hour) + "\n";
    char line[256];
    for (const Event& e : l.events)
    {
        std::snprintf(line, sizeof line, "event %u %u %s %s %s %lld %lld %lld %d %d %d %d %u %d\n", e.seq, e.hour, hazardName(e.kind),
                      variantName(e.variant), originName(e.origin), static_cast<long long>(e.x), static_cast<long long>(e.y),
                      static_cast<long long>(e.radius), e.heading, e.intensity, e.planetStep, e.planetCell, e.bridgeSeq, e.vegetation ? 1 : 0);
        out += line;
    }
    std::snprintf(line, sizeof line, "end %016llx\n", static_cast<unsigned long long>(detail::fnv(out)));
    return out + line;
}

inline std::optional<Ledger> load(const std::string& text, uint64_t seed, std::string* why = nullptr)
{
    auto refuse = [&](const std::string& reason) {
        if (why)
            *why = reason;
        return std::optional<Ledger>{};
    };
    const size_t end = text.rfind("end ");
    if (end == std::string::npos || (end > 0 && text[end - 1] != '\n'))
        return refuse("no end line: the file is truncated");
    const std::string body = text.substr(0, end);
    unsigned long long sum = 0;
    if (std::sscanf(text.c_str() + end, "end %16llx", &sum) != 1 || detail::fnv(body) != sum)
        return refuse("checksum mismatch: the file was altered or cut short");
    std::istringstream in(body);
    std::string word;
    uint32_t format = 0, version = 0;
    Ledger l;
    if (!(in >> word >> format) || word != "StormScars" || format != kSaveFormat)
        return refuse("not a StormScars file of format " + std::to_string(kSaveFormat));
    if (!(in >> word >> version) || word != "version" || version != kVersion)
        return refuse("made for another StormScars version");
    if (!(in >> word >> l.seed) || word != "seed" || l.seed != seed)
        return refuse("made for another seed");
    if (!(in >> word >> l.hour) || word != "hour")
        return refuse("no hour");
    while (in >> word)
    {
        if (word != "event")
            return refuse("unknown line '" + word + "'");
        Event e;
        std::string kind, variant, origin;
        long long x = 0, y = 0, radius = 0;
        int vegetation = 0;
        if (!(in >> e.seq >> e.hour >> kind >> variant >> origin >> x >> y >> radius >> e.heading >> e.intensity >> e.planetStep >> e.planetCell >>
              e.bridgeSeq >> vegetation))
            return refuse("a malformed event line");
        const std::optional<Hazard> k = hazardFrom(kind);
        e.variant = Variant::Count, e.origin = Origin::Count;
        for (uint8_t v = 0; v < uint8_t(Variant::Count); ++v)
            if (variant == variantName(Variant(v)))
                e.variant = Variant(v);
        for (uint8_t o = 0; o < uint8_t(Origin::Count); ++o)
            if (origin == originName(Origin(o)))
                e.origin = Origin(o);
        if (!k)
            return refuse("unknown hazard '" + kind + "'");
        e.kind = *k, e.x = x, e.y = y, e.radius = radius, e.vegetation = vegetation != 0;
        l.events.push_back(e);
    }
    if (const std::string bad = l.validate(); !bad.empty())
        return refuse(bad);
    return l;
}

// ---------------------------------------------------------------------------------------------
// Terrain: what the hazards read, behind narrow seams so sibling slices can plug in.

// An oriented rectangle that physical scars never enter: a bridge's deck, ramps and approaches.
struct Keep
{
    double cx = 0, cy = 0, yaw = 0, halfLength = 0, halfWidth = 0;
    bool contains(double x, double y, double margin = 0) const
    {
        const double c = genfield::dm::cos(detail::rad(yaw)), s = genfield::dm::sin(detail::rad(yaw));
        const double a = (x - cx) * c + (y - cy) * s, b = -(x - cx) * s + (y - cy) * c;
        return std::abs(a) <= halfLength + margin && std::abs(b) <= halfWidth + margin;
    }
};

// The bridge as BridgeSpan reports it (the adapter fills it through ABridgeSpanActor's public
// interface). The H11 kit only shows for the damage BridgeSpan currently holds.
struct BridgeView
{
    bool present = false;
    double cx = 0, cy = 0, ax = 1, ay = 0; // Centre and unit axis from bank A to bank B.
    double halfSpan = 0, halfWidth = 0, deckTop = 0;
    bool standing = false;
    uint64_t debrisSeq = 0; // BridgeSpan's damage whose debris lies on the banks, or 0.
    uint32_t generation = 0;
};

struct Terrain
{
    const genfield::Field* field = nullptr;
    const stream::Ground* stream = nullptr; // Optional: the carved stream with its ford and raised route.
    BridgeView bridge;
    std::vector<Keep> keep;
    // routes[0] is the main trail. routes[1], when present, is the raised route: always kept clear,
    // the way to safety above any flood.
    std::vector<detail::Line> routes;
    detail::Line channel; // The stream's centre line, when there is a stream.

    double ground(double x, double y) const { return genfield::surfaceHeight(*field, x, y); }
    genfield::Sample at(double x, double y) const { return genfield::sample(*field, x, y); }
    bool inside(double x, double y, double margin = 0) const
    {
        const genfield::Layout& l = field->layout;
        return x >= l.originX + margin && y >= l.originY + margin && x <= l.originX + l.patchesX * l.patchSize - margin &&
               y <= l.originY + l.patchesY * l.patchSize - margin;
    }
    bool kept(double x, double y, double margin) const
    {
        for (const Keep& k : keep)
            if (k.contains(x, y, margin))
                return true;
        return false;
    }
    // Design water at a point: StreamFord's depth near the channel (negative on the banks), or -1e9
    // away from it and without a stream.
    double designDepth(double x, double y) const
    {
        if (!stream || channelDistance(x, y) > stream->design().halfWidth + 450)
            return -1e9;
        const stream::Water w = stream->water(x, y);
        return w.wet ? w.depth : std::min(w.depth, -0.5);
    }
    double channelDistance(double x, double y) const
    {
        if (!stream)
            return 1e9;
        return channel.nearest(x, y).distance;
    }
};

inline Terrain terrainFor(const genfield::Field& f, const stream::Ground* s)
{
    Terrain t;
    t.field = &f, t.stream = s;
    detail::Line main, raised;
    if (s)
    {
        main.p = s->mainTrail(), raised.p = s->raisedRoute();
        main.finish(), raised.finish();
        t.routes = {main, raised};
        t.channel.p = s->centreLine();
        t.channel.finish();
    }
    else
    {
        const genfield::Layout& l = f.layout;
        const double w = l.patchesX * l.patchSize;
        for (int i = 0; i <= 40; ++i)
        {
            const double u = w * i / 40;
            main.p.push_back({l.originX + u, l.originY + genfield::detail::pathCentre(l, u)});
        }
        main.finish();
        t.routes = {main};
    }
    return t;
}

// The keep-clear rectangle for a bridge: deck and both ramps plus their approaches.
inline Keep keepFor(const BridgeView& b, double runA, double runB, double approach)
{
    Keep k;
    const double a0 = -b.halfSpan - runA - approach, a1 = b.halfSpan + runB + approach, mid = (a0 + a1) / 2;
    k.cx = b.cx + b.ax * mid, k.cy = b.cy + b.ay * mid;
    k.yaw = detail::deg(genfield::dm::atan2(b.ay, b.ax));
    k.halfLength = (a1 - a0) / 2, k.halfWidth = b.halfWidth + 60;
    return k;
}

// ---------------------------------------------------------------------------------------------
// Water: floods raise the stream, droughts lower it, surges inundate from the field's edge.

// The stream-wide offset of the water level now, cm.
inline double streamOffset(const Ledger& l, double hour)
{
    double rise = 0, drop = 0;
    for (const Event& e : l.events)
    {
        if (e.kind != Hazard::Flood && e.kind != Hazard::Drought)
            continue;
        const Moment m = momentAt(e, hour);
        if (e.kind == Hazard::Flood)
            rise = std::max(rise, kFloodRise * e.power() * m.level);
        else
            drop = std::max(drop, kDroughtDrop * e.power() * m.level);
    }
    return std::clamp(rise - drop, -kDroughtDrop, kFloodRise);
}

// A surge's crest above the ground at its centre.
inline double surgeCrest(const Event& e) { return (60 + 100 * e.power()) * (e.variant == Variant::Tsunami ? 1.4 : 1.0); }

struct Wet
{
    bool wet = false;
    double level = 0, depth = -1e9; // Depth stays -1e9 outside the hazard's reach.
    Hazard by = Hazard::Count;
};

// Hazard water at a point at `level` of the event (0-1). Surge: an inland front along the heading.
inline Wet surgeWater(const Terrain& t, const Event& e, double level, double x, double y)
{
    Wet w;
    if (level <= 0)
        return w;
    const double dx = x - e.cx(), dy = y - e.cy();
    const double inland = dx * e.hx() + dy * e.hy(), lateral = std::abs(-dx * e.hy() + dy * e.hx());
    const double reach = 2 * e.r() * level;
    if (inland < -400 || inland > reach || lateral > e.r())
        return w;
    w.level = t.ground(e.cx(), e.cy()) + surgeCrest(e) * level;
    w.depth = w.level - t.ground(x, y);
    w.wet = w.depth > 0, w.by = Hazard::Surge;
    return w;
}

// Flood water away from a stream: the lowest ground within the radius fills.
inline Wet basinWater(const Terrain& t, const Event& e, double level, double x, double y)
{
    Wet w;
    if (level <= 0 || genfield::dm::hypot(x - e.cx(), y - e.cy()) > e.r())
        return w;
    w.level = t.ground(e.cx(), e.cy()) + (20 + 40 * e.power()) * level;
    w.depth = w.level - t.ground(x, y);
    w.wet = w.depth > 0, w.by = Hazard::Flood;
    return w;
}

// The deepest hazard water at a point, from every event, at a (fractional) hour. Stream water at
// its design level is not counted: only what a hazard added.
inline Wet hazardWater(const Terrain& t, const Ledger& l, double hour, double x, double y)
{
    Wet best;
    auto take = [&](const Wet& w) {
        if (w.wet && w.depth > best.depth)
            best = w;
    };
    if (t.stream)
    {
        const double off = streamOffset(l, hour);
        if (off > 0 && t.channelDistance(x, y) < 1000)
        {
            const stream::Water sw = t.stream->water(x, y);
            Wet w;
            w.level = sw.level + off, w.depth = w.level - t.ground(x, y), w.by = Hazard::Flood;
            w.wet = w.depth > 0;
            take(w);
        }
    }
    for (const Event& e : l.events)
    {
        const Moment m = momentAt(e, hour);
        if (m.level <= 0)
            continue;
        if (e.kind == Hazard::Surge)
            take(surgeWater(t, e, m.level, x, y));
        else if (e.kind == Hazard::Flood && !t.stream)
            take(basinWater(t, e, m.level, x, y));
    }
    return best;
}

// ---------------------------------------------------------------------------------------------
// Pieces: the evidence on the ground and the live effects.

enum class Mark : uint8_t
{
    FloodWater, FloodEdge, DebrisLine, SiltStain,          // H01
    ExposedBed, Waterline, DustPlume, DryTuft,              // H02
    SurgeWater, SurgeFront, Wrack, WetGround,               // H03
    LightningFork, StrikeScar, Splinter,                    // H04
    DrivenSpray, BentCanopy, BrokenBranch,                  // H05
    Funnel, DustSpiral, TrackScar,                          // H06
    FireFront, Smoke, Ember, Ash, Scorch, PioneerGrass,     // H07, B20
    Blowdown, RootPlate,                                    // Fallen timber: physical trunk across a trail.
    Scree, RollingRock, SlideScar, Fracture,                // B20 landslide; quake and eruption.
    BrokenDeckEnd, SnappedPost, CharredTimber,              // H11
    Count
};
inline const char* markName(Mark m)
{
    static const char* const names[] = {"FloodWater", "FloodEdge", "DebrisLine", "SiltStain", "ExposedBed", "Waterline", "DustPlume", "DryTuft",
                                        "SurgeWater", "SurgeFront", "Wrack", "WetGround", "LightningFork", "StrikeScar", "Splinter",
                                        "DrivenSpray", "BentCanopy", "BrokenBranch", "Funnel", "DustSpiral", "TrackScar", "FireFront", "Smoke",
                                        "Ember", "Ash", "Scorch", "PioneerGrass", "Blowdown", "RootPlate", "Scree", "RollingRock", "SlideScar",
                                        "Fracture", "BrokenDeckEnd", "SnappedPost", "CharredTimber"};
    return m < Mark::Count ? names[size_t(m)] : "Unknown";
}
inline bool isPhysical(Mark m) { return m == Mark::Blowdown || m == Mark::Scree; }

enum class Shape : uint8_t { Cube, Cylinder, Cone, Sphere, Count };

// Broad diorama colours; the adapter maps each to a material colour.
enum Tint : uint8_t
{
    Water, Foam, Silt, Driftwood, CrackedMud, Dust, Kelp, WetEarth, Bolt, Burnt, AshGrey, EmberGlow, Flame, SmokeGrey, Spray, Bark, Charred,
    Fresh, Earth, Rock, Storm, Straw, TintCount
};

struct Box
{
    double x = 0, y = 0, z = 0;
    double hx = 50, hy = 50, hz = 50; // Half extents, cm.
    double yaw = 0, pitch = 0, roll = 0;
    bool operator==(const Box&) const = default;
};

// The box in whole millimetres and millidegrees: part of a collider's name, so a piece whose box
// changes (the bridge's keep arrives, say) gets a new component instead of a stale one.
inline uint64_t boxKey(const Box& b)
{
    uint64_t h = 0x5354524d53434152ull;
    for (double v : {b.x, b.y, b.z, b.hx, b.hy, b.hz, b.yaw, b.pitch, b.roll})
        h = genfield::mix(h ^ uint64_t(std::llround(v * 10)));
    return h;
}

struct Piece
{
    uint64_t id = 0;
    Mark mark = Mark::Ash;
    uint32_t event = 0; // The ledger event it belongs to.
    Shape shape = Shape::Cube;
    Box box;
    uint8_t tint = AshGrey;
    bool physical = false;
    bool operator==(const Piece&) const = default;
};

namespace detail
{
// Appends pieces; every id is a pure function of the event and the piece's own index.
struct Out
{
    std::vector<Piece>& list;
    const Event* e = nullptr;
    uint64_t nextIndex[size_t(Mark::Count)] = {};
    Piece& add(Mark m, Shape s, const Box& b, uint8_t tint)
    {
        Piece p;
        p.mark = m, p.shape = s, p.box = b, p.tint = tint, p.physical = isPhysical(m);
        p.event = e ? e->seq : 0;
        p.id = hash(e ? e->seq : 0, uint64_t(m) << 32 | (e ? uint64_t(e->kind) : 0xff), nextIndex[size_t(m)]++, kVersion);
        list.push_back(p);
        return list.back();
    }
};

inline Box flat(const Terrain& t, double x, double y, double half, double lift, double thick = 0.6)
{
    Box b;
    b.x = x, b.y = y, b.z = t.ground(x, y) + lift, b.hx = half, b.hy = half, b.hz = thick;
    return b;
}

// Grid points within a disc, on a lattice of `step` aligned to the field, so neighbouring events
// share points and every peer visits them in the same order.
template <class F> void disc(const Terrain& t, double cx, double cy, double r, double step, F&& visit)
{
    const genfield::Layout& l = t.field->layout;
    const auto i0 = static_cast<int64_t>(std::floor((cx - r - l.originX) / step)), i1 = static_cast<int64_t>(std::ceil((cx + r - l.originX) / step));
    const auto j0 = static_cast<int64_t>(std::floor((cy - r - l.originY) / step)), j1 = static_cast<int64_t>(std::ceil((cy + r - l.originY) / step));
    for (int64_t j = j0; j <= j1; ++j)
        for (int64_t i = i0; i <= i1; ++i)
        {
            const double x = l.originX + (double(i) + 0.5) * step, y = l.originY + (double(j) + 0.5) * step;
            if (genfield::dm::hypot(x - cx, y - cy) <= r && t.inside(x, y, 20))
                visit(x, y, uint64_t(i) * 0x9E3779B1ull ^ uint64_t(j));
        }
}

// How much there is to burn, 0 to 1: dry, vegetated ground. Trails, keep-outs, water and its wet
// banks have none, so a fire stops at the stream.
inline double fuelAt(const Terrain& t, double x, double y)
{
    const genfield::Sample s = t.at(x, y);
    if (s.path >= 0.6 || s.exclusion >= 0.5 || t.designDepth(x, y) > -8 || s.wetness >= 0.95)
        return 0;
    return clamp01((0.95 - s.wetness) / 0.3) * (1 - s.path);
}
// Whether a cell burns: its own draw against its fuel, so burns are patchy where it is damp.
inline bool fuel(const Terrain& t, double x, double y, uint64_t cell = 0)
{
    const double f = fuelAt(t, x, y);
    return f > 0 && unitOf(hash(cell, 0xF0E1ull)) < f;
}

inline double routeYaw(const Terrain& t, double x, double y)
{
    const Line& main = t.routes[0];
    const auto n = main.nearest(x, y);
    const P2 a = main.p[n.segment], b = main.p[std::min(n.segment + 1, main.p.size() - 1)];
    return deg(genfield::dm::atan2(b.y - a.y, b.x - a.x));
}

// Where a trunk can lie across the main trail within `reach` of a point: never in a keep-clear
// rectangle, near the raised route or in the water. Nothing if no such place.
inline constexpr double kTrunkHalf = 230; // A fallen trunk's half length; it lies 18 cm in radius.

template <class Pred> std::optional<P2> acrossTrail(const Terrain& t, double cx, double cy, double reach, Pred&& allowed)
{
    if (t.routes.empty())
        return std::nullopt;
    const Line& main = t.routes[0];
    std::optional<P2> best;
    double bestD = reach;
    for (size_t i = 0; i + 1 < main.p.size(); ++i)
    {
        const double len = genfield::dm::hypot(main.p[i + 1].x - main.p[i].x, main.p[i + 1].y - main.p[i].y);
        const int n = std::max(1, int(len / 50));
        for (int k = 0; k <= n; ++k)
        {
            const P2 q{lerp(main.p[i].x, main.p[i + 1].x, double(k) / n), lerp(main.p[i].y, main.p[i + 1].y, double(k) / n)};
            const double d = genfield::dm::hypot(q.x - cx, q.y - cy);
            if (d >= bestD || !allowed(q) || !t.inside(q.x, q.y, 300) || t.designDepth(q.x, q.y) > -15 || t.channelDistance(q.x, q.y) < 420)
                continue;
            // The trunk lies across the trail, slid along its own length (still across the trail) until
            // both ends and the middle are clear of keep-clear ground, the raised route and the water.
            const double yaw = rad(routeYaw(t, q.x, q.y) + 90), ux = genfield::dm::cos(yaw), uy = genfield::dm::sin(yaw);
            for (double shift : {0.0, -110.0, 110.0, -170.0, 170.0, -200.0, 200.0})
            {
                bool clear = true;
                for (double s : {-kTrunkHalf, 0.0, kTrunkHalf})
                {
                    const double px = q.x + ux * (shift + s), py = q.y + uy * (shift + s);
                    clear &= !t.kept(px, py, 40) && t.inside(px, py, 100) && t.designDepth(px, py) < -15;
                    for (size_t r = 1; r < t.routes.size(); ++r)
                        clear &= t.routes[r].nearest(px, py).distance > 120;
                }
                if (clear)
                {
                    best = P2{q.x + ux * shift, q.y + uy * shift}, bestD = d;
                    break;
                }
            }
        }
    }
    return best;
}

// A fallen trunk across the main trail near a point, and its root plate. Physical until the trunk
// has rotted (80% through the scar).
inline void blowdown(const Terrain& t, const Event& e, const Moment& m, Out& out, double reach)
{
    if (m.phase < Phase::Peak || m.scar > 0.8)
        return;
    // A tornado drops it on its track; a gale anywhere in its strongest gusts.
    const std::optional<P2> at = acrossTrail(t, e.cx(), e.cy(), reach, [&](const P2& q) {
        const double dx = q.x - e.cx(), dy = q.y - e.cy();
        return e.kind != Hazard::Tornado || std::abs(-dx * e.hy() + dy * e.hx()) < 250;
    });
    if (!at)
        return;
    const double twist = 20 * (2 * unitOf(hash(e.seq, 0xB10Dull)) - 1);
    const double yaw = routeYaw(t, at->x, at->y) + 90 + twist;
    Box trunk;
    trunk.x = at->x, trunk.y = at->y, trunk.hy = 18, trunk.hz = 18, trunk.yaw = yaw;
    // Resting on the higher of its two ends' ground, so it never floats inside a slope.
    trunk.hx = kTrunkHalf;
    const double c = genfield::dm::cos(rad(yaw)), s = genfield::dm::sin(rad(yaw));
    trunk.z = std::max({t.ground(at->x, at->y), t.ground(at->x + c * kTrunkHalf, at->y + s * kTrunkHalf), t.ground(at->x - c * kTrunkHalf, at->y - s * kTrunkHalf)}) + 14;
    out.add(Mark::Blowdown, Shape::Cube, trunk, m.scar > 0.5 ? Driftwood : Bark);
    Box root = flat(t, at->x + c * (kTrunkHalf + 10), at->y + s * (kTrunkHalf + 10), 45, 40, 45);
    root.hx = 18, root.yaw = yaw;
    out.add(Mark::RootPlate, Shape::Cylinder, root, Earth);
}
} // namespace detail

// Evidence and collision at a whole hour: identical on every peer for the same terrain and ledger.
inline std::vector<Piece> scars(const Terrain& t, const Ledger& l, uint32_t hour)
{
    using namespace detail;
    std::vector<Piece> list;
    const double h = hour;
    const double off = streamOffset(l, h);
    for (const Event& e : l.events)
    {
        const Moment m = momentAt(e, h);
        if (m.phase == Phase::Pending || m.phase == Phase::Healed)
            continue;
        Out out{list, &e};
        auto shown = [&](uint64_t salt) { return unitOf(hash(e.seq, salt, 0x5ca7ull)) < m.evidence; };
        switch (e.kind)
        {
        case Hazard::Flood:
        {
            const double peakRise = t.stream ? kFloodRise * e.power() : 20 + 40 * e.power();
            disc(t, e.cx(), e.cy(), e.r(), 100, [&](double x, double y, uint64_t cell) {
                const double design = t.stream ? t.designDepth(x, y) : -1e9;
                if (t.stream && t.channelDistance(x, y) > 900)
                    return;
                const Wet now = hazardWater(t, l, h, x, y);
                if (now.wet && now.by == Hazard::Flood && design < 2)
                {
                    Box b = flat(t, x, y, 50, 0);
                    b.z = now.level - 1, b.hz = 1;
                    out.add(now.depth < 6 ? Mark::FloodEdge : Mark::FloodWater, Shape::Cube, b, now.depth < 6 ? Foam : Water);
                }
                if (m.phase < Phase::Receding || now.wet)
                    return;
                const double peakLevel = t.stream ? t.stream->water(x, y).level + peakRise : t.ground(e.cx(), e.cy()) + peakRise;
                const double below = peakLevel - t.ground(x, y);
                if (design < -2 && below > 3 && shown(cell))
                    out.add(Mark::SiltStain, Shape::Cube, flat(t, x, y, 48, 0.4), Silt);
                if (design < -2 && std::abs(below) < 5 && shown(cell ^ 0xdeb))
                {
                    Box stick = flat(t, x, y, 35, 4, 4);
                    stick.hy = 5, stick.yaw = 360 * unitOf(hash(e.seq, cell, 1));
                    out.add(Mark::DebrisLine, Shape::Cube, stick, Driftwood);
                }
            });
            break;
        }
        case Hazard::Drought:
        {
            const double drop = std::max(0.0, -off);
            disc(t, e.cx(), e.cy(), e.r(), 100, [&](double x, double y, uint64_t cell) {
                if (t.stream)
                {
                    if (t.channelDistance(x, y) > 700)
                        return;
                    const double design = t.designDepth(x, y);
                    if (design > 0 && design <= drop)
                        out.add(Mark::ExposedBed, Shape::Cube, flat(t, x, y, 48, 0.5), CrackedMud);
                    else if (std::abs(design) < 4 && (drop > 4 || m.phase >= Phase::Receding) && shown(cell))
                        out.add(Mark::Waterline, Shape::Cube, flat(t, x, y, 46, 0.6), Straw);
                    else if (design < -20 && m.phase <= Phase::Receding && unitOf(hash(e.seq, cell, 2)) < 0.12)
                    {
                        Box tuft = flat(t, x, y, 14, 12, 12);
                        out.add(Mark::DryTuft, Shape::Cone, tuft, Straw);
                    }
                }
                else if (t.at(x, y).wetness > 0.35 && m.level > 0.2)
                    out.add(Mark::ExposedBed, Shape::Cube, flat(t, x, y, 48, 0.5), CrackedMud);
                else if (m.phase >= Phase::Receding && t.at(x, y).wetness > 0.3 && shown(cell))
                    out.add(Mark::Waterline, Shape::Cube, flat(t, x, y, 46, 0.6), Straw);
            });
            break;
        }
        case Hazard::Surge:
        {
            disc(t, e.cx(), e.cy(), 2.3 * e.r(), 100, [&](double x, double y, uint64_t cell) {
                const Wet now = surgeWater(t, e, m.level, x, y);
                if (now.wet)
                {
                    Box b = flat(t, x, y, 50, 0);
                    b.z = now.level - 1, b.hz = 1;
                    out.add(Mark::SurgeWater, Shape::Cube, b, Water);
                    return;
                }
                if (m.phase < Phase::Receding)
                    return;
                const Wet peak = surgeWater(t, e, 1, x, y);
                if (peak.wet && shown(cell))
                    out.add(peak.depth < 8 ? Mark::Wrack : Mark::WetGround, Shape::Cube, flat(t, x, y, peak.depth < 8 ? 30 : 48, 0.5),
                            peak.depth < 8 ? Kelp : WetEarth);
                if (peak.wet && peak.depth < 8 && shown(cell ^ 0x7ab))
                {
                    Box plank = flat(t, x, y, 40, 5, 5);
                    plank.hy = 9, plank.yaw = 360 * unitOf(hash(e.seq, cell, 3));
                    out.add(Mark::Wrack, Shape::Cube, plank, Driftwood);
                }
            });
            break;
        }
        case Hazard::Lightning:
        {
            const double x = e.cx(), y = e.cy();
            for (int k = 0; k < 8; ++k)
            {
                const double a = 45.0 * k + 30 * unitOf(hash(e.seq, uint64_t(k), 4)), d = 30 + 70 * unitOf(hash(e.seq, uint64_t(k), 5));
                const double px = x + d * genfield::dm::cos(rad(a)), py = y + d * genfield::dm::sin(rad(a));
                if (shown(uint64_t(k)))
                    out.add(Mark::StrikeScar, Shape::Cube, flat(t, px, py, 40 + 20 * unitOf(hash(e.seq, uint64_t(k), 6)), 0.7), Burnt);
            }
            out.add(Mark::StrikeScar, Shape::Cylinder, flat(t, x, y, 60, 0.8, 0.8), Charred);
            for (int k = 0; k < 5; ++k)
                if (shown(uint64_t(k) + 100))
                {
                    const double a = 72.0 * k + 25 * unitOf(hash(e.seq, uint64_t(k), 7));
                    Box s = flat(t, x + 90 * genfield::dm::cos(rad(a)), y + 90 * genfield::dm::sin(rad(a)), 30, 4, 4);
                    s.hy = 4, s.yaw = a;
                    out.add(Mark::Splinter, Shape::Cube, s, Charred);
                }
            break;
        }
        case Hazard::Gale:
        case Hazard::Tornado:
        {
            const bool tornado = e.kind == Hazard::Tornado;
            // Bent canopy while the wind blows; broken branches after it, along the swath.
            const double reach = tornado ? e.r() : e.r() * 0.8;
            int n = 0;
            disc(t, e.cx(), e.cy(), reach, 150, [&](double x, double y, uint64_t cell) {
                if (tornado)
                {
                    const double dx = x - e.cx(), dy = y - e.cy();
                    const double lateral = std::abs(-dx * e.hy() + dy * e.hx());
                    if (lateral > 260)
                        return;
                    if (m.phase >= Phase::Receding || m.age >= 1)
                        out.add(Mark::TrackScar, Shape::Cube, flat(t, x, y, 70, 0.5), Earth);
                }
                if (!fuel(t, x, y, cell) || ++n > 90)
                    return;
                const double roll = unitOf(hash(e.seq, cell, 8));
                if (m.phase <= Phase::Receding && !tornado && roll < 0.18)
                {
                    Box bush = flat(t, x, y, 28, 45, 45);
                    bush.yaw = e.headingDeg(), bush.pitch = -(10 + 25 * m.danger);
                    out.add(Mark::BentCanopy, Shape::Cone, bush, Fresh);
                }
                if ((m.phase >= Phase::Receding || tornado) && roll < 0.35 && shown(cell))
                {
                    Box b = flat(t, x, y, 30 + 20 * roll, 3, 3);
                    b.hy = 3, b.yaw = e.headingDeg() + 60 * (roll - 0.2);
                    out.add(Mark::BrokenBranch, Shape::Cube, b, Driftwood);
                }
            });
            blowdown(t, e, m, out, tornado ? e.r() : e.r() * 0.6);
            break;
        }
        case Hazard::Fire:
        {
            const double front = e.r() * std::min(1.0, m.age / timing(Hazard::Fire).rise);
            disc(t, e.cx(), e.cy(), front, 100, [&](double x, double y, uint64_t cell) {
                if (!fuel(t, x, y, cell))
                    return;
                const double roll = unitOf(hash(e.seq, cell, 9));
                if (unitOf(hash(e.seq, cell, 19)) < m.evidence)
                    out.add(Mark::Scorch, Shape::Cube, flat(t, x, y, 50, 0.4), Burnt);
                // Ash cools to grey, then pioneer grass takes over as the scar heals (B20).
                if (m.phase >= Phase::Peak && roll < m.evidence && m.scar < 0.6)
                    out.add(Mark::Ash, Shape::Cube, flat(t, x, y, 38, 0.8), AshGrey);
                if (m.scar > 0.25 && roll < 0.45)
                {
                    Box tuft = flat(t, x + 20 * (roll - 0.2), y, 12, 10 + 10 * m.scar, 10 + 10 * m.scar);
                    out.add(Mark::PioneerGrass, Shape::Cone, tuft, Fresh);
                }
            });
            break;
        }
        case Hazard::Landslide:
        {
            const double length = e.r(), half = e.r() * 0.35;
            disc(t, e.cx(), e.cy(), length, 100, [&](double x, double y, uint64_t cell) {
                const double dx = x - e.cx(), dy = y - e.cy();
                const double along = dx * e.hx() + dy * e.hy(), lateral = std::abs(-dx * e.hy() + dy * e.hx());
                if (along < -0.3 * length || lateral > half * (0.6 + 0.4 * clamp01((along + 0.3 * length) / length)))
                    return;
                if (shown(cell))
                    out.add(Mark::SlideScar, Shape::Cube, flat(t, x, y, 50, 0.5), e.variant == Variant::Eruption ? AshGrey : Earth);
                if (e.variant == Variant::Quake && unitOf(hash(e.seq, cell, 10)) < 0.08 && shown(cell ^ 0xf4))
                {
                    Box crack = flat(t, x, y, 60, 0.9, 0.9);
                    crack.hy = 4, crack.yaw = e.headingDeg() + 90 + 30 * (unitOf(hash(e.seq, cell, 11)) - 0.5);
                    out.add(Mark::Fracture, Shape::Cube, crack, Charred);
                }
            });
            // Scree at the toe: low enough to jump (a rail is 60 cm), never on the raised route or a bridge.
            if (m.scar < 0.9)
                for (int k = 0; k < 7; ++k)
                {
                    const double a = (0.55 + 0.45 * unitOf(hash(e.seq, uint64_t(k), 12))) * length;
                    const double b = (2 * unitOf(hash(e.seq, uint64_t(k), 13)) - 1) * half * 0.8;
                    const double x = e.cx() + e.hx() * a - e.hy() * b, y = e.cy() + e.hy() * a + e.hx() * b;
                    bool nearRaised = false;
                    for (size_t r = 1; r < t.routes.size(); ++r)
                        nearRaised |= t.routes[r].nearest(x, y).distance < 170;
                    if (!t.inside(x, y, 100) || t.kept(x, y, 120) || nearRaised || t.designDepth(x, y) > -10)
                        continue;
                    const double size = 18 + 10 * unitOf(hash(e.seq, uint64_t(k), 14));
                    Box rock = flat(t, x, y, size * 1.6, size - 6, size);
                    rock.yaw = 360 * unitOf(hash(e.seq, uint64_t(k), 15));
                    out.add(Mark::Scree, Shape::Cube, rock, Rock);
                }
            break;
        }
        default:
            break;
        }
    }
    // H11: the bridge kit for the damage BridgeSpan holds now. A repair clears it at once, because
    // BridgeSpan's debris sequence goes back to 0; the kit never collides.
    const BridgeView& b = t.bridge;
    if (b.present && !b.standing && b.debrisSeq != 0)
        for (const Event& e : l.events)
            if (e.bridgeSeq == b.debrisSeq && e.bridgeSeq != kBridgeUntouched)
            {
                Out out{list, &e};
                const bool burnt = e.kind == Hazard::Fire || e.kind == Hazard::Lightning;
                const double yaw = deg(genfield::dm::atan2(b.ay, b.ax));
                for (int side = -1; side <= 1; side += 2)
                {
                    const double along = side * (b.halfSpan - 45);
                    for (int lane = -1; lane <= 1; lane += 2)
                    {
                        const double down = lane * b.halfWidth * 0.45;
                        Box end;
                        end.x = b.cx + b.ax * along - b.ay * down, end.y = b.cy + b.ay * along + b.ax * down;
                        end.z = b.deckTop - 14 - 6, end.hx = 50, end.hy = b.halfWidth * 0.4, end.hz = 6;
                        end.yaw = yaw, end.pitch = side * 9.0 * (lane > 0 ? 1.4 : 1.0);
                        out.add(Mark::BrokenDeckEnd, Shape::Cube, end, burnt ? Charred : Driftwood);
                        Box post;
                        const double pd = lane * (b.halfWidth - 12);
                        post.x = b.cx + b.ax * side * b.halfSpan - b.ay * pd, post.y = b.cy + b.ay * side * b.halfSpan + b.ax * pd;
                        post.z = b.deckTop + 20, post.hx = 7, post.hy = 7, post.hz = 26;
                        post.yaw = yaw, post.roll = lane * 8.0;
                        out.add(Mark::SnappedPost, Shape::Cube, post, burnt ? Charred : Bark);
                    }
                }
                if (burnt)
                    for (int k = 0; k < 6; ++k)
                    {
                        const double along = (k % 2 ? 1 : -1) * (b.halfSpan + 80 + 40 * (k / 2));
                        const double down = (unitOf(hash(e.seq, uint64_t(k), 16)) - 0.5) * 2 * b.halfWidth;
                        const double x = b.cx + b.ax * along - b.ay * down, y = b.cy + b.ay * along + b.ax * down;
                        Box plank = flat(t, x, y, 55, 4, 4);
                        plank.hy = 10, plank.yaw = yaw + 90 * unitOf(hash(e.seq, uint64_t(k), 17));
                        out.add(Mark::CharredTimber, Shape::Cube, plank, Charred);
                    }
                break;
            }
    return list;
}

// Live effects at a fractional hour: the moving front, the funnel, smoke and sparks. `seconds` is
// a free-running clock for flicker and spin only. Never collide and never digested. One-shot
// effects (the lightning fork) are not here: see strikeFork.
inline std::vector<Piece> effects(const Terrain& t, const Ledger& l, double hour, double seconds)
{
    using namespace detail;
    std::vector<Piece> list;
    for (const Event& e : l.events)
    {
        const Moment m = momentAt(e, hour);
        if (m.danger <= 0 && !(e.kind == Hazard::Drought && m.phase == Phase::Peak))
            continue;
        Out out{list, &e};
        const double spin = std::fmod(seconds * 90, 360.0); // Degrees: a quarter turn a second.
        switch (e.kind)
        {
        case Hazard::Fire:
        {
            const double front = e.r() * std::min(1.0, m.age / timing(Hazard::Fire).rise);
            if (m.phase == Phase::Rising)
                for (int k = 0; k < 36; ++k)
                {
                    const double a = 10.0 * k, x = e.cx() + front * genfield::dm::cos(rad(a)), y = e.cy() + front * genfield::dm::sin(rad(a));
                    if (fuelAt(t, x, y) <= 0)
                        continue;
                    const double flicker = 0.75 + 0.25 * genfield::dm::sin(rad(spin * 3 + 40 * k));
                    out.add(Mark::FireFront, Shape::Cone, flat(t, x, y, 22, 35 * flicker, 35 * flicker), k % 3 ? Flame : EmberGlow);
                }
            for (int k = 0; k < 7; ++k)
            {
                const double up = 120 + 160 * k, drift = up * 0.35;
                Box puff;
                puff.x = e.cx() + e.hx() * drift, puff.y = e.cy() + e.hy() * drift, puff.z = t.ground(e.cx(), e.cy()) + up;
                puff.hx = puff.hy = puff.hz = (60 + 22 * k) * (0.5 + 0.5 * m.danger);
                out.add(Mark::Smoke, Shape::Sphere, puff, SmokeGrey);
            }
            if (m.phase == Phase::Peak)
                for (int k = 0; k < 24; ++k)
                {
                    const double a = 360 * unitOf(hash(e.seq, uint64_t(k), 20)), d = front * std::sqrt(unitOf(hash(e.seq, uint64_t(k), 21)));
                    const double x = e.cx() + d * genfield::dm::cos(rad(a)), y = e.cy() + d * genfield::dm::sin(rad(a));
                    if (fuelAt(t, x, y) > 0)
                        out.add(Mark::Ember, Shape::Cube, flat(t, x, y, 4, 3 + 10 * std::abs(genfield::dm::sin(rad(spin + 50 * k))), 4), EmberGlow);
                }
            break;
        }
        case Hazard::Tornado:
        {
            const double f = clamp01(m.age / timing(Hazard::Tornado).rise);
            const double x = e.cx() + e.hx() * e.r() * (2 * f - 1), y = e.cy() + e.hy() * e.r() * (2 * f - 1);
            if (m.phase != Phase::Rising)
                break;
            for (int k = 0; k < 8; ++k)
            {
                Box ring;
                ring.x = x + 12 * k * genfield::dm::cos(rad(spin + 45 * k)), ring.y = y + 12 * k * genfield::dm::sin(rad(spin + 45 * k));
                ring.z = t.ground(x, y) + 90 + 150 * k, ring.hx = ring.hy = 40 + 26 * k, ring.hz = 80, ring.yaw = spin + 30 * k;
                out.add(Mark::Funnel, Shape::Cylinder, ring, Storm);
            }
            for (int k = 0; k < 10; ++k)
            {
                const double a = spin * 2 + 36 * k;
                out.add(Mark::DustSpiral, Shape::Sphere, flat(t, x + 160 * genfield::dm::cos(rad(a)), y + 160 * genfield::dm::sin(rad(a)), 30, 40 + 8 * k, 30), Dust);
            }
            break;
        }
        case Hazard::Gale:
        case Hazard::Surge:
            for (int k = 0; k < 30; ++k)
            {
                const double a = (unitOf(hash(e.seq, uint64_t(k), 24)) - 0.5) * 2 * e.r() * 0.7, b = (unitOf(hash(e.seq, uint64_t(k), 25)) - 0.5) * 2 * e.r() * 0.7;
                const double run = std::fmod(seconds * 600 + 97 * k, 600.0);
                const double x = e.cx() - e.hy() * a + e.hx() * (b + run), y = e.cy() + e.hx() * a + e.hy() * (b + run);
                if (!t.inside(x, y, 50))
                    continue;
                Box s = flat(t, x, y, 30, 60 + 40 * unitOf(hash(e.seq, uint64_t(k), 26)), 3);
                s.hy = 3, s.yaw = e.headingDeg();
                out.add(Mark::DrivenSpray, Shape::Cube, s, Spray);
            }
            if (e.kind == Hazard::Surge && m.phase == Phase::Rising)
                for (int k = -6; k <= 6; ++k)
                {
                    const double inland = 2 * e.r() * m.level, lat = e.r() * k / 6.5;
                    const double x = e.cx() + e.hx() * inland - e.hy() * lat, y = e.cy() + e.hy() * inland + e.hx() * lat;
                    if (!t.inside(x, y, 20))
                        continue;
                    const Wet w = surgeWater(t, e, m.level, x - e.hx() * 60, y - e.hy() * 60);
                    Box wall = flat(t, x, y, 25, std::max(20.0, w.depth) * 0.6, std::max(20.0, w.depth) * 0.6);
                    wall.hy = e.r() / 13, wall.yaw = e.headingDeg();
                    out.add(Mark::SurgeFront, Shape::Cube, wall, Foam);
                }
            break;
        case Hazard::Landslide:
            if (m.phase != Phase::Rising)
                break;
            for (int k = 0; k < 6; ++k)
            {
                const double a = std::fmod(seconds * 150 + e.r() * k / 6.0, e.r());
                const double b = (unitOf(hash(e.seq, uint64_t(k), 27)) - 0.5) * e.r() * 0.4;
                const double x = e.cx() + e.hx() * a - e.hy() * b, y = e.cy() + e.hy() * a + e.hx() * b;
                out.add(Mark::RollingRock, Shape::Sphere, flat(t, x, y, 22, 22, 22), Rock);
            }
            break;
        case Hazard::Drought:
            for (int k = 0; k < 6; ++k)
            {
                const double a = 360 * unitOf(hash(e.seq, uint64_t(k), 28)), d = 600 * unitOf(hash(e.seq, uint64_t(k), 29));
                const double x = (t.stream ? t.stream->fordX() : e.cx()) + d * genfield::dm::cos(rad(a));
                const double y = (t.stream ? t.stream->fordY() : e.cy()) + d * genfield::dm::sin(rad(a));
                const double rise = std::fmod(seconds * 40 + 70 * k, 280.0);
                out.add(Mark::DustPlume, Shape::Sphere, flat(t, x + e.hx() * rise, y + e.hy() * rise, 40 + rise * 0.3, 30 + rise, 40 + rise * 0.3), Dust);
            }
            break;
        default:
            break;
        }
    }
    return list;
}


// The lightning fork: a one-shot flash. The adapter shows it for half a second when a strike
// arrives live, never to a peer that joined after it.
inline std::vector<Piece> strikeFork(const Terrain& t, const Event& e)
{
    using namespace detail;
    std::vector<Piece> list;
    Out out{list, &e};
    double x = e.cx(), y = e.cy(), z = t.ground(x, y) + 2200;
    for (int k = 0; k < 9; ++k)
    {
        const double nx = e.cx() + (k == 8 ? 0 : 120 * (unitOf(hash(e.seq, uint64_t(k), 22)) - 0.5));
        const double ny = e.cy() + (k == 8 ? 0 : 120 * (unitOf(hash(e.seq, uint64_t(k), 23)) - 0.5));
        const double nz = t.ground(e.cx(), e.cy()) + 2200 * (1 - (k + 1) / 9.0);
        Box seg;
        seg.x = (x + nx) / 2, seg.y = (y + ny) / 2, seg.z = (z + nz) / 2;
        const double len = std::sqrt((nx - x) * (nx - x) + (ny - y) * (ny - y) + (nz - z) * (nz - z));
        seg.hx = 5, seg.hy = 5, seg.hz = len / 2;
        seg.yaw = deg(genfield::dm::atan2(ny - y, nx - x)), seg.pitch = -deg(genfield::dm::atan2(genfield::dm::hypot(nx - x, ny - y), z - nz));
        out.add(Mark::LightningFork, Shape::Cube, seg, Bolt);
        x = nx, y = ny, z = nz;
    }
    return list;
}

inline uint64_t digest(const std::vector<Piece>& pieces)
{
    uint64_t h = detail::hash(pieces.size());
    auto q = [](double v) { return static_cast<uint64_t>(std::llround(v * 10)); };
    for (const Piece& p : pieces)
        for (uint64_t v : {p.id, uint64_t(p.mark), uint64_t(p.event), uint64_t(p.shape), uint64_t(p.tint), uint64_t(p.physical), q(p.box.x), q(p.box.y),
                           q(p.box.z), q(p.box.hx), q(p.box.hy), q(p.box.hz), q(p.box.yaw), q(p.box.pitch), q(p.box.roll)})
            h = genfield::mix(h ^ v);
    return h;
}

inline int count(const std::vector<Piece>& pieces, Mark m)
{
    int n = 0;
    for (const Piece& p : pieces)
        n += p.mark == m;
    return n;
}

// Everything in the ledger that scars(t, l, hour) reads: each event that still shows (neither
// pending nor healed), each event whose bridge damage the kit may show, and the hour while any event
// shows. The peak bookkeeping (bridgeSeq set to kBridgeUntouched, vegetation) and hours that pass
// once every scar has healed leave it unchanged, so a peer keyed on it rebuilds nothing for them.
// The terrain and the bridge are the caller's to add.
inline uint64_t scarInputs(const Ledger& l, uint32_t hour)
{
    uint64_t h = detail::hash(l.seed, kVersion, 0x5ca2'1a90ull);
    bool showing = false;
    for (const Event& e : l.events)
    {
        const Phase p = momentAt(e, hour).phase;
        const bool shows = p != Phase::Pending && p != Phase::Healed;
        const bool kit = e.bridgeSeq != 0 && e.bridgeSeq != kBridgeUntouched;
        if (!shows && !kit)
            continue;
        showing |= shows;
        for (uint64_t v : {uint64_t(e.seq), uint64_t(e.hour), uint64_t(e.kind), uint64_t(e.variant), uint64_t(e.x), uint64_t(e.y), uint64_t(e.radius),
                           uint64_t(e.heading), uint64_t(e.intensity), uint64_t(shows), uint64_t(kit ? e.bridgeSeq : 0)})
            h = genfield::mix(h ^ v);
    }
    return showing ? genfield::mix(h ^ hour) : h;
}

// ---------------------------------------------------------------------------------------------
// Travel: which ways across the land changed.

enum class Ford : uint8_t { None, Open, HighWater, ExposedBed };
enum class Crossing : uint8_t { None, Standing, Lost };
inline const char* fordName(Ford f)
{
    static const char* const names[] = {"none", "open", "high water", "exposed bed"};
    return names[size_t(f)];
}

struct Travel
{
    Ford ford = Ford::None;
    double fordDepth = 0; // Water over the ford's bed, cm, with the hazard offset.
    Crossing bridge = Crossing::None;
    int timberOnTrail = 0; // Physical fallen timber and scree on the main trail.
    bool raisedClear = true; // The raised route: no physical scar and no hazard water above the wade limit.
    double burned = 0, flooded = 0, exposedBed = 0; // m².
    int dangers = 0;

    std::string summary() const
    {
        char line[256];
        std::snprintf(line, sizeof line, "ford %s (%.0f cm), bridge %s, %d on the trail, raised route %s, burned %.0f m2, flooded %.0f m2, bed %.0f m2, %d dangers",
                      fordName(ford), fordDepth, bridge == Crossing::None ? "none" : bridge == Crossing::Standing ? "standing" : "lost", timberOnTrail,
                      raisedClear ? "clear" : "cut", burned, flooded, exposedBed, dangers);
        return line;
    }
};

inline Travel travel(const Terrain& t, const Ledger& l, uint32_t hour, const std::vector<Piece>& pieces)
{
    Travel r;
    if (t.stream)
    {
        const double wade = t.stream->design().wadeLimit;
        const double fx = t.stream->fordX(), fy = t.stream->fordY();
        r.fordDepth = t.designDepth(fx, fy) + streamOffset(l, hour);
        r.ford = r.fordDepth <= 0 ? Ford::ExposedBed : r.fordDepth > wade ? Ford::HighWater : Ford::Open;
        // Hazard water deeper than the wade limit, or a physical scar, anywhere on the raised route.
        if (t.routes.size() > 1)
            for (const detail::P2& q : t.routes[1].p)
            {
                const Wet w = hazardWater(t, l, hour, q.x, q.y);
                r.raisedClear &= !(w.wet && w.depth > wade);
            }
    }
    // A site never built is no crossing; one that stood and fell is lost.
    if (t.bridge.present && (t.bridge.standing || t.bridge.generation > 0))
        r.bridge = t.bridge.standing ? Crossing::Standing : Crossing::Lost;
    for (const Piece& p : pieces)
    {
        const double area = 4 * p.box.hx * p.box.hy / 10000;
        if (p.mark == Mark::Scorch)
            r.burned += area;
        else if (p.mark == Mark::FloodWater || p.mark == Mark::FloodEdge || p.mark == Mark::SurgeWater)
            r.flooded += area;
        else if (p.mark == Mark::ExposedBed)
            r.exposedBed += area;
        if (!p.physical)
            continue;
        // Along the piece's long axis: ends, quarters and middle, widened by its half width.
        const double ux = genfield::dm::cos(detail::rad(p.box.yaw)), uy = genfield::dm::sin(detail::rad(p.box.yaw));
        double toMain = 1e300, toRaised = 1e300;
        for (double f : {-1.0, -0.5, 0.0, 0.5, 1.0})
        {
            const double x = p.box.x + ux * p.box.hx * f, y = p.box.y + uy * p.box.hx * f;
            if (!t.routes.empty())
                toMain = std::min(toMain, t.routes[0].nearest(x, y).distance);
            for (size_t i = 1; i < t.routes.size(); ++i)
                toRaised = std::min(toRaised, t.routes[i].nearest(x, y).distance);
        }
        r.timberOnTrail += toMain < p.box.hy + 60;
        r.raisedClear &= toRaised > p.box.hy + 60;
    }
    for (const Event& e : l.events)
        r.dangers += momentAt(e, hour).danger > 0 && e.kind != Hazard::Drought;
    return r;
}

// ---------------------------------------------------------------------------------------------
// Danger: where it is, how it sounds, and where safe ground is. Cues only inform: nothing moves
// the horse, and the hazard does the same whatever the rider does.

enum class Sound : uint8_t { None, Crackle, RollingRocks, RushingWater, Fracture, Rumble, Thunder, Roar, Count };
inline const char* soundName(Sound s)
{
    static const char* const names[] = {"none", "fire crackle", "rolling rocks", "rushing water", "fracture", "low rumble", "thunder", "roaring wind"};
    return size_t(s) < size_t(Sound::Count) ? names[size_t(s)] : "unknown";
}

inline Sound soundOf(const Event& e)
{
    switch (e.kind)
    {
    case Hazard::Fire: return Sound::Crackle;
    case Hazard::Flood:
    case Hazard::Surge: return Sound::RushingWater;
    case Hazard::Lightning: return Sound::Thunder;
    case Hazard::Gale:
    case Hazard::Tornado: return Sound::Roar;
    case Hazard::Landslide: return e.variant == Variant::Eruption || e.variant == Variant::Quake ? Sound::Rumble : Sound::RollingRocks;
    default: return Sound::None;
    }
}

// True where an event endangers a point at an hour: the place a cue warns about and a safe point avoids.
inline bool endangers(const Terrain& t, const Ledger& l, const Event& e, double hour, double x, double y)
{
    (void)l;
    const Moment m = momentAt(e, hour);
    if (m.danger <= 0)
        return false;
    const double d = genfield::dm::hypot(x - e.cx(), y - e.cy());
    switch (e.kind)
    {
    case Hazard::Flood:
    {
        const double peak = t.stream ? kFloodRise * e.power() : 0;
        if (t.stream)
        {
            const stream::Water sw = t.stream->water(x, y);
            return t.channelDistance(x, y) < 1000 && sw.level + peak + 15 > t.ground(x, y);
        }
        return basinWater(t, e, 1, x, y).depth > -15;
    }
    case Hazard::Surge: return surgeWater(t, e, 1, x, y).depth > -20;
    case Hazard::Lightning: return d < 1200;
    case Hazard::Gale: return d < e.r() * 0.45;
    case Hazard::Tornado:
    {
        const double dx = x - e.cx(), dy = y - e.cy(), along = dx * e.hx() + dy * e.hy();
        return std::abs(along) < e.r() + 300 && std::abs(-dx * e.hy() + dy * e.hx()) < 500;
    }
    case Hazard::Fire:
    {
        const double front = e.r() * std::min(1.0, (m.age + 1) / timing(Hazard::Fire).rise);
        return d < front + 300 && t.at(x, y).wetness < 0.7 && t.designDepth(x, y) < 0;
    }
    case Hazard::Landslide:
    {
        const double dx = x - e.cx(), dy = y - e.cy(), along = dx * e.hx() + dy * e.hy();
        return along > -0.3 * e.r() - 200 && along < e.r() + 200 && std::abs(-dx * e.hy() + dy * e.hx()) < e.r() * 0.35 + 200;
    }
    default: return false;
    }
}

inline bool dangerous(const Terrain& t, const Ledger& l, double hour, double x, double y)
{
    for (const Event& e : l.events)
        if (endangers(t, l, e, hour, x, y) || endangers(t, l, e, hour + 2, x, y))
            return true;
    return false;
}

struct Cue
{
    uint32_t event = 0;
    Hazard kind = Hazard::Count;
    Sound sound = Sound::None;
    double x = 0, y = 0, z = 0; // Where the sound comes from: the hazard's nearest edge.
    double distance = 0, bearing = 0, relative = 0; // cm; world yaw; yaw from the rider's facing.
    double loudness = 0;
    bool hasSafe = false;
    double safeX = 0, safeY = 0, safeDistance = 0, safeRelative = 0;
    std::string text;
};

inline const char* directionWord(double relative)
{
    const double r = detail::wrap(relative);
    if (std::abs(r) <= 45)
        return "ahead";
    if (std::abs(r) >= 135)
        return "behind";
    return r > 0 ? "to the right" : "to the left";
}

// The nearest safe point to the rider: on a route or on rings around the rider, inside the field,
// outside every danger now and for the next two hours, and clear of physical scars.
inline std::optional<detail::P2> safeGround(const Terrain& t, const Ledger& l, double hour, double lx, double ly, const std::vector<Piece>& pieces)
{
    std::vector<detail::P2> candidates;
    for (const detail::Line& r : t.routes)
        for (size_t i = 0; i + 1 < r.p.size(); ++i)
        {
            const double len = genfield::dm::hypot(r.p[i + 1].x - r.p[i].x, r.p[i + 1].y - r.p[i].y);
            for (double s = 0; s < len; s += 100)
                candidates.push_back({detail::lerp(r.p[i].x, r.p[i + 1].x, s / len), detail::lerp(r.p[i].y, r.p[i + 1].y, s / len)});
        }
    for (double ring : {400.0, 900.0, 1500.0, 2400.0})
        for (int k = 0; k < 16; ++k)
            candidates.push_back({lx + ring * genfield::dm::cos(detail::rad(22.5 * k)), ly + ring * genfield::dm::sin(detail::rad(22.5 * k))});
    std::optional<detail::P2> best;
    double bestD = 1e300;
    for (const detail::P2& c : candidates)
    {
        const double d = genfield::dm::hypot(c.x - lx, c.y - ly);
        if (d >= bestD || !t.inside(c.x, c.y, 150) || dangerous(t, l, hour, c.x, c.y))
            continue;
        bool blocked = false;
        for (const Piece& p : pieces)
            blocked |= p.physical && genfield::dm::hypot(p.box.x - c.x, p.box.y - c.y) < p.box.hx + 100;
        if (!blocked)
            best = c, bestD = d;
    }
    return best;
}

inline std::vector<Cue> cues(const Terrain& t, const Ledger& l, double hour, double lx, double ly, double facing, const std::vector<Piece>& pieces,
                             double hearing = 6000)
{
    std::vector<Cue> out;
    std::optional<detail::P2> safe;
    bool safeDone = false;
    for (const Event& e : l.events)
    {
        const Moment m = momentAt(e, hour);
        const Sound s = soundOf(e);
        if (m.danger <= 0 || s == Sound::None)
            continue;
        // The nearest edge of the hazard along the line from its centre to the rider.
        double sx = e.cx(), sy = e.cy();
        const double dx = lx - e.cx(), dy = ly - e.cy(), d = genfield::dm::hypot(dx, dy);
        switch (e.kind)
        {
        case Hazard::Flood:
            if (t.stream)
            {
                const detail::Line& c = t.channel;
                const auto n = c.nearest(lx, ly);
                const detail::P2 a = c.p[n.segment], b = c.p[std::min(n.segment + 1, c.p.size() - 1)];
                sx = detail::lerp(a.x, b.x, n.along), sy = detail::lerp(a.y, b.y, n.along);
                break;
            }
            [[fallthrough]];
        case Hazard::Fire:
        case Hazard::Gale:
        {
            const double reach = e.kind == Hazard::Fire ? e.r() * std::min(1.0, m.age / timing(Hazard::Fire).rise) : e.r() * 0.45;
            if (d > 1)
                sx = e.cx() + dx / d * std::min(d, reach), sy = e.cy() + dy / d * std::min(d, reach);
            break;
        }
        case Hazard::Tornado:
        {
            const double f = detail::clamp01(m.age / timing(Hazard::Tornado).rise);
            sx = e.cx() + e.hx() * e.r() * (2 * f - 1), sy = e.cy() + e.hy() * e.r() * (2 * f - 1);
            break;
        }
        case Hazard::Surge:
        case Hazard::Landslide:
        {
            const double along = std::clamp(dx * e.hx() + dy * e.hy(), e.kind == Hazard::Landslide ? -0.3 * e.r() : 0.0,
                                            e.kind == Hazard::Surge ? 2 * e.r() * m.level : e.r());
            sx = e.cx() + e.hx() * along, sy = e.cy() + e.hy() * along;
            break;
        }
        default:
            break;
        }
        Cue c;
        c.event = e.seq, c.kind = e.kind, c.sound = s, c.x = sx, c.y = sy, c.z = t.ground(sx, sy) + 100;
        c.distance = genfield::dm::hypot(sx - lx, sy - ly);
        if (c.distance > hearing)
            continue;
        c.bearing = detail::deg(genfield::dm::atan2(sy - ly, sx - lx));
        c.relative = detail::wrap(c.bearing - facing);
        c.loudness = m.danger * detail::clamp01(1 - c.distance / hearing) * (0.5 + 0.5 * e.power());
        if (!safeDone)
            safe = safeGround(t, l, hour, lx, ly, pieces), safeDone = true;
        char line[200];
        if (safe)
        {
            c.hasSafe = true, c.safeX = safe->x, c.safeY = safe->y, c.safeDistance = genfield::dm::hypot(safe->x - lx, safe->y - ly);
            c.safeRelative = detail::wrap(detail::deg(genfield::dm::atan2(safe->y - ly, safe->x - lx)) - facing);
            std::snprintf(line, sizeof line, "%s %s, %.0f m (%s). Safe ground %s, %.0f m", hazardName(e.kind), directionWord(c.relative), c.distance / 100,
                          soundName(s), c.safeDistance < 150 ? "here" : directionWord(c.safeRelative), c.safeDistance / 100);
        }
        else
            std::snprintf(line, sizeof line, "%s %s, %.0f m (%s)", hazardName(e.kind), directionWord(c.relative), c.distance / 100, soundName(s));
        c.text = line;
        c.text[0] = char(std::toupper(static_cast<unsigned char>(c.text[0])));
        out.push_back(std::move(c));
    }
    std::sort(out.begin(), out.end(), [](const Cue& a, const Cue& b) { return a.loudness != b.loudness ? a.loudness > b.loudness : a.event < b.event; });
    return out;
}

// ---------------------------------------------------------------------------------------------
// Living surface: the disturbances Succession records, at the hazard's peak. Plain values here;
// the adapter turns them into succession::Disturbance (Burn 1, Flood 2, Windthrow 3, Clear 4).

struct Vegetation
{
    enum Kind : uint8_t { Burn = 1, Flood = 2, Windthrow = 3, Clear = 4 } kind = Burn;
    double x = 0, y = 0, radius = 100, intensity = 0.5, heading = 0;
};

inline std::vector<Vegetation> vegetation(const Event& e)
{
    std::vector<Vegetation> v;
    const double r = std::min(e.r(), 5000.0), p = e.power(), hd = e.headingDeg();
    switch (e.kind)
    {
    case Hazard::Fire: v.push_back({Vegetation::Burn, e.cx(), e.cy(), r, p, hd}); break;
    case Hazard::Lightning: v.push_back({Vegetation::Burn, e.cx(), e.cy(), 200, std::max(0.6, p), hd}); break;
    case Hazard::Flood: v.push_back({Vegetation::Flood, e.cx(), e.cy(), r, p * 0.8, hd}); break;
    case Hazard::Surge: v.push_back({Vegetation::Flood, e.cx() + e.hx() * e.r(), e.cy() + e.hy() * e.r(), r, p, hd}); break;
    case Hazard::Gale: v.push_back({Vegetation::Windthrow, e.cx(), e.cy(), r * 0.6, 0.35 + 0.5 * p, hd}); break;
    case Hazard::Tornado:
        for (int k = -1; k <= 1; ++k)
            v.push_back({Vegetation::Windthrow, e.cx() + e.hx() * e.r() * 0.6 * k, e.cy() + e.hy() * e.r() * 0.6 * k, 400, 0.6 + 0.4 * p, hd + 40.0 * k});
        break;
    case Hazard::Landslide:
        v.push_back({Vegetation::Clear, e.cx() + e.hx() * e.r() * 0.35, e.cy() + e.hy() * e.r() * 0.35, std::min(r * 0.4, 5000.0), 1, hd});
        break;
    default: break;
    }
    return v;
}

// Whether an event takes the bridge at its peak, and as BridgeSpan's flood (true) or storm (false).
inline std::optional<bool> takesBridge(const Terrain& t, const Event& e)
{
    const BridgeView& b = t.bridge;
    if (!b.present)
        return std::nullopt;
    const double d = genfield::dm::hypot(b.cx - e.cx(), b.cy - e.cy());
    switch (e.kind)
    {
    case Hazard::Flood: // A debris-laden flood jams under the deck.
        return e.power() >= 0.8 && d < e.r() ? std::optional<bool>(true) : std::nullopt;
    case Hazard::Surge:
        return surgeWater(t, e, 1, b.cx, b.cy).depth > -30 ? std::optional<bool>(true) : std::nullopt;
    case Hazard::Fire: return d < e.r() + b.halfSpan ? std::optional<bool>(false) : std::nullopt;
    case Hazard::Lightning: return d < 350 ? std::optional<bool>(false) : std::nullopt;
    case Hazard::Tornado:
    {
        const double dx = b.cx - e.cx(), dy = b.cy - e.cy();
        return std::abs(dx * e.hx() + dy * e.hy()) < e.r() && std::abs(-dx * e.hy() + dy * e.hx()) < 400 ? std::optional<bool>(false) : std::nullopt;
    }
    case Hazard::Gale: return e.variant == Variant::Hurricane && e.power() >= 0.9 && d < e.r() ? std::optional<bool>(false) : std::nullopt;
    default: return std::nullopt;
    }
}

// ---------------------------------------------------------------------------------------------
// Siting: where a hazard of a kind lands on this terrain. Deterministic from the seed and a salt.

inline Event site(const Terrain& t, Hazard kind, double intensity, uint64_t seed, uint64_t salt, Variant v = Variant::Plain, Origin o = Origin::Test)
{
    using namespace detail;
    const genfield::Layout& l = t.field->layout;
    const double w = l.patchesX * l.patchSize, dep = l.patchesY * l.patchSize;
    const uint64_t h = hash(seed, uint64_t(kind) << 8 | uint64_t(v), salt);
    auto sampleAt = [&](int k) {
        return P2{l.originX + 300 + (w - 600) * unitOf(hash(h, uint64_t(k), 1)), l.originY + 300 + (dep - 600) * unitOf(hash(h, uint64_t(k), 2))};
    };
    const double heading = 360 * unitOf(hash(h, 3));
    P2 c{l.originX + w / 2, l.originY + dep / 2};
    double radius = 600, hd = heading;
    switch (kind)
    {
    case Hazard::Flood:
    case Hazard::Drought:
        if (t.stream)
            c = {t.stream->fordX(), t.stream->fordY()}, radius = std::min(kMaxRadius, std::max(w, dep));
        else
        {
            double low = 1e300;
            for (int k = 0; k < 48; ++k)
                if (const P2 p = sampleAt(k); t.ground(p.x, p.y) < low)
                    low = t.ground(p.x, p.y), c = p;
            radius = 800;
        }
        if (t.stream)
            hd = deg(genfield::dm::atan2(t.stream->downY(), t.stream->downX()));
        break;
    case Hazard::Surge:
    {
        // The field's lowest edge midpoint stands in for a coast until #36 supplies one.
        const P2 mids[4] = {{l.originX, l.originY + dep / 2}, {l.originX + w, l.originY + dep / 2}, {l.originX + w / 2, l.originY}, {l.originX + w / 2, l.originY + dep}};
        const double inward[4] = {0, 180, 90, 270};
        int pick = int(unitOf(hash(h, 4)) * 4) % 4;
        c = mids[pick], hd = inward[pick];
        radius = std::min(kMaxRadius, std::min(w, dep) * 0.35);
        break;
    }
    case Hazard::Lightning:
    {
        double high = -1e300;
        for (int k = 0; k < 48; ++k)
            if (const P2 p = sampleAt(k); fuelAt(t, p.x, p.y) > 0 && t.ground(p.x, p.y) > high)
                high = t.ground(p.x, p.y), c = p;
        radius = 150;
        break;
    }
    case Hazard::Gale: radius = std::min(kMaxRadius, std::max(w, dep) * 0.6); break;
    case Hazard::Tornado:
        c = sampleAt(0), radius = std::min(kMaxRadius, std::min(w, dep) * 0.45);
        // Centred where it can drop timber across the main trail, so its track changes travel.
        if (const std::optional<P2> on = acrossTrail(t, c.x, c.y, 1e9, [](const P2&) { return true; }))
            c = *on, hd = routeYaw(t, c.x, c.y) + 90 + 30 * (unitOf(hash(h, 5)) - 0.5);
        break;
    case Hazard::Fire:
    {
        double best = -1e300;
        for (int k = 0; k < 48; ++k)
        {
            const P2 p = sampleAt(k);
            const genfield::Sample s = t.at(p.x, p.y);
            const double score = fuelAt(t, p.x, p.y) + 0.3 * s.soil - (t.kept(p.x, p.y, 600) ? 2 : 0);
            if (fuelAt(t, p.x, p.y) > 0 && score > best)
                best = score, c = p;
        }
        radius = 350 + 350 * intensity;
        break;
    }
    case Hazard::Landslide:
    {
        double steep = -1;
        for (int k = 0; k < 96; ++k)
        {
            const P2 p = sampleAt(k);
            const double gx = t.ground(p.x + 50, p.y) - t.ground(p.x - 50, p.y), gy = t.ground(p.x, p.y + 50) - t.ground(p.x, p.y - 50);
            // Not the field's edge ramp, the stream's banks or a bridge: a slope with room for its toe.
            if (genfield::dm::hypot(gx, gy) > steep && t.inside(p.x, p.y, 450) && t.channelDistance(p.x, p.y) > 450 && !t.kept(p.x, p.y, 300))
                steep = genfield::dm::hypot(gx, gy), c = p, hd = deg(genfield::dm::atan2(-gy, -gx));
        }
        radius = 600;
        break;
    }
    default: break;
    }
    return makeEvent(kind, c.x, c.y, radius, hd, intensity, v, o);
}

// ---------------------------------------------------------------------------------------------
// Planet seam: hazards from the simulation at the anchor's cell and its neighbours. One planet
// step is six hours. #40 LocalSky's thunder and #36's coast can replace the planet's storm and
// the field-edge coast here without changing the ledger.

struct Report
{
    int step = 0, cell = -1;
    Hazard kind = Hazard::Count;
    Variant variant = Variant::Plain;
    double intensity = 0.5;
};

// True when the ledger already holds this planet hazard (same step, cell and kind). The server
// replays the simulation from its start after a restart; a recorded hazard is never proposed again.
inline bool recorded(const Ledger& l, const Event& e)
{
    return e.origin == Origin::Planet && std::any_of(l.events.begin(), l.events.end(), [&](const Event& o) {
               return o.origin == Origin::Planet && o.planetStep == e.planetStep && o.planetCell == e.planetCell && o.kind == e.kind;
           });
}

// The scenario hazards still to stage: `wanted` less those the ledger already holds from a
// scenario, kind by kind, so a server restarted with the same scenario stages nothing twice.
inline std::vector<Hazard> scenarioLeft(const Ledger& l, const std::vector<Hazard>& wanted)
{
    size_t held[size_t(Hazard::Count)] = {};
    for (const Event& e : l.events)
        if (e.origin == Origin::Scenario && e.kind < Hazard::Count)
            ++held[size_t(e.kind)];
    std::vector<Hazard> left;
    for (const Hazard h : wanted)
    {
        if (h >= Hazard::Count)
            continue;
        if (held[size_t(h)] > 0)
            --held[size_t(h)];
        else
            left.push_back(h);
    }
    return left;
}

inline std::vector<Report> fromPlanetEvent(const planet::World& w, const planet::Event& ev)
{
    const std::string k = ev.kind ? ev.kind : "";
    const planet::Cell& c = w.cells[size_t(ev.cell)];
    std::vector<Report> r;
    auto add = [&](Hazard h, Variant v, double p) { r.push_back({ev.step, ev.cell, h, v, std::clamp(p, 0.1, 1.0)}); };
    if (k == "storm")
        add(Hazard::Lightning, Variant::Plain, 0.8), add(Hazard::Gale, Variant::Plain, 0.6);
    else if (k == "tornado")
        add(Hazard::Tornado, Variant::Plain, 0.9);
    else if (k == "hurricane")
        add(Hazard::Gale, Variant::Hurricane, 1.0), add(Hazard::Surge, Variant::Hurricane, 0.8);
    else if (k == "flood")
        add(Hazard::Flood, Variant::Plain, c.water / 2);
    else if (k == "fire")
        add(Hazard::Fire, Variant::Plain, 1 - c.ground * 4);
    else if (k == "tsunami")
        add(Hazard::Surge, Variant::Tsunami, 1.0);
    else if (k == "avalanche")
        add(Hazard::Landslide, Variant::Avalanche, 0.7);
    else if (k == "quake")
        add(Hazard::Landslide, Variant::Quake, 0.6);
    else if (k == "eruption")
        add(Hazard::Landslide, Variant::Eruption, 1.0);
    return r;
}

// Steps `w` forward to `untilStep` and reports hazards at `cell` and its neighbours: the planet's
// own disaster events, plus the onset of drought (the planet's own drying test) and of high water
// (more than one unit of standing water) at the cell itself.
inline std::vector<Report> scanPlanet(planet::World& w, int cell, int untilStep)
{
    std::vector<Report> out;
    if (cell < 0 || cell >= w.size())
        return out;
    std::vector<int> neighbours = {cell};
    for (int j : w.grid.links[size_t(cell)])
        neighbours.push_back(j);
    auto dry = [&] {
        const planet::Cell& c = w.cells[size_t(cell)];
        return c.meanRain < .002 && c.ground < .01 && c.temp > 24;
    };
    auto high = [&] { return w.cells[size_t(cell)].water > 1; };
    bool wasDry = dry(), wasHigh = high();
    while (w.step < untilStep)
    {
        const size_t before = w.events.size();
        w.tick();
        bool flooded = false;
        for (size_t i = before; i < w.events.size(); ++i)
            if (std::find(neighbours.begin(), neighbours.end(), w.events[i].cell) != neighbours.end())
                for (const Report& r : fromPlanetEvent(w, w.events[i]))
                    out.push_back(r), flooded |= r.kind == Hazard::Flood;
        const bool isDry = dry(), isHigh = high();
        if (isDry && !wasDry)
            out.push_back({w.step, cell, Hazard::Drought, Variant::Plain, 0.8});
        if (isHigh && !wasHigh && !flooded)
            out.push_back({w.step, cell, Hazard::Flood, Variant::Plain, std::clamp(w.cells[size_t(cell)].water / 2, 0.3, 1.0)});
        wasDry = isDry, wasHigh = isHigh;
    }
    return out;
}

inline Event localize(const Report& r, const Terrain& t, uint64_t seed)
{
    Event e = site(t, r.kind, r.intensity, seed, uint64_t(uint32_t(r.step)) << 24 ^ uint64_t(uint32_t(r.cell)), r.variant, Origin::Planet);
    e.planetStep = r.step, e.planetCell = r.cell;
    return e;
}

} // namespace stormscars

GENFIELD_EXACT_END
