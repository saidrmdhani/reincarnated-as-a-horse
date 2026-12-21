# Game feel feedback

Landing rumble uses airborne samples and a short cooldown. After movement and
any client correction replay finish for the frame, feedback compares the final
movement mode to the previous frame. A transient replay landing that returns to
falling does not erase the fall; a final grounded state produces one impact. This
cannot distinguish a correction that ends grounded from a physical landing.

To check the feedback policy and simulated gamepad behavior, use the dedicated and
listen-server `-CheckRumble` and `-CheckRumbleOff` runs documented in
[Ride Naqeeb](../RideNaqeeb/README.md#controller-checks). Physical controller rumble
and its subjective strength still require a supported device and player review.
