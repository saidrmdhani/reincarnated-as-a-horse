# Ground stir

Loose ground on every map, for a horse to disturb. On by default, on rendered clients only, and nothing replicates.

- **Pieces.** Stones, cones, sticks and leaves lie where their ground's hash puts them. Hooves kick them, roll them and leave them where they stop. Trees drop a few more over time.
- **Torn ground.** A hoof that strikes hard, brakes or slides throws turf and soil, and a slide leaves a furrow.
- **Dust.** It hangs over dry ground, drifts with the wind and thins out. Wet ground gives none, and snow puffs up white.
- **Rules.** [`Stir.h`](../../Source/HorseGame/Features/GroundStir/Stir.h) holds how a piece flies, bounces, rolls and falls asleep. Pieces come from fixed pools around the view.

Rebuild the meshes with `Tools/GroundStir/rebuild.sh`. Test the rules with `Tools/check GroundStir`. Film the result with `SCENES=stop,hooves ./Tools/RideFilm/film.sh <label>`.
