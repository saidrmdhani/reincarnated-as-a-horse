# Flop and rescue

On the Paddock, **F** drops your grip and rolls onto your side. Press it again to get up. **T** offers your tail from a limp pose. The other rider approaches from behind, presses **G** and backs up. Either player can press **X**. An offer ends on release and cannot restart for 0.8 seconds. **Y** tucks the legs and rolls the belly upward to invite a single rear kick. **R** returns you to safe ground.

The server keeps one swept character capsule, preserves speed at collapse and projects gravity along the slope. A slack tail has no push. Drag, a pull limit and a 13.6 m/s speed cap bound the slide. The rider receives the authoritative position while normal local movement is suspended. A stand request checks the capsule and chest at the current spot, then two nearby rings, then the field's safe starts. It never pushes another horse out of the way.

Naqeeb rolls at the pelvis with delayed folding legs and a waving tail. This keeps the horizon steady and the animation independent of gameplay collision. A full skeletal simulation could make individual hooves conform to uneven ground, but would require joint constraints and cross-client pose correction. The prototype deliberately keeps a single body. Check hoof and shoulder contact on the steepest part of the hill before deciding whether to add terrain-dependent limb posing.

The rapid-toggle change covers flop and stand. Tail and brace still choose their
requested state from the owner's replicated posture, so repeated presses before
that posture arrives can repeat the same request.

## Checks

Check the ordinary and rapid interactions together:

```sh
./Tools/verify.sh --slice HorseGame.PaddockFlop --no-perf \
  --probe 'PaddockField PaddockMouth PaddockFlop PaddockFlopProbe' \
  --probe 'PROBE_FPS=60 EXTRA_ARGS="-PktLag=150 -FlopRequireStale" PaddockField PaddockMouth PaddockFlop PaddockFlopRapidProbe' \
  --probe 'PROBE_FPS=60 EXTRA_ARGS="-PktLag=150 -FlopRequireStale" --listen PaddockField PaddockMouth PaddockFlop PaddockFlopRapidProbe'
```

The probe drives the ordinary controls on two clients. Both see the offers, cancel, test the protection interval, brace, get up and ride away. The automation test exercises motion bounds, friction, slack, occupied offers and cycles.

The rapid-toggle probe presses the mapped flop key twice before the first posture
can return to the remote owner, samples both authoritative transitions, checks
a slower flop visible to the peer, and rejects a queued flop after self-rescue.
Both riders hold the slower flop until each has acknowledged seeing the other.
On the remote owner it temporarily changes only the local test copy of the mouth
round to exercise both split-update orders: stale posture is rejected, and a fresh
posture request works with an old round. It fails if the stale-view precondition
is not met. These controlled snapshots exercise the split states; they do not
prove that network replication naturally delivered them in that order. The listen
host checks ordinary rapid toggles; its remote peer also
checks the stale cases and the standing fallback: the probe raises a down rider
above floor-search range on the server, then sends two rapid standing inputs and
checks that the actual fallback relocation invalidates the second input. Both
riders also go out of bounds on the server and wait for the real bounds timer;
each observes the peer standing after recovery. The remote owner temporarily
restores its own stale posture snapshot to test a delayed input after that rescue.
The raised-rider fixture does not replace a visual test of a blocked footprint.

Also repeat the two rapid probes with `PROBE_FPS=30` and
`EXTRA_ARGS="-PktLag=80 -PktLoss=5"`, without `-FlopRequireStale`; whether the
posture arrives before the second press depends on the actual scheduling.

The opt-in `PaddockFlopRecoveryOrderProbe` holds one actual decoded stand
response on the remote owner, re-flops the rider, moves the server rider and
waits until the owner sees the new down position. It then delivers the held
response and checks the position immediately. This controlled delivery exercises
the dangerous ordering; it is not evidence that real packet loss reproduced it.
Each stand response carries the count of the flop it answers, and the owner ignores
it once a newer flop has replicated. `Tools/check PaddockFlop` checks that rule in
every delivery order. The probe requires a build with `WITH_DEV_AUTOMATION_TESTS`.
For dedicated and listen cases:

```sh
./Tools/verify.sh --slice HorseGame.PaddockFlop --no-perf \
  --probe 'PaddockField PaddockMouth PaddockFlop PaddockFlopRecoveryOrderProbe' \
  --probe '--listen PaddockField PaddockMouth PaddockFlop PaddockFlopRecoveryOrderProbe'
```

For the social check, let the second player approach the raised tail without prompting. Note what they thought it meant, whether they found release without help and whether they could decline a second tow. Repeat with a disconnect during the tow and with a rider standing on the opposite side of the plank. In a silent round, record whether the tucked pose was distinguishable from an ordinary flop and whether the rider regained control after launch. Leave the observations blank until a real session.
