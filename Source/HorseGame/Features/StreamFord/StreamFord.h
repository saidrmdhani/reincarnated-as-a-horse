#pragma once
// StreamFord: a stream with a wadeable ford and a pale trail network, carved into any generation
// field ground: the test field or planet ground. Plain C++20 with no Unreal types.
// Tools/StreamFord/tests.cpp runs it offline; StreamFordActor.cpp installs it in the game.
//
// Units   Centimetres, Unreal world axes (+Z up). Design positions are field-local (from the
//         layout origin); everything else takes world X/Y.
// Shape   A spring head upstream, a channel with gentle noise bends, a straight shallow ford where
//         the main trail crosses, and a pond downstream. The channel never leaves the field, so its
//         bed always sits on the raised plateau (see `lift`) above the arena floor.
// Trails  The main trail crosses at the ford, perpendicular to the channel. At a fork on each side
//         a raised route leaves it, runs upstream beside the channel, loops round the spring head and
//         rejoins on the far side: ride out by the ford and home by the high trail. Water never
//         reaches the raised route, however high `flood` is set within its documented range.
// Water   The level falls monotonically downstream, never faster than `maxFall`, sits at least
//         `freeboard` below both bank tops and kFloodMax + 12 cm below the raised route. So a flood
//         up to kFloodMax stays inside the banks and the raised route stays dry above it. Depth,
//         current and foam are pure functions of position.
// Order   Ground is immutable and every answer is a pure function of (field, design, position), so
//         patches, water sheets and placement agree in any build order and on every peer.
#include "Features/BiomeRecipes/BiomeRecipes.h"
#include "Features/GenerationField/Field.h"
#include "Features/PlanetGround/PlanetGround.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Placement thresholds must round the same on every peer: no FMA contraction (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace stream
{

inline constexpr uint32_t kVersion = 1;

// Inside the water and its edge. Low enough that surfaceColour never paints the bed as a keep-out
// (it starts at 0.3), above every ground-cover and rock limit (0), so nothing grows in the water.
inline constexpr double kWaterExclusion = 0.25;

// The highest flood a design must contain, cm. Validation refuses more; freeboard must exceed it.
inline constexpr double kFloodMax = 35;

struct Design
{
    // Field-local, cm. Built by along() or the planet helpers; edit any value before build().
    double springU = 0, springV = 0; // Centre of the spring head, upstream.
    double endU = 0, endV = 0;       // Centre of the pond, downstream.
    double fordDistance = 0;         // From the spring along the straight spring-to-pond line.
    uint64_t seed = 73;              // Bends only.

    // Channel. Depths are below the water at the centre line.
    double halfWidth = 110;                   // Water half width at normal level.
    double headHalfWidth = 45, headRun = 350; // Narrow at the spring, full width after headRun.
    double pondRadius = 170, pondRun = 400;   // Widens into the pond over the last pondRun.
    double depth = 45, pondDepth = 55;
    double fordDepth = 22;                    // Must stay below wadeLimit.
    double wadeLimit = 35;                    // Deepest water a horse should walk through.
    double fordLength = 280, fordTaper = 260; // Flat shallow part, then a taper back to depth.
    double bankSlope = 0.5;                   // Rise per run, about 27 degrees.
    double fordBankSlope = 0.25;              // About 14 degrees down to the ford.
    double bankRun = 120;                     // Bank allowance for water level and route clearance.
    double freeboard = 45;                    // Water below the lowest bank top, above kFloodMax.
    double maxFall = 0.04;                    // Water fall per cm along the channel, at most.
    double bendAmplitude = 45, bendWavelength = 1300;

    // Trails.
    double trailHalfWidth = 85, trailShoulder = 55;
    double raisedClearance = 220; // Extra distance between the bank allowance and the raised route.

    // Plateau. The arena floor is a solid plane at Z 0 under the field, so a channel cut below it
    // would vanish. The field rises by `lift` inside a ramp of `liftRamp` at its edge. 0 for
    // ground that has no floor under it (raw planet coordinates).
    double lift = 120, liftRamp = 400;

    // Test switches.
    double flood = 0;        // Raises the water, cm, 0 to kFloodMax.
    bool fordClosed = false; // The ford keeps the full channel depth: too deep to wade.

    // Distance from the straight line to the raised route's legs and its loop round the spring.
    double routeOffset() const { return halfWidth + bankRun + raisedClearance; }
};

// The authored design: the channel runs through the field centre along (dirX, dirY), the ford at
// the centre, the spring 550 cm upstream and the pond 700 cm downstream. Needs about 30 × 20 m
// along a long axis, or 30 × 30 m in any direction (3 × 3 patches).
inline Design along(const genfield::Layout& l, double dirX, double dirY, uint64_t seed = 73)
{
    const double n = std::sqrt(dirX * dirX + dirY * dirY);
    const double ax = n > 0 ? dirX / n : 1, ay = n > 0 ? dirY / n : 0;
    const double cu = l.patchesX * l.patchSize / 2, cv = l.patchesY * l.patchSize / 2;
    Design d;
    d.seed = seed;
    d.springU = cu - ax * 550, d.springV = cv - ay * 550;
    d.endU = cu + ax * 700, d.endV = cv + ay * 700;
    d.fordDistance = 550;
    return d;
}

// The test field's stream: along the field's long axis, +U, downstream.
inline Design authored(const genfield::Field& f) { return along(f.layout, 1, 0, f.seed); }

namespace detail
{
using genfield::detail::clamp01;
using genfield::detail::lerp;
using genfield::detail::smooth;
using genfield::detail::smoothstep;

struct P2
{
    double x = 0, y = 0;
};

inline constexpr uint32_t kBend = genfield::layerId("stream.bend");

// Smooth 1D value noise in [0, 1].
inline double noise1(uint64_t seed, double x)
{
    const double f0 = std::floor(x);
    const auto i = static_cast<int64_t>(f0);
    const double t = x - f0, fade = t * t * t * (t * (t * 6 - 15) + 10);
    auto at = [&](int64_t k) { return genfield::unit(genfield::mix(genfield::mix(seed ^ kBend) ^ static_cast<uint64_t>(k))); };
    return lerp(at(i), at(i + 1), fade);
}

// A polyline with cumulative arc length and the nearest-point query every layer shares.
struct Line
{
    std::vector<P2> p;
    std::vector<double> s; // Arc length at each node.
    double minX = 1e300, minY = 1e300, maxX = -1e300, maxY = -1e300;

    void finish()
    {
        s.assign(p.size(), 0);
        for (size_t i = 1; i < p.size(); ++i)
            s[i] = s[i - 1] + std::sqrt((p[i].x - p[i - 1].x) * (p[i].x - p[i - 1].x) + (p[i].y - p[i - 1].y) * (p[i].y - p[i - 1].y));
        for (const P2& q : p)
            minX = std::min(minX, q.x), minY = std::min(minY, q.y), maxX = std::max(maxX, q.x), maxY = std::max(maxY, q.y);
    }

    struct Near
    {
        size_t segment = 0;
        double along = 0;    // 0 to 1 within the segment.
        double distance = 1e300;
    };

    // Nearest point. Ties keep the lower segment, so every caller agrees.
    Near nearest(double x, double y) const
    {
        Near best;
        double bestSq = 1e300;
        for (size_t i = 0; i + 1 < p.size(); ++i)
        {
            const double dx = p[i + 1].x - p[i].x, dy = p[i + 1].y - p[i].y, len = dx * dx + dy * dy;
            const double t = len > 0 ? std::clamp(((x - p[i].x) * dx + (y - p[i].y) * dy) / len, 0.0, 1.0) : 0;
            const double ex = x - (p[i].x + t * dx), ey = y - (p[i].y + t * dy), sq = ex * ex + ey * ey;
            if (sq < bestSq)
                bestSq = sq, best.segment = i, best.along = t;
        }
        best.distance = std::sqrt(bestSq);
        return best;
    }

    bool outside(double x, double y, double margin) const
    {
        return x < minX - margin || x > maxX + margin || y < minY - margin || y > maxY + margin;
    }
};

// The lift weight: 0 at and beyond the field edge, 1 a ramp's width inside it.
inline double plateau(const genfield::Layout& l, double ramp, double x, double y)
{
    const double u = x - l.originX, v = y - l.originY;
    const double d = std::min({u, l.patchesX * l.patchSize - u, v, l.patchesY * l.patchSize - v});
    return ramp > 0 ? smoothstep(0, ramp, d) : (d > 0 ? 1 : 0);
}

// The test field's own ground behind the Ground interface, so the stream wraps either kind.
class PresetGround final : public genfield::Ground
{
public:
    explicit PresetGround(genfield::Field f) : F(std::move(f)) { F.ground.reset(); }
    double height(double x, double y) const override { return genfield::detail::height(F, x, y); }
    void weights(double x, double y, genfield::Sample& out) const override
    {
        const genfield::Sample s = genfield::sample(F, x, y);
        out.soil = s.soil, out.wetness = s.wetness, out.path = s.path, out.exclusion = s.exclusion;
    }

private:
    genfield::Field F;
};
} // namespace detail

// Surface materials, summing to 1.
struct Materials
{
    double meadow = 1, dirt = 0, gravel = 0, silt = 0, stone = 0;
};

struct Water
{
    bool wet = false;    // Inside the channel and below its water.
    double level = 0;    // World Z of the water surface, with any flood.
    double depth = 0;    // Level minus ground; negative above the water.
    double currentX = 0, currentY = 0; // Unit direction downstream.
    double speed = 0;    // cm/s.
    double foam = 0;     // 0 to 1: shallow fast water at the ford and the water's edge.
    bool wadeable() const { return !wet || depth <= wadeLimit; }
    double wadeLimit = 35;
};

class Ground final : public genfield::Ground
{
public:
    Ground(std::shared_ptr<const genfield::Ground> base, const genfield::Layout& layout, const Design& design)
        : Base(std::move(base)), L(layout), D(design)
    {
        const double sx = L.originX + D.springU, sy = L.originY + D.springV;
        const double ex = L.originX + D.endU, ey = L.originY + D.endV;
        Length = std::sqrt((ex - sx) * (ex - sx) + (ey - sy) * (ey - sy));
        Ax = (ex - sx) / Length, Ay = (ey - sy) / Length;
        Qx = -Ay, Qy = Ax;
        Sx = sx, Sy = sy;
        // The centre line, every 25 cm of the straight line, bent sideways away from the ends and ford.
        const int n = std::max(2, static_cast<int>(std::ceil(Length / 25)));
        for (int i = 0; i <= n; ++i)
        {
            const double t = Length * i / n;
            const double taper = detail::smooth(t / 300) * detail::smooth((Length - t) / 300) * (1 - fordWindow(t));
            const double bend = D.bendAmplitude * (2 * detail::noise1(D.seed, t / D.bendWavelength) - 1) * taper;
            Centre.p.push_back({sx + Ax * t + Qx * bend, sy + Ay * t + Qy * bend});
            Param.push_back(t);
        }
        Centre.finish();
        levels();
        // Trails: the main trail across the ford, clipped to the field, and the raised loop.
        const double fx = sx + Ax * D.fordDistance, fy = sy + Ay * D.fordDistance;
        Fx = fx, Fy = fy;
        double lo = -1e300, hi = 1e300;
        auto clip = [&](double origin, double dir, double a, double b) {
            if (std::abs(dir) < 1e-12)
                return;
            double t0 = (a - origin) / dir, t1 = (b - origin) / dir;
            if (t0 > t1)
                std::swap(t0, t1);
            lo = std::max(lo, t0), hi = std::min(hi, t1);
        };
        clip(fx, Qx, L.originX, L.originX + L.patchesX * L.patchSize);
        clip(fy, Qy, L.originY, L.originY + L.patchesY * L.patchSize);
        Main.p = {{fx + Qx * lo, fy + Qy * lo}, {fx + Qx * hi, fy + Qy * hi}};
        Main.finish();
        const double r = D.routeOffset();
        auto addLeg = [&](double x0, double y0, double x1, double y1) {
            const int k = std::max(1, static_cast<int>(std::ceil(std::sqrt((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0)) / 25)));
            for (int i = Raised.p.empty() ? 0 : 1; i <= k; ++i)
                Raised.p.push_back({detail::lerp(x0, x1, double(i) / k), detail::lerp(y0, y1, double(i) / k)});
        };
        addLeg(fx + Qx * r, fy + Qy * r, sx + Qx * r, sy + Qy * r);
        const int arc = std::max(8, static_cast<int>(std::ceil(genfield::dm::kPi * r / 25)));
        for (int i = 1; i <= arc; ++i)
        {
            const double phi = genfield::dm::kPi * i / arc, c = genfield::dm::cos(phi), s = genfield::dm::sin(phi);
            Raised.p.push_back({sx + Qx * r * c - Ax * r * s, sy + Qy * r * c - Ay * r * s});
        }
        addLeg(sx - Qx * r, sy - Qy * r, fx - Qx * r, fy - Qy * r);
        Raised.finish();
    }

    const std::string& error() const { return Error; }

    double height(double x, double y) const override
    {
        const double base = lifted(x, y);
        if (Centre.outside(x, y, Reach))
            return base;
        const Section c = section(x, y);
        return std::min(base, carved(c));
    }

    void weights(double x, double y, genfield::Sample& out) const override
    {
        Base->weights(x, y, out);
        out.path = trail(x, y);
        if (Centre.outside(x, y, Reach + 400))
            return;
        const Section c = section(x, y);
        const double edge = c.distance - c.halfWidth; // Negative in the water.
        out.wetness = std::max(out.wetness, 1 - detail::smoothstep(0, 320, edge));
        out.exclusion = std::max(out.exclusion, kWaterExclusion * (1 - detail::smoothstep(20, 60, edge)));
        const Materials m = materials(x, y);
        out.soil *= 1 - 0.7 * (m.stone + m.gravel) - 0.3 * m.silt;
    }

    Materials materials(double x, double y) const
    {
        Materials m;
        double v[5] = {1, 0, 0, 0, 0}; // meadow, dirt, gravel, silt, stone
        auto paint = [&](int k, double w) {
            w = detail::clamp01(w);
            for (double& e : v)
                e *= 1 - w;
            v[k] += w;
        };
        paint(1, trail(x, y));
        if (!Centre.outside(x, y, Reach + 400))
        {
            const Section c = section(x, y);
            const double edge = c.distance - c.halfWidth;
            const double cut = lifted(x, y) - std::min(lifted(x, y), carved(c));
            const double steep = detail::smoothstep(0.3, 0.45, c.slope);
            const double bank = edge > 0 ? detail::smoothstep(2, 15, cut) : 0;
            paint(1, bank * (1 - steep));
            paint(4, bank * steep);
            paint(2, c.ford * (1 - detail::smoothstep(0, 250, edge)));     // Gravel approaches to the ford.
            paint(3, edge > 0 ? 1 - detail::smoothstep(20, 70, edge) : 0); // Wet silt at the water's edge.
            if (edge <= 0)
            {
                // Under the water the bed is all there is: gravel at the ford, silt in the pools.
                const double gravel = 0.35 + 0.65 * c.ford;
                v[0] = v[1] = v[4] = 0, v[2] = gravel, v[3] = 1 - gravel;
            }
        }
        m.meadow = v[0], m.dirt = v[1], m.gravel = v[2], m.silt = v[3], m.stone = v[4];
        return m;
    }

    genfield::Rgb colour(double x, double y, genfield::Rgb base) const override
    {
        if (Centre.outside(x, y, Reach + 400))
            return base;
        const Materials m = materials(x, y);
        const double original = m.meadow + m.dirt;
        // Match Pine Valley's gravel, wet silt and slate. Leave the approach's pale
        // dirt colour in place where these three material weights fall away.
        return genfield::detail::paint(
            base.r * original + 194 * m.gravel + 116 * m.silt + 100 * m.stone,
            base.g * original + 176 * m.gravel + 109 * m.silt + 118 * m.stone,
            base.b * original + 138 * m.gravel + 98 * m.silt + 121 * m.stone);
    }

    bool allowsSolid(double x, double y, double radius) const override
    {
        const double trailMargin = D.trailHalfWidth + D.trailShoulder + radius;
        for (const detail::Line* line : {&Main, &Raised})
            if (!line->outside(x, y, trailMargin) && line->nearest(x, y).distance < trailMargin)
                return false;
        if (!Centre.outside(x, y, Reach + radius))
        {
            const Section bank = section(x, y);
            const double waterReach = bank.halfWidth + (D.flood + 5) / bank.slope;
            if (bank.distance < waterReach + radius)
                return false;
        }
        return Base->allowsSolid(x, y, radius);
    }

    Water water(double x, double y) const
    {
        Water w;
        w.wadeLimit = D.wadeLimit;
        const Section c = section(x, y);
        const double ground = height(x, y);
        w.level = c.level + D.flood;
        w.depth = w.level - ground;
        // The water is the channel's, never a dip elsewhere below its level (the plateau's ramp).
        const double reach = c.halfWidth + (std::max(0.0, D.flood) + 5) / c.slope;
        w.wet = w.depth > 0 && c.distance <= reach;
        w.currentX = c.tx, w.currentY = c.ty;
        const double pond = detail::smoothstep(Length - D.pondRun, Length, c.t);
        w.speed = 45 * (1 + 0.8 * c.ford) * (1 - 0.85 * pond);
        w.foam = std::max(c.ford * (1 - detail::smoothstep(5, 25, w.depth)), 1 - detail::smoothstep(0, 12, w.depth));
        if (!w.wet)
            w.foam = 0;
        return w;
    }

    // Path weight of the trail network: 1 on a trail, fading to 0 across its shoulder.
    double trail(double x, double y) const
    {
        double best = 0;
        for (const detail::Line* line : {&Main, &Raised})
            if (!line->outside(x, y, D.trailHalfWidth + D.trailShoulder))
                best = std::max(best, 1 - detail::smoothstep(D.trailHalfWidth, D.trailHalfWidth + D.trailShoulder, line->nearest(x, y).distance));
        return best;
    }

    // World positions along the network, for probes, previews and clearances.
    const std::vector<detail::P2>& centreLine() const { return Centre.p; }
    const std::vector<detail::P2>& mainTrail() const { return Main.p; }
    const std::vector<detail::P2>& raisedRoute() const { return Raised.p; } // From the +side fork round the spring.
    double fordX() const { return Fx; }
    double fordY() const { return Fy; }
    double acrossX() const { return Qx; } // Unit direction of the main trail across the ford.
    double acrossY() const { return Qy; }
    double downX() const { return Ax; }
    double downY() const { return Ay; }
    double lowestBed() const { return LowestBed; }
    const Design& design() const { return D; }
    const genfield::Layout& layout() const { return L; }
    double levelAt(double t) const { return interpolate(Level, t); }
    double length() const { return Length; }

    struct Section
    {
        double t = 0;          // Along the straight line, 0 at the spring.
        double distance = 0;   // From the centre line.
        double halfWidth = 0, depth = 0, slope = 0, ford = 0, level = 0;
        double tx = 1, ty = 0; // Downstream tangent.
    };

    // The channel's cross-section nearest a world position: for tools, tests and effects.
    Section inspect(double x, double y) const { return section(x, y); }

private:
    double fordWindow(double t) const
    {
        return 1 - detail::smoothstep(D.fordLength / 2, D.fordLength / 2 + D.fordTaper, std::abs(t - D.fordDistance));
    }

    double halfWidthAt(double t) const
    {
        const double head = detail::lerp(D.headHalfWidth, D.halfWidth, detail::smooth(t / D.headRun));
        return detail::lerp(head, D.pondRadius, detail::smooth((t - (Length - D.pondRun)) / D.pondRun));
    }

    double depthAt(double t) const
    {
        double d = detail::lerp(D.depth, D.pondDepth, detail::smooth((t - (Length - D.pondRun)) / D.pondRun));
        d *= detail::lerp(0.3, 1.0, detail::smooth(t / D.headRun));
        return detail::lerp(d, D.fordClosed ? d : std::min(d, D.fordDepth), fordWindow(t));
    }

    double interpolate(const std::vector<double>& values, double t) const
    {
        const double step = Length / double(Param.size() - 1);
        const double k = std::clamp(t / step, 0.0, double(Param.size() - 1));
        const auto i = std::min(static_cast<size_t>(k), Param.size() - 2);
        return detail::lerp(values[i], values[i + 1], k - double(i));
    }

    double lifted(double x, double y) const { return Base->height(x, y) + D.lift * detail::plateau(L, D.liftRamp, x, y); }

    Section section(double x, double y) const
    {
        const detail::Line::Near n = Centre.nearest(x, y);
        Section c;
        c.t = detail::lerp(Param[n.segment], Param[n.segment + 1], n.along);
        c.distance = n.distance;
        const detail::P2 a = Centre.p[n.segment], b = Centre.p[n.segment + 1];
        const double len = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y));
        if (len > 0)
            c.tx = (b.x - a.x) / len, c.ty = (b.y - a.y) / len;
        c.halfWidth = halfWidthAt(c.t);
        c.depth = depthAt(c.t);
        c.ford = fordWindow(c.t);
        c.slope = detail::lerp(D.bankSlope, D.fordBankSlope, c.ford);
        c.level = interpolate(Level, c.t);
        return c;
    }

    static double carved(const Section& c)
    {
        if (c.distance <= c.halfWidth)
            return c.level - c.depth * (1 - detail::smooth(c.distance / c.halfWidth));
        return c.level + (c.distance - c.halfWidth) * c.slope;
    }

    // The water level at every centre-line node: below both banks by the freeboard, falling
    // downstream and never faster than maxFall.
    void levels()
    {
        const size_t n = Param.size();
        Level.assign(n, 0);
        double rise = 0;
        for (size_t i = 0; i < n; ++i)
        {
            const double t = Param[i], half = halfWidthAt(t) + D.bankRun;
            const detail::P2 at = Centre.p[i];
            double low = 1e300;
            for (double k : {-1.0, -0.5, 0.0, 0.5, 1.0})
                low = std::min(low, lifted(at.x + Qx * half * k, at.y + Qy * half * k));
            if (i == 0)
                low = std::min(low, lifted(at.x - Ax * half, at.y - Ay * half));
            if (i + 1 == n)
                for (double k : {0.5, 1.0})
                    low = std::min(low, lifted(at.x + Ax * half * k, at.y + Ay * half * k));
            // The raised route's legs and loop: the water stays kFloodMax + 12 below them.
            const double r = D.routeOffset();
            double route = std::min(lifted(at.x + Qx * r, at.y + Qy * r), lifted(at.x - Qx * r, at.y - Qy * r));
            if (i == 0)
                route = std::min(route, lifted(at.x - Ax * r, at.y - Ay * r));
            Level[i] = std::min(low - D.freeboard, route - kFloodMax - 12);
            // How far the ground climbs beyond the bank, for the influence radius.
            for (double k : {-1.0, 1.0})
                for (double extra : {150.0, 300.0, 600.0})
                    rise = std::max(rise, lifted(at.x + Qx * (half + extra) * k, at.y + Qy * (half + extra) * k) - Level[i]);
        }
        for (size_t i = 1; i < n; ++i)
            Level[i] = std::min(Level[i], Level[i - 1]);
        for (size_t i = n - 1; i-- > 0;)
            Level[i] = std::min(Level[i], Level[i + 1] + D.maxFall * (Centre.s[i + 1] - Centre.s[i]));
        LowestBed = 1e300;
        for (size_t i = 0; i < n; ++i)
            LowestBed = std::min(LowestBed, Level[i] - depthAt(Param[i]));
        const double minSlope = std::min(D.bankSlope, D.fordBankSlope);
        Reach = std::max(D.halfWidth, D.pondRadius) + std::min(1500.0, (rise + 20) / minSlope) + 20;
        if (D.lift > 0 && LowestBed < 5)
            Error = "the stream bed would reach " + std::to_string(int(LowestBed)) + " cm, at or below the arena floor; raise lift";
    }

    std::shared_ptr<const genfield::Ground> Base;
    genfield::Layout L;
    Design D;
    double Length = 0, Ax = 1, Ay = 0, Qx = 0, Qy = 1, Sx = 0, Sy = 0, Fx = 0, Fy = 0;
    detail::Line Centre, Main, Raised;
    std::vector<double> Param, Level;
    double Reach = 0, LowestBed = 0;
    std::string Error;
};

