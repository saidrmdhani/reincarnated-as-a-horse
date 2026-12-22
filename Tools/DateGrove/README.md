# Date grove

Follow the Pine Valley trail to its end. Four date palms shade a carpet and a tray of dates. A horse that eats one belly dances.

**Validation previews** · [Art references](../../Art/References/README.md) are stored separately.

[A horse eats a date and dances between the palms](../../ValidationCaptures/DateGrove/date-grove.gif)

## Try it

The grove is available in standard Pine Valley. Pass the DateGrove flag on the server and clients to try the arena fixture.

```sh
./Tools/server.sh run -PastureFeatures=DateGrove
./Tools/server.sh join 127.0.0.1:7777 -PastureFeatures=DateGrove
```

In the arena, the grove stands ahead and to the left of the starts. Walk up to the tray, stand still and press **T** (*tamr* is Arabic for dates).

## Rules

- **Eating.** The muzzle must be within 55 cm of the tray's middle, with the horse standing on the ground. Walking into the stand puts it there. A line above the tray says why a bite is refused.
- **Dates.** The tray holds five bunches and regrows one every 15 seconds. The server hands each bunch to one horse. Late joiners see the bunches that are left.
- **Dancing.** The dance starts on the next beat after the bite and lasts 16 beats at 120 beats a minute. It has hip sways, hip circles, a belly wave and a shimmy. Beats come from server time, so every dancer does the same move together, including for a friend who joins halfway.
- **Leaving.** The dance never takes the controls. Riding off or jumping ends it.

## Code

`Source/HorseGame/Features/DateGrove/` has three plain C++20 headers that build without Unreal.

| File | Owns |
| --- | --- |
| `Dates.h` | Who may eat, the tray's supply and the timing of the bite and dance |
| `BellyDance.h` | Turns of Naqeeb's bones. It solves each leg so the hooves stay planted while the hips move |
| `Palms.h` | The low-poly triangles and where the trunks stand |
| `DateGrove.cpp` | The replicated grove, the component on each horse, the T key and the sign |

The dance reaches the horse through `UNaqeebMesh::Turns` in Ride Naqeeb. It adds to the pose, so outfits move with it.

## Test

The offline tests need only a C++20 compiler. They run the rules and pose the real skeleton through a whole dance at 80 FPS.

```sh
./Tools/DateGrove/build.sh
```

With Unreal, build once and run the unit tests and the two-player probe.

```sh
./Tools/verify.sh --cold --slice HorseGame.DateGrove --probe "DateGrove DateGroveProbe"
```

In the probe, both riders ask for a date from the start and are refused by the client and the server. They ride to the tray, eat, are refused a second date, dance and ride off. Each client also checks that the other horse's hips sway while its hoof stays put.

To check a late join, start a dance with one client, then join with a second. The second client should see the dance on the same beat and the same number of bunches.

## Preview

`preview.py` renders the shipped triangles and bone turns in Blender 5.2. Pass frame numbers after `--` for stills from four cameras, including one that matches the chase camera. `rest_pose.py` rewrites `rest-pose.txt` if the rig changes.

```sh
./Tools/DateGrove/build.sh
blender -b Art/RideNaqeeb/Naqeeb-Bay.blend --python-exit-code 1 -P Tools/DateGrove/preview.py
```
