// Strata readouts without the engine. See Tools/Strata/README.md.
//   build/strata history [--seed N] [--step N]       the site's history and design
//   build/strata digest [--seed N] [--rock NAME]      the arena digest every peer must match
//   build/strata census [--seed N] [--rock NAME]      landforms, substrates and finishes over 300 m
//   build/strata cover [--seed N] [--rock NAME]       outcrops and stones on the arena fixture
#include "Features/Strata/StrataCover.h"
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

namespace
{
struct Args
{
    uint32_t seed = 75;
    int step = 240;
    std::string rock;
};

struct Setup
{
    planetground::Snapshot snap;
    planetground::Anchor anchor;
    genfield::Field planet, arena, strataArena, strataPlanet;
    strata::History history;
    strata::Design design;
};

Setup setup(const Args& a)
{
    Setup s;
    s.snap = planetground::simulate(a.seed, 4, a.step);
    s.anchor = planetground::temperate(s.snap);
    const planetground::Placed placed = planetground::place(s.snap, s.anchor, {}, 4, 2);
    if (!placed.ok())
    {
        std::fprintf(stderr, "%s\n", placed.error.c_str());
        std::exit(1);
    }
    s.planet = placed.field;
    s.arena = planetground::toArena(placed.field);
    s.history = strata::fromPlanet(s.snap, s.anchor.face, placed.field.layout.originX, placed.field.layout.originY);
    if (!a.rock.empty() && !strata::rockFromName(a.rock, s.history.rock))
    {
        std::fprintf(stderr, "unknown rock %s\n", a.rock.c_str());
        std::exit(1);
    }
    s.design = strata::design(s.history);
    const auto& framed = static_cast<const planetground::ArenaGround&>(*s.arena.ground);
    s.strataArena = strata::wrap(s.arena, s.history, s.design, framed.planetX(0), framed.planetY(0), true);
    s.strataPlanet = strata::wrap(s.planet, s.history, s.design, 0, 0, false);
    return s;
}
} // namespace

int main(int argc, char** argv)
{
    const std::string cmd = argc > 1 ? argv[1] : "history";
    Args a;
    for (int i = 2; i + 1 < argc; i += 2)
    {
        if (!std::strcmp(argv[i], "--seed"))
            a.seed = uint32_t(std::stoul(argv[i + 1]));
        else if (!std::strcmp(argv[i], "--step"))
            a.step = std::stoi(argv[i + 1]);
        else if (!std::strcmp(argv[i], "--rock"))
            a.rock = argv[i + 1];
    }
    const Setup s = setup(a);
    const strata::History& h = s.history;
    const strata::Design& d = s.design;
    if (cmd == "history")
    {
        std::printf("seed %u step %d face %d u %.4f v %.4f\n", a.seed, a.step, s.anchor.face, s.anchor.u, s.anchor.v);
        std::printf("history: %s rock, %s boundary %.0f km away, convergence %.2f, uplift %.2f, erosion %.2f, sediment %.0f m, elevation %.0f m, "
                    "rain %.3f, %.1f C, magma %.2f, karst %s, strike %.1f, dip %.1f\n",
                    strata::rockName(h.rock), strata::boundaryName(h.boundary), h.boundaryKm, h.convergence, h.uplift, h.erosion, h.sediment,
                    h.elevation, h.rain, h.temperature, h.magma, h.karst ? "yes" : "no", h.strike, h.dip);
        std::printf("design: ridges %.0f cm every %.0f cm, saddles %.0f%% every %.0f cm, cap %.0f, beds %.0f cm (benches %.2f, riser %.2f), "
                    "ravines %.0f cm deep %.0f cm wide every %.0f cm (%.0f%%), faults %.0f%% every %.0f cm throw %.0f cm over %.0f cm, shift %.0f\n",
                    d.ridgeHeight, d.ridgeSpacing, d.saddleDepth * 100, d.saddleSpacing, d.capHeight, d.bedThickness, d.benchiness, d.riser, d.ravineDepth,
                    d.ravineWidth, d.ravineSpacing, d.ravineChance * 100, d.faultChance * 100, d.faultSpacing, d.faultThrow, d.faultWidth, d.faultShift);
        return 0;
    }
    if (cmd == "digest")
    {
        const genfield::Surface surface = genfield::build(s.strataArena, genfield::fixtureRegion(s.strataArena));
        std::printf("seed %u %s digest %016llx\n", a.seed, strata::rockName(h.rock), static_cast<unsigned long long>(strata::digest(h, d, surface)));
        return 0;
    }
    if (cmd == "census")
    {
        const auto& g = static_cast<const strata::Ground&>(*s.strataPlanet.ground);
        std::map<std::string, int> landforms, substrates, finishes;
        const genfield::Layout& l = s.strataPlanet.layout;
        for (double y = 0; y < 30000; y += 200)
            for (double x = 0; x < 30000; x += 200)
            {
                const strata::Point p = g.at(l.originX + x, l.originY + y);
                ++landforms[strata::landformName(p.landform)], ++substrates[strata::substrateName(p.substrate)], ++finishes[strata::finishName(p.finish)];
            }
        for (const auto* m : {&landforms, &substrates, &finishes})
        {
            for (const auto& [k, v] : *m)
                std::printf("%s %.1f%%  ", k.c_str(), v / 225.0);
            std::printf("\n");
        }
        return 0;
    }
    if (cmd == "cover")
    {
        const auto& g = static_cast<const strata::Ground&>(*s.strataArena.ground);
        const strata::StonePreset p = strata::stonePreset(h.rock, d);
        std::vector<strata::PatchCover> covers;
        size_t outcrops = 0, solids = 0, loose = 0;
        std::map<std::string, int> sections;
        for (int64_t j = 0; j < s.strataArena.layout.patchesY; ++j)
            for (int64_t i = 0; i < s.strataArena.layout.patchesX; ++i)
            {
                covers.push_back(strata::cover(s.strataArena, g, p, {i, j}));
                const strata::PatchCover& c = covers.back();
                if (!c.ok())
                    return std::fprintf(stderr, "%s\n", c.error.c_str()), 1;
                outcrops += c.outcrops.size();
                for (const strata::Piece& piece : c.pieces)
                    (piece.solid ? solids : loose) += 1, ++sections[strata::sectionName(piece.look.section)];
            }
        std::printf("%s on the arena fixture: %zu outcrops, %zu solid stones, %zu loose stones; sections:", strata::rockName(h.rock), outcrops, solids, loose);
        for (const auto& [k, v] : sections)
            std::printf(" %s %d", k.c_str(), v);
        std::printf("\nsolid digest %016llx\n", static_cast<unsigned long long>(strata::solidDigest(covers)));
        return 0;
    }
    std::fprintf(stderr, "unknown command %s\n", cmd.c_str());
    return 1;
}
