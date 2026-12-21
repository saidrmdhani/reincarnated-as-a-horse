# Strata

Plate history you can read from the saddle ([#34](https://github.com/fbal98/reincarnated-as-a-horse/issues/34), group 05). The planet's plates, uplift and erosion decide what the ground does where you ride: low karst plains with stepped limestone terraces, granite ridges with peaks and saddles near a colliding boundary, fault blocks you can drop off but not climb, canyons cut along the drainage. Bare faces show their beds as bands of colour, outcrops run along those beds, and the loose stone underfoot belongs to the same rock.

> Engine checks: see "Tests" for what ran. The 80 FPS floor is pending the coordinator's batched rendered check.

## Files

| File | Role |
| --- | --- |
| [`Strata.h`](../../Source/HorseGame/Features/Strata/Strata.h) | History, design and the strata ground: plain C++20 on top of `Field.h`, `PlanetGround.h` and the Planet headers. |
| [`StrataCover.h`](../../Source/HorseGame/Features/Strata/StrataCover.h) | Stone presets per rock family, outcrops along the beds, loose stone through BiomeRecipes. |
| [`StrataActor.cpp`](../../Source/HorseGame/Features/Strata/StrataActor.cpp) | The Unreal adapter: the `Strata` feature, the replicated site, collision, stone batches and the distant ring. |
| [`StrataProbe.cpp`](../../Source/HorseGame/Features/Strata/StrataProbe.cpp) | `StrataFaultProbe`: two riders meet one fault scarp from opposite sides. |
| [`StrataTests.cpp`](../../Source/HorseGame/Features/Strata/StrataTests.cpp) | `HorseGame.Strata.*` engine tests. |
| `tests.cpp`, `main.cpp`, `build.sh` | Offline tests and a readout tool. |

## How it works

Geological history stays separate from mesh construction. Three layers, each plain data:

1. **History** (`strata::fromPlanet`). Read once per site from a PlanetGround snapshot, through the Planet headers' public cells and grid:
   - the nearest cell of another plate, its distance and the boundary kind, with convergence computed exactly as `planet::World::tectonics()` moved the plates in its last epoch (convergent, divergent or transform; interior beyond 2,500 km);
   - uplift from accumulated magma and height, erosion from drainage area and rain, sediment, rain, temperature, ice and karst;
   - the rock family: shore or glacial **shingle**, karst **limestone**, intrusive **granite**, basin **shale**, otherwise **sandstone**;
   - strike along the boundary (converted from the sphere's tangent plane into world XY on the cube face) and dip from proximity and closing speed.
2. **Design** (`strata::design`). The local relief that history implies, in centimetres: ridge height and spacing, saddles along the crests, mesa caps for flat-lying caprock, bed thickness and benches, ravine depth, width and spacing, fault-block chance, throw (lifted at convergent boundaries, dropped at divergent ones, shifted along strike at transform ones) and scarp width.
3. **Ground** (`strata::Ground`, a `genfield::Ground`). It adds that relief to whatever ground the field already has, the test field or PlanetGround's arena framing, as a pure function of the planet-surface position. Visible faces and collision are Field.h's same triangles, so what a rider sees is what a hoof hits.

| Inventory | Where it comes from |
| --- | --- |
| T01 plains, downs, plateau | Low ridge relief; broad swells scale with uplift; plateau above 900 m with little relief. |
| T02 ridge, peak, saddle | Ridges along strike, spaced along dip; crests sag into saddles along strike. |
| T03 escarpment, terrace, mesa | Benches on dipping beds; tall risers are escarpments; capped tops are mesas. |
| T04 ravine, gorge, gully | Channels along dip, depth from erosion × hardness; walls deeper than wide are gorges (slot canyons included), shallow cuts gullies. |
| T06 fault scarp, rift, uplifted block | Paired scarps parallel to strike bound a lifted or dropped block. |
| T13–T15, T17, T18 | `stonePreset(rock)`: granite (blocky or rounded boulders, tors), sandstone (layered ledges, red beds), limestone (pitted slabs), shale (plates, chips, scree), shingle (rounded shingle, erratics). |
| T19, T20 | `Point::weights` and `finish`: loam, clay, peat, sand, chalk, gravel, bedrock, ash; cracked mud, damp edges, wind ripples, leaf litter, moss, lichen. |

**Classification** (`Ground::at`) reads the same parts the height adds up, so a scarp is called a fault scarp exactly where the ground steps.

**Paint.** The field's faces take their colour from strata through `genfield::Ground::paint`, a small hook added to `Field.h` in its own commit (default: no change). Bare faces take their bed's tone outright, so strata read as crisp bands; elsewhere the substrate shows through the meadow in proportion to bare ground. The track and keep-out keep their markings.

**Arena framing.** Relief fades in from the fixture rim over 4 m, gentler than the field's own 1.5 m runout, so a horse can ride up onto a 1 m block. Its lowest point on the fixture adds nothing, so it never dips under the arena floor.

### Stone

- **Presets.** `StonePreset` is RockCover's stone settings extended with strata: rock family, strike and dip, the bare-rock share an outcrop needs, outcrop sizes, three material weights with their colours, and the RockCover mesh family. RockCover itself is unchanged.
- **Outcrops.** A strata layer of its own (`StrataOutcrops`). Solid boxes on bare faces, long side along the bed's trace on the ground (the strike on a gentle slope; along the wall in a canyon), tilted by the dip in the drawn mesh. They keep 45 cm plus their footprint off the track and the keep-out. Overlaps go to the lower id, decided from the raw neighbours, so build order never matters.
- **Loose stone and boulders** come from `biome::plan` (#68) with only its Rocks and Stones layers on. Pebbles, cobbles and slabs stay decorative and below a step; boulders and ledges stay solid. A #68 solid under an outcrop is dropped, and so is loose stone under it.
- **Look.** Section (blocky, rounded, layered, pitted, platy, waterworn), mesh family, weathering, moss, tilt and tint come from the stone's id and the ground under it, in a stream of their own. Granite rounds into corestones under soil and stays blocky where bare; anything on a ravine floor is waterworn. A tint or substrate change never moves a body: `solidDigest` leaves looks out and stays the same.

### Distant silhouettes

`strata::ring` samples the same height function on a coarse lattice anchored to the field's own lattice, not the rider. Wherever a ring corner meets a near tile it is the same point and height, and two rings built from different tiles agree wherever they overlap, so the skyline never swims at a tile handoff. In the game, rendering peers draw a ring from 90 m to 300 m around the fixture from the unframed ground, without collision.

## Use it from another slice (Watercourse, #35)

```cpp
#include "Features/Strata/StrataActor.h"

if (const UStrataFeature* Strata = World->GetSubsystem<UStrataFeature>(); Strata && Strata->IsReady())
{
    const strata::Point P = Strata->SampleAt(Location);  // or Strata->GetGround()->at(X, Y)
    // P.landform (ravine, gorge, gully...), P.rock, P.dip, P.strike, P.exposure, P.substrate, P.weights
    const strata::Parts Parts = Strata->GetGround()->partsAt(X, Y); // cut depth and floor of the nearest ravine
}
```

Offline, `strata::wrap(field, history, design, dx, dy, arena)` gives a field whose ground is a `strata::Ground`; `static_cast<const strata::Ground&>(*field.ground).at(x, y)` is the same query. The history is regional and read once; nothing here edits the planet.

## In the game

`-PastureFeatures=GenerationField,Strata` on the server and every client wraps the test field with an authored sandstone history. Add `PlanetGround` for the planet's history at the anchor. Every peer must list `Strata`.

- **Server flags:** `-StrataRock=Granite|Sandstone|Limestone|Shale|Shingle` overrides the rock, `-StrataSeed=N` salts the local features, `-StrataFault` builds the probe's fault scene on the test field and `-StrataThrow=cm` (10–250, default 90) sets its throw.
- **Replication:** the server spawns one `AStrataSite` and replicates the rock, salt, fault flag and throw once, and two digests: one of the history, design and built heights, one of the outcrops and solid stones. Every peer builds the same ground, outcrops, stones and collision from them; a late joiner rebuilds the same. A client whose ground differs logs `Strata desync`; one whose solids differ logs `Strata cover desync`.
- **Collision:** outcrops and #68 solids are static boxes and spheres named `Strata_<id>`, net-addressable, that cannot be stepped onto. Drawn batches never collide.
- **Logs:** each peer logs `Strata history`, `Strata built on server|client ... digest` and `Strata cover ... solid digest`.
- Strata wraps whatever ground the field has, and always last: it starts PlanetGround and StreamFord before itself when they are listed. If StreamFord has wrapped planet ground, Strata uses an authored history (it cannot read through another wrapper). Don't combine it with RockCover or BiomeRecipes stone, which would place a second set of stones.

## Commands

```sh
./Tools/Strata/build.sh                         # offline tests, plus two processes agreeing on the digest
build/strata history --seed 73                  # the site's history and design
build/strata census --seed 75                   # landforms, substrates and finishes over 300 m
build/strata cover --seed 75 --rock Sandstone   # outcrops and stones on the arena fixture
build/strata digest --seed 75

./Tools/test-unit.sh HorseGame.Strata
EXTRA_ARGS="-FieldPatches=3x2 -FieldPreset=Flat -StrataFault" ./Tools/test-server.sh GenerationField Strata StrataFaultProbe
./Tools/server.sh run -PastureFeatures=GenerationField,PlanetGround,Strata -FieldPatches=4x2
./Tools/server.sh join 127.0.0.1:7777 -PastureFeatures=GenerationField,PlanetGround,Strata -FieldPatches=4x2
```

## Tests

Offline (`build.sh`), each naming the bug it catches:

- **History from plates.** Seeds 73 and 75 read different geology at their temperate sites: seed 73 limestone 750 km from a slow convergent boundary (uplift 0.02, dip 11°), seed 75 granite 441 km from a fast one (uplift 0.79, dip 27°). Moving 300 km along dip changes the boundary distance more than moving along strike (257 km against 84 km).
- **Boundary drives faults.** Convergent lifts blocks, divergent drops them, interior rarely faults; layered rock benches and granite does not.
- **Every landform occurs** across six authored histories (all 15).
- **Patches agree** in any build order, edges match bit for bit, and strata changes the ground.
- **Plain → saddle → canyon** (acceptance 1). On seed 75 a ride finds plains, a saddle at 18 m and a ravine at 25 m. At the tile handoff on the saddle, near tiles both views hold are identical, 62 ring corners land on near tiles with none differing, the two rings agree on every shared corner, and the coarse ring's silhouette from the saddle is within 0.03° of the fine ground's on every azimuth.
- **Outcrops follow strata** (acceptance 2) on seeds 73 and 75 with sandstone and limestone: 5–10 outcrops each, every one lying along its bed (the bed changes less along its long side than across it), on faces bare enough; every loose stone is decorative and below 35 cm; the four solid digests differ.
- **Fault from both sides** (acceptance 3). Approaching from the low side the built ground rises by the throw, from the high side it drops by the same; the scarp classifies as a fault scarp and the block as an uplifted block; every drawn vertex lies on the collision surface; the steepest face is 67°, steeper than any walkable floor. A divergent history drops the block into a rift, and seed 75's lattice faults lift.
- **Probe scene.** The probe's fixture: a 90 cm step, the rim at most 18° (rideable onto the block), the scarp 61°, and no solid in the riders' lanes.
- **Same boulder family on two substrates** (acceptance 4). Granite boulders on seed 73 sit on three substrates and each one's section follows the ground under it (rounded on soil, blocky on bare ground, waterworn on a ravine floor). A tint changes the looks but not `solidDigest`. Raising a block by 150 cm raises every built corner and vertex by 150 cm with the collision surface, and re-embeds solid stones on it.
- **Arena framing** never dips below the floor and meets the wrapped ground at the rim; the same planet point gives the same relief framed or not.
- **Paint**: bare faces show at least two bed tones; every track face keeps the track colour.
- **Surface families**: all 8 substrates and 5 of 7 finishes dominate somewhere across four seeds and five rocks.

Engine (`HorseGame.Strata.*`): the fault flags reach the scene and its step is the throw; on planet ground the adapter reads the same site and honours `-StrataRock`, and framing stays above the floor; outcrop collision matches its footprint and the drawn ledge fills it; drawn batches never collide and loose stone stays small; the site replicates its request once and its ground and solid digests on change.

`StrataFaultProbe` (two clients): the first rider starts on the block, drops over the scarp and checks its own fall against the history's throw; the second rides round on the arena floor, enters on the low side, rides at the scarp and must be stopped there, with its own capsule sweep hitting the field's ground. Both check the client's strata digest against the server's.

## Limits

- **Scale.** Planet cells at depth 4 are about 450 km apart, so a fixture sits inside one cell and its history is regional. Ridges, saddles, ravines and faults are the local expression of that history on a deterministic lattice keyed to the surface, not features the simulation resolved. Their placement is stable for a site, but a 20 × 10 m fixture may show only part of a ridge; use `-FieldPatches=4x2` or larger.
- **Streaming.** The tile handoff is checked offline on genfield patches. GroundStreaming (#72) has its own sources (the course, GlobeEntry); Strata does not plug into it yet, so in the game it covers the generation field's fixture only. GroundStreaming's mesh builder also calls `surfaceColour` directly, so it would not show strata paint.
- **Distant ring** in arena framing shows strata relief over flat ground beyond the fixture, because the arena framing flattens the planet's elevation outside it.
- **Tint in the engine.** RockCover's imported meshes carry baked vertex colour, so a stone's `Look::tint` shows only on the engine-shape fallback; with the meshes imported, family and section show through mesh choice (mineral, worn, moss) and tilt.
- **No new meshes.** Hoodoos, arches, karst pillars, overhangs, balancing stones and beach stacks are named by section and preset but drawn with RockCover's five shapes.
- **Finishes everywhere.** T20 finishes are applied wherever the ground calls for them, not only near the camera. Cracked mud and wind ripples did not dominate on the four seeds tested.
- **Scarps on the lattice.** A scarp narrower than the 50 cm lattice resolves to one or two faces. On a lattice line a 90 cm throw would split into two walkable 45° faces; the probe scene sits between lines. Planet faults are not aligned.
- **No late-join session script.** Strata has no mutable state; a late joiner builds from the same initial request and digest. The probe covers two clients only.
- **80 FPS:** pending the coordinator's batched rendered check.
