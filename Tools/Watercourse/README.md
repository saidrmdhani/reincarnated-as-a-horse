# Watercourse

A spring followed downhill through a whole local channel network, carved into the generation field's ground. Two headwaters join at a confluence, the main channel drops over falls into a plunge pool, braids round a reed island, meanders past an oxbow and spreads over a floodplain into a lake. A marsh sits beside the floodplain with a firm, raised edge. The water rises and falls with the seasons, and every peer replays the same steps. This is #35.

The network, from source to outlet:

- **Sources.** A seep, a spring pool, a rill and two headwaters.
- **Upper valley.** A tributary meets the main channel at a confluence. A chute and rapids lead to the falls and the plunge pool.
- **Middle reach.** Braids round a reed island, then a meander with cutbanks, sandbars and exposed roots. An abandoned channel and an oxbow lake lie beside it.
- **Floodplain.** Levees, a terrace, an alluvial fan with a dry wash, a seasonal pool, a flooded meadow, and a marsh with a reed island and a firm edge.
- **Outlet.** A lake drains over the field's rim through a spillway, unless the basin is closed.

Water effects follow each reach's flow direction and stop when a channel is dry:

- ripples, eddies and foam strands on the surface;
- a wake behind a wading horse;
- a splash fan and mist at the falls.

Each water sound plays through Weather's `Soundscape::AddWater`: a trickle, a riffle, rapids, or the falls.

## Use it

Use `-PastureFeatures=GenerationField,Watercourse` on the server and every client, with `-FieldPatches=4x4` or larger. The network needs 40 × 40 m; a smaller field logs a refusal and keeps its ground. Add `Weather` for the water sounds. Watercourse and StreamFord both replace the field's ground, so Watercourse refuses to start when StreamFord is listed.

The server reads:

| Flag | Default | Meaning |
| --- | --- | --- |
| `-WatercourseSeason=` | `Cycle` | `Wet`, `Dry`, `Cycle` (a 120-step wet and dry year) or `DryThenWet` (60 dry steps, then rain) |
| `-WatercourseRate=` | `1` | Seconds per step. `0` holds the clock. |
| `-WatercourseStep=` | `0` | Start at this step. |
| `-WatercourseSeed=` | field seed | Bends and phases only; the field keeps its seed. |
| `-WatercourseClosed` | off | Closed basin: the lake has no outlet, and surplus soaks away. |

With `PlanetGround` also listed, the drainage direction, groundwater, rain, sediment and outlet come from the planet cell under the field. Otherwise the authored hydrology drains along -X, so riders from the arena's starts meet the lake and floodplain first.

Try it:

```bash
EXTRA_ARGS="-FieldPatches=4x4" ./Tools/test-server.sh GenerationField Watercourse WatercourseProbe
EXTRA_ARGS="-FieldPatches=4x4 -WatercourseClosed -WatercourseSeason=Dry -WatercourseStep=150 -WatercourseRate=0" ./Tools/test-server.sh GenerationField Watercourse WatercourseProbe
./Tools/Watercourse/test-session.sh   # a late joiner during a drought
```

### Probe

`WatercourseProbe` checks each client:

- its ground digest and its water-state digest match the server's at the same step;
- it has every bog wall the network plans;
- its water actor shows the effects of the current step, not an older one or the wet initial state.

Headless clients draw and play nothing, so what is drawn and heard is checked offline.

The first rider then trots to the field's floodplain-side rim and climbs straight onto the floodplain, walks up onto the marsh's firm edge and must stand there for a second. To pass, its feet must be within 30 cm of the built surface, with firm footing and dry. It then walks into the bog. Its own chest sweep must hit a bog wall, and it fails if it gets inside the soft ground. The second rider watches and must see the first held at the edge, facing the bog. A horse whose feet are more than 25 cm under the built ground fails at once, because that client lacks the field's collision.

`test-session.sh` runs a drought four steps a second. Once every channel is dry, a third client joins late. It must rebuild the server's current step from the replicated clock alone, with the same walls and no water drawn or played.

## For other slices

### Tidal coast (#36): the channel query

```cpp
const UWatercourseFeature* Water = World->GetSubsystem<UWatercourseFeature>();
const course::Ground::Channel C = Water->ChannelAt(Location, /*Reach=*/200);
if (C.found) { /* C.centreX/Y, C.tangentX/Y (downstream), C.halfWidth, C.depth, C.bed, C.level, C.fill, C.kind */ }
```

