# Riding jump checks

After the horse walks off a ledge, Space can still start one jump for 0.12 seconds
of simulated movement. A jump or landing consumes the opportunity. Upward
launches do not grant an extra jump. The existing double-tap spin can follow a
late jump.

The server checks its own movement history. The rider repeats a late jump input
briefly across predicted moves to reduce the chance that a lost movement packet
erases it. Spin requests travel with packed movement and are checked against
the server's simulated takeoff time. Unacknowledged spin moves are repeated,
and a request can trigger only one boost. The packed data adds one bit to each
movement and one byte to moves carrying a spin request.

This movement protocol requires matching builds and packed Unreal movement RPCs.
The project network version rejects clients using the earlier movement format.

```sh
./Tools/verify.sh --slice HorseGame.RideNaqeeb --probe "CoyoteProbe" --probe "SpinJump SpinJumpProbe" --no-perf
PROBE_FPS=30 EXTRA_ARGS="-PktLag=80 -PktLoss=1" ./Tools/verify.sh --slice HorseGame.RideNaqeeb.CoyoteJump --probe "CoyoteProbe" --no-perf
PROBE_FPS=30 EXTRA_ARGS="-PktLag=80 -PktLoss=5" ./Tools/verify.sh --slice HorseGame.SpinJump --probe "CoyoteProbe" --probe "SpinJump SpinJumpProbe" --no-perf
PROBE_FPS=30 EXTRA_ARGS="-PktLag=80 -PktLoss=5 -CoyoteCorrections" ./Tools/verify.sh --slice HorseGame.RideNaqeeb.SpinMove --probe "CoyoteProbe" --no-perf
python3 Tools/RideNaqeeb/protocol-check.py
```

The ledge probe checks that each rider can jump after leaving the platform, the
other rider sees the jump and spin, an expired input causes no server jump and
the server rejects a subsequent boost request. The automation test checks expiry, saved-move replay,
landing and upward launches.

With `-CoyoteCorrections`, the probe forces server corrections and requires each
rider to replay a saved spin move successfully.
