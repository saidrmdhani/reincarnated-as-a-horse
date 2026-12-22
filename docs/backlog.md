# Implementation order

Start with [the four-horse field](https://github.com/fbal98/reincarnated-as-a-horse/issues/4). Use the two-part number in each title to sort by proposed release and order within that release. The **Depends on** column marks the work a slice actually needs. Independent slices can overlap. A later experiment can be cut after a playtest. GitHub owns live status.

[First playable](paddock/first-playable.md) · [Research](paddock/research.md) · [World inventory](planet-inventory.md) · [Filter world issues](https://github.com/fbal98/reincarnated-as-a-horse/issues?q=is%3Aissue%20label%3A%22terrain%20and%20world%20art%22%20sort%3Acreated-asc)

## How to pick a slice

1. Read the player outcome and acceptance checks in its issue. Check the prerequisite links. Group 01 is the complete 0.0.1 scope. Its last issue records a human decision about the next experiment.
2. Keep the original arena, Pine Valley and the planet experiment available. Follow [slice ownership](slices.md) and [verification](contributing.md#verify-the-candidate). A Paddock reset has no authority over a world save.
3. Use the short inventory codes to find the corresponding rows in the [catalogue](planet-inventory.md) or [CSV](planet-inventory.csv). Ranges are inclusive. Every one of the 212 entries has a single primary issue. Other slices may reuse it. Inventory groups describe what gets made, release labels describe when to try it.

## 01 - First playable

Four Idiots and a Cart 0.0.1. Prove the toy with four friends before adding objectives. [View 13 issues](https://github.com/fbal98/reincarnated-as-a-horse/issues?q=is%3Aissue%20label%3A%2201%20-%20First%20playable%22%20sort%3Acreated-asc).

| Order | GitHub issue | Depends on | Inventory |
|---|---|---|---|
| 01.01 | [#4 Open the Paddock to four horses on one hill](https://github.com/fbal98/reincarnated-as-a-horse/issues/4) | Start here | — |
| 01.02 | [#5 Exercise four distinct clients and a late return](https://github.com/fbal98/reincarnated-as-a-horse/issues/5) | [#4](https://github.com/fbal98/reincarnated-as-a-horse/issues/4) | — |
| 01.03 | [#6 Let riders stare, signal and look away independently](https://github.com/fbal98/reincarnated-as-a-horse/issues/6) | [#4](https://github.com/fbal98/reincarnated-as-a-horse/issues/4) | — |
| 01.04 | [#7 Make a neigh a conversation with a visible breath](https://github.com/fbal98/reincarnated-as-a-horse/issues/7) | [#4](https://github.com/fbal98/reincarnated-as-a-horse/issues/4) | — |
| 01.05 | [#8 Give each horse one mouth and an unconditional way out](https://github.com/fbal98/reincarnated-as-a-horse/issues/8) | [#6](https://github.com/fbal98/reincarnated-as-a-horse/issues/6), [#7](https://github.com/fbal98/reincarnated-as-a-horse/issues/7) | — |
| 01.06 | [#9 Let five bales become cargo, stairs and wheel chocks](https://github.com/fbal98/reincarnated-as-a-horse/issues/9) | [#8](https://github.com/fbal98/reincarnated-as-a-horse/issues/8) | — |
| 01.07 | [#10 Kick behind you and let witnesses see it coming](https://github.com/fbal98/reincarnated-as-a-horse/issues/10) | [#9](https://github.com/fbal98/reincarnated-as-a-horse/issues/9) | — |
| 01.08 | [#11 Flop, slide and stand up without permission](https://github.com/fbal98/reincarnated-as-a-horse/issues/11) | [#4](https://github.com/fbal98/reincarnated-as-a-horse/issues/4), [#8](https://github.com/fbal98/reincarnated-as-a-horse/issues/8) | — |
| 01.09 | [#12 Let a friend tow, nudge or launch a willing horse](https://github.com/fbal98/reincarnated-as-a-horse/issues/12) | [#10](https://github.com/fbal98/reincarnated-as-a-horse/issues/10), [#11](https://github.com/fbal98/reincarnated-as-a-horse/issues/11) | — |
| 01.10 | [#13 Pull, ride and overturn one awkward wooden cart](https://github.com/fbal98/reincarnated-as-a-horse/issues/13) | [#9](https://github.com/fbal98/reincarnated-as-a-horse/issues/9), [#10](https://github.com/fbal98/reincarnated-as-a-horse/issues/10), [#11](https://github.com/fbal98/reincarnated-as-a-horse/issues/11) | — |
| 01.11 | [#14 Turn a seesaw into a ramp, scale and launcher](https://github.com/fbal98/reincarnated-as-a-horse/issues/14) | [#9](https://github.com/fbal98/reincarnated-as-a-horse/issues/9), [#10](https://github.com/fbal98/reincarnated-as-a-horse/issues/10), [#11](https://github.com/fbal98/reincarnated-as-a-horse/issues/11) | — |
| 01.12 | [#15 Reset the toys instantly without erasing a friend's scene](https://github.com/fbal98/reincarnated-as-a-horse/issues/15) | [#12](https://github.com/fbal98/reincarnated-as-a-horse/issues/12), [#13](https://github.com/fbal98/reincarnated-as-a-horse/issues/13), [#14](https://github.com/fbal98/reincarnated-as-a-horse/issues/14) | — |
| 01.13 | [#16 Prove the busiest four-horse pile-up is readable and fast](https://github.com/fbal98/reincarnated-as-a-horse/issues/16) | [#5](https://github.com/fbal98/reincarnated-as-a-horse/issues/5), [#15](https://github.com/fbal98/reincarnated-as-a-horse/issues/15) | — |

## 02 - Paddock experiments

Expand the toy only where the first playtests show promise. [View 6 issues](https://github.com/fbal98/reincarnated-as-a-horse/issues?q=is%3Aissue%20label%3A%2202%20-%20Paddock%20experiments%22%20sort%3Acreated-asc).

| Order | GitHub issue | Depends on | Inventory |
|---|---|---|---|
| 02.01 | [#18 Act Natural with all the evidence still visible](https://github.com/fbal98/reincarnated-as-a-horse/issues/18) | Start here | — |
| 02.02 | [#19 Try one expressive pose at a time in the empty field](https://github.com/fbal98/reincarnated-as-a-horse/issues/19) | Start here | — |
| 02.03 | [#20 Give friends one breakaway rope and a way to say no](https://github.com/fbal98/reincarnated-as-a-horse/issues/20) | [#12](https://github.com/fbal98/reincarnated-as-a-horse/issues/12), [#13](https://github.com/fbal98/reincarnated-as-a-horse/issues/13) | — |
| 02.04 | [#21 Test a toy shelf against the cart and seesaw](https://github.com/fbal98/reincarnated-as-a-horse/issues/21) | Start here | — |
| 02.05 | [#22 Make a muddy short cut leave a trail of witnesses](https://github.com/fbal98/reincarnated-as-a-horse/issues/22) | Start here | — |
| 02.06 | [#23 Try a consenting passenger, a short stack and silent teamwork](https://github.com/fbal98/reincarnated-as-a-horse/issues/23) | [#12](https://github.com/fbal98/reincarnated-as-a-horse/issues/12) | — |

## 03 - George and the farm

One farmer with readable reactions and recoverable mischief. [View 3 issues](https://github.com/fbal98/reincarnated-as-a-horse/issues?q=is%3Aissue%20label%3A%2203%20-%20George%20and%20the%20farm%22%20sort%3Acreated-asc).

| Order | GitHub issue | Depends on | Inventory |
|---|---|---|---|
| 03.01 | [#24 Give George ordinary work he can resume](https://github.com/fbal98/reincarnated-as-a-horse/issues/24) | Start here | — |
| 03.02 | [#25 Let George notice trouble and occasionally lose the trail](https://github.com/fbal98/reincarnated-as-a-horse/issues/25) | [#24](https://github.com/fbal98/reincarnated-as-a-horse/issues/24), [#18](https://github.com/fbal98/reincarnated-as-a-horse/issues/18) | — |
| 03.03 | [#26 See if the herd can invent a farm heist without a mission](https://github.com/fbal98/reincarnated-as-a-horse/issues/26) | [#25](https://github.com/fbal98/reincarnated-as-a-horse/issues/25), [#13](https://github.com/fbal98/reincarnated-as-a-horse/issues/13) | — |

## 04 - First rideable region

One connected generated valley with crossings, landmarks and a way home. [View 7 issues](https://github.com/fbal98/reincarnated-as-a-horse/issues?q=is%3Aissue%20label%3A%2204%20-%20First%20rideable%20region%22%20sort%3Acreated-asc).

| Order | GitHub issue | Depends on | Inventory |
|---|---|---|---|
| 04.01 | [#27 Take the first two riders from the globe onto continuous ground](https://github.com/fbal98/reincarnated-as-a-horse/issues/27) | Start here | R01–R05, R21 |
| 04.02 | [#28 Carve the first connected stream, ford and pale return trail](https://github.com/fbal98/reincarnated-as-a-horse/issues/28) | [#27](https://github.com/fbal98/reincarnated-as-a-horse/issues/27) | R06–R10, R16 |
| 04.03 | [#29 Extract the nine plant shapes and grow a readable pine corridor](https://github.com/fbal98/reincarnated-as-a-horse/issues/29) | [#27](https://github.com/fbal98/reincarnated-as-a-horse/issues/27), [#28](https://github.com/fbal98/reincarnated-as-a-horse/issues/28) | M01–M09, R11, R12 |
| 04.04 | [#30 Dress the banks with stone, cliff shelves and deadwood](https://github.com/fbal98/reincarnated-as-a-horse/issues/30) | [#28](https://github.com/fbal98/reincarnated-as-a-horse/issues/28) | M10–M16 |
| 04.05 | [#31 Give the globe bridge a physical span and a persistent history](https://github.com/fbal98/reincarnated-as-a-horse/issues/31) | [#28](https://github.com/fbal98/reincarnated-as-a-horse/issues/28) | M17–M21, R13, R19 |
| 04.06 | [#32 Guide riders home by the mill, the wind and the sound of water](https://github.com/fbal98/reincarnated-as-a-horse/issues/32) | [#29](https://github.com/fbal98/reincarnated-as-a-horse/issues/29), [#30](https://github.com/fbal98/reincarnated-as-a-horse/issues/30), [#31](https://github.com/fbal98/reincarnated-as-a-horse/issues/31) | M22–M24, R14, R15, R17, R18, R20, B01 |
| 04.07 | [#33 Ride the two-way valley loop and replay the diverted river](https://github.com/fbal98/reincarnated-as-a-horse/issues/33) | [#32](https://github.com/fbal98/reincarnated-as-a-horse/issues/32), [#5](https://github.com/fbal98/reincarnated-as-a-horse/issues/5) | R22 |

## 05 - Living surface

Additional biomes, sky, seasons, water and permanent hazards. [View 11 issues](https://github.com/fbal98/reincarnated-as-a-horse/issues?q=is%3Aissue%20label%3A%2205%20-%20Living%20surface%22%20sort%3Acreated-asc).

| Order | GitHub issue | Depends on | Inventory |
|---|---|---|---|
| 05.01 | [#34 Make plate history readable in the skyline and rock faces](https://github.com/fbal98/reincarnated-as-a-horse/issues/34) | [#33](https://github.com/fbal98/reincarnated-as-a-horse/issues/33) | T01–T04, T06, T13–T15, T17–T20 |
| 05.02 | [#35 Follow a spring through a confluence, falls and a floodplain](https://github.com/fbal98/reincarnated-as-a-horse/issues/35) | [#34](https://github.com/fbal98/reincarnated-as-a-horse/issues/34) | T11, W01–W06, W14, W15 |
| 05.03 | [#36 Ride a tidal coast from an estuary to a high return path](https://github.com/fbal98/reincarnated-as-a-horse/issues/36) | [#35](https://github.com/fbal98/reincarnated-as-a-horse/issues/35) | T10, T12, W07–W10, B07–B09 |
| 05.04 | [#37 Grow related forests, meadow cover and decomposing deadwood](https://github.com/fbal98/reincarnated-as-a-horse/issues/37) | [#34](https://github.com/fbal98/reincarnated-as-a-horse/issues/34), [#35](https://github.com/fbal98/reincarnated-as-a-horse/issues/35) | P01–P06, P11, P13, P14, P17–P20, B02–B06 |
| 05.05 | [#38 Blend rainforest, savanna, dune desert and salt basin](https://github.com/fbal98/reincarnated-as-a-horse/issues/38) | [#37](https://github.com/fbal98/reincarnated-as-a-horse/issues/37) | T08, T09, P07, P09, P10, B11–B14 |
| 05.06 | [#39 Connect marsh plants, mangrove fringes and reef shallows](https://github.com/fbal98/reincarnated-as-a-horse/issues/39) | [#36](https://github.com/fbal98/reincarnated-as-a-horse/issues/36), [#37](https://github.com/fbal98/reincarnated-as-a-horse/issues/37) | P08, P15, P16, B10 |
| 05.07 | [#40 Make weather and the local sky legible at a gallop](https://github.com/fbal98/reincarnated-as-a-horse/issues/40) | [#33](https://github.com/fbal98/reincarnated-as-a-horse/issues/33) | S01–S08, S10, S11 |
| 05.08 | [#41 Trace an alpine pass from the tree line to moving ice](https://github.com/fbal98/reincarnated-as-a-horse/issues/41) | [#40](https://github.com/fbal98/reincarnated-as-a-horse/issues/40), [#37](https://github.com/fbal98/reincarnated-as-a-horse/issues/37) | T05, W11–W13, P12, B15–B18, S09 |
| 05.09 | [#42 Leave legible scars after a quake, slide or volcanic eruption](https://github.com/fbal98/reincarnated-as-a-horse/issues/42) | [#34](https://github.com/fbal98/reincarnated-as-a-horse/issues/34), [#35](https://github.com/fbal98/reincarnated-as-a-horse/issues/35), [#41](https://github.com/fbal98/reincarnated-as-a-horse/issues/41) | T07, T16, B19, H08–H10 |
| 05.10 | [#43 Keep weather damage and recovery visible after a storm](https://github.com/fbal98/reincarnated-as-a-horse/issues/43) | [#36](https://github.com/fbal98/reincarnated-as-a-horse/issues/36), [#37](https://github.com/fbal98/reincarnated-as-a-horse/issues/37), [#40](https://github.com/fbal98/reincarnated-as-a-horse/issues/40) | B20, H01–H07, H11, H12 |
| 05.11 | [#44 Connect the field atlas to a playable, accessible world browser](https://github.com/fbal98/reincarnated-as-a-horse/issues/44) | [#33](https://github.com/fbal98/reincarnated-as-a-horse/issues/33) | F01–F05 |

## 06 - Life and underground

Lineage-driven forms, populations, rock, caves and underground water. [View 5 issues](https://github.com/fbal98/reincarnated-as-a-horse/issues?q=is%3Aissue%20label%3A%2206%20-%20Life%20and%20underground%22%20sort%3Acreated-asc).

| Order | GitHub issue | Depends on | Inventory |
|---|---|---|---|
| 06.01 | [#45 Sample strata, mineral veins and fossils from either side of a boundary](https://github.com/fbal98/reincarnated-as-a-horse/issues/45) | [#34](https://github.com/fbal98/reincarnated-as-a-horse/issues/34) | U01–U03, F07 |
| 06.02 | [#46 Join cave openings, passages and underground streams across tiles](https://github.com/fbal98/reincarnated-as-a-horse/issues/46) | [#45](https://github.com/fbal98/reincarnated-as-a-horse/issues/45), [#35](https://github.com/fbal98/reincarnated-as-a-horse/issues/35) | U04–U10 |
| 06.03 | [#47 Build a body from inherited traits and recognise relatives](https://github.com/fbal98/reincarnated-as-a-horse/issues/47) | [#37](https://github.com/fbal98/reincarnated-as-a-horse/issues/37) | L01–L08, F06 |
| 06.04 | [#48 Carry a population through migration, local motion and extinction](https://github.com/fbal98/reincarnated-as-a-horse/issues/48) | [#47](https://github.com/fbal98/reincarnated-as-a-horse/issues/47) | L09–L15 |
| 06.05 | [#49 Show evidence of learned behaviour only where it emerges](https://github.com/fbal98/reincarnated-as-a-horse/issues/49) | [#48](https://github.com/fbal98/reincarnated-as-a-horse/issues/48) | L16 |

## 07 - Shared places

Construction, social objects and persistent places in the shared world. [View 6 issues](https://github.com/fbal98/reincarnated-as-a-horse/issues?q=is%3Aissue%20label%3A%2207%20-%20Shared%20places%22%20sort%3Acreated-asc).

| Order | GitHub issue | Depends on | Inventory |
|---|---|---|---|
| 07.01 | [#50 Let friends place, inspect and repair horse-scale building pieces](https://github.com/fbal98/reincarnated-as-a-horse/issues/50) | [#31](https://github.com/fbal98/reincarnated-as-a-horse/issues/31) | V01–V03, F09, F10 |
| 07.02 | [#51 Connect a marsh and shore with bridges, docks and route markers](https://github.com/fbal98/reincarnated-as-a-horse/issues/51) | [#50](https://github.com/fbal98/reincarnated-as-a-horse/issues/50), [#36](https://github.com/fbal98/reincarnated-as-a-horse/issues/36) | V04–V06, V16, V17 |
| 07.03 | [#52 Find a friend by the dinner bell at a shared stable](https://github.com/fbal98/reincarnated-as-a-horse/issues/52) | [#50](https://github.com/fbal98/reincarnated-as-a-horse/issues/50) | V07–V10, F08, F12 |
| 07.04 | [#53 Turn orchard produce into a shared hay dinner](https://github.com/fbal98/reincarnated-as-a-horse/issues/53) | [#52](https://github.com/fbal98/reincarnated-as-a-horse/issues/52), [#13](https://github.com/fbal98/reincarnated-as-a-horse/issues/13) | V11–V15 |
| 07.05 | [#54 Place a rail and let a friend invent a race](https://github.com/fbal98/reincarnated-as-a-horse/issues/54) | [#50](https://github.com/fbal98/reincarnated-as-a-horse/issues/50), [#33](https://github.com/fbal98/reincarnated-as-a-horse/issues/33) | V18, V19, F11 |
| 07.06 | [#55 Try a village gathering with an easy exit](https://github.com/fbal98/reincarnated-as-a-horse/issues/55) | [#52](https://github.com/fbal98/reincarnated-as-a-horse/issues/52) | V20–V22 |

## 08 - Optional adventures

Only after free play works. A short escape, party variants and campaign experiments. [View 4 issues](https://github.com/fbal98/reincarnated-as-a-horse/issues?q=is%3Aissue%20label%3A%2208%20-%20Optional%20adventures%22%20sort%3Acreated-asc).

| Order | GitHub issue | Depends on | Inventory |
|---|---|---|---|
| 08.01 | [#56 Prototype The Great Stable Escape in fifteen minutes of play](https://github.com/fbal98/reincarnated-as-a-horse/issues/56) | [#26](https://github.com/fbal98/reincarnated-as-a-horse/issues/26) | — |
| 08.02 | [#57 Turn one player-invented activity into an optional Party round](https://github.com/fbal98/reincarnated-as-a-horse/issues/57) | [#21](https://github.com/fbal98/reincarnated-as-a-horse/issues/21) | — |
| 08.03 | [#58 Test the wedding carriage twist and a recoverable crash](https://github.com/fbal98/reincarnated-as-a-horse/issues/58) | [#56](https://github.com/fbal98/reincarnated-as-a-horse/issues/56) | — |
| 08.04 | [#59 Decide whether the valley and appeal deserve a campaign](https://github.com/fbal98/reincarnated-as-a-horse/issues/59) | [#58](https://github.com/fbal98/reincarnated-as-a-horse/issues/58), [#33](https://github.com/fbal98/reincarnated-as-a-horse/issues/33) | — |

## 09 - Other worlds

Long-term planetary views and environments beyond the primary world. [View 2 issues](https://github.com/fbal98/reincarnated-as-a-horse/issues?q=is%3Aissue%20label%3A%2209%20-%20Other%20worlds%22%20sort%3Acreated-asc).

| Order | GitHub issue | Depends on | Inventory |
|---|---|---|---|
| 09.01 | [#60 Inspect the actual star system and its separate habitats](https://github.com/fbal98/reincarnated-as-a-horse/issues/60) | [#44](https://github.com/fbal98/reincarnated-as-a-horse/issues/44) | O01–O03 |
| 09.02 | [#61 Reuse the terrain library on ice, ocean, lava and airless worlds](https://github.com/fbal98/reincarnated-as-a-horse/issues/61) | [#60](https://github.com/fbal98/reincarnated-as-a-horse/issues/60), [#42](https://github.com/fbal98/reincarnated-as-a-horse/issues/42), [#47](https://github.com/fbal98/reincarnated-as-a-horse/issues/47) | O04–O08 |
