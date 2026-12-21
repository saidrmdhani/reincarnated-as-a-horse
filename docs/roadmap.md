# Living roadmap

**The next playable is [Four Idiots and a Cart](paddock/first-playable.md).** Give four friends human intelligence, horse bodies, one cart, a hill, five bales and a seesaw. If we removed every quest and reward, would they still choose to spend Friday evening here?

[Ordered issues and dependencies](backlog.md) · [First playable issues](https://github.com/fbal98/reincarnated-as-a-horse/issues?q=is%3Aissue%20label%3A%2201%20-%20First%20playable%22%20sort%3Acreated-asc) · [Playtest record](paddock/playtest.md) · [Why start with the toy](paddock/research.md)

The [feature checklist](feature-checklist.md) tracks the requested game-development terms and the evidence still needed. Prioritize game feel, movement, physics, animation, camera, emergent play and multiplayer reliability; use rendering techniques when they serve the game.

## Now — test one evening in the Paddock

The arena already supports Naqeeb's gaits and jump. [Pine Valley](../Tools/PineValley/README.md) and the [planet globe](../Tools/Planet/README.md) are separate experiments. Everything in the table is proposed work. Use the [slice map](module-map.md#first-playtest) to take one outcome.

| Order | Outcome | What would change our minds |
|---|---|---|
| 01.01–01.02 | Enter an empty field together and observe four separate riders. | If a returning player cannot see the same scene, fix that before adding more physics. |
| 01.03–01.05 | Look at a friend, talk and discover what opening a full mouth costs. | If no one can tell why the bale dropped, improve anticipation before adding more controls. |
| 01.06–01.09 | Stack, kick, fall, tow, get free and try again. | If someone else can keep you stuck, fix release and recovery first. |
| 01.10–01.12 | Load, pull, launch and overturn. Reset without leaving. | If players reset after every spill, give them more ways to rescue the mess. |
| 01.13–01.14 | Verify four-player performance, then let friends play without assignments. | If they need a mission to stay, improve or cut a toy and run another session. |

Keep the 80 FPS floor. The last test needs real friends. A clean probe does not count as a laugh or an invitation to play again.

## After the first playable

- **02–03** · Keep [the Paddock](paddock/playground.md) as the testing ground. Try Act Natural, reversible physical interactions and one farmer with a day to get through.
- **04–06** · Expand the [planet](game-design.md) into the [first rideable valley](planet-inventory.md#the-first-ride), then add distinct regions, evolving life and underground spaces. The field can run independently of streamed terrain.
- **07** · Return to shared construction, stable ownership, the [rail and scoring test](module-map.md#rail-playtest), a gathering spot and a bell. Revisit the same placed rail after a restart.
- **08** · If free play earns another visit, prototype [The Great Stable Escape](paddock/adventure.md) and one player-invented Party round. Decide whether to expand toward the summit after the short tests.
- **09** · Inspect other worlds and their possible habitats when there is a reason to visit them.

These are proposed priorities. A player can still choose any [small experiment](world-slices.md) or invent one.

## Other ideas to try with friends

- **World objects.** Open a gate for a friend, light the market or send a cart down a hill. [Object ideas](world-slices.md#world-objects)
- **Biomes.** Find the second rider in the marsh, cross the high pass or race the tide. [Routes and landmarks](world-slices.md#biomes)
- **Game mechanics.** Try a relay, grow carrots, trade one item or follow a trail of hoofprints. [Mechanics](world-slices.md#game-mechanics)
- **Village life.** Host a meal, bring a stray animal home, customize a horse or invite a friend to build. [Gathering and characters](world-slices.md#gathering-and-characters)
- **Weather and time.** Make rain fill a puddle or dusk bring a market to life. [Changing conditions](world-slices.md#weather-and-time)

## Chaos — available any evening

Can a horse win a mayoral election on a promise of wider doorways? Can a restaurant survive a one-star review from a goat? Can a race have a speed limit? Try a [small experiment](world-slices.md#comedy) beside the main play area so other players can join or ride past.

## Someday

- Let players ask an in-game agent to build through the same permission checks as manual placement.
- Give friends a launcher that downloads a compatible, tested build. Keep the developer workflow available.
- Connect settlements and visit each other's creations. Run the [visit test](game-design.md) before choosing a world layout.
- Hold a festival where different contributors bring their own events. See which activities people repeat before expanding into a larger economy or government.

## Keeping this useful

When a playtest changes a priority, update the relevant row and explain the next observable goal. When a goal works, remove it or replace it with the next experiment. Only edit this file when direction changes. Use Git history for release notes and keep feature-specific instructions beside the feature.
