# George

George is a farmer with a day to get through. He wakes, feeds the horse's trough, carries three apples to the crate, hauls his toolbox to the broken fence, mends it, eats lunch, tidies up and goes to sleep. A horse can bite his apples before he does, and he stops and waits for one that stands in his way.

## Try it

The feature is opt-in. Pass the same flag to the server and every client.

```sh
./Tools/server.sh run -PastureFeatures=PaddockField,PaddockToys,PaddockMouth,George
./Tools/server.sh join 127.0.0.1:7777 -PastureFeatures=PaddockField,PaddockToys,PaddockMouth,George
```

His yard is north of the pale path. Add `-GeorgeChore=Wake|Feed|Apples|Haul|Fence|Lunch|Tidy|Sleep` to the server to start the day at one chore.

## Rules

- **Carried props are his.** Only the apples, the bucket and the toolbox move. In his hands they offer no grip and a bite gets nothing.
- **A horse can get there first.** A prop held by a horse stays with it. He waits up to five seconds, then gives up on it.
- **A horse in his way makes him wait.** He stands still, and walks on when the way is clear.
- **One George for everyone.** The server replicates what he is doing and since when. A friend who joins mid-chore sees the same act and the same carried prop.

## Test

The rule tests need no Unreal and are part of the fast checks.

```sh
./Tools/check George
```

With Unreal, build once and run the unit tests and the two-player probe.

```sh
./Tools/verify.sh --slice HorseGame.George --probe "PaddockField PaddockToys PaddockMouth George GeorgeProbe"
```

The probe starts the day at the apples. Both clients check that they see one George and five props with the server's chore, act, time and carried item, and that a carried apple is within 30 cm of the server's and ends in the crate. One rider bites an apple and holds it for seven seconds, then bites at a prop in his hands and gets nothing. The other stands in his path and sees him wait and walk on.

```sh
./Tools/George/late-join.sh
```

The script joins a second client while he carries a bucket or toolbox. It must see one George as the server does.

## See it in the game

`review.sh` rides the full paddock scene for one of George's days and photographs each act from the riding camera into `ValidationCaptures/Local/George/`. It takes about six minutes. `GeorgeRideProbe` is the same rider trotting a loop round the yard, used for the 80 FPS check.

```sh
./Tools/George/review.sh
```

## Preview

`build.sh` builds the shapes and poses without Unreal. `preview.py` renders them in Blender, and the `play` camera matches the rider's view.

```sh
./Tools/George/build.sh
build/george/sample build/george/feed.txt Feed Pour 1.5 3
blender -b Art/RideNaqeeb/Naqeeb-Bay.blend --python-exit-code 1 -P Tools/George/preview.py -- build/george/feed.txt build/george/feed.png play
```
