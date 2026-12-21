#pragma once
// LocalSky: the sky and weather over one point of the planet, read from the Planet simulation.
// Plain C++20 on top of the Planet and PlanetGround headers, so Tools/LocalSky runs it offline and
// every peer derives the same answer from the same seed, step and place.
//
// Place     A cube face and face coordinates (planetground::Anchor). World +X follows u, +Y follows
//           v and +Z points away from the planet, exactly as PlanetGround lays out the ground, so
//           the sun, wind and stars agree with the terrain they light.
// Time      A simulation step (six orbital hours, planet::System::advance) plus a fraction of the
//           next one. Within a step the bodies are extrapolated from the snapshot's positions,
//           velocities and gravity, and the planet turns by its own rotation rate, so the sun
//           rises and sets smoothly between steps.
// State     Sky (sun, moon, phases, eclipse, stars, nearby bodies, day phase), Air (temperature,
//           rain, cloud, wind, humidity, snow) and Conditions (cloud type, haze, precipitation,
//           cues) come from the simulation only. Surface (wet ground, puddles, mud, stains, damp
//           bark, grass colour, tracks) integrates them step by step in a History.
// View      What one peer shows: a Weather preset, the #69 afternoon-light inputs, fog limits,
//           detail counts and visual cues. It reads State and the peer's own settings (quality,
//           reduced motion, muted sound, review preset) and never writes back, so changing a
//           setting can never change the sun, the wind or the weather history.
//
// Nothing here depends on foliage or rendering detail. Siblings read History through at() and
// summarize() (see Tools/LocalSky/README.md, "Query").
#include "Features/GenerationField/DetMath.h"
#include "Features/MeadowVista/Vista.h"
#include "Features/PlanetGround/PlanetGround.h"
#include <array>
#include <cstring>
#include <vector>

// The state must round the same on every peer: no FMA contraction (DetMath.h).
GENFIELD_EXACT_BEGIN

