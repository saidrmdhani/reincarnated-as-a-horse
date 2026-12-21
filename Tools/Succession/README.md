# Succession

The living surface has a history (P0 session 05, [#37](https://github.com/fbal98/reincarnated-as-a-horse/issues/37)). Trees belong to related families and pass through life stages, from seedling to rotting log. Meadow cover dries out, recovers and is grazed. Long-term soil, moisture and light drive all of it. The slice is opt-in: `-PastureFeatures=GenerationField,Succession`.

## What the rider sees

- **A ride across biomes.** On `-FieldPatches=6x1`, each 10 m patch is one biome: woodland clearing (B02), mixed forest (B02), prairie (B03), Mediterranean scrub (B05), freshwater marsh (B06) and riverside woodland (B04). The trail stays clear of every trunk, log and snag, and the horse collides with what stands.
- **Families, not random trees.** Trees in one 12 m stand share a lineage. Seedlings inherit their parent's trunk form, roots, branch tiers and crown. A wet bank and a dry slope of the same stand still look related.
- **Ages and decay.** Seedling, sapling, adult and old crown. A tree dies, then becomes a dead crown, a hollow or charred snag, a fallen log, a nurse stump and finally nothing. Logs fall away from the trail. Fungus appears on rotting wood. Burnt broadleaves can resprout.
- **Grazing.** Press **M** at walking speed to graze, at most one bite every 2 s. The server checks the bite and crops the grass within 1.4 m. It also eats the nearest flower or seedling, and that plant stays gone for every player and across restarts. A second bite in the same place in the same season is refused.
- **Weather does not relabel biomes.** A dry summer browns the meadow and kills some plants. The biome changes only after many seasons of drought, and even then the founding biome decides where trees stand. Plants that died are replaced by new plants with new ids.

The art is placeholder. Living trees and cover use the existing meadow, woods and BiomeRecipes meshes. Snags, logs and stumps are tinted stand-ins.

## Try it

```bash
./Tools/Succession/build.sh                       # Offline tests and the route table, ~5 s, no engine.
build/succession history 6x1 40                   # Drought, gale and fire, season by season.
~/.local/opt/ue-run ./Tools/test-unit.sh HorseGame.Succession
EXTRA_ARGS="-FieldPatches=6x1 -SuccessionNoSave" ~/.local/opt/ue-run ./Tools/test-server.sh GenerationField Succession SuccessionProbe
~/.local/opt/ue-run ./Tools/Succession/test-session.sh   # Two riders, a late joiner, then a host restart.
./Tools/server.sh run -PastureFeatures=GenerationField,Succession -FieldPatches=6x1 -SuccessionScenario=History
```

Server flags:

| Flag | Meaning |
| --- | --- |
| `-SuccessionRoute=0` | Use the field's own wetness everywhere instead of the six-biome route. |
| `-SuccessionSeasons=N` | Start N seasons into history (default 8). |
| `-SuccessionScenario=Drought\|Storm\|History` | A two-year drought, a gale in the forest and a fire in the scrub, or all of them. |
| `-SuccessionSeasonSeconds=S` | Advance one season every S seconds (default: never). |
| `-SuccessionFile=PATH` | Ledger file (default `Saved/Succession-SEED.txt`). |
| `-SuccessionNoSave` | Keep history in memory only. |

Console: `Succession.Advance [N]` on the server and `Succession.Readout` on any peer.

## How it works

Everything is in [Succession.h](../../Source/HorseGame/Features/Succession/Succession.h). The header uses only the C++ standard library and the deterministic maths from `genfield`.

- **The ledger is the history.** The `Ledger` holds the season, the climate spells (drought or wet years), the disturbances (graze, burn, flood, windthrow, clear) and the removed ids. The `Grower` derives every patch from the field, the registry, the settings and the ledger. The result is a pure function of those inputs, so peers agree without sharing meshes. Ids never reroll: a founding tree keeps its site id, and a recruit gets a new id from its site and generation.
- **Habitat.** Long-term moisture is the field's wetness plus an exponential average of the spells (16 seasons). A biome changes only when long-term habitat leaves its window by a margin. The founding biome places sites through `biome::Planner`, so trails, keep-outs, overrides and spacing are the same as BiomeRecipes.
- **Light.** Crowns of surviving trees shade the ground. A burn or windthrow opens the canopy, which closes again over 40 seasons.
- **Replication.** The server replicates the ledger. Each client rebuilds it, checks its digest against the server's, and grows the patches on a background task. The final log line `Succession built: ... digest D` must match on every peer.
- **Persistence.** The ledger is saved as text with an FNV checksum. Removed ids are also saved next to it in GroundStreaming's `streaming::saveEdits` format (`.removed`), as a per-tile index. Each file is written to `.tmp` and moved into place, the ledger first. A missing, damaged or stale `.removed` file is reported and rewritten from the ledger. If the ledger itself is missing after a crash, the complete `.tmp` is used. A ledger that fails its checksum or names another seed is moved to `.refused`, and the server starts fresh.

## Sibling API

Register on every peer, from your feature's `Initialize`, before the first plan:

```cpp
#include "Features/Succession/SuccessionActor.h"

succession::Family Palm;
Palm.name = "DatePalm", Palm.group = succession::Group::Broadleaf, Palm.crown = succession::CrownForm::Spreading;
Palm.wetOptimum = 0.3, Palm.drought = 0.9, Palm.height = 1200;
SuccessionArt::Registry().addFamily(Palm);

succession::Biome Oasis{"Oasis", "B07", succession::mediterraneanPreset(), {{"DatePalm", 1}}};
Oasis.minWarmth = 0.8, Oasis.minMoisture = 0.4;
SuccessionArt::Registry().addBiome(Oasis);   // Classified before the fallback.
```

The registry digest is part of every plan digest, so a peer that registered differently fails the digest check.

On the server, record a persistent disturbance at the current season (#43 fire and storms, #39 floods):

```cpp
succession::Disturbance Fire;
Fire.kind = succession::Disturb::Burn, Fire.x = X, Fire.y = Y, Fire.radius = 600, Fire.intensity = 1;
FString Why;
if (!ASuccession::Find(GetWorld())->Disturb(Fire, Why))
    UE_LOG(LogTemp, Warning, TEXT("%s"), *Why);
```

`Settings::habitat` lets #38 supply a real warmth. In the game, set `SuccessionArt::SettingsHook()` on every peer to adjust the settings each plan grows from (it receives the field), and add names to `SuccessionArt::ClaimedFamilies()` to draw those families' living trees yourself: Succession still grows them, keeps their ids, stages and collision, and draws their dead stages. Clear both when your feature goes away.

`Settings::habitat` must be a pure function of position and identical on every peer. Read the results through `ASuccession::Lives()`: each `PatchLife` has trees, cover, logs, shelter, render batches and drift emitters. `Batch::asBiome()` returns a batch in BiomeRecipes' format for MeadowCover (#64) and WoodlandCover (#66).

## Budget

On a 6 × 1 field at season 8: 6 patches, 10 trees, about 4,000 cover instances and 11 solids. A full regrow of the 6 × 1 field takes 0.4–0.6 s on a background task, from season 8 to season 4000 and with 1,000 disturbances. The game thread only swaps components. A late joiner receives the whole ledger in one update, which UE caps at 64 KB, so the ledger holds at most 512 disturbances and 512 removals (about 40 KB).

## Limits

- Snags, logs, stumps and fungus use tinted stand-in meshes until the art is imported. Seasonal leaf drift and seed pods are data only and are not rendered.
- Light comes from crowns only, not from terrain.
- Biome edges are hard at the 10 m patch borders.
- Every ledger change regrows all patches and recreates their components.
- **M** is a new key binding. G was taken by PaddockMouth's bite. The reserved-keys list in `docs/slices.md` is a shared file and does not list M yet.
- Grazing is allowed only at walking speed or slower.
- A full ledger refuses further bites and disturbances. Old grazing is not compacted yet, so a long-running server fills its ledger after 512 accepted bites.
- The probe does not check that a client stands on a log or stump collider.
- The in-engine reload uses GroundStreaming's save format but not its streaming actor. Streaming is exercised in the offline test.
- 80 FPS on a rendered client has not been measured yet.
