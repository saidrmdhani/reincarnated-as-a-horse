# Art pass production log — "The ride after the rain"

Persistent record for the studio art pass (brief: `/home/bbq/Documents/Horse-Studio-Art-Pass.md`).
Worktree `/home/bbq/projects/horse-artpass`, branch `art/ride-after-rain`, based on `04085f6`.
Update this file at the end of every working block so the work survives compaction.

## Baseline (04085f6)

- Renderer (engine defaults, no project overrides): no dynamic GI (`r.DynamicGlobalIlluminationMethod=0`),
  SSR reflections, cascaded shadow maps (VSM off), no mesh distance fields, TSR, Epic scalability.
- Pine Valley surfaces are vertex-painted. Ambient is faked with an emissive "FILL" term in every
  material (`Tools/PineValley/import_scene.py`).
- Capture: `ValidationCaptures/Local/base/04085f6-start.png` (PinePostcard, start of trail, 1080p).
- Perf, PineTrail, RailFixture+RailJumpProbe, 1920x1080 offscreen, RTX 5060 8 GB, 10 cores:
  avg 144.6 FPS, worst 80-frame window 1682 ms (FAIL). GPU 3.75 ms steady. The failure is render-thread
  time during the first 15 s while the machine had load ~18 from other agents' probes. Re-measure on a
  quiet machine before blaming content.

### Three most distracting things in the baseline frame

1. The stream reads as grey cloth: flat stripes of the Current mesh, no depth, no light response.
2. Uncontrolled saturation: acid yellow-green grass and an orange trail flatten the depth; the sky is a
   washed white with no shape, so the warm sun has nothing to play against.
3. Confetti: trail pebbles and falling leaves are uniformly bright flecks that read as noise at play size.

## Plan (phases)

- A. Light and materials in Pine Valley (shared shading library, renderer evaluation, water).
- B. Weather: replicated intent, local climate, sky/light/fog response, rain, snow, wetness, puddles.
- C. Horses: coat shading, wet/mud/snow/dust masks anchored to the body, drying.
- D. Ground: hoofprints, surface-dependent spray, flattened grass.
- E. Audio: synthesized surface hoofbeats and ambient beds.
- F. Snow ridge and thaw. G. Extend to Meadow and generated biomes.

## Status

(see bottom of file, newest first)

### 2026-12-21 block 1 (done, observed in captures)

- Renderer decision: keep no-Lumen + CSM. Lumen SW GI + VSM test (`ValidationCaptures/Local/lumen-tour`)
  barely changed the frame because ambient is a stylized fill, and VSM softened the crisp diorama shadows.
  Added screen-space contact shadows on the sun instead (cheap grounding).
- Weather slice (`Source/HorseGame/Features/Weather`): replicated cue (from/to preset, start, blend, hour,
  day length), deterministic local air + ground model (`WeatherModel`), `UClimateDirector` (Climate MPC,
  sun/sky/fog/grade, cloud-shade light function, overcast dome, rain/snow lattice), `UHorseWeathering`
  (real hoof plants from Naqeeb hoof bones, prints, coat state -> custom primitive data), `USoundscape`.
  Controls: server `-Weather=Rain [-WeatherBlend=40] [-WeatherCycle] [-Hour=17.5 -DayLength=900]`, console
  `horse.Weather <Preset> [Blend]`, `horse.Hour`, `horse.WeatherDebug 0-4`.
- Shared surface shading `Tools/Weather/shading.py` (families via UV1, drainage/contact via UV2, grain via
  UV0): wet darkening, puddles in hollows with rain rings and SSR, snow by slope/altitude/drift, frosted
  pine undersides, moss on stone seams, wet band at the stream waterline, debug views.
- Pine Valley rebuilt on it (`Tools/Weather/rebuild-valley.sh` regenerates everything: Blender -> FBX ->
  weather assets -> coat materials -> valley). Stream: flow-aligned ripples faster mid-channel, caustics,
  rain rings, wading wakes from Hoof0-3. Breeze: travelling gust fronts, crowns lag grass, snow buries tufts.
- Gotcha: Unreal's FBX import flips V. Generators store 1-V for data channels.
- Gotcha: `PreSkinnedPosition` is vertex-only (use a VertexInterpolator); `line` is an HLSL keyword.
- Gotcha: commandlets crash on exit or occasionally at start; rebuild script retries and judges logs.

Perf: not yet re-measured — another agent's rendered client (/tmp/horse-pr74 on :19687) and load ~22
blocked a clean run. `Tools/perf-check.sh` now accepts SERVER_ARGS/CLIENT_ARGS (shared file, own commit).

### 2026-12-21 block 2 (done, observed)

- Review harness: `-PineShots` (riding camera on the bridge + 7 fixed views), `-PineTimelapse` (1 fps x 80),
  `-PineStream` now finds an open lane between the bank boulders (it was stuck at the bridge corner).
- Water: grazing-angle normals flattened (reflections were dipping below the horizon into dark streaks),
  far ripples fade, fresnel opacity, flow strips moved under the surface, sky light lower hemisphere lit.
- Life: chimney smoke drifting with the wind; storms lower the snow line on the ridges; wake rings drift
  downstream; mud flecks / powder / dust / splashes follow real hoof plants.
- Audio: synthesized (Tools/Weather/sounds.py) — hoofbeats x6 surfaces x3 takes, wind/rain/creek loops,
  thunder. NOT listened to by a human yet; only checked by RMS envelopes.
- Director adopts sun/sky/fog values other features write (MeadowLight spawns/positions its own sun late)
  and blends its grade to zero in fair weather.
- Perf (quiet-ish machine, PineTrail, 1080p, RTX 5060, rendered + headless peer): Storm PASS 111 FPS worst
  80-frame window; Clear PASS 102.7 FPS; baseline 04085f6 Clear PASS 147 FPS. GPU ~4.05 ms vs 3.73 ms.
- Motion evidence: `ValidationCaptures/Local/lapse-storm.mp4` (storm arriving over 55 s while riding).

### Open / next (honest list)

- Four-horse storm stress (`Tools/Weather/perf-stress.sh`) — needs a quiet GPU; first attempt never joined.
- Night: coats fixed; re-check exposure at -Hour=23 and dusk -Hour=18.5.
- Snow: pines read frosted from the saddle; verify thaw (Snow -> Clear) visually and the dark/pale horse
  pair against the ridge.
- Not done: wet-coat sheen tuning per coat, eye highlights/eyelids/breathing/ear motion (animation work),
  butterflies/fireflies/pollen, rain-free shelter under roofs, eaves drips, gust-driven leaf detachment,
  flattened-grass trails that persist, terrain relief in Pine Valley (floor is flat), seasonal palettes,
  MeadowReview/other biomes visually reviewed (they reuse Paint/Breeze so they inherit the weather surfaces).