`ChannelAt` returns the nearest channel whose water's edge is within `Reach` cm of the point, using this peer's flow at the current step. Every peer gets the same answer at the same step. Offline, call `course::Ground::channelAt(x, y, flow, reach)` with `ground.flowOf(state)`. For pools, use `Ground::pools()` (spine, radius, level table) and `Ground::levelOf(state, pool)`. `Ground::water(x, y, flow)` returns StreamFord's `stream::Water` (wet, level, depth, current) for any point. The lake's spillway leaves the field along the drainage direction, which is where a coast can take over.

### Strata (#34): the substrate seam

`course::Hydrology::rock` is a `course::Substrate { hardness, exposure }`. Today it holds a constant (0.5, 0.3), or values from the planet cell (stone and sediment) through `fromPlanet`. When Strata lands, fill it from Strata's query at the field centre, in `WatercourseArt::HydrologyFor`. The network reads only `hardness` so far: harder rock gives the chute above the falls steeper banks. `exposure` is carried for Strata but not used yet.

### Upheaval (#42): wrapping the network and filtering its flow

A slice that wraps the network's ground in the field registers `UWatercourseFeature::SetUnwrap`, so the network still counts as applied under it, and may edit the flow every peer shows with `SetFlowFilter` (call `Refilter` when its edits change). Upheaval uses them to dry a reach below a landslide's dam. The water state and its digest are unchanged; `ChannelAt`, `WaterAt` and the water actor see the filtered flow.

### Shared hooks

These come in separate commits, and each module's own tests are unchanged:

- `stream::waterSheetOf(source, layout, region)` in `StreamFord.h` builds StreamFord's water sheet from any source with `water(x, y)`. `stream::waterSheet` now calls it.
- `USoundscape::AddWater(World, Location, Radius, Volume, Pitch)` in Weather returns the looping water sound it starts, or null where audio does not render.
- `p.BodySetupSkipDDCThreshold=4000000` in `Config/DefaultEngine.ini`. Without it, editor and `-game` builds dropped all collision on generation fields of eight or more patches, and horses walked under 3x3, 4x2 and 4x4 fields.

## Offline

```bash
./Tools/Watercourse/build.sh
```

This needs no engine. Each check names the bug it catches:

- Both tributaries reach the same outlet. Levels meet at every confluence and never rise downstream. A 25 cm wet lattice, linked over the falls, connects every perennial reach. The falls end in a deep pool, and the braids' island is dry without hiding a gap in the channel.
- A closed basin keeps its water inland, and the lake does not spill.
- Water is conserved: stored + outflow + evaporated + soaked = initial + rain at every step of a long replay. Drying and rewetting never create water, and water leaves the field only down a carved spillway. A drought empties every channel, and rain fills them again.
- `Ground::catchUp`, which every peer runs as clocks arrive, lands on the same state as a replay from the start through forward jumps, repeats, a rewind and a fresh late join. The state digest tells consecutive steps apart.
- Water sheets stay level to their banks: no edge slants down to the floor.
- Riders from the arena can climb the field's rim: on that side, no rise away from water exceeds 55 cm over a horse's 150 cm chest reach.
- The marsh's walls stay inside its soft ground and ring it without gaps. Its crest is firm, raised above the water and clear.
- Effects and voices follow the flow and stop in a dry channel.
- The network is deterministic in patch order and changes with the seed. It fits the field in eight drainage directions. It builds on planet ground, both at a sea outlet and in an inland pit.

## Limits

- Surf, ice cracking and rain-on-water sounds are not done.
- Wet silt colours are static. They do not dry out or regrow with the seasons.
- Watercourse does not yet give BiomeRecipes a cover mask; reeds and roots are its own dressing.
- The probe's route has only been run on the authored field.
- The dry wash is always dry.
- The spillway can drop steeply over the field's rim when the lake sits high.
- Only the arena-side rim is gentle (17 degrees at most). The other three rims reach about 30 degrees and can stall a horse, so leave the field the way you came.
- Water sheets rebuild when any level moves by a centimetre, which is most steps in a Cycle season. Each rebuild costs about 1.5 ms of water queries, plus building the mesh sections.
- Sound needs `Weather`'s soundscape and its creek sound. Without them, the voices are counted but silent.
- 80 FPS has not been measured yet; the coordinator measures it.
