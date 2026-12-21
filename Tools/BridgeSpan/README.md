# BridgeSpan

A shared timber bridge over the [StreamFord](../StreamFord/README.md) channel, with a physical span, cosmetic dressing and a saved, server-owned history. This is [#31](https://github.com/fbal98/reincarnated-as-a-horse/issues/31): inventory M17 to M21, R13 and R19.

## What it builds

`bridgespan::locate` reads the carved stream once and fixes a **site** 320 cm downstream of the ford:

- the centre on the channel, and the axis across it from bank A (StreamFord's −across side) to bank B;
- the deck's half span, which reaches each **seat** where the bank stands at least 10 cm clear of the highest flood across the whole deck width;
- the deck top: the higher seat plus 8 cm, and at least 42 cm above the highest flood (the 22 cm slab plus 20 cm of clearance);
- each **abutment**, a straight ramp from the seat down to the lowest ground across its width at the foot, 11° at most.

Everything physical is stored in whole millimetres, so the saved file and the replicated copy round-trip exactly. On the test field (seed 73, 3 × 2) the span is 6.2 m in 6 bays, the deck top is 153.6 cm against a 111.6 cm flood, and both ramps run 1.6 m.

| Part | Inventory | Physical | Cosmetic |
| --- | --- | --- | --- |
| Deck bay | M17 | One slab per bay, tiling the span exactly | Four boards per bay with small offsets and tints |
| Side rail | M18 | A wall from the deck to the rail top, per bay and side | A top and a middle beam per bay and side |
| Capped post | M19 | — (inside the rail wall) | One post per bay boundary and side (bays + 1), each with a cap |
| Sloped bank abutment | M20 | A pitched box per bank, kept when the span is lost | A stone facing |
| Lantern head | M21 | — | A glowing head and an iron roof on each of the four end posts |
| Debris | R13 | — | Six boards on the banks downstream of a lost span |

`physical()` is the only collision. `cosmetic()` varies with a look seed and never touches it; a test changes the seed and compares the physical digest.

## History

The server owns every build and every damage. Each accepted event gets the next sequence number and the session clock's tick.

| Phase | Build | Damage |
| --- | --- | --- |
| Unbuilt | → Intact (generation 1) | refused: nothing to damage |
| Intact or Rebuilt | refused: **duplicate** | → Missing (debris from this event) |
| Missing | → Rebuilt (next generation) | refused: nothing to damage |

Refused requests change nothing and are not recorded. `Ledger::replay` accepts only the next sequence number, so a reordered or gapped history, or one that would contain a duplicate build, is refused whole. `weather(seed, site, day, chance)` decides disaster damage from the seed alone, and the result is recorded like any damage, so a replayed history meets the same floods.

**Stable ids.** Span parts carry the build generation in their id, and debris carries the damage's sequence number. A rebuilt span therefore has new ids and new component names. After a tile reload, a tile takes only the parts of the current state: never the old bridge, never stale debris. Each part has one owning tile, the GroundStreaming tile of its centre, so no post appears twice whichever abutment loads first.

## Saved file

`Saved/BridgeSpan-SEED-SITE.txt`, or `-BridgeSpanFile=path`. When the default file is missing, the server copies matching history from the old seed-only file and leaves that original intact. The server loads it before any bridge collision exists, and saves after every accepted event.

```
BridgeSpan 1
version 1
seed 73
site 28250 10863 0 1000000 3107 1800 1536 220 1116 1600 1600 1241 1293 1050 100 120 6
event 1 12 build rider 1
event 2 40 damage flood 0
event 3 55 build rider 2
end 4faa0877185002e0
```

`end` is the FNV-1a 64 of every byte before it, as in GroundStreaming's edit file. A file is refused whole, moved to `.refused`, and the site starts unbuilt in these cases:

- the file is truncated or altered;
- it was made for another format, geometry version or seed;
- its site no longer matches the channel (the stream moved);
- its events would not replay in order.

Saving writes `.tmp` and moves it over the file, so a crash leaves the old file or the new one.

The Planet journal (`Saved/Planet-v2-SEED.txt`) is separate: it records the globe's bridge marker, not this span.

## In the game

```bash
./Tools/server.sh run -PastureFeatures=GenerationField,StreamFord,BridgeSpan -FieldPatches=3x2
./Tools/server.sh join 127.0.0.1:7777 -PastureFeatures=GenerationField,StreamFord,BridgeSpan -FieldPatches=3x2
```

Ride to either bank. Within 11 m of the site the prompt shows **F: build the bridge**, or **F: repair the bridge** when the span is lost. The server answers the rider who asked: built, repaired, already standing (a duplicate) or too far. Everyone sees one deck through the replicated history, including late joiners.

| Server option | Effect |
| --- | --- |
| `-BridgeSpanDownstream=cm` | Moves the site along the channel. The site is refused if it would stand on the ford's trail or the raised route. |
| `-BridgeSpanLook=N` | Cosmetic seed |
| `-BridgeSpanFile=path` / `-BridgeSpanNoSave` | Where the history is saved, or no saving |
| `-BridgeSpanTestEvents` | Lets a rider destroy the span through `ServerTestDamage` |
| `-BridgeSpanDamageAfter=s` | With test events: one server test event after that many seconds |
| `-BridgeSpanStorms=P` | Chance per 60 s day that weather takes a standing span |
| `-BridgeSpanCover=PineForest` | Plants BiomeRecipes with the stream's and the bridge's clearances (not beside `BiomeRecipes`) |

**What crosses the network.** The packed site, the ordered history and the look seed. Every peer replays the history and places the same parts:

- the physical span as `UBoxComponent`s, each Static, net-addressable and named `BridgeSpan_<Kind>_<id>`, so a horse standing on the deck replicates it as its movement base;
- the look as one instanced batch per tint, except on a dedicated server.

The server also replicates a digest of the ledger and the physical boxes, so a client that differs can tell.

**Return path.** With the span lost, the deck and rail collision is removed and the abutments stay. The way back across is the ford, or the raised route when the ford is closed. `locate` refuses any site whose footprint would cover either. The game slice keeps the field's ground and never edits it.

**Key.** F is not used by any other slice. The Planet feature's opt-in globe marker keeps B and is unchanged.

## Checks

```bash
Tools/BridgeSpan/build.sh                      # offline tests and the summary
build/bridge-span 73 320                       # the site, the parts of each state, the clearances, a saved file

EXTRA_ARGS="-FieldPatches=3x2 -BridgeSpanNoSave -BridgeSpanTestEvents" \
  ./Tools/test-server.sh GenerationField StreamFord BridgeSpan BridgeSpanProbe
Tools/BridgeSpan/test-session.sh                # restarts, late joiners and a refused file
./Tools/test-unit.sh HorseGame.BridgeSpan
```

The offline tests (`tests.cpp`, g++ with `-Wall -Wextra -Wshadow -Wconversion -ffp-contract=off`) check the following:
- **Site and kit:** the site clears the highest flood, ramps stay within their slope, and the deck fits two passing horses. There is one slab per bay, one rail wall per bay and side, and one post per bay boundary and side, each in its own place.
- **Boxes match the surface:** every deck slab's top is the deck top, and each abutment's top runs from the seat to its foot.
- **Physical apart from cosmetic:** another look seed changes the cosmetic digest only. A wider deck changes the physical one.
- **Duplicate build rejected:** concurrent and repeated builds and repairs are refused, as is damage to a missing span. A reordered history, or one with a duplicate build, is refused on replay.
- **Deterministic replay:** a 500-tick session with riders' edits and seeded weather replays to the same state and digest, re-simulates to the same history, and gives other weather on another seed.
- **Tile reload:** through a real `streaming::Streamer`, the bridge's tiles are evicted while the span is rebuilt and lost again. On return they hold exactly the current state: no old bridge, no stale debris, no collision for a missing span. After a final rebuild they hold one deck with new ids.
- **Abutment order:** the bank A tile is loaded first, then bank B first, then both again after eviction. Each order gives the same parts, collision, planted solids and approach clearance, with no duplicate posts and no tree, rock or log in the deck or ramps. A control without the bridge's clearances does reach the deck.
- **Approaches:** the walking surface along three lanes steps at most 5 cm per 10 cm. With the span lost, the deck's collision is gone and the return route reaches the other bank by the ford (wadeable) or the raised route (dry).
- **Restart:** the history is saved after destruction, restarted from a new stream build, repaired, saved and restarted again, with the same ledger and parts each time. A stray half-written `.tmp` does not affect loading.
- **Corrupt files:** each case above is refused with its reason.

## Limits

- **Tiles in the game.** The game slice runs on the generation field, which is never streamed: its patches are the tiles, and a field rebuild re-places the bridge from the current state. The streamer lifecycle is exercised offline through `streaming::Streamer`.
- **Planet disasters.** Planet floods do not reach this bridge yet. Weather comes from `weather()` when `-BridgeSpanStorms` is set.
- **Art.** Engine cubes in tinted batches stand in for low-poly timber meshes, and the lanterns have no light.
- **Prompt.** The prompt is an on-screen debug line, not a styled HUD widget.
