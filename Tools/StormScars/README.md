# StormScars

Weather damage and recovery stay visible after a storm (P0 session 05, [#43](https://github.com/fbal98/reincarnated-as-a-horse/issues/43)). A flood, drought, surge, lightning strike, gale, tornado, fire or landslide leaves marks on the field that change the ways across, then heal over hours of hazard time. The server owns a ledger of hazards. Every peer, including late joiners, derives the same scars and collision from that ledger. The slice is opt-in: `-PastureFeatures=...,StormScars`.

Inventory: B20 (burn scar and recovery), H01 (flood), H02 (drought), H03 (surge), H04 (lightning), H05 (gale), H06 (tornado), H07 (wildfire), H11 (lost bridge kit) and H12 (danger sounds, through Weather's `USoundscape`).

## What the rider sees

| Hazard | While it lasts | What it leaves | Ways across |
| --- | --- | --- | --- |
| Flood (H01) | The creek rises up to 35 cm. Brown water covers the low banks. | A silt stain and a debris line, fading over about 150 h | The ford is too deep to wade at the peak. The raised route stays dry. A strong flood takes the bridge. |
| Drought (H02) | The creek falls by up to 50 cm. Dry tufts appear. | An exposed bed, then the last waterline | The ford's bed is dry ground. |
| Surge (H03) | Water pushes in from the field's edge. | Wrack and wet ground | Low ground and sometimes the raised route are cut for a few hours. |
| Lightning (H04) | A one-shot forked flash and thunder | A scorched strike scar and splinters | The bridge burns if the strike is close. |
| Gale (H05) | Driven spray and bent canopy | Broken branches and a fallen trunk with its root plate | Timber lies across the main trail. A horse can jump it, and the raised route stays clear. |
| Tornado (H06) | A funnel and dust spirals along its track | A track scar and a fallen trunk on it | As for the gale |
| Fire (H07, B20) | A spreading front with smoke and embers | Scorched ground, cooling ash, then pioneer grass | Burned ground. Nothing burns in the water or on wet banks. A fire near the bridge takes it. |
| Landslide | Rolling rocks and a dust plume. Variants: quake (fractures), avalanche and eruption (ash-grey scar). | A bare slide scar and up to 7 low scree rocks | Scree on the ground, low enough to jump, never on the raised route |

**The bridge (H11).** When a hazard takes the span, it does so through BridgeSpan's own damage event. While BridgeSpan holds that damage, StormScars adds four broken deck ends and four snapped posts, plus charred timber after a fire or strike. None of this kit collides. When a rider repairs the span (F), the kit goes on every peer, including after a reload or a rejoin, because the kit follows BridgeSpan's current state and not a stored copy.

**Danger cues (H12).** While a hazard is dangerous, every rider within 60 m hears it from its nearest edge, as spatial sound. Fire crackles, rocks roll, water rushes, wind roars, thunder cracks after a strike, and the ground rumbles in a quake or eruption. The same cue appears as words in the corner of the screen, with a place to go: "Flood to the right, 3 m (rushing water). Safe ground to the left, 4 m". The safe point is the nearest place on the main trail or raised route, or a ring around the rider, that no hazard reaches now or within two hours. Nothing is scripted. The cue reads the same ledger that makes the scars.

The art is placeholder: tinted basic shapes, following the low-poly palette.

## Try it

```bash
./Tools/StormScars/build.sh                 # Offline tests, then every hazard on the water fixture, hour by hour. ~5 s, no engine.
build/storm-scars planet 800                # Hazards the planet simulation sends to the anchor cell.
~/.local/opt/ue-run ./Tools/test-unit.sh HorseGame.StormScars
EXTRA_ARGS="-FieldPatches=3x2 -BridgeSpanNoSave -StormScarsNoSave -StormScarsTestEvents -StormScarsHourSeconds=0" \
  ~/.local/opt/ue-run ./Tools/test-server.sh GenerationField StreamFord BridgeSpan Weather StormScars StormScarsProbe
EXTRA_ARGS="-FieldPatches=6x1 -SuccessionNoSave -StormScarsNoSave -StormScarsTestEvents -StormScarsHourSeconds=0 -StormScarsSeasonHours=1 -StormScarsProbeGrowth" \
  ~/.local/opt/ue-run ./Tools/test-server.sh GenerationField Succession StormScars StormScarsProbe
~/.local/opt/ue-run ./Tools/StormScars/test-session.sh   # Late joiners, restarts, a repair after reload, a refused file.

# Play: every hazard in turn, one hour of hazard time every 20 s.
./Tools/server.sh run -PastureFeatures=GenerationField,StreamFord,BridgeSpan,MeadowLight,MeadowBackdrop,Weather,StormScars -MeadowHour=14 -FieldPatches=3x2 -StormScarsScenario=All
```

Server flags:

| Flag | Meaning |
| --- | --- |
| `-StormScarsHourSeconds=S` | One hour of hazard time every S seconds (default 20). 0 holds the clock. |
| `-StormScarsScenario=All\|BridgeFlood\|Fire+Gale` | Hazards the server stages itself, one per hour. Names can be joined with `+`. A restart stages only those its saved history does not already hold. |
| `-StormScarsPlanet` | Hazards from the planet simulation at the field's anchor cell, one planet step every 6 hours |
| `-StormScarsSeasonHours=N` | With Succession: advance the living surface one season every N hours |
| `-StormScarsTestEvents` | Riders may stage hazards and move the clock (probes and the console) |
| `-StormScarsFile=PATH` / `-StormScarsNoSave` | Ledger file (default `Saved/StormScars-SEED-XxY.txt`, one per field layout), or none |

Console: `StormScars.Event <kind> [intensity] [variant]` and `StormScars.Advance [hours]` (on the server, or on a client when the server has `-StormScarsTestEvents`), and `StormScars.Readout` on any peer. No key is bound. M stays Succession's, and F stays BridgeSpan's.

## How it works

Everything that decides anything is in [StormScars.h](../../Source/HorseGame/Features/StormScars/StormScars.h). It uses only the C++ standard library, `genfield`'s deterministic maths and the StreamFord, BridgeSpan and Planet headers. The Unreal adapter is [StormScarsActor](../../Source/HorseGame/Features/StormScars/StormScarsActor.h).

- **Three kinds of change, kept apart.** *Simulated damage* is a hazard in the StormScars ledger. *Human edits* stay in their own slices: BridgeSpan's builds and repairs, and Succession's grazing. *Cosmetic weather* is Weather's presets: a Storm preset darkens the sky and never adds a hazard. The probe checks this.
- **The ledger.** Each event stores its kind, variant, origin (planet, scenario or test), centre, radius, heading and intensity in whole millimetres, millidegrees and thousandths, plus the hour it began. The server accepts an event only on the field, and only when no event of the same kind is active over the same ground. The ledger holds at most 192 events. Each accepted event gets the next sequence number. Piece ids hash the sequence number, the mark and an index, so a later hazard never rerolls an earlier scar.
- **Time.** Each kind has a rise, peak, recede and scar duration in hours. Scars are a pure function of the ledger, the hour, the field, the stream and BridgeSpan's state.
- **Effects on other slices, once.** At a hazard's peak the server decides, once, what it does to other slices, and records the result in the event:
  - BridgeSpan: `ABridgeSpanActor::RequestDamage(Flood or Storm)`. The event keeps BridgeSpan's sequence number, so the kit belongs to that damage only.
  - Succession: `ASuccession::Disturb` as burn, flood or windthrow.

  A reload, a rebuild or a late joiner never applies these again.
- **Collision.** Only fallen trunks and scree collide. Each is a Static, net-addressable `UBoxComponent` named `StormScars_<Mark>_<id>_<box>`, the same on every peer, and it is removed when the piece rots or heals. The box is part of the name, so a piece that moves gets a new collider. With BridgeSpan on, no scar is placed until its site is known. No physical scar is placed on the bridge's deck, ramps or approaches, on the raised route or in the channel.
- **Replication.** The ledger replicates whole, with the hour and the server's digest of the ledger and of the scars it placed for the current bridge state. A client derives the same scars and logs `StormScars placed on client: ... digest D`, which must match the server's.
- **One-shot effects.** A lightning flash and its thunder, or a fracture, play only for a hazard that arrives while the peer is connected. A late joiner sees the strike scar, but no flash.
- **Persistence.** The ledger is saved as text after every change, written to `.tmp` and moved into place. It ends with an FNV-1a 64 checksum. A truncated, altered, reordered, foreign-seed or other-version file, or one with a hazard off this field, is moved to `.refused`, and the server starts with no hazards. If the file cannot be read or archived, the server preserves it and disables saving for that session. After a restart, planet hazards already in the ledger are not proposed again.
- **Water.** The flood and drought move StreamFord's client-side water surface (`AStreamWater`) up or down by the hazard offset at run time. StreamFord's ground and its wade limit are not changed.

## Seams for siblings

- **Planet hazards.** `stormscars::scanPlanet(world, cell, untilStep)` reads `planet::World::events` near the anchor cell and also reports drought and high-water onset from the cell's climate. Storms become lightning plus a gale. Hurricanes become a gale plus a surge, and tsunamis a surge. Quakes, avalanches and eruptions become landslide variants. `localize` turns a report into a sited event on the field.
- **LocalSky (#40).** Not merged here. A local weather tracker can call `AStormScars::Propose` with `Origin::Planet` events. The documented shape is `localsky::Tracker`/`History`/`Record`: a lightning record maps to `Hazard::Lightning`, and gusts above a threshold map to `Hazard::Gale`.
- **Coast (#36).** Not merged here. A surge is sited at the field-edge midpoint nearest the sea and heads inland. A coastline slice only needs to supply that edge and heading to `stormscars::site`.
- **Other hazards.** Add a `Hazard`, its timing, its marks in `scars`, its sound in `soundOf`, and a step in `StormScarsPlan.h`. The offline replay then checks it.

## Checks and the bugs they catch

Offline (`tests.cpp`):

- **Ledger:** refuses a malformed event, an event off the field, the same hazard over the same ground, and more than 192 events.
- **Saved file:** round-trips the ledger exactly, and refuses damaged, truncated, other-seed, other-version and reordered files.
- **Each hazard changes travel:** each hazard in its own region changes a way across as in the table above, then heals.
- **Bridge kit:** the kit appears only for this slice's damage. It returns after a reload of both ledgers, goes when the span is rebuilt, and never appears for someone else's damage. No physical scar lies on the crossing for any hazard, salt or hour.
- **Determinism:** the same ledger gives the same scars, and a later event never changes earlier ids.
- **Danger cues:** cues point at the hazard with the right word, sound and loudness, name a safe place, and do not replay the flash.
- **Succession:** a fire and a gale become Succession's own burn and windthrow. The fire clears the ground cover in the burn, and the cover is back 24 seasons later. Burnt trees stay resprouts in Succession's model.
- **Planet:** the anchor cell's hazards map to the right kinds, on the field, the same on every run.
- **Plan:** the two-client probe's script holds in the core.

Engine:

- `HorseGame.StormScars.EachHazardChangesTravel`: the adapter's terrain gives every hazard a changed way across.
- `HorseGame.StormScars.ReplicationAndNames`: replicated events round-trip, physical names are unique, and command-line flags parse.
- `StormScarsProbe -StormScarsProbeGrowth` (6x1): Succession records the fire and the gale once each, on every client. The burn's cover is gone, then back after 24 seasons.
- `StormScarsProbe`: two clients build the bridge, then the script runs. Each step is judged from that client's own scars and collision:
  - Cosmetic weather, an off-field hazard and a duplicate flood are refused.
  - At the flood's peak, the ford is closed, the span is lost with its kit, and the rider gets a rushing-water cue with a safe place.
  - After the flood: silt, and the ford open again.
  - The repair clears the kit, and the client's trace hits the new deck.
  - The client's own trace lands on the gale's timber and on scree.
  - Fire, strike, surge, tornado and drought each change a way across.
  - After 250 hours, grass is back and the timber collision is gone.
- `test-session.sh`:
  - A late joiner sees the damage without a replayed flash.
  - After a restart, a rider's hazard is refused without test events.
  - Destroy, reload, rebuild and rejoin leave no stale kit or collider.
  - The world's own flood takes the repaired span.
  - A truncated file is refused. If a previous .refused backup exists, both damaged files survive and saving stops for this session.

Add `-StormScarsViews` to a rendered bridge probe client to capture each step in `ValidationCaptures/Local/StormScars`. Keep screenshots off during timed runs.

## Limits

- **Not placed:** fallen walls and torn roofs (H08, H09). The field has no buildings yet.
- **Drought and Succession:** a drought lowers the creek but does not add a Succession dry spell, so the meadow does not brown with it.
- **Fire and the bridge:** BridgeSpan has only Flood and Storm causes, so a fire or strike that takes the span is recorded as Storm.
- **Saved files:** StormScars, BridgeSpan and Succession save separately. If only some of the files are restored, the others no longer match: a disturbance may be missing from Succession, or a new BridgeSpan damage can reuse a sequence number a loaded hazard recorded and show its kit.
- **The ledger is capped at 192 hazards and never pruned.** Healed hazards stay in it. A server that reaches the cap stages no more until the file is removed.
- **Planet hazards refused as already active** are proposed again after a restart, and may then be accepted at the new hour.
- **Planet hazards:** they are rare at the anchor (4 in 800 steps). `-StormScarsPlanet` is for long sessions, and the scenario is for trying it.
- **Water offset:** the flood's water surface is a client-side offset of StreamFord's mesh. Physical wading depth on the ford is StreamFord's own and does not rise with the flood. The travel report, the cues and the probe use the hazard's depth.
- **Art:** placeholder shapes, sounds borrowed from Weather's soundscape, and no particle systems.
