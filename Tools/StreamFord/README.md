# StreamFord

A stream with a wadeable ford and a pale trail network, carved into the generation field's ground. It works on the test field and on planet ground. The same ford, water sheet, ripple renderer, and high trail also work on the [streamed GlobeEntry route](../GlobeEntry/README.md#in-the-game).

![The Hill test field with the authored stream, ford, trails and pine-forest solids](../../ValidationCaptures/StreamFord/stream-ford.jpg)

The image is a Blender sketch from `preview.py`, not an engine capture. The columns stand in for trees and rocks.

## Shape

- **Channel.** A spring head upstream, a channel with gentle noise bends, a straight shallow ford and a pond downstream. The channel never leaves the field.
- **Trails.** The main trail crosses at the ford, perpendicular to the channel. At a fork on each bank, a raised route leaves it, runs upstream beside the channel, loops round the spring head and rejoins on the far bank. Ride out by the ford and home by the high trail.
- **Plateau.** The arena floor is a solid plane at Z 0 under the field, so a bed cut below it would vanish. The field rises by `lift` (120 cm) inside a 4 m ramp at its edge, a slope of 0.3.
- **Water.** The level falls monotonically downstream, never faster than 0.04. It sits at least `freeboard` (45 cm) below both bank tops and 47 cm below the raised route. So a flood up to `stream::kFloodMax` (35 cm) stays inside the banks, and the raised route stays at least 12 cm above it.

| Value | Default | Unit |
| --- | --- | --- |
| Water half width / pond radius | 110 / 170 | cm |
| Depth / pond / ford | 45 / 55 / 22 | cm below the water |
| Wade limit | 35 | cm; the ford must stay below it |
| Bank slope / at the ford | 0.5 / 0.25 | rise per run (27° / 14°) |
| Raised route offset | 450 | cm from the channel's straight line |
| Field needed | 3 × 2 along the long axis, or 3 × 3 in any direction | patches |

`stream::validate` refuses a design with a reason. Examples:
- a ford deeper than the wade limit;
- banks steeper than 31°;
- bends that could reach the raised route;
- a flood beyond `kFloodMax`;
- a ford beside the spring;
- a field too small, which names the size it needs.

## Units and axes

- Centimetres, on Unreal world axes.
- `Design` positions are field-local, measured from the layout origin. Every query takes world X/Y.
- `stream::Ground` implements `genfield::Ground`, so every layer that samples the field follows the carved surface without changes.
- **Weights:**
  - `path` is the trail network, so the field paints it pale with worn shoulders.
  - `wetness` rises to 1 within about 3 m of the water.
  - `exclusion` is 0.25 in the water and at its edge. That keeps grass and rocks out, and stays below the 0.3 where `surfaceColour` would paint a keep-out.
- **Materials.** `materials()` returns meadow, dirt, gravel, wet silt and bare stone, summing to 1. They follow the channel: silt at the water's edge, stone on steep cut banks, dirt on gentle ones, gravel at the ford and on its approaches, and a gravel or silt bed.
- **Water.** `water()` returns level, depth, current, speed and foam.

## Use it

```cpp
genfield::Field field;                       // or a planet field from planetground::place
field.layout.patchesX = 3, field.layout.patchesY = 2;
const stream::Built built = stream::build(field, stream::authored(field));
if (!built.ok()) { /* built.error says why */ }
// Plant around it: the clearances keep the water, the ford's landings and the trails free of solids.
const biome::Recipe recipe = biome::single(biome::pineForest(), stream::overrides(*built.ground));
const auto plans = biome::planArea(built.field, recipe, {0, 0}, {2, 1});
```

For planet ground, follow the simulation's drainage:

```cpp
const stream::Drainage d = stream::drainage(snapshot, anchor.face, centreX, centreY);
stream::Design design = stream::along(field.layout, d.dirX, d.dirY, field.seed);
design.lift = 0; // only for raw planet coordinates, with no arena floor underneath
```

The clearances are BiomeRecipes overrides. MeadowCover and RockCover already keep off the water through `exclusion`. WoodlandCover on its own reads the field layout's path, not these trails, so plant through BiomeRecipes when trees are involved.

## In the game

Use `-PastureFeatures=GenerationField,StreamFord` on the server and every client, with `-FieldPatches=3x2` or larger. The field's default 2 × 1 is too small, and the stream logs a refusal and leaves the ground uncarved. Add `PlanetGround` to carve planet ground along its drainage; `-FieldPatches=3x3` fits any direction.

| Server option | Effect |
| --- | --- |
| `-StreamSeed=N` | Seeds the bends; 0 (the default) uses the field's seed |
| `-StreamFordShift=cm` | Moves the ford along the channel, ±400 |
| `-StreamClosed` | Keeps the ford at the full channel depth, too deep to wade |
| `-StreamFlood=cm` | Raises the water, 0 to 35 |

**What crosses the network.** Only those four values replicate, once. Every peer carves the same channel into the same field ground. The server also replicates a digest of ground height, water level, current direction and speed, and foam. A client whose digest differs logs `StreamFord desync`, and the probe fails.

