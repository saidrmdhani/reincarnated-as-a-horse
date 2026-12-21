#pragma once
// MeadowReview: one reproducible meadow and a review ride for the Paddock (#4). Plain C++20 with no
// Unreal types, so Tools/MeadowReview/tests.cpp checks the same data every peer uses.
//
// It composes the world-generation slices and adds nothing they already own:
//   GenerationField  the ground: a quiet flat centre, a rounded hill with runout on the right and
//                    a pale path that curves left toward the farm;
//   BiomeRecipes     grass, flowers, stones, rocks, firs and deadwood from the AlpineMeadow preset,
//                    with authored clearings that keep the centre, the lineup and the route open,
//                    so rock and pine groups stand at the edges;
//   MeadowVista      the afternoon light, the snowy backdrop and the red stable and windmill;
//   HorseStyles      the review outfits, by bit, applied only when staging is asked for.
//
// Units and axes match the field: centimetres, Unreal world axes (+X forward along the ride, +Y
// right, +Z up). A yaw is in degrees about +Z, 0 facing +X. The built-in arena is 100 m square,
// centred on the origin, so the field covers 80 × 90 m of it and the farm stands on the arena floor
// ahead of the field's far edge.
#include "Features/BiomeRecipes/BiomeRecipes.h"
#include "Features/MeadowVista/Vista.h"
#include <array>
#include <cstdio>

