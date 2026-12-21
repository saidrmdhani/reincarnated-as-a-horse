# Four Idiots and a Cart

Run `./Tools/Paddock/play.sh host` for a listen server on port 18880. Friends use
`./Tools/Paddock/play.sh join ADDRESS:18880` with the same build. For a dedicated
server use `./Tools/Paddock/play.sh run` and set `BIND` to the interface your
friends can reach. Without BIND the dedicated server uses loopback. Use
`./Tools/Paddock/play.sh join` on the same machine. This opt-in layout uses
Entry and leaves normal launches alone. Select the same FIELD_SEED on every machine.

| Key | Action |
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

The server checks a bite against the horse's body, the clear path to the grip
and current ownership. The front cart grip pulls and the side grip brakes.
A field reset has a ten-second window. A veto, timeout or change of riders
cancels the request. Solo resets are immediate. No save data is involved.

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

Run `./Tools/Paddock/check.sh` on the integrated commit. The stress fixture
stages a loaded cart near the plank and four riders at the controls. Only that
fixture changes the grid. It exercises gripping, calling, a launch, a refused
bite, local rescue, veto, group reset and renewed movement. The second stress
ride adds network delay and replacement. Inspect the gameplay frames in
ValidationCaptures/Local and read the results in build/paddock-*. Automated
sessions cannot establish whether four people enjoyed the game.