**Water.** It is client-local: one translucent section per patch with Pine Valley's `Stream` material, falling back to vertex colours. The material uses the downstream orientation and the sheet's foam weights. It has no collision. Grounded horses moving through the water leave ripple rings that drift in the sampled current. `UStreamFordFeature::WaterAt` gives depth and current for movement and effects.

### Probe

With #86 (`EXTRA_ARGS` in `test-server.sh`):

```bash
EXTRA_ARGS="-FieldPatches=3x2" ./Tools/test-server.sh GenerationField StreamFord StreamFordProbe
EXTRA_ARGS="-FieldPatches=3x2 -StreamClosed -StreamFlood=35" ./Tools/test-server.sh GenerationField StreamFord StreamFordProbe
```

**Open ford.** The first rider by player id wades the ford out and back. The second wades out and comes home by the raised route.

**Closed ford.** Both riders take the raised route both ways and must never touch the water.

**Checks on every run:**
- each rider checks its footing against the built ground and the depth against the wade limit;
- each client confirms that its digest matches the server's;
- the watching copy checks the other horse.

### Rendered channel review

Start an open regional ford and join with two rendering clients. Use different user directories so both clients keep their own screenshots. Use the same commands again after either rider disconnects, or reconnect one client while the other stays on the server to verify the replicated ford digest on the replacement.

```bash
MAP=/Engine/Maps/Entry Tools/server.sh run -PastureFeatures=GroundStreaming,GlobeEntry,StreamFordProbe \
  -GlobeFord -StreamFordShift=240 -GroundNoSave
Tools/server.sh join 127.0.0.1:7777 -PastureFeatures=GroundStreaming,GlobeEntry,StreamFordProbe \
  -StreamChannelReview -UserDir=build/stream-review-one
Tools/server.sh join 127.0.0.1:7777 -PastureFeatures=GroundStreaming,GlobeEntry,StreamFordProbe \
  -StreamChannelReview -UserDir=build/stream-review-two
```

After the ford rides, both riders follow the bank across the longitudinal tile seam and back. The probe checks footing, the water material's downstream direction, and matching positions, depth tint and foam on both rendered mesh sections at the seam. Each renderer must observe hoof impacts from both horses. Compare the `StreamFord_Impact` and the two `StreamFord_Along*` screenshots under each client's `Saved/Screenshots/`. A headless run cannot substitute for this check.

To refresh the material alone, run `Tools/StreamFord/apply_flow.py` with Unreal's Python commandlet. The full Pine Valley import applies the same material changes.

## Offline

```bash
Tools/StreamFord/build.sh
build/stream-ford 73 3x2 obj build/stream-ford.obj
blender -b --python Tools/StreamFord/preview.py -- build/stream-ford.obj ValidationCaptures/Local/stream-ford.jpg
```

The tests check the following:
- **Fit:** the stream fits a 3 × 2 field on 20 seeds and both presets, with the bed at least 5 cm above the arena floor. A 2 × 1 field is refused with the size it needs.
- **Build order:** patches built alone, in either order, match one whole build. That holds for the ground bit for bit and for the water sheet as a set. The channel lies along the edge between patch rows, so its water spans both.
- **No hidden step:** along the channel the bed changes by at most 0.13 per cm (limit 0.2). No carved facet is steeper than 30.2° (limit about 32°), and the ford's approaches stay at 14.4° (limit 18°).
- **Ford depth:** the open ford is 22 cm deep against a 35 cm limit; a closed ford is 45 cm deep.
- **Raised route:** with the ford closed and floods of 0, 20 and 35 cm, it stays dry and at least 12 cm above the water. It forks from the main trail on both banks.
- **Ford across a patch edge:** moved across U = 2000 on a 4 × 2 field, both positions build the same in any order. Pine forest planted with the clearances leaves no solid in the landing, its dry approach or the water (37 and 38 solids).
- **Surface:** the bed is gravel and silt, silt lines the edge, meadow lies away from the stream, and the grass is wettest beside the water.
- **Determinism:** identical inputs give the identical digest, and another seed gives another stream.
- **Invalid designs:** each one is refused.
- **Planet:** on planet ground (seed 73, temperate anchor, 3 × 3) the drainage edge runs downhill (116 m to 31 m). The water never rises downstream, the spring sits higher in the simulation than the pond, and the planet patches build the same in any order.

## Limits

- **Field colours.** The ford applies gravel, wet silt and slate colours over the field's meadow and pale dirt. Both mesh builders sample the same weights, so the colours follow the channel across tile boundaries.
- **Movement.** Movement does not slow in water, and a closed ford is closed by depth only. No invisible wall stops a horse wading in; refusing deep water is a movement change.
- **Hoof spray.** Pine Valley's `HoofSpray` is hard-wired to Pine Valley's own stream, so this slice draws its own ripple rings.
- **Small field.** On a field this small the channel is all ramps: spring head, ford taper and pond, with no plain run between them.
- **Shared change.** `UGenerationFieldFeature::GetSource()` lets StreamFord wrap PlanetGround's source. It lands as a separate shared commit on this branch, `551886e`, and belongs with #84.
