# Four Idiots and a Cart

**Target 0.0.1 · Proposed playtest · 2–4 friends · No hands**

A horse leans over the side of a cart to shout instructions. Opening its mouth releases the bale. The bale hits the short end of a seesaw. Three friends turn their heads toward the fourth, who is now in the air.

Every beat of that scene should be possible separately. Nothing should check whether the players performed it in the right order.

[Implementation order](../backlog.md) · [Experiments after the cart](playground.md) · [Research](research.md) · [Possible campaign](adventure.md)

## The bet

A person can make a plan. A horse has to carry it out with a mouth, a heavy body and two very inconvenient back feet. Give friends the ability to predict what *should* happen, recognise who made a choice and recover quickly enough to try their own variation. Let them be skilful at a ridiculous thing.

Start with the toy. A scripted escape would make it hard to tell whether friends enjoyed the controls or simply wanted to finish. A single-player physics demo would miss the moment two players silently decide whose fault this is. Put a second horse in the field from the first integration. Bring four before accepting any claim about the group.

The test is whether four friends would spend Friday evening here if we deleted all objectives, rewards, progression and story. A laugh during a demo is weak evidence. A group arranging a rematch without us is much stronger.

## One field, two directions of play

Use a separate Paddock test level of roughly 100 × 100 metres. Keep the Entry arena, Pine Valley, optional planet globe and their launch paths intact. Start all four horses in sight of one another, in a loose arc facing the cart. Keep their noses clear. A second player should see a turned head without needing a nameplate.

| Place | First layout to try | Question it answers |
|---|---|---|
| Open centre | Flat short grass, space for four horses to run past either side of a parked cart | Will they stop to look at each other before leaving? |
| One shoulder of the field | A single rounded hill with a broad climb, a direct descent and a long, forgiving runout | Who steers from the front and who tries braking from behind? |
| Cart at the shoulder | One low wooden cart across the slope, a visible tow loop, grab rails and a broad rear lip | Can someone load it while another steadies it? |
| Five bales | One loose by the tow loop, two stacked as a step, one downhill and one resting on a seesaw end | Do people read the same object as cargo, stairs, a passenger and ballast? |
| Seesaw beside the runout | Wide plank, exposed pivot, rounded stops, clear grass at both ends | Can someone invent a launch without another player volunteering as ammunition? |
| Outer edge | Quiet flat ground for recovery, low readable limits, shallow slopes back in, no corners that trap a cart | Can people get unstuck without ending someone else's bit? |

These are layout experiments. Move objects when observation suggests a better invitation. There is no finish line, tutorial voice, quest marker, timer, explicit score or required role. Keep a discreet, dismissible control reference available. Test a bare field with the props hidden as well.

## Horse language

Use the existing gaits, steering, jumping and chase view. Try these **provisional** bindings on the dedicated map. Check conflicts before committing shared input changes. A remappable equivalent and a toggle alternative to sustained holds should be possible. Menu, text entry and lost focus must suppress actions and safely release holds.

| Intent | First input to try | What another player sees or hears | Limit and recovery |
|---|---|---|---|
| Look independently | Hold right mouse and aim, release to ease home | Head turns first, ears follow, body keeps travelling | Clamp to the neck's comfortable arc. No hidden steering or aim through walls. |
| Talk | Tap N for a short call, hold and release for a rising howl | Breath, ears and jaw telegraph the call. The sound has a location. | A full call opens the mouth before it sounds. Limit repeats. Offer volume control and a visible cue. |
| Keep quiet | Try to call while gripping and cancel before release | Muffled nose whistle and flared nostrils | Experiment with a cancel gesture. If players cannot predict the drop, keep only the clearly signalled full call. |
| Bite and drag | Hold left mouse at a reachable target, release to let go | Muzzle closes on a visible grip. Body lean shows tension. | One mouth, one hold. No grabbing through a horse or a wall. Out of reach, blocked or claimed gives a short reason. |
| Rear kick | Tap or briefly hold F, then release | Ears pin, weight shifts forward, hind feet strike behind | Short rear arc and one bounded impulse per target per strike. A miss costs time. No automatic aim at a friend. |
| Go limp | Tap X, tap again to get up | Knees fold, body follows momentum, legs scramble back under it | Drop the grip. Always accept a recovery request. A blocked stand searches for nearby safe ground. |
| Get free | Tap G in any body state | Grip opens or rider hops clear. A short visible shake indicates release. | Free the requester first, even during a fall. Brief re-grab protection, independent of the other player's input. |
| Reset the field | Hold a separate, labelled session control and confirm together | Visible request with accept and veto. Confirmed reset happens in one transition. | Self-rescue never requires a vote. A guest cannot erase a scene on their own. |

Use different rhythms and body language so the game still works with voice off. A kick that misses by a metre should be as legible as a hit. Give the witness time to see the wind-up. Keep the horizon stable when the horse rolls. Offer reduced camera motion, lower audio peaks and captions for important calls.

## What can touch what

A grip has a target, an attachment point and a break distance. A kick has direction, contact and a capped impulse. A prop has mass, shape and friction. Prefer those rules to a list of special combinations. Prototype with generous targeting, then tighten until an observer can tell why something happened.

