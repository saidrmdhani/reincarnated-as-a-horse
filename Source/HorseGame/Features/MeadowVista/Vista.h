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
// it backlights the mane. Shadows lengthen and cool, exposure never moves.
inline Light afternoon(double hour, const Wind& wind = {})
{
    const double t = genfield::detail::clamp01((hour - 13) / 5);
    Light l;
    l.sunElevation = 48 - 36 * t;   // 48 degrees at 13:00, 12 at 18:00.
    l.sunAzimuth = -38 - 22 * t;    // Ahead and to the left, swinging further left.
    l.sunPitch = -l.sunElevation;   // The light travels away from the sun.
    l.sunYaw = l.sunAzimuth + 180;
    l.kelvin = 5600 - 1500 * t;
    l.lux = 10 - 4 * t;
    l.skyIntensity = 1.0 - 0.3 * t;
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
// Backdrop. Pale peaks with snow caps and a darker pine ridge, all beyond the arena walls, with a
// gap in the pines where the afternoon sun sets. Decorative only: the adapter gives it no collision.

struct Tri
{
    double p[3][3];
    genfield::Rgb colour;
};

inline constexpr double kRidgeRadius = 7600, kPeakRadius = 12500;

// capLine, when given, replaces each peak's random snow line with a share of its height (0.2-0.98)
// from the peak's position and height, so a sibling such as AlpinePass (#41) can draw the snowline
// it samples. Without it the backdrop is unchanged.
inline std::vector<Tri> backdrop(uint64_t seed = 69, double sunAzimuth = afternoon(16).sunAzimuth,
                                 const std::function<double(double x, double y, double height)>& capLine = {})
{
    std::vector<Tri> out;
    genfield::Random r{genfield::mix(seed ^ 0x7669737461ull)};
    auto rgb = [](uint32_t hex) { const genfield::Rgb c = genfield::detail::hex(hex); return genfield::detail::paint(c.r, c.g, c.b); };
    // Each triangle faces the arena, the only place it is seen from.
    auto add = [&](const double (&a)[3], const double (&b)[3], const double (&c)[3], genfield::Rgb colour, double fx, double fy) {
        Tri t{{{a[0], a[1], a[2]}, {b[0], b[1], b[2]}, {c[0], c[1], c[2]}}, colour};
        const double ux = t.p[1][0] - t.p[2][0], uy = t.p[1][1] - t.p[2][1], uz = t.p[1][2] - t.p[2][2];
        const double vx = t.p[0][0] - t.p[2][0], vy = t.p[0][1] - t.p[2][1], vz = t.p[0][2] - t.p[2][2];
        const double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz;
        const double cx = (a[0] + b[0] + c[0]) / 3, cy = (a[1] + b[1] + c[1]) / 3;
        if (nx * (fx - cx) + ny * (fy - cy) < 0)
            for (int k = 0; k < 3; ++k)
                std::swap(t.p[1][k], t.p[2][k]);
        out.push_back(t);
    };
    // Peaks: faceted cones all around the arena, so every view has a horizon.
    const genfield::Rgb rock[] = {rgb(0x8C9BB0), rgb(0x97A5B8), rgb(0x7F90A8)}, snow = rgb(0xF4F5FF);
    for (int i = 0; i < 22; ++i)
    {
        const double az = radians(-180 + 360.0 * (i + 0.5) / 22 + (r.uniform() - 0.5) * 8);
        const double dist = kPeakRadius + 2500 * r.uniform(), height = 2600 + 2400 * r.uniform(), base = 2600 + 1400 * r.uniform();
        const double px = dist * genfield::dm::cos(az), py = dist * genfield::dm::sin(az);
        const double peak[3] = {px, py, height};
        double line = 0.55 + 0.25 * r.uniform();
        if (capLine)
            line = std::clamp(capLine(px, py, height), 0.2, 0.98);
        double foot[7][3], cap[7][3];
        for (int j = 0; j < 7; ++j)
        {
            const double b = 2 * kPi * j / 7, reach = base * (0.8 + 0.4 * r.uniform());
            foot[j][0] = px + reach * genfield::dm::cos(b), foot[j][1] = py + reach * genfield::dm::sin(b), foot[j][2] = -200;
            for (int k = 0; k < 3; ++k)
                cap[j][k] = foot[j][k] + (peak[k] - foot[j][k]) * line;
        }
        for (int j = 0; j < 7; ++j)
        {
            const int k = (j + 6) % 7;
            // Faces point away from the cone's axis; the near side faces the arena.
            const double out1[3] = {foot[k][0], foot[k][1], foot[k][2]};
            const double ox = 2 * (foot[k][0] + foot[j][0]) / 2 - px, oy = 2 * (foot[k][1] + foot[j][1]) / 2 - py;
            const genfield::Rgb face = rock[(i + j) % 3];
            add(out1, foot[j], cap[j], face, ox, oy);
            add(out1, cap[j], cap[k], face, ox, oy);
            add(cap[k], cap[j], peak, snow, ox, oy);
        }
    }
    // Pine ridge: a jagged ring of dark tree tops, closer in, broken where the sun sets.
    const genfield::Rgb pine[] = {rgb(0x2F4A3A), rgb(0x35523F), rgb(0x2A4234)};
    const int teeth = 220;
    for (int i = 0; i < teeth; ++i)
    {
        const double a0 = -180 + 360.0 * i / teeth, a1 = -180 + 360.0 * (i + 1) / teeth;
        if (std::abs((a0 + a1) / 2 - sunAzimuth) < 7)
            continue; // The gap for the sun.
        const double rad = kRidgeRadius + 300 * r.uniform();
        const double top = 900 + 500 * r.uniform();
        const double b0[3] = {rad * genfield::dm::cos(radians(a0)), rad * genfield::dm::sin(radians(a0)), -200};
        const double b1[3] = {rad * genfield::dm::cos(radians(a1)), rad * genfield::dm::sin(radians(a1)), -200};
        const double am = radians((a0 + a1) / 2);
        const double tip[3] = {rad * genfield::dm::cos(am), rad * genfield::dm::sin(am), top};
        const double shoulder = top * 0.55;
        const double s0[3] = {b0[0], b0[1], shoulder}, s1[3] = {b1[0], b1[1], shoulder};
        const genfield::Rgb c = pine[i % 3];
        add(b0, b1, s1, c, 0, 0);
        add(b0, s1, s0, c, 0, 0);
        add(s0, s1, tip, c, 0, 0);
    }
    return out;
}

} // namespace vista

GENFIELD_EXACT_END
