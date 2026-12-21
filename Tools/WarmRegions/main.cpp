// Prints the warm ride: the planet's rain shadow, each patch's region, its landforms, Succession's
// trees and this slice's forms. Build with Tools/WarmRegions/build.sh.
//   build/warm-regions                       # seed 73, step 240, a 6 x 1 field at season 8
//   build/warm-regions ride 75 240 6x1 8     # seed, step, patches, season
#include "Features/WarmRegions/WarmRegions.h"
#include <cstdio>
#include <cstdlib>
#include <string>

int main(int argc, char** argv)
{
    const std::string mode = argc > 1 ? argv[1] : "ride";
    const uint32_t seed = argc > 2 ? uint32_t(std::atoi(argv[2])) : 73;
    const int step = argc > 3 ? std::atoi(argv[3]) : 240;
    int px = 6, py = 1;
    if (argc > 4)
        std::sscanf(argv[4], "%dx%d", &px, &py);
    const uint32_t season = argc > 5 ? uint32_t(std::atoi(argv[5])) : 8;
    if (mode != "ride")
    {
        std::printf("usage: warm-regions ride [seed] [step] [PXxPY] [season]\n");
        return 2;
    }
    const planetground::Snapshot snap = planetground::simulate(seed, 4, step);
    genfield::Field base;
    base.layout.patchesX = px, base.layout.patchesY = py;
    const warm::PlanetRide pr = warm::ridePlanet(*snap.world, base);
    if (!pr.ok())
    {
        std::printf("no ride: %s\n", pr.error.c_str());
        return 1;
    }
    const warm::Ride& ride = *pr.ride;
    std::printf("Planet seed %u step %d: rain shadow over %zu cells, crest at station %d (score %.2f)\n", seed, step, pr.shadow.cells.size(), pr.shadow.crest, pr.shadow.score);
    std::printf("  station cell  elev m  temp C  rain    ground  sediment  -> rain  sat   warm  sand  pop   basin spring karst\n");
    for (size_t k = 0; k < ride.stations().size(); ++k)
    {
        const warm::StationInfo& s = ride.stations()[k];
        const warm::Climate& c = s.reading.climate;
        std::printf("  %zu  %6d  %6.0f  %6.1f  %.4f  %.3f  %8.0f     %.2f  %.2f  %.2f  %.2f  %.2f  %.0f     %.2f   %.0f   %s%s\n", k, s.cell, s.reading.elevation,
                    s.reading.temperature, s.reading.meanRain, s.reading.groundwater, s.reading.sediment, c.rain, c.saturation, c.warmth, c.sand, c.population,
                    c.basin, c.spring, c.karst, warm::regionName(warm::classify(c)), int(k) == pr.shadow.crest ? " (crest)" : "");
    }
    std::printf("Features: %zu springs, %zu split rocks, %zu pans, %zu sinkholes, %zu dunes; ride %016llx\n", ride.springs().size(), ride.splitRocks().size(),
                ride.pans().size(), ride.sinkholes().size(), ride.dunes().size(), (unsigned long long)ride.digest());

    succession::Registry reg = succession::stock();
    warm::registerWith(reg);
    succession::Settings set = succession::route();
    warm::applyTo(set, pr.ride);
    const genfield::Field field = warm::warmField(pr.ride);
    succession::Ledger ledger;
    ledger.seed = field.seed;
    ledger.advance(season);
    succession::Grower grower(field, reg, set, ledger);
    std::vector<succession::PatchLife> lives;
    for (int64_t y = 0; y < py; ++y)
        for (int64_t x = 0; x < px; ++x)
            lives.push_back(grower.grow({x, y}));
    std::printf("  patch  region            biome             trees  warm-trees  cover  forms  sand  dunes  springs pans  solids  digest\n");
    for (const succession::PatchLife& life : lives)
    {
        if (!life.ok())
        {
            std::printf("  %lld,%lld error: %s\n", (long long)life.patch.x, (long long)life.patch.y, life.error.c_str());
            continue;
        }
        const warm::PatchWarm w = warm::plan(field, ride, life.patch, lives, season);
        size_t warmTrees = 0;
        std::string names;
        for (const succession::Tree& t : life.trees)
            if (succession::living(t.stage) && warm::warmFamily(reg.families[t.family].name))
                ++warmTrees, names += " " + reg.families[t.family].name;
        std::string forms;
        for (int f = 0; f < int(warm::Form::Count); ++f)
            if (size_t n = w.count(warm::Form(f)))
                forms += " " + std::to_string(n) + " " + warm::formName(warm::Form(f)) + ",";
        std::printf("  %lld,%lld    %-17s %-17s %5zu  %10zu  %5zu  %5zu  %3.0f%%  %5zu  %7zu %4zu  %6zu  %016llx\n", (long long)life.patch.x, (long long)life.patch.y,
                    warm::regionName(w.region), reg.biomes[size_t(life.biome)].name.c_str(), life.trees.size(), warmTrees, life.cover.size(), w.forms.size(),
                    100 * w.sand, w.dunes.size(), w.springs.size(), w.pans.size(), life.solids.size() + w.solids.size(), (unsigned long long)w.digest());
        std::printf("         forms:%s\n         trees:%s\n", forms.c_str(), names.c_str());
    }
    return 0;
}