| Pair | Result to test | Exploit or frustration to prevent |
|---|---|---|
| Mouth × bale | Lift one light bale. Lower it onto the cart or drop it with a call. | One winner when two mouths close. A lost race never spawns a second bale. |
| Mouth × cart | Pull at the front loop. A separate side grip lets a second horse stabilise a turn or act as a brake. | No whole-cart levitation, permanent seat lock or infinite pulling force. |
| Mouth × friend | Offer a tail or go limp to invite a short tow. A standing horse can decline. | G or recovery always breaks it. No reattachment loop, cyclic constraint or forced ride. |
| Kick × bale, wheel or plank | Tip a stack, rotate the cart off-axis or depress the end struck. | Prevent stacked hits during one animation and force amplification between constraints. |
| Kick × friend | Playful nudge by default. A deliberately receptive pose permits a bigger launch. | Short protection on landing. Never chain-stun an unwilling player. |
| Rider × cart | Step in over the low rear lip or jump aboard. Weight shifts the bed. Bail from a moving cart. | A passenger remains a player. Inversion, disconnect and reset cannot trap them under a hard attachment. |
| Bale × wheel | A bale jammed under a wheel can hold a load on a slope. Pulling it free starts the roll. | Tune shape and friction before adding a bespoke brake. A jam should be reversible. |
| Weight × seesaw | A slow crossing makes a ramp. A late landing on the long arm launches a light load. | Limit travel, angular speed and impact energy. Never pinch a capsule at the pivot. |
| Collapse × motion | A voluntary flop keeps enough momentum to slide, roll or land in the bed. | The player keeps control of recovery. Never require an exact bone pose to stand. |

### Three interactions worth protecting

- **A terrible parking brake.** One horse holds the cart uphill by its teeth. A second adds hay until the first starts sliding. A third asks a question. Answering it releases the cart. Make the strain visible so the others have a moment to intervene.
- **The polite rescue.** A collapsed friend offers a tow. Halfway to safety they stand and the rescuer, still pulling, trots a few steps into the empty space. Let momentum carry the rescuer forward.
- **Cargo with opinions.** One friend balances in the bed and shifts weight on a turn. A second insists on a tidy stack. A third can use the seesaw as a loading ramp. An overturned cart becomes a low platform until righted.

A fully simulated skeleton on every machine is a poor first bet. Start with a bounded moving body and a loose visual pose. Try a more physical ragdoll only if playtesters cannot make interesting falls or recognise how another horse landed. Keep the kick predictable enough that an improved second attempt feels earned.

## Recovery and reset are part of the toy

Separate letting go, getting up, rescuing one object and resetting the whole scene. Release takes precedence over grip, kick and mount requests in the same update. Handle incapacitation, disconnect, stale commands and loss of input the same way. A returned player starts free.

1. A player can always get free, then stand on stable footing. If blocked under the cart, search close to the body and finally use a safe start. Keep the other players and props where they are.
2. An upside-down cart can be levered upright with a friend or pushed over with hay. Offer a local righting action if it stays stuck, only when the area is clear. A lost prop returns to its own free home point. Never duplicate a prop that is still held.
3. Let a solo tester reset immediately. With friends present, try unanimous confirmation from the connected participants with a short expiry. A veto, roster change or timeout cancels cleanly. Reset only the temporary Paddock. Never touch parcels, planet saves, earned cosmetics or unrelated levels.
4. On acceptance, invalidate old input, release constraints, clear impulses and transient effects, restore one cart, five bales and one plank, and return everyone upright. Stay connected. A late arrival sees the new arrangement once.

## Repository fit

At the planning baseline, [Pasture](../../Source/HorseGame/Pasture.cpp) supplies the replicated gait, movement and jump. [Ride Naqeeb](../../Source/HorseGame/Features/RideNaqeeb/RideNaqeeb.cpp) creates the animated model on rendered peers. The dedicated server has no Naqeeb mesh to interrogate. Use an authoritative gameplay reach volume relative to the horse and a bounded aim direction. Match the muzzle animation to that result. Do not drive reach from a client bone transform.

- Follow [Build a slice](../slices.md). Isolate the level and each behaviour under its own feature. Use [UPastureFeature](../../Source/HorseGame/Foundation/PastureFeature.h) for world and horse setup. Keep any shared foundation changes separate. Preserve the existing camera, gait controls, B on the planet globe, Escape menus and reserved rail keys.
- Let the owning player request intent and predict cosmetic anticipation. The server checks reach, line of sight, consent, occupancy, state, cooldown and reset generation. It owns contact, movement outcomes, claims and release. If a prediction fails, return to the real pose and explain it.
- Replicate durable outcomes such as who holds which grip, cart motion, passenger status, plank angle, body state and reset generation. Play isolated impact sounds, calls and dust once. Late joiners inherit the present, never a backlog of jokes.
- Start with one simple collision body per prop and bounded forces. Test a loaded cart before modelling independent suspension. Interpolate remote motion. Keep correction small enough that a peer can time a jump. When the cart goes quiet let it sleep.
- [The existing probe](../../Source/HorseGame/Foundation/PastureProbe.cpp) and [network test](../../Tools/test-server.sh) are two-player checks. Add a separate four-client run with per-client identity and assertions. Keep the existing two-client path. Include delay, disconnect and rejoin while moving, a simultaneous claim, an inverted cart and reset during a grab.
- Review from gameplay size with low-poly Naqeeb. Keep the silhouette of the tow loop distinct from the side grip. Hear a loaded axle, a muffled call, a bale thud and a failed kick without a scoreboard. Use [the verification rules](../contributing.md#verify-the-candidate) for every integrated change.

## Stop line

0.0.1 ends when four players can share the field at 80 FPS. Leave George, ropes, inventory, economy, XP, skill trees, mission infrastructure, story, large terrain generation and mandatory voice chat out. Do not spend the next week making a bigger field if people did not want to play on the little one.
