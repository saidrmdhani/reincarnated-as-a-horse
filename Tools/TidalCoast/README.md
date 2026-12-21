# TidalCoast

A tidal coast carved into the generation field's ground. A spring and a short river run through an estuary with salt marsh, mudflats, tidal creeks, delta fingers, a lagoon and a sand spit. Then comes a curved sandy beach with tidal flats and an offshore shoal, a rocky headland with sea cliffs, stepped shelves and rock pools, and a narrow rocky inlet. Two sea stacks stand offshore, with three more on the horizon. The tide rises and falls on one server clock, and every peer shows the same water. This is #36.

The route, from the arena side:

- **Dunes and beach.** Riders arrive over the dunes onto a pale sand crescent. Breakers roll in toward the shore, and wrack lies along the last high-water line.
- **The low shortcut.** At low water the shelf under the headland's cliffs is dry. It leads past rock pools, round a crest and down to the inlet landing. When the water over the crest is deeper than a horse can wade, invisible walls close across it.
- **The high return path.** A path climbs inland onto the headland ridge and comes down a ramp to the same landing. It stays at least 30 cm above the highest spring tide.

What the tide moves:

- **Water.** One level sheet at the tide's height, wherever the ground is lower and open to the sea. Rock pools keep their own water, and the river keeps its level until the tide rises over it. Colour runs from pale turquoise shallows to deep blue, with foam at the edge.
- **Surf.** Crests, breakers and a foam line where the bed shoals. Every breaker faces rising ground.
- **The strandline.** Wrack and kelp on the last high-water line, shells between the last high and low lines, driftwood above the spring line, barnacles on rock between mean sea level and spring high water. Items move when those lines move by 2 cm or more.
- **Sound.** The surf plays through Weather's `Soundscape::AddWater`.

## Use it

Use `-PastureFeatures=GenerationField,TidalCoast` on the server and every client, with `-FieldPatches=4x4` or larger. The coast needs 40 × 40 m. A smaller field logs a refusal and keeps its ground. Add `Weather` for the surf sound. TidalCoast, Watercourse and StreamFord each reshape the whole field, so TidalCoast refuses to start when either of the others is listed.

The server reads:

| Flag | Default | Meaning |
| --- | --- | --- |
| `-TidalCoastAt=` | none | `High` starts at spring high water, `Low` at spring low water. Overrides `-TidalCoastStep`. |
| `-TidalCoastStep=` | `0` | Start at this tide step. |
| `-TidalCoastRate=` | `1` | Seconds per step. `0` holds the tide. |
| `-TidalCoastSeed=` | field seed | Strandline items and wall ids only. The layout, relief and tide stay the same. |

One tide cycle is 132 steps. Springs come round every 1320 steps, and the whole pattern repeats every 2640.

With `PlanetGround` also listed, the coast faces the planet's drainage at the field centre, and the tide comes from that point on the sphere. The planet cell also sets the tidal range, the river's fill and the wave energy. If the drainage points back toward the arena's starts, the coast turns to face ±Y, so riders still arrive over land. Without `PlanetGround`, the authored site faces +X.

Try it:

```bash
EXTRA_ARGS="-FieldPatches=4x4 -TidalCoastAt=High -TidalCoastRate=0" ./Tools/test-server.sh GenerationField TidalCoast TidalCoastProbe
EXTRA_ARGS="-FieldPatches=4x4 -TidalCoastAt=Low -TidalCoastRate=0 -TidalCoastProbeLow" ./Tools/test-server.sh GenerationField TidalCoast TidalCoastProbe
./Tools/TidalCoast/test-session.sh   # late joiners while the tide turns
./Tools/TidalCoast/build.sh          # every check offline, no engine
```

Offline, `build.sh --route high|low` prints a route's profile, `--at a q` reads one point, and `--map step` draws the coast as text at a tide step.

### Probe

`TidalCoastProbe` checks each client:

