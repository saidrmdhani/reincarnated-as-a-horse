# Paddock toys

Use the Paddock session with `PaddockField,PaddockToys,PaddockMouth,PaddockExpression,PaddockFlop` enabled on each peer. Leave out PaddockToys for an empty field.

- Five straw bales carry different twine colours and matching tallies, one through five. The first is loose, two form a step, one sits downhill and the fifth weighs down the board. Bite one with G. Its grip uses a damped spring and retains world collision. A full call releases it.
- The brass loop pulls the cart. A second horse can bite the teal handle on its side to brake. Jump in at the rear lip and jump out at will. Four rounded wheel contacts and rails share the bed's rigid body. The rims turn with travel, with no separate suspension. U can right a clear cart in place.
- Move toward either painted end to tip the board. A landing away from the pivot can throw a load off the other side. An empty board settles level. The fulcrum is visual, so there's no second collision surface to pinch a leg against.
- `PaddockStressProbe` or `-PaddockStress` stages the cart facing the plank with bale four already loaded and the stack clear of that lane. The server owns the staging. A session reset reuses the same seven actors.

## Verification

`HorseGame.PaddockToys.LoadAndRecovery` checks angular bounds and damping at three frame rates, load-dependent lift, the lower stop and the visual tallies. The four-rider session exercises player interactions. For manual review, compare the cart free and braked on the hill, drop a bale at a fence, try to rescue a cart with a passenger, then clear it and repeat. Check the angle and occupied grips from a late joiner. The rendered multiplayer capture should include the wheels, loaded board and riders at normal gameplay distance.
