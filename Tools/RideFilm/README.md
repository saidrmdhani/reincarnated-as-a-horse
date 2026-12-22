# Ride film

The same scripted ride, filmed frame by frame, so two builds can be compared.

```bash
SCENES=stop,ride ./Tools/RideFilm/film.sh after   # leave SCENES out for all of them
./Tools/RideFilm/compare.py before after          # side by side, normal speed then quarter speed
```

- `film.sh` runs `PineTrail` with `-UseFixedTimeStep -FPS=120` and presses real keys, so every build gets the same input on the same frame. It waits for the GPU lock.
- Each film is an `.mp4` and a `.csv` with the hooves, trunk, head and tail on every frame. Both go to `ValidationCaptures/Local/ride`.
- To film an older build, copy this slice's `Source` and `Tools` folders into a checkout of it. The scenes with creatures need Meadow life, and move along the valley until one has a clear view of it.
- Scenes are in `RideFilm::Scenes()`. The parts that play again slowly are in `compare.py`.
- `WEATHER=Storm` films another sky.

The film shows how it moves. `perf-check.sh` shows how fast it runs.
