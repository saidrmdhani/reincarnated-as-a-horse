# Upheaval

Legible, permanent scars after a quake, a slide or an eruption. The server keeps one ordered log of events. At an event's step every peer changes the same ground: rock, channels, shoreline, travel and collision all come from one rebuild. An event that can be seen coming shows its cue first, then an active effect when it lands. Afterwards only the new land stays. This is #42.

| Event | Cue | When it lands | What stays |
| --- | --- | --- | --- |
| **Uplift** (eruption) | Steam rising where the vent will open | Ash column, glowing vent; steam where it rises through water | A cone with a crater rim, a caldera when large, a lava dome; ash and pumice on its shoulders; basalt columns and lava blocks; a new island when it rises in a lake |
| **Subsidence** (quake) | None: quakes give no warning | Dust along the break | A dropped block behind a fresh scarp of bare rock, a dark open fissure; the rock exposed is the site's own (granite, limestone, basalt…) |
| **Avalanche** | Snow smoking off the loaded slope | A snow cloud racing down the fall line | A bare scar, a packed runout pile of snow, snow slabs and buried, snapped trunks |
| **Landslide** | Dust off the slope | A dust cloud over the lobe | A bare scar, a debris lobe with boulders; where it reaches a channel, a dam that closes the reach below or redirects it round its toe through a spill channel, and a pond behind it |
| **Lava flow** | A glow at the vent | Glowing front, ash over the vent | A flow of crust that cools from orange to basalt over 40 steps, clinker and lava blocks, and a geothermal basin at the vent: a mineral pool, a pale sinter rim and fumarole chimneys that keep steaming |

Covers T07 (cone, caldera, crater rim, lava dome, shield slopes), T16 (basalt columns, lava blocks, clinker, pumice), B19 (lava field, caldera, geothermal basin), H08 (slab, snow cloud, buried trees, runout), H09 (quake offset, fissure, landslide, rockfall, blocked reach) and H10 (ash column, glowing vent, lava front, cooling crust, steam). The geothermal basin and its vents are part of the land. Their steam is a separate effect that keeps playing, and it stays apart from an event's one-off burst.

## Use it

Use `-PastureFeatures=GenerationField,Upheaval` on the server and on every client. To get the new island and the dammed reach, add `Watercourse` with `-FieldPatches=4x4`. Upheaval wraps the watercourse's ground, so list it after Watercourse. To read rock, snow, faults and the event history from the planet, add `PlanetGround`.

The server reads:

| Flag | Default | Meaning |
| --- | --- | --- |
| `-UpheavalScript=` | `Showcase` (`Drill` with `UpheavalProbe`) | `Showcase`: one event of each kind, eight steps apart, from step 4. Over a watercourse, an uplift rises in the lake and a landslide closes the rill. `Drill`: the probe's slide and quake. `Planet`: the snapshot's recorded quakes, eruptions and avalanches near the site. `None`: an empty log. |
| `-UpheavalRate=` | `1` (`0.5` with `UpheavalProbe`) | Seconds per step. `0` holds the clock. The clock runs only while someone is connected. |
| `-UpheavalStart=` | `4` | The step of the first event. |
| `-UpheavalPersist` | off | Keep the log in `Saved/Upheaval/Upheaval-v1-<Script>-<seed>-<X>x<Y>.txt`. The file is rewritten whole every 10 steps and after each event, and ends with a line holding the event count and digest. On restart the server continues from it. A journal that is cut short or edited is refused and kept as `.bad`, and a new history starts. |

Console:

- `Upheaval.Trigger uplift|subsidence|avalanche|landslide|lava [X Y]` runs on the server. It adds an event at your horse, or at `X Y`, that lands after its cue. The log refuses an event that is out of order or has its centre within 2 m of the field's rim, and gives the reason.
- `Upheaval.Rescue` asks the server to take your horse out of a place it cannot ride out of. The server refuses ("you can ride out from here") while the horse can still ride to the rim. It also refuses where no event changed the ground ("nothing has happened here"), so a rescue is no shortcut out of an ordinary pond or ledge.

### Rescue and retreat

When an event lands, the server checks every horse. A horse in the event's way, or left somewhere it cannot ride out of, goes to the nearest refuge. A refuge is a reachable, dry, gentle corner clear of every event. The travel map floods from the field's rim. A horse can climb 35 cm and drop 105 cm between corners, and it can wade water no deeper than 35 cm.

### Probe

```bash
~/.local/opt/ue-run ./Tools/verify.sh --slice HorseGame.Upheaval --probe "GenerationField Upheaval UpheavalProbe" --no-perf
```

