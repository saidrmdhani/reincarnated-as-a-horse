#pragma once
// GlobeEntry: from a planet snapshot to a rideable region on continuous ground. Plain C++20 on top
// of PlanetGround.h and GroundStreaming.h, so Tools/GlobeEntry runs the same code offline that the
// Unreal adapter runs.
//
// Region  A temperate land cell that drains to the sea and gathers water from upstream (a
//         watershed), close to a cube-face edge. The region's centre is the point of that edge
//         nearest the cell, kept away from the cube corners. Selection is a pure function of the
//         snapshot and settings; the server picks it and replicates only the cell and edge.
// Chart   A gnomonic tangent plane at the centre: world (x, y) in cm is the direction
//         normalize(centre + (x · east + y · south) / R). Gnomonic projection maps great circles
//         to straight lines, and a cube-face edge is a great circle, so the edge is exactly the
//         line x = 0: tiles with x < 0 sample face A and tiles with x ≥ 0 face B. +X points from
//         face A into face B, +Y is east × up, so the map is not mirrored in Unreal's left-handed
//         view. Within a few km the chart stretches distances by under 1%.
// Height  World Z = lift + (planet ground height − datum), where the planet height is
//         planetground::Ground's (elevation · 100 · reliefScale + fine relief) on the face that
//         owns the direction, and datum is that height at the centre. Height is a function of
//         the direction only, so it is continuous across the face edge, and so are its normals.
// Tiles   The field's lattice is the chart's: 10 m tiles of 50 cm cells, origin at the centre.
//         GroundStreaming builds and evicts them unchanged. Placement ids use chart cells and a
//         seed salted by the region, so they are stable for one region at any step.
// Route   A pale track along y = 0 from the starts on face A, across the edge, onto face B.
//         Both starts sit on dry ground (2 m or more above the sea) with under 30 cm of relief
//         in a 2 m radius. Every point of the route is dry and walkable.
// Far     The far field: a disc of rings around a centre sampled from the same planet without
//         fine relief and sunk below the near ground, so streamed tiles always cover it. Its
//         ridges are the simulation's own cells, so riding towards one reaches that ground.
//
// Units are centimetres and the axes are Unreal's, as in Field.h.
#include "Features/GroundStreaming/Course.h"
#include "Features/GroundStreaming/GroundStreaming.h"
#include "Features/PlanetGround/PlanetGround.h"

#include <array>
#include <memory>
#include <string>
#include <vector>

