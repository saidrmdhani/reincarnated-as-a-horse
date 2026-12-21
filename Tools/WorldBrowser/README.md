# World browser

The field atlas as a playable, accessible world browser ([#44](https://github.com/fbal98/reincarnated-as-a-horse/issues/44)). Press Escape while riding and choose **WORLD BROWSER**: the host's world, its seed, age and generation progress, an orbit globe that zooms to a regional map and a trail close-up around your horse, data layers, local signs, and accessibility options. **RETURN TO RIDER** (or Escape) puts you back on your horse facing the way you were.

## Files

| File | Role |
| --- | --- |
| [`WorldBrowser.h`](../../Source/HorseGame/Features/WorldBrowser/WorldBrowser.h) | The engine-independent core: settings, budgeted session, save format, reaches and stale regions, layers, indicators, scales, options, palettes and captions. Plain C++20 on Planet's `World.h` and `PlanetGround.h`. |
| [`WorldBrowserActor.cpp`](../../Source/HorseGame/Features/WorldBrowser/WorldBrowserActor.cpp) | The Unreal adapter: the `WorldBrowser` feature, the replicated generation state, the request component, rider location, captions and the TrailMenu entry. |
| [`WorldBrowserWidgets.cpp`](../../Source/HorseGame/Features/WorldBrowser/WorldBrowserWidgets.cpp) | The browser page and the riding captions (Slate). They only paint what the feature holds. |
| [`WorldBrowserProbe.cpp`](../../Source/HorseGame/Features/WorldBrowser/WorldBrowserProbe.cpp) | Two riders on the GlobeEntry route on a real server. |
| [`WorldBrowserTests.cpp`](../../Source/HorseGame/Features/WorldBrowser/WorldBrowserTests.cpp) | Engine automation tests `HorseGame.WorldBrowser.*`. |
| `tests.cpp`, `main.cpp`, `review.sh` | Offline tests, the browser tool and the rendered page captures (`-WorldBrowserReview`, development builds only). |

## What a rider sees

- **World (F01).** Seed, depth and cell count, the world's age (five million years per geological epoch, then six orbital hours per step), a progress bar to the target step, the status (generating, paused, budget stop, resuming, complete), the save state, the simulation and save versions, and whether this copy matches the host's. Guests read "THE HOST SETS THE WORLD. JOINING NEVER CHANGES GENERATION." The host also gets a **GENERATION** row to pause and resume.
- **Scales (F02).** Orbit globe, regional map (4×) and trail close-up (12×), heading-up around one focus cell. Zooming keeps the selected cell centred and the rider's bearing pointing up; a small north arrow keeps the map readable. Your horse is a triangle. Click a land cell, or choose **FOLLOW MY REACH**, to select a reach: a gold line follows its outlet to the sea or a sink. Mouse wheel or the **SCALE** row zooms.
- **Layers (F03).** Coast, drainage, rainfall, temperature, daylight, life, biome and sky. **INSPECT** adds the technical layers, basin and plate, which are hidden by default. The inspector lists every visible layer at the selected cell in words.
- **Signs (F04).** Wind (arrow, turned to its direction on the map), tide (wave), cloud (circle), snow (star), flood (triangle) and crossing (square), each shown only where the model has data and it applies. Inspection lists the unsupported ones with the reason, such as "TIDE: NO SEA WITHIN REACH". The planet model doesn't forecast, so nothing is forecast.
- **Options (F05).** **CAPTIONS** show short captions for the signs under your horse while riding, at the bottom of the screen. **HIGH CONTRAST** switches the browser to black and white with a yellow accent and alternating light and dark categories, and gives captions an opaque backing and larger text. **SHAPE SIGNS** draws each sign's silhouette (off leaves a colour swatch). **REDUCED MOTION** cuts between scales instantly and is the same setting as the TrailMenu's REDUCED MOTION, so the riding camera follows it too. **FOLIAGE** (full, half, sparse) sets Unreal's foliage and grass density scalability.
- **No markers in the world.** Nothing is placed in the world; signs and the outlet appear only in the browser, and captions only when switched on.

## How it works

- **Generation.** The server owns the settings: `-PlanetSeed=73 -PlanetDepth=4 -PlanetStep=240`, parsed and clamped by GlobeEntry's own parser (depth 1 to 5, step 0 to 2000) so the browser always describes the ground riders stand on. It steps one simulation in whole steps for at most `-WorldBrowserFrameMs` (1.5 ms) per frame and never stops mid-step. Every 30 steps, on pause, on a budget stop and at completion it publishes the world digest at that step.
- **Digest.** PlanetGround's world digest plus every field the browser shows: air, rain, light, tide, water, ice, plants, herds, drainage, basins, bridges and the event count.
- **Clients** rebuild the same world from the replicated settings and step, under the same frame budget, stopping at each published step to compare digests. A mismatch logs `WorldBrowser desync` and the browser says "THIS COPY DIFFERS FROM THE HOST'S". Late joiners do the same from the current state.
- **Who changes what.** Pause, resume and a new world go through `UWorldBrowserRider::ServerRequest`. The server accepts them only from the listen server's own rider (the host). A dedicated server has no host; its settings come from its command line. A guest is refused with "ONLY THE HOST CHANGES THE WORLD. JOINING NEVER CHANGES GENERATION". A new world is also refused while GlobeEntry ground depends on the current one. Options are never replicated.
- **Save and budget stop.** With `-WorldBrowserPersist` the server writes `Saved/WorldBrowser/World.txt` (`-WorldBrowserSave=Name` changes the name) through a temporary file: format, simulation version, settings, completed step and digest. `-WorldBrowserBudgetMs=N` limits new stepping in this run, like `build/planet --ms`; generation then stops at a completed step, saves, and reports "BUDGET STOP AT STEP k. RESTART THE SERVER TO RESUME". Restarting with the same flags replays to the saved step (not counted against the budget), checks the digest there and continues. A save from another seed or depth, another simulation version or format, past the target, damaged, or whose digest doesn't match is refused with that reason, kept as `World.txt.refused`, and a new world starts. A missing save just starts fresh; a different target continues to the new target.
- **Reaches and stale regions.** A selected reach remembers the seed, depth, step, cell and a digest of its outlet path. If the world moves on and a quake or flood reroutes it, the browser rejects it, for example "STALE REGION: THE REACH FROM CELL 384 NOW FLOWS FROM 384 TO 1496 (CHANGED SINCE STEP 874)", and hides the old outlet. Selections from another seed or a later step are rejected too.
- **Locating the rider.** With GlobeEntry on the same seed, depth and step, the horse's chart position and camera yaw map to a planet cell and a bearing from north through GlobeEntry's own chart. Without it, the browser says the horse is in the arena and centres on PlanetGround's first place to ride; captions need GlobeEntry.

## Provider seam for sibling slices

Strata (#34), Watercourse (#35) and LocalSky (#40) are being built in parallel. Until they land, every layer and sign reads the planet snapshot directly. Each one can register a provider that replaces a default by id, keeping its place in the list:

```cpp
// worldbrowser::LayerProvider: id(), label(), technical(), sample(world, cell) -> {supported, value, category, text, paint}
// worldbrowser::IndicatorProvider: sign(), sample(world, cell) -> Indicator
if (auto* Browser = World.GetSubsystem<UWorldBrowserFeature>())
    Browser->RegisterLayer(std::make_shared<FStrataBiome>()); // id "biome" replaces the snapshot biome
```

| Default id | Reads today | Natural owner |
| --- | --- | --- |
| `biome` | Temperature, rain, plants, ice and height | Strata (#34), BiomeRecipes |
| `drainage`, sign `Crossing` | `Cell::area`, `down` and the bridge flag | Watercourse (#35) for channels, fords and banks |
| `sky`, signs `Cloud`, `Wind`, `Snow` | `Cell::air`, `rain`, `light`, `ice` and World::weather's wind rule | LocalSky (#40) |

A provider returns `supported = false` with a reason when it has no data, and the browser and captions leave it out. An indicator with `horizonSteps > 0` is a forecast and is shown only if its provider marks it supported.

## In the game

```sh
./Tools/server.sh run -PastureFeatures=GroundStreaming,GlobeEntry,WorldBrowser
./Tools/server.sh join 127.0.0.1:7777 -PastureFeatures=GroundStreaming,GlobeEntry,WorldBrowser
```

Press Escape, choose **WORLD BROWSER**. The browser also works on Entry alone (`-PastureFeatures=WorldBrowser`), centred on the first place to ride. The feature is opt-in; without the flag the TrailMenu, GlobeEntry and every other mode are unchanged.

To see a budget stop and a resume on a server:

```sh
./Tools/server.sh run -PastureFeatures=WorldBrowser -WorldBrowserPersist -WorldBrowserBudgetMs=80 -PlanetStep=600
# Logs "WorldBrowser budget stop at step k". Stop it and run the same command again:
# the browser shows "RESUMING: REPLAYING TO STEP k", then "RESUMED THE SAVE AT STEP k".
```

## Commands

```sh
./Tools/WorldBrowser/build.sh                                       # offline tests and the browser tool
build/world-browser build/wb.txt --until 240 --ms 40                # budget stop, writes the save
build/world-browser build/wb.txt --until 240 --cell 1479            # resume, finish, read cell 1479
build/world-browser build/wb.txt --until 240 --cell 1479 --inspect  # with basin and plate
build/world-browser build/wb.txt --seed 74 --until 240              # refuses the seed-73 save, starts fresh

./Tools/test-unit.sh HorseGame.WorldBrowser
./Tools/test-server.sh GroundStreaming GlobeEntry WorldBrowser WorldBrowserProbe
./Tools/test-server.sh --listen GroundStreaming GlobeEntry WorldBrowser WorldBrowserProbe
./Tools/WorldBrowser/review.sh   # rendered: captures the globe, regional map, trail close-up with inspection, high contrast and captions
./Tools/verify.sh --slice HorseGame.WorldBrowser --probe "GroundStreaming GlobeEntry WorldBrowser WorldBrowserProbe" --no-perf
```

## Tests

Offline (`tests.cpp`):

- **Budget and resume.** A run stopped after 47 steps, saved and resumed reaches the same digest as an uninterrupted run. A clock budget stops at a completed step, equal to stepping exactly that far. Paused sessions take no steps. A save with a forged digest is refused at its step.
- **Incompatible saves.** Garbage, another format, another simulation version, another seed, another depth, past the target, a bad digest and a truncated file are each refused with their own reason. A raised target is accepted.
- **Stale region.** On seed 73, depth 4, the reach from cell 384 selected at step 874 reaches the sea; after the quake at step 875 it is rejected naming cell 1496 and step 874. Reselecting is accepted. Other seeds, future steps, sea and missing cells are refused.
- **Outlets.** Every land cell's outlet ends at the sea or a sink without loops.
- **Layers.** All ten exist; basin and plate are hidden until inspection; climate layers claim no data during the geological epochs; every layer reads every cell; a sibling's provider replaces the default in place.
- **Indicators.** No tide inland, snow only on cold ice, wind matches World::weather's direction, crossing only with a bridge, flood with standing water, nothing supported before the climate exists, no default forecasts, an unsupported forecast is never shown, and the six shapes are distinct.
- **Scales.** At every scale the focus is the centre and the rider's heading points up; zooming keeps the focus and bearing; closing returns the rider's exact yaw.
- **Accessibility.** Normal text contrast is at least 4.5:1 and high contrast at least 7:1 for text, accent, secondary text and every sign; high contrast ramps and categories separate more; captions on a white sky reach 7:1 only with high contrast; reduced motion jumps the zoom while normal motion eases; options round-trip.
- **Authority.** Guests are refused every request; the host may pause and resume but not replace the world under riders; bad settings are refused.

Engine (`HorseGame.WorldBrowser.*`): command-line parsing, replicated properties, guest refusal through the actor, and the core (quake, resume, palette) under the engine's compiler settings.

Probe (`WorldBrowserProbe`, dedicated server, two clients on the GlobeEntry route): each client matches the server's digest at the target step; asks to replace and to pause the generation and is refused with the reason while the seed, generation and pause stay unchanged; rides with captions off (none) and then on with high contrast and reduced motion (a wind caption, 7:1 over a bright sky); opens the browser, finds technical layers hidden, selects its reach and follows the outlet, reads biome and sky there, zooms with focus and bearing kept and no animation, sees normal motion ease, has its camera turned while browsing and returns at its original yaw. With `--listen` the host rides the same route; its own pause and resume are accepted while the guest's requests are refused.

Both probe failures were checked by breaking the code on purpose: letting guests through `authorize` fails with "the server accepted 1 generation change(s) from a joining client", and skipping the yaw restore fails with "returned at yaw 90.000 instead of 0.000".

## Limits

- **Resume replays.** The save holds the step and digest, not the full planet state, so resuming replays from step 0 (about 0.5 ms a step at depth 4) before continuing. Standalone Planet checkpoints are a separate format.
- **One generation per field.** The browser simulates its own copy alongside GlobeEntry's snapshot; both use the same settings. Changing the host's world is refused while GlobeEntry ground depends on it.
- **Resolution.** The map draws one square per simulation cell (2,562 at depth 4, about 2.8 km apart on GlobeEntry's planet), so the trail close-up shows a handful of cells, not the streamed ground.
- **Foliage** sets `foliage.DensityScale` and `grass.DensityScale`. The procedural cover slices (MeadowCover, WoodlandCover) don't read them yet.
- **Captions** cover the six signs under the horse. Horse calls and other sounds aren't captioned yet.
- **Rendered 80 FPS check:** pending the coordinator's batched run. Generation costs up to 1.5 ms a frame on the server and each client until it completes, then nothing; the browser and captions draw only when open or enabled.