// Placement thresholds must round the same on every peer: no FMA contraction (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace review
{

// Changing any number below changes the reviewed scene. Bump with it, so captures name their scene.
inline constexpr uint32_t kVersion = 2;
inline constexpr uint64_t kSeed = 70;
inline constexpr double kHour = 16;
inline constexpr double kPi = 3.14159265358979323846;

inline double radians(double d) { return d * kPi / 180; }

// ---------------------------------------------------------------------------------------------
// Ground. Only Layout values: the generation field draws it exactly as for any other caller.

inline genfield::Field field()
{
    genfield::Field f;
    f.seed = kSeed;
    f.preset = genfield::Preset::Hill;
    genfield::Layout& l = f.layout;
    l.originX = -4800, l.originY = -4500;
    l.patchSize = 1000, l.patchesX = 8, l.patchesY = 9; // 80 × 90 m, x -48..32 m, y -45..45 m.
    l.cell = 50, l.baseZ = 2, l.runout = 300;
    l.relief = 6; // Low noise relief: the centre reads flat at a walk.
    // The hill: 4.2 m high, 17 m in radius, ahead and to the right of the starts.
    l.hillX = 5700, l.hillY = 6600, l.hillRadius = 1700, l.hillHeight = 420; // World (900, 2100).
    // The path enters behind the starts at world y -18 m, swings right through the centre and curves
    // left again to meet the paddock fence head on.
    l.pathY = 2700, l.pathHalfWidth = 120, l.pathFeather = 80, l.pathBend = 1800;
    // No keep-out in this scene: move the marked circle far outside the field.
    l.keepOutX = -100000, l.keepOutY = -100000, l.keepOutRadius = 150;
    return f;
}

struct Point
{
    double x = 0, y = 0;
};

inline Point local(const genfield::Field& f, double x, double y) { return {x - f.layout.originX, y - f.layout.originY}; }

// World Y of the path's centre line at world X.
inline double pathY(const genfield::Field& f, double x)
{
    const genfield::Layout& l = f.layout;
    return l.originY + genfield::detail::pathCentre(l, std::clamp(x - l.originX, 0.0, l.patchesX * l.patchSize));
}

inline Point hillTop(const genfield::Field& f) { return {f.layout.originX + f.layout.hillX, f.layout.originY + f.layout.hillY}; }

// ---------------------------------------------------------------------------------------------
// Farm and light, from MeadowVista. The fence faces the path's far end.

inline vista::Place farmPlace() { return {3850, -1500, 0}; }
inline vista::Wind wind() { return {35, 0.5}; }

// ---------------------------------------------------------------------------------------------
// Staging.

// HorseStyles outfit bits, in the order of HorseStyles.cpp's StyleNames.
enum Outfit : uint16_t
{
    Bare = 0,
    Crown = 1 << 0,
    Sombrero = 1 << 1,
    Bandana = 1 << 8,
};

enum class Gait : uint8_t { Walk, Trot, Canter, Gallop }; // EHorseGait's order.

struct Pose
{
    const char* role = "";
    uint16_t outfit = Bare;
    double x = 0, y = 0, yaw = 0;
    Gait gait = Gait::Walk;
};

// Four review starts on the flat centre, beside the path and facing the hill, then a second row for
// horses five to eight. A horse that joins takes the first free one; a ninth and later keep the
// arena's own start.
inline constexpr size_t kReviewStarts = 4;

inline std::array<Pose, 8> starts()
{
    return {{
        {"Start 1", Bare, -2400, 300, -15, Gait::Walk},
        {"Start 2", Bare, -2400, 650, -15, Gait::Walk},
        {"Start 3", Bare, -2400, 1000, -15, Gait::Walk},
        {"Start 4", Bare, -2400, 1350, -15, Gait::Walk},
        {"Spare 5", Bare, -3000, 300, -15, Gait::Walk},
        {"Spare 6", Bare, -3000, 650, -15, Gait::Walk},
        {"Spare 7", Bare, -3000, 1000, -15, Gait::Walk},
        {"Spare 8", Bare, -3000, 1350, -15, Gait::Walk},
    }};
}

// The reference composition, seen from the first horse's chase camera: bare Naqeeb low in the
// foreground, a crown trotting on the left, a red bandana bounding down the hill in the distance and
// a sombrero on the right. The sombrero's body turns back toward the camera until #6 adds gaze.
inline std::array<Pose, 4> lineup()
{
    return {{
        {"Naqeeb, bare, foreground", Bare, -2400, 300, -15, Gait::Walk},
        {"Crown, trotting left", Crown, -1300, -250, -5, Gait::Trot},
        {"Bandana, down the hill", Bandana, 150, 1500, -141, Gait::Gallop},
        {"Sombrero, right, looking back", Sombrero, -1500, 1300, -142, Gait::Walk},
    }};
}

// The review route through the busiest view, ridden from the first start: across the centre, over
// the crest, down the runout on the right, back through a reverse angle and a close pass, then along
// the path to the fence and home.
struct Waypoint
{
    const char* name = "";
    double x = 0, y = 0;
    Gait gait = Gait::Walk;
};

inline std::vector<Waypoint> route()
{
    return {
        {"Start", -2400, 300, Gait::Walk},
        {"Centre", -900, 700, Gait::Trot},
        {"Crest", 900, 2100, Gait::Canter},
        {"Runout", 1700, 3500, Gait::Gallop},
        {"Reverse angle", -300, 2700, Gait::Canter},
        {"Close pass", -1700, 950, Gait::Trot},
        {"Path", -500, 0, Gait::Canter},
        {"Bend", 1500, -1000, Gait::Gallop},
        {"Fence", 2900, -1760, Gait::Trot},
        {"Home", -2400, 300, Gait::Canter},
    };
}

// The ride for each of the four review riders in MeadowReviewProbe: the route forward for the first
// and third, backward for the second and fourth, leaving from and returning to the rider's own start,
// so riders meet head on and four horses never converge on one spot.
inline std::vector<Waypoint> leg(size_t rider)
{
    std::vector<Waypoint> r = route();
    if (rider % 2)
        std::reverse(r.begin(), r.end());
    const Pose start = starts()[std::min(rider, kReviewStarts - 1)];
    r.front().x = r.back().x = start.x;
    r.front().y = r.back().y = start.y;
    r.front().name = r.back().name = start.role;
    return r;
}

// ---------------------------------------------------------------------------------------------
// Biome. AlpineMeadow with authored clearings, in field-local coordinates as BiomeRecipes takes them.

inline constexpr double kRouteClearance = 320; // Half width of the corridor kept free of solids along the route.

inline std::vector<biome::Override> clearings(const genfield::Field& f = field())
{
    std::vector<biome::Override> out;
    auto add = [&](const char* name, double x0, double y0, double x1, double y1, double halfWidth) {
        const Point a = local(f, x0, y0), b = local(f, x1, y1);
        out.push_back({name, a.x, a.y, b.x, b.y, halfWidth, true, true, false});
    };
    // The quiet centre: no solids or shrubs between the starts and the hill, grass and flowers kept.
    add("QuietCentre", -3300, 650, 300, 650, 1650);
    // The bandana's run down the hill toward the camera.
    add("HillRun", 900, 2100, -100, 1200, 450);
    const std::vector<Waypoint> r = route();
    for (size_t i = 0; i + 1 < r.size(); ++i)
        add("Route", r[i].x, r[i].y, r[i + 1].x, r[i + 1].y, kRouteClearance);
    // The other riders' ways out of and back to their own starts.
    for (size_t rider = 1; rider < kReviewStarts; ++rider)
    {
        const std::vector<Waypoint> l = leg(rider);
        add("Leave", l[0].x, l[0].y, l[1].x, l[1].y, kRouteClearance);
        add("Return", l[l.size() - 2].x, l[l.size() - 2].y, l.back().x, l.back().y, kRouteClearance);
    }
    return out;
}

inline biome::Recipe recipe(const genfield::Field& f = field()) { return biome::single(biome::alpineMeadow(), clearings(f)); }

// ---------------------------------------------------------------------------------------------
// Camera. The existing chase camera (RideNaqeeb.cpp and Pasture.cpp) and an opt-in capture framing
// that keeps its yaw and field of view but moves the boom so the ears and hooves land on the
// reference lines.

struct Camera
{
    double arm = 570;        // USpringArmComponent::TargetArmLength.
    double offsetZ = 38;     // TargetOffset.Z, world space, above the capsule centre.
    double pitch = -16;      // Boom relative pitch.
    double yaw = 28;         // Boom relative yaw.
    double fov = 90;         // Horizontal, at a walk. RideNaqeeb widens it to 99 at a gallop.
    double aspect = 16.0 / 9;
};

inline constexpr double kCapsuleHalfHeight = 88; // ACharacter's default capsule; the horse stands on its base.
inline constexpr double kEarsLine = 0.41, kHoofLine = 0.96; // Down the 16:9 frame.

// Naqeeb's ear tips and hooves, from Art/Naqeeb-Diorama.blend's pose, in horse space: +X forward,
// +Y right, Z up from the ground. Blender faces -X; RideNaqeeb turns the mesh 180 degrees.
inline constexpr double kEars[2][3] = {{124, 8, 221}, {133, -8, 221}};
inline constexpr double kHooves[4][3] = {{46, 17, 0}, {84, -17, 0}, {-14, 17, 0}, {-91, -17, 0}};

struct View
{
    double x = 0, y = 0, z = 0;        // Camera position.
    double fx = 1, fy = 0, fz = 0;     // Forward.
    double rx = 0, ry = 1, rz = 0;     // Right.
    double ux = 0, uy = 0, uz = 1;     // Up.
    double tanHalf = 1;                // tan(horizontal fov / 2).
    double aspect = 16.0 / 9;
};

// The camera for a horse standing at (x, y) on ground z, facing yaw. No lag and no probe collision:
// the settled view of a horse at rest.
inline View chaseView(const Camera& c, double x, double y, double groundZ, double yaw)
{
    View v;
    const double p = radians(c.pitch), w = radians(yaw + c.yaw);
    v.fx = genfield::dm::cos(p) * genfield::dm::cos(w), v.fy = genfield::dm::cos(p) * genfield::dm::sin(w), v.fz = genfield::dm::sin(p);
    v.rx = -genfield::dm::sin(w), v.ry = genfield::dm::cos(w), v.rz = 0;
    v.ux = -genfield::dm::sin(p) * genfield::dm::cos(w), v.uy = -genfield::dm::sin(p) * genfield::dm::sin(w), v.uz = genfield::dm::cos(p);
    const double ox = x, oy = y, oz = groundZ + kCapsuleHalfHeight + c.offsetZ;
    v.x = ox - v.fx * c.arm, v.y = oy - v.fy * c.arm, v.z = oz - v.fz * c.arm;
    v.tanHalf = genfield::dm::tan(radians(c.fov / 2));
    v.aspect = c.aspect;
    return v;
}

struct Screen
{
    double across = 0, down = 0; // 0..1 from the frame's left and top edges.
    double depth = 0;            // Along the view, cm. Behind the camera when <= 0.
    bool inFrame(double margin = 0) const
    {
        return depth > 0 && across >= -margin && across <= 1 + margin && down >= -margin && down <= 1 + margin;
    }
};

inline Screen project(const View& v, double x, double y, double z)
{
    const double dx = x - v.x, dy = y - v.y, dz = z - v.z;
    Screen s;
    s.depth = dx * v.fx + dy * v.fy + dz * v.fz;
    if (s.depth <= 0)
        return s;
    const double right = (dx * v.rx + dy * v.ry + dz * v.rz) / s.depth, up = (dx * v.ux + dy * v.uy + dz * v.uz) / s.depth;
    s.across = 0.5 + 0.5 * right / v.tanHalf;
    s.down = 0.5 - 0.5 * up / (v.tanHalf / v.aspect);
    return s;
}

// Where Naqeeb's highest ear tip and lowest hoof land in the frame for a horse at the origin.
struct Framing
{
    double ears = 0, hoof = 0;     // Fractions down the frame.
    double left = 1, right = 0;    // The horse's horizontal extent across the frame.
};

inline Framing frame(const Camera& c)
{
    const View v = chaseView(c, 0, 0, 0, 0);
    Framing out{1, 0, 1, 0};
    for (const auto& e : kEars)
    {
        const Screen s = project(v, e[0], e[1], e[2]);
        out.ears = std::min(out.ears, s.down);
        out.left = std::min(out.left, s.across), out.right = std::max(out.right, s.across);
    }
    for (const auto& h : kHooves)
    {
        const Screen s = project(v, h[0], h[1], h[2]);
        out.hoof = std::max(out.hoof, s.down);
        out.left = std::min(out.left, s.across), out.right = std::max(out.right, s.across);
    }
    return out;
}

// The capture framing. The spring arm keeps its origin (capsule centre plus TargetOffset) at the
// centre of the frame, so no boom length or pitch alone puts the ears 9% above centre and the lowest
// hoof 46% below it. The capture keeps the chase camera's yaw, pitch and field of view and solves the
// boom length and the height of its origin instead: the horizon rises and the horse sits low.
inline Camera captureCamera(const Camera& chase = {})
{
    auto err = [&](double arm, double offsetZ) {
        Camera c = chase;
        c.arm = arm, c.offsetZ = offsetZ;
        const Framing f = frame(c);
        return (f.ears - kEarsLine) * (f.ears - kEarsLine) + (f.hoof - kHoofLine) * (f.hoof - kHoofLine);
    };
    double bestArm = chase.arm, bestOffset = chase.offsetZ, best = err(bestArm, bestOffset);
    for (double arm = 150; arm <= 1200; arm += 10)
        for (double offsetZ = -80; offsetZ <= 300; offsetZ += 2)
            if (const double e = err(arm, offsetZ); e < best)
                best = e, bestArm = arm, bestOffset = offsetZ;
    // Refine with shrinking pattern steps.
    for (double step = 5; step > 1e-4; step *= 0.5)
        for (bool moved = true; moved;)
        {
            moved = false;
            for (const auto& d : {std::pair{step, 0.0}, {-step, 0.0}, {0.0, step}, {0.0, -step}})
                if (const double e = err(bestArm + d.first, bestOffset + d.second); e < best)
                    best = e, bestArm += d.first, bestOffset += d.second, moved = true;
        }
    Camera c = chase;
    c.arm = bestArm, c.offsetZ = bestOffset;
    return c;
}

// Height of a camera above the ground under the horse, for a horse standing on flat ground.
inline double cameraHeight(const Camera& c) { return chaseView(c, 0, 0, 0, 0).z; }

// ---------------------------------------------------------------------------------------------
// The planned scene and its checks.

struct Scene
{
    genfield::Field field;
    biome::Recipe recipe;
    std::vector<biome::PatchPlan> plans;
    std::vector<biome::Solid> solids;
    vista::Farm farm;
    std::string error;
    bool ok() const { return error.empty(); }
};

// The scene's definition, validated, without planning a single patch: what the server checks and
// records before it hands the definition to the slices that plan and draw it.
inline Scene describe()
{
    Scene s;
    s.field = field();
    s.recipe = recipe(s.field);
    if (std::string e = genfield::validate(s.field); !e.empty())
        return s.error = e, s;
    if (std::string e = biome::validate(s.recipe); !e.empty())
        return s.error = e, s;
    if (std::string e = vista::validatePlace(farmPlace(), s.field); !e.empty())
        return s.error = "farm: " + e, s;
    s.farm = vista::farm(farmPlace());
    return s;
}

// The whole scene, planned: every patch of the biome, as every peer plans it.
inline Scene plan()
{
    Scene s = describe();
    if (!s.ok())
        return s;
    const genfield::Layout& l = s.field.layout;
    s.plans = biome::planArea(s.field, s.recipe, {0, 0}, {l.patchesX - 1, l.patchesY - 1});
    for (const biome::PatchPlan& p : s.plans)
    {
        if (!p.ok())
            return s.error = p.error, s;
        s.solids.insert(s.solids.end(), p.solids.begin(), p.solids.end());
    }
    return s;
}

inline constexpr double kHorseRadius = 34;      // The capsule.
inline constexpr double kHorseReach = 140;      // Nose to tail half length, for footprint checks.
inline constexpr double kWalkableNz = 0.766;    // About 40 degrees; CharacterMovement walks up to 44.8.

// Distance from a point to a farm footprint's edge; 0 inside.
inline double farmDistance(const vista::Footprint& fp, double x, double y)
{
    const double a = radians(fp.yaw), c = genfield::dm::cos(a), s = genfield::dm::sin(a);
    const double u = (x - fp.x) * c + (y - fp.y) * s, v = -(x - fp.x) * s + (y - fp.y) * c;
    return genfield::dm::hypot(std::max(0.0, std::abs(u) - fp.hx), std::max(0.0, std::abs(v) - fp.hy));
}

// Nearest solid obstacle edge to a point: biome solids, farm footprints (solid or not) and walls.
struct Nearest
{
    double distance = 1e300;
    std::string what;
};

inline Nearest nearestSolid(const Scene& s, double x, double y)
{
    Nearest n;
    for (const biome::Solid& solid : s.solids)
        if (const double d = biome::detail::distance(solid.footprint, x, y); d < n.distance)
            n = {d, std::string(biome::layerName(solid.layer)) + " " + std::to_string(solid.id)};
    for (const vista::Footprint& fp : s.farm.footprints)
        if (const double d = farmDistance(fp, x, y); d < n.distance)
            n = {d, "farm"};
    const double wall = vista::kArenaHalf - 50 - std::max(std::abs(x), std::abs(y));
    if (wall < n.distance)
        n = {std::max(0.0, wall), "arena wall"};
    return n;
}

// Problems with a start: flat ground, clear of the path, solids, the farm and other starts.
inline std::vector<std::string> checkStarts(const Scene& s)
{
    std::vector<std::string> out;
    const auto all = starts();
    for (size_t i = 0; i < all.size(); ++i)
    {
        const Pose& p = all[i];
        const genfield::Sample at = genfield::sample(s.field, p.x, p.y);
        char line[160];
        if (at.nz < 0.985)
            std::snprintf(line, sizeof line, "%s: slope %.1f degrees", p.role, std::acos(at.nz) * 180 / kPi), out.push_back(line);
        if (at.path > 0)
            std::snprintf(line, sizeof line, "%s: on the path (weight %.2f)", p.role, at.path), out.push_back(line);
        if (const Nearest n = nearestSolid(s, p.x, p.y); n.distance < kHorseReach + 60)
            std::snprintf(line, sizeof line, "%s: %.0f cm from %s", p.role, n.distance, n.what.c_str()), out.push_back(line);
        for (size_t j = 0; j < i; ++j)
            if (genfield::dm::hypot(p.x - all[j].x, p.y - all[j].y) < 3 * kHorseRadius + 200)
                std::snprintf(line, sizeof line, "%s: too close to %s", p.role, all[j].role), out.push_back(line);
    }
    return out;
}

// Problems with the staged lineup: every horse clear of solids and the farm, on walkable ground.
inline std::vector<std::string> checkLineup(const Scene& s)
{
    std::vector<std::string> out;
    for (const Pose& p : lineup())
    {
        char line[160];
        if (const Nearest n = nearestSolid(s, p.x, p.y); n.distance < kHorseReach + 60)
            std::snprintf(line, sizeof line, "%s: %.0f cm from %s", p.role, n.distance, n.what.c_str()), out.push_back(line);
        if (genfield::sample(s.field, p.x, p.y).nz < kWalkableNz)
            std::snprintf(line, sizeof line, "%s: too steep", p.role), out.push_back(line);
    }
    return out;
}

// Problems along the route, sampled every 25 cm: clearance from every solid, walkable slope, and
// the farm and walls kept out of reach.
struct RouteReport
{
    std::vector<std::string> problems;
    double length = 0;      // cm.
    double clearance = 1e300; // Smallest distance from the centre line to a solid edge.
    double steepest = 0;    // Degrees, of the smooth field.
    double highest = 0;     // Ground Z.
};

inline void checkWaypoints(const Scene& s, const std::vector<Waypoint>& w, RouteReport& r)
{
    for (size_t i = 0; i + 1 < w.size(); ++i)
    {
        const double len = genfield::dm::hypot(w[i + 1].x - w[i].x, w[i + 1].y - w[i].y);
        const int steps = std::max(1, int(len / 25));
        for (int k = 0; k <= steps; ++k)
        {
            const double t = double(k) / steps, x = w[i].x + t * (w[i + 1].x - w[i].x), y = w[i].y + t * (w[i + 1].y - w[i].y);
            const Nearest n = nearestSolid(s, x, y);
            if (n.distance < r.clearance)
                r.clearance = n.distance;
            const genfield::Sample at = genfield::sample(s.field, x, y);
            r.steepest = std::max(r.steepest, std::acos(std::clamp(at.nz, -1.0, 1.0)) * 180 / kPi);
            r.highest = std::max(r.highest, genfield::surfaceHeight(s.field, x, y));
            char line[200];
            if (n.distance < kHorseReach + 60)
            {
                std::snprintf(line, sizeof line, "%s to %s: %.0f cm from %s at (%.0f, %.0f)", w[i].name, w[i + 1].name, n.distance, n.what.c_str(), x, y);
                r.problems.push_back(line);
            }
            if (at.nz < kWalkableNz)
            {
                std::snprintf(line, sizeof line, "%s to %s: too steep at (%.0f, %.0f)", w[i].name, w[i + 1].name, x, y);
                r.problems.push_back(line);
            }
        }
    }
}

// The route itself, and every rider's leg as the probe rides it.
inline RouteReport checkRoute(const Scene& s)
{
    RouteReport r;
    const std::vector<Waypoint> w = route();
    for (size_t i = 0; i + 1 < w.size(); ++i)
        r.length += genfield::dm::hypot(w[i + 1].x - w[i].x, w[i + 1].y - w[i].y);
    checkWaypoints(s, w, r);
    for (size_t rider = 0; rider < kReviewStarts; ++rider)
        checkWaypoints(s, leg(rider), r);
    return r;
}

// Instances a camera can draw: in frame (with a small margin for bounds) and inside the
// BiomeRecipes cull distance of their layer.
struct ViewCounts
{
    size_t layers[biome::LayerCount] = {};
    size_t solids = 0, farmPieces = 0, total = 0;
};

inline constexpr double kCull[biome::LayerCount] = {6000, 6000, 6000, 3500, 4200, 4200, 4200}; // ABiomeRecipes' TreeCull, UnderstoryCull, GroundCull.

inline ViewCounts countInView(const Scene& s, const View& v)
{
    ViewCounts c;
    for (const biome::PatchPlan& p : s.plans)
        for (const biome::Batch& b : p.batches)
            for (const biome::Placed& i : b.items)
            {
                const Screen at = project(v, i.x, i.y, i.z + 30);
                if (at.inFrame(0.05) && genfield::dm::hypot(i.x - v.x, i.y - v.y) < kCull[b.layer])
                    ++c.layers[b.layer], ++c.total;
            }
    for (const biome::Solid& solid : s.solids)
        if (project(v, solid.body.x, solid.body.y, solid.body.z).inFrame(0.05))
            ++c.solids;
    for (const vista::Piece& piece : s.farm.pieces)
        if (project(v, piece.x, piece.y, piece.z + 200).inFrame(0.1))
            ++c.farmPieces;
    return c;
}

// The reference view: the first lineup horse's chase camera.
inline View referenceView(const Scene& s, const Camera& c = {})
{
    const Pose p = lineup()[0];
    return chaseView(c, p.x, p.y, genfield::surfaceHeight(s.field, p.x, p.y), p.yaw);
}

// Where the composition lands in a view: each lineup horse's withers, the stable's roof, the
// windmill's hub and the hill top, plus the flowers in the frame's two lower corners.
struct Composition
{
    Screen horses[4];
    Screen stable, windmill, hill;
    size_t cornerFlowers[2] = {}; // Lower left and lower right quarter of the frame's width, lowest 40%.
};

inline Composition composition(const Scene& s, const View& v)
{
    Composition c;
    const auto poses = lineup();
    for (size_t i = 0; i < poses.size(); ++i)
        c.horses[i] = project(v, poses[i].x, poses[i].y, genfield::surfaceHeight(s.field, poses[i].x, poses[i].y) + 160);
    for (const vista::Piece& piece : s.farm.pieces)
        if (piece.kind == vista::Kind::Stable)
            c.stable = project(v, piece.x, piece.y, piece.z + vista::kStableRidge);
        else if (piece.kind == vista::Kind::WindmillFan)
            c.windmill = project(v, piece.x, piece.y, piece.z);
    const Point top = hillTop(s.field);
    c.hill = project(v, top.x, top.y, genfield::surfaceHeight(s.field, top.x, top.y));
    for (const biome::PatchPlan& p : s.plans)
        for (const biome::Batch& b : p.batches)
            if (b.layer == biome::Flowers)
                for (const biome::Placed& i : b.items)
                    if (const Screen at = project(v, i.x, i.y, i.z); at.inFrame() && at.down > 0.6 && genfield::dm::hypot(i.x - v.x, i.y - v.y) < kCull[biome::Flowers])
                        c.cornerFlowers[0] += at.across < 0.25, c.cornerFlowers[1] += at.across > 0.75;
    return c;
}

// ---------------------------------------------------------------------------------------------
// The record a capture is filed with, and the commands that rebuild it.

inline constexpr const char* kFeatures = "MeadowReview,MeadowLight,MeadowBackdrop,HorseStyles";

inline std::string record(const Scene& s)
{
    std::string out;
    char line[256];
    auto add = [&](const char* fmt, auto... args) {
        std::snprintf(line, sizeof line, fmt, args...);
        out += line;
        out += '\n';
    };
    const genfield::Layout& l = s.field.layout;
    add("MeadowReview v%u: field seed %llu version %u, %dx%d patches of %.0f cm from (%.0f, %.0f)", kVersion, (unsigned long long)s.field.seed,
        s.field.version, l.patchesX, l.patchesY, l.patchSize, l.originX, l.originY);
    if (s.plans.empty())
        add("biome %s with %zu clearings, biome version %u (BiomeRecipes logs the solid digest)", s.recipe.from.name.c_str(), s.recipe.overrides.size(),
            biome::kVersion);
    else
        add("biome %s with %zu clearings, biome version %u, %zu solids, digest %016llx", s.recipe.from.name.c_str(), s.recipe.overrides.size(),
            biome::kVersion, s.solids.size(), (unsigned long long)biome::digest(s.solids, s.field.seed));
    const vista::Place at = farmPlace();
    const vista::Light light = vista::afternoon(kHour, wind());
    add("farm at (%.0f, %.0f) yaw %.0f; hour %.1f, sun elevation %.0f azimuth %.0f, wind %.2f toward %.0f", at.x, at.y, at.yaw, kHour,
        light.sunElevation, light.sunAzimuth, wind().strength, wind().heading);
    const Camera chase, capture = captureCamera();
    const Framing a = frame(chase), b = frame(capture);
    add("chase camera: arm %.0f, pitch %.1f, yaw %.0f, offset %.0f, fov %.0f; ears %.1f%%, lowest hoof %.1f%%", chase.arm, chase.pitch, chase.yaw,
        chase.offsetZ, chase.fov, 100 * a.ears, 100 * a.hoof);
    add("capture framing: arm %.1f, offset %.1f (same yaw, pitch and fov), camera %.0f cm up; ears %.1f%%, lowest hoof %.1f%%", capture.arm,
        capture.offsetZ, cameraHeight(capture), 100 * b.ears, 100 * b.hoof);
    for (const Pose& p : starts())
        add("%s: (%.0f, %.0f, %.0f) yaw %.0f", p.role, p.x, p.y, genfield::surfaceHeight(s.field, p.x, p.y), p.yaw);
    static const char* gaits[] = {"walk", "trot", "canter", "gallop"};
    for (const Pose& p : lineup())
        add("%s: outfit 0x%03x, (%.0f, %.0f, %.0f) yaw %.0f, %s", p.role, unsigned(p.outfit), p.x, p.y, genfield::surfaceHeight(s.field, p.x, p.y),
            p.yaw, gaits[uint8_t(p.gait)]);
    for (const Waypoint& w : route())
        add("route %s: (%.0f, %.0f), %s", w.name, w.x, w.y, gaits[uint8_t(w.gait)]);
    add("launch: Tools/server.sh run -PastureFeatures=%s -MeadowHour=%.0f -MeadowWind=%.1f -MeadowWindYaw=%.0f [-MeadowReviewStage]", kFeatures,
        kHour, wind().strength, wind().heading);
    add("join:   Tools/server.sh join HOST:PORT -PastureFeatures=%s [-MeadowReviewStage] [-MeadowReviewCapture]", kFeatures);
    return out;
}

} // namespace review

GENFIELD_EXACT_END
