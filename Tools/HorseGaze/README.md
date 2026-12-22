# Horse gaze

Stare at a friend, signal with a glance or look away, without steering. Naqeeb's head turns while its feet keep a straight course.

## Try it

The feature is on by default in every map, including the Entry arena.

- **Look.** Hold the right mouse button and move the mouse. Moving right looks right and moving up looks up. About 500 pixels reach the edge of the arc. In mouse riding mode the held button works like Alt: the mouse stops steering and the camera swings with the look.
- **Arc.** The look stops at 70 degrees either side, 20 degrees up and 30 degrees down. Moving the mouse back takes effect at once.
- **Release.** Let go of the button to ease home. Opening the Trail Menu or the Rebirth Office, or switching windows, also lets go. A menu never steers the horse.
- **What friends see.** The head turns first, then the neck catches up. The ears turn further toward the look and prick forward. Worn accessories such as the sombrero and crown follow the head. A friend who joins late sees the look you are holding.

## Rules

- The rider sends the look in whole degrees, at most 15 times a second, when its own look changes. Each request carries a number that the server echoes, so the rider knows when the server has caught up. The server clamps every request to the arc and replicates the result to every peer, including the rider. It drops requests beyond 30 a second. If the latest request is not echoed within one second, the rider sends the latest owned look again under the same number, so a slow answer to the first attempt still counts. A changed look gets a new number. A released look stays owned until the server acknowledges neutral. Losing local control discards pending retries.
- A server hold that arrives while the button is down becomes the rider's starting point. The rider does not send its old look back over it.
- The server refuses a look that is not a direction (not-a-number or infinite) and tells the rider why.
- A look is cosmetic. It only turns the `Neck`, `Poll`, `Head`, `Ear_L` and `Ear_R` bones on top of the gait through `UNaqeebMesh::SetTurns`, so it never changes speed, heading, jumps or collision. The gaze adds to Spin jump's head spin and to other slices' turns.

## Server API

Other slices can hold a look on the server. The rider takes over as soon as they look somewhere else.

```cpp
#include "Features/HorseGaze/HorseGaze.h"

if (UHorseGaze* Gaze = UHorseGaze::Find(Horse))
{
    Gaze->HoldToward(CameraLocation); // or Gaze->Hold(-60, 5) in degrees relative to the body
    Gaze->Release();                  // ease home
}
// Every horse that arrives from now on starts with this look held.
World.GetSubsystem<UHorseGazeFeature>()->HoldOnArrival(-45, 0);
```

MeadowReview stages the sombrero's look-back by turning the body. It can switch to `HoldToward` on its staged horse and keep the body on its course.

## Code

| File | Owns |
| --- | --- |
| `Source/HorseGame/Features/HorseGaze/Gaze.h` | Plain C++ arc, mouse steering, easing and bone turns |
| `HorseGaze.h`, `HorseGaze.cpp` | The feature, input, server checks and replication |
| `HorseGazeProbe.h`, `HorseGazeProbe.cpp` | Two-client probes |
| `HorseGazeTests.cpp` | Unreal unit tests on the real rig |

## Tests

```sh
./Tools/HorseGaze/build.sh                     # offline, no engine
./Tools/test-unit.sh HorseGame.HorseGaze
./Tools/test-server.sh HorseGazeProbe
./Tools/test-server.sh --listen HorseGazeProbe
./Tools/test-server.sh HorseGazeRefusalProbe
./Tools/test-server.sh HorseGazeMouseProbe
```

- **HorseGazeProbe.** Every horse arrives holding a glance 45 degrees left. Each rider then looks 60 degrees right through the same path as the mouse, rides through all four gaits and a jump, and lets go. Each client checks its own server-accepted look, its straight heading and the release. The other client checks that it saw the held glance on arrival, the drawn head bone turned right in every gait and in the air, an unchanged heading and the head back home.
- **HorseGazeRefusalProbe.** Each rider asks the server for a look of 170 degrees and then for a look that is not a direction, sweeps the mouse far past the arc and opens a menu while still holding the button. The server must clamp the first request to (70, -30), refuse the second with a reason and stop the sweep at (70, 20). The menu must send the look home without turning the horse. The other client must never see the server look or the drawn head leave the arc.

- **HorseGazeMouseProbe.** Each rider presses the real right mouse button and sends 600 pixels of mouse movement through the player controller. The server must hold the look at 70 degrees while the horse does not turn at all. After the release the head must come home and 250 pixels of movement must turn the horse, so a dead mouse would fail. The other client checks the same.

The first two probes drive the look through the same per-frame path as the mouse, with scripted button and mouse values. The menu check uses the same shown cursor that the Trail Menu and Rebirth Office set. No probe switches windows, so check a window switch mid-turn and the Escape menu by hand. The heading checks confirm that the horse kept its course. The gaze never touches movement, so they guard against future changes.

The probes cannot judge readability. Check by eye from the chase camera at normal play size, bare-headed and under the sombrero and crown, and after releasing the button mid-turn.