// Checks a design against a field: sizes, the ford and everything inside the plateau. Empty when fine.
inline std::string validate(const genfield::Field& f, const Design& d)
{
    const double values[] = {d.halfWidth, d.headHalfWidth, d.headRun, d.pondRadius, d.pondRun, d.depth, d.pondDepth, d.fordDepth,
                             d.wadeLimit, d.fordLength, d.fordTaper, d.bankSlope, d.fordBankSlope, d.bankRun, d.freeboard, d.maxFall,
                             d.bendWavelength, d.trailHalfWidth, d.trailShoulder, d.raisedClearance};
    for (double v : values)
        if (!std::isfinite(v) || !(v > 0))
            return "every size, depth and slope must be finite and positive";
    if (!std::isfinite(d.bendAmplitude) || d.bendAmplitude < 0 || d.bendAmplitude >= d.raisedClearance)
        return "bendAmplitude must be at least 0 and below raisedClearance, so the raised route stays dry";
    if (!(d.fordDepth < d.wadeLimit) || !(d.fordDepth <= d.depth))
        return "fordDepth must be below wadeLimit and no deeper than depth";
    if (!(d.bankSlope <= 0.6) || !(d.fordBankSlope <= d.bankSlope))
        return "bankSlope must be at most 0.6 (31 degrees) and fordBankSlope no steeper";
    if (!std::isfinite(d.flood) || d.flood < 0 || d.flood > kFloodMax)
        return "flood must be between 0 and " + std::to_string(int(kFloodMax)) + " cm";
    if (!(d.freeboard >= kFloodMax + 5))
        return "freeboard must be at least kFloodMax + 5 cm, so a flood stays inside the banks";
    if (!std::isfinite(d.lift) || d.lift < 0 || !std::isfinite(d.liftRamp) || d.liftRamp < 0 || (d.lift > 0 && d.lift / d.liftRamp > 0.35))
        return "lift must be at least 0 with a ramp no steeper than 0.35";
    const double length = std::sqrt((d.endU - d.springU) * (d.endU - d.springU) + (d.endV - d.springV) * (d.endV - d.springV));
    if (!std::isfinite(length) || length < 800)
        return "the spring and pond must be at least 8 m apart";
    if (!(d.fordDistance >= 250) || !(d.fordDistance <= length - d.pondRadius - 250))
        return "the ford must sit at least 2.5 m from the spring and from the pond's edge";
    // Everything stays on the plateau, so the bed never meets its ramp.
    const genfield::Layout& l = f.layout;
    const double w = l.patchesX * l.patchSize, h = l.patchesY * l.patchSize, m = d.liftRamp;
    const double ax = (d.endU - d.springU) / length, ay = (d.endV - d.springV) / length, qx = -ay, qy = ax, r = d.routeOffset();
    auto inside = [&](double u, double v, double pad) { return u - pad >= m && u + pad <= w - m && v - pad >= m && v + pad <= h - m; };
    const double fu = d.springU + ax * d.fordDistance, fv = d.springV + ay * d.fordDistance;
    if (!inside(d.springU, d.springV, r) || !inside(d.endU, d.endV, d.pondRadius + d.bankRun) || !inside(fu + qx * r, fv + qy * r, 0) ||
        !inside(fu - qx * r, fv - qy * r, 0))
        return "the stream, pond and raised route need more room: use at least 3 x 2 patches along the long axis, or 3 x 3";
    return {};
}

