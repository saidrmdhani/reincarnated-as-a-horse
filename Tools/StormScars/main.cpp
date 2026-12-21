// StormScars readout. No engine needed.
//   build/storm-scars regions          each hazard in its own region of the water fixture, hour by hour
//   build/storm-scars planet [steps]   hazards the planet sends to the temperate anchor (seed 73, depth 4, step 240)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wshadow"
#include "Features/PlanetGround/PlanetGround.h"
#pragma GCC diagnostic pop
#include "Features/BridgeSpan/BridgeSpan.h"
#include "Features/StormScars/StormScars.h"
#include <cstdio>
#include <cstdlib>
#include <string>

namespace
{
std::string counts(const std::vector<stormscars::Piece>& pieces)
{
    int n[size_t(stormscars::Mark::Count)] = {};
    for (const stormscars::Piece& p : pieces)
        ++n[size_t(p.mark)];
    std::string out;
    for (size_t m = 0; m < size_t(stormscars::Mark::Count); ++m)
        if (n[m])
            out += std::string(out.empty() ? "" : ", ") + stormscars::markName(stormscars::Mark(m)) + " " + std::to_string(n[m]);
    return out.empty() ? "nothing" : out;
}

int regions()
{
    genfield::Field f;
    f.layout.patchesX = 3, f.layout.patchesY = 2;
    const stream::Built built = stream::build(f, stream::authored(f));
    const bridgespan::Design design;
    const bridgespan::Site site = bridgespan::locate(built.field, *built.ground, design).site;
    stormscars::Terrain t = stormscars::terrainFor(built.field, built.ground.get());
    const auto fr = bridgespan::detail::frame(site);
    t.bridge.present = true, t.bridge.standing = true, t.bridge.cx = fr.cx, t.bridge.cy = fr.cy, t.bridge.ax = fr.ax, t.bridge.ay = fr.ay;
    t.bridge.halfSpan = bridgespan::detail::cm(site.halfSpan), t.bridge.halfWidth = bridgespan::detail::cm(site.halfWidth);
    t.bridge.deckTop = bridgespan::detail::cm(site.deckTop);
    t.keep = {stormscars::keepFor(t.bridge, bridgespan::detail::cm(site.runA), bridgespan::detail::cm(site.runB), design.approach)};
    std::printf("water fixture: seed 73, 3 x 2, ford (%.0f, %.0f), bridge (%.0f, %.0f)\n", t.stream->fordX(), t.stream->fordY(), fr.cx, fr.cy);
    for (uint8_t k = 0; k < uint8_t(stormscars::Hazard::Count); ++k)
    {
        stormscars::Ledger l;
        const stormscars::Event e = stormscars::site(t, stormscars::Hazard(k), 1, l.seed, 1);
        l.propose(e, t.field->layout);
        const stormscars::Timing tm = stormscars::timing(e.kind);
        const bool takes = stormscars::takesBridge(t, e).has_value();
        std::printf("\n%s at (%.0f, %.0f), radius %.0f, heading %.0f%s\n", stormscars::hazardName(e.kind), e.cx(), e.cy(), e.r(), e.headingDeg(),
                    takes ? ", takes the bridge" : "");
        for (double h : {0.0, tm.rise * 0.5, tm.peakEnd() - 0.01, tm.recedeEnd() + 1, tm.recedeEnd() + tm.scar * 0.5, tm.end() + 1})
        {
            const auto hour = uint32_t(h);
            const auto pieces = stormscars::scars(t, l, hour);
            const stormscars::Moment m = stormscars::momentAt(l.events[0], hour);
            std::printf("  hour %4u %-9s %s\n             %s\n", hour, stormscars::phaseName(m.phase), stormscars::travel(t, l, hour, pieces).summary().c_str(),
                        counts(pieces).c_str());
        }
        const stormscars::Ledger& cl = l;
        const double mid = tm.rise * 0.5 + 0.01;
        const auto c = stormscars::cues(t, cl, mid, e.cx() + 400, e.cy() - 300, 0, stormscars::scars(t, cl, uint32_t(mid)));
        if (!c.empty())
            std::printf("  cue for a rider 5 m away facing +X: %s\n", c[0].text.c_str());
    }
    return 0;
}

int planetScan(int steps)
{
    const planetground::Snapshot snap = planetground::simulate(73, 4, 240);
    const planetground::Anchor a = planetground::temperate(snap);
    const int cell = snap.world->grid.nearest(planet::cube(a.face, a.u, a.v));
    planet::World w = *snap.world;
    const auto reports = stormscars::scanPlanet(w, cell, 240 + steps);
    std::printf("temperate anchor face %d (%.3f, %.3f), cell %d: %zu hazards in %d steps\n", a.face, a.u, a.v, cell, reports.size(), steps);
    for (const stormscars::Report& r : reports)
        std::printf("  step %d (hour %d) cell %d: %s %s, intensity %.2f\n", r.step, (r.step - 240) * 6, r.cell, stormscars::hazardName(r.kind),
                    stormscars::variantName(r.variant), r.intensity);
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    const std::string cmd = argc > 1 ? argv[1] : "regions";
    if (cmd == "regions")
        return regions();
    if (cmd == "planet")
        return planetScan(argc > 2 ? std::atoi(argv[2]) : 800);
    std::fprintf(stderr, "usage: storm-scars regions | planet [steps]\n");
    return 2;
}
