// The local sky readout: what the planet's sky and weather look like over one place.
//   build/local-sky sample  [--seed 73] [--depth 4] [--step 240] [--at FACE U V] [--to STEP] [--fraction F]
//   build/local-sky history [--seed 73] [--depth 4] [--step 240] [--at FACE U V] --to STEP
//   build/local-sky find rain|storm|snow|thaw|eclipse [--seed 73] [--depth 4] [--step 240] [--at FACE U V] [--span 200]
#include "Features/LocalSky/LocalSky.h"
#include <cstdio>
#include <cstdlib>
#include <string>

namespace
{
struct Args
{
    std::string command = "sample", what;
    uint32_t seed = 73;
    int depth = 4, step = 240, to = -1, span = 200;
    double fraction = 0;
    bool hasAt = false;
    localsky::Anchor at;
};

Args parse(int argc, char** argv)
{
    Args a;
    int i = 1;
    if (i < argc && argv[i][0] != '-')
        a.command = argv[i++];
    if (a.command == "find" && i < argc && argv[i][0] != '-')
        a.what = argv[i++];
    for (; i < argc; ++i)
    {
        const std::string k = argv[i];
        auto next = [&] { return i + 1 < argc ? argv[++i] : (std::fprintf(stderr, "%s needs a value\n", k.c_str()), std::exit(2), argv[0]); };
        if (k == "--seed") a.seed = uint32_t(std::atoi(next()));
        else if (k == "--depth") a.depth = std::atoi(next());
        else if (k == "--step") a.step = std::atoi(next());
        else if (k == "--to") a.to = std::atoi(next());
        else if (k == "--span") a.span = std::atoi(next());
        else if (k == "--fraction") a.fraction = std::atof(next());
        else if (k == "--at")
        {
            a.hasAt = true;
            a.at.face = std::atoi(next());
            a.at.u = std::atof(next());
            a.at.v = std::atof(next());
        }
        else
        {
            std::fprintf(stderr, "unknown option %s\n", k.c_str());
            std::exit(2);
        }
    }
    return a;
}

void print(const localsky::State& s)
{
    using namespace localsky;
    const Sky& k = s.sky;
    std::printf("step %d + %.3f  latitude %.1f  declination %.1f  solar hour %.2f  day %.1f h  %s\n", s.step, s.fraction, k.latitude, k.declination,
                k.solarHour, k.dayHours, name(k.phase));
    std::printf("  sun  elevation %.2f azimuth %.1f yaw %.1f  direct %.2f ambient %.2f  %.0f K\n", k.sun.elevation, k.sun.azimuth, k.sun.yaw, k.direct,
                k.ambient, k.kelvin);
    std::printf("  moon elevation %.2f azimuth %.1f  lit %.2f %s  eclipse %.3f%s  stars %.2f\n", k.moon.elevation, k.moon.azimuth, k.moonIllumination,
                k.waxing ? "waxing" : "waning", k.eclipse, k.corona ? " corona" : "", k.stars);
    for (const Nearby& n : k.nearby)
        std::printf("  %-7s elevation %6.1f  radius %.5f deg  brightness %.2f\n", n.name, n.disc.elevation, n.disc.radius, n.brightness);
    const Air& a = s.air;
    std::printf("  air  %.1f C  rain %.4f (mean %.4f)  humidity %.2f  cloud %.2f  wind %.2f toward yaw %.0f  snow %.2f  sea %.2f\n", a.temperature, a.rain,
                a.meanRain, a.humidity, a.cloud, a.windSpeed, a.windHeading, a.snowCover, a.sea);
    const Conditions& c = s.conditions;
    std::printf("  %s cloud, %s, %s%s%s%s -> preset %s\n", name(c.cloud), name(c.haze), name(c.fall), c.thunder ? ", thunder" : "", c.gust ? ", gusts" : "",
                c.whiteout ? ", whiteout" : "", name(c.preset));
    const Surface& g = s.surface;
    std::printf("  ground wet %.2f puddle %.2f mud %.2f stain %.2f bark %.2f snow %.2f grass dry %.2f tracks epoch %u%s\n", g.wet, g.puddle, g.mud, g.stain,
                g.bark, g.snow, g.grassDry, g.trackEpoch, g.tracksHold ? " (holding prints)" : "");
    std::printf("  digest %016llx\n", static_cast<unsigned long long>(digest(s)));
}
} // namespace

int main(int argc, char** argv)
{
    using namespace localsky;
    const Args a = parse(argc, argv);
    const planetground::Snapshot snap = planetground::simulate(a.seed, a.depth, a.step);
    const Anchor at = a.hasAt ? a.at : planetground::temperate(snap);
    std::printf("seed %u depth %d snapshot step %d at face %d u %.6f v %.6f\n", a.seed, a.depth, a.step, at.face, at.u, at.v);
    Tracker t(*snap.world, at);
    if (a.command == "sample")
    {
        const int step = a.to >= 0 ? a.to : a.step;
        t.advanceTo(step + 1);
        State s;
        t.stateAt(step, a.fraction, s);
        print(s);
        return 0;
    }
    if (a.command == "history")
    {
        t.advanceTo(a.to >= 0 ? a.to : a.step + 40);
        for (const Record& r : t.history().records)
            std::printf("%5d %6.1f C rain %.4f cloud %.2f wind %.2f@%3.0f snow %.2f  %-11s %-10s %-10s %-8s wet %.2f grass %.2f epoch %u\n", r.step,
                        r.air.temperature, r.air.rain, r.air.cloud, r.air.windSpeed, r.air.windHeading, r.air.snowCover, name(r.conditions.cloud),
                        name(r.conditions.haze), name(r.conditions.fall), name(r.conditions.preset), r.surface.wet, r.surface.grassDry, r.surface.trackEpoch);
        std::printf("history digest %016llx\n", static_cast<unsigned long long>(t.history().digest()));
        return 0;
    }
    if (a.command == "find")
    {
        int step = -1;
        if (a.what == "rain")
            step = findStep(t, a.step, a.span, [](const Record& r) { return showers(r.conditions.fall); });
        else if (a.what == "storm")
            step = findStep(t, a.step, a.span, [](const Record& r) { return r.conditions.preset == Preset::Storm; });
        else if (a.what == "snow")
            step = findStep(t, a.step, a.span, [](const Record& r) { return snowing(r.conditions.fall); });
        else if (a.what == "thaw")
            step = findStep(t, a.step + 1, a.span, [](const Record& r) { return r.surface.thaws > 0; });
        else if (a.what == "eclipse")
        {
            const Eclipse e = findEclipse(*snap.world, a.span);
            std::printf("eclipse step %d fraction %.5f centre separation %.4f deg under face %d u %.6f v %.6f\n", e.step, e.fraction, e.centreSeparation,
                        e.under.face, e.under.u, e.under.v);
            return e.step < 0;
        }
        else
        {
            std::fprintf(stderr, "find rain|storm|snow|thaw|eclipse\n");
            return 2;
        }
        std::printf("%s step %d\n", a.what.c_str(), step);
        if (step >= 0)
        {
            t.advanceTo(step + 1);
            State s;
            t.stateAt(step, 0, s);
            print(s);
        }
        return step < 0;
    }
    std::fprintf(stderr, "commands: sample, history, find\n");
    return 2;
}
