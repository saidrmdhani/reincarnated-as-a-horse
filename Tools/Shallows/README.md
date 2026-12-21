# Shallows

Marsh plants, mangrove fringes and reef shallows on TidalCoast's coast (#39, P0 session 05). Every colony is placed from the coast's own readings: salinity, depth, exposure, wave energy and current, plus light at the bed and warmth. The slice is opt-in and needs TidalCoast.

## What the rider sees

- **A warm lagoon and a cold marsh.** Round the lagoon and the spit, mangroves stand on stilt roots under broad flat-bottomed domes, and palms lean out over the sand. Seagrass covers the pale lagoon floor. Up the estuary, the river's colder water feeds a salt marsh of rush, reed plume and cattail: low, upright spikes with pale plumes. From the overlook, round crowns mark the lagoon and thin vertical spikes mark the marsh.
- **The reef edge.** Reef fans and sponge colonies grow on the reef and the clear, salty, lit seabed off the bay. Ribbon kelp grows in the colder water off the rocky headland, and branching algae on the shelf and its rock pools.
- **Fresh water.** A fan palm grows by the spring or the river, not on the salt fringe. Water lilies, floating leaves and duckweed sit on the still spring pool and ride its water.
- **Fast water stays open.** Reeds line the river and the creeks but never stand in the fast thread.
- **The routes stay clear.** Palms and mangroves have trunks horses collide with. Both are at least 3.2 m from the low shortcut, the high route and the ways onto them. Reeds keep at least 1.5 m from these routes.

The kit uses placeholder art: low-poly, flat-shaded shapes built in code on Pine Valley's opaque `Paint` material.

## Try it

```bash
./Tools/Shallows/build.sh                          # Every offline check, ~2 s, no engine.
./Tools/Shallows/build.sh --map [warmth]           # The authored coast's colonies as text.
./Tools/Shallows/build.sh --at 560 1720 0 1500     # The habitat at canonical coast points (a, q).
~/.local/opt/ue-run ./Tools/test-unit.sh HorseGame.Shallows
EXTRA_ARGS="-FieldPatches=4x4 -TidalCoastAt=Low -TidalCoastRate=0 -ShallowsBarren=2,3" \
    ~/.local/opt/ue-run ./Tools/test-server.sh GenerationField TidalCoast Shallows ShallowsProbe
~/.local/opt/ue-run ./Tools/Shallows/test-session.sh   # Late joiners plan from the replicated request.
./Tools/server.sh run -PastureFeatures=GenerationField,TidalCoast,Shallows -FieldPatches=4x4 -TidalCoastAt=Low
```

Or all of it, without the full core suite:

```bash
EXTRA_ARGS="-FieldPatches=4x4 -TidalCoastAt=Low -TidalCoastRate=0 -ShallowsBarren=2,3" \
    ~/.local/opt/ue-run ./Tools/verify.sh --slice HorseGame.Shallows --probe "GenerationField TidalCoast Shallows ShallowsProbe" --no-perf
```

Server flags (clients receive them through replication):

| Flag | Default | Meaning |
| --- | --- | --- |
| `-ShallowsSeed=N` | the field's seed | Seeds every colony's id and position. |
| `-ShallowsWarmth=W` | planet cell, else 0.6 | Site warmth, 0 cold to 1 hot. 0.2 gives a cold kelp coast without palms; 0.95 spreads mangroves and has no kelp. |
| `-ShallowsUninhabited` | off | A seed with no life. Nothing grows. |
| `-ShallowsBarren=X,Y[;X,Y...]` | none | Patches with nothing living. |

With `PlanetGround` listed, the warmth comes from the temperature of the planet cell under the coast. A seed whose simulation never grew a plant anywhere is uninhabited.

### Probe

`ShallowsProbe` checks each client:

- It planned the server's colonies: the same digest, count and trunks.
- Its own downward trace hits a palm or mangrove trunk collider.
- Every `-ShallowsBarren` patch is empty, while the same patch has life without the flag.
- Its kit shows each patch's planned colonies exactly once, at that patch's detail.

At low water, the first rider rides in over the dunes onto the low-tide shelf, where the shelf's patch shows full detail. It rides back past the landward rim until the patch drops to silhouettes. On its return, the patch must show the same colonies as on the first visit, once each, after a rebuild. The second rider must see it reach the shelf twice. With `-ShallowsProbeLate`, a client only runs the checks above (`test-session.sh`).

## How it works

Everything is in [Shallows.h](../../Source/HorseGame/Features/Shallows/Shallows.h). It uses the C++ standard library, `genfield`'s deterministic maths, TidalCoast's `coast::Ground` and LowPoly's shapes.

