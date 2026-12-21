# Globe entry

The first rideable region on the planet ([#27](https://github.com/fbal98/reincarnated-as-a-horse/issues/27)). The server picks a temperate watershed on a cube-face edge. Up to four riders enter on dry, flat ground and can follow a continuous route that streams [planet ground](../PlanetGround/README.md) tiles through [ground streaming](../GroundStreaming/README.md), under distant ridges sampled from the same planet.

## Files

| File | Role |
| --- | --- |
| [`GlobeEntry.h`](../../Source/HorseGame/Features/GlobeEntry/GlobeEntry.h) | The engine-independent core: region choice, chart, starts, route checks, streaming settings and the far field. Plain C++20 on `PlanetGround.h` and `GroundStreaming.h`. |
| [`GlobeEntryActor.cpp`](../../Source/HorseGame/Features/GlobeEntry/GlobeEntryActor.cpp) | The Unreal adapter: the `GlobeEntry` feature, the replicated region, start placement, the far-field mesh and the readout. |
| [`GlobeEntryProbe.cpp`](../../Source/HorseGame/Features/GlobeEntry/GlobeEntryProbe.cpp) | Two riders enter and ride across the face edge and back on a real server. |
| [`GlobeEntryTests.cpp`](../../Source/HorseGame/Features/GlobeEntry/GlobeEntryTests.cpp) | Engine automation tests `HorseGame.GlobeEntry.*`. |
| `tests.cpp`, `main.cpp` | Offline tests and the region tool. |

## How it works

- **Planet.** A small planet: 40 km radius and relief scaled by 0.25. At depth 4 its simulation cells are about 2.8 km apart, so the ridges of neighbouring cells stand on the horizon. `-GlobeRadiusKm` and `-GlobeRelief` change these.
- **Region.**
  - A candidate is a land cell between 20 and 1,500 m and 6 to 18 °C that drains to the sea (`down ≥ 0`) and has at least one upstream cell (`area ≥ 2`): a watershed.
  - Candidates are scored on rain, upstream area, temperature and height, and need an edge within ¾ of a cell spacing.
  - The region's centre is the point of that cube-face edge nearest the cell, at least 30% of the edge's half-length from a corner.
  - Candidates are tried in score order, ties to the lower index, until one has four flat starts and a dry, walkable route.
  - The choice is a pure function of the snapshot and settings. The server replicates only the cell and edge, and each client rebuilds the region from them.
- **Chart.** A gnomonic tangent plane at the centre. World (x, y) in cm is the direction `normalize(centre + (x · east + y · south) / R)`.
  - Gnomonic projection maps great circles to straight lines, and a cube-face edge is a great circle, so the edge is exactly the line x = 0. Tiles with x < 0 sample face a, and tiles with x ≥ 0 sample face b.
  - +X points from face a into face b, and +Y is south, so the map is not mirrored in Unreal.
  - Within a few km the chart stretches distances by less than 1%. It doesn't drop the far ground for the planet's curvature.
- **Height.** World Z = `lift + planet height − datum`. The planet height is `planetground::Ground`'s (elevation · 100 · reliefScale + fine relief) on the face that owns the direction. The datum is that height at the centre, and the lift (50 m) keeps all of it above the Entry arena's floor and walls.
  - Height depends only on the direction, so it is continuous across the face edge, and so are its normals.
- **Tiles.** The chart's own lattice: 10 m tiles of 50 cm cells, with the origin at the centre. GroundStreaming builds, keeps and evicts them unchanged. Placement ids use chart cells and a field seed salted by the seed, cell and edge, so they're stable for a region at any step.
- **Starts.** Four horses stand in two rows, in lanes 2 m either side of the track. The region searches back from 60 m before the edge in 5 m steps for rows with dry, flat footing and a walkable connection to the route. Each start must be 2 m or more above the sea, with less than 30 cm of relief within 2 m and a gentle centre.
- **Route.** A pale track along y = 0 from the starts, across the edge to 60 m onto face b. Every 50 cm on the track and both lanes is dry and walkable (normal z ≥ 0.8).
- **Far field.** A disc of 35 rings (out to 12 km, 48 bearings) around the viewer.
  - It samples the planet without fine relief, sunk 80 cm plus 0.4% of the distance, so streamed tiles always cover it.
  - Its ridges are the simulation's own cells, so riding towards one reaches that ground.
  - Colours come from the planet's weights and fade towards a blue-grey haze from 2 km.
  - Clients rebuild it on a background task when their horse moves 150 m from its centre.

## In the game

```sh
./Tools/server.sh run -PastureFeatures=GroundStreaming,GlobeEntry
./Tools/server.sh join 127.0.0.1:7777 -PastureFeatures=GroundStreaming,GlobeEntry
```

- **Opt-in.** The feature does nothing without the flag. Entry, Pine Valley, the Planet globe (`-PastureFeatures=Planet`) and the streaming course (`GroundStreaming` alone) are unchanged.
- **Streaming.** GlobeEntry hands GroundStreaming its field through `UGroundStreamingFeature::SetSource`, a small shared hook. The actor then streams planet ground, unbounded, instead of the course, with the course's budget and 30 resident tiles. Tile collision, blockers, the apply budget, detail levels and saved edits are GroundStreaming's own.
- **Server flags:** `-PlanetSeed=73 -PlanetDepth=4 -PlanetStep=240` (shared with PlanetGround), `-GlobeRadiusKm=40`, `-GlobeRelief=0.25` and `-GlobeRegion=cell,edge` to force a region. A forced region that fails its checks falls back to the chosen one.
- **Ford variant.** Add `-GlobeFord` on the server. The ford lies where the pale east–west trail meets the cube-face edge. The river follows the watershed's north or south drainage along the edge. The pale high trail forks from both banks and meets again upstream of the spring. The server also accepts `-StreamClosed` and `-StreamFlood=0..35`. Water above the wading limit closes the ford. Use `-StreamFordShift=-400..400` to move the ford along the channel. The approach bends back toward the main trail on both sides. Clients receive the crossing settings and validate a digest of the carved terrain and water before streaming.
- **Replication.** The server simulates at startup and replicates the settings, cell, edge and the digests of its world and region once (`COND_InitialOnly`). Clients simulate on a background task (about 250 ms) and install the region only if both digests match. On a mismatch a client logs `GlobeEntry desync`, its ground never streams and its horse stays in the arena.
- **Entry.** Horses wait in the Entry arena while the server reserves a vacant regional start. The server moves the horse once it has collision there, the owning client acknowledges that reservation, and the space is clear of other horses. Blocked or expired reservations are retried, and a disconnected rider's slot becomes available again. Riders beyond the four regional slots stay in the Entry arena until a slot opens.
- **Readout.** `GlobeEntry.Readout [X Y]` logs the region (seed, step, cell, edge) and, under your horse, the face, u, v, simulation cell, its downstream cell, elevation, climate, the streamed tile with its detail level and collision, and the field's height and weights.
- **Logs:** `GlobeEntry snapshot … world … region …`, `GlobeEntry region: …` with the starts, `GlobeEntry: … takes start …`, and `GlobeEntry far field around …`.

## Commands

```sh
./Tools/GlobeEntry/build.sh                         # offline tests and the region tool
build/globe-entry                                   # region, starts and a route readout every 10 m
build/globe-entry --seed 75 --step 300
build/globe-entry obj build/globe-entry.obj         # route tiles plus far field, metres, vertex colours

./Tools/test-unit.sh HorseGame.GlobeEntry
./Tools/test-server.sh GroundStreaming GlobeEntry GlobeEntryProbe

# Regional ford: one rider wades both ways; one wades out and takes the high trail back.
EXTRA_ARGS="-GlobeFord -GroundNoSave" ./Tools/test-server.sh GroundStreaming GlobeEntry StreamFordProbe
# Flooded ford: both riders cross on the high trail in both directions, with zero wades.
EXTRA_ARGS="-GlobeFord -StreamClosed -StreamFlood=35 -GroundNoSave" ./Tools/test-server.sh GroundStreaming GlobeEntry StreamFordProbe
```

## Tests

Offline (`tests.cpp`), on seeds 73 to 76:

- **Region.** A fresh simulation picks the same region bit for bit, and a client rebuilds it from cell and edge alone. Each seed picks a different region. The cell is a temperate watershed. Bad input is refused.
- **Starts.** Each start is at least 2 m above the sea in the simulation and has under 35 cm of relief within 2 m, checked on a finer 25 cm grid than the code uses. The route is dry and walkable. The checks refuse 45° ground.
- **Face edge.**
  - The route leaves face a and reaches face b at x = 0.
  - Both faces' own planet ground agrees on the edge within 4 × 10⁻¹¹ cm.
  - Across the edge the height jump is under 0.05 cm at 1 mm and the slope jump under 0.02, and shrinks closer to the edge as on a smooth surface. The same checks fail on a V-shaped kink and a 2 cm step.
  - The collision tile before the edge and the visual tile after it at detail 0, 1 and 2 share every edge point.
- **Residency.** Rider 1 gallops 200 m past the edge and back while rider 2 trots. On the server and a client, residency never exceeds 30 tiles and never goes over budget, and nobody stands on missing ground. Tiles are unloaded and come back with identical solids. The client sees mixed detail across the edge.
- **Ridges.** Every far-field point is the broad planet height minus its sink. At every simulation cell within 12 km the broad height is that cell's own elevation within 0.01 cm; the same check on a mirrored chart is off by more than a metre. The near ground lies 0 to 1 m above the far field everywhere. The highest far point within 3 km resolves into a streamed tile at the same height.
- **Fixture against region.** At 81 points around a start, the PlanetGround fixture (`planetground::place` at the same seed, step, version and scale) and the streamed region agree on height (after the datum) and on soil, wetness and exclusion to 0. Path differs (the route's track). Solid ids and edit keys differ by design, because they use chart cells and the region's seed.

The Unreal suite also replays the controlled drainage case from [#33](https://github.com/fbal98/reincarnated-as-a-horse/issues/33). At seed 73, depth 4, advancing from step 874 to 875 lowers cell 1496 by about 550 m. The old route from cell 384 bypasses it and the new route reaches it. This checks the drainage graph. The regional rendering of the old channel and new outlet is still pending.

Seed 73, step 240: cell 1479 (353 m, 11.2 °C, 4 upstream cells) on the edge from face 4 to face 2. The start rows sit 60 m and 65 m before the edge, and the highest ridge within 3 km stands about 50 m above the centre.

## Limits

- **Curvature.** The chart is flat, so distant ground doesn't sink below the horizon as it would on a 40 km planet.
- **Trail Menu.** Places in the menu are maps, and this is a feature on Entry, so the menu doesn't list it yet (R01).
- **Developer view.** The readout is a console log. An on-screen tile and height overlay (R21) is still open.
- **Desync.** The simulation uses platform math, so server and clients must share a platform, as for PlanetGround.
- **Rendered 80 FPS check.** Two Win64 riders at 1920×1080 on a Radeon RX 9070 XT passed in the plain region and with the ford open. The open ford captured 60.0 s with a slowest 80-frame window of 538.7 ms (148.5 FPS). Linux and the four-rider moving workload still need measurements.

## Regional route work

The [ford and high return trail](../StreamFord/README.md) now share GlobeEntry's collision lattice. Water uses a finite patch layout over the seam. The underlying tiles keep their coordinates, placement identity, and edit journal. The regional ford uses the selected watershed's downstream direction, with a local channel following the seam. Long-distance drainage and the visible old channel after a diversion are separate from this crossing test.

The [pine corridor](../PineCorridor/README.md), [dressed banks](../StreamBanks/README.md), and [repairable bridge](../BridgeSpan/README.md) still use the GenerationField fixture. The mill and direction board belong on the composed regional route so two riders can verify the return without a map pin. See the [issue order and acceptance coverage](../../docs/backlog.md#04---first-rideable-region).
