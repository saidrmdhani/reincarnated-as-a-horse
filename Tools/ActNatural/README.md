# Act natural

One press and Naqeeb stops, lowers its head and grazes as if nothing happened. A muddy horse stays muddy.

## Try it

`./Tools/Paddock/play.sh host` includes it. Press **Z**, or hold View and pull the left trigger. Press again, push the stick or jump to stop. Change the key under Settings → Paddock Keys.

## Rules

- **Brake first.** A moving horse slows down by itself, then its head goes down. Keys held from before the press do not count until they are let go.
- **Drop it.** Whatever is in its mouth falls and stays in the world.
- **No shortcuts.** A collapsed, falling, carried, calling or kicking horse is refused. Getting free, a rescue, a shove or a bite ends it.
- **Nothing is forgiven.** It changes no evidence and gives no protection.
- **The late horse shows.** The server shares when each horse began. Horses that start together crop and chew together. One that starts late does not.

[Natural.h](../../Source/HorseGame/Features/ActNatural/Natural.h) holds the rules and the pose. Other slices can ask `UActNatural::IsGrazing()`.

## Test

```sh
./Tools/check ActNatural
./Tools/verify.sh --slice HorseGame.Paddock.Controls --probe "PaddockField PaddockToys PaddockMouth PaddockExpression PaddockFlop MudHoofprints RideNaqeeb ActNatural ActNaturalProbe" --no-perf
```

Put `--listen` before the first feature to test the rider who hosts. Each rider drops a bale, stops from a gallop with W still held, is refused while collapsed and while in the air, gets free with X, then grazes beside a friend who starts 1.5 seconds later. Each also checks that its friend's head is down and its mud is still on. Add `-ActNaturalView` to a rendered client to save three views in `ValidationCaptures/Local/ActNatural`.

To see the pose without Unreal:

```sh
blender -b Art/RideNaqeeb/Naqeeb-Bay.blend --python Tools/ActNatural/preview.py -- build/act-natural 0 0 .5 0 1 2
```

Whether friends find it funny, and read it without a prompt, needs a ride together.