- **Habitat, not the tide now.** `habitatAt` reads `coast::Ground::readingAt` at the spring low and spring high steps, and `water()` at the lowest, mean and highest levels:
  - salinity: the mean of the two readings
  - depth at mean sea level, at spring low and at spring high
  - exposure: the share of the spring-neap window out of water, or 0 under the river's or spring's own water
  - wave energy: the larger of the two readings
  - current: the river's flow, scaled by depth so its deep thread runs fastest, and a tidal stream in creeks, the estuary and the inlet
  - light at the bed: `exp(-depth / clarity)`, where clarity rises from 60 cm in brackish water to 220 cm in the open sea
  - warmth: the site's value, +0.22 in the lagoon, on the reef, the spit, the tidal flat and the shoal; −0.22 in the river, estuary and marsh; −0.15 in the rocky headland's water

  None of these depend on the step, so the scatter never moves with the tide.
- **Niches.** Each of the 15 kinds has hard windows on salinity, warmth, depth, exposure, current, wave and light, plus allowed zones. A habitat outside any window gives the kind no chance. That is what makes the fast-channel, salt and light rules exact.
- **Stable ids.** There are three size classes, each on its own world lattice: large (palms and mangroves, 260 cm), medium (reeds, lilies, kelp, fans and sponges, 75 cm) and small (duckweed, floating leaves, seagrass and algae, 45 cm). A candidate's id comes from (seed, class, cell). Its kind, size and turn are drawn from that id and its own habitat. Larger classes crowd smaller ones out of their footprint. Reeds keep at most two clumps per metre cell, and the lowest ids stay. Every rule reads only other candidates' own answers, which are pure functions. A patch planned alone, in any order, or again on a revisit is therefore identical (tested).
- **Anchoring.** Rooted colonies stand on `builtHeight`, the rendered and colliding ground, and never move. Floating ones sit on the water when it is there and on the mud when it is not.
- **Life.** `Life::inhabited` false empties the plan. A barren patch has nothing in it. Only colonies within one footprint of its border change in the neighbouring patches (tested).
- **Replication.** The server replicates its request (seed, warmth, uninhabited, barren patches) once, and its plan digest, colony count and trunk count. Every peer plans on a background task (about 45 ms for 4 × 4 patches and 180 ms for 8 × 8), builds the trunk capsules, and compares digests. A client logs `Shallows desync` if they differ. Trunks are named `ShallowsTrunk_<id>`, static and net-addressable. A late joiner plans from the request alone.
- **Near ring.** `AShallowsKit` (clients only) has one procedural mesh per patch:
  - Within 16 m of the camera, a patch shows full detail.
  - Beyond 21 m, it shows silhouettes: trunks and crowns, one spike per reed clump, reef fans and kelp.
  - In between, it keeps its current detail.
  - Floating colonies move each tide step.

## Overdraw budget

The shallows add **no translucent layer**. Every colony triangle uses the opaque `Paint` material (tested in `HorseGame.Shallows.OpaqueAndWithinOverdrawBudget`). The only translucent surface over the shallows is TidalCoast's single water sheet. Submerged seagrass, kelp and reef colonies draw under it as opaque geometry.

Dense reeds are capped:

- At most 2 clumps and 16 stems in any square metre. The 1 m cell rule enforces this, and both the offline test and the engine test check it.
- Each reed clump is a single spike outside the near ring.
- At most about 3,600 triangles in any one near patch.
- About 16,400 triangles for the whole authored coast at near detail, and about 2,000 at far detail.

## For other slices

### Succession (#37): families and persistence

`shallows::familySeams()` lists each kind's name, inventory code, woody or cover, height, wet optimum, flood tolerance and mean salinity. Once both slices are merged, register them from `UShallowsFeature::Initialize` on every peer:

- Woody kinds (palms and mangroves) become `succession::Family` entries with `SuccessionArt::Registry().addFamily`.
- A `B10` lagoon biome can then be registered with `addBiome`.

Shallows ids are `(seed, class, cell)`. They are stable in the way Succession's site ids are. A Succession removal list (grazing or a flood disturbance) can be applied as a filter on `Planner::plan` output, without rerolling. Neither slice includes the other's header yet. The seam is plain data.

### TidalCoast (#36)

Read only through `UTidalCoastFeature::IsReady/GetCoast/GetStep` and `coast::Ground`'s public queries. The owning pointer comes from the generation field's ground. No TidalCoast file changes.

## Limits

- Placeholder art: shapes built in code, not imported meshes. There is no sway or wind animation.
- B10 covers the lagoon, mangrove fringe, leaning palms and a reef edge on TidalCoast's one authored coast. There is no separate tropical island: the coast has no offshore island landform to grow on.
- On the authored coast, every floating colony is on the spring pool, which has its own water above the tide. The floating-on-the-tide rule is tested offline and in the unit test, but the in-engine probe has no tide-riding leaf to watch.
- Light comes from depth and clarity only. Canopies do not shade, and the planet cell's light is not used.
- Rooted anchoring is checked offline and in unit tests. Headless clients draw nothing, so the probe checks the kit's id lists, not its triangles.
- The near ring follows the first local player's camera. Split screen is not handled.
- Not yet checked on a rendered client from a rider and from a distant overlook, and not yet measured against the 80 FPS floor: both are pending the coordinator's rendered check.
- Succession is not merged into this branch. The family seam is documented but not registered.

### Shared hooks

None. This slice changes no shared file.
