# Game feel feedback

Landing rumble uses actual airborne samples and a short cooldown. A movement-mode
transition during client correction replay is historical: it clears its old
airborne samples without causing another pulse or extending the cooldown. A later
physical landing can still pulse. This does not establish that every correction
changes movement mode only during replay.

To check the feedback policy and simulated gamepad behavior, use the dedicated and
listen-server `-CheckRumble` and `-CheckRumbleOff` runs documented in
[Ride Naqeeb](../RideNaqeeb/README.md#controller-checks). Physical controller rumble
and its subjective strength still require a supported device and player review.