struct Built
{
    std::string error;
    std::shared_ptr<const Ground> ground;
    genfield::Field field; // The input field with the stream's ground.
    bool ok() const { return error.empty(); }
};

// Carves the design into a field's ground (its source, or the preset when it has none).
inline Built build(const genfield::Field& f, const Design& d)
{
    Built out;
    if (std::string e = genfield::validate(f); !e.empty())
        return out.error = e, out;
    if (std::string e = validate(f, d); !e.empty())
        return out.error = e, out;
    std::shared_ptr<const genfield::Ground> base = f.ground;
    if (!base)
        base = std::make_shared<detail::PresetGround>(f);
    auto ground = std::make_shared<Ground>(base, f.layout, d);
    if (!ground->error().empty())
        return out.error = ground->error(), out;
    out.ground = ground;
    out.field = f;
    out.field.ground = ground;
    return out;
}

// Clearances for BiomeRecipes, field-local: the water, the ford's landings and dry approaches, and
// both trails. Pass them in the recipe's overrides so nothing solid stands where a horse must go.
inline std::vector<biome::Override> overrides(const Ground& g)
{
    const genfield::Layout& l = g.layout();
    const Design& d = g.design();
    std::vector<biome::Override> out;
    auto local = [&](const detail::P2& p) { return detail::P2{p.x - l.originX, p.y - l.originY}; };
    auto along = [&](const std::vector<detail::P2>& line, const char* name, double halfWidth, bool groundCover, size_t every) {
        for (size_t i = 0; i + 1 < line.size(); i += every)
        {
            const detail::P2 a = local(line[i]), b = local(line[std::min(i + every, line.size() - 1)]);
            out.push_back({name, a.x, a.y, b.x, b.y, halfWidth, true, true, groundCover});
        }
    };
    along(g.centreLine(), "StreamChannel", std::max(d.halfWidth, d.pondRadius) + 80, true, 6);
    const double r = d.routeOffset();
    const detail::P2 a = local({g.fordX() - g.acrossX() * r, g.fordY() - g.acrossY() * r});
    const detail::P2 b = local({g.fordX() + g.acrossX() * r, g.fordY() + g.acrossY() * r});
    out.push_back({"FordLanding", a.x, a.y, b.x, b.y, d.trailHalfWidth + 120, true, true, false});
    along(g.mainTrail(), "StreamTrail", d.trailHalfWidth + 40, false, 1);
    along(g.raisedRoute(), "RaisedRoute", d.trailHalfWidth + 40, false, 6);
    return out;
}

