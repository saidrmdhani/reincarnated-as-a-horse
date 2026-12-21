#pragma once
// GroundStreaming: decides which generation-field tiles exist around moving riders, builds them away
// from the game thread and hands finished tiles back in bounded batches. Plain C++20 on top of
// Field.h, so Tools/GroundStreaming runs the same code offline that the Unreal adapter runs.
//
// Tile     One genfield patch. Tile (x, y) is genfield::patchRegion(field, x, y), built with
//          genfield::build, so two neighbours share their edge bit for bit in any build order.
//          The tile size is Layout::patchSize; the lattice spacing is Layout::cell.
// Sets     update() marks each tile required (within `radius` of a rider's tile, or on the
//          rider's line of travel for `lookahead` seconds), retainable (within radius + margin) or
//          neither. It returns the tiles requested (required and still building), retained
//          (resident) and retired (removed this update).
// Jobs     One job per tile at a time, dispatched nearest first, at most `maxJobs` running or
//          finished-but-unapplied. A tile that leaves the retain ring loses its job: queued jobs
//          are dropped and running ones cancelled, so their results are refused.
// Stale    Every job carries the generation token (seed, version, epoch) and the tile's edit
//          revision. A result from an older generation or revision is refused, never applied.
// Footing  A tile's collision is replaced only when its new build is applied. Nothing clears it
//          early, so a rider never loses the ground under it during a rebuild or a reseed.
//          Required tiles are never evicted. blockers() lists the missing tiles next to riders,
//          which the caller fills with solid volumes until their ground arrives.
// Detail   Collision is always the full lattice, the same on every peer. Each client picks its
//          own visual level per tile (0 full, 1 half, 2 quarter). Every level keeps the full
//          lattice along the tile's edge, so neighbours at different levels never crack.
// Edits    EditRecord removes props by stable id per tile. A job takes a copy, so the removal is
//          part of the build and the prop's collision never returns, even after eviction.
// Budget   apply() hands back at most `applyPerTick` finished tiles per call.
//
// Units are centimetres and the axes are Unreal's, as in Field.h.
#include "Features/GenerationField/Field.h"

#include <array>
#include <atomic>
#include <limits>
#include <map>
#include <optional>
#include <cstdio>
#include <set>
#include <sstream>
#include <string>

// Placement thresholds must round the same on every peer: no FMA contraction (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace streaming
{

inline constexpr uint32_t kVersion = 1;
inline constexpr int kMaxLevel = 2;

struct TileKey
{
    int64_t x = 0, y = 0;
    auto operator<=>(const TileKey&) const = default;
};

// Chebyshev distance in tiles.
inline int64_t distance(TileKey a, TileKey b) { return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y)); }

inline TileKey tileAt(const genfield::Field& f, double x, double y)
{
    const genfield::PatchId p = genfield::patchAt(f, x, y);
    return {p.x, p.y};
}

// Half-open tile rectangle [x0, x1) × [y0, y1).
struct Bounds
{
    int64_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool contains(TileKey k) const { return k.x >= x0 && k.x < x1 && k.y >= y0 && k.y < y1; }
};

struct Config
{
    int radius = 1;           // Tiles required around each rider's tile.
    int margin = 1;           // A further ring kept while under maxResident, so an edge does not churn.
    double lookahead = 1.5;   // Seconds of travel. The tiles a rider will cross in that time are required too.
    size_t maxResident = 26;  // Tiles holding collision or a mesh. Required tiles may exceed it (Stats::overBudget).
    size_t maxJobs = 4;       // Running plus finished-but-unapplied builds.
    size_t applyPerTick = 1;  // Finished tiles apply() returns per call.
    bool collision = true;    // Every server and client.
    bool visuals = true;      // Off on a dedicated server.
    int nearDetail = 1;       // Tiles from the viewer kept at full visual detail.
    int detailBias = 0;       // Added to every visual level: this client's own choice, 0 to 2.
    bool bounded = false;     // Stream only inside `bounds`. Outside, the caller supplies ground.
    Bounds bounds;
};

