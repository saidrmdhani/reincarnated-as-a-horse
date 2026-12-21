// The alpine pass readout. Built by Tools/AlpinePass/build.sh.
//   build/alpine-pass sample [seed] [step]       the site, ice bands, water balance and surfaces
//   build/alpine-pass spells thaw 40 6 ...       the same after spells (thaw|advance STEPS DELTA)
//   build/alpine-pass route                      the track: waypoints, heights and grades
#include "Features/AlpinePass/AlpineCover.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

namespace
{
void Report(const alpine::Pass& p)
{
    const alpine::Ice& i = p.ice();
    std::printf("long reach %.3f, terminus %.3f, snowline %.3f (s: moraine %.3f, lake %.3f, terminus %.3f, snowline %.3f)\n", i.longReach, i.terminus,
                i.snowline, p.moraineS(), p.lakeS(), p.terminusS(), p.snowlineS());
    std::printf("water: initial %.1f + fallen %.1f = stores %.1f + lake %.1f + lake ice %.1f + outflow %.1f; residual %.3g\n", i.water.initial,
                i.water.input, i.water.stores, i.water.lake, i.water.lakeIce, i.water.outflow, i.water.residual());
    for (size_t b = 0; b < i.bands.size(); b += 5)
        std::printf("  band %2zu  now %6.1f °C  summer %5.1f  snow %6.1f  ice %6.1f  water %5.2f  freeze-thaw %d\n", b, i.bands[b].temperature, i.bands[b].summer,
                    i.bands[b].snow, i.bands[b].ice, i.bands[b].water, i.bands[b].summary.freezeThaw);
    std::map<int, int> kinds;
    const alpine::Layout& l = p.layout();
    for (double y = l.originY + 50; y < l.originY + l.width; y += 100)
        for (double x = l.originX + 50; x < l.originX + l.length; x += 100)
            ++kinds[int(p.at(x, y).kind)];
    std::printf("surfaces (1 m cells):");
    for (const auto& [k, n] : kinds)
        std::printf(" %s %d", alpine::kindName(alpine::Kind(k)), n);
    int exposed = 0, bridged = 0;
    for (const alpine::Crevasse& c : p.crevasses())
        exposed += c.exposed, bridged += c.present && !c.exposed;
    std::printf("\ncrevasses: %d exposed, %d under snow bridges; %zu ice solids; digest %016llx\n", exposed, bridged, p.solids().size(),
                (unsigned long long)p.digest());
}
} // namespace

int main(int argc, char** argv)
{
    const char* mode = argc > 1 ? argv[1] : "sample";
    const uint32_t seed = argc > 2 && std::strcmp(mode, "sample") == 0 ? uint32_t(std::atoi(argv[2])) : 73;
    const int step = argc > 3 && std::strcmp(mode, "sample") == 0 ? std::atoi(argv[3]) : 240;
    const planetground::Snapshot snap = planetground::simulate(seed, 4, step);
    const alpine::Site site = alpine::passSite(*snap.world);
    if (!site.ok())
        return std::printf("%s\n", site.error.c_str()), 1;
    const alpine::Transect t = alpine::planetTransect(*snap.world, site.low, site.high, 320);
    const alpine::Summary lo = alpine::summarize(t.low, 0, 1 << 30), hi = alpine::summarize(t.high, 0, 1 << 30);
    std::printf("seed %u step %d: forest cell %d (%.0f m, %.1f..%.1f °C) to iced cell %d (%.0f m, %.1f..%.1f °C, ice cover up to %.2f)\n", seed, step, site.low,
                t.low.elevation, lo.minTemperature, lo.maxTemperature, site.high, t.high.elevation, hi.minTemperature, hi.maxTemperature, hi.maxSnowCover);
    alpine::Ledger ledger;
    if (std::strcmp(mode, "spells") == 0)
        for (int a = 2; a + 2 < argc; a += 3)
        {
            const alpine::Event e{std::strcmp(argv[a], "advance") == 0 ? alpine::Spell::Advance : alpine::Spell::Thaw, std::atoi(argv[a + 1]), std::atof(argv[a + 2])};
            if (std::string why = alpine::refuse(ledger, e); !why.empty())
                return std::printf("refused: %s\n", why.c_str()), 1;
            ledger.events.push_back(e);
        }
    const alpine::Pass p(t, ledger);
    if (!p.ok())
        return std::printf("%s\n", p.error().c_str()), 1;
    if (std::strcmp(mode, "route") == 0)
    {
        const auto& r = p.route();
        for (size_t i = 0; i < r.size(); ++i)
        {
            const double len = i + 1 < r.size() ? std::hypot(r[i + 1].x - r[i].x, r[i + 1].y - r[i].y) : 0;
            const alpine::Spot o = p.at(r[i].x, r[i].y);
            std::printf("  %2zu  x %7.0f  y %7.0f  z %6.0f  %-10s leg %5.0f cm  rise %5.0f\n", i, r[i].x, r[i].y, r[i].z, alpine::kindName(o.kind), len,
                        i + 1 < r.size() ? r[i + 1].z - r[i].z : 0);
        }
        return 0;
    }
    Report(p);
    return 0;
}