// One vertex of the water sheet. Depth tints it; foam whitens it (stored in vertex alpha).
struct WaterVertex
{
    double x = 0, y = 0, z = 0;
    double depth = 0, foam = 0;
    bool operator==(const WaterVertex&) const = default;
};

// The water sheet over lattice cells [x0, x1) × [y0, y1), on the layout's own lattice, so neighbouring
// patches share every edge vertex. Six vertices per wet cell, facing up, in row-major order. Any
// source with `Water water(double x, double y) const` can use it (Watercourse's network does).
template <class Source>
inline std::vector<WaterVertex> waterSheetOf(const Source& g, const genfield::Layout& l, const genfield::Region& r)
{
    std::vector<WaterVertex> out;
    struct Corner
    {
        WaterVertex v;
        bool wet = false;
    };
    auto corner = [&](int64_t i, int64_t j) {
        const double x = genfield::latticeX(l, i), y = genfield::latticeY(l, j);
        const Water w = g.water(x, y);
        return Corner{{x, y, w.level, w.depth, w.foam}, w.wet && w.depth > 0.5};
    };
    for (int64_t j = r.y0; j < r.y1; ++j)
        for (int64_t i = r.x0; i < r.x1; ++i)
        {
            const Corner c00 = corner(i, j), c10 = corner(i + 1, j), c01 = corner(i, j + 1), c11 = corner(i + 1, j + 1);
            if (!(c00.wet || c10.wet || c01.wet || c11.wet))
                continue;
            // Same diagonal as the ground (genfield::risingDiagonal), wound to face +Z.
            if (genfield::risingDiagonal(i, j))
                out.insert(out.end(), {c00.v, c11.v, c10.v, c00.v, c01.v, c11.v});
            else
                out.insert(out.end(), {c00.v, c01.v, c10.v, c10.v, c01.v, c11.v});
        }
    return out;
}