inline std::string validate(const Config& c)
{
    if (c.radius < 0 || c.radius > 8)
        return "radius must be between 0 and 8 tiles";
    if (c.margin < 0 || c.margin > 8)
        return "margin must be between 0 and 8 tiles";
    if (!std::isfinite(c.lookahead) || c.lookahead < 0 || c.lookahead > 10)
        return "lookahead must be between 0 and 10 seconds";
    if (c.maxResident < 1)
        return "maxResident must be at least 1";
    if (c.maxJobs < 1 || c.maxJobs > 64)
        return "maxJobs must be between 1 and 64";
    if (c.applyPerTick < 1)
        return "applyPerTick must be at least 1";
    if (!c.collision && !c.visuals)
        return "build collision, visuals or both";
    if (c.nearDetail < 0 || c.detailBias < 0 || c.detailBias > kMaxLevel)
        return "nearDetail must be at least 0 and detailBias between 0 and 2";
    if (c.bounded && (c.bounds.x1 <= c.bounds.x0 || c.bounds.y1 <= c.bounds.y0))
        return "bounds must hold at least one tile";
    return {};
}

struct Rider
{
    uint32_t id = 0;
    double x = 0, y = 0;   // World position, cm.
    double vx = 0, vy = 0; // Velocity, cm/s. Drives the lookahead.
};

// ---------------------------------------------------------------------------------------------
// Props. One solid layer with stable ids, so an edit has something to remove.

struct Boulder
{
    uint64_t id = 0;
    double x = 0, y = 0, z = 0;
    double radius = 0, height = 0, yaw = 0; // cm, cm, degrees.
    bool operator==(const Boulder&) const = default;
};

inline constexpr genfield::Layer kBoulderLayer{genfield::layerId("StreamBoulder"), 300, 0.05, 0.5, 0.85};