- its ground and tide digests match the server's at the server's current step;
- it has every rim and closure wall the coast plans, with the closure walls blocking only while the shortcut is closed;
- its water actor shows the current step, with surf and strandline items.

Headless clients draw nothing, so the water's look is checked offline.

At high water, the first rider gallops in from the dunes, rides the low route and must be held at the closed shortcut for a second. Its own chest sweep must hit a closure wall. It then turns back and takes the high route to the landing, where its feet must stay dry. The second rider watches and must see it held, then at the landing. A rider that gets past the crest on the inlet's side while the shortcut is closed fails at once. So does one whose feet sink more than 25 cm into the ground, because that client lacks the field's collision.

With `-TidalCoastProbeLow` at low water, the first rider takes the low route straight to the landing. The water over the crest must be wadeable. The second rider must see it cross.

With `-TidalCoastProbeLate`, a client only checks that it rebuilt the server's current step from the replicated clock.

## How it works

- **The tide is the planet's tide.** `coast::Tide` reads `planet::System::tide` at the field's point on the sphere. The moon comes round every 264 steps and the sun every 240, so the two bulges beat into springs and neaps. The level depends only on the sky, the point and the step. Peers, late joiners and both sides of a cube edge agree (tested at a real coastline on the edge between faces 0 and 1).
- **One clock.** The server advances an integer step and replicates it with a tide digest. Clients show that step and log a desync if their digest differs. The seed replicates once, for late joiners.
- **No phantom water.** Water has no collision. Walls stand only where water really is. Rim walls run along the seaward and side rims where the drop is over 60 cm or the water never leaves. Closure walls cross the shortcut's crest from the cliff to the seaward rim, and switch on only while the crest is deeper than 35 cm. Every hollow below the spring high-water line is open to the sea or is a rock pool, the river or the landward ramp's own ground (tested).
- **Rising water can be escaped.** From every point the low route reaches, the ground rises monotonically to the dunes or the landing, and no wall cuts it off. The offline check floods the lattice at 44 tide steps over two cycles and finds no trapped rider. A horse held at the closed crest, from either side, has room to turn its 3 m body round (tested).

## For other slices

### Marsh plants, mangroves and reefs (#39): the coast reading

```cpp
const UTidalCoastFeature* Coast = World->GetSubsystem<UTidalCoastFeature>();
const coast::Reading R = Coast->ReadingAt(Location);
// R.zone, R.ground, R.level, R.tide, R.depth, R.wet, R.phase (0 lowest spring low .. 1 highest spring high),
// R.rising, R.salinity (0 fresh .. 1 open sea), R.exposure (share of the spring-neap window out of water),
// R.waveEnergy (0 calm .. 1 open breaking surf; 0 when dry)
```

`ReadingAt` is read-only and returns the same answer on every peer at the same step. Before the coast exists, it returns a default dry reading. Offline, call `coast::Ground::readingAt(x, y, step)`. `coast::name(R.zone)` names the zone (salt marsh, mudflat, lagoon, reef, rock pool…). `Coast->GetCoast()->tide()` gives the clock itself: `level(step)`, `phase(step)`, `rising(step)`, `lastHigh(step)`, `lastLow(step)`, `exposure(z)`, `highest()`, `lowest()`. `Coast->WaterAt(Location)` returns StreamFord's `stream::Water` (wet, level, depth, current).

### Watercourse (#35): the river mouth

The river's fill, depth and width at the estuary come from `coast::Site::river`, a `coast::RiverMouth`. `coast::fromChannel(channel)` fills one from Watercourse's `course::Ground::Channel`, the answer `UWatercourseFeature::ChannelAt(Location, Reach)` gives. It is tested offline against a real Watercourse network at its spillway. The two slices cannot share one field yet: both reshape the whole field from its centre, and Watercourse checks that the field's ground is its own. Joining them needs a seam where one field hands its outlet to a neighbouring one.

### Shared hooks

None. This slice changes no shared file.
