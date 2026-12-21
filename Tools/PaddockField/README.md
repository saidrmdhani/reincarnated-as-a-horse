# Paddock field

The Paddock is an opt-in layout on the Entry map. Its own generated ground, starts and timber rails replace the view of the test arena. The server supplies the same hill, runout, bend, seed and four start positions to bare and dressed sessions. The dressed field applies the MeadowReview clearings and an extra open court for hauling, adds the farm and leaves outfits and camera control to the riders. No planet state is loaded.

## Ride

From the repository root, launch the dedicated host and the clients with the same feature list. Each client needs its own process. Replace the loopback address for another computer.

```sh
scene=PaddockField,MeadowLight,MeadowBackdrop,RideNaqeeb,PaddockMouth,PaddockExpression,PaddockToys,PaddockFlop
PORT=18880 ./Tools/server.sh run -PastureFeatures="$scene" -MeadowHour=16 -FieldSeed=70
# In a second terminal, set scene as above and run
./Tools/server.sh join 127.0.0.1:18880 -PastureFeatures="$scene" -MeadowHour=16 -FieldSeed=70
```

For the empty physics field, omit the four interaction features and pass `-PaddockBare` on all processes. Do not add GenerationField, MeadowReview, MeadowFarm or BiomeRecipes alongside PaddockField. The Paddock owns those placements.

The first clear position in the four-start row wins. Each return checks the horse's full footprint against riders and props. A second row and spare grass positions allow recovery when players park on a start. The rail faces run continuously through the post joins. A horse that crosses the perimeter releases its grip and returns upright without resetting anyone else.

## Motion

The dressed field moves on every rendering peer without replicating anything (`PaddockMotion.cpp`). Gust fronts travel through the grass, flowers and broadleaf and fir crowns (Breeze, driven by the Weather slice's wind). Each of the four riders parts the grass at its feet and leaves a short trampled wake that springs back about a second after it passes. Fair-weather cloud shadows cross the field (`Weather::SetFairShade`), deterministic from server time. Now and then a petal leaves a flower patch or a leaf leaves a broadleaf crown near the camera and drifts downwind: a pool of 18 tiny instances, never more.

## Automated rides

```sh
EXTRA_ARGS=-PaddockPair ./Tools/verify.sh --slice HorseGame.PaddockField --probe "PaddockField MeadowLight MeadowBackdrop PaddockRideProbe" --no-perf
python3 Tools/PaddockField/ride.py --bare --seed 70
python3 Tools/PaddockField/ride.py --seed 70
python3 Tools/PaddockField/ride.py --lag 80 --loss 1 --route flat
python3 Tools/PaddockField/ride.py --fail-rider 3
python3 Tools/PaddockField/ride.py --stress --rejoin-stress
```

The negative run must exit 1 with an injected rider rejection. Each run chooses a free loopback UDP port and records the command settings, revision, server output, individual logs and final result in its own `build/paddock-*` directory. The deadline covers the entire run. Use `--timeout 240` on slower machines. Only processes started by that run are terminated.

In the regular four-rider test, each client must see four distinct player IDs, the replicated gallop, its own jump, matching hill checksum and matching solid digest. The runner disconnects the fourth client mid-ride and checks the other three see precisely one new owner. The fourth client's replacement must report the same scene. Compare the ground checksum across both modes. Bare cover has digest zero. The hill route aims through the MeadowReview crest and reverse angle. The flat route follows parallel lanes. The probe tests joining, movement and replacement, not completion of an entire lap.

`--features` overrides the comma-separated feature list before the probe is appended. `--map` selects the server map. Use Entry for the generated Paddock. `--flags="-Flag -Option=Value"` appends shared settings. Network emulation uses outgoing PktLag in milliseconds and PktLoss in percent on each client.

Use `--views` to capture an untimed ride in ValidationCaptures/Local. Saving lossless frames stalls the game thread, so the two timed stress runs never request screenshots.

The stress route renders one 1920 × 1080 client, keeps three independent peers headless and captures 3,300 frames from the PaddockLive event at a 150 FPS cap. Keep other rendering sessions closed. The runner requires four client passes, at least 20 seconds of gameplay and every rolling 80 frames within one second. Add `--rejoin-stress` to exercise a fresh client after the four initial outcomes.

The stress result includes p99 frame time and **1% low FPS**, calculated as the number of frames in the slowest 1% (rounded up) divided by their combined time. It also reports mean game, render, GPU and RHI timings in the slowest 80-frame window where the CSV provides every sample. These timings help identify where to investigate; the overlapping renderer pipeline means they do not on their own prove a bottleneck. The pass gate remains every rolling 80 frames within one second. The runner rejects missing, non-numeric, non-finite and nonpositive frame times rather than dropping them and joining nonconsecutive frames.