// The stream's water sheet over lattice cells [x0, x1) × [y0, y1).
inline std::vector<WaterVertex> waterSheet(const Ground& g, const genfield::Region& r) { return waterSheetOf(g, g.layout(), r); }

// A fingerprint of the water and the carved ground over the fixture, for peers to compare.
inline uint64_t digest(const Ground& g)
{
    const genfield::Layout& l = g.layout();
    uint64_t h = genfield::mix(kVersion);
    auto add = [&](double v) {
        const auto q = static_cast<int64_t>(std::llround(v * 10)); // Millimetres.
        h = genfield::mix(h ^ static_cast<uint64_t>(q));
    };
    const int64_t nx = l.patchesX * genfield::cellsPerPatch(l), ny = l.patchesY * genfield::cellsPerPatch(l);
    for (int64_t j = 0; j <= ny; j += 2)
        for (int64_t i = 0; i <= nx; i += 2)
        {
            const double x = genfield::latticeX(l, i), y = genfield::latticeY(l, j);
            const Water w = g.water(x, y);
            add(g.height(x, y));
            add(w.wet ? w.level : 0);
            if (w.wet)
            {
                add(100 * w.currentX);
                add(100 * w.currentY);
                add(w.speed);
                add(100 * w.foam);
            }
        }
    return h;
}

