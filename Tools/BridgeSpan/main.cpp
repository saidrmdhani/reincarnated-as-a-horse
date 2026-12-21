// Summary for BridgeSpan.h. No engine needed.
//   build/bridge-span [SEED] [DOWNSTREAM]   prints the site, the parts of each state, the clearances and a saved file
// The field is the 3 x 2 Hill test field with the authored stream, as in the game.
// The planet simulation (Features/Planet, not this slice) trips -Wconversion; quiet it here only.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#include "Features/PlanetGround/PlanetGround.h"
#pragma GCC diagnostic pop
#include "Features/BridgeSpan/BridgeSpan.h"
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv)
{
    genfield::Field f;
    f.seed = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 73;
    f.layout.patchesX = 3, f.layout.patchesY = 2;
    bridgespan::Design d;
    if (argc > 2)
        d.downstream = std::strtod(argv[2], nullptr);
    const stream::Built built = stream::build(f, stream::authored(f));
    if (!built.ok())
        return std::printf("stream refused: %s\n", built.error.c_str()), 1;
    const bridgespan::Located found = bridgespan::locate(built.field, *built.ground, d);
    if (!found.ok())
        return std::printf("site refused: %s\n", found.error.c_str()), 1;
    const bridgespan::Site& s = found.site;
    using bridgespan::detail::cm;
    const auto fr = bridgespan::detail::frame(s);
    std::printf("site %016llx: centre (%.1f, %.1f), axis (%.4f, %.4f)\n", (unsigned long long)s.id, fr.cx, fr.cy, fr.ax, fr.ay);
    std::printf("  span %.1f cm in %lld bays of %.1f cm, deck %.1f wide, top %.1f, underside %.1f, highest flood %.1f\n", 2 * cm(s.halfSpan),
                (long long)s.bays, 2 * cm(s.halfSpan) / double(s.bays), 2 * cm(s.halfWidth), cm(s.deckTop), cm(s.deckTop - s.deckThickness),
                cm(s.floodTop));
    std::printf("  abutment A %.1f cm to a foot at %.1f (slope %.3f), B %.1f cm to %.1f (slope %.3f)\n", cm(s.runA), cm(s.footA),
                (cm(s.deckTop) - cm(s.footA)) / cm(s.runA), cm(s.runB), cm(s.footB), (cm(s.deckTop) - cm(s.footB)) / cm(s.runB));
    std::printf("  return path: %s\n", bridgespan::returnPath(*built.ground) == bridgespan::Return::Ford ? "the ford" : "the raised route");

    bridgespan::Ledger l(s);
    auto show = [&](const char* label) {
        const auto parts = bridgespan::parts(built.field, s, l.state(), 0);
        size_t counts[size_t(bridgespan::Kind::Count)] = {};
        std::set<streaming::TileKey> tiles;
        for (const auto& p : parts)
            ++counts[size_t(p.kind)], tiles.insert(p.tile);
        std::printf("%-8s phase %-8s gen %u:", label, bridgespan::phaseName(l.state().phase), l.state().generation);
        for (size_t k = 0; k < size_t(bridgespan::Kind::Count); ++k)
            if (counts[k])
                std::printf(" %s %zu", bridgespan::kindName(bridgespan::Kind(k)), counts[k]);
        std::printf(" | %zu tiles, physical %016llx\n", tiles.size(),
                    (unsigned long long)bridgespan::digest(bridgespan::physical(built.field, s, l.state())));
    };
    show("unbuilt");
    l.build(12, 1);
    show("built");
    l.build(13, 2);
    l.damage(40, bridgespan::Cause::Flood);
    show("flood");
    l.build(55, 2);
    show("repaired");
    std::printf("clearances:\n");
    for (const auto& o : bridgespan::overrides(built.field, s, d))
        std::printf("  %-16s (%.0f, %.0f) to (%.0f, %.0f), half width %.0f%s\n", o.name.c_str(), o.u0, o.v0, o.u1, o.v1, o.halfWidth,
                    o.groundCover ? ", ground cover too" : "");
    std::printf("saved file:\n%s", bridgespan::save(l, f.seed).c_str());
    return 0;
}
