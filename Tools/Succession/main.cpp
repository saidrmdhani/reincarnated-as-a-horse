// Prints a succession run: the ride's biomes, then one meadow through grazing, a dry spell, decay
// and recovery. Build with Tools/Succession/build.sh.
//   build/succession                  # the route on a 6 x 1 field, season 8
//   build/succession history          # drought and recovery, season by season
//   build/succession route 6x1 40     # patches and season
#include "Features/Succession/Succession.h"
#include <cstdio>
#include <cstring>
#include <string>

namespace
{
genfield::Field fieldOf(int px, int py)
{
    genfield::Field f;
    f.layout.patchesX = px, f.layout.patchesY = py;
    return f;
}

void summary(succession::Grower& g, const char* label)
{
    const genfield::Layout& l = g.field().layout;
    std::printf("%s (season %u, long-term moisture anomaly %+.3f)\n", label, g.ledger().season, g.longTerm(g.ledger().season));
    std::printf("  patch  founding       now            trees  young  adult  old  snag  log  stump  gone  cover  lost  shelter  solids  digest\n");
    for (int64_t y = 0; y < l.patchesY; ++y)
        for (int64_t x = 0; x < l.patchesX; ++x)
        {
            const succession::PatchLife life = g.grow({x, y});
            if (!life.ok())
            {
                std::printf("  %lld,%lld error: %s\n", (long long)x, (long long)y, life.error.c_str());
                continue;
            }
            const auto& b = g.registry().biomes;
            const size_t snags = life.count(succession::Stage::DeadCrown) + life.count(succession::Stage::CharredSnag) + life.count(succession::Stage::HollowSnag);
            const size_t young = life.count(succession::Stage::Seedling) + life.count(succession::Stage::Sapling) + life.count(succession::Stage::Resprout);
            std::printf("  %lld,%lld    %-14s %-14s %5zu  %5zu  %5zu  %3zu  %4zu  %3zu  %5zu  %4zu  %5zu  %4zu  %6.0f%%  %6zu  %016llx\n", (long long)x, (long long)y,
                        b[size_t(life.founding)].name.c_str(), b[size_t(life.biome)].name.c_str(), life.trees.size(), young, life.count(succession::Stage::Adult),
                        life.count(succession::Stage::OldCrown), snags, life.logs, life.count(succession::Stage::NurseStump) + life.stumpsForLogs, life.gone,
                        life.cover.size(), life.lost, 100 * life.shelter, life.solids.size(), (unsigned long long)life.digest());
        }
}
} // namespace

int main(int argc, char** argv)
{
    const std::string mode = argc > 1 ? argv[1] : "route";
    int px = 6, py = 1;
    if (argc > 2)
        std::sscanf(argv[2], "%dx%d", &px, &py);
    const uint32_t season = argc > 3 ? uint32_t(std::atoi(argv[3])) : 8;
    const genfield::Field field = fieldOf(px, py);
    succession::Ledger ledger;
    ledger.seed = field.seed;
    if (mode == "route")
    {
        ledger.advance(season);
        succession::Grower g(field, succession::stock(), succession::route(), ledger);
        summary(g, "Route");
        return g.error().empty() ? 0 : 1;
    }
    if (mode == "history")
    {
        // One meadow through grazing, a two-year drought, decay and recovery.
        const succession::Settings settings = succession::route();
        ledger.addSpell({12, 20, -0.35, 0.05});
        for (uint32_t s : {0u, 8u, 12u, 16u, 20u, 24u, 28u, 32u, 48u, 72u, 100u})
        {
            succession::Ledger l = ledger;
            l.season = s;
            auto at = [&](uint32_t when, succession::Disturb kind, double x, double y, double radius, double intensity, double heading = 0) {
                if (s < when)
                    return;
                l.season = when;
                succession::Disturbance d;
                d.kind = kind, d.x = x, d.y = y, d.radius = radius, d.intensity = intensity, d.heading = heading;
                l.disturb(d);
                l.season = s;
            };
            at(8, succession::Disturb::Graze, 1500, 300, 300, 0.7);          // A horse grazes the meadow.
            at(22, succession::Disturb::Windthrow, 2500, 600, 700, 1, 100);   // A gale fells part of the wood.
            at(30, succession::Disturb::Burn, 4500, 600, 600, 0.8);           // Fire in the scrub.
            l.season = s;
            succession::Grower g(field, succession::stock(), settings, l);
            char label[64];
            std::snprintf(label, sizeof label, "Season %u (%s)", s, s < 12 ? "before" : s < 20 ? "drought" : s < 24 ? "recovery" : "gale, fire and decay");
            summary(g, label);
        }
        return 0;
    }
    std::fprintf(stderr, "usage: succession [route|history] [PxQ] [season]\n");
    return 2;
}