The drill runs on the default 2 × 1 field:

1. A landslide is announced from step 0 and lands on the stand point at step 40.
2. A quake opens a scarp beside the path at step 48.

The first rider waits on the stand point and must see the cue. When the slide lands, the server must move it to a refuge. Its feet must rest on the ground there. Its own trace at the stand point must hit the raised debris.

The second rider watches from a safe point. It must see the first rider settle at its refuge, then ask for a rescue and be refused without moving.

Each client's field checksum and prop digest (the solids' boxes included) must match the server's with the same events applied. Each client must have seen the active effect land.

The probe fails on:

- a missing cue;
- a rider left under the slide;
- a slide that leaves under 30 cm of debris on the stand point;
- a refuge off the field, or one it cannot ride out of;
- a server that moves anyone who asks;
- a client whose collision lags its terrain.

### Showcase, late join and reload

```bash
~/.local/opt/ue-run ./Tools/Upheaval/test-session.sh
```

The server plays the showcase over the watercourse four steps a second and keeps its journal.

1. Two riders must build what the server built and see events land.
2. After the last event, a third client joins. It must rebuild all six events with no active effect replayed. It must also find the island's rim above the lake, and the closed reach dry below the dam in Watercourse's own flow.
3. The server restarts from its journal. Its field checksum, prop digest and per-tile digests must equal the ones from before, and two fresh clients must match it.

## Offline

```bash
./Tools/Upheaval/build.sh        # about 15 s; add "show" to print the showcase plan
```

Checks, each naming the bug it catches:

- The log: ordering, validation and journal round trip.
- Replays of uplift, subsidence, an avalanche and a cooling lava flow, each changing the land and its materials.
- A landslide that closes the rill, and one that redirects it.
- The new island ringed by water.
- A cold join: the same ground and props, with no witnessed effect.
- Reload: every affected tile equal, built in any patch order, and untouched tiles left as before.
- Retreat or rescue for every showcase event and for the drill.
- Determinism under salt and seed.
- The planet seams: seed 73 depth 4, where the quake at step 874 sends the route from cell 384 round cell 1496.

## For other slices

### Seams: rock, snow, faults

`upheaval::fromPlanet(snapshot, face, cell)` returns a `Site`. It reads straight from the planet snapshot, in the shapes the coming slices will answer:

- **Rock**, Strata's (#34) shape: `RockPoint{rock, hardness, exposure}`. Today it comes from the cell's magma (basalt), karst (limestone), stone (granite), sediment (soil) and otherwise sandstone. Scarps, scars and crater walls take this rock.
- **Snow**, AlpinePass's (#41) shape: `Snow{depth, cold}`. Today it comes from the cell's ice. An avalanche needs snow or cold.
- **Fault**: `Fault{strike, step, cell}`, from the snapshot's last quake within two rings, projected onto the face. A quake's scarp follows it.

When #34 and #41 land, replace the readers inside `fromPlanet`. Nothing else changes. Without PlanetGround, `authoredSite()` gives granite under 80 cm of cold snow.

### Watercourse hook

Upheaval adds a separate commit to Watercourse (#35) with two hooks:

- `SetUnwrap` lets Watercourse accept its network wrapped by Upheaval's terrain.
- `SetFlowFilter` lets Upheaval dry a dammed stretch in Watercourse's flow after every replay. Its sheets, effects and `ChannelAt` then show the dry reach.

See [Watercourse](../Watercourse/README.md#upheaval-42-wrapping-the-network-and-filtering-its-flow).

## Limits

- **Water heights.** Watercourse's own `WaterAt` and footing read its own heights. To Watercourse's footing, the island and the pond still read as the lake and the channel. Upheaval's travel map and `wetAt` are right. Watercourse's state digest ignores the filter.
- **Water effects.** Watercourse's effects follow its flow, so they stop in a dry stretch. Upheaval adds no water sounds. The events have no audio.
- **Rebuilds.** Each event rebuilds the whole field once. On 4 × 4 the terrain takes about 1 ms and the field build about 250 ms.
- **Island size.** The island is small: about 0.6 of the lake's radius. On the built lattice its rim stands about 23 cm above the water.
- **Collision.** Solid props collide as boxes. Props under 35 cm, such as pebbles, clinker and low slabs, have no collision.
- **Planet script.** The `Planet` script is covered offline (`planetSeams`) but not by an engine probe.
- **No coast.** Tidal coast (#36) is not here, so "coastline" means lake, pond and channel shores.
- **Performance.** The 80 FPS rendered check is pending.