// The tile's boulders, without the removed ids (sorted). Ids are genfield candidate ids.
inline std::vector<Boulder> boulders(const genfield::Field& f, TileKey key, const std::vector<uint64_t>& removed = {})
{
    std::vector<Boulder> out;
    for (const genfield::Candidate& c : genfield::candidates(f, kBoulderLayer, {key.x, key.y}).items)
    {
        genfield::Random rng{genfield::mix(c.id ^ 0xB0u)};
        if (rng.uniform() >= 0.4)
            continue;
        if (std::binary_search(removed.begin(), removed.end(), c.id))
            continue;
        const double radius = 25 + 30 * rng.uniform();
        // Keep the rotated cube footprint off the riding lanes, including the path shoulder.
        const auto& l = f.layout;
        const double path = l.originY + genfield::detail::pathCentre(l, c.x - l.originX);
        if (std::abs(c.y - path) < l.pathHalfWidth + l.pathFeather + 1.31 * radius)
            continue;
        if (f.ground && !f.ground->allowsSolid(c.x, c.y, 1.31 * radius))
            continue;
        const double height = radius * (0.6 + 0.4 * rng.uniform());
        out.push_back({c.id, c.x, c.y, c.z, radius, height, 360 * rng.uniform()});
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// Visual meshes. Level 0 is genfield::build. Level L uses 2^L-cell squares inside the tile, but
// every square on the tile's edge keeps all lattice points along that edge and fans from its
// centre. The edge is therefore the same polyline at every level, and matches the collision.

namespace detail
{
struct P
{
    double x, y, z;
};

// The same face rule as genfield::build: normal by (P1 - P2) × (P0 - P2), swapped to face up.
inline void emit(const genfield::Field& f, std::vector<genfield::Vertex>& out, P a, P b, P c)
{
    auto normal = [](P p0, P p1, P p2) {
        const double ux = p1.x - p2.x, uy = p1.y - p2.y, uz = p1.z - p2.z;
        const double vx = p0.x - p2.x, vy = p0.y - p2.y, vz = p0.z - p2.z;
        return P{uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx};
    };
    P n = normal(a, b, c);
    if (n.z < 0)
        std::swap(b, c), n = normal(a, b, c);
    const double len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    n = {n.x / len, n.y / len, n.z / len};
    const genfield::Rgb colour = genfield::surfaceColour(f, (a.x + b.x + c.x) / 3, (a.y + b.y + c.y) / 3, n.z);
    for (const P& p : {a, b, c})
        out.push_back({float(p.x), float(p.y), float(p.z), float(n.x), float(n.y), float(n.z), colour});
}
} // namespace detail

inline std::vector<genfield::Vertex> visualMesh(const genfield::Field& f, TileKey key, int level)
{
    const genfield::Region r = genfield::patchRegion(f, key.x, key.y);
    const int64_t n = r.x1 - r.x0;
    const int64_t s = int64_t(1) << std::clamp(level, 0, kMaxLevel);
    if (s == 1 || n % s != 0 || n / s < 3)
        return genfield::build(f, r).vertices; // Full detail, or too few cells to coarsen.
    const genfield::Layout& l = f.layout;
    auto at = [&](int64_t i, int64_t j) {
        const double x = genfield::latticeX(l, i), y = genfield::latticeY(l, j);
        return detail::P{x, y, genfield::detail::height(f, x, y)};
    };
    std::vector<genfield::Vertex> out;
    std::vector<detail::P> ring;
    const int64_t m = n / s;
    for (int64_t b = 0; b < m; ++b)
        for (int64_t a = 0; a < m; ++a)
        {
            const int64_t i0 = r.x0 + a * s, j0 = r.y0 + b * s, i1 = i0 + s, j1 = j0 + s;
            const bool south = b == 0, north = b == m - 1, west = a == 0, east = a == m - 1;
            if (!south && !north && !west && !east)
            {
                const detail::P p00 = at(i0, j0), p10 = at(i1, j0), p01 = at(i0, j1), p11 = at(i1, j1);
                if (genfield::risingDiagonal(i0 / s, j0 / s))
                    detail::emit(f, out, p00, p11, p10), detail::emit(f, out, p00, p01, p11);
                else
                    detail::emit(f, out, p00, p01, p10), detail::emit(f, out, p10, p01, p11);
                continue;
            }
            // Counter-clockwise from the south-west corner. A side on the tile's edge keeps every point.
            ring.clear();
            for (int64_t i = i0; i < i1; i += south ? 1 : s)
                ring.push_back(at(i, j0));
            for (int64_t j = j0; j < j1; j += east ? 1 : s)
                ring.push_back(at(i1, j));
            for (int64_t i = i1; i > i0; i -= north ? 1 : s)
                ring.push_back(at(i, j1));
            for (int64_t j = j1; j > j0; j -= west ? 1 : s)
                ring.push_back(at(i0, j));
            const detail::P centre = at(i0 + s / 2, j0 + s / 2);
            for (size_t k = 0; k < ring.size(); ++k)
                detail::emit(f, out, centre, ring[k], ring[(k + 1) % ring.size()]);
        }
    return out;
}

// ---------------------------------------------------------------------------------------------
// Edits. Removed prop ids per tile, with a revision that changes whenever a tile's set changes.

class EditRecord
{
public:
    using Map = std::map<TileKey, std::set<uint64_t>>;

    // Returns false if the id was already removed.
    bool remove(TileKey key, uint64_t id)
    {
        if (!removed_[key].insert(id).second)
            return false;
        ++revisions_[key];
        return true;
    }

    // Replace with a copy from the authority, such as a replicated list. Only tiles whose set
    // changed get a new revision.
    void assign(const Map& next)
    {
        std::set<TileKey> keys;
        for (const auto& [k, ids] : removed_)
            keys.insert(k);
        for (const auto& [k, ids] : next)
            keys.insert(k);
        for (const TileKey& k : keys)
        {
            const auto a = removed_.find(k);
            const auto b = next.find(k);
            const bool hadAny = a != removed_.end() && !a->second.empty(), hasAny = b != next.end() && !b->second.empty();
            if (hadAny != hasAny || (hadAny && a->second != b->second))
                ++revisions_[k];
        }
        removed_.clear();
        for (const auto& [k, ids] : next)
            if (!ids.empty())
                removed_[k] = ids;
    }

    std::vector<uint64_t> removed(TileKey key) const
    {
        const auto it = removed_.find(key);
        return it == removed_.end() ? std::vector<uint64_t>{} : std::vector<uint64_t>(it->second.begin(), it->second.end());
    }
    uint32_t revision(TileKey key) const
    {
        const auto it = revisions_.find(key);
        return it == revisions_.end() ? 0 : it->second;
    }
    const Map& all() const { return removed_; }

private:
    Map removed_;
    std::map<TileKey, uint32_t> revisions_;
};

// ---------------------------------------------------------------------------------------------
// Saved edits. The server keeps removed props across restarts in a small text file. It is
// separate from the Planet journal, which stores simulation steps, not tile props.
//
//   GroundStreamingEdits 1          magic and format version
//   seed 73                         the field seed and generation version it was made for
//   version 1
//   tile -3 0 2 00a1b2... 00ff...   tile x, y, id count, then each removed id in hex
//   end 0123456789abcdef            FNV-1a 64 of every byte before this line
//
// Tiles and ids are written in sorted order, so saving the same record always gives the same
// bytes. A file for another seed, version or format, or one that is truncated or altered, is
// refused whole; the caller then starts with no edits rather than half of them.

inline constexpr uint32_t kEditFormat = 1;

namespace detail
{
inline uint64_t fnv(const std::string& text)
{
    uint64_t h = 0xcbf29ce484222325ull;
    for (unsigned char c : text)
        h = (h ^ c) * 0x100000001b3ull;
    return h;
}
} // namespace detail

inline std::string saveEdits(const EditRecord::Map& edits, uint64_t seed, uint32_t version)
{
    char line[64];
    std::string out = "GroundStreamingEdits " + std::to_string(kEditFormat) + "\n";
    out += "seed " + std::to_string(seed) + "\nversion " + std::to_string(version) + "\n";
    for (const auto& [key, ids] : edits)
    {
        if (ids.empty())
            continue;
        out += "tile " + std::to_string(key.x) + " " + std::to_string(key.y) + " " + std::to_string(ids.size());
        for (uint64_t id : ids)
        {
            std::snprintf(line, sizeof line, " %016llx", static_cast<unsigned long long>(id));
            out += line;
        }
        out += "\n";
    }
    std::snprintf(line, sizeof line, "end %016llx\n", static_cast<unsigned long long>(detail::fnv(out)));
    return out + line;
}

// Parses a saved file. Returns nothing and sets `why` if it is not a complete file for this seed
// and version.
inline std::optional<EditRecord::Map> loadEdits(const std::string& text, uint64_t seed, uint32_t version, std::string* why = nullptr)
{
    auto refuse = [&](const char* reason) {
        if (why)
            *why = reason;
        return std::optional<EditRecord::Map>{};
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
    unsigned long long format = 0, fileSeed = 0, fileVersion = 0;
    if (!(in >> word >> format) || word != "GroundStreamingEdits")
        return refuse("not a ground streaming edit file");
    if (format != kEditFormat)
        return refuse("unsupported edit file format");
    if (!(in >> word >> fileSeed) || word != "seed" || !(in >> word >> fileVersion) || word != "version")
        return refuse("missing seed or version");
    if (fileSeed != seed || fileVersion != version)
        return refuse("the file belongs to another seed or generation version");
    EditRecord::Map out;
    while (in >> word)
    {
        int64_t x = 0, y = 0;
        size_t count = 0;
        if (word != "tile" || !(in >> x >> y >> count) || count == 0 || count > 1000000)
            return refuse("malformed tile line");
        std::set<uint64_t>& ids = out[TileKey{x, y}];
        for (size_t i = 0; i < count; ++i)
        {
            std::string hex;
            if (!(in >> hex) || hex.size() != 16 || hex.find_first_not_of("0123456789abcdef") != std::string::npos)
                return refuse("malformed prop id");
            ids.insert(std::stoull(hex, nullptr, 16));
        }
        if (ids.size() != count)
            return refuse("duplicate prop id");
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// Jobs and results. build(job) is a pure function and safe on any thread.

struct Job
{
    uint64_t ticket = 0;
    TileKey key;
    genfield::Field field;   // Holds an optional shared, immutable genfield::Ground.
    uint64_t token = 0;
    uint32_t revision = 0;
    bool collision = false;  // Build the full-lattice collision surface.
    int level = -1;          // Visual level to build, or -1 for none.
    std::vector<uint64_t> removed;
    std::shared_ptr<std::atomic<bool>> cancelled; // Set when the streamer no longer wants the result.
};

struct TileBuild
{
    uint64_t ticket = 0;
    TileKey key;
    uint64_t token = 0;
    uint32_t revision = 0;
    bool hasCollision = false;
    genfield::Surface collision;            // Full lattice. Rendering may differ; collision never does.
    int level = -1;
    std::vector<genfield::Vertex> visual;   // World-space flat-shaded triangles, or empty.
    std::vector<Boulder> boulders;          // After the job's removals.
    uint64_t checksum = 0;                  // Collision heights and boulders. Equal on every peer.
    uint64_t surface = 0;                   // Collision heights only, so an adapter can skip recooking a boulder-only change.
    bool cancelled = false;
    std::string error;
};

inline uint64_t solidsChecksum(const genfield::Surface& s, const std::vector<Boulder>& stones)
{
    uint64_t h = genfield::checksum(s);
    auto bits = [](double v) {
        uint64_t b;
        std::memcpy(&b, &v, sizeof b);
        return b;
    };
    for (const Boulder& b : stones)
        for (uint64_t v : {b.id, bits(b.x), bits(b.y), bits(b.z), bits(b.radius), bits(b.height)})
            h = genfield::mix(h ^ v);
    return h;
}

inline TileBuild build(const Job& job)
{
    TileBuild out;
    out.ticket = job.ticket, out.key = job.key, out.token = job.token, out.revision = job.revision;
    if (job.cancelled && job.cancelled->load())
        return out.cancelled = true, out;
    out.boulders = boulders(job.field, job.key, job.removed);
    if (job.collision)
    {
        out.collision = genfield::build(job.field, genfield::patchRegion(job.field, job.key.x, job.key.y));
        if (!out.collision.ok())
            return out.error = out.collision.error, out;
        out.hasCollision = true;
        out.surface = genfield::checksum(out.collision);
        out.checksum = solidsChecksum(out.collision, out.boulders);
    }
    if (job.level >= 0)
    {
        out.level = std::min(job.level, kMaxLevel);
        out.visual = out.level == 0 && out.hasCollision ? out.collision.vertices : visualMesh(job.field, job.key, out.level);
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// The streamer. Not thread-safe: call it from one thread (the game thread). Only build() runs
// elsewhere.

enum class JobState : uint8_t
{
    None,
    Queued,
    Running,
    Ready,
};

struct TileState
{
    TileKey key;
    // Applied content.
    bool hasCollision = false;
    uint64_t collisionToken = 0;
    uint32_t collisionRevision = 0;
    uint64_t checksum = 0;
    std::vector<Boulder> boulders;
    int level = -1;
    uint64_t visualToken = 0;
    uint32_t visualRevision = 0;
    // Wanted, recomputed by update().
    bool required = false, retainable = false, riderInside = false;
    int64_t nearest = std::numeric_limits<int64_t>::max(); // Tiles to the nearest rider's tile.
    int wantLevel = -1;
    uint64_t lastRequired = 0;
    // Job.
    JobState job = JobState::None;
    uint64_t ticket = 0;
    std::shared_ptr<std::atomic<bool>> cancel;
    std::shared_ptr<const TileBuild> ready;

    bool resident() const { return hasCollision || level >= 0; }
};

struct Update
{
    std::vector<TileKey> requested, retained, retired;
};

struct Apply
{
    TileKey key;
    std::shared_ptr<const TileBuild> build;
    bool collision = false; // Replace this tile's collision and boulders with build's.
    bool visual = false;    // Replace this tile's visible mesh with build's.
    bool retire = false;    // Remove this tile's collision and mesh, to make room. build is null.
};

enum class Result : uint8_t
{
    Accepted,
    Cancelled, // The streamer stopped wanting it; the ticket no longer matches.
    Stale,     // Older generation or edit revision. The tile builds again.
    Failed,
};

struct Stats
{
    size_t tiles = 0, required = 0, resident = 0, collisionTiles = 0, collisionBodies = 0;
    size_t queued = 0, running = 0, ready = 0;
    size_t appliedLastCall = 0;
    uint64_t applied = 0, evicted = 0, cancelled = 0, dropped = 0, rejectedStale = 0, rejectedCancelled = 0, failed = 0;
    uint64_t overBudget = 0; // Updates where the required tiles alone exceeded maxResident.
    size_t pending() const { return queued + running + ready; }
};

class Streamer
{
public:
    Streamer(Config config, genfield::Field field) : config_(config)
    {
        error_ = validate(config_);
        setField(std::move(field));
    }

    // Empty when the configuration and field are valid. An invalid streamer requests nothing.
    const std::string& error() const { return error_; }
    const Config& config() const { return config_; }
    const genfield::Field& field() const { return field_; }
    uint64_t token() const { return token_; }

    // A new generation: a seed or version change, or a new ground source. Applied tiles keep their
    // collision until their replacement arrives; results from the old generation are refused.
    void setField(genfield::Field field)
    {
        field_ = std::move(field);
        if (std::string e = genfield::validate(field_); !e.empty() && error_.empty())
            error_ = e;
        ++epoch_;
        token_ = genfield::mix(genfield::mix(field_.seed) ^ genfield::mix(uint64_t(field_.version) << 32 ^ epoch_));
    }

    EditRecord& edits() { return edits_; }
    const EditRecord& edits() const { return edits_; }

    Update update(const std::vector<Rider>& riders, std::optional<uint32_t> viewer = {})
    {
        Update out;
        if (!error_.empty())
            return out;
        ++tick_;
        for (auto& [k, t] : tiles_)
            t.required = t.retainable = t.riderInside = false, t.nearest = std::numeric_limits<int64_t>::max();
        std::vector<TileKey> riderTiles;
        std::optional<TileKey> viewTile;
        const int reach = config_.radius + config_.margin;
        for (const Rider& r : riders)
        {
            const TileKey at = tileAt(field_, r.x, r.y);
            riderTiles.push_back(at);
            if (viewer && *viewer == r.id)
                viewTile = at;
            for (int dy = -reach; dy <= reach; ++dy)
                for (int dx = -reach; dx <= reach; ++dx)
                {
                    const TileKey k{at.x + dx, at.y + dy};
                    if (!inBounds(k))
                        continue;
                    if (std::max(std::abs(dx), std::abs(dy)) <= config_.radius)
                        mark(k).required = true;
                    else if (const auto it = tiles_.find(k); it != tiles_.end())
                        it->second.retainable = true;
                }
            // The tiles the rider crosses in the next `lookahead` seconds, sampled every half tile.
            const double reachX = r.vx * config_.lookahead, reachY = r.vy * config_.lookahead;
            const double travel = genfield::dm::hypot(reachX, reachY);
            const int steps = std::isfinite(travel) ? static_cast<int>(std::ceil(std::min(travel, 64 * field_.layout.patchSize) /
                                                                                (field_.layout.patchSize / 2)))
                                                    : 0;
            for (int i = 1; i <= steps; ++i)
            {
                const double t = double(i) / steps;
                if (const TileKey k = tileAt(field_, r.x + reachX * t, r.y + reachY * t); inBounds(k))
                    mark(k).required = true;
            }
        }
        size_t required = 0;
        for (auto& [k, t] : tiles_)
        {
            for (const TileKey& rt : riderTiles)
            {
                t.nearest = std::min(t.nearest, distance(k, rt));
                t.riderInside |= k == rt;
            }
            t.retainable |= t.required;
            if (t.required)
                t.lastRequired = tick_, ++required;
            if (config_.visuals)
            {
                const int64_t d = viewTile ? distance(k, *viewTile) : t.nearest;
                const int64_t coarser = d > config_.nearDetail ? std::min<int64_t>(d - config_.nearDetail, kMaxLevel) : 0;
                t.wantLevel = static_cast<int>(std::min<int64_t>(config_.detailBias + coarser, kMaxLevel));
            }
            const bool needs = t.required && (staleCollision(t) || staleVisual(t));
            if (t.job == JobState::None && needs)
                t.job = JobState::Queued;
            else if (t.job == JobState::Queued && !needs)
                t.job = JobState::None, ++dropped_;
            else if ((t.job == JobState::Running || t.job == JobState::Ready) && !t.retainable)
                cancel(t);
        }
        if (required > config_.maxResident)
            ++overBudget_;
        // Retire whatever left the retain ring, then the least recently required over the limit.
        size_t resident = 0;
        for (auto& [k, t] : tiles_)
        {
            if (t.resident() && !t.retainable)
                retire(t, out.retired);
            resident += t.resident();
        }
        if (resident > config_.maxResident)
        {
            std::vector<TileState*> spare;
            for (auto& [k, t] : tiles_)
                if (t.resident() && !t.required)
                    spare.push_back(&t);
            std::sort(spare.begin(), spare.end(), [](const TileState* a, const TileState* b) {
                return a->lastRequired != b->lastRequired ? a->lastRequired < b->lastRequired : a->key < b->key;
            });
            for (size_t i = 0; i < spare.size() && resident > config_.maxResident; ++i, --resident)
                retire(*spare[i], out.retired);
        }
        for (auto it = tiles_.begin(); it != tiles_.end();)
        {
            const TileState& t = it->second;
            if (t.required && t.job != JobState::None)
                out.requested.push_back(t.key);
            if (t.resident())
                out.retained.push_back(t.key);
            if (!t.resident() && !t.required && t.job == JobState::None)
                it = tiles_.erase(it);
            else
                ++it;
        }
        return out;
    }

    // Jobs to start now, nearest first. Run build(job) anywhere and pass the result to complete().
    std::vector<Job> dispatch()
    {
        std::vector<Job> out;
        size_t busy = 0;
        std::vector<TileState*> queued;
        for (auto& [k, t] : tiles_)
        {
            busy += t.job == JobState::Running || t.job == JobState::Ready;
            if (t.job == JobState::Queued)
                queued.push_back(&t);
        }
        std::sort(queued.begin(), queued.end(), [](const TileState* a, const TileState* b) { return before(*a, *b); });
        for (TileState* t : queued)
        {
            if (busy >= config_.maxJobs)
                break;
            Job j;
            j.ticket = t->ticket = ++nextTicket_;
            j.key = t->key;
            j.field = field_;
            j.token = token_;
            j.revision = edits_.revision(t->key);
            j.collision = staleCollision(*t);
            j.level = staleVisual(*t) ? t->wantLevel : -1;
            j.removed = edits_.removed(t->key);
            j.cancelled = t->cancel = std::make_shared<std::atomic<bool>>(false);
            t->job = JobState::Running;
            ++busy;
            out.push_back(std::move(j));
        }
        return out;
    }

    Result complete(TileBuild b)
    {
        const auto it = tiles_.find(b.key);
        if (it == tiles_.end() || it->second.job != JobState::Running || it->second.ticket != b.ticket || b.cancelled)
            return ++rejectedCancelled_, Result::Cancelled;
        TileState& t = it->second;
        if (b.token != token_ || b.revision != edits_.revision(b.key))
            return reset(t), ++rejectedStale_, Result::Stale;
        if (!b.error.empty())
            return reset(t), ++failed_, Result::Failed;
        t.ready = std::make_shared<const TileBuild>(std::move(b));
        t.job = JobState::Ready;
        return Result::Accepted;
    }

    // At most applyPerTick finished tiles, nearest first. The caller swaps each tile's collision
    // and mesh in the same frame, so the old collision lasts until the new one exists. When a
    // required tile arrives at the residency limit, a spare tile is retired first (retire = true).
    std::vector<Apply> apply()
    {
        std::vector<TileState*> ready;
        for (auto& [k, t] : tiles_)
            if (t.job == JobState::Ready)
                ready.push_back(&t);
        std::sort(ready.begin(), ready.end(), [](const TileState* a, const TileState* b) { return before(*a, *b); });
        std::vector<Apply> out;
        size_t resident = 0;
        for (const auto& [k, t] : tiles_)
            resident += t.resident();
        size_t placed = 0;
        for (TileState* t : ready)
        {
            if (placed >= config_.applyPerTick)
                break;
            if (t->job != JobState::Ready)
                continue; // Retired earlier in this call to make room for a nearer tile.
            const TileBuild& b = *t->ready;
            if (b.token != token_ || b.revision != edits_.revision(t->key))
            {
                reset(*t), ++rejectedStale_;
                continue;
            }
            if (!t->resident() && resident >= config_.maxResident)
            {
                if (!t->required)
                {
                    cancel(*t); // No longer needed, and there is no room for it.
                    continue;
                }
                // Make room by retiring the least recently required spare tile, if any.
                TileState* spare = nullptr;
                for (auto& [k, other] : tiles_)
                    if (other.resident() && !other.required && (!spare || other.lastRequired < spare->lastRequired))
                        spare = &other;
                if (spare)
                {
                    std::vector<TileKey> gone;
                    retire(*spare, gone);
                    out.push_back({gone.front(), nullptr, false, false, true});
                    --resident;
                }
            }
            resident += !t->resident();
            Apply a{t->key, t->ready, b.hasCollision, b.level >= 0};
            if (a.collision)
            {
                t->hasCollision = true;
                t->collisionToken = b.token, t->collisionRevision = b.revision;
                t->checksum = b.checksum;
                t->boulders = b.boulders;
            }
            if (a.visual)
                t->level = b.level, t->visualToken = b.token, t->visualRevision = b.revision;
            reset(*t);
            ++applied_, ++placed;
            out.push_back(std::move(a));
        }
        appliedLastCall_ = placed;
        return out;
    }

    // True where a hoof has ground: outside the streamed bounds (the caller's floor) or on a tile
    // whose collision is applied. Peers that skip collision answer true.
    bool canStand(double x, double y) const { return standable(tileAt(field_, x, y)); }

    bool footingSafe(const std::vector<Rider>& riders) const
    {
        return std::all_of(riders.begin(), riders.end(), [&](const Rider& r) { return canStand(r.x, r.y); });
    }

    // Streamed tiles without collision beside a rider and with no rider inside. Fill each with a
    // solid volume so nobody rides onto missing ground.
    std::vector<TileKey> blockers(const std::vector<Rider>& riders) const
    {
        std::set<TileKey> inside, out;
        for (const Rider& r : riders)
            inside.insert(tileAt(field_, r.x, r.y));
        const int reach = config_.radius + 1;
        for (const TileKey& at : inside)
            for (int dy = -reach; dy <= reach; ++dy)
                for (int dx = -reach; dx <= reach; ++dx)
                    if (const TileKey k{at.x + dx, at.y + dy}; inBounds(k) && !standable(k) && !inside.count(k))
                        out.insert(k);
        return {out.begin(), out.end()};
    }

    const TileState* tile(TileKey k) const
    {
        const auto it = tiles_.find(k);
        return it == tiles_.end() ? nullptr : &it->second;
    }
    const std::map<TileKey, TileState>& tiles() const { return tiles_; }

    Stats stats() const
    {
        Stats s;
        s.tiles = tiles_.size();
        for (const auto& [k, t] : tiles_)
        {
            s.required += t.required;
            s.resident += t.resident();
            if (t.hasCollision)
                ++s.collisionTiles, s.collisionBodies += 1 + t.boulders.size();
            s.queued += t.job == JobState::Queued;
            s.running += t.job == JobState::Running;
            s.ready += t.job == JobState::Ready;
        }
        s.appliedLastCall = appliedLastCall_;
        s.applied = applied_, s.evicted = evicted_, s.cancelled = cancelled_, s.dropped = dropped_;
        s.rejectedStale = rejectedStale_, s.rejectedCancelled = rejectedCancelled_, s.failed = failed_;
        s.overBudget = overBudget_;
        return s;
    }

private:
    bool inBounds(TileKey k) const { return !config_.bounded || config_.bounds.contains(k); }

    bool standable(TileKey k) const
    {
        if (!inBounds(k) || !config_.collision)
            return true;
        const TileState* t = tile(k);
        return t && t->hasCollision;
    }

    TileState& mark(TileKey k)
    {
        TileState& t = tiles_[k];
        t.key = k;
        return t;
    }

    bool staleCollision(const TileState& t) const
    {
        return config_.collision &&
               (!t.hasCollision || t.collisionToken != token_ || t.collisionRevision != edits_.revision(t.key));
    }

    bool staleVisual(const TileState& t) const
    {
        return config_.visuals && (t.level < 0 || t.visualToken != token_ || t.visualRevision != edits_.revision(t.key) ||
                                   t.level != t.wantLevel);
    }

    // Tiles with a rider first, then nearest, then by key, so every run orders work the same way.
    static bool before(const TileState& a, const TileState& b)
    {
        if (a.riderInside != b.riderInside)
            return a.riderInside;
        if (a.nearest != b.nearest)
            return a.nearest < b.nearest;
        return a.key < b.key;
    }

    static void reset(TileState& t)
    {
        t.job = JobState::None;
        t.ticket = 0;
        t.cancel.reset();
        t.ready.reset();
    }

    void cancel(TileState& t)
    {
        if (t.cancel)
            t.cancel->store(true);
        reset(t);
        ++cancelled_;
    }

    void retire(TileState& t, std::vector<TileKey>& out)
    {
        if (t.job == JobState::Running || t.job == JobState::Ready)
            cancel(t);
        else if (t.job == JobState::Queued)
            reset(t), ++dropped_;
        t.hasCollision = false;
        t.collisionToken = 0, t.collisionRevision = 0, t.checksum = 0;
        t.boulders.clear();
        t.level = -1, t.visualToken = 0, t.visualRevision = 0;
        ++evicted_;
        out.push_back(t.key);
    }

    Config config_;
    std::string error_;
    genfield::Field field_;
    uint64_t epoch_ = 0, token_ = 0, tick_ = 0, nextTicket_ = 0;
    EditRecord edits_;
    std::map<TileKey, TileState> tiles_;
    size_t appliedLastCall_ = 0;
    uint64_t applied_ = 0, evicted_ = 0, cancelled_ = 0, dropped_ = 0, rejectedStale_ = 0, rejectedCancelled_ = 0, failed_ = 0;
    uint64_t overBudget_ = 0;
};

} // namespace streaming

GENFIELD_EXACT_END
