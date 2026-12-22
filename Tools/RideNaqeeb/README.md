# Riding jump checks

After the horse walks off a ledge, Space can still start one jump for 0.12 seconds
of simulated movement. A jump or landing consumes the opportunity. Upward
launches do not grant an extra jump. The existing double-tap spin can follow a
late jump.

A Space press shortly before landing is queued for up to 0.15 seconds. Opening
the menu or disabling movement input cancels the queued press. A fresh press is
required after controls return.

Holding Space or the controller's bottom button after an accepted jump adds a
small amount of height; a quick tap keeps the original arc. Releasing ends the
extra lift for that jump. Holds do not extend unrelated upward launches. The
double-tap spin remains a separate, higher jump.

Directional input can make a bounded correction in the air. Releasing it leaves
the horizontal momentum already gained rather than immediately stopping the
horse. The server uses the same movement tuning as the predicting rider.

The server checks its own movement history. The rider repeats an
accepted jump input for 0.1 seconds across predicted moves to reduce the
chance that a lost movement packet or a small difference in landing time
erases it. Repeats carry the number of their press, and a press takes off at
most once. Spin requests travel with packed movement and are checked against
the server's simulated takeoff time. Unacknowledged spin moves are repeated,
and a request can trigger only one boost. The packed data adds two bits to each
movement and one byte to moves carrying a spin request or a jump input. The hold bit is replayed
with its move, while the server checks that the horse actually jumped.

This movement protocol requires matching builds and packed Unreal movement RPCs.
The project network version rejects clients using the earlier movement format.

```sh
./Tools/verify.sh --slice HorseGame.RideNaqeeb --probe "CoyoteProbe" --probe "SpinJump SpinJumpProbe" --no-perf
./Tools/verify.sh --slice HorseGame.RideNaqeeb.JumpHeight --probe "JumpHeightProbe" --probe "--listen JumpHeightProbe" --no-perf
./Tools/verify.sh --slice HorseGame.RideNaqeeb.AirControl --probe "CoyoteProbe" --probe "SpinJump SpinJumpProbe" --no-perf
./Tools/verify.sh --slice HorseGame.RideNaqeeb.AirControl --probe "AirControlProbe" --probe "--listen AirControlProbe" --no-perf
PROBE_FPS=30 EXTRA_ARGS="-PktLag=80 -PktLoss=5 -AirControlCorrections" ./Tools/verify.sh --slice HorseGame.RideNaqeeb.AirControl --probe "AirControlProbe" --no-perf
PROBE_FPS=30 EXTRA_ARGS="-PktLag=80 -PktLoss=5" ./Tools/verify.sh --slice HorseGame.RideNaqeeb.JumpHeight --probe "JumpHeightProbe" --probe "JumpBufferProbe" --no-perf
./Tools/verify.sh --slice HorseGame.RideNaqeeb.LandingWindow --probe "JumpBufferProbe" --probe "--listen JumpBufferProbe" --no-perf
PROBE_FPS=30 EXTRA_ARGS="-PktLag=80 -PktLoss=5" ./Tools/verify.sh --slice HorseGame.RideNaqeeb.LandingWindow --probe "JumpBufferProbe" --no-perf
PROBE_FPS=30 EXTRA_ARGS="-PktLag=80 -PktLoss=1" ./Tools/verify.sh --slice HorseGame.RideNaqeeb.CoyoteJump --probe "CoyoteProbe" --no-perf
PROBE_FPS=30 EXTRA_ARGS="-PktLag=80 -PktLoss=5" ./Tools/verify.sh --slice HorseGame.SpinJump --probe "CoyoteProbe" --probe "SpinJump SpinJumpProbe" --no-perf
PROBE_FPS=30 EXTRA_ARGS="-PktLag=80 -PktLoss=5 -CoyoteCorrections" ./Tools/verify.sh --slice HorseGame.RideNaqeeb.SpinMove --probe "CoyoteProbe" --no-perf
./Tools/verify.sh --slice HorseGame.RideNaqeeb.JumpHeight --probe "JumpReliabilityProbe" --probe "--listen JumpReliabilityProbe" --no-perf
PROBE_FPS=30 EXTRA_ARGS="-PktLag=80 -PktLoss=5 -JumpReliabilityCorrections -JumpReliabilityServerEarly" ./Tools/verify.sh --slice HorseGame.RideNaqeeb.JumpHeight --probe "JumpReliabilityProbe" --probe "--listen JumpReliabilityProbe" --no-perf
# Optional, strict flag-level observation; it may fail when no qualifying retry arrives.
PROBE_FPS=30 EXTRA_ARGS="-PktLag=80 -JumpReliabilityServerEarly -JumpReliabilityRequireGroundedRetry" ./Tools/verify.sh --slice HorseGame.RideNaqeeb.JumpHeight --probe "JumpReliabilityProbe" --probe "--listen JumpReliabilityProbe" --no-perf
python3 Tools/RideNaqeeb/protocol-check.py
```

For an optional gameplay-camera image, run:

```sh
FEATURES=JumpHeightProbe CLIENT_ARGS=-JumpHeightView ./Tools/perf-check.sh
```

Screenshot readback can hitch; measure performance separately without `-JumpHeightView`.

The air-control probe jumps once without directional input and once with a
short sideways stick input while airborne. It compares the rider's displacement
at the apex and landing with the authority's measurements. `-AirControlCorrections`
forces server corrections during that scenario.

The ledge probe checks that each rider can jump after leaving the platform, the
other rider sees the jump and spin, an expired input causes no server jump and
the server rejects a subsequent boost request. The automation test checks expiry, saved-move replay,
landing and upward launches.

