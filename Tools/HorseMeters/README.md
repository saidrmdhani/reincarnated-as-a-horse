# Health and happiness

Every horse has two meters, **Health** and **Happiness**. Each player sees their own in the bottom-left corner while riding: a label, the value out of 100 and a bar.

![Health 100 and Happiness 75 in the bottom-left corner of a hosted field with two guests](../../ValidationCaptures/HorseMeters/meters.jpg)

*Game capture from the Trail Menu review run, with three horses in the field.*

This first version is display-only. Nothing in the game changes the meters yet, and nothing reads them. Riding, jumping, eating and time leave both values alone, and neither value affects movement, abilities, rewards or survival. Damage, healing, decay, mood effects and progression are future work.

## Rules

- **Starting levels.** Health starts at 100 and Happiness at 75, so a horse begins healthy and content with room to be delighted later. Both live in [`Meters.h`](../../Source/HorseGame/Features/HorseMeters/Meters.h).
- **The server owns them.** `UHorseMeters` sits on every horse. Only the server writes, through `SetLevel`, which clamps to 0-100.
- **Private to their owner.** Both values replicate only to the horse's own player, including a player who joins late. Other players' copies stay unknown, so nobody else's meters reach your client.
- **On by default.** The `HorseMeters` feature needs no flag. The meters appear once the server's values arrive. They hide while a menu is open and under the title and rebirth office cameras.

## Read them from another slice

Include `Features/HorseMeters/HorseMeters.h`. Call `UHorseMeters::Find(Horse)` and check `IsKnown()`. On a client this is true only for the local player's horse. Read `GetHealth()` and `GetHappiness()`. Leave the values alone until a rule for changing them is agreed on.

## Test

```sh
./Tools/test-unit.sh HorseGame.HorseMeters
./Tools/test-server.sh HorseMetersProbe
./Tools/test-server.sh --listen HorseMetersProbe
./Tools/HorseMeters/late-join.sh
./Tools/test-server.sh DateGrove DateGroveProbe HorseMetersSteadyProbe
```

- **Unit tests.** These cover starting levels, labels, clamping, a change to one value leaving the other value and the other horse alone, and owner-only replication.
- **`HorseMetersProbe`.** Each rider sees its starting levels and asks the server for test data. The first horse to join gets Health 35, and the second gets Happiness 20. Each rider checks that only the expected meter moved, then gallops and jumps twice while both values hold. Each client fails if the other player's values ever arrive. With `--listen`, the host rides as the first horse and checks only its own meters, since it holds every value as the server.
- **`late-join.sh`.** The first rider's Health drops to 35 before anyone else joins. A second client joins 12 seconds later. It must see its own starting levels, while the first rider keeps 35 for 10 more seconds.
- **`HorseMetersSteadyProbe`.** It watches without driving while the date grove probe gallops, eats and dances. Both starting levels must hold throughout.
