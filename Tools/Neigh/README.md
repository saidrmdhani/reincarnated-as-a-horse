# Neigh

A horse has no hands and no chat box, but it has a voice. Tap **N** for a short call. Hold **N** to draw a breath and release it for a longer, louder call that carries across the field.

Friends can tell who called and when, even with the sound off. They see the breath drawn in, the head toss and the trill, puffs out of the nostrils and a ring on the ground. Their own horse turns its ears to the caller.

## Try it

The feature is on by default in every map, including the arena, Pine Valley and the globe. There is nothing to place.

```sh
./Tools/server.sh run
./Tools/server.sh join 127.0.0.1:7777
```

## Rules

- **Tap or hold.** A press shorter than 0.25 s is a tap: a short call heard about 25 m away. A longer hold draws a breath that shows from 0.25 s and is full at 1.2 s. Releasing it gives a call of up to 1.8 s that carries up to 80 m. At 3 s the horse lets the call go on its own.
- **Cut in.** A tap during another horse's call, within earshot of it, cuts that call short. Its breath stops, its ears flick back and its head ducks.
- **Harmonise.** A held call released during another horse's call joins it a fifth away and ends with it.
- **Voices.** Each horse in a field gets its own pitch, in order of arrival, so friends can tell who called without a nameplate.
- **Rate limit.** A horse cannot call while its own call is still sounding. It has three breaths, which recover one every 3 seconds. The rider checks both at once and the server enforces them with 0.1 s of grace for network jitter. A call the server refuses is taken back.
- **Input loss.** Opening a menu, losing window focus or losing control lets a drawn breath go without a call. Focus loss releases every key, so the breath goes before the release can call. The server also drops a breath held longer than the rider could, or by a horse nobody controls.
- **Late joiners.** A friend who joins never hears a call released before they arrived. They see the breath of a call being drawn, and hear it when it is released.
- **Volume.** `neigh.Volume` sets this peer's volume from 0 to 1, squared like a slider. Pass `-NeighVolume=0` for a silent round. Every visual cue still shows.

## For the mouth interaction

The call release is the server event `UNeighCall::MouthOpened`. It fires when the mouth opens for a call and before any peer hears it. [Issue #8](https://github.com/fbal98/reincarnated-as-a-horse/issues/8) should drop whatever the horse holds in its teeth there:

```cpp
if (auto* Neigh = Horse.FindComponentByClass<UNeighCall>())
    Neigh->MouthOpened.AddUObject(this, &UMouthGrip::Released);
```

The call carries its strength, kind (solo, cut in or harmony), time, pitch and length. `FNeighRelease::Partner` names the horse it cut short or joined.

## Code

`Source/HorseGame/Features/Neigh/` has four plain C++20 headers that build without Unreal.

| File | Owns |
| --- | --- |
| `Call.h` | Tap or hold, reach, rate limit, cut and harmony, and when a peer may voice a call |
| `Voice.h` | The placeholder whinny and indrawn breath, synthesised as 16-bit PCM |
| `Breath.h` | The low-poly puffs, wisps and ring |
| `Pose.h` | Turns of Naqeeb's neck, head and ears, for the caller and for listeners |
| `Neigh.cpp` | The replicated component on each horse, the N key, sound and visuals |

The server replicates each release once as `FNeighRelease`, with a serial number, and the breath being drawn. The rider predicts both and the server's answer retunes the rider's call. Each peer synthesises a call off the game thread, only when its camera is in earshot, and starts the sound where the visuals already are.

## Placeholders

These need real assets or a later slice. Everything else is final for the prototype.

- **Recorded calls.** `Voice.h` synthesises a whinny from a few harmonics and two formants. Replace it with recorded or designed calls: a soft nicker for the tap, a rising whinny for the held call, an indrawn breath and a snort for a cut. Keep the trill near 8.5–12.5 Hz, which the head shake follows, or derive the shake from the recording.
- **A jaw.** Naqeeb's rig has no jaw bone, so the head lifts against the neck to open the muzzle. A `Jaw` bone under `Head` would let the mouth open properly. Issue #8 needs one for biting too.
- **A mixer.** Calls play on the default sound class. Add a Voice or SFX class, a volume slider in the Trail Menu settings and captions for important calls.

Listen to the synthesis without Unreal: `./Tools/Neigh/build.sh` writes `build/neigh/tap.wav`, `held.wav`, `full.wav`, `harmony.wav` and `inhale.wav`.

## Test

The offline tests need only a C++20 compiler. They check the rules, the voice levels and pitch, the breath and the poses on Naqeeb's rest pose.

```sh
./Tools/Neigh/build.sh
```

With Unreal, run the unit tests and the two-player probe. In the probe, two riders hold a whole conversation and each client checks what it saw of the other with the sound off.

```sh
./Tools/verify.sh --slice HorseGame.Neigh --probe "NeighProbe"
```

The session test adds a third client that joins while the lead keeps calling. It must skip every earlier call and voice the later ones.

```sh
./Tools/Neigh/test-session.sh
```
