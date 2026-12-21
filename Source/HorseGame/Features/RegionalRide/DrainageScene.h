#pragma once
// The controlled cell-384 replay. Coordinates are an unscaled tangent chart of the real
// simulated cell centres; it is deliberately independent of the art-test valley.
#include "Features/RegionalRide/DrainageReplay.h"
#include "Features/GlobeEntry/GlobeEntry.h"
#include "Features/StreamFord/StreamFord.h"

namespace regionalride
{
struct Segment { int from, to; double x0, y0, x1, y1; };

inline double distance(const Segment& s, double x, double y)
{
    const double dx = s.x1 - s.x0, dy = s.y1 - s.y0;
    const double length2 = dx * dx + dy * dy;
    const double t = length2 > 0 ? std::clamp(((x-s.x0)*dx + (y-s.y0)*dy) / length2, 0.0, 1.0) : 0;
    return std::hypot(x - s.x0 - t*dx, y - s.y0 - t*dy);
}

class DrainageGround final : public genfield::Ground
{
public:
    DrainageGround(std::shared_ptr<const globeentry::ChartGround> base, std::vector<Segment> active,
                   std::vector<Segment> abandoned, bool inland)
        : Base(std::move(base)), Active(std::move(active)), Abandoned(std::move(abandoned)), Inland(inland) {}
    double nearest(const std::vector<Segment>& segments, double x, double y) const
    {
        double d = 1e100;
        for (const auto& s : segments) d = std::min(d, distance(s, x, y));
        return d;
    }
    double activeDistance(double x, double y) const
    {
        double d = nearest(Active, x, y);
        if (Inland && !Active.empty())
            d = std::min(d, std::hypot(x - Active.back().x1, y - Active.back().y1) - 250);
        return d;
    }
    double height(double x, double y) const override
    {
        const double wet = 1 - genfield::detail::smoothstep(100, 240, activeDistance(x, y));
        const double dry = 1 - genfield::detail::smoothstep(100, 240, nearest(Abandoned, x, y));
        return Base->height(x, y) - 65 * std::max(wet, dry);
    }
    void weights(double x, double y, genfield::Sample& out) const override
    {
        Base->weights(x, y, out);
        if (activeDistance(x, y) < 150) out.exclusion = 1;
    }
    bool allowsSolid(double x, double y, double radius) const override
    {
        return activeDistance(x, y) >= 240 + radius && nearest(Abandoned, x, y) >= 240 + radius;
    }
    genfield::Rgb colour(double x, double y, genfield::Rgb base) const override
    {
        const double dry = 1 - genfield::detail::smoothstep(100, 240, nearest(Abandoned, x, y));
        const double wet = 1 - genfield::detail::smoothstep(100, 240, activeDistance(x, y));
        const double t = dry * (1 - wet);
        return {uint8_t(base.r*(1-t) + 132*t), uint8_t(base.g*(1-t) + 119*t), uint8_t(base.b*(1-t) + 95*t)};
    }
    stream::Water water(double x, double y) const
    {
        stream::Water w;
        const double d = activeDistance(x, y);
        w.level = Base->height(x, y) - 20;
        w.depth = w.level - height(x, y);
        w.wet = d < 150 && w.depth > 0.5;
        w.foam = 0;
        return w;
    }
    std::shared_ptr<const globeentry::ChartGround> Base;
    std::vector<Segment> Active, Abandoned;
    bool Inland = false;
};

struct DrainageScene
{
    std::string error;
    globeentry::Region region;
    genfield::Field field;
    std::shared_ptr<const DrainageGround> ground;
    DrainageReplay replay;
    uint64_t digest = 0;
    bool ok() const { return error.empty(); }
};

inline DrainageScene buildDrainageScene(const planetground::Snapshot& before, const planetground::Snapshot& after,
                                        globeentry::Settings settings, bool showBefore)
{
    DrainageScene out;
    out.replay = compareDrainage(before, after, 384);
    if (!out.replay.ok()) return out.error = out.replay.error, out;
    if (before.seed != 73 || before.step != 874 || after.step != 875 || out.replay.after.size() < 2 ||
        out.replay.after[1] != 1496 || out.replay.after.back() != 1496 || !out.replay.beforeReachesSea ||
        out.replay.afterReachesSea || out.replay.before == out.replay.after ||
        std::none_of(after.world->events.begin(), after.world->events.end(), [](const planet::Event& event) {
            return event.step == 874 && event.cell == 1496 && std::string_view(event.kind) == "quake";
        }))
        return out.error = "not the controlled seed-73 diversion", out;
    settings.seed = 73; settings.depth = 4; settings.step = showBefore ? 874 : 875;
    globeentry::Region& r = out.region;
    r.settings = settings; r.cell = 384; r.edge = 0;
    const auto& world = *(showBefore ? before.world : after.world);
    const auto& points = world.grid.points;
    r.basis.centre = points[384];
    const planet::V target = points[size_t(out.replay.after[1])];
    r.basis.east = (target - r.basis.centre * target.dot(r.basis.centre)).unit();
    r.basis.south = r.basis.east.cross(r.basis.centre);
    r.ground = std::make_shared<globeentry::ChartGround>(showBefore ? before : after, settings, r.basis);
    r.fieldSeed = genfield::mix(73 ^ 0x647261696e616765ULL);
    const auto& cell = world.cells[384];
    r.down = cell.down; r.area = cell.area; r.elevation = cell.h; r.temperature = cell.temp; r.rain = cell.meanRain;
    auto segments = [&](const std::vector<int>& path, std::vector<Segment>& result) {
        for (size_t i = 1; i < path.size(); ++i)
        {
            const auto a = points[size_t(path[i-1])], b = points[size_t(path[i])];
            if (a.dot(r.basis.centre) <= 0.01 || b.dot(r.basis.centre) <= 0.01) return false;
            Segment s{path[i-1], path[i], 0, 0, 0, 0};
            globeentry::chartOf(r.basis, globeentry::cmPerRadian(settings), a, s.x0, s.y0);
            globeentry::chartOf(r.basis, globeentry::cmPerRadian(settings), b, s.x1, s.y1);
            result.push_back(s);
        }
        return true;
    };
    std::vector<Segment> old, now;
    if (!segments(out.replay.before, old) || !segments(out.replay.after, now))
        return out.error = "drainage reaches outside the tangent chart", out;
    std::vector<Segment> abandoned;
    if (!showBefore)
        for (const Segment& s : old)
            if (std::none_of(now.begin(), now.end(), [&](const Segment& n) { return n.from == s.from && n.to == s.to; }))
                abandoned.push_back(s);
    out.ground = std::make_shared<DrainageGround>(r.ground, showBefore ? old : now, abandoned,
                                                   showBefore ? !out.replay.beforeReachesSea : !out.replay.afterReachesSea);
    out.field = globeentry::fieldFor(r);
    out.field.ground = out.ground;
    // Four separate, dry starts near the fork, located from the composed ground rather than an
    // unrelated valley. Each is checked against the same surface used by streaming.
    for (double x = -4000; x <= 4000 && r.starts.size() < 4; x += 500)
        for (double y = -4000; y <= 4000 && r.starts.size() < 4; y += 500)
        {
            double z = 0;
            if (!out.ground->allowsSolid(x, y, globeentry::kFlatRadius) || !globeentry::flatAndDry(out.field, x, y, &z)) continue;
            bool clear = true;
            for (const auto& s : r.starts) if (std::hypot(x-s.x, y-s.y) < 400) clear = false;
            if (clear) r.starts.push_back({x,y,z,0});
        }
    if (r.starts.size() != 4) return out.error = "no safe starts near the drainage fork", out;
    r.routeFrom = -4000; r.routeTo = 4000;
    out.digest = genfield::mix(planetground::digest(before) ^ genfield::mix(planetground::digest(after)) ^
                               globeentry::digest(r) ^ uint64_t(showBefore));
    return out;
}
} // namespace regionalride
