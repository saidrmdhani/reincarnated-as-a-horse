# Meadow life

Songbirds, hares and butterflies on every map, each with its own day. On by default, on rendered clients only, and nothing replicates.

- **Agreeing.** The shared clock and a patch's hash say who lives there and where, so every client sees the same creature. The horses everyone sees are what frighten it.
- **Songbirds** hop, peck, look about and perch on rails. A faster horse sends them up from farther away, one after another.
- **Hares** nibble, wash and listen. They press flat first, then bolt and cut hard to one side.
- **Butterflies** feed, bask and get carried by the wind and by a passing horse.
- **Rules.** [`Meadow.h`](../../Source/HorseGame/Features/MeadowLife/Meadow.h) poses every part in plain C++.

Rebuild the meshes and sounds with `Tools/MeadowLife/rebuild.sh`. Test the rules with `Tools/check MeadowLife`. Film the creatures with `SCENES=birds,hare,butterflies,perch ./Tools/RideFilm/film.sh <label>`.