// Thresholds that place starts and choose regions must round the same on every peer (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace globeentry
{

inline constexpr uint32_t kVersion = 1;

struct Settings
{
    uint32_t seed = 73;
    int depth = 4;
    int step = 240;
    // A small planet: at depth 4 its simulation cells are about 2.8 km apart, so the ridges of a
    // few neighbouring cells stand on the horizon. Relief is scaled down to stay rideable.
    planetground::Scale scale{40000, 0.25, 1};
    double lift = 5000; // World Z of the centre: well above the Entry arena's floor and walls.
};

inline std::string validate(const Settings& s)
{
    if (s.depth < 1 || s.depth > 5)
        return "depth must be between 1 and 5";
    if (s.step < 0 || s.step > 2000)
        return "step must be between 0 and 2000";
    if (!(s.scale.radiusMetres >= 1000) || s.scale.radiusMetres > 1e7 || std::fmod(s.scale.radiusMetres, 10) != 0)
        return "the radius must be a whole number of 10 m between 1 km and 10,000 km";
    if (!(s.scale.reliefScale > 0) || s.scale.reliefScale > 1 || !(s.scale.fineRelief >= 0) || s.scale.fineRelief > 2)
        return "reliefScale must be in (0, 1] and fineRelief in [0, 2]";
    if (!std::isfinite(s.lift) || std::abs(s.lift) > 1e6)
        return "lift must be finite and within 10 km";
    return {};
}

// ---------------------------------------------------------------------------------------------
// Cube faces and edges. Face f is planet::cube's: axis f % 3, positive for f < 3.

inline int faceAxis(int f) { return f % 3; }
inline double faceSign(int f) { return f < 3 ? 1 : -1; }
inline double axis(planet::V p, int a) { return a == 0 ? p.x : a == 1 ? p.y : p.z; }
inline planet::V unitAxis(int a, double s) { return a == 0 ? planet::V{s, 0, 0} : a == 1 ? planet::V{0, s, 0} : planet::V{0, 0, s}; }

struct Edge
{
    int a = 0, b = 1; // The two faces. The route starts on a and rides onto b.
};

// The 24 ordered pairs of adjacent faces, in a fixed order. An edge index names one of them.
inline const std::array<Edge, 24>& edges()
{
    static const std::array<Edge, 24> list = [] {
        std::array<Edge, 24> out{};
        size_t n = 0;
        for (int a = 0; a < 6; ++a)
            for (int b = 0; b < 6; ++b)
                if (faceAxis(a) != faceAxis(b))
                    out[n++] = {a, b};
        return out;
    }();
    return list;
}

// Unit normal of the plane holding the edge between faces a and b, pointing into a.
inline planet::V edgeNormal(const Edge& e)
{
    const planet::V n = unitAxis(faceAxis(e.a), faceSign(e.a)) - unitAxis(faceAxis(e.b), faceSign(e.b));
    return n * (1 / std::sqrt(2.0));
}

// How far along the edge a point is: |third coordinate| / edge coordinate, 0 at the middle of the
// edge and 1 at a cube corner.
inline double alongEdge(const Edge& e, planet::V q)
{
    const int c = 3 - faceAxis(e.a) - faceAxis(e.b);
    const double on = faceSign(e.a) * axis(q, faceAxis(e.a));
    return on > 0 ? std::abs(axis(q, c)) / on : 1e9;
}

// ---------------------------------------------------------------------------------------------
// The chart and its ground.

inline double cmPerRadian(const Settings& s) { return s.scale.radiusMetres * 100; }

struct Basis
{
    planet::V centre{1, 0, 0}, east{0, 1, 0}, south{0, 0, 1}; // Unit; up is centre.
};

// The chart basis at a point of an edge: east crosses from face a into face b.
inline Basis basisOn(const Edge& e, planet::V centre)
{
    Basis b;
    b.centre = centre;
    b.east = edgeNormal(e) * -1;
    b.south = b.east.cross(b.centre); // east × up: +Y to the right of +X when seen from above in Unreal.
    return b;
}

inline planet::V direction(const Basis& b, double R, double x, double y)
{
    return (b.centre + b.east * (x / R) + b.south * (y / R)).unit();
}

// Where a direction lands on the chart. Only meaningful for directions within 90° of the centre.
inline void chartOf(const Basis& b, double R, planet::V p, double& x, double& y)
{
    const double d = p.dot(b.centre);
    x = R * p.dot(b.east) / d;
    y = R * p.dot(b.south) / d;
}

class ChartGround final : public genfield::Ground
{
public:
    ChartGround(planetground::Snapshot snapshot, const Settings& settings, const Basis& basis)
        : Snap(std::move(snapshot)), Set(settings), B(basis), R(cmPerRadian(settings))
    {
        const double S = planetground::cmPerFaceUnit(Set.scale);
        for (int f = 0; f < 6; ++f)
        {
            // Hint each face at the centre's face coordinates. Any hint gives the same answers;
            // a near one only shortens the search for the containing cell.
            const int a = faceAxis(f);
            const double on = axis(B.centre, a);
            const bool facing = on * faceSign(f) > 1e-6;
            const double hu = facing ? axis(B.centre, (a + 1) % 3) / on * S : 0, hv = facing ? axis(B.centre, (a + 2) % 3) / on * S : 0;
            Faces[size_t(f)] = std::make_shared<planetground::Ground>(Snap, f, Set.scale, 0.0, hu, hv);
        }
        Datum = planetHeight(0, 0);
    }

    double height(double x, double y) const override { return Set.lift + planetHeight(x, y) - Datum; }

    void weights(double x, double y, genfield::Sample& out) const override
    {
        const Local at = local(x, y);
        Faces[size_t(at.face)]->weights(at.x, at.y, out);
        out.path = trail(y);
    }

    // The planet ground without fine relief, as a world Z. The far field samples this.
    double broadHeight(double x, double y) const
    {
        const Local at = local(x, y);
        const planetground::Readout r = Faces[size_t(at.face)]->readout(at.x, at.y);
        return Set.lift + r.elevation * 100 * Set.scale.reliefScale - Datum;
    }

    planetground::Readout readout(double x, double y) const
    {
        const Local at = local(x, y);
        return Faces[size_t(at.face)]->readout(at.x, at.y);
    }

    int faceAt(double x, double y) const { return local(x, y).face; }
    planet::V directionAt(double x, double y) const { return direction(B, R, x, y); }
    const Basis& basis() const { return B; }
    const Settings& settings() const { return Set; }
    const planetground::Snapshot& snapshot() const { return Snap; }
    double datum() const { return Datum; }
    const planetground::Ground& face(int f) const { return *Faces[size_t(f)]; }

    // The pale track along y = 0.
    static constexpr double kTrailHalfWidth = 110, kTrailFeather = 70;
    static double trail(double y) { return 1 - genfield::detail::smoothstep(kTrailHalfWidth, kTrailHalfWidth + kTrailFeather, std::abs(y)); }

private:
    struct Local
    {
        int face = 0;
        double x = 0, y = 0; // Face coordinates in cm (u · S, v · S).
    };

    Local local(double x, double y) const
    {
        const planetground::Anchor a = planetground::surfaceOf(direction(B, R, x, y));
        const double S = planetground::cmPerFaceUnit(Set.scale);
        return {a.face, a.u * S, a.v * S};
    }

    double planetHeight(double x, double y) const
    {
        const Local at = local(x, y);
        return Faces[size_t(at.face)]->height(at.x, at.y);
    }

    planetground::Snapshot Snap;
    Settings Set;
    Basis B;
    double R;
    double Datum = 0;
    std::array<std::shared_ptr<const planetground::Ground>, 6> Faces;
};

// ---------------------------------------------------------------------------------------------
// The region: where to ride, the field to stream and the starts.

struct Start
{
    double x = 0, y = 0, z = 0; // World position of the ground under the horse.
    double yaw = 0;             // Degrees; 0 faces +X, along the route onto face B.
};

struct Region
{
    std::string error;
    Settings settings;
    int cell = -1, edge = -1, down = -1;
    int area = 0;
    double elevation = 0, temperature = 0, rain = 0; // Of the cell, metres and °C.
    Edge faces;
    Basis basis;
    uint64_t fieldSeed = 0;
    std::shared_ptr<const ChartGround> ground;
    std::vector<Start> starts;
    double routeFrom = 0, routeTo = 0; // World X along y = 0.
    bool ok() const { return error.empty(); }
};

inline Region refused(std::string why)
{
    Region r;
    r.error = std::move(why);
    return r;
}

// Route and start rules.
inline constexpr double kRouteAhead = 6000;  // The route ends this far beyond the edge.
inline constexpr double kStartBack = 6000;   // The nominal start: this far before the edge.
inline constexpr double kStartSearch = 16000; // Starts are searched up to this far before the edge.
inline constexpr double kLane = 200;         // Starts stand this far either side of the track.
inline constexpr double kStartRowSpacing = 500;
inline constexpr size_t kStartCount = 4;
inline constexpr double kLaneClear = 100;    // Boulders keep at least this far beyond each lane.
inline constexpr double kFlatRadius = 200;   // Footprint checked around a start.
inline constexpr double kFlatRange = 30;     // Most relief allowed in it, cm.
inline constexpr double kDryElevation = 2;   // Metres above the sea; planet exclusion is 0 above it.
inline constexpr double kMinWalkNz = 0.8;    // About 37°, under the horse's 44.8° walkable limit.
inline constexpr double kCornerLimit = 0.7;  // Region centres keep this far from cube corners.

inline genfield::Field fieldFor(const Region& r)
{
    genfield::Field f;
    f.seed = r.fieldSeed;
    f.preset = genfield::Preset::Flat; // Unused with a ground.
    genfield::Layout& l = f.layout;
    l.originX = 0, l.originY = 0;      // Tile (0, y) starts at the face edge.
    l.patchesX = 24, l.patchesY = 4;   // Not a bound: streaming covers any tile. Validation only.
    l.baseZ = r.settings.lift;
    // A straight path along y = 0. With a ground the layout's path only keeps boulders
    // (streaming::boulders) away, so it is wide enough to clear both lanes and a horse in each.
    l.pathY = 0, l.pathBend = 0, l.pathHalfWidth = kLane + kLaneClear, l.pathFeather = ChartGround::kTrailFeather;
    f.ground = r.ground;
    return f;
}

inline bool dry(const genfield::Sample& s) { return s.exclusion < 0.01; }

// True when a horse can stand at (x, y): dry, with under kFlatRange of relief within kFlatRadius
// and gentle at the centre.
inline bool flatAndDry(const genfield::Field& f, double x, double y, double* z = nullptr)
{
    const genfield::Sample c = genfield::sample(f, x, y);
    if (!dry(c) || c.nz < 0.95)
        return false;
    double lo = c.height, hi = c.height;
    for (double dy = -kFlatRadius; dy <= kFlatRadius; dy += 50)
        for (double dx = -kFlatRadius; dx <= kFlatRadius; dx += 50)
        {
            if (dx * dx + dy * dy > kFlatRadius * kFlatRadius)
                continue;
            const double h = genfield::detail::height(f, x + dx, y + dy);
            lo = std::min(lo, h), hi = std::max(hi, h);
            if (hi - lo > kFlatRange)
                return false;
        }
    if (z)
        *z = genfield::surfaceHeight(f, x, y);
    return true;
}

// Every 50 cm of the route on the track and both lanes is dry and walkable. Empty when it is.
inline std::string checkRoute(const genfield::Field& f, double from, double to)
{
    for (double x = from; x <= to; x += 50)
        for (double y : {-kLane, 0.0, kLane})
        {
            const genfield::Sample s = genfield::sample(f, x, y);
            if (!dry(s))
                return "the route is wet at x " + std::to_string(int(x));
            if (s.nz < kMinWalkNz)
                return "the route is too steep at x " + std::to_string(int(x));
        }
    return {};
}

// The region on `edge` nearest `cell`, with its starts and route. Pure: the server and every client
// build the same region from the same snapshot, settings, cell and edge.
inline Region regionAt(const planetground::Snapshot& snap, const Settings& settings, int cell, int edge)
{
    Region r;
    r.settings = settings;
    r.cell = cell, r.edge = edge;
    if (std::string e = validate(settings); !e.empty())
        return r.error = e, r;
    if (!snap.world || snap.world->size() == 0)
        return r.error = "the snapshot has no world", r;
    if (cell < 0 || cell >= snap.world->size() || edge < 0 || edge >= int(edges().size()))
        return r.error = "the cell or edge is out of range", r;
    const planet::World& w = *snap.world;
    const planet::Cell& c = w.cells[size_t(cell)];
    r.down = c.down, r.area = c.area, r.elevation = c.h, r.temperature = c.temp, r.rain = c.meanRain;
    r.faces = edges()[size_t(edge)];
    const planet::V p = w.grid.points[size_t(cell)];
    const planet::V n = edgeNormal(r.faces);
    const planet::V onPlane = p - n * p.dot(n);
    if (!(onPlane.length() > 1e-9))
        return r.error = "the cell is a pole of the edge plane", r;
    const planet::V centre = onPlane.unit();
    if (!(alongEdge(r.faces, centre) <= kCornerLimit))
        return r.error = "the nearest point of that edge is too close to a cube corner or on the far side", r;
    r.basis = basisOn(r.faces, centre);
    r.ground = std::make_shared<ChartGround>(snap, settings, r.basis);
    r.fieldSeed = genfield::mix(genfield::mix(uint64_t(settings.seed) ^ (uint64_t(kVersion) << 32)) ^
                                genfield::mix(uint64_t(cell) * 64 + uint64_t(edge)));
    const genfield::Field f = fieldFor(r);
    if (std::string e = genfield::validate(f); !e.empty())
        return r.error = e, r;
    // A pair of lanes at each row keeps four riders facing the route with room to move.
    if (r.ground->faceAt(-100, 0) != r.faces.a || r.ground->faceAt(100, 0) != r.faces.b)
        return r.error = "the chart does not cross from face a to face b at x = 0", r;
    for (double x = -kStartBack; x >= -kStartSearch && r.starts.size() < kStartCount; x -= kStartRowSpacing)
    {
        double za = 0, zb = 0;
        if (flatAndDry(f, x, -kLane, &za) && flatAndDry(f, x, kLane, &zb) && r.ground->faceAt(x, 0) == r.faces.a &&
            checkRoute(f, x, r.starts.empty() ? kRouteAhead : r.starts.back().x).empty())
        {
            r.starts.push_back({x, -kLane, za, 0});
            r.starts.push_back({x, kLane, zb, 0});
        }
    }
    if (r.starts.size() != kStartCount)
        return r.error = "no connected, flat, dry starts for four riders within 160 m of the edge", r;
    r.routeFrom = r.starts.back().x, r.routeTo = kRouteAhead;
    return r;
}

// Watershed score of a cell, or a negative value when it cannot hold a region.
inline double watershedScore(const planet::Cell& c)
{
    if (c.h < 20 || c.h > 1500 || c.temp < 6 || c.temp > 18 || c.down < 0 || c.area < 2)
        return -1;
    return 1 + 10 * c.meanRain + 0.1 * genfield::dm::log(double(c.area)) - std::abs(c.temp - 12) * 0.02 - c.h * 0.0001;
}

// The edge nearest a cell's point, and its angular distance in radians. -1 when no edge is usable.
inline int nearestEdge(planet::V p, double* distance = nullptr)
{
    int best = -1;
    double nearest = 1e9;
    for (int i = 0; i < int(edges().size()); ++i)
    {
        const Edge& e = edges()[size_t(i)];
        if (planetground::surfaceOf(p).face != e.a)
            continue; // Start on the cell's own face.
        const planet::V n = edgeNormal(e);
        const double off = p.dot(n);
        const planet::V q = p - n * off;
        if (!(q.length() > 1e-9) || !(alongEdge(e, q.unit()) <= kCornerLimit))
            continue;
        const double d = genfield::dm::atan2(std::abs(off), q.length());
        if (d < nearest)
            nearest = d, best = i;
    }
    if (distance)
        *distance = nearest;
    return best;
}

// The best watershed region of a snapshot: candidates by score, the first whose region builds.
// Deterministic for a snapshot and settings; ties go to the lower cell index.
inline Region chooseRegion(const planetground::Snapshot& snap, const Settings& settings)
{
    if (std::string e = validate(settings); !e.empty())
        return refused(e);
    if (!snap.world || snap.world->size() == 0)
        return refused("the snapshot has no world");
    const planet::World& w = *snap.world;
    // Mean spacing of simulation cells, radians: their Voronoi areas cover the sphere.
    const double spacing = std::sqrt(4 * 3.14159265358979323846 / w.size());
    struct Candidate
    {
        double score;
        int cell, edge;
    };
    std::vector<Candidate> list;
    for (int i = 0; i < w.size(); ++i)
    {
        const double s = watershedScore(w.cells[size_t(i)]);
        if (s < 0)
            continue;
        double d = 0;
        const int e = nearestEdge(w.grid.points[size_t(i)], &d);
        if (e < 0 || d > 0.75 * spacing)
            continue;
        list.push_back({s - 0.5 * d / spacing, i, e});
    }
    std::stable_sort(list.begin(), list.end(), [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
    std::string why = "no temperate watershed cell lies near a cube-face edge";
    for (size_t k = 0; k < list.size() && k < 64; ++k)
    {
        Region r = regionAt(snap, settings, list[k].cell, list[k].edge);
        if (r.ok())
            return r;
        why = "no candidate region was rideable; the best failed: " + r.error;
    }
    return refused(why);
}

// A fingerprint of the region's choice and its starts, for logs and peers.
inline uint64_t digest(const Region& r)
{
    uint64_t h = genfield::mix(r.fieldSeed ^ genfield::mix(uint64_t(r.cell) ^ (uint64_t(r.edge) << 32)));
    auto bits = [](double v) {
        uint64_t b;
        std::memcpy(&b, &v, sizeof b);
        return b;
    };
    for (const Start& s : r.starts)
        for (double v : {s.x, s.y, s.z})
            h = genfield::mix(h ^ bits(v));
    for (double v : {r.basis.centre.x, r.basis.centre.y, r.basis.centre.z})
        h = genfield::mix(h ^ bits(v));
    return h;
}

// ---------------------------------------------------------------------------------------------
// Streaming settings for the region: the course's budget (Course.h), unbounded.

inline constexpr size_t kMaxResident = 30; // Two separated riders need 22; the starts add up to 6 while unreached.

inline void tune(streaming::Config& c)
{
    c.bounded = false; // Planet ground everywhere.
    c.maxResident = kMaxResident;
}

inline streaming::Config streamConfig(bool server, int detailBias)
{
    streaming::Config c = streamcourse::config(server, detailBias);
    tune(c);
    return c;
}

// ---------------------------------------------------------------------------------------------
// The far field.

struct FarSpec
{
    double firstRing = 1500;  // cm
    double growth = 1.22;     // Each ring this much farther out.
    double outer = 1200000;   // 12 km
    int bearings = 48;
    double sink = 80;         // cm below the broad ground at the centre...
    double sinkPerCm = 0.004; // ...plus this much per cm of distance, so coarse chords stay under.
    double hazeFrom = 200000, hazeTo = 1200000;
};

struct FarPoint
{
    double x = 0, y = 0, z = 0;
    double sink = 0; // z = broadHeight(x, y) − sink.
};

struct Far
{
    double cx = 0, cy = 0;
    std::vector<FarPoint> points;      // Centre first, then ring by ring, `bearings` per ring.
    std::vector<genfield::Vertex> mesh; // Flat-shaded triangles, world space.
};

inline Far farField(const ChartGround& g, double cx, double cy, const FarSpec& spec = {})
{
    Far out;
    out.cx = cx, out.cy = cy;
    std::vector<double> radii{0};
    for (double r = spec.firstRing; r <= spec.outer * 1.0000001; r *= spec.growth)
        radii.push_back(r);
    if (radii.back() < spec.outer)
        radii.push_back(spec.outer);
    const int n = std::max(spec.bearings, 3);
    auto point = [&](double r, double x, double y) {
        const double sink = spec.sink + spec.sinkPerCm * r;
        return FarPoint{x, y, g.broadHeight(x, y) - sink, sink};
    };
    out.points.push_back(point(0, cx, cy));
    for (size_t k = 1; k < radii.size(); ++k)
        for (int b = 0; b < n; ++b)
        {
            const double t = 2 * 3.14159265358979323846 * (b + 0.5 * double(k % 2)) / n;
            const double x = cx + radii[k] * genfield::dm::cos(t), y = cy + radii[k] * genfield::dm::sin(t);
            out.points.push_back(point(radii[k], x, y));
        }
    auto at = [&](size_t ring, int b) -> const FarPoint& {
        return ring == 0 ? out.points[0] : out.points[1 + (ring - 1) * size_t(n) + size_t((b % n + n) % n)];
    };
    // Flat-shaded and face up, as genfield::build, coloured from the planet's weights at the
    // face centre and faded towards the sky's pale blue-grey with distance.
    auto emit = [&](FarPoint a, FarPoint b, FarPoint c) {
        auto normal = [](const FarPoint& p0, const FarPoint& p1, const FarPoint& p2) {
            const double ux = p1.x - p2.x, uy = p1.y - p2.y, uz = p1.z - p2.z;
            const double vx = p0.x - p2.x, vy = p0.y - p2.y, vz = p0.z - p2.z;
            return planet::V{uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx};
        };
        planet::V nrm = normal(a, b, c);
        if (nrm.z < 0)
            std::swap(b, c), nrm = normal(a, b, c);
        nrm = nrm.unit();
        const double mx = (a.x + b.x + c.x) / 3, my = (a.y + b.y + c.y) / 3;
        genfield::Sample s;
        g.weights(mx, my, s);
        s.path = 0;
        genfield::Rgb col = genfield::surfaceColour(s, nrm.z);
        const double t = 0.6 * genfield::detail::smoothstep(spec.hazeFrom, spec.hazeTo, genfield::dm::hypot(mx - cx, my - cy));
        col.r = uint8_t(std::lround(genfield::detail::lerp(col.r, 0xB4, t)));
        col.g = uint8_t(std::lround(genfield::detail::lerp(col.g, 0xC2, t)));
        col.b = uint8_t(std::lround(genfield::detail::lerp(col.b, 0xCE, t)));
        for (const FarPoint* p : {&a, &b, &c})
            out.mesh.push_back({float(p->x), float(p->y), float(p->z), float(nrm.x), float(nrm.y), float(nrm.z), col});
    };
    // Ring k is turned by half a bearing when k is odd, so each band splits into even triangles.
    for (int b = 0; b < n; ++b)
        emit(at(0, 0), at(1, b), at(1, b + 1));
    for (size_t k = 1; k + 1 < radii.size(); ++k)
        for (int b = 0; b < n; ++b)
        {
            if (k % 2 == 0) // Outer point b lies between inner b and b + 1.
                emit(at(k, b), at(k, b + 1), at(k + 1, b)), emit(at(k, b + 1), at(k + 1, b + 1), at(k + 1, b));
            else // Inner point b lies between outer b and b + 1.
                emit(at(k + 1, b), at(k + 1, b + 1), at(k, b)), emit(at(k, b), at(k, b + 1), at(k + 1, b + 1));
        }
    return out;
}

} // namespace globeentry

GENFIELD_EXACT_END
