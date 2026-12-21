# Alpine pass

A pass from the tree line to moving ice, traced from the planet's temperature and ice history (living surface session 05, [#41](https://github.com/fbal98/reincarnated-as-a-horse/issues/41)). The slice is opt-in: `-PastureFeatures=AlpinePass` on the server and every client.

## What the rider sees

- **A valley beside the arena.** The pass fills the south-west of the arena (X −4500 to 4500, Y −4800 to −1800). The track leaves the arena floor near X −3550 and climbs 11 m to a col at the east end.
- **Snow-free forest first.** The low end is boreal forest (B15): spruce, larch, fir and dwarf birch from Succession (#37), with a subalpine lake behind the terminal moraine.
- **Switchbacks.** The track crosses the moraine and climbs the icefall step in three legs, then four more legs up the headwall to the col.
  - Every turn is a flat platform 4 m across.
  - The legs have an even grade of at most 1 in 5.
  - The track is pale dirt, and trodden snow on it is darker than the snow beside it, so Naqeeb's dark legs and the turns read against the snow.
- **Higher up.**
  - The high meadow and alpine pass (B16): cushion plants, dwarf shrubs, heath, lichen and alpine flowers wherever the snow has gone.
  - Tundra and polar desert (B17).
  - The glacier tongue in its U-shaped trough, with lateral moraines (B18 and T05).
  - Seracs and crevasses where the ice breaks over the step, a blue ice block where the tongue ends, and icebergs when the tongue reaches the lake (W11 and W12).
  - Snow caps, drifts, cornices on the far crest, thaw patches, slush and melt rills (S09).
  - Frost, a frozen pond, shore ice and thaw cracks (W13).
  - A hanging valley notches the far wall.
- **Safe and unsafe ground.** Firm ice is pale and cold. Weak ice (the glacier margin, thin channel ice, shore ice and snow bridges over crevasses) is greyer. Moving meltwater and the open lake are dark and deep. An exposed crevasse has a dark slot walled by ice lips on both sides and both ends, taller than a step; the lips block.
- **Spells.** `Alpine.Spell thaw 40 6` on any peer asks the server for a warm spell of 40 six-hour steps at +6 °C. `Alpine.Spell advance 80 4` asks for a cold one. The server allows one spell every 3 s per rider and 32 in all. Each spell lasts 1–160 steps and changes the temperature by 0.5–10 °C. A thaw raises the snowline, opens snow bridges into crevasses, melts the pond and sends meltwater out of the outlet. An advance brings the snow and the ice back down.
- **Backdrop.** With MeadowBackdrop also enabled, its distant peaks take their snow line from the pass's sampled snowline instead of MeadowVista's random test snow.

The art is placeholder: the ground, ice and plants are vertex-coloured low-poly shapes. Rocks and trees use RockCover's and BiomeRecipes' meshes where imported, and tinted engine shapes otherwise.

## Try it

```bash
./Tools/AlpinePass/build.sh                            # Offline tests and the readout, ~5 s, no engine.
build/alpine-pass sample                               # Site, ice bands, water balance and surfaces now.
build/alpine-pass spells thaw 40 6                     # The same after a thaw.
build/alpine-pass spells thaw 40 6 advance 80 4        # ...and a return of the ice.
build/alpine-pass route                                # The track: waypoints, heights, legs.
~/.local/opt/ue-run ./Tools/verify.sh --slice HorseGame.AlpinePass --probe "AlpinePass AlpinePassProbe" --no-perf
./Tools/server.sh run -PastureFeatures=AlpinePass,MeadowBackdrop
./Tools/server.sh join 127.0.0.1:7777 -PastureFeatures=AlpinePass,MeadowBackdrop
```

Server flags, shared with PlanetGround: `-PlanetSeed=73 -PlanetDepth=4 -PlanetStep=240`. `-AlpineHistory=320` sets the history length, in six-hour steps after the snapshot.

Console commands:

- `Alpine.Spell thaw|advance [steps] [delta]` on any peer. A client asks the server through its horse.
- `Alpine.Readout` logs the ice, the water and the ground under your horse.

## How it works

The core is plain C++20 in [`Source/HorseGame/Features/AlpinePass/`](../../Source/HorseGame/Features/AlpinePass):

- [`AlpinePass.h`](../../Source/HorseGame/Features/AlpinePass/AlpinePass.h): the climate seam, the ledger and the ice model.
- [`AlpineGround.h`](../../Source/HorseGame/Features/AlpinePass/AlpineGround.h): the terrain, track, surfaces, traversable states, crevasses, ice solids and tile meshes.
- [`AlpineCover.h`](../../Source/HorseGame/Features/AlpinePass/AlpineCover.h): the generation field, rocks, Succession woods and decorations.

The steps:

1. **Site.** `passSite` picks the best land cell at 3–12 °C with plants and rain whose iciest neighbour holds ice below 0.5 °C. On seed 73 at step 240 that is cell 2317 beside iced cell 583.
2. **History.** `planetTransect` steps a private copy of the snapshot for 320 steps and records temperature, precipitation and the ice store at both cells. The snapshot itself is never changed.
3. **Ice.** Forty bands run up the pass. A band's climate is the two histories interpolated by its climatic fraction. The fraction is a point's ground height up the climb, so the walls are colder than the floor beside them.
   - Each step, snow falls below 0 °C and rain above it. Snow turns to firn ice. Heat melts snow, then ice, at the planet's own melt rate.
   - Meltwater refreezes in the cold and drains downhill. Ice above 120 cm flows to the band below and calves out of the lowest one.
   - The lake behind the moraine collects runoff, freezes and thaws, and spills from its outlet.
   - Water is conserved exactly: initial ice plus everything that fell equals the stores plus the lake, its ice and the outflow. Tests hold the residual under 10⁻⁹ of the total.
4. **Long history and landforms.** Three cooled repeats of the history (−1.5 °C) come before the present one. The lowest reach of the old glacier places the terminal moraine, the lake behind it and the U-shaped trough. Spells never move these landforms: the ground is the same before and after any spell.
5. **Ledger.** Spells replay the history's climate from where it ended, cooled or warmed. The server owns the ledger and replicates it. Every peer rebuilds the same ice, surfaces, crevasses and solids from the snapshot and the ledger.
6. **Surfaces and states.** Each point gets one surface (`alpine::Kind`). Each surface has a traversable state:
   - Walk: ground, snow and firm ice.
   - Weak: weak ice, shore ice, slush and snow bridges.
   - Wade: meltwater and the open lake.
   - Blocked: exposed crevasses.
7. **Tiles and seams.** The pass is nine 10 m tiles along X with mesh cells of 100 or 50 cm. A finer tile's edge follows the coarser neighbour's edge, so a seam has no crack. Surfaces, states and snow depth are functions of world position, so both sides of a seam agree. The ground mesh is drawn and collided from the same triangles. Ice solids are boxes that are drawn and collided as exactly those boxes.
8. **Cover from the ice history.** The pass is also a `genfield::Field`.
   - **Rocks (#65).** RockCover plans on it with a preset chosen by the ice history: forest banks below the moraine, boulders on it, and scoured slabs and ledges where the old glacier ran.
   - **Snow and rocks.** A blocking stone whose top is not 30 cm clear of the snow waits under it, with its collision, until a thaw shows it. Rocks never move between weathers.
   - **Trees.** Succession grows woods on the same field, with warmth taken from each point's warm-season temperature. The alpine biomes are classified first. The grower's recruits ignore the field's exclusion, so the pass removes any tree, cover or solid on the glacier's long-term footprint, the lake, the outlet, or within about 3.7 m of the track's centre line.
9. **Authority.** The server publishes its ledger digest, its build digest and its water residual. Each client compares its own build and logs `AlpinePass built: ... digest D` on every peer. A late joiner receives the ledger and rebuilds the same pass.

## Seams for siblings

- **LocalSky (#40).** `alpine::PlaceHistory` and `alpine::Summary` have the shape of LocalSky's `Record` and `Summary`. Once both slices merge, `localsky::Tracker` at the two cells' anchors can replace `planetTransect`:

  ```cpp
  alpine::PlaceRecord r{rec.step, rec.air.temperature, rec.air.rain, 0.3 * rec.air.snowCover / (1 - rec.air.snowCover)};
  ```

  Until then the pass reads the same quantities straight from the planet snapshot.
- **Succession (#37).** `AlpinePassArt::RegisterWithSuccession()` adds the families `BorealSpruce`, `Krummholz` and `DwarfBirch`. It also adds the biomes `IceCap` (B18), `Tundra` (B17), `HighMeadow` (B16) and `BorealForest` (B15). It registers through `Registry::addFamily` and `addBiome` from the feature's `Initialize` on every peer. On Succession's own field, the habitat warmth stays 0.45 until #38 supplies a real one, so these biomes do not appear there yet.
- **MeadowVista (#69).** The shared hook `vista::backdrop(..., capLine)` and `MeadowVistaArt::SetSnowLine` let the pass set the backdrop's snow line. The hook is in its own commit. Without a line the backdrop is unchanged.
- **Planet ground (#71).** The pass reads `planetground::simulate`, `surfaceOf` and `digest` only.

## Tests

- **Offline** (`Tools/AlpinePass/build.sh`, about 600 checks). Each test names the bug it catches:
  - The climate seam is repeatable and never ticks the snapshot.
  - Water is conserved through advance, thaw and long ledgers.
  - Bad spells are refused.
  - The track's 10 cm steps on the collision mesh, its walkable slope, its flat turns and its contrast against snow.
  - Seams close before a thaw, after it and after the ice returns.
  - A thaw exposes crevasses walled on every side, and snow bridges are weak.
  - The ground does not move with the weather, and late joiners rebuild the same digest.
  - No drawn snow covers a blocking rock or ice solid, and no rock, ice solid or trunk stands on the track.
  - Decorations face the camera, and tiles built in either order are identical.
  - Rocks and trees stay put through a thaw, trees follow the habitat and avoid the ice, and plants show only on bare ground.
  - The snowline meets the neighbouring tile.
- **Engine** (`HorseGame.AlpinePass.*`): the core under the engine's compiler, the track and seams, replication of the ledger and digests, refusals and flags, the Succession registry, and the backdrop hook.
- **Two-client probe** (`AlpinePass AlpinePassProbe`). One rider rides from the arena through the snow-free forest and up the icefall switchbacks. Every frame it checks that its hooves stand on the drawn surface. At the top it asks for a thaw (accepted), then at once for another (refused: one spell every 3 s). It waits until its own rebuild matches the server's digest, with more crevasses exposed and water conserved. Then it rides back across the detail seams to the forest. The other rider sees the refusal counted, the same digest, and the first rider climb and return.

## Limits

- **No saving.** The ledger is not saved across a server restart, and no late-join session script exists yet. Late joining is covered by the rebuild-from-ledger test only.
- **Land, not a horse.** Weak ice and slush are classified, coloured and reported, but they do not give way under a horse. Movement is read-only for slices.
- **Water balance per band.** Water is balanced per band (per unit width of the valley). The snow drift pattern and the glacier mask redistribute it visually, not by mass.
- **Compressed climb.** The climb is compressed: 11 m of track stands for the climate between two planet cells. The moraine is clamped between 6% and 20% of the climb, so the ride keeps its order on any seed. On seed 73 the old glacier reaches the bottom of the climb, so the moraine sits at the 6% clamp and does not yet vary with the history.
- **Placeholder art.** Ice, plants and snow details are vertex-coloured shapes. Succession's trees are not tinted for snow.
- **Succession's own field.** The alpine biomes only appear on the pass, as noted under Seams.
- **Performance.** 80 FPS on a rendered client has not been measured.
