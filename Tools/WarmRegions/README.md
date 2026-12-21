# Warm Regions

The warm half of the planet blends into the ride (P0 session 05, [#38](https://github.com/fbal98/reincarnated-as-a-horse/issues/38)). The slice reads one rain shadow from the planet: a wet windward coast, a mountain crest and the dry lee beyond it. It lays that shadow along the trail as rainforest, cloud forest, savanna, desert scrub, dunes and an oasis with a salt pan. Water follows the planet's groundwater and drainage. A spring appears only where the planet has a real spring, and a salt pan only in a closed basin.

## What the rider sees

- **A rain shadow, patch by patch.** With the default planet (seed 73, step 240), the trail runs from rainforest (B11) through cloud forest (B11) and the temperate crest to stone desert (B14), dune desert (B13) and an oasis on a salt basin (B13/B14). On `-FieldPatches=6x1` each region gets its own 10 m patch. On `-FieldPatches=4x1` the same six cells share four patches and the ride stays inside the built-in arena.
- **Cover thins gradually.** Broad leaves and tree ferns give way to tufted grass, thorn scrub, spiky shrubs, rosettes and paddle succulents, then to bare sand. Density changes smoothly within a patch. It is driven by rainfall, saturation, warmth, sand and population, not by the region label.
- **Trees only where they can live.** The new families are emergent tree, layered canopy, tree fern, flat-topped thorn tree, swollen-trunk tree, column cactus and oasis palm. They grow through Succession, with its life stages and lineages, and stand only where moisture, warmth and the planet's population allow it.
- **Dunes, pans and sinkholes.** Long dunes appear where sand is deep. Crescent dunes appear on thinner sand, and blowouts where sand meets a little rain. All of them face the planet's wind and stay off the trail. A salt pan fills only a closed basin, and it turns into shallow water in the wet seasons (quarters 0 and 3). Karst ground in dry country can open a sinkhole. Seed 73 has none.
- **Follow the foliage to water.** A spring sits in a hollow off the trail. A split rock stands beside the trail before it, and reeds, grass and palms grow thickest along a seep line that runs from the trail to the pool. Dry patches never get a decorative pool.
- **Collision you can ride.** Dunes and hollows are part of the field's ground, so hooves follow them on every peer. The two halves of the split rock are solid, and Succession's warm trees collide like its other trees.

The art is low-poly vertex colour. The flat sand is one tone, and dune facets brighten toward the crest on the sun's side. The pan's water and crust follow the field's 50 cm lattice, so its edge is stepped.

## Try it

```bash
./Tools/WarmRegions/build.sh                      # Offline tests and the planet ride table, ~6 s, no engine.
build/warm-regions ride 73 240 6x1 8              # Stations, features and one row per patch.
~/.local/opt/ue-run ./Tools/test-unit.sh HorseGame.WarmRegions
EXTRA_ARGS="-FieldPatches=4x1 -SuccessionNoSave" ~/.local/opt/ue-run ./Tools/test-server.sh GenerationField Succession WarmRegions WarmRegionsProbe
./Tools/server.sh run -PastureFeatures=GenerationField,Succession,WarmRegions -FieldPatches=4x1
./Tools/server.sh join 127.0.0.1:7777 -PastureFeatures=GenerationField,Succession,WarmRegions -FieldPatches=4x1
```

Slice verification:

```bash
EXTRA_ARGS="-FieldPatches=4x1 -SuccessionNoSave" ~/.local/opt/ue-run ./Tools/verify.sh \
  --slice "HorseGame.WarmRegions+HorseGame.Succession" \
  --probe "GenerationField Succession WarmRegions WarmRegionsProbe" --no-perf
```

The probe uses two riders. The first rides along the trail past the split rock. It traces both halves of the rock with its own collision, then walks up the seep line into the spring's hollow. The second checks that no dry patch holds a spring or a pool sample. It then climbs the tallest dune and must stand on it, measured with its own collision. Add `-WarmRegionsViews` to a rendered client (`-RenderOffscreen` works) to save its camera at each waypoint to `ValidationCaptures/Local/WarmRegions/`.

Flags, the same on every process:

| Flag | Meaning |
| --- | --- |
| `-WarmPlanetSeed=N` | Planet seed when PlanetGround is not enabled (default 73). |
| `-WarmPlanetStep=N` | Planet step, 61 to 2000 (default 240). |

With `PlanetGround` enabled, its snapshot (`-PlanetSeed`, `-PlanetStep`) is used instead. Console: `WarmRegions.Readout` on any peer.

## How it works

- **Core.** `Source/HorseGame/Features/WarmRegions/WarmRegions.h` is plain C++20 with no Unreal types. It reads the planet, finds the rain shadow, builds the ride, plans each patch's forms and draws it. `Tools/WarmRegions/tests.cpp` checks every acceptance test offline.
- **Planet seam.** `warm::readCell` is the only place that reads the planet. It reads rainfall (`meanRain`), ground saturation (`ground`), warmth (`temp`), sand supply (sediment depth times aridity), relief, population (`plants` where a lineage lives), closed basins (`down < 0` above sea level), springs (high groundwater under low rain) and `karst()`. When #35 Watercourse and #34 Strata land, they should replace the spring, basin, sand and karst lines in this function and nothing else.
- **Rain shadow.** `warm::findRainShadow` scores every crest by windward rain, lee dryness, sand, a basin and a spring. It then walks a windward cell, the crest and one to three descending lee cells along the planet's wind (`windNext`). `profileFromPlanet` samples great-circle legs between those cells, eight samples per patch, so the climate changes continuously along the trail.
- **Ground.** `warm::WarmGround` wraps the field's ground source (the StreamFord pattern). It adds dunes, spring hollows and sinkholes, and lowers the pan to one level. The trail and the field's edges are masked out, so the route stays flat and neighbouring patches meet. Every peer builds the same ground, and the field's checksum covers it.
- **Succession.** `warm::registerWith` adds the warm families and biomes to `SuccessionArt::Registry()`. Each warm biome claims patches through an openness code (`10 + region`) that only the warm habitat produces, so stock biomes never claim a warm patch, and warm biomes never claim a stock one. `warm::applyTo` installs the habitat and the water and rock overrides through `SuccessionArt::SettingsHook()`.
- **Authority.** The server spawns `AWarmRegions` and replicates the ride digest, its plan digest and the Succession life digest it was built from. Every peer plans the same patches from the same inputs. `MatchesAuthority()` is true only when all three agree.

## Seams

- **Succession hooks (separate commit, additive).** `SuccessionArt::SettingsHook()` lets a sibling adjust `succession::Settings` before each plan. `SuccessionArt::ClaimedFamilies()` names the families that a sibling draws itself, and Succession then skips them in its own woods batches. Both are documented in [Succession's README](../Succession/README.md#sibling-api).
- **BiomeRecipes.** Each warm preset is a `biome::Preset` with its own tint. The tint is visual only: changing it leaves every solid and form placement unchanged, and the tests check this.
- **MeadowCover, RockCover and WoodlandCover.** Grass, rocks and the stock trees still come from those slices through Succession. This slice adds only the missing forms.

## Budget

- The planet simulation (depth 4, step 240) takes about 0.2 s on each peer at startup when PlanetGround is not enabled.
- The 4x1 ride draws 2,862 triangles in four patches. Each patch is one procedural mesh section, and the largest patch on the 6x1 ride has 990 triangles.
- The 4x1 ride has two rock-collision boxes and no per-frame work. The actor ticks every 0.2 s only to notice a new season or a new Succession life.

## Limits

- The built-in arena's east wall stands 50 m from the origin. On `-FieldPatches=6x1`, the dune desert and the oasis lie beyond it, so the probe uses `4x1` and refuses goals beyond the walls.
- Regions change at patch edges, because Succession assigns one biome per patch. Cover density blends across them.
- The number of trees is limited by Succession's woodland planner, so a rainforest patch holds about four large trees.
- On seed 73 the crest cell is temperate (14 °C), so that patch uses stock biomes.
- Every process must use the same flags and features. Clients simulate the planet themselves instead of receiving it.
- Floating-point determinism is checked only between processes on the same platform.
- Late joiners and a server restart reuse Succession's ledger and have not been tested separately for this slice.
- 80 FPS on a rendered client has not been measured.