The landing probe uses real simulated key events and verifies the predicted
and server takeoffs, then checks that both the menu and ignored movement input
cancel a queued jump. It runs on dedicated and listen servers.

The jump-reliability probe sends four separate ordinary presses, then two more
under a test ceiling. Each sampled press must yield one owner jump request and
exactly one authoritative takeoff and landing. It next samples a fresh edge
while falling outside coyote time, observes the owner's buffered input
consumption through `JumpInputConsumed` on the ground in the baseline case,
and checks exactly two server takeoffs and landings occurred
for the starter and buffered presses together. A separate fresh press follows
after a quiet 1.2-second window; a fresh press within the 0.1-second retry
window remains untested.

The ceiling clears the collision torso by 2 cm and the probe checks its trace
on both peers and requires an early server landing. `-JumpReliabilityServerEarly`
deliberately gives a remote owner 15 cm clearance (9 cm with forced corrections to keep the first airborne press within the buffer) while the server has 2 cm; a
listen host uses its authoritative 2 cm geometry. This may exercise a server
landing before its owner, but it does not establish that a retry-marked move
arrived at the grounded server. Logs include each sampled edge, owner and server
movement transitions, counters, ceiling clearance and mode transitions observed
during replay. Local movement transitions are diagnostic observations: a
correction can produce one outside the replay flag.

`-JumpReliabilityRequireGroundedRetry` is an opt-in stricter remote-owner check.
The server arms a baseline before the two buffered-round presses. It must decode
an actual jump-flagged move while grounded after observing both takeoffs and both
landings, then report that no additional takeoff occurred after another 0.25 seconds
of server-simulated movement. The probe fails on its existing 45-second timeout if
the qualifying flag or confirmation never arrives. The listen host does not send
remote moves and is exempt; the listen client's remote owner still checks it.
This is a flag-level observation: it does not identify a jump action or its carrier,
or force loss of the first move. `HorseGame.RideNaqeeb.RepeatedPress` checks that a
numbered repeat cannot jump twice. A future deterministic loss test needs an opt-in
hook that drops the selected first carrier; the current probe has no such hook.

`-JumpReliabilityCorrections` requests forced corrections, enables Unreal's
correction logging and requires a remote owner to observe a pending correction.
In that scenario a buffered request consumed through coyote grace is recorded
as a separate outcome, not evidence of grounded buffer consumption. Corrections
must not create new grace merely by changing the client's movement mode; grace
already present in a discarded prediction timeline remains an open edge case.
The probe reports when an unacknowledged jump move was present at that point;
it cannot prove that particular move was replayed. A listen host cannot receive
an owner correction. `JumpInputConsumed` observes the actor's local call to
`Jump()`, not whether movement accepted that request or whether a later server
takeoff was caused by it. `-JumpReliabilityMoves` logs each decoded remote move
on the authority, including timestamps, flags and jump state immediately before
the engine checks jump input, as well as the owner's timestamp at consumption.
This records a move sequence rather than assuming a missing jump was packet
loss. The local listen host does not send remote movement RPCs.

Correction replay uses each saved move's gait, steering and facing, then
restores the current controls before the next move. The ledge probe checks that
gallop remains selected through its correction scenario.

With `-CoyoteCorrections`, the probe forces server corrections and requires each
rider to replay a saved spin move successfully.

## Controller checks

The controller probe sends simulated stick and button events to riders on both
server types. It checks the dead zone, movement, gait, jump and spin, camera
look and view cycling, menu suppression, and switching between input devices.
These checks do not replace a test with a physical controller.

```sh
./Tools/verify.sh --slice HorseGame.RideNaqeeb --probe "GamepadRideProbe" --probe "--listen GamepadRideProbe" --probe "MouseRideProbe" --no-perf
PROBE_FPS=30 EXTRA_ARGS="-PktLag=80 -PktLoss=5 -ini:GameUserSettings:[Riding]:InvertStickLook=True -ExpectInvertedStick" ./Tools/verify.sh --slice HorseGame.RideNaqeeb --probe "GamepadRideProbe" --probe "--listen GamepadRideProbe" --no-perf
PROBE_FPS=240 EXTRA_ARGS="-ProbeKeyboardJump" ./Tools/verify.sh --slice HorseGame.RideNaqeeb --probe "GamepadRideProbe" --no-perf
FEATURES="PaddockField,MeadowLight,MeadowBackdrop,GamepadRideProbe" CLIENT_ARGS="-GamepadViews" ./Tools/perf-check.sh
```

The optional last command captures views under `ValidationCaptures/Local/GamepadRide`.
Screenshot readback can hitch, so measure gameplay performance separately without
`-GamepadViews`.

Local controller vibration accompanies landings with a meaningful downward speed.
The Settings strength applies to the pulse and can be set to zero. Short movement
correction echoes do not create new pulses, and losing input stops an active pulse.
These probes check feedback requests on the local rider and absence on peers; they
do not establish whether a particular physical controller supports vibration.

```sh
EXTRA_ARGS=-CheckRumble ./Tools/verify.sh --slice HorseGame.GameFeelFeedback --probe 'GamepadRideProbe' --probe '--listen GamepadRideProbe' --no-perf
EXTRA_ARGS='-ini:GameUserSettings:[Feedback]:Rumble=0 -CheckRumbleOff' ./Tools/verify.sh --slice HorseGame.GameFeelFeedback --probe 'GamepadRideProbe' --probe '--listen GamepadRideProbe' --no-perf
```
