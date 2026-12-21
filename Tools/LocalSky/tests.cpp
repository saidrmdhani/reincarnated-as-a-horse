// Offline checks for LocalSky. Each test names the bug it catches.
#include "Features/LocalSky/LocalSky.h"
#include "Features/MeadowReview/MeadowReview.h"
#include <cstdio>
#include <functional>
#include <set>
#include <string>

namespace
{
int Failures = 0;
void expect(bool ok, const std::string& what)
{
    if (!ok)
    {
        ++Failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}
std::string fmt(const char* f, double a = 0, double b = 0, double c = 0)
{
    char buf[256];
    std::snprintf(buf, sizeof buf, f, a, b, c);
    return buf;
}

const planetground::Snapshot& base()
{
    static const planetground::Snapshot s = planetground::simulate(73, 4, 240);
    return s;
}

// A land place whose snow comes and goes within `span` steps, found by search.
bool findThawSite(localsky::Anchor& out, int span)
{
    const planet::World& w = *base().world;
    for (int i = 0; i < w.size(); ++i)
    {
        const planet::Cell& c = w.cells[size_t(i)];
        if (c.h <= 0 || c.temp < -8 || c.temp > 3)
            continue;
        const localsky::Anchor a = planetground::surfaceOf(w.grid.points[size_t(i)]);
        const localsky::History h = localsky::history(w, a, w.step + span);
        bool snowed = false;
        for (const auto& r : h.records)
            snowed |= r.surface.snow > 0.15;
        if (snowed && h.records.back().surface.thaws > 0)
            return out = a, true;
    }
    return false;
}
} // namespace

int main()
{
    using namespace localsky;
    const planetground::Snapshot& snap = base();
    const planet::World& w = *snap.world;
    const Anchor home = planetground::temperate(snap);

    // Orbit extraction: the body-frame sun and moon must equal the simulation's own at fraction 0.
    // Catches a wrong axial tilt, a sign error in the spin or a stale phase.
    {
        const Orbit o = orbit(w);
        const V sun = toBody(o.bodies[0].p - o.bodies[1].p, o.phase).unit();
        const V moon = toBody(o.bodies[2].p - o.bodies[1].p, o.phase).unit();
        expect((sun - w.sky.sun).length() < 1e-9, fmt("sun direction off the simulation's by %g", (sun - w.sky.sun).length()));
        expect((moon - w.sky.moon).length() < 1e-9, fmt("moon direction off the simulation's by %g", (moon - w.sky.moon).length()));
    }

    // A day at the temperate place: the sun rises in the east, peaks near solar noon and sets in the
    // west, solar time advances 6 h per step, and every ordinary day phase appears in order.
    // Catches a planet spinning backwards, a frozen clock and a phase table that skips twilight.
    {
        const Orbit o = orbit(w);
        std::vector<DayPhase> seen;
        double highest = -90, noonHour = 0, lastHour = sky(o, home, 0).solarHour;
        double riseAzimuth = -1, setAzimuth = -1, prevElevation = sky(o, home, 0).sun.elevation;
        bool clockOk = true;
        for (int k = 1; k <= 4 * 96; ++k)
        {
            const double f = k / 96.0;
            const Sky s = sky(o, home, f);
            if (seen.empty() || seen.back() != s.phase)
                seen.push_back(s.phase);
            if (s.sun.elevation > highest)
                highest = s.sun.elevation, noonHour = s.solarHour;
            const double step = std::fmod(s.solarHour - lastHour + 24, 24);
            clockOk &= std::abs(step - 6.0 / 96) < 0.02;
            lastHour = s.solarHour;
            if (prevElevation < 0 && s.sun.elevation >= 0)
                riseAzimuth = s.sun.azimuth;
            if (prevElevation >= 0 && s.sun.elevation < 0)
                setAzimuth = s.sun.azimuth;
            prevElevation = s.sun.elevation;
        }
        expect(clockOk, "solar time must advance six hours per step");
        expect(std::abs(noonHour - 12) < 0.2, fmt("the sun peaks at solar hour %.2f, not noon", noonHour));
        expect(riseAzimuth > 0 && riseAzimuth < 180, fmt("the sun rises at azimuth %.0f, not in the east", riseAzimuth));
        expect(setAzimuth > 180 && setAzimuth < 360, fmt("the sun sets at azimuth %.0f, not in the west", setAzimuth));
        std::set<DayPhase> kinds(seen.begin(), seen.end());
        for (DayPhase p : {DayPhase::Night, DayPhase::Dawn, DayPhase::Sunrise, DayPhase::Morning, DayPhase::Noon, DayPhase::Afternoon, DayPhase::Sunset,
                           DayPhase::Dusk})
            expect(kinds.count(p) == 1, std::string("a temperate day never shows ") + name(p));
        std::printf("day at latitude %.1f: noon elevation %.1f, %.1f h of sun, %zu phase changes\n", sky(o, home, 0).latitude, highest,
                    sky(o, home, 0).dayHours, seen.size());
    }

    // Two places at the same step: seasonal light differs between hemispheres and polar light
    // appears at the poles. Catches a sun that ignores latitude or declination.
    {
        const Orbit o = orbit(w);
        const Frame f = frame(home);
        const Anchor mirror = planetground::surfaceOf(V{f.up.x, f.up.y, -f.up.z});
        const Sky north = sky(o, home, 0), south = sky(o, mirror, 0);
        expect(north.declination > 5, fmt("step 240 should be northern summer, declination %.1f", north.declination));
        expect(north.dayHours > 12.5 && south.dayHours < 11.5, fmt("day length north %.1f h, south %.1f h", north.dayHours, south.dayHours));
        double northNoon = -90, southNoon = -90;
        for (int k = 0; k < 4 * 48; ++k)
        {
            northNoon = std::max(northNoon, sky(o, home, k / 48.0).sun.elevation);
            southNoon = std::max(southNoon, sky(o, mirror, k / 48.0).sun.elevation);
        }
        expect(northNoon - southNoon > 2 * north.declination - 3, fmt("noon sun north %.1f, south %.1f", northNoon, southNoon));
        const Sky pole = sky(o, {2, 0, 0}, 0), other = sky(o, {5, 0, 0}, 0);
        expect(pole.phase == DayPhase::PolarDay && pole.dayHours == 24, "the summer pole has midnight sun");
        expect(other.phase == DayPhase::PolarNight && other.dayHours == 0, "the winter pole has polar night");
        bool neverSets = true;
        for (int k = 0; k < 4 * 24; ++k)
            neverSets &= sky(o, {2, 0, 0}, k / 24.0).sun.elevation > 0;
        expect(neverSets, "the midnight sun dipped below the horizon");
        std::printf("same step: %.1f h of sun at %.1f N, %.1f h at %.1f S; noon %.1f vs %.1f\n", north.dayHours, north.latitude, south.dayHours,
                    -south.latitude, northNoon, southNoon);
    }

    // Eclipse: the moon's shadow is local. Under it the sun is nearly covered and the light drops;
    // far away the same moment has no eclipse. Catches an eclipse computed from the planet's centre
    // (everywhere at once) or one that does not dim the light.
    {
        const Eclipse e = findEclipse(w, 160);
        expect(e.step >= 0 && e.centreSeparation < 0.2, fmt("no central alignment in 160 steps (best %.3f deg)", e.centreSeparation));
        planet::World at = w;
        while (at.step < e.step)
            at.tick();
        const Orbit o = orbit(at);
        const Sky under = sky(o, e.under, e.fraction);
        const Frame fu = frame(e.under);
        // 40 degrees of latitude away: same moment, no shadow.
        const Anchor far = planetground::surfaceOf((fu.up * std::cos(0.7) + fu.north * std::sin(0.7)).unit());
        const Sky away = sky(o, far, e.fraction);
        expect(under.eclipse > 0.85, fmt("under the shadow only %.2f of the sun is covered", under.eclipse));
        expect(away.eclipse == 0 && away.sun.elevation > 0, fmt("40 degrees away the eclipse is %.2f (sun at %.1f)", away.eclipse, away.sun.elevation));
        expect(under.direct < 0.15 && away.direct > 0.3, fmt("direct light under %.2f, away %.2f", under.direct, away.direct));
        expect(under.ambient < away.ambient * 0.5, "the sky must dim during the eclipse");
        expect(under.moonIllumination < 0.01, "an eclipse happens at new moon");
        // Restored light: half a step (three hours) later the sun is clear again at the same place.
        const Sky later = sky(o, e.under, e.fraction + 0.5);
        expect(later.eclipse == 0 && later.direct > 0.3, fmt("light not restored after the eclipse: %.2f", later.eclipse));
        expect(coverage(0.27, 0.27, 0) == 1 && coverage(0.27, 0.27, 0.54) == 0 && coverage(0.27, 0.26, 0.1) < coverage(0.27, 0.26, 0.05),
               "disc coverage is not monotonic");
        expect(coverage(0.27, 0.28, 0.005) == 1 && coverage(0.27, 0.26, 0) < 1, "total needs a larger moon; annular leaves a ring");
        std::printf("eclipse at step %d + %.4f: %.3f covered under the shadow, %.3f 40 degrees away\n", e.step, e.fraction, under.eclipse, away.eclipse);
    }

    // Moon phases over a month: new to full and back, waxing before full. Catches an illumination
    // from the wrong angle or a waxing flag with the wrong sign.
    {
        planet::World m = w;
        double lo = 1, hi = 0;
        int waxingAtRise = 0, waningAtFall = 0, samples = 0;
        double prev = sky(orbit(m), home, 0).moonIllumination;
        for (int i = 0; i < 120; ++i)
        {
            m.tick();
            const Sky s = sky(orbit(m), home, 0);
            lo = std::min(lo, s.moonIllumination), hi = std::max(hi, s.moonIllumination);
            if (std::abs(s.moonIllumination - prev) > 0.01)
            {
                ++samples;
                waxingAtRise += s.moonIllumination > prev && s.waxing;
                waningAtFall += s.moonIllumination < prev && !s.waxing;
            }
            prev = s.moonIllumination;
        }
        expect(lo < 0.02 && hi > 0.98, fmt("a month's moon only spans %.2f..%.2f", lo, hi));
        expect(waxingAtRise + waningAtFall > samples * 0.95, fmt("waxing flag wrong in %d of %d steps", samples - waxingAtRise - waningAtFall, samples));
    }

    // Nearby bodies: silhouettes with sizes and brightness. Catches indexing the wrong bodies.
    {
        const Sky s = sky(orbit(w), home, 0);
        for (const Nearby& n : s.nearby)
            expect(n.disc.radius > 0 && n.disc.radius < 0.05 && n.brightness > 0, std::string("nearby body ") + n.name + " has no size or light");
        expect(std::string(s.nearby[2].name) == "Giant" && s.nearby[2].disc.radius > s.nearby[3].disc.radius * 2, "the giant must look larger than rock");
    }

    // History: determinism, rewinds and late joiners. A tracker advanced one step at a time, one
    // that jumps, and one rewound from further ahead must agree bit for bit. Catches state that
    // depends on tick budgeting, a rewind that keeps stale records, or a snapshot shared and
    // edited by a tracker.
    const int horizon = w.step + 100;
    {
        const uint64_t worldBefore = planetground::digest(snap);
        Tracker slow(w, home), fast(w, home), rewound(w, home);
        while (!slow.advanceTo(horizon, 1))
        {
        }
        fast.advanceTo(horizon);
        rewound.advanceTo(horizon + 30);
        rewound.advanceTo(horizon);
        expect(slow.history().digest() == fast.history().digest(), "stepwise and one-shot histories differ");
        expect(rewound.history().digest() == fast.history().digest(), "a rewound history differs");
        expect(planetground::digest(snap) == worldBefore, "a tracker changed the shared snapshot");
        State a, b, c;
        expect(slow.stateAt(horizon - 1, 0.37, a) && fast.stateAt(horizon - 1, 0.37, b), "no state one step behind the tracker");
        expect(digest(a) == digest(b), "the same step and fraction give different states");
        // A tracker that ran far ahead (a server that searched for rain) must still agree.
        Tracker ahead(w, home);
        ahead.advanceTo(horizon + 40);
        expect(ahead.stateAt(horizon - 1, 0.37, c) && digest(c) == digest(a), "a tracker further ahead gives a different sky");
        expect(!slow.stateAt(horizon, 0.1, c), "a state was given without the next step's record");
    }

    // Weather at the temperate place: rain falls, a storm passes and the sky clears again, and the
    // ground follows: wet during rain, drying after, puddles only on soaked ground, and grass
    // colour moving gradually. Catches weather that never changes, ground that never dries and
    // instant biome-colour flips.
    {
        const History h = history(w, home, horizon);
        std::set<Preset> presets;
        std::set<Fall> falls;
        std::set<Cloud> clouds;
        double wetInRain = 0, wetAfterDry = 1;
        int dryRun = 0;
        bool grassOk = true, puddleOk = true;
        for (size_t i = 1; i < h.records.size(); ++i)
        {
            const Record& r = h.records[i];
            presets.insert(r.conditions.preset), falls.insert(r.conditions.fall), clouds.insert(r.conditions.cloud);
            grassOk &= std::abs(r.surface.grassDry - h.records[i - 1].surface.grassDry) <= kGrassRate + 1e-12;
            puddleOk &= r.surface.puddle == 0 || r.surface.wet > 0.3;
            if (raining(r.conditions.fall))
                wetInRain = std::max(wetInRain, r.surface.wet), dryRun = 0;
            else if (++dryRun >= 6)
                wetAfterDry = std::min(wetAfterDry, r.surface.wet);
        }
        expect(presets.size() >= 4, fmt("only %.0f weather presets in 100 steps", double(presets.size())));
        expect(falls.count(Fall::Drizzle) && (falls.count(Fall::Downpour) || falls.count(Fall::Hail)), "no drizzle or no downpour at the wet site");
        expect(presets.count(Preset::Storm) == 1, "no storm passed in 100 steps");
        expect(wetInRain > 0.8 && wetAfterDry < wetInRain - 0.2, fmt("ground wet %.2f in rain, %.2f after six dry steps", wetInRain, wetAfterDry));
        expect(grassOk, "grass colour jumped by more than the seasonal rate in one step");
        expect(puddleOk, "puddles stood on dry ground");
        std::printf("100 steps at the temperate place: %zu presets, %zu falls, %zu cloud types; wet %.2f in rain, %.2f after drying\n", presets.size(),
                    falls.size(), clouds.size(), wetInRain, wetAfterDry);

        // Late join during rain: a peer that joins at a rain step rebuilds the same rain from the
        // replicated step alone. Catches rain held in transient per-peer state.
        Tracker server(w, home);
        const int rain = findStep(server, w.step, 100, [](const Record& r) { return showers(r.conditions.fall); });
        expect(rain >= 0, "no rain step to join");
        Tracker late(w, home);
        late.advanceTo(rain + 1);
        server.advanceTo(rain + 1);
        State s1, s2;
        server.stateAt(rain, 0.5, s1);
        late.stateAt(rain, 0.5, s2);
        expect(digest(s1) == digest(s2) && raining(s2.conditions.fall), "a late joiner does not see the same rain");
        expect(s2.conditions.preset == Preset::Rain || s2.conditions.preset == Preset::Storm,
               "rain must map to a rain preset");
    }

    // Mud prints: a print pressed into soft mud goes when the mud dries and never returns when the
    // ground softens again. Catches prints kept only by snow epochs.
    {
        const History h = history(w, home, w.step + 200);
        bool printed = false, dried = false, returned = false;
        uint32_t stamp = 0;
        for (const Record& r : h.records)
        {
            if (!printed && r.surface.tracksHold && r.surface.snow <= 0.15)
                printed = true, stamp = r.surface.trackEpoch;
            if (printed && !r.surface.tracksHold)
                dried = true;
            if (dried && showsPrint(r.surface, stamp))
                returned = true;
        }
        expect(printed && dried && !returned, "a mud print reappeared after the ground dried");
    }

    // Snow, thaw and tracks: prints made in snow vanish at the thaw and never come back when it
    // snows again. Catches old prints reappearing after a thaw.
    {
        Anchor cold;
        const bool found = findThawSite(cold, 200);
        expect(found, "no place with snow that thaws within 200 steps");
        if (found)
        {
            const History h = history(w, cold, w.step + 200);
            bool printed = false, returned = false, sawThaw = false;
            uint32_t stamp = 0;
            for (const Record& r : h.records)
            {
                if (!printed && r.surface.tracksHold && r.surface.snow > 0.15)
                    printed = true, stamp = r.surface.trackEpoch; // A hoof lands in this snow.
                if (printed && r.surface.trackEpoch != stamp)
                    sawThaw = true;
                if (sawThaw && showsPrint(r.surface, stamp))
                    returned = true;
                if (printed && !sawThaw && r.surface.snow >= 0.15)
                    expect(showsPrint(r.surface, stamp), "a print vanished while its snow still lay");
            }
            expect(printed && sawThaw && !returned, "an old print reappeared after the thaw");
            const Summary s = summarize(h, h.first(), h.last());
            expect(s.thaws >= 1 && s.maxSnowCover > 0.15 && s.minTemperature < 0, "the summary misses the snow and thaw");
            std::printf("cold place face %d (%.3f, %.3f): %d thaws, %d freeze-thaw crossings, snow up to %.2f, %.1f..%.1f C\n", cold.face, cold.u, cold.v,
                        s.thaws, s.freezeThaw, s.maxSnowCover, s.minTemperature, s.maxTemperature);
            std::set<Fall> falls;
            for (const Record& r : h.records)
                falls.insert(r.conditions.fall);
            expect(falls.count(Fall::Snowflakes) || falls.count(Fall::Flurry) || falls.count(Fall::Blizzard), "it never snows at the cold place");
        }
    }

    // Every cloud, haze and fall type is reachable from physical inputs (S04-S07). Catches a
    // classifier that can never produce a listed type.
    {
        Sky day;
        day.sun.elevation = 40;
        Sky dawn;
        dawn.sun.elevation = 4;
        std::set<Cloud> clouds;
        std::set<Haze> hazes;
        std::set<Fall> falls;
        auto add = [&](Air a, const Sky& s) {
            const Conditions c = classify(a, s, false);
            clouds.insert(c.cloud), hazes.insert(c.haze), falls.insert(c.fall);
            return c;
        };
        Air a;
        a.meanRain = 0.05;
        a.temperature = 12, a.humidity = 0.3, a.cloud = 0.05, a.windSpeed = 0.3; // Clear.
        add(a, day);
        a.cloud = 0.4; // Fair weather.
        add(a, day);
        a.cloud = 0.7, a.humidity = 0.75, a.windSpeed = 0.5; // Low stratus.
        add(a, day);
        a.rain = 0.045, a.cloud = 0.85; // Drizzle under a layered bank.
        add(a, day);
        a.rain = 0.06; // Rain shafts.
        add(a, day);
        a.rain = 0.4; // Downpour.
        add(a, day);
        a.storm = 0.99, a.rain = 0.5, a.humidity = 0.8; // Hail from a thunderhead.
        const Conditions hail = add(a, day);
        expect(hail.thunder && hail.fall == Fall::Hail && hail.cloud == Cloud::Thunderhead && hail.preset == Preset::Storm, "hail storm");
        a = Air{};
        a.meanRain = 0.05, a.temperature = -4, a.rain = 0.06, a.windSpeed = 0.3, a.cloud = 0.8; // Snowflakes.
        add(a, day);
        a.rain = 0.045, a.windSpeed = 0.5; // Flurry.
        add(a, day);
        a.rain = 0.2, a.windSpeed = 0.9; // Blizzard and whiteout.
        const Conditions bliz = add(a, day);
        expect(bliz.whiteout && bliz.preset == Preset::Blizzard, "blizzard whiteout");
        a = Air{};
        a.temperature = -6, a.snowCover = 0.6, a.windSpeed = 0.9; // Spindrift.
        add(a, day);
        a = Air{};
        a.temperature = 30, a.meanRain = 0.001, a.plants = 0.05, a.windSpeed = 0.7; // Blowing sand.
        add(a, day);
        a = Air{};
        a.temperature = 10, a.sea = 0.5, a.humidity = 0.85, a.windSpeed = 0.2; // Sea fog.
        add(a, day);
        a.sea = 0; // Valley mist at dawn.
        add(a, dawn);
        a = Air{};
        a.temperature = 25, a.humidity = 0.3, a.windSpeed = 0.2; // Summer haze.
        add(a, day);
        expect(clouds.size() == 5, fmt("%.0f of 5 cloud types reachable", double(clouds.size())));
        expect(hazes.size() == 6, fmt("%.0f of 6 haze types reachable", double(hazes.size())));
        expect(falls.size() == 8, fmt("%.0f of 8 fall types reachable", double(falls.size())));
    }

    // The view never feeds back: quality, reduced motion, muted sound and the review preset change
    // what is shown, never the state or the history. Catches settings that alter the sun, wind or
    // weather history, and a review preset that drifts from MeadowReview's.
    {
        Tracker t(w, home);
        const int storm = findStep(t, w.step, 100, [](const Record& r) { return r.conditions.thunder; });
        expect(storm >= 0, "no thunder within 100 steps");
        t.advanceTo(storm + 1);
        const uint64_t historyBefore = t.history().digest();
        State s;
        t.stateAt(storm, 0.25, s);
        const uint64_t stateBefore = digest(s);
        Access low, high, calm, quiet, reviewing;
        low.quality = 0, high.quality = 3, calm.reducedMotion = true, quiet.muted = true, reviewing.review = true;
        const View vLow = present(s, low), vHigh = present(s, high), vCalm = present(s, calm), vQuiet = present(s, quiet), vReview = present(s, reviewing);
        expect(vLow.stars < vHigh.stars && vLow.precipitation < vHigh.precipitation, "quality must change detail");
        expect(vLow.light.sunYaw == vHigh.light.sunYaw && vLow.wind.heading == vHigh.wind.heading && vLow.preset == vHigh.preset,
               "quality changed the sun, wind or weather");
        expect(digest(s) == stateBefore && t.history().digest() == historyBefore, "presenting changed the state or history");
        expect(vReview.preset == Preset::Clear && vReview.hour == review::kHour && vReview.wind.heading == review::wind().heading &&
                   vReview.wind.strength == review::wind().strength,
               "the review preset differs from MeadowReview's");
        const vista::Light ref = vista::afternoon(review::kHour, review::wind());
        expect(vReview.light.sunYaw == ref.sunYaw && vReview.light.lux == ref.lux, "the review light differs from #69's afternoon");
        // Review then back to physical: history untouched and the physical view restored exactly.
        t.advanceTo(storm + 1);
        expect(t.history().digest() == historyBefore, "switching to review changed weather history");
        State again;
        t.stateAt(storm, 0.25, again);
        const View back = present(again, Access{});
        expect(back.preset == present(s, Access{}).preset && back.light.sunYaw == present(s, Access{}).light.sunYaw, "physical view not restored");
        // Accessibility: thunder has a visual cue when muted; reduced motion removes flashes and
        // shows lightning as a cue; neither removes the route.
        auto has = [](const View& v, CueKind k) {
            for (const Cue& c : v.cues)
                if (c.kind == k)
                    return true;
            return false;
        };
        expect(has(vQuiet, CueKind::Thunder), "muted thunder has no visual cue");
        expect(present(s, Access{}).cues.empty(), "cues shown with sound on and full motion");
        expect(vCalm.flash == 0 && has(vCalm, CueKind::Lightning) && vCalm.cloudDrift == 0, "reduced motion keeps flashes or drifting cloud");
        expect(vCalm.visibilityMetres >= kCalmRouteMetres - 1e-9 && vQuiet.visibilityMetres >= kRouteMetres - 1e-9, "the route is lost in fog");
    }

    // The trail stays visible at a gallop in every preset, with the strongest haze. Catches a fog
    // limit that lets a blizzard or sea fog hide the route.
    for (int p = 0; p < int(Preset::Count); ++p)
        for (bool calm : {false, true})
        {
            Access a;
            a.reducedMotion = calm;
            const double vis = worstVisibility(Preset(p), 0.35, a);
            expect(vis >= (calm ? kCalmRouteMetres : kRouteMetres) - 1e-9, fmt("preset %.0f leaves %.0f m of route", p, vis));
        }

    // Wind direction is a property of the place: two peers at one step agree, and a different
    // place at the same step can differ. Catches wind read from a per-peer clock.
    {
        const History h = history(w, home, w.step + 8);
        const History again = history(w, home, w.step + 8);
        expect(h.records.back().air.windHeading == again.records.back().air.windHeading, "two peers disagree on the wind");
        const Anchor tropic = planetground::surfaceOf(planet::cube(0, 0.1, 0.05));
        const Air t = air(w, tropic);
        const Air m = air(w, home);
        expect(std::abs(std::fmod(t.windHeading - m.windHeading + 540, 360) - 180) > 1e-6 || t.windSpeed != m.windSpeed, "the wind ignores the place");
    }

    if (Failures)
    {
        std::printf("%d LocalSky checks failed\n", Failures);
        return 1;
    }
    std::printf("LocalSky offline checks passed\n");
    return 0;
}
