# Water wake

The Pine Valley stream answers whatever moves in it. It runs by default on `PineTrail`, on rendered clients only, and nothing replicates.

- **Waves.** [`Ripples.h`](../../Source/HorseGame/Features/WaterWake/Ripples.h) is a height field of small waves whose cells ride with the current. A hoof sends out rings, a moving leg draws a wake, and a leg that stands still trails a V downstream.
- **Foam.** Broken water turns white, runs off with the current and fades as its bubbles rise.
- **Drops.** A hoof throws water by how hard it breaks the surface or meets the bed. Drops shed themselves as they fly and ring where they land. A lifted hoof drips.
- **Paint.** The component writes slope, height and foam to the `Ripples` texture of the `Stream` material. `RippleAt` places it. Its fourth channel is 0 on every other water, which keeps that water's own rings.

Rebuild the drop with `Tools/WaterWake/rebuild.sh` and the material with `Tools/PineValley/rebuild-stream.sh`. Test the waves with `Tools/check WaterWake`. Film the result with `SCENES=ford,charge,wade ./Tools/RideFilm/film.sh <label>`.