namespace localsky
{

// Changing any rule below changes what every peer derives. Bump with it.
inline constexpr uint32_t kVersion = 1;
inline constexpr double kStepSeconds = 21600; // One simulation step: two 10,800 s leapfrog half kicks.
inline constexpr double kPlanetKm = 6371, kSunKm = 696340, kMoonKm = 1737;
inline constexpr double kPi = genfield::dm::kPi;
inline constexpr double kDeg = 180 / kPi;
// Standard refraction and the solar semi-diameter: the sun's centre sits this far below the
// horizon at sunrise.
inline constexpr double kHorizonDeg = -0.833;

using planet::V;
using planetground::Anchor;

namespace detail
{
inline double clamp01(double x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
inline double clampTo(double x, double a, double b) { return x < a ? a : x > b ? b : x; }
inline double smooth(double a, double b, double x)
{
    const double t = clamp01((x - a) / (b - a));
    return t * t * (3 - 2 * t);
}
inline double asinOf(double x)
{
    x = clampTo(x, -1, 1);
    return genfield::dm::atan2(x, std::sqrt(1 - x * x));
}
inline double acosOf(double x)
{
    x = clampTo(x, -1, 1);
    return genfield::dm::atan2(std::sqrt(1 - x * x), x);
}
// Angle between two unit vectors, accurate for tiny separations (eclipses).
inline double between(V a, V b) { return genfield::dm::atan2(a.cross(b).length(), a.dot(b)); }
inline uint64_t hashDouble(uint64_t h, double v)
{
    uint64_t bits;
    std::memcpy(&bits, &v, sizeof bits);
    return genfield::mix(h ^ bits);
}
inline double wrapTurn(double a) // to [0, 2π)
{
    a = std::fmod(a, 2 * kPi);
    return a < 0 ? a + 2 * kPi : a;
}
inline double wrapDegrees(double d) // to [0, 360)
{
    d = std::fmod(d, 360.0);
    return d < 0 ? d + 360 : d;
}
} // namespace detail

// ---------------------------------------------------------------------------------------------
// Place

// The horizon at a place, in the planet's body frame, and where the world axes point.
struct Frame
{
    V up, east, north;
    V alongX, alongY; // World +X and +Y (face u and v) projected onto the horizon.
    double latitude = 0; // Degrees.
};

inline Frame frame(const Anchor& a)
{
    Frame f;
    f.up = planet::cube(a.face, a.u, a.v);
    const double h = 1e-6;
    auto tangent = [&](V d) {
        d = d - f.up * d.dot(f.up);
        return d.unit();
    };
    f.alongX = tangent(planet::cube(a.face, a.u + h, a.v) - planet::cube(a.face, a.u - h, a.v));
    f.alongY = tangent(planet::cube(a.face, a.u, a.v + h) - planet::cube(a.face, a.u, a.v - h));
    V east = V{0, 0, 1}.cross(f.up);
    f.east = east.length() < 1e-9 ? f.alongX : east.unit(); // At a pole any bearing is "east".
    f.north = f.up.cross(f.east);
    f.latitude = detail::asinOf(f.up.z) * kDeg;
    return f;
}

// World yaw (degrees, Unreal: from +X toward +Y) of a body-frame direction seen from this place.
inline double worldYaw(const Frame& f, V d) { return genfield::dm::atan2(d.dot(f.alongY), d.dot(f.alongX)) * kDeg; }

// ---------------------------------------------------------------------------------------------
// Bodies

struct Body
{
    V p, v;          // km and km/s, in the simulation's inertial (ecliptic) frame.
    double mu = 0;   // km^3/s^2.
    double radius = 0;
};

// The solar system at a snapshot: what System::advance left after the snapshot's last step.
struct Orbit
{
    int step = 0;           // The world's step count.
    double phase = 0;       // Spin angle (radians) at that step.
    double rotation = 0.25; // Turns per step.
    std::vector<Body> bodies; // Star, Home, Moon, then the rest, as in planet::System.
};

inline Orbit orbit(const planet::World& w)
{
    Orbit o;
    o.step = w.step;
    o.phase = w.sky.phase;
    o.rotation = w.rotation;
    for (const planet::Body& b : w.sky.bodies)
        o.bodies.push_back({b.p, b.v, b.mu, b.radius});
    return o;
}

// Inertial direction to body-frame direction at a spin angle: planet::System::advance's local().
inline V toBody(V d, double phase)
{
    const V q{d.x * .9175 - d.z * .3978, d.y, d.x * .3978 + d.z * .9175};
    const double a = detail::wrapTurn(phase);
    const double c = genfield::dm::cos(a), s = genfield::dm::sin(a);
    return V{q.x * c + q.y * s, q.y * c - q.x * s, q.z};
}

// Body positions t seconds after the snapshot, to second order in the snapshot's own gravity.
inline std::vector<V> positionsAt(const Orbit& o, double t)
{
    std::vector<V> out(o.bodies.size());
    for (size_t i = 0; i < o.bodies.size(); ++i)
    {
        V acc{};
        for (size_t j = 0; j < o.bodies.size(); ++j)
            if (i != j)
            {
                const V d = o.bodies[j].p - o.bodies[i].p;
                const double r = d.length();
                acc = acc + d * (o.bodies[j].mu / (r * r * r));
            }
        out[i] = o.bodies[i].p + o.bodies[i].v * t + acc * (0.5 * t * t);
    }
    return out;
}

// ---------------------------------------------------------------------------------------------
// Sky

enum class DayPhase : uint8_t
{
    Night,
    Dawn,      // Twilight before sunrise.
    Sunrise,
    Morning,
    Noon,
    Afternoon,
    Sunset,
    Dusk,      // Twilight after sunset.
    PolarDay,  // The sun never sets today.
    PolarNight // The sun never rises today.
};
inline const char* name(DayPhase p)
{
    static const char* const n[] = {"Night", "Dawn", "Sunrise", "Morning", "Noon", "Afternoon", "Sunset", "Dusk", "PolarDay", "PolarNight"};
    return n[size_t(p)];
}

struct Disc
{
    V dir;                    // Body frame, unit, from the place.
    double elevation = 0;     // Degrees above the horizon.
    double azimuth = 0;       // Degrees clockwise from north.
    double yaw = 0;           // World yaw toward the body.
    double radius = 0;        // Angular radius, degrees.
    double distanceKm = 0;
};

struct Nearby
{
    const char* name = "";
    Disc disc;
    double brightness = 0; // 0..1, relative: reflected sunlight over distance, log scaled.
};

struct Sky
{
    int step = 0;
    double fraction = 0;
    double latitude = 0, declination = 0; // Degrees. Declination carries the season.
    double solarHour = 12;                // Local apparent solar time.
    double dayHours = 12;                 // Hours of sun today: 24 in polar day, 0 in polar night.
    DayPhase phase = DayPhase::Noon;
    Disc sun, moon;
    double moonIllumination = 0; // Lit fraction of the moon's disc, 0 new .. 1 full.
    bool waxing = false;
    double eclipse = 0;          // Fraction of the sun's disc the moon covers here.
    bool corona = false;         // The sun is wholly covered: the corona shows.
    double direct = 0;           // Direct sunlight, 0..1, after the horizon and the eclipse.
    double ambient = 0;          // Skylight, 0..1, including twilight.
    double moonlight = 0;        // 0..1: illumination × height above the horizon.
    double stars = 0;            // Star visibility before cloud, 0..1.
    double kelvin = 5600;        // Sunlight colour temperature.
    double spin = 0;             // Spin angle at this time, radians (star field rotation).
    std::array<Nearby, 4> nearby; // Lava, Pelagos, Giant, Rock.
};

// The simulation's own eclipse rule at a place: planet::System::light's 0.1 factor. Uses the
// snapshot's stored directions, so it only holds at fraction 0 of the snapshot's step.
inline bool simulationEclipse(const planet::World& w, const Anchor& a)
{
    const V p = planet::cube(a.face, a.u, a.v);
    return w.sky.light(p) > 0 && w.sky.light(p) < std::max(0., p.dot(w.sky.sun)) * 0.5;
}

// Overlap of the moon's disc with the sun's, as a fraction of the sun's area.
inline double coverage(double sunRadius, double moonRadius, double separation)
{
    const double rs = sunRadius, rm = moonRadius, d = separation;
    if (d >= rs + rm)
        return 0;
    if (d <= std::abs(rm - rs))
        return rm >= rs ? 1 : (rm * rm) / (rs * rs);
    const double a1 = rs * rs * detail::acosOf((d * d + rs * rs - rm * rm) / (2 * d * rs));
    const double a2 = rm * rm * detail::acosOf((d * d + rm * rm - rs * rs) / (2 * d * rm));
    const double k = 0.5 * std::sqrt(std::max(0.0, (-d + rs + rm) * (d + rs - rm) * (d - rs + rm) * (d + rs + rm)));
    return detail::clamp01((a1 + a2 - k) / (kPi * rs * rs));
}

inline Disc disc(const Frame& f, V bodyFrameOffsetKm, double radiusKm)
{
    Disc d;
    const V seen = bodyFrameOffsetKm - f.up * kPlanetKm; // From the surface, not the centre.
    d.distanceKm = seen.length();
    d.dir = seen * (1 / d.distanceKm);
    d.elevation = detail::asinOf(d.dir.dot(f.up)) * kDeg;
    d.azimuth = detail::wrapDegrees(genfield::dm::atan2(d.dir.dot(f.east), d.dir.dot(f.north)) * kDeg);
    d.yaw = worldYaw(f, d.dir);
    d.radius = detail::asinOf(radiusKm / d.distanceKm) * kDeg;
    return d;
}

// The sky over a place, fraction of a step after the snapshot (negative looks back).
inline Sky sky(const Orbit& o, const Anchor& a, double fraction)
{
    const Frame f = frame(a);
    Sky s;
    s.step = o.step;
    s.fraction = fraction;
    s.latitude = f.latitude;
    const std::vector<V> at = positionsAt(o, fraction * kStepSeconds);
    s.spin = o.phase + fraction * o.rotation * 2 * kPi;
    const V home = at[1];
    const V sunRel = at[0] - home, moonRel = at[2] - home;
    s.sun = disc(f, toBody(sunRel, s.spin), kSunKm);
    s.moon = disc(f, toBody(moonRel, s.spin), kMoonKm);
    const V sunCentre = toBody(sunRel, s.spin).unit();
    s.declination = detail::asinOf(sunCentre.z) * kDeg;

    // Local apparent solar time from the hour angle: west of the meridian is afternoon.
    const V west = f.up.cross(V{0, 0, 1});
    const double hourAngle = genfield::dm::atan2(sunCentre.dot(west), sunCentre.x * f.up.x + sunCentre.y * f.up.y);
    s.solarHour = detail::wrapDegrees(180 + hourAngle * kDeg) / 15;
    // Hours of daylight from latitude and declination, with polar day and night.
    const double phi = f.latitude / kDeg, delta = s.declination / kDeg;
    const double denom = genfield::dm::cos(phi) * genfield::dm::cos(delta);
    const double cosH0 = denom < 1e-12 ? (phi * delta > 0 ? -2 : 2)
                                       : (genfield::dm::sin(kHorizonDeg / kDeg) - genfield::dm::sin(phi) * genfield::dm::sin(delta)) / denom;
    const bool polarDay = cosH0 <= -1, polarNight = cosH0 >= 1;
    s.dayHours = polarDay ? 24 : polarNight ? 0 : 2 * detail::acosOf(cosH0) * kDeg / 15;

    const double e = s.sun.elevation;
    const bool morning = s.solarHour < 12;
    if (polarNight && e < kHorizonDeg)
        s.phase = DayPhase::PolarNight;
    else if (polarDay)
        s.phase = DayPhase::PolarDay;
    else if (e < -18)
        s.phase = DayPhase::Night;
    else if (e < kHorizonDeg)
        s.phase = morning ? DayPhase::Dawn : DayPhase::Dusk;
    else if (e < 6)
        s.phase = morning ? DayPhase::Sunrise : DayPhase::Sunset;
    else if (std::abs(s.solarHour - 12) < 1)
        s.phase = DayPhase::Noon;
    else
        s.phase = morning ? DayPhase::Morning : DayPhase::Afternoon;

    // Moon phase from the centre of the planet; waxing while the moon runs ahead of the sun.
    const double elongation = detail::between(sunRel.unit(), moonRel.unit());
    s.moonIllumination = (1 - genfield::dm::cos(elongation)) / 2;
    s.waxing = sunRel.cross(moonRel).z > 0;

    // Eclipse from this place: the parallax of a near moon keeps the shadow local.
    const double separation = detail::between(s.sun.dir, s.moon.dir) * kDeg;
    s.eclipse = s.sun.elevation > -s.sun.radius ? coverage(s.sun.radius, s.moon.radius, separation) : 0;
    s.corona = s.eclipse > 0.999 && s.moon.radius >= s.sun.radius;

    // Light. Direct sun fades through the horizon; skylight lingers through civil twilight.
    const double up = detail::smooth(kHorizonDeg - 1, 8, e);
    s.direct = up * detail::clamp01(genfield::dm::sin(std::max(e, 0.0) / kDeg) * 1.6 + 0.2) * (1 - s.eclipse);
    s.ambient = detail::smooth(-12, 4, e) * (1 - 0.85 * s.eclipse);
    s.moonlight = s.moonIllumination * detail::smooth(-1, 10, s.moon.elevation);
    s.stars = detail::smooth(-4, -14, e) * (1 - 0.55 * s.moonlight);
    if (s.corona)
        s.stars = std::max(s.stars, 0.6); // Bright stars and planets in totality.
    s.kelvin = 2000 + 3600 * detail::smooth(-2, 35, e);

    static const char* const names[] = {"Lava", "Pelagos", "Giant", "Rock"};
    static const int index[] = {3, 4, 5, 7};
    for (int i = 0; i < 4; ++i)
    {
        const size_t b = size_t(index[i]);
        if (b >= at.size())
            break;
        Nearby& n = s.nearby[size_t(i)];
        n.name = names[i];
        n.disc = disc(f, toBody(at[b] - home, s.spin), o.bodies[b].radius);
        const double fromStar = (at[b] - at[0]).length();
        const double flux = o.bodies[b].radius * o.bodies[b].radius / (fromStar * fromStar * n.disc.distanceKm * n.disc.distanceKm);
        n.brightness = detail::clamp01((genfield::dm::log(flux) + 66) / 14); // ~0.5 rock or the giant .. ~0.85 Pelagos near.
    }
    return s;
}

// The inertial frame's x, y and z axes as world vectors at this place and spin: rotate a star
// field built in the inertial frame by this to place it in the sky.
inline std::array<std::array<double, 3>, 3> celestialAxes(const Anchor& a, double spin)
{
    const Frame f = frame(a);
    std::array<std::array<double, 3>, 3> m{};
    const V axes[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    for (int i = 0; i < 3; ++i)
    {
        const V b = toBody(axes[i], spin);
        m[size_t(i)] = {b.dot(f.alongX), b.dot(f.alongY), b.dot(f.up)};
    }
    return m;
}

// ---------------------------------------------------------------------------------------------
// Air

struct Air
{
    double temperature = 0; // °C.
    double rain = 0;        // Precipitation this step, simulation units (water or snow).
    double meanRain = 0;    // The site's running climate.
    double humidity = 0;    // 0..1, from the air's water store.
    double cloud = 0;       // 0..1 cover.
    double windSpeed = 0;   // 0 calm .. 1 gale.
    double windHeading = 0; // World yaw the wind blows toward, as vista::Wind::heading.
    double snowCover = 0;   // 0..1, from the cell's ice store.
    double storm = 0;       // The simulation's storm draw at the nearest cell this step.
    double sea = 0;         // Share of sea around the place.
    double plants = 0, soil = 0, elevation = 0;
    double herd = 0, hunters = 0, houses = 0; // Who walks here: hooves, paws and wheels.
};

inline Air air(const planet::World& w, const Anchor& a)
{
    const Frame f = frame(a);
    const V p = f.up;
    const planet::Grid& g = w.grid;
    auto field = [&](double planet::Cell::*m) { return g.field(p, [&](int j) { return w.cells[size_t(j)].*m; }); };
    Air out;
    out.temperature = field(&planet::Cell::temp);
    out.rain = std::max(0.0, field(&planet::Cell::rain));
    out.meanRain = std::max(0.0, field(&planet::Cell::meanRain));
    const double water = std::max(0.0, field(&planet::Cell::air));
    out.humidity = water / (water + 0.25);
    out.snowCover = [&] { const double ice = std::max(0.0, field(&planet::Cell::ice)); return ice / (ice + 0.3); }();
    out.plants = detail::clamp01(field(&planet::Cell::plants));
    out.soil = detail::clamp01(field(&planet::Cell::soil));
    out.elevation = field(&planet::Cell::h);
    out.herd = std::max(0.0, field(&planet::Cell::herd));
    out.hunters = std::max(0.0, field(&planet::Cell::hunters));
    out.houses = std::max(0.0, field(&planet::Cell::houses));

    const int n = g.nearest(p);
    out.storm = planet::noise(w.seed, uint32_t(n), uint32_t(std::max(0, w.step - 1) + 4000));
    int sea = w.cells[size_t(n)].h <= 0, count = 1;
    for (int j : g.links[size_t(n)])
        sea += w.cells[size_t(j)].h <= 0, ++count;
    out.sea = double(sea) / count;

    // Wind: the simulation's zonal band (trades and westerlies, World::weather), turned toward the
    // warm side by the temperature gradient around the cell, stronger on heights and in storms.
    V zonal = V{0, 0, 1}.cross(p) * (std::abs(p.z) > .32 && std::abs(p.z) < .72 ? 1 : -1);
    if (zonal.length() < 1e-9)
        zonal = f.east;
    V gradient{};
    const planet::Cell& c = w.cells[size_t(n)];
    for (int j : g.links[size_t(n)])
    {
        const V d = g.points[size_t(j)] - g.points[size_t(n)];
        gradient = gradient + d * ((w.cells[size_t(j)].temp - c.temp) / std::max(1e-9, d.dot(d)));
    }
    gradient = gradient - p * gradient.dot(p);
    V flow = zonal.unit() + gradient * 0.004;
    flow = flow - p * flow.dot(p);
    out.windHeading = detail::wrapDegrees(worldYaw(f, flow));
    out.windSpeed = detail::clamp01(0.25 + 0.3 * gradient.length() * 0.002 + 0.45 * detail::smooth(0.55, 1.0, out.storm) +
                                    0.15 * detail::smooth(0, 2500, out.elevation) + 0.1 * (1 - out.plants));

    // Cloud: humid air and falling rain cover the sky; the sea adds a little marine layer.
    const double wetSpell = out.meanRain > 1e-6 ? out.rain / out.meanRain : 0;
    out.cloud = detail::clamp01(0.08 + 0.62 * detail::smooth(0.05, 0.85, out.humidity) + 0.3 * detail::smooth(0.7, 1.3, wetSpell) * (out.rain > 0.01) +
                                0.08 * out.sea);
    return out;
}

// ---------------------------------------------------------------------------------------------
// Conditions

enum class Cloud : uint8_t { Clear, FairWeather, LowStratus, LayeredBank, Thunderhead };
enum class Haze : uint8_t { None, Haze, ValleyMist, SeaFog, BlowingSand, Spindrift };
enum class Fall : uint8_t { None, Drizzle, RainShafts, Downpour, Hail, Snowflakes, Flurry, Blizzard };
// Mirrors Weather::EPreset; the engine tests check the two agree.
enum class Preset : uint8_t { Clear, Cloudy, Overcast, Drizzle, Rain, Storm, Mist, After, Snow, Blizzard, Count };

inline const char* name(Cloud c)
{
    static const char* const n[] = {"Clear", "FairWeather", "LowStratus", "LayeredBank", "Thunderhead"};
    return n[size_t(c)];
}
inline const char* name(Haze h)
{
    static const char* const n[] = {"None", "Haze", "ValleyMist", "SeaFog", "BlowingSand", "Spindrift"};
    return n[size_t(h)];
}
inline const char* name(Fall f)
{
    static const char* const n[] = {"None", "Drizzle", "RainShafts", "Downpour", "Hail", "Snowflakes", "Flurry", "Blizzard"};
    return n[size_t(f)];
}
inline const char* name(Preset p)
{
    static const char* const n[] = {"Clear", "Cloudy", "Overcast", "Drizzle", "Rain", "Storm", "Mist", "After", "Snow", "Blizzard"};
    return n[size_t(p) < size_t(Preset::Count) ? size_t(p) : 0];
}
inline bool raining(Fall f) { return f == Fall::Drizzle || f == Fall::RainShafts || f == Fall::Downpour || f == Fall::Hail; }
// Rain a rider sees as rain, not the steady drizzle of a wet climate.
inline bool showers(Fall f) { return f == Fall::RainShafts || f == Fall::Downpour || f == Fall::Hail; }
inline bool snowing(Fall f) { return f == Fall::Snowflakes || f == Fall::Flurry || f == Fall::Blizzard; }

struct Conditions
{
    Cloud cloud = Cloud::Clear;
    Haze haze = Haze::None;
    Fall fall = Fall::None;
    bool thunder = false, gust = false, whiteout = false;
    double haziness = 0; // 0..1 strength of the haze.
    Preset preset = Preset::Clear;
};

// Precipitation is judged against the site's own climate (the simulation drizzles steadily over
// wet cells), with an absolute floor so a desert never "rains" a trace.
inline Conditions classify(const Air& a, const Sky& s, bool rainedLastStep)
{
    Conditions c;
    const double spell = a.meanRain > 1e-6 ? a.rain / a.meanRain : 0;
    const bool cold = a.temperature < 0.5;
    // Snow shows at a third of the water rain needs: a millimetre of water is a centimetre of snow.
    if (a.rain > (cold ? 0.003 : 0.01) && spell > 0.8)
    {
        if (cold)
            c.fall = a.windSpeed > 0.7 && a.rain > 0.03 ? Fall::Blizzard : spell < 1.05 && a.windSpeed > 0.4 ? Fall::Flurry : Fall::Snowflakes;
        else if (a.storm > 0.98 && a.rain > 0.3 && a.temperature > 2 && a.temperature < 24)
            c.fall = Fall::Hail;
        else if (a.rain > 0.3 || (spell > 2.5 && a.rain > 0.05))
            c.fall = Fall::Downpour;
        else if (spell > 1.0 && a.rain > 0.03)
            c.fall = Fall::RainShafts;
        else
            c.fall = Fall::Drizzle;
    }
    c.thunder = !cold && a.storm > 0.95 && a.rain > 0.2 && a.temperature > 4;
    c.gust = a.windSpeed > 0.65 && a.storm > 0.7;
    // Hazes, from the strongest cause.
    if (a.snowCover > 0.3 && a.windSpeed > 0.6 && (c.fall == Fall::None || c.fall == Fall::Flurry))
        c.haze = Haze::Spindrift, c.haziness = detail::smooth(0.6, 1.0, a.windSpeed);
    else if (a.temperature > 22 && a.meanRain < 0.01 && a.plants < 0.2 && a.windSpeed > 0.5 && c.fall == Fall::None)
        c.haze = Haze::BlowingSand, c.haziness = detail::smooth(0.5, 0.9, a.windSpeed);
    else if (a.sea > 0.2 && a.temperature < 16 && a.humidity > 0.7 && a.windSpeed < 0.45 && c.fall == Fall::None)
        c.haze = Haze::SeaFog, c.haziness = detail::smooth(0.7, 0.9, a.humidity);
    else if (a.humidity > 0.6 && a.windSpeed < 0.4 && s.sun.elevation < 12 && c.fall == Fall::None)
        c.haze = Haze::ValleyMist, c.haziness = detail::smooth(0.6, 0.85, a.humidity) * (1 - detail::smooth(0, 12, s.sun.elevation) * 0.5);
    else if (a.temperature > 15 && a.humidity < 0.5 && c.fall == Fall::None)
        c.haze = Haze::Haze, c.haziness = 0.4 * detail::smooth(15, 30, a.temperature);
    c.whiteout = (c.fall == Fall::Blizzard && a.windSpeed > 0.8) || (c.haze == Haze::Spindrift && a.windSpeed > 0.85);
    // Cloud type.
    if (c.thunder || (a.storm > 0.9 && a.temperature > 8 && a.humidity > 0.5 && a.rain > 0.05))
        c.cloud = Cloud::Thunderhead;
    else if (a.cloud > 0.75 && c.fall != Fall::None)
        c.cloud = Cloud::LayeredBank;
    else if (a.cloud > 0.6)
        c.cloud = Cloud::LowStratus;
    else if (a.cloud > 0.15)
        c.cloud = Cloud::FairWeather;
    // The closest Weather preset.
    switch (c.fall)
    {
    case Fall::Blizzard: c.preset = Preset::Blizzard; break;
    case Fall::Snowflakes:
    case Fall::Flurry: c.preset = Preset::Snow; break;
    case Fall::Downpour:
    case Fall::Hail: c.preset = Preset::Storm; break;
    case Fall::RainShafts: c.preset = c.thunder ? Preset::Storm : Preset::Rain; break;
    case Fall::Drizzle: c.preset = Preset::Drizzle; break;
    case Fall::None:
        if (c.haze == Haze::ValleyMist || c.haze == Haze::SeaFog)
            c.preset = Preset::Mist;
        else if (rainedLastStep && a.cloud < 0.7)
            c.preset = Preset::After;
        else
            c.preset = a.cloud > 0.75 ? Preset::Overcast : a.cloud > 0.35 ? Preset::Cloudy : Preset::Clear;
        break;
    }
    return c;
}

// ---------------------------------------------------------------------------------------------
// Surface and history

struct Surface
{
    double wet = 0, puddle = 0, mud = 0;
    double stain = 0;    // Water stains on timber and stone: slow to come and go.
    double bark = 0;     // Damp bark: follows the wet with a lag.
    double snow = 0;
    double grassDry = 0.2; // 0 lush green .. 1 straw: the seasonal colour.
    uint32_t trackEpoch = 0; // Bumped whenever the ground stops holding prints: they never return.
    bool tracksHold = false; // Snow deep enough, or mud soft enough, to keep prints.
    uint32_t thaws = 0;      // Times the snow cover has gone.
};

// The most the seasonal colour may move in one step (six hours): no instant biome changes.
inline constexpr double kGrassRate = 0.04;

inline void advance(Surface& g, const Air& a, const Sky& s, const Conditions& c)
{
    const double sun = detail::clamp01(s.dayHours / 12) * (1 - a.cloud * 0.7);
    // The ground soaks only while rain actually falls (not in the site's background drizzle store).
    const bool falling = raining(c.fall);
    const double soak = falling ? detail::clamp01(0.25 + a.rain * 3) * (1 - g.wet) : 0;
    const double dry = g.wet * (0.05 + 0.12 * sun + 0.05 * a.windSpeed) * (falling ? 0.2 : 1);
    g.wet = detail::clamp01(g.wet + soak - dry);
    g.puddle = detail::clamp01(g.puddle + (g.wet > 0.6 && falling ? 0.5 * a.rain : 0) - g.puddle * (0.12 + 0.1 * sun) * (falling ? 0.3 : 1));
    g.puddle = std::min(g.puddle, detail::clamp01((g.wet - 0.3) / 0.5)); // Hollows hold water only on soaked ground.
    g.mud = detail::clamp01(g.wet * (1 - 0.6 * a.plants) * (a.temperature > 0 ? 1 : 0.3));
    g.stain = detail::clamp01(g.stain + (g.wet - g.stain) * (g.wet > g.stain ? 0.25 : 0.03));
    g.bark = detail::clamp01(g.bark + (g.wet - g.bark) * 0.3);
    // Tracks: a thaw wipes the snow and every print in it, and drying mud loses its prints too,
    // so a print from an older epoch never reappears when the ground softens again.
    const double before = g.snow;
    const bool held = g.tracksHold;
    g.snow = a.snowCover;
    const bool thawed = before >= 0.05 && g.snow < 0.05;
    g.thaws += thawed;
    g.tracksHold = g.snow > 0.15 || g.mud > 0.4;
    if (thawed || (held && !g.tracksHold))
        ++g.trackEpoch;
    // Seasonal colour: dormant in the cold, straw in a hot dry spell, green when watered.
    double target = 0.15 + 0.35 * detail::smooth(18, 32, a.temperature) + 0.35 * (1 - detail::smooth(0.002, 0.03, a.meanRain)) - 0.2 * g.wet;
    if (a.temperature < 3)
        target = std::max(target, 0.55);
    target = detail::clamp01(target);
    g.grassDry += detail::clampTo(target - g.grassDry, -kGrassRate, kGrassRate);
}

// A print stamped in epoch `printEpoch` shows only while the same snow (or mud) still holds it.
// After a thaw the epoch moves on, so old prints never reappear when snow returns.
inline bool showsPrint(const Surface& s, uint32_t printEpoch) { return s.tracksHold && printEpoch == s.trackEpoch; }

struct Record
{
    int step = 0; // The world's step count after the tick this record describes.
    Air air;
    Conditions conditions;
    Surface surface;
};

// Weather at a place, one record per simulated step. Pure data: reading it changes nothing.
struct History
{
    Anchor at;
    std::vector<Record> records;

    int first() const { return records.empty() ? 0 : records.front().step; }
    int last() const { return records.empty() ? -1 : records.back().step; }
    const Record* find(int step) const
    {
        if (records.empty() || step < first() || step > last())
            return nullptr;
        return &records[size_t(step - first())];
    }
    // A fingerprint of the records up to and including `upTo`.
    uint64_t digest(int upTo = 1 << 30) const
    {
        uint64_t h = genfield::mix(uint64_t(kVersion) ^ genfield::mix(uint64_t(at.face)));
        h = detail::hashDouble(h, at.u);
        h = detail::hashDouble(h, at.v);
        for (const Record& r : records)
        {
            if (r.step > upTo)
                break;
            h = genfield::mix(h ^ uint64_t(uint32_t(r.step)));
            for (double v : {r.air.temperature, r.air.rain, r.air.windSpeed, r.air.windHeading, r.air.snowCover, r.air.cloud, r.surface.wet,
                             r.surface.puddle, r.surface.snow, r.surface.grassDry})
                h = detail::hashDouble(h, v);
            h = genfield::mix(h ^ (uint64_t(r.conditions.fall) << 8 | uint64_t(r.conditions.cloud) << 16 | uint64_t(r.surface.trackEpoch) << 24));
        }
        return h;
    }
};

struct State;

// Steps a private copy of a world forward while recording a place. The snapshot is never touched,
// so any number of trackers can share one.
class Tracker
{
public:
    Tracker() = default;
    Tracker(const planet::World& start, const Anchor& at) : World(start), Start(start) { Log.at = at; record(); }

    const planet::World& world() const { return World; }
    const History& history() const { return Log; }
    int step() const { return World.step; }
    Orbit orbitNow() const { return orbit(World); }
    // The solar system as it stood after `step`, kept for every record so a state never depends on
    // how far ahead this tracker happens to be.
    const Orbit* orbitAt(int step) const
    {
        const int i = step - Log.first();
        return i >= 0 && i < int(Orbits.size()) ? &Orbits[size_t(i)] : nullptr;
    }
    // The state at a step and a fraction of the next one. Needs the tracker at step + 1.
    bool stateAt(int step, double fraction, State& out) const;

    // Advances up to `budget` steps toward `target`. Returns true once the world is there. A target
    // before the current step replays from the start, because a step can only be reached forward.
    bool advanceTo(int target, int budget = 1 << 30)
    {
        if (target < World.step)
        {
            World = Start;
            Log.records.clear();
            Orbits.clear();
            record();
        }
        while (World.step < target && budget-- > 0)
        {
            World.tick();
            record();
        }
        return World.step >= target;
    }

private:
    void record()
    {
        Record r;
        r.step = World.step;
        r.air = air(World, Log.at);
        const Sky s = sky(orbit(World), Log.at, 0);
        const Record* prev = Log.records.empty() ? nullptr : &Log.records.back();
        r.conditions = classify(r.air, s, prev && prev->conditions.fall != Fall::None);
        r.surface = prev ? prev->surface : Surface{};
        if (prev)
            advance(r.surface, r.air, s, r.conditions);
        else
        {
            r.surface.snow = r.air.snowCover;
            r.surface.tracksHold = r.surface.snow > 0.15;
        }
        Log.records.push_back(r);
        Orbits.push_back(orbit(World));
    }

    planet::World World{1, 1};
    planet::World Start{1, 1};
    History Log;
    std::vector<Orbit> Orbits;
};

// Records a place from a snapshot's step up to `toStep` (inclusive) on a private copy.
inline History history(const planet::World& from, const Anchor& at, int toStep)
{
    Tracker t(from, at);
    t.advanceTo(toStep);
    return t.history();
}

// A summary over steps [from, to] for siblings (alpine ice #41, storm damage #43).
struct Summary
{
    int steps = 0;
    double minTemperature = 0, maxTemperature = 0, meanTemperature = 0;
    double totalRain = 0, totalSnowfall = 0, maxWind = 0, maxSnowCover = 0;
    int freezeThaw = 0;  // Crossings of 0 °C.
    int thaws = 0;       // Times the snow cover went.
    int stormSteps = 0;  // Thunder, hail, downpour or blizzard.
};

inline Summary summarize(const History& h, int from, int to)
{
    Summary s;
    s.minTemperature = 1e9, s.maxTemperature = -1e9;
    const Record* prev = nullptr;
    for (int step = std::max(from, h.first()); step <= std::min(to, h.last()); ++step)
    {
        const Record& r = *h.find(step);
        ++s.steps;
        s.minTemperature = std::min(s.minTemperature, r.air.temperature);
        s.maxTemperature = std::max(s.maxTemperature, r.air.temperature);
        s.meanTemperature += r.air.temperature;
        (r.air.temperature < 0 ? s.totalSnowfall : s.totalRain) += r.air.rain;
        s.maxWind = std::max(s.maxWind, r.air.windSpeed);
        s.maxSnowCover = std::max(s.maxSnowCover, r.surface.snow);
        const Fall f = r.conditions.fall;
        s.stormSteps += r.conditions.thunder || f == Fall::Hail || f == Fall::Downpour || f == Fall::Blizzard;
        if (prev)
        {
            s.freezeThaw += (prev->air.temperature < 0) != (r.air.temperature < 0);
            s.thaws += int(r.surface.thaws - prev->surface.thaws);
        }
        prev = &r;
    }
    if (s.steps)
        s.meanTemperature /= s.steps;
    else
        s.minTemperature = s.maxTemperature = 0;
    return s;
}

// ---------------------------------------------------------------------------------------------
// State: everything shared, at a step and a fraction of the next.

struct State
{
    Sky sky;
    Air air;               // Blended from this step's record toward the next one's.
    Conditions conditions; // This step's.
    Surface surface;       // Blended like the air; prints and epochs are this step's.
    int step = 0;
    double fraction = 0;
};

// `next` is the tracker world one step beyond `step` (its orbit looks back by 1 - fraction).
inline State state(const History& h, const Orbit& next, int step, double fraction)
{
    State s;
    s.step = step;
    s.fraction = fraction;
    s.sky = sky(next, h.at, fraction - (next.step - step));
    const Record* a = h.find(step);
    const Record* b = h.find(step + 1);
    if (!a)
        return s;
    s.conditions = a->conditions;
    s.surface = a->surface;
    s.air = a->air;
    if (b)
    {
        auto mix = [&](double Air::*m) { s.air.*m = a->air.*m + (b->air.*m - a->air.*m) * fraction; };
        for (double Air::*m : {&Air::temperature, &Air::humidity, &Air::cloud, &Air::windSpeed, &Air::snowCover})
            mix(m);
        auto blend = [&](double Surface::*m) { s.surface.*m = a->surface.*m + (b->surface.*m - a->surface.*m) * fraction; };
        for (double Surface::*m : {&Surface::wet, &Surface::puddle, &Surface::mud, &Surface::stain, &Surface::bark, &Surface::snow, &Surface::grassDry})
            blend(m);
        double turn = std::fmod(b->air.windHeading - a->air.windHeading + 540.0, 360.0) - 180;
        s.air.windHeading = detail::wrapDegrees(a->air.windHeading + turn * fraction);
    }
    return s;
}

inline bool Tracker::stateAt(int step, double fraction, State& out) const
{
    const Orbit* next = orbitAt(step + 1);
    if (!next || !Log.find(step))
        return false;
    out = state(Log, *next, step, fraction);
    return true;
}

inline uint64_t digest(const State& s)
{
    uint64_t h = genfield::mix(uint64_t(kVersion) ^ genfield::mix(uint64_t(uint32_t(s.step))));
    for (double v : {s.fraction, s.sky.sun.elevation, s.sky.sun.yaw, s.sky.moon.elevation, s.sky.moon.yaw, s.sky.eclipse, s.sky.moonIllumination,
                     s.air.windHeading, s.air.windSpeed, s.air.temperature, s.air.cloud, s.surface.wet, s.surface.grassDry})
        h = detail::hashDouble(h, v);
    return genfield::mix(h ^ (uint64_t(s.conditions.fall) | uint64_t(s.conditions.cloud) << 8 | uint64_t(s.conditions.haze) << 16 |
                              uint64_t(s.conditions.preset) << 24));
}

// ---------------------------------------------------------------------------------------------
// View: what one peer shows. Never feeds back into State or History.

struct Access
{
    int quality = 2;            // 0 low .. 3 epic: detail only.
    bool reducedMotion = false; // Calmer sky, shorter fog, no flashes.
    bool muted = false;         // Show the audio cues on screen.
    bool review = false;        // The #69/#70 review afternoon instead of the physical sky.
};

enum class CueKind : uint8_t { Thunder, Lightning, Gust, Hail, Whiteout, RainOnTimber, Eclipse };
inline const char* name(CueKind k)
{
    static const char* const n[] = {"Thunder", "Lightning", "Gust", "Hail", "Whiteout", "Rain on timber", "Eclipse"};
    return n[size_t(k)];
}
struct Cue
{
    CueKind kind = CueKind::Thunder;
    double yaw = 0;      // World yaw it comes from (thunder, gust), or 0.
    double strength = 0; // 0..1.
};

// Weather's fog channels per preset (Fog, Mist, Rain, Snow): the director thickens fog by
// 1 + 5 Fog + 3 Mist + 2.5 Rain + 4 Snow. The engine tests check this table against Weather's.
inline constexpr double kPresetFog[][4] = {
    {0.00, 0.00, 0.00, 0.00}, {0.10, 0.00, 0.00, 0.00}, {0.30, 0.10, 0.00, 0.00}, {0.35, 0.20, 0.30, 0.00}, {0.45, 0.10, 0.75, 0.00},
    {0.55, 0.05, 1.00, 0.00}, {0.55, 1.00, 0.00, 0.00}, {0.10, 0.55, 0.00, 0.00}, {0.40, 0.10, 0.00, 0.60}, {0.75, 0.00, 0.00, 1.00},
};
inline double fogMultiplier(Preset p, double extraFog = 0)
{
    const double* f = kPresetFog[size_t(p) < size_t(Preset::Count) ? size_t(p) : 0];
    return 1 + 5 * (f[0] + extraFog) + 3 * f[1] + 2.5 * f[2] + 4 * f[3];
}

// Assumed clear-weather visibility of a level's own fog, and the route a galloping horse must see:
// eight seconds at 7.72 m/s, more with reduced motion so the trail never appears late.
inline constexpr double kClearVisibilityMetres = 450;
inline constexpr double kRouteMetres = 62, kCalmRouteMetres = 90;

struct View
{
    Preset preset = Preset::Clear;
    double blendSeconds = 30;
    vista::Light light;       // The #69 afternoon-preset inputs.
    double hour = 16;         // Hour fed to vista::afternoon.
    vista::Wind wind;         // Heading and strength fed to vista::afternoon.
    double extraFog = 0;      // Added to Weather's fog channel for haze, sand and spindrift.
    std::array<double, 3> fogTint{1, 1, 1};
    double fogTintAmount = 0;
    double fogLimit = 0;      // Cap on Weather's fog multiplier.
    double visibilityMetres = kClearVisibilityMetres;
    double dimming = 0;       // Eclipse: fraction of direct sun removed.
    double precipitation = 1; // Density scale for streaks and flakes.
    double cloudDrift = 0;    // m/s the sky's clouds move.
    double flash = 1;         // Lightning scale.
    int stars = 0, cloudPuffs = 0, moonSegments = 0;
    std::vector<Cue> cues;
};

// The review afternoon of #69 and #70: MeadowReview's -MeadowHour=16 -MeadowWind=0.5
// -MeadowWindYaw=35 (review::kHour, review::wind()).
inline constexpr double kReviewHour = 16;
inline constexpr vista::Wind kReviewWind{35, 0.5};

inline View present(const State& s, const Access& access)
{
    View v;
    static constexpr int kStars[] = {120, 260, 520, 900}, kPuffs[] = {6, 10, 16, 24}, kMoon[] = {8, 12, 16, 24};
    static constexpr double kFall[] = {0.45, 0.7, 0.9, 1.0};
    const size_t q = size_t(detail::clampTo(access.quality, 0, 3));
    v.stars = kStars[q];
    v.cloudPuffs = kPuffs[q];
    v.moonSegments = kMoon[q];
    v.precipitation = kFall[q] * (access.reducedMotion ? 0.6 : 1);
    if (access.review)
    {
        v.preset = Preset::Clear;
        v.hour = kReviewHour;
        v.wind = kReviewWind;
        v.light = vista::afternoon(v.hour, v.wind);
        v.cloudDrift = access.reducedMotion ? 0 : v.light.cloudDrift / 100;
        v.flash = access.reducedMotion ? 0 : 1;
        v.fogLimit = kClearVisibilityMetres / (access.reducedMotion ? kCalmRouteMetres : kRouteMetres);
        v.visibilityMetres = kClearVisibilityMetres;
        return v;
    }
    const Sky& k = s.sky;
    const Conditions& c = s.conditions;
    v.preset = c.preset;
    v.blendSeconds = c.fall == Fall::None ? 40 : 25;
    v.wind = {s.air.windHeading, s.air.windSpeed};
    v.hour = k.solarHour;
    // Start from the #69 preset at the nearest afternoon hour, then put the physical sun in it.
    v.light = vista::afternoon(detail::clampTo(k.solarHour, 13, 18), v.wind);
    v.light.sunElevation = k.sun.elevation;
    v.light.sunAzimuth = k.sun.yaw;
    v.light.sunPitch = -std::max(k.sun.elevation, 1.0);
    v.light.sunYaw = k.sun.yaw + 180;
    v.light.kelvin = k.kelvin;
    v.light.lux = 10 * detail::clamp01(0.15 + 0.85 * k.direct / 0.9);
    v.light.skyIntensity = 0.25 + 0.75 * k.ambient;
    v.dimming = k.eclipse;
    // Hazes thicken Weather's fog and tint it.
    const double h = c.haziness;
    switch (c.haze)
    {
    case Haze::BlowingSand: v.extraFog = 0.35 * h, v.fogTint = {0.78, 0.62, 0.42}, v.fogTintAmount = 0.7 * h; break;
    case Haze::Spindrift: v.extraFog = 0.3 * h, v.fogTint = {0.92, 0.95, 1.0}, v.fogTintAmount = 0.6 * h; break;
    case Haze::SeaFog: v.extraFog = 0.15 * h, v.fogTint = {0.74, 0.8, 0.86}, v.fogTintAmount = 0.4 * h; break;
    case Haze::Haze: v.extraFog = 0.1 * h, v.fogTint = {0.86, 0.84, 0.78}, v.fogTintAmount = 0.3 * h; break;
    default: break;
    }
    // Keep the immediate route visible: cap how far Weather may thicken the fog.
    const double route = access.reducedMotion ? kCalmRouteMetres : kRouteMetres;
    v.fogLimit = kClearVisibilityMetres / route;
    v.visibilityMetres = kClearVisibilityMetres / std::min(fogMultiplier(v.preset, v.extraFog), v.fogLimit);
    v.cloudDrift = access.reducedMotion ? 0 : (2 + 14 * s.air.windSpeed);
    v.flash = access.reducedMotion ? 0 : 1;
    // Visual equivalents of the sounds that matter. Lightning shows as a cue when flashes are off.
    auto cue = [&](CueKind kind, double yaw, double strength) { v.cues.push_back({kind, yaw, detail::clamp01(strength)}); };
    const bool show = access.muted || access.reducedMotion;
    if (show)
    {
        if (c.thunder)
        {
            // Thunder rolls in from upwind, where the storm stands.
            cue(CueKind::Thunder, detail::wrapDegrees(s.air.windHeading + 180), s.air.rain);
            if (access.reducedMotion)
                cue(CueKind::Lightning, detail::wrapDegrees(s.air.windHeading + 180), 1);
        }
        if (c.gust)
            cue(CueKind::Gust, detail::wrapDegrees(s.air.windHeading + 180), s.air.windSpeed);
        if (c.fall == Fall::Hail)
            cue(CueKind::Hail, 0, 1);
        if (c.whiteout)
            cue(CueKind::Whiteout, 0, 1);
        if (raining(c.fall) && access.muted)
            cue(CueKind::RainOnTimber, 0, s.air.rain * 3);
        if (k.eclipse > 0.2)
            cue(CueKind::Eclipse, k.sun.yaw, k.eclipse);
    }
    return v;
}

// Trail visibility in the worst case for a preset, so tests can check every preset.
inline double worstVisibility(Preset p, double extraFog, const Access& access)
{
    const double route = access.reducedMotion ? kCalmRouteMetres : kRouteMetres;
    return kClearVisibilityMetres / std::min(fogMultiplier(p, extraFog), kClearVisibilityMetres / route);
}

// ---------------------------------------------------------------------------------------------
// Finding moments for tests and probes.

// The first step at or after the tracker's current one (searching `span` steps) whose record has
// precipitation of the wanted kind. -1 if none.
inline int findStep(Tracker& t, int from, int span, bool (*want)(const Record&))
{
    for (int step = from; step <= from + span; ++step)
    {
        if (t.step() < step) // Never rewind: earlier records stay in the history.
            t.advanceTo(step);
        if (const Record* r = t.history().find(step); r && want(*r))
            return step;
    }
    return -1;
}

struct Eclipse
{
    int step = -1;        // Step of the tracker world used for the sky (fraction may be up to 1).
    double fraction = 0;
    Anchor under;         // A place under the moon's shadow.
    double centreSeparation = 1e9; // Degrees, from the planet's centre.
};

// The best alignment of sun and moon seen from the planet's centre over `span` steps after the
// world, and the place directly beneath it.
inline Eclipse findEclipse(const planet::World& start, int span)
{
    planet::World w = start;
    Eclipse best;
    Orbit around; // The orbit at the best step, for the refinement.
    for (int i = 0; i < span; ++i)
    {
        const Orbit o = orbit(w);
        for (int k = 0; k < 64; ++k)
        {
            const double f = k / 64.0;
            const std::vector<V> at = positionsAt(o, f * kStepSeconds);
            const V s = (at[0] - at[1]).unit(), m = (at[2] - at[1]).unit();
            const double sep = detail::between(s, m) * kDeg;
            if (sep < best.centreSeparation)
            {
                best.centreSeparation = sep;
                best.step = o.step;
                best.fraction = f;
                best.under = planetground::surfaceOf(toBody(m, o.phase + f * o.rotation * 2 * kPi));
                around = o;
            }
        }
        w.tick();
    }
    // Refine the fraction around the best sample.
    if (best.step >= 0)
    {
        const Orbit& o = around;
        const double centre = best.fraction;
        for (int k = -64; k <= 64; ++k)
        {
            const double f = centre + k / 4096.0;
            if (f < 0 || f >= 1) // Stay within this step, so the result is always a valid clock.
                continue;
            const std::vector<V> at = positionsAt(o, f * kStepSeconds);
            const V s = (at[0] - at[1]).unit(), m = (at[2] - at[1]).unit();
            const double sep = detail::between(s, m) * kDeg;
            if (sep < best.centreSeparation)
            {
                best.centreSeparation = sep;
                best.fraction = f;
                best.under = planetground::surfaceOf(toBody(m, o.phase + f * o.rotation * 2 * kPi));
            }
        }
    }
    return best;
}

} // namespace localsky

GENFIELD_EXACT_END
