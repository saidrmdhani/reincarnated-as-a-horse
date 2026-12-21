#pragma once
// MeadowVista: afternoon light, a distant snowy ridge and a farm landmark for the generation field.
// Plain C++20 with no Unreal types. Tools/MeadowVista/tests.cpp runs it offline, and the Unreal
// adapter (MeadowVistaActor.cpp) turns it into lights, a backdrop and buildings.
//
// Units and axes match the generation field: centimetres, +X forward along the ride, +Y right,
// +Z up. A yaw is in degrees about +Z, with 0 facing +X and negative turning left.
//
// The three parts stand alone: the light needs no farm, the farm no backdrop.
#include "Features/GenerationField/Field.h"
#include "Foundation/HorseBody.h"

#include <functional>

// Placement thresholds must round the same on every peer: no FMA contraction (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace vista
{

inline constexpr double kPi = 3.14159265358979323846;
inline double radians(double d) { return d * kPi / 180; }

// ---------------------------------------------------------------------------------------------
// Light. A pure function of an explicit hour and wind, so every client agrees without traffic.

struct Wind
{
    double heading = 35;   // World yaw the wind blows toward.
    double strength = 0.5; // 0 calm, 1 brisk.
};

struct Light
{
    double sunElevation = 0, sunAzimuth = 0; // Where the sun sits in the sky, degrees.
    double sunPitch = 0, sunYaw = 0;         // Unreal rotation of the directional light (it shines along +X).
    double kelvin = 0;       // Sun colour temperature.
    double lux = 0;          // Sun intensity.
    double skyIntensity = 0; // Cool sky fill.
    double fogDensity = 0, fogFalloff = 0; // Height fog: distant haze, clear near the rider.
    double bloom = 0;
    double exposureEV100 = 0; // Fixed: min and max brightness are both this value.
    double cloudDrift = 0;    // Distant cloud speed, cm/s, toward windYaw.
    double windYaw = 0, gust = 0;
};

inline constexpr double kExposureEV100 = 3.5; // Tuned for a 6–10 lux sun with no auto exposure.

// Afternoon from 13:00 to 18:00. Warm sun from the upper left and ahead of a rider facing +X, so
// it backlights the mane. Shadows lengthen and cool, and a bright blue sky fills them so shaded
// sides keep their colour. Exposure never moves.
inline Light afternoon(double hour, const Wind& wind = {})
{
    const double t = genfield::detail::clamp01((hour - 13) / 5);
    Light l;
    l.sunElevation = 48 - 36 * t;   // 48 degrees at 13:00, 12 at 18:00.
    l.sunAzimuth = -38 - 22 * t;    // Ahead and to the left, swinging further left.
    l.sunPitch = -l.sunElevation;   // The light travels away from the sun.
    l.sunYaw = l.sunAzimuth + 180;
    l.kelvin = 5200 - 1700 * t;     // 4180 K at 16:00, honey gold by 18:00.
    l.lux = 10 - 4 * t;
    l.skyIntensity = 1.7 - 0.4 * t; // Lifted fill: shade reads blue, never black.
    l.fogDensity = 0.012 + 0.01 * t;
    l.fogFalloff = 0.25;
    l.bloom = 0.35;
    l.exposureEV100 = kExposureEV100;
    l.windYaw = wind.heading;
    l.gust = 0.6 + 0.8 * genfield::detail::clamp01(wind.strength);
    l.cloudDrift = 40 + 120 * genfield::detail::clamp01(wind.strength);
    return l;
}

// ---------------------------------------------------------------------------------------------
// Farm. One group transform moves the stable, fence and windmill together.

enum class Kind : uint8_t
{
    Stable,
    Fence,         // One 3 m split-rail segment.
    WindmillTower, // Open frame.
    WindmillFan,   // Turns about the local +X axle.
};

struct Place
{
    // Ahead and to the left of the field, so the route home turns left toward a roofline.
    double x = 3800, y = -1500, yaw = 0;
};

// A yaw-rotated rectangle on the ground. Solid ones get matching box collision; the rest only keep
// other placements clear.
struct Footprint
{
    double x = 0, y = 0, yaw = 0;
    double hx = 0, hy = 0; // Half extents along local X and Y.
    double height = 0;
    bool solid = false;
};

struct Piece
{
    Kind kind = Kind::Stable;
    double x = 0, y = 0, z = 0, yaw = 0;
};

// Sizes the art script (Tools/MeadowVista/vista.py) builds to. Collision uses the same numbers.
inline constexpr double kStableHalfX = 400, kStableHalfY = 300, kStableWall = 320, kStableRidge = 560;
inline constexpr double kFenceLength = 300, kFenceThickness = 20, kFenceHeight = 120;

// Where a horse riding along +X comes to rest against the fence: the fence's near face minus the
// body's reach along X. RidingMovement sweeps the body, not the capsule (#76 used the capsule
// radius and expected the stop 122 cm too far forward).
inline double fenceStopX(double fenceX, double forwardX, double rightX)
{
    return fenceX - kFenceThickness / 2 - horse::reachAlong(forwardX, rightX);
}
inline constexpr double kTowerHalf = 160, kTowerHeight = 1000, kLegHalf = 20;
inline constexpr double kLegReach = 250; // Leg collision height. The legs lean inward above it, out of a rider's reach.
inline constexpr double kFanRadius = 320, kFanHubOffset = -190; // Hub in front of the tower, facing -X.

struct Farm
{
    std::vector<Piece> pieces;
    std::vector<Footprint> footprints;
};

inline Farm farm(const Place& at)
{
    Farm out;
    const double c = genfield::dm::cos(radians(at.yaw)), s = genfield::dm::sin(radians(at.yaw));
    auto put = [&](double lx, double ly, double lz, double lyaw, Kind kind) {
        out.pieces.push_back({kind, at.x + c * lx - s * ly, at.y + s * lx + c * ly, lz, at.yaw + lyaw});
    };
    auto area = [&](double lx, double ly, double lyaw, double hx, double hy, double h, bool solid) {
        out.footprints.push_back({at.x + c * lx - s * ly, at.y + s * lx + c * ly, at.yaw + lyaw, hx, hy, h, solid});
    };
    put(300, -300, 0, 0, Kind::Stable);
    area(300, -300, 0, kStableHalfX, kStableHalfY, kStableWall, true);
    // A paddock fence the rider meets head on, then a run back toward the stable.
    for (int i = 0; i < 4; ++i)
    {
        const double ly = -750 + kFenceLength * i;
        put(-400, ly, 0, 90, Kind::Fence);
        area(-400, ly, 90, kFenceLength / 2, kFenceThickness / 2, kFenceHeight, true);
    }
    for (int i = 0; i < 3; ++i)
    {
        const double lx = -250 + kFenceLength * i;
        put(lx, 300 + kFenceThickness, 0, 0, Kind::Fence);
        area(lx, 300 + kFenceThickness, 0, kFenceLength / 2, kFenceThickness / 2, kFenceHeight, true);
    }
    // The windmill rises above the roof. Its four legs are solid; the space between them is not.
    put(700, 500, 0, 0, Kind::WindmillTower);
    put(700 + kFanHubOffset, 500, kTowerHeight, 0, Kind::WindmillFan);
    area(700, 500, 0, kTowerHalf, kTowerHalf, kTowerHeight, false);
    for (int i = 0; i < 4; ++i)
        area(700 + (i & 1 ? 1 : -1) * (kTowerHalf - kLegHalf), 500 + (i & 2 ? 1 : -1) * (kTowerHalf - kLegHalf), 0, kLegHalf,
             kLegHalf, kLegReach, true);
    return out;
}

// Degrees about the fan's axle at a shared server time. A late joiner computes the same angle.
inline double fanDegrees(double serverSeconds, const Wind& wind = {})
{
    const double rate = 24 + 36 * genfield::detail::clamp01(wind.strength); // degrees per second
    const double turns = serverSeconds * rate / 360;
    return 360 * (turns - std::floor(turns));
}

// Separating-axis test for two footprints.
inline bool overlaps(const Footprint& a, const Footprint& b, double margin = 0)
{
    auto corners = [](const Footprint& f, double grow, double (&out)[4][2]) {
        const double c = genfield::dm::cos(radians(f.yaw)), s = genfield::dm::sin(radians(f.yaw));
        for (int i = 0; i < 4; ++i)
        {
            const double lx = (i & 1 ? 1 : -1) * (f.hx + grow), ly = (i & 2 ? 1 : -1) * (f.hy + grow);
            out[i][0] = f.x + c * lx - s * ly, out[i][1] = f.y + s * lx + c * ly;
        }
    };
    double pa[4][2], pb[4][2];
    corners(a, margin, pa), corners(b, 0, pb);
    for (const Footprint* f : {&a, &b})
        for (int k = 0; k < 2; ++k)
        {
            const double ax = k ? -genfield::dm::sin(radians(f->yaw)) : genfield::dm::cos(radians(f->yaw));
            const double ay = k ? genfield::dm::cos(radians(f->yaw)) : genfield::dm::sin(radians(f->yaw));
            double lo[2] = {1e300, 1e300}, hi[2] = {-1e300, -1e300};
            for (int i = 0; i < 4; ++i)
            {
                const double da = pa[i][0] * ax + pa[i][1] * ay, db = pb[i][0] * ax + pb[i][1] * ay;
                lo[0] = std::min(lo[0], da), hi[0] = std::max(hi[0], da);
                lo[1] = std::min(lo[1], db), hi[1] = std::max(hi[1], db);
            }
            if (hi[0] < lo[1] || hi[1] < lo[0])
                return false;
        }
    return true;
}

// Ground the farm must keep clear of: the field fixture, the start line, the fixed rail and the
// arena walls (the arena is 100 m square, centred on the origin).
inline std::vector<Footprint> protectedAreas(const genfield::Field& f = {})
{
    const genfield::Layout& l = f.layout;
    const double w = l.patchesX * l.patchSize, d = l.patchesY * l.patchSize;
    return {
        {l.originX + w / 2, l.originY + d / 2, 0, w / 2, d / 2, 0, false}, // field fixture
        {-1800, 0, 0, 300, 1700, 0, false},                                 // player starts
        {0, 0, 0, 100, 250, 0, false},                                      // fixed rail
    };
}

inline constexpr double kArenaHalf = 5000;

// Empty if the farm fits at this place, else the reason. The adapter refuses a bad -FarmAt.
inline std::string validatePlace(const Place& at, const genfield::Field& f = {})
{
    if (!std::isfinite(at.x) || !std::isfinite(at.y) || !std::isfinite(at.yaw))
        return "farm placement must be finite";
    const Farm group = farm(at);
    for (const Footprint& p : group.footprints)
    {
        if (std::abs(p.x) + genfield::dm::hypot(p.hx, p.hy) > kArenaHalf - 50 || std::abs(p.y) + genfield::dm::hypot(p.hx, p.hy) > kArenaHalf - 50)
            return "farm reaches the arena wall";
        for (const Footprint& keep : protectedAreas(f))
            if (overlaps(p, keep, 200))
                return "farm overlaps the field, the starts or the rail";
    }
    return {};
}

// ---------------------------------------------------------------------------------------------
// Backdrop. Two layers of snowy ridges and a ring of separate pine stands, all beyond the arena
// walls, with a gap in the pines where the afternoon sun sets. Decorative only: the adapter gives
// it no collision. One mesh section, about 1,000 triangles.

struct Tri
{
    double p[3][3];
    genfield::Rgb colour;
    // 0 keeps the faceted normal. Toward 1 the normal leans to the sky and the arena, so distant
    // faces lose contrast the way air flattens a far ridge.
    double soften = 0;
};

inline constexpr double kRidgeRadius = 7600, kPeakRadius = 12500;
inline constexpr double kForestDepth = 1600; // Pine stands lie between kRidgeRadius and this far behind it.

// capLine, when given, replaces each peak's random snow line with a share of its height (0.2-0.98)
// from the peak's position and height, so a sibling such as AlpinePass (#41) can draw the snowline
// it samples. Without it the backdrop is unchanged.
inline std::vector<Tri> backdrop(uint64_t seed = 69, double sunAzimuth = afternoon(16).sunAzimuth,
                                 const std::function<double(double x, double y, double height)>& capLine = {})
{
    std::vector<Tri> out;
    genfield::Random r{genfield::mix(seed ^ 0x7669737461ull)};
    // Colours mix in display space; add() stores them in Pine Valley's Paint encoding.
    auto rgb = [](uint32_t hex) { return genfield::detail::hex(hex); };
    auto blend = [](genfield::Rgb a, genfield::Rgb b, double t) {
        auto m = [t](uint8_t x, uint8_t y) { return uint8_t(std::lround(x + (y - x) * genfield::detail::clamp01(t))); };
        return genfield::Rgb{m(a.r, b.r), m(a.g, b.g), m(a.b, b.b)};
    };
    // Each triangle faces the arena, the only place it is seen from.
    auto add = [&](const double (&a)[3], const double (&b)[3], const double (&c)[3], genfield::Rgb colour, double fx, double fy, double soften) {
        Tri t{{{a[0], a[1], a[2]}, {b[0], b[1], b[2]}, {c[0], c[1], c[2]}}, genfield::detail::paint(colour.r, colour.g, colour.b), soften};
        const double ux = t.p[1][0] - t.p[2][0], uy = t.p[1][1] - t.p[2][1], uz = t.p[1][2] - t.p[2][2];
        const double vx = t.p[0][0] - t.p[2][0], vy = t.p[0][1] - t.p[2][1], vz = t.p[0][2] - t.p[2][2];
        const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz;
        const double cx = (a[0] + b[0] + c[0]) / 3, cy = (a[1] + b[1] + c[1]) / 3;
        if (nx * (fx - cx) + ny * (fy - cy) < 0)
            for (int k = 0; k < 3; ++k)
                std::swap(t.p[1][k], t.p[2][k]);
        out.push_back(t);
    };
    const genfield::Rgb haze = rgb(0xA9C2DA);
    // Ridges: faceted massifs in two rings. Each one differs in facet count, width along the
    // horizon, lean, height and snow line, so neighbours overlap into saddles instead of repeating
    // one cone. The far ring is taller, paler and cooler, and its snow starts lower.
    struct Layer
    {
        int count;
        double dist, distJitter, height, heightJitter, base, baseJitter, snowLo, snowHi, fade, soften;
        uint32_t rock[3];
        uint32_t snow;
    };
    const Layer layers[] = {
        {13, 16500, 2000, 4200, 2800, 3600, 1600, 0.42, 0.66, 0.62, 0.55, {0x95A6BC, 0x9DADC2, 0x8B9DB5}, 0xEEF2FF},
        {17, 11800, 1000, 1500, 1900, 2300, 1100, 0.5, 1.0, 0.28, 0.4, {0x8D99A3, 0x96A1A8, 0x84919C}, 0xF6F5F7},
    };
    for (const Layer& L : layers)
    {
        const double offset = r.uniform();
        for (int i = 0; i < L.count; ++i)
        {
            const double az = radians(-180 + 360.0 * (i + offset) / L.count + (r.uniform() - 0.5) * 220.0 / L.count);
            const double dist = L.dist + L.distJitter * r.uniform();
            // A few tall peaks, many lower shoulders.
            const double u = r.uniform();
            const double height = L.height + L.heightJitter * u * u;
            const double base = L.base + L.baseJitter * r.uniform();
            const double stretch = 1.0 + 1.1 * r.uniform();     // Wide massif or narrow spire.
            const double lean = (r.uniform() - 0.5) * 0.9;      // Apex drifts along the horizon.
            const int facets = 5 + int(r.uniform() * 3.999);    // 5 to 8 faces.
            double snowLine = L.snowLo + (L.snowHi - L.snowLo) * r.uniform();
            const double ca = genfield::dm::cos(az), sa = genfield::dm::sin(az);
            const double px = dist * ca, py = dist * sa;
            const double peak[3] = {px - sa * lean * base * stretch, py + ca * lean * base * stretch, height};
            if (capLine)
                snowLine = std::clamp(capLine(peak[0], peak[1], height), 0.2, 0.98);
            double foot[8][3], cap[8][3];
            const double spin = r.uniform() * 2 * kPi / facets;
            for (int j = 0; j < facets; ++j)
            {
                const double b = spin + 2 * kPi * j / facets, reach = base * (0.8 + 0.4 * r.uniform());
                const double radial = reach * genfield::dm::cos(b), along = reach * stretch * genfield::dm::sin(b);
                foot[j][0] = px + ca * radial - sa * along, foot[j][1] = py + sa * radial + ca * along, foot[j][2] = -200;
                // A ragged snow line: each ridge between faces holds snow a little higher or lower.
                const double line = std::min(0.97, snowLine + (r.uniform() - 0.5) * 0.16);
                for (int k = 0; k < 3; ++k)
                    cap[j][k] = foot[j][k] + (peak[k] - foot[j][k]) * line;
            }
            const bool bare = snowLine > 0.95; // Lower shoulders below the snow.
            for (int j = 0; j < facets; ++j)
            {
                const int k = (j + facets - 1) % facets;
                // Faces point away from the massif's axis; the near side faces the arena.
                const double ox = foot[k][0] + foot[j][0] - px, oy = foot[k][1] + foot[j][1] - py;
                const genfield::Rgb face = blend(rgb(L.rock[(i + j) % 3]), haze, L.fade);
                const genfield::Rgb top = bare ? blend(face, rgb(0xFFFFFF), 0.12) : blend(rgb(L.snow), haze, L.fade * 0.5);
                add(foot[k], foot[j], cap[j], face, ox, oy, L.soften);
                add(foot[k], cap[j], cap[k], face, ox, oy, L.soften);
                // Snow leans to the sky so a cap catches the low sun even on its shaded side.
                add(cap[k], cap[j], peak, top, ox, oy, bare ? L.soften : std::max(L.soften, 0.65));
            }
        }
    }
    // Pine stands: groups of two-tier pines separated by gaps and the odd wide clearing. Each stand
    // swells toward its middle and stands at its own depth; deeper trees fade toward the haze.
    // Sunlit edge trees are lighter and warmer and show a trunk. Nothing grows across the sun.
    const genfield::Rgb pine[] = {rgb(0x3A5C44), rgb(0x43664A), rgb(0x34533F)};
    const genfield::Rgb edge = rgb(0x5C7A43), trunk = rgb(0x8A6646);
    double a = -180 + 6 * r.uniform();
    while (a < 180)
    {
        const double width = 5 + 13 * r.uniform();
        const double scale = 0.7 + 0.6 * r.uniform();
        const double depth = kForestDepth * 0.75 * r.uniform();
        const int trees = std::max(2, int(width * (0.55 + 0.3 * r.uniform())));
        for (int k = 0; k < trees; ++k)
        {
            const double f = (k + 0.5) / trees;
            const double deg = std::min(a + width * (f + (r.uniform() - 0.5) * 0.7 / trees), 179.9);
            if (std::abs(deg - sunAzimuth) < 7)
                continue; // The gap for the sun.
            const double rad = kRidgeRadius + depth + kForestDepth * 0.25 * r.uniform();
            const double swell = genfield::dm::sin(kPi * f);
            const double h = scale * (500 + 900 * swell + 500 * r.uniform());
            const double w = h * (0.3 + 0.1 * r.uniform());
            const bool rim = k == 0 || k == trees - 1;
            const double am = radians(deg), cm = genfield::dm::cos(am), sm = genfield::dm::sin(am);
            const double cx = rad * cm, cy = rad * sm;
            const double tx = -sm, ty = cm; // Along the ring.
            const double far = (rad - kRidgeRadius) / kForestDepth;
            const genfield::Rgb leaf = blend(rim ? edge : pine[(k + int(deg + 180)) % 3], haze, 0.08 + 0.3 * far);
            const double soften = 0.4 + 0.3 * far;
            const double z0 = rim ? h * 0.16 - 200 : -200, z1 = h * 0.42 - 200, top = h - 200;
            // Lower tier, wide; upper tier, narrow and lifted so the silhouette steps once.
            const double l0[3] = {cx - tx * w, cy - ty * w, z0}, l1[3] = {cx + tx * w, cy + ty * w, z0};
            const double lt[3] = {cx, cy, h * 0.8 - 200};
            add(l0, l1, lt, leaf, 0, 0, soften);
            const double u0[3] = {cx - tx * w * 0.66, cy - ty * w * 0.66, z1}, u1[3] = {cx + tx * w * 0.66, cy + ty * w * 0.66, z1};
            const double ut[3] = {cx, cy, top};
            add(u0, u1, ut, blend(leaf, rgb(0xFFFFFF), 0.05), 0, 0, soften);
            if (rim)
            {
                const double tw = w * 0.1;
                const double t0[3] = {cx - tx * tw, cy - ty * tw, -200}, t1[3] = {cx + tx * tw, cy + ty * tw, -200};
                const double t2[3] = {cx + tx * tw, cy + ty * tw, z0 + 40}, t3[3] = {cx - tx * tw, cy - ty * tw, z0 + 40};
                add(t0, t1, t2, trunk, 0, 0, soften);
                add(t0, t2, t3, trunk, 0, 0, soften);
            }
        }
        // Mostly short gaps between stands, sometimes a wide clearing.
        a += width + (r.uniform() < 0.22 ? 7 + 9 * r.uniform() : 1 + 3 * r.uniform());
    }
    return out;
}

} // namespace vista

GENFIELD_EXACT_END