// The planet's downstream direction where a field sits: from the simulation cell under (x, y),
// planet field coordinates on `face`, towards its drainage cell, projected onto the face plane.
struct Drainage
{
    std::string error;
    double dirX = 1, dirY = 0;
    int cell = -1, down = -1;
    double cellHeight = 0, downHeight = 0; // Simulation elevations, m.
    bool ok() const { return error.empty(); }
};

inline Drainage drainage(const planetground::Snapshot& s, int face, double x, double y, const planetground::Scale& scale = {})
{
    Drainage out;
    if (!s.world)
        return out.error = "no planet snapshot", out;
    const double S = planetground::cmPerFaceUnit(scale), u = x / S, v = y / S;
    const planet::Grid& g = s.world->grid;
    out.cell = g.nearest(planet::cube(face, u, v));
    out.down = s.world->cells[size_t(out.cell)].down;
    if (out.down < 0)
        return out.error = "the cell under the field drains nowhere (a sea or a closed basin)", out;
    out.cellHeight = s.world->cells[size_t(out.cell)].h, out.downHeight = s.world->cells[size_t(out.down)].h;
    const planet::V d = g.points[size_t(out.down)] - g.points[size_t(out.cell)];
    constexpr double e = 1e-6;
    const planet::V ju = (planet::cube(face, u + e, v) - planet::cube(face, u - e, v)) * (1 / (2 * e));
    const planet::V jv = (planet::cube(face, u, v + e) - planet::cube(face, u, v - e)) * (1 / (2 * e));
    // Least squares: the face-plane step whose image best matches the drainage edge.
    const double a = ju.dot(ju), b = ju.dot(jv), c = jv.dot(jv), p = ju.dot(d), q = jv.dot(d), det = a * c - b * b;
    if (!(std::abs(det) > 1e-30))
        return out.error = "the face projection is degenerate here", out;
    const double du = (c * p - b * q) / det, dv = (a * q - b * p) / det, n = std::sqrt(du * du + dv * dv);
    if (!(n > 0))
        return out.error = "the drainage edge is perpendicular to the face", out;
    out.dirX = du / n, out.dirY = dv / n;
    return out;
}

} // namespace stream

GENFIELD_EXACT_END
