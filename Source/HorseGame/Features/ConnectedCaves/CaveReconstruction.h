#pragma once
// A possible, explicitly inferred access to a modeled karst passage. The planet simulation has no
// openings: this is an opt-in design proposal, not a measured cave entrance or spring. Distances
// here are centimetres. A caller must install its carved ground and ceiling together in a level
// without other collision intersecting the volume. It is not enabled automatically.
#include "Features/ConnectedCaves/ConnectedCaves.h"
#include "Features/GenerationField/Field.h"
#include <functional>
#include <string>
#include <vector>

namespace connectedcaves
{
struct CavePoint { double x = 0, y = 0, z = 0; };
struct CaveTriangle { CavePoint a, b, c; };
struct CaveLayout
{
    double x0 = 0, x1 = 0, y = 0;
    double halfWidth = 900;  // Broad bank and a separate stream at the right edge.
    double rampLength = 60000;
    double step = 500;
    double entryDepth = 11900; // One metre above the model's stream surface.
};
struct CaveReconstruction
{
    CaveLayout layout;
    std::string error;
    std::vector<double> x, surface, floor, roof;
    std::vector<bool> wet;
    std::vector<CaveTriangle> ceiling, water, barriers;
    bool hasWater = false;
    bool ok() const { return error.empty(); }
};
using CaveHeight = std::function<double(double, double)>;
using CaveSample = std::function<Sample(double, double, double)>;

// The caller supplies field dimensions as well as samples; no passage is made for a tiny field,
// shallow void, flooded bank, steep terrain or a sampled break in the underlying cave. An existing
// cave alone does not establish that the inferred opening is real.
inline CaveReconstruction reconstruct(const CaveLayout& l, double fieldMinX, double fieldMaxX,
                                       double fieldMinY, double fieldMaxY,
                                       const CaveHeight& height, const CaveSample& read)
{
    CaveReconstruction out;
    out.layout = l;
    auto bad = [&](const char* text) { out.error = text; return out; };
    if (!height || !read || !std::isfinite(l.x0) || !std::isfinite(l.x1) || !std::isfinite(l.y) ||
        !std::isfinite(l.halfWidth) || !std::isfinite(l.rampLength) || !std::isfinite(l.step) ||
        !std::isfinite(l.entryDepth) || l.halfWidth < 600 || l.step < 50 || l.step > 1000 ||
        l.entryDepth < 11800 || l.entryDepth > 11900 || l.rampLength < l.entryDepth * 5 ||
        l.x1 - l.x0 < l.rampLength + 2000 || l.x0 < fieldMinX || l.x1 > fieldMaxX ||
        l.y - l.halfWidth < fieldMinY || l.y + l.halfWidth > fieldMaxY)
        return bad("cave footprint, ramp, or field is unsuitable");
    const double length = l.x1 - l.x0;
    if (!std::isfinite(length) || length / l.step > 10000)
        return bad("cave sampling resolution is unsuitable");
    const int count = int(std::ceil(length / l.step));
    if (count < 1 || count > 10000)
        return bad("cave sampling resolution is unsuitable");
    const double actualStep = length / count;
    for (int i = 0; i <= count; ++i)
    {
        const double x = l.x0 + actualStep * i;
        const double z = height(x, l.y);
        if (!std::isfinite(z))
            return bad("ground is unavailable");
        const double t = std::min(1.0, (x - l.x0) / l.rampLength);
        const double floor = z - l.entryDepth * t;
        if (!out.floor.empty() && std::abs(floor - out.floor.back()) > actualStep * .25)
            return bad("ground makes the access too steep");
        out.x.push_back(x);
        out.surface.push_back(z);
        out.floor.push_back(floor);
        out.roof.push_back(std::min(z - 50, floor + 500));
        bool wet = false;
        if (t >= 1)
        {
            // Check both the bank and stream side against the same volume used by inspection.
            for (double y : {l.y - l.halfWidth * .5, l.y, l.y + l.halfWidth * .5})
            {
                const double sideHeight = height(x, y);
                if (!std::isfinite(sideHeight) || std::abs(sideHeight - z) > 50)
                    return bad("chamber terrain varies too sharply");
                const Sample s = read(x, y, l.entryDepth / 100);
                if (!s.valid || !s.inVoid || s.saturated ||
                    (l.entryDepth / 100 - s.ceilingDepth) < 3)
                    return bad("modeled cave does not contain a dry, high bank");
                const Sample stream = read(x, y, CentreDepth);
                if (stream.discharge > 0)
                    wet = true;
            }
        }
        // Check the full proposed channel width against the same simulation volume.
        for (double dy : {-300.0, 0.0, 300.0})
        {
            const Sample atWater = read(x, l.y + l.halfWidth * .65 + dy, CentreDepth);
            wet = wet && atWater.valid && atWater.discharge > 0 && atWater.floorDepth >= CentreDepth + StreamThickness;
        }
        wet = t >= 1 && wet;
        out.wet.push_back(wet);
        out.hasWater = out.hasWater || wet;
    }
    // Roof covers only the full-depth chamber; the inferred access ramp remains an open trench.
    // Keeping the roof away from the daylight transition guarantees free head clearance there.
    for (size_t i = 1; i < out.x.size(); ++i)
    {
        if (out.x[i - 1] < l.x0 + l.rampLength)
            continue;
        const double left = l.y - l.halfWidth, right = l.y + l.halfWidth;
        CavePoint a{out.x[i-1], left, out.roof[i-1]}, b{out.x[i], left, out.roof[i]},
                  c{out.x[i], right, out.roof[i]}, d{out.x[i-1], right, out.roof[i-1]};
        out.ceiling.push_back({a, c, b});
        out.ceiling.push_back({a, d, c});
        // A sheet is only emitted where the actual modeled discharge is present at both ends.
        const double wy = l.y + l.halfWidth * .65;
        if (out.wet[i-1] && out.wet[i])
        {
            const double wa = height(out.x[i-1], wy) - CentreDepth * 100;
            const double wb = height(out.x[i], wy) - CentreDepth * 100;
            CavePoint e{out.x[i-1], wy - 100, wa}, f{out.x[i], wy - 100, wb},
                      g{out.x[i], wy + 100, wb}, h{out.x[i-1], wy + 100, wa};
            out.water.push_back({e, f, g});
            out.water.push_back({e, g, h});
            // A low barrier keeps riders on the dry bank, away from six metres of water.
            const double by = wy - 320;
            CavePoint p{out.x[i-1], by, out.floor[i-1]}, q{out.x[i], by, out.floor[i]},
                      r{out.x[i], by, out.floor[i] + 180}, s{out.x[i-1], by, out.floor[i-1] + 180};
            out.barriers.push_back({p, q, r});
            out.barriers.push_back({p, r, s});
            auto cap = [&](size_t j) {
                const double z = out.floor[j], xx = out.x[j];
                CavePoint ca{xx, by, z}, cb{xx, l.y + l.halfWidth, z},
                          cc{xx, l.y + l.halfWidth, z + 180}, cd{xx, by, z + 180};
                out.barriers.push_back({ca, cb, cc});
                out.barriers.push_back({ca, cc, cd});
            };
            if (i < 2 || !out.wet[i - 2])
                cap(i - 1);
            if (i + 1 == out.x.size() || !out.wet[i + 1])
                cap(i);
        }
    }
    // Close the far end: it is not an inferred exit or a spring.
    const double end = out.x.back();
    const CavePoint a{end, l.y - l.halfWidth, out.floor.back()}, b{end, l.y + l.halfWidth, out.floor.back()},
                    c{end, l.y + l.halfWidth, out.roof.back()}, d{end, l.y - l.halfWidth, out.roof.back()};
    out.barriers.push_back({a, b, c});
    out.barriers.push_back({a, c, d});
    if (out.ceiling.empty())
        return bad("chamber resolution is unsuitable");
    return out;
}

// Ground wrapper helper. The player bank is at the model's dry depth; the narrow side channel
// descends to the model's six-metre stream bed only where discharge was observed. A linear feather
// rejoins the unmodified terrain at the sides. This must replace the original collision, not overlay it.
inline double reconstructedHeight(const CaveReconstruction& cave, double x, double y, double original)
{
    const CaveLayout& l = cave.layout;
    if (!cave.ok() || cave.x.size() < 2 || x <= l.x0 || x >= l.x1 || std::abs(y - l.y) >= l.halfWidth)
        return original;
    const auto at = std::upper_bound(cave.x.begin(), cave.x.end(), x);
    const size_t i = size_t(at - cave.x.begin() - 1);
    const double t = (x - cave.x[i]) / (cave.x[i + 1] - cave.x[i]);
    const double depth0 = cave.surface[i] - cave.floor[i];
    const double depth1 = cave.surface[i + 1] - cave.floor[i + 1];
    const double depth = depth0 + (depth1 - depth0) * t;
    const double edge = std::clamp((l.halfWidth - std::abs(y - l.y)) / 150.0, 0.0, 1.0);
    double extra = 0;
    if (cave.wet[i] && cave.wet[i + 1])
    {
        const double offset = std::abs(y - (l.y + l.halfWidth * .65));
        extra = 700 * std::clamp((300 - offset) / 150.0, 0.0, 1.0);
    }
    return original - edge * (depth + extra);
}
// Installed as the generation field's source, so the same triangles provide terrain and collision.
class ReconstructedGround final : public genfield::Ground
{
public:
    ReconstructedGround(std::shared_ptr<const genfield::Ground> inner, CaveReconstruction cave)
        : Inner(std::move(inner)), Cave(std::move(cave)) {}
    double height(double x, double y) const override
    {
        return reconstructedHeight(Cave, x, y, Inner->height(x, y));
    }
    void weights(double x, double y, genfield::Sample& out) const override
    {
        Inner->weights(x, y, out);
        if (inside(x, y))
            out.exclusion = 1;
    }
    bool allowsSolid(double x, double y, double radius) const override
    {
        const auto& l = Cave.layout;
        const bool intersects = x + radius >= l.x0 && x - radius <= l.x1 &&
                                std::abs(y - l.y) <= l.halfWidth + radius;
        return !intersects && Inner->allowsSolid(x, y, radius);
    }
    genfield::Rgb colour(double x, double y, genfield::Rgb c) const override { return Inner->colour(x, y, c); }
    bool paintsFaces() const override { return Inner->paintsFaces(); }
    void paint(double x, double y, const genfield::Sample& sample, double nz, genfield::Rgb& rgb) const override
    {
        Inner->paint(x, y, sample, nz, rgb);
    }
    const CaveReconstruction& cave() const { return Cave; }
private:
    bool inside(double x, double y) const
    {
        const auto& l = Cave.layout;
        return x >= l.x0 && x <= l.x1 && std::abs(y - l.y) <= l.halfWidth;
    }
    std::shared_ptr<const genfield::Ground> Inner;
    CaveReconstruction Cave;
};
} // namespace connectedcaves
