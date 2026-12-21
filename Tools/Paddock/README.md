# Four Idiots and a Cart

Run `./Tools/Paddock/play.sh host` for a listen server on port 18880. Friends use
`./Tools/Paddock/play.sh join ADDRESS:18880` with the same build. For a dedicated
server use `./Tools/Paddock/play.sh run` and set `BIND` to the interface your
friends can reach. Without BIND the dedicated server uses loopback. Use
`./Tools/Paddock/play.sh join` on the same machine. This opt-in layout uses
Entry and leaves normal launches alone. Select the same FIELD_SEED on every machine.

| Default key | Action |
| --- | --- |
| F1 | Show or hide the controls |
| Q / E | Turn the head left or right |
| N | Tap for a short neigh or hold and release for a louder one. A committed call opens your mouth. |
| G | Bite a nearby grip or offered tail. Tap again to drop. |
| X | Release either end of a hold or withdraw consent |
| V | Kick behind the body |
| F | Flop or stand |
| T / Y | Offer a tow or brace for a launch |
| R | Return to safe ground |
| U | Recover a nearby free prop |
| Home / End | Ask for a field reset or agree / veto |

On a controller, click the left stick to show or hide the Paddock guide. The
triggers turn the head; the left shoulder calls (hold and release for a longer
call), and the right shoulder flops or stands. The left face button bites or
drops, the right face button releases or withdraws, and the top face button
kicks. D-pad left offers the tail and D-pad right braces for launch. Hold the
controller's View / Share button and press D-pad right to return to safety,
left to recover a nearby toy, up to request or agree to a reset, or down to veto.
The bottom face button remains jump and D-pad up/down change gait when View /
Share is not held.

The server checks a bite against the horse's body, the clear path to the grip
and current ownership. It prefers the nearest usable grip; if a closer grip is
blocked or already held, another clear, unclaimed grip within reach can be taken.
The front cart grip pulls and the side grip brakes.
A second bite press drops the held target even if the grip has not yet reached
the rider over the network. Release and self-rescue take priority over a bite
pressed in the same frame.
A kick can nudge a standing horse a little without taking away its controls;
the receiver is briefly protected against further nudges. A stronger launch
still requires the receiver to brace. A rider who is down or recovering is not
given the ordinary nudge.
A field reset has a ten-second window. A veto, timeout or change of riders
cancels the request. Solo resets are immediate. No save data is involved.

To change the Paddock keyboard bindings, open Settings → Paddock Keys, select
an action, then press Enter and the new key. Escape cancels. Movement, menu,
wardrobe and fullscreen keys are reserved; an action cannot share
a key with another Paddock action. To swap two keys, first move one action to
an unused key. Reset Keys requires a second confirmation. The guide and recovery
prompts show the saved bindings. Riding and controller bindings are not yet
remappable here. N remains reserved for calling, which also prevents a recovery
binding from triggering the general neigh outside the Paddock.

## Friday night

Use the [playtest sheet](../../docs/paddock/playtest.md) with four friends who
agree to observation. Start `python3 Tools/Paddock/friday.py` in a separate
terminal. Tell the group only “The field is yours. Stop whenever you like.”
The recorder accepts one observation per line, such as `silent A waited for B`.
Mark prompted activities separately and stop if anyone is trapped. Notes stay
in build/friday. Record unprompted requests separately from actual returns the
next day. Review for identifying details before reporting the decision.

## Verification

[Field and network runner](../PaddockField/README.md) · [Expressions](../PaddockExpression/README.md) ·
[Recovery](../PaddockFlop/README.md) · [Toys](../PaddockToys/README.md)

`HorseGame.Paddock.Mouth.GripSelection` exercises nearest-grip preference,
occupied and blocked alternatives, preserved claims and refusal messages in a
small collision world. `PaddockGripSelectionProbe` adds two real-input riders:
the owner and peer see the other rider's occupied near grip and the selected
free alternative, then an unavailable bite must leave the original hold intact.
The server verifies reach, ordering, clear paths and receipt of the rejected
input. Run the probe on both dedicated and listen servers:

```sh
./Tools/verify.sh --slice HorseGame.Paddock.Mouth.GripSelection --no-perf --probe 'PaddockMouth PaddockGripSelectionProbe' --probe '--listen PaddockMouth PaddockGripSelectionProbe'
```

Include the normal multiplayer Paddock checks below.

Run `./Tools/Paddock/check.sh` on the integrated commit. The stress fixture
stages a loaded cart near the plank and four riders at the controls. Only that
fixture changes the grid. It exercises gripping, calling, a launch, a refused
bite, local rescue, veto, group reset and renewed movement. The second stress
ride adds network delay and replacement. Inspect the gameplay frames in
ValidationCaptures/Local and read the results in build/paddock-*. Automated
sessions cannot establish whether four people enjoyed the game.

To exercise controller events through the multiplayer actions and recovery
checks, run the following after the normal build. The first check uses both a
dedicated server and a listen host; the second stages four riders and includes
a rendered gameplay performance measurement.

```sh
EXTRA_ARGS=-PaddockGamepad ./Tools/verify.sh --slice HorseGame.Paddock --probe 'PaddockExpression PaddockExpressionProbe' --probe 'PaddockField PaddockMouth PaddockFlop PaddockFlopProbe' --probe '--listen PaddockField PaddockMouth PaddockFlop PaddockFlopProbe' --no-perf
python3 Tools/PaddockField/ride.py --stress --flags=-PaddockGamepad
```

`--views --flags=-PaddockGamepad` captures the guide and action views with UI
under `ValidationCaptures/Local`; screenshot readback makes that run unsuitable
for performance measurement. These checks simulate input and do not verify a
physical controller.

`python3 Tools/PaddockField/ride.py --stress --flags='-PaddockGamepad -CheckRumble'`
also verifies that a successful kick requests vibration for its rider.

The nudge check drives the kick key and checks server, rider and observer
movement, target protection and the rider's ability to move afterwards:

```sh
./Tools/verify.sh --slice HorseGame.PaddockFlop --no-perf --probe 'PaddockExpression PaddockFlop PaddockKickNudgeProbe' --probe '--listen PaddockExpression PaddockFlop PaddockKickNudgeProbe'
PROBE_FPS=30 EXTRA_ARGS='-PktLag=80 -PktLoss=5' ./Tools/verify.sh --slice HorseGame.PaddockFlop.KickNudge --no-perf --probe 'PaddockExpression PaddockFlop PaddockKickNudgeProbe'
```

Use a rendered four-player Paddock ride as well; headless movement checks do
not establish how the contact feels or whether it reads from the gameplay camera.

To capture the reaction from a gameplay camera after both probe clients pass:

```sh
FEATURES='PaddockField,MeadowLight,MeadowBackdrop,PaddockExpression,PaddockFlop,PaddockKickNudgeProbe' CLIENT_ARGS='-KickNudgeView -FieldSeed=70 -MeadowHour=16' SERVER_ARGS='-FieldSeed=70 -MeadowHour=16' ./Tools/perf-check.sh
```

The capture is saved under `ValidationCaptures/Local/KickNudge`. Screenshot
readback may hitch, so measure FPS separately without `-KickNudgeView`.

`./Tools/Paddock/remap-check.sh` supplies a non-default set through temporary
command-line overrides, checks recovery on dedicated and listen servers, and
runs the four-player scenario with remapped keyboard events.

This focused probe gives each rider a reachable bale, verifies the server sees
the first grip before the second tap and verifies that the second tap occurs
before the delayed client receives the grip. It also checks simultaneous
release and bite, re-gripping, and peer visibility on dedicated and listen hosts.
After the first release, the probe returns the unheld test bale to its start so
its physics momentum cannot move it out of reach before the re-grip check:

```sh
PROBE_FPS=60 EXTRA_ARGS="-PktLag=150" ./Tools/verify.sh --slice HorseGame.Paddock.Mouth --probe 'PaddockMouth PaddockMouthToggleProbe' --probe '--listen PaddockMouth PaddockMouthToggleProbe' --no-perf
```
