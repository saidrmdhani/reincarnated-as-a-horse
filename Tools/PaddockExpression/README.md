# Paddock expression

Enable `PaddockExpression` on every peer in the Paddock.

- Hold **Q** or **E** for a left or right look. Release to ease home. The neck, poll, head and ears move over the gait and carry headwear with them.
- Tap **N** for a short call or hold for about a second for a ringing whinny. Release within three seconds. Releasing commits the call and drops a grip first. Losing focus, opening the menu or running out of breath cancels it without calling. The local console setting `paddock.NeighVolume 0` mutes calls. The default is 0.8 and the maximum is 1. The muzzle puff, ears and caption also work in silence.
- Press **V** for a rear strike. Ears pin and legs gather for 0.36 seconds. Dodge by stepping aside. The first blocking surface behind the horse stops the sweep. Toys receive a single impulse at the contact point. A rider who is standing receives a small nudge; a stronger launch requires a braced rider. With the Weather soundscape available, successful contact makes a short spatialized thud from an approximate position behind each listener's view of the horse. A miss reads “Whiff...” and a refused attempt reads “Not yet” for its rider. The caption and controller feedback remain available if sound is off or the Weather soundscape is absent.

The server retains the gaze direction, inhale time and kick start. Releases and impacts travel as events to current witnesses only. The original rig has no jaw joint. A small animated lower lip follows the head socket during a call.

Run the two-client check with `./Tools/verify.sh --slice HorseGame.PaddockExpression --probe "PaddockExpression PaddockExpressionProbe" --no-perf`. It checks gaze clamping, return to neutral, cancelled breaths, release strength and cooldown. In a rendered session compare both ears under the crown and sombrero with the bare head, check a jump while looking sideways, and repeat the call with sound muted. For contact, try a bale centred behind, offset, beyond a wall and in front. Watch for a spin only on off-centre contact.

`./Tools/verify.sh --slice HorseGame.PaddockExpression --probe "PaddockExpression PaddockFlop PaddockKickNudgeProbe" --probe "--listen PaddockExpression PaddockFlop PaddockKickNudgeProbe" --no-perf` also checks that both riders observe one successful contact event. Listen in a rendered multiplayer session for the thud at contact and confirm misses stay quiet, including with network delay; headless probes do not validate audio playback, positioning or the mix.
