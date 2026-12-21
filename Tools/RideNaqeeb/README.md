# Riding jump checks

After the horse walks off a ledge, Space can still start one jump for 0.12 seconds
of simulated movement. A jump or landing consumes the opportunity. Upward
launches do not grant an extra jump. The existing double-tap spin can follow a
late jump.

The server checks its own movement history. The rider repeats a late jump input
briefly across predicted moves to reduce the chance that a lost movement packet
erases it. The spin request uses the existing bounded latency allowance. Requests
outside that allowance can still be refused when network delivery is delayed.

```sh
./Tools/verify.sh --slice HorseGame.RideNaqeeb --probe "CoyoteProbe" --probe "SpinJump SpinJumpProbe" --no-perf
PROBE_FPS=30 EXTRA_ARGS="-PktLag=80 -PktLoss=1" ./Tools/verify.sh --slice HorseGame.RideNaqeeb.CoyoteJump --probe "CoyoteProbe" --no-perf
```

The ledge probe checks that each rider can jump after leaving the platform, the
other rider sees the jump and spin, an expired input causes no server jump and
the server rejects a subsequent boost request. The automation test checks expiry, saved-move replay,
landing and upward launches.
