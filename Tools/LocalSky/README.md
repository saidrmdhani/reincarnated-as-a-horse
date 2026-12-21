# Local sky

The sky and weather where the rider stands, read from the planet simulation (living surface session 05, [#40](https://github.com/fbal98/reincarnated-as-a-horse/issues/40)). An opt-in slice (`-PastureFeatures=LocalSky`) that steps a private copy of the [PlanetGround](../PlanetGround/README.md) snapshot. It then drives the existing [Weather](../../Source/HorseGame/Features/Weather) director and [MeadowVista](../MeadowVista/README.md)'s afternoon light, so neither slice is rebuilt.

## In the game

- **Sun and moon.** The sun and moon stand where the simulation puts them for this latitude and hour. The sun rises in the east and the day length follows the season. Near the poles the sun can stay up all day, or stay down. The moon shows its phase as a faceted disc lit from the sun's side. Four nearby planets appear as small discs at night, and stars turn with the planet. Stars fade under cloud.
- **Eclipses.** An eclipse happens only under the moon's shadow. The sun dims, the ambient light drops and a corona shows at totality. Elsewhere at the same moment the light is unchanged.
- **Clouds.** Low-poly puffs sit on a ring around the horizon:
  - fair-weather puffs
  - low stratus
  - layered banks
  - thunderheads that tower on the upwind side

  The ring drifts with the wind.
- **Air.** The sky shows haze, valley mist, sea fog, blowing sand or spindrift through Weather's fog and a tint. The fog never closes in past the route distance (below).
- **Falling weather.** Weather's existing precipitation and shelter logic show the precipitation, so nothing falls indoors. The kinds of falling weather are:
  - Rain: drizzle, rain shafts, downpours and hail.
  - Snow: flakes, flurries and blizzards.
- **Ground.** Each step the slice works out how wet the ground is, and the puddles, mud, water stains, damp bark, snow cover and grass colour. Values blend between steps. Grass colour moves at most 4% per six-hour step, so a meadow never turns straw-coloured in one step.
- **Prints.** Prints belong to an epoch. A thaw, or soft mud drying out, starts a new epoch, so old prints never return when snow falls or the ground softens again.
- **Cues.** Thunder, lightning, gusts, hail, whiteout, rain on timber and eclipses. The sound itself is still Weather's. When sound is muted or `localsky.Cues 1`, each cue is also named on screen with its direction, such as "Thunder ahead".
- **Reduced motion.** Riding's reduced-motion setting turns off lightning flashes and cloud drift, and calms the fog so the route stays clear.
- **Quality.** `localsky.Quality 0..3` sets the number of stars, cloud puffs and moon facets. The default (-1) follows `sg.EffectsQuality`. The weather, sun and wind are the same at every quality.
- **Review preset.** `horse.LocalSky review` turns Weather clear and hands the sun back to the level. Where MeadowLight owns the sun, it gets MeadowReview's fixed light: 16:00 and wind at 35°. The clock and history stay as they were. `horse.LocalSky physical` brings the local sky back.

## Commands

```bash
./Tools/LocalSky/build.sh                               # offline tests and the readout tool
build/local-sky sample --to 283 --fraction 0.5          # sky, air, conditions and ground at one moment
build/local-sky history --to 260                        # one line per step and the history digest
build/local-sky find storm                              # the next storm (rain|storm|snow|thaw|eclipse)
build/local-sky find eclipse                            # the next eclipse and the place under it

./Tools/test-server.sh LocalSky LocalSkyProbe           # two clients: clock, refusal, rain, review
./Tools/LocalSky/test-session.sh                        # host, two clients and a late joiner in rain
START=eclipse ./Tools/LocalSky/test-session.sh          # the same, starting under an eclipse
./Tools/verify.sh --slice HorseGame.LocalSky --probe "LocalSky LocalSkyProbe" --no-perf
```

Try it in the editor or a session. These are the launch options:

```text
-PastureFeatures=LocalSky
-PlanetSeed=73 -PlanetDepth=4 -PlanetStep=240           # the snapshot, as PlanetGround
-PlanetAnchor=face,u,v                                  # default: PlanetGround's temperate site
-LocalSkyStart=<step|rain|storm|snow|eclipse>           # where the clock starts
-LocalSkyFraction=0.25 -LocalSkyStepSeconds=150         # 150 s per six-hour step: a ten-minute day; 0 holds
-LocalSkyReview                                         # start in the review preset
```

With `-LocalSkyStart=eclipse` and no anchor, the place moves under the shadow.

The console command `horse.LocalSky` takes:

- `<step> [fraction]`
- `rain`, `storm`, `snow` or `eclipse`: the next rain shafts, downpour or hail (not the site's background drizzle), storm, snowfall or eclipse. Riders may jump once every 3 s.
- `review` or `physical`
- `run <seconds>` or `hold`
- `readout`

The server acts on it directly. A client asks the server, which checks the request.

## How it fits together

- **Core** ([`LocalSky.h`](../../Source/HorseGame/Features/LocalSky/LocalSky.h)). Plain C++20 with `genfield::dm` maths and no Unreal.
  - `sky` places the sun, moon, planets and stars from the orbit at a place and a fraction of a step.
  - `air` reads temperature, rain, humidity, cloud, wind, snow and storm from the cells around the place.
  - `classify` turns these into cloud, haze, falling weather and a Weather preset.
  - `advance` steps the ground.
  - `present` makes a `View` for one viewer: preset, light, fog limit, cues and detail. A `View` never feeds back into the state.
- **Clock and state** (`ALocalSkyState`). The server owns the clock: a base step and fraction, real seconds per step, the review flag and a serial.
  - Clients rebuild the snapshot in the background and step their own tracker, so the clock is all that replicates.
  - For each serial the server publishes a state digest and a history digest. Each client compares its own and logs `LocalSky desync` on a mismatch.
  - A late joiner receives the clock and rebuilds the same history.
  - Requests are refused, and counted in `Refusals`, if they would go back before the snapshot, go more than 600 steps ahead, run faster than one step per second, jump within 3 s of a rider's last jump, or are malformed.
  - A running clock stops at 600 steps past the snapshot.
- **Weather.** The server sets Weather's replicated preset from the classified conditions. It settles straight into the preset at the start and when the clock is set or jumps. Otherwise it blends, including on review and hold. On each rendered peer, `Weather::SetSkyInputs` gives the climate director the following, and Weather's own model does the rest:
  - the sun and moon directions
  - the moonlight
  - eclipse dimming
  - the wind heading
  - extra fog with a tint
  - a fog limit
  - a scale for the lightning flash
- **MeadowVista.** Where Weather's director is not running, `AMeadowLight::SetPreset` receives the physical sun in place of the fixed afternoon, or MeadowReview's light in review. Where the director runs, it alone moves the sun, so the two never fight over it.
- **Dome** (`ALocalSkyDome`). Built only on rendered peers. It holds the stars, moon and planets, the corona, the cloud ring and the cue overlay.

## Query weather at a place

For siblings such as the alpine pass and ice history (#41) and storm damage (#43). All of it is read-only. A `Tracker` copies the snapshot, so any number can share one.

```cpp
#include "Features/LocalSky/LocalSky.h"

const planetground::Snapshot Snap = planetground::simulate(73, 4, 240);
const planetground::Anchor At = planetground::temperate(Snap);

localsky::Tracker T(*Snap.world, At);               // step 240
T.advanceTo(400);                                     // step forward; an earlier target replays from 240
const localsky::History& H = T.history();             // one Record per step: air, conditions, surface
const localsky::Record* R = H.find(320);              // temperature, rain, wind, snow cover, wet, tracks...
const localsky::Summary S = localsky::summarize(H, 300, 400);
// S.minTemperature, S.maxTemperature, S.meanTemperature, S.totalRain, S.totalSnowfall,
// S.maxWind, S.maxSnowCover, S.freezeThaw, S.thaws, S.stormSteps

localsky::State Now;
if (T.stateAt(320, 0.5, Now)) { /* Now.sky, Now.air, Now.conditions, Now.surface at 320 + ½ */ }

const bool Kept = localsky::showsPrint(R->surface, PrintEpoch);  // a print made in an older snow epoch never shows
const int Storm = localsky::findStep(T, 241, 200, [](const localsky::Record& r) { return r.conditions.thunder; });
const localsky::History Alone = localsky::history(*Snap.world, At, 300);  // one-shot
```

- **Prints.** `showsPrint(surface, epoch)` is true while the ground still holds a print stamped in `epoch`. `Surface::thaws` counts the times the snow cover has gone.
- **Determinism.** The same snapshot, place and step always give the same record and `History::digest`, however the tracker got there: step by step, in one jump, rewound, or from far ahead.
- **In the game.** `ALocalSkyState::GetHistory()`, `Place()` and `StateNow()` return the same data for the rider's place.

## Calibration (seed 73, depth 4, step 240)

- **Temperate site.** Face 2 at (−0.618, −0.720), latitude 46.5°, solar declination 20°. It drizzles almost every step. Storms come at steps 283 (hail), 314 and 348.
- **First eclipse.** Step 325 + 0.60, under face 3 at (0.472, −0.471). The sun is 92% covered (annular). About 7° away it is 42% covered.
- **Cold site.** Face 2 at (−0.455, −0.444) snows and thaws within 200 steps.
- **Precipitation.** Judged against the site's own climate (`meanRain`), so the steady drizzle of the temperate site reads as drizzle and only its spikes as rain or storm.

## Limits

- **Precipitation look.** Precipitation density and type are Weather's existing effect. Hail, blowing sand and the different rain types are classified and cued, but they have no particles of their own yet.
- **Ground effects.** Grass colour, wetness, puddles, mud, stains and damp bark are data in `Surface`; nothing in the engine draws them yet. Plant tint belongs to the biome slices (#64, #66) through `grassDry`. Hoof prints and ruts are data only, with no decals.
- **Moon size.** The moon disc is drawn 2.5 times its true size so its phase reads at a gallop. During an eclipse it is drawn at true size.
- **Indoors.** Precipitation indoors is suppressed only by Weather's shelter logic.
- **Anchor.** Without `-PlanetAnchor` the anchor is PlanetGround's temperate site. A session that moves the arena elsewhere must pass the same anchor to both slices.
- **Cloud and corona opacity.** These use `M_SimpleUnlitTranslucent`, and its opacity is assumed to follow the alpha of its Color parameter.
- **Performance.** Not measured yet. The dome is built only for rendered peers and rebuilds the moon only when its phase or segment count changes.
