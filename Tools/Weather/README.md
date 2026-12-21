# Weather

Shared weather for every map: the server replicates only intent, and each rendered client rebuilds the sky, wind, wet ground, puddles, snow, rain, coats, hoofprints and sound from it. Clear weather at a level's own hour leaves its authored light untouched.

## Try it

```sh
MAP=/Game/Features/PineValley/PineTrail ./Tools/server.sh run -Weather=Storm -WeatherBlend=60
./Tools/server.sh join
```

- **Server flags.** `-Weather=<Preset>` starts settled in a preset, or turns toward it over `-WeatherBlend=<seconds>`. `-WeatherCycle` wanders through build-up, rain, storm, clearing, drying and mist on its own. `-Hour=17.5 -DayLength=900` moves the sun (negative keeps the level's sun).
- **Console on any peer.** `horse.Weather <Preset> [BlendSeconds]` and `horse.Hour <Hour> [SecondsPerDay]` ask the server. `horse.WeatherDebug 1-4` shows surface families, wet (red) and puddles (green), snow, or shelter/drainage/contact.
- **Presets.** Clear, Cloudy, Overcast, Drizzle, Rain, Storm, Mist, After (post-rain sun), Snow, Blizzard.

## How it fits together

| Part | Where | What it does |
| --- | --- | --- |
| Rules | `Source/HorseGame/Features/Weather/WeatherModel.*` | Pure, tested. Channels move in order (wind and cloud before rain; rain stops before cloud breaks). Ground wetness, puddles, snow and drips integrate with their own rates and are rebuilt from the cue for late joiners. |
| State | `WeatherState.*` | `AWeatherState` replicates `FWeatherCue` (from, to, start, blend, hour, day length). `UWeatherRemote` carries console requests to the server. |
| Director | `ClimateDirector.*` | Writes `/Game/Features/Weather/Climate`, scales the level's sun, sky light, fog and grade, puts drifting cloud shade on the sun (light function), fades in the overcast dome and moves the rain and snow lattice with the eye. Under cloud it greys a level's tinted sky and removes the sun's glow from the fog, and snowfall gets a brighter, cleaner white grade. |
| Horses and ground | `HorseWeathering.*` | Watches the real hoof bones of every horse. Leaves dust, mud or snow prints that fade by themselves, and writes legs wet, body wet, mud, dust and snow into each horse's custom primitive data (slots 0-4). Levels describe their ground with `Weather::SetSurfaceClassifier`. |
| Sound | `Soundscape.*` | Hoofbeats per surface and speed, wind and rain beds, thunder after each flash, `AddWater` for creeks. |

Nothing per-drop, per-blade or per-print replicates. Every peer derives the same weather from the cue and server time, and each horse's coat from what it already sees.

## Materials

`shading.py` is the shared surface library. Call `surface(mat)` from an Unreal Python generator to get a vertex-painted, lit surface whose families respond differently to water and snow. Meshes describe themselves through UV channels written by their Blender generator (see the module docstring). Remember that Unreal's FBX import flips V, so store `1 - v` for data channels.

`motion.py` builds the two motion materials every map shares. **Breeze** bends grass, flowers and tree crowns with the Climate wind, measuring height from each instance's pivot so hills behave like the valley floor, and parts low grass around up to four horses and along their wakes (Pine Valley's `Weather` collection: `Hoof0-3` at the feet, `Trail0-3` at a wake end that trails each horse and catches up about a second after it stops; `MeadowCoverArt::FHoofWakes` writes both). **CloudShade** drifts cloud shadows from the Climate wind clock, which starts from server time so every peer sees the same shadows. A level that wants shadows crossing a clear sky calls `Weather::SetFairShade(World, Amount)` on its rendering peers (written to `Debug.y`); the Paddock uses 0.36.

`coats.py` inserts the weather wear node into `BayPigment` and the wardrobe `Coat` without touching their parameters.

## Rebuild

With the editor closed, from the project root:

```sh
Tools/Weather/rebuild-valley.sh          # Blender, sounds, weather assets, coats, Pine Valley
SKIP_BLENDER=1 Tools/Weather/rebuild-valley.sh   # materials only
Tools/Weather/rebuild-motion.sh          # only Breeze and CloudShade, in place
```

## Check

```sh
./Tools/test-unit.sh HorseGame.Weather
MAP=/Game/Features/PineValley/PineTrail SERVER_ARGS=-Weather=Storm ./Tools/perf-check.sh
```

Join with `-PastureFeatures=PinePostcard -PineShots` for the art-review views (riding camera on the bridge, bridge from the bank, stream at water level, meadow, darkest pines, the valley from above, the cabin bend and toward the sun).

The production record and the list of unfinished work live in [PRODUCTION.md](PRODUCTION.md).

### Sound bank

Run `uv run --with scipy python Tools/Weather/sounds.py` to render the 29 WAVs under
`build/Weather/Sounds` before running the Weather asset build. Each ground material
has three takes. Stereo wind and riding rush, rain and creek have equal-power loop joins. Thunder and
hoof impacts decay to silence. The horse voice previews live in `Tools/Neigh`.

The [recording manifest](recordings.json) lists the CC0 Freesound files, source
pages and recordists. The editor script uses the high quality MP3 previews and
requires curl and FFmpeg. It also writes the five 22.05 kHz mono signed 16-bit
little-endian clips in `Content/Features/Neigh`. The game reads them locally.
Trail uses a horse walking through brush, stone uses pavement, and snow layers
a recorded footstep in snow over a horse trotting on grass. [Ride audio](ride_audio.py) layers grass rustle, grit, plank resonance and splashes
into individual contacts. The horse bones still time each hit. The listener's speed
drives rushing air and breathing. A sustained run followed by slowing triggers one
recovery snort. Three bird phrases play from different directions during quiet daylight.

Run the Unreal Python commandlet on `Tools/Weather/import_audio.py` to import just
the WAVs in the build folder. Keep unchanged sounds outside that folder for partial imports.
