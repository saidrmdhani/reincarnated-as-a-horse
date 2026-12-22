# Game development checklist

This inventory tracks all 309 original terms and their original first-playtest priorities. It is not a promise to implement every technique: use the [roadmap](roadmap.md), playtesting and measurements to decide what serves the game. The [original priorities](feature-priorities.md) and [9bfdabe audit](feature-audit-9bfdabe.md) are preserved for comparison.

Broad source review: `8a60931`; TrailMenu join-error evidence updated at `899db28`. Historical observations are identified by revision and do not prove a rendering pass runs on every current map or device. Automated checks do not establish player enjoyment, physical controller behavior, or system-wide correctness.

**I** = implemented for the described scope; **P** = partial; **M** = no implementation found in inspected project paths; **E** = inherited engine behavior with the scope described, not bespoke implementation; **?** = unverified; **B** = blocked. A finding in one slice does not imply every map enables it. Missing or unverified entries are not automatically worth building.

P0–P3 are the original recommendations for the first four-player playtest; P0 failures could invalidate that test. Preserve gameplay at **80 FPS or above**, measured on a rendered multiplayer client, and validate player-facing decisions in a real four-person session.

Current priorities for action:

- **P0:** Finish jump correction and loss investigation, assess gait acceleration and braking, validate shared interaction and recovery across four players, observe an unprompted session, and keep the rendered performance gate passing. Many P0 entries are partial because a scoped implementation is not evidence of player understanding or universal correctness.
- **P1:** Assess camera look-ahead, define and measure a multiplayer bandwidth budget, add a suitable fuzz target if it addresses a concrete failure mode, and follow up the partial movement, interface and reliability findings. Physical-controller checks and usability measurements still require appropriate hardware and participants.
- **P2:** Revisit optional world, interface and rendering work as player needs and measurements justify it. Confirm active renderer paths rather than inferring them from engine support.
- **P3:** Defer specialized techniques without a demonstrated design or performance need. Missing entries describe inspected project paths, not a commitment to implement them.

Run `python3 Tools/check-feature-checklist.py` after editing this inventory to check the original category/name/priority pairs and summary counts. The preserved historical audit may contain machine-local capture paths; those are historical context, not portable validation artifacts.

| Priority | I | P | M | E | ? | B | Total |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| P0 | 4 | 39 | 0 | 0 | 1 | 0 | 44 |
| P1 | 9 | 37 | 3 | 3 | 16 | 0 | 68 |
| P2 | 22 | 40 | 6 | 4 | 25 | 0 | 97 |
| P3 | 6 | 20 | 32 | 5 | 37 | 0 | 100 |
| All | 41 | 136 | 41 | 12 | 79 | 0 | 309 |

## Game feel

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P0 | Camera damping / smoothing | I | Follow and collision recovery with reduced-motion support. [Evidence](../Source/HorseGame/Features/RideNaqeeb/RidingFeel.h) |
| P0 | Acceleration curves | P | Gait-dependent acceleration limits; authored speed/time curves and player tuning unverified. [Evidence](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P0 | Deceleration / friction curves | P | Flop drag and cart braking exist; normal riding uses engine defaults. [Evidence](../Source/HorseGame/Features/PaddockFlop/FlopMotion.h) |
| P0 | Slope handling | P | Slope-aware pose and flop sliding; complete traversability and feel untested. [Evidence](../Source/HorseGame/Features/RideNaqeeb/RideNaqeeb.cpp) |
| P0 | Animation principles (anticipation, follow-through, overshoot) | P | Kick anticipation and settling exist; player-facing quality needs playtesting. [Evidence](../Source/HorseGame/Features/PaddockExpression/PaddockExpression.cpp) |
| P0 | Ragdoll / active ragdoll | P | Swept capsule and procedural limp, without full articulated active ragdoll. [Evidence](../Tools/PaddockFlop/README.md) |
| P0 | Readability / telegraphing | P | Wind-up, poses and captions; observer understanding untested. [Evidence](../Source/HorseGame/Features/PaddockExpression/PaddockExpression.cpp) |
| P0 | Weight / heft | P | Mass, springs, braking and load effects; perceived heft unverified. [Evidence](../Source/HorseGame/Features/PaddockToys/PaddockToys.cpp) |
| P0 | Momentum preservation | P | Collapse preserves bounded velocity; other transitions unassessed. [Evidence](../Source/HorseGame/Features/PaddockFlop/FlopMotion.h) |
| P1 | Coyote time | P | A 0.12 s grace window and multiplayer probes exist. Correction and replay behavior under packet loss remains under investigation. [Movement](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P1 | Jump buffering | P | A 0.15 s landing window and multiplayer probes exist. A press sampled as a server correction arrives is kept and jumps at most once, tested with every move corrected at 80 ms added lag and 5% loss. Heavier loss and real networks remain open. [Movement](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P1 | Input buffering | P | Landing jump queue exists; no general action queue found. [Evidence](../Source/HorseGame/Pasture.cpp) |
| P1 | Camera lead / look-ahead | M | Follow and collision handling exist; no intentional forward velocity target found in inspected code. [Evidence](../Source/HorseGame/Features/RideNaqeeb/RidingFeel.h) |
| P1 | Air control | P | Bounded tuning and trajectory probe exist; player feel and network jump reliability remain open. [Evidence](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P1 | Step-up / step offset | E | Unreal character step-up defaults and toy step permission; practical coverage incomplete. [Evidence](../Source/HorseGame/Features/PaddockToys/PaddockToys.cpp) |
| P1 | Animation cancelling | P | Calls can cancel and gait blends retarget; no general action cancel window found. [Evidence](../Source/HorseGame/Features/PaddockExpression/PaddockExpression.cpp) |
| P1 | Easing curves | I | Springs, exponential easing and smoothstep support riding feedback. [Evidence](../Source/HorseGame/Features/RideNaqeeb/RidingFeel.h) |
| P1 | Inverse kinematics (IK) / foot planting | P | Opt-in date-grove dance solves hoof planting; terrain-adaptive locomotion IK unestablished. [Evidence](../Tools/DateGrove/README.md) |
| P1 | Procedural animation | I | Riding lean, slope, tail and gaze overlays run during play. [Evidence](../Source/HorseGame/Features/RideNaqeeb/RideNaqeeb.cpp) |
| P1 | Feedback layering (sound + visual + haptic) | P | Some events combine feedback; not every action or physical device verified. [Evidence](../Source/HorseGame/Features/GameFeelFeedback/GameFeelFeedback.cpp) |
| P1 | Input dead zones / response curves | P | Radial dead zone and response curve exist; physical-device tuning unverified. [Evidence](../Source/HorseGame/Foundation/RidingInput.h) |
| P1 | Turn rate / sensitivity curves | P | Gait-dependent facing and adjustable look; broader tuning unverified. [Evidence](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P2 | Impact frame | M | No dedicated single-frame impact effect found in inspected code. [Evidence](../Source/HorseGame/Features/PaddockExpression/PaddockExpression.cpp) |
| P2 | Variable jump height | P | Held jump modulates ascent; loss, corrections and player tuning remain open. [Evidence](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P2 | Corner correction | P | Collision-aware pivot retreat; no overhead jump-corner correction found. [Evidence](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P2 | Ledge forgiveness | P | Coyote grace exists; assisted landing and network reliability remain incomplete. [Evidence](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P2 | Squash and stretch | P | Takeoff and landing squash exist; other actions not assessed. [Evidence](../Source/HorseGame/Features/RideNaqeeb/RidingFeel.h) |
| P2 | Juice | P | Landing and gait cues exist; quality and coverage need playtesting. [Evidence](../Source/HorseGame/Features/RideNaqeeb/RidingFeel.h) |
| P2 | Haptics / rumble | P | Adjustable landing and kick pulses; physical hardware unverified. [Evidence](../Source/HorseGame/Features/GameFeelFeedback/GameFeelFeedback.cpp) |
| P3 | Hitstop | M | No impact freeze found in inspected source. [Evidence](../Source/HorseGame/Features/RideNaqeeb/RidingFeel.h) |
| P3 | Screen shake / trauma | P | Landing camera dip; no accumulated trauma model found. [Evidence](../Source/HorseGame/Features/RideNaqeeb/RidingFeel.h) |
| P3 | Apex hang / gravity modulation | P | Conditional held-ascent gravity reduction; general tuning and network reliability remain open. [Evidence](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P3 | Fast fall | M | No intentional accelerated-descent input found in inspected source. [Evidence](../Source/HorseGame/Pasture.cpp) |
| P3 | Root motion | M | Clips are sampled for presentation; no root-driven locomotion found. [Evidence](../Source/HorseGame/Features/RideNaqeeb/NaqeebAnim.cpp) |
| P3 | Motion matching | M | Gait clips are blended; no pose-search system found. [Evidence](../Source/HorseGame/Features/RideNaqeeb/NaqeebAnim.cpp) |
| P3 | Adaptive triggers | M | No trigger-resistance integration found in inspected source. [Evidence](../Source/HorseGame/Features/GameFeelFeedback/GameFeelFeedback.cpp) |
| P3 | Aim assist / magnetism | P | Nearest reachable grip has a cone; kicks remain directional. [Evidence](../Source/HorseGame/Features/PaddockMouth/PaddockRules.h) |

## Fun and motivation

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P0 | Core loop | P | Grip, haul, launch, rescue and reset exist; unprompted group loop unverified. [Evidence](../Tools/PaddockToys/README.md) |
| P0 | Emergence | P | Physical interactions combine; player-invented outcomes unobserved. [Evidence](../Source/HorseGame/Features/PaddockToys/PaddockToys.cpp) |
| P0 | Systemic design | P | Shared grip, force and consent rules; wider coverage unassessed. [Evidence](../Source/HorseGame/Features/PaddockToys/PaddockToys.cpp) |
| P0 | Affordance | P | Handles, tow loop and board ends exist; unaided recognition untested. [Evidence](../Tools/PaddockToys/README.md) |
| P0 | Signifiers | P | Bale counts and differentiated handles exist; interpretation untested. [Evidence](../Tools/PaddockToys/README.md) |
| P0 | Intrinsic vs extrinsic motivation | ? | No recorded human motivation or engagement comparison. [Evidence](../docs/paddock/playtest.md) |
| P0 | Player agency | P | Release, self-rescue and reset voting exist; broader experience untested. [Evidence](../Source/HorseGame/Features/PaddockMouth/PaddockMouth.cpp) |
| P0 | Player expression | I | Cosmetic looks, gaze, calls and poses support expression. [Evidence](../Source/HorseGame/Features/HorseStyles/HorseLookComponent.cpp) |
| P0 | Sandbox / toybox | P | Rearrangeable cart, bales and plank; real-player enjoyment unverified. [Evidence](../Tools/PaddockToys/README.md) |
| P0 | Teach by doing | P | Manipulable toys and optional guide exist; independent learning unobserved. [Evidence](../Tools/Paddock/README.md) |
| P0 | Social presence | P | Replicated calls and poses exist; real social experience unverified. [Evidence](../Source/HorseGame/Features/PaddockExpression/PaddockExpression.cpp) |
| P1 | Flow | ? | No sustained unprompted session evidence. [Evidence](../docs/paddock/playtest.md) |
| P1 | Mastery curve | ? | No learning or longitudinal skill data. [Evidence](../docs/paddock/playtest.md) |
| P1 | Risk vs reward | P | Load and forces create outcomes; perceived stakes and reward unmeasured. [Evidence](../Source/HorseGame/Features/PaddockToys/PaddockToys.cpp) |
| P1 | Meaningful choice | P | Release, recovery and veto choices exist; player meaning unverified. [Evidence](../Source/HorseGame/Features/PaddockMouth/PaddockMouth.cpp) |
| P1 | Onboarding / first-time user experience (FTUE) | P | A dismissible controls guide and join-address examples help players start; first-visit learning and the wider walkthrough remain unassessed. [Paddock](../Tools/Paddock/README.md), [join menu](../Tools/TrailMenu/README.md) |
| P1 | Replayability | ? | Reset exists; voluntary repeat or return unrecorded. [Evidence](../docs/paddock/playtest.md) |
| P2 | Discoverability / secrets | P | Optional trail-end surprise exists; player discovery untested. [Evidence](../Tools/DateGrove/README.md) |
| P2 | Difficulty curve / pacing | M | No staged difficulty system found in inspected Paddock source. [Evidence](../docs/paddock/playtest.md) |
| P2 | Environmental storytelling | P | Built structures exist; narrative interpretation untested. [Evidence](../Tools/PineValley/README.md) |
| P2 | Ambient life | I | Optional valley includes birds, wind and a passerby; not all maps. [Evidence](../Tools/PineValley/README.md) |
| P2 | Points of interest density | P | Landmarks are placed; density target not validated. [Evidence](../Source/HorseGame/Features/MeadowVista/MeadowVistaActor.cpp) |
| P2 | Weenies / landmarks (navigation magnets) | P | Stable and windmill are visible; navigation attraction untested. [Evidence](../Source/HorseGame/Features/MeadowVista/MeadowVistaActor.cpp) |
| P2 | Diegetic UI | ? | Floating captions and physical cues do not by themselves establish diegetic UI. [Evidence](../Source/HorseGame/Features/PaddockExpression/PaddockExpression.cpp) |
| P2 | Daily rhythm / day-night routines | P | Optional shared day/weather cycle; daily character routines unestablished. [Evidence](../Source/HorseGame/Features/Weather/WeatherState.cpp) |
| P2 | Photo mode | M | Developer captures exist; no player photo mode found in inspected source. [Evidence](../Source/HorseGame/Features/RideNaqeeb/RideNaqeeb.cpp) |
| P3 | Meta loop | M | Persistent looks exist; no progression cycle found in inspected Paddock source. [Evidence](../Source/HorseGame/Features/HorseStyles/HorseLookComponent.cpp) |
| P3 | Variable reward | M | No randomized reward schedule found in inspected Paddock source. [Evidence](../Tools/Paddock/README.md) |
| P3 | Rubber-banding (difficulty) | M | No adaptive catch-up difficulty found in inspected Paddock source. [Evidence](../Tools/Paddock/README.md) |
| P3 | Golden path | P | Valley has an authored trail; Paddock has no prescribed progression. [Evidence](../Tools/PineValley/README.md) |
| P3 | Breadcrumbing | P | Physical trail guides travel; no objective-cue chain established. [Evidence](../Tools/PineValley/README.md) |
| P3 | Collections / completionism | M | Cosmetics exist; no collection ledger found in inspected source. [Evidence](../Source/HorseGame/Features/HorseStyles/HorseLookComponent.cpp) |

## Responsiveness

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P0 | Perceived latency | P | Local prediction and gait cues exist; input-to-display and player perception unmeasured. [Evidence](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P0 | Instant feedback | P | Local movement and some visual cues respond immediately; invalid join input produces an error that clears when the value changes. Whole-game coverage is unestablished. [Join menu](../Tools/TrailMenu/README.md), [gameplay cues](../Source/HorseGame/Features/PaddockExpression/PaddockExpression.cpp) |
| P1 | Graceful degradation | P | Join failures expose retry or manual-address fallback; invalid input is retained for correction. Wider resilience is unverified. [Evidence](../Tools/TrailMenu/README.md) |
| P1 | Debounce / throttle | P | Calls and kicks are rate-limited; no universal input throttle asserted. [Evidence](../Source/HorseGame/Features/PaddockExpression/PaddockExpression.cpp) |
| P2 | Optimistic UI | M | Join displays progress; no speculative UI commit and rollback found in inspected menu. [Evidence](../Source/HorseGame/Features/TrailMenu/TrailMenu.cpp) |
| P2 | Prefetching | P | Optional ground streaming requests tiles ahead of rider travel; global coverage unestablished. [Evidence](../Source/HorseGame/Features/GroundStreaming/GroundStreaming.h) |
| P3 | Progressive enhancement | P | Manual address fallback exists when online ride codes are unavailable. [Evidence](../Tools/TrailMenu/README.md) |
| P3 | Skeleton screens / placeholders | M | Join progress exists; no skeleton content found in inspected menu. [Evidence](../Source/HorseGame/Features/TrailMenu/TrailMenu.cpp) |
| P3 | Loading masking (corridors, elevators, fades) | M | No dedicated loading transition or masking found in inspected source. [Evidence](../Source/HorseGame/Features/TrailMenu/TrailMenu.cpp) |

## Interface

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P0 | Accessibility (remapping, subtitles, colour-blind modes, motion comfort) | P | Paddock keyboard remapping, reduced motion and haptics settings exist; invalid join input remains editable after rejection. Address entry still requires a keyboard, physical controller use is unverified, and broader remapping, subtitles and color modes remain open. [Paddock](../Tools/Paddock/README.md), [join menu](../Tools/TrailMenu/README.md) |
| P1 | Progressive disclosure | P | Menu subpages and optional controls guide; full-interface assessment missing. [Evidence](../Source/HorseGame/Features/TrailMenu/TrailMenu.cpp) |
| P1 | Visual hierarchy | P | Labels, headings and selected rows use different styles; broader usability unassessed. [Evidence](../Source/HorseGame/Features/TrailMenu/TrailMenu.cpp) |
| P1 | Hick's law | ? | Choices are grouped into pages; decision-time study not found. [Evidence](../Source/HorseGame/Features/TrailMenu/TrailMenu.cpp) |
| P1 | Recognition over recall | P | Visible controls and contextual guide; effectiveness untested. [Evidence](../Tools/Paddock/README.md) |
| P1 | Consistency / standards | P | Shared navigation and action labels exist; whole-game consistency unreviewed. [Evidence](../Source/HorseGame/Features/TrailMenu/TrailMenu.cpp) |
| P1 | Mental model | ? | Prompts and consent exist; player understanding needs observation. [Evidence](../Source/HorseGame/Features/PaddockMouth/PaddockMouth.cpp) |
| P1 | Contextual prompts | P | Paddock guidance adapts to recovery, grip and device; join validation shows correction examples. Wider coverage remains unassessed. [Paddock](../Source/HorseGame/Features/PaddockMouth/PaddockMouth.cpp), [join menu](../Tools/TrailMenu/README.md) |
| P1 | Focus states / controller navigation | P | Invalid join input returns selection to the retained text field; simulated controller navigation and keyboard correction are probed. Text entry still requires a keyboard, and physical controller validation remains open. [Evidence](../Tools/TrailMenu/README.md) |
| P1 | Readable text at distance (legibility) | P | View-scaled menu and world-space captions exist; viewing-distance study missing. [Evidence](../Source/HorseGame/Features/TrailMenu/TrailMenu.cpp) |
| P2 | Information scent | P | Named actions, join states and controls signal destinations; comprehension untested. [Evidence](../Source/HorseGame/Features/TrailMenu/TrailMenu.cpp) |
| P2 | Gestalt principles | P | Menu uses grouping and repeated styles; player study missing. [Evidence](../Source/HorseGame/Features/TrailMenu/TrailMenu.cpp) |
| P2 | Fitts's law | ? | Mouse regions exist; acquisition-time or miss-rate measurements missing. [Evidence](../Source/HorseGame/Features/TrailMenu/TrailMenu.cpp) |
| P2 | Wayfinding | P | Optional world browser has heading and map; general destination guidance unestablished. [Evidence](../Tools/WorldBrowser/README.md) |
| P2 | Safe area / overscan | P | Menu scales with viewport; platform safe-zone handling not found. [Evidence](../Source/HorseGame/Features/TrailMenu/TrailMenu.cpp) |
| P2 | Localization | M | No translation resources or locale workflow found in inspected project paths. [Evidence](../Source/HorseGame/Features/TrailMenu/TrailMenu.cpp) |
| P3 | Minimap / compass | P | Opened browser shows heading and north; no always-on riding minimap established. [Evidence](../Tools/WorldBrowser/README.md) |
| P3 | Waypoints / markers | P | Map selection and reach path exist; no general in-world player waypoint found. [Evidence](../Tools/WorldBrowser/README.md) |

## Responsiveness and multiplayer

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P0 | Client-side prediction | P | Custom saved moves and character prediction exist; not all actions are predicted. [Evidence](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P0 | Server reconciliation | P | Saved-move replay restores riding controls; coverage outside riding remains unassessed. [Evidence](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P0 | Rubber-banding (network) | P | Position snaps are counted; broad experience and causes are unverified. [Evidence](../Source/HorseGame/Features/GroundStreaming/GroundStreamingProbe.cpp) |
| P0 | Entity interpolation | P | Flop interpolation and character network smoothing exist; other entities unassessed. [Evidence](../Source/HorseGame/Features/PaddockFlop/PaddockFlop.cpp) |
| P0 | Authoritative server | P | Server validates grips and ownership; global authority coverage unassessed. [Evidence](../Source/HorseGame/Features/PaddockMouth/PaddockMouth.cpp) |
| P0 | Systems correctness | P | Tests cover specific cases; no whole-system correctness proof. [Evidence](../Tools/Paddock/check.sh) |
| P0 | Liveness | P | Reset votes expire and disconnect cancels; universal progress unproven. [Evidence](../Source/HorseGame/Features/PaddockMouth/PaddockMouth.cpp) |
| P0 | Race conditions | P | Rapid toggle and already-occupied grip selection have probes; simultaneous contention is not proven by those probes. [Evidence](../Source/HorseGame/Features/PaddockMouth/PaddockMouthToggleProbe.cpp) |
| P0 | Idempotency | P | Repeated spin identifiers are rejected; other actions can be toggles. [Evidence](../Source/HorseGame/Features/SpinJump/SpinJump.cpp) |
| P0 | Atomicity | P | Bridge history uses temp-file and move; broad transaction guarantees unproven. [Evidence](../Source/HorseGame/Features/BridgeSpan/BridgeSpanActor.cpp) |
| P0 | Invariants | P | Seed sweeps check geometry properties; project-wide coverage incomplete. [Evidence](../Tools/GenerationField/tests.cpp) |
| P0 | Regression gates | P | Build, probes and FPS gate exist; expected test counts are not universally enforced. [Evidence](../Tools/verify.sh) |
| P1 | Tick rate | P | Toys request network update frequency; project-wide simulation tick policy unestablished. [Evidence](../Source/HorseGame/Features/PaddockToys/PaddockToys.cpp) |
| P1 | Jitter buffer | ? | Smoothing exists; no project-level timed buffer found, engine internals not fully audited. [Evidence](../Source/HorseGame/Features/PaddockFlop/PaddockFlop.cpp) |
| P1 | Clock synchronization | P | Uses Unreal server world time; accuracy and drift unmeasured. [Evidence](../Source/HorseGame/Features/Weather/ClimateDirector.cpp) |
| P1 | Input-to-photon latency | ? | Frame times do not measure physical input-to-display latency. [Evidence](../Tools/PaddockField/ride.py) |
| P1 | Bandwidth budget | M | No measured per-player bytes-per-second budget found in inspected project paths. [Evidence](../Tools/PaddockField/README.md) |
| P1 | Cheat resistance | P | Server validates reach, line of sight and ownership; comprehensive review missing. [Evidence](../Source/HorseGame/Features/PaddockMouth/PaddockMouth.cpp) |
| P1 | Deadlock freedom | P | Tow constraints prevent a particular cycle; no system-wide proof. [Evidence](../Source/HorseGame/Features/PaddockFlop/FlopMotion.h) |
| P1 | Livelock | ? | Finite recovery tests do not prove absence of non-progress loops. [Evidence](../Tools/Paddock/check.sh) |
| P1 | Starvation | ? | Bounded jobs do not prove fairness or bounded waiting. [Evidence](../Source/HorseGame/Features/GroundStreaming/GroundStreamingActor.cpp) |
| P1 | Eventual consistency | P | Rejoin and replicated state paths exist; universal convergence unproven. [Evidence](../Source/HorseGame/Features/Weather/WeatherState.cpp) |
| P1 | Determinism | P | Generation has pinned outputs; whole simulation determinism unestablished. [Evidence](../Source/HorseGame/Features/GenerationField/DetMath.h) |
| P1 | Fixed timestep | P | Riding uses bounded substeps; no global fixed-step guarantee. [Evidence](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P1 | Vacuously true | P | Negative-path tests exist; runner does not enforce expected count per prefix. [Evidence](../Tools/test-unit.sh) |
| P1 | Fuzzing | M | Fixed seed sweeps exist; no dedicated fuzz target found in inspected project paths. [Evidence](../Tools/GenerationField/tests.cpp) |
| P1 | Property-based testing | P | Geometry properties are checked over seeds; broad generator and shrinker coverage missing. [Evidence](../Tools/GenerationField/tests.cpp) |
| P2 | Extrapolation / dead reckoning | E | Unreal simulated character proxies use velocity-based movement; toys unassessed. [Evidence](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P2 | Snapshot compression / delta encoding | P | Packed input and quantized positions exist; custom full-world codec and bandwidth unmeasured. [Evidence](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P2 | Interest management / relevancy | P | Toys are always relevant; engine relevancy exists but no large-session policy found. [Evidence](../Source/HorseGame/Features/PaddockToys/PaddockToys.cpp) |
| P2 | Linearizability | ? | Exclusive ownership checks exist; concurrent real-time ordering unproven. [Evidence](../Source/HorseGame/Features/PaddockToys/PaddockToys.cpp) |
| P2 | Large-world coordinates / origin rebasing | ? | Tiles exist; no explicit game-wide rebasing path verified. [Evidence](../Source/HorseGame/Features/GroundStreaming/GroundStreamingActor.cpp) |
| P2 | Golden / snapshot tests | I | A deterministic-math golden digest is checked; broad image snapshots are not implied. [Evidence](../Tools/GenerationField/tests.cpp) |
| P3 | Lag compensation / rewind | M | Kick sweep uses current server geometry; no target rewind found in inspected gameplay. [Evidence](../Source/HorseGame/Features/PaddockExpression/PaddockExpression.cpp) |
| P3 | Rollback netcode | M | Owner prediction/replay exists; shared-world rollback not found in inspected gameplay. [Evidence](../Source/HorseGame/Foundation/RidingMovement.cpp) |
| P3 | Serializability | ? | No transaction-history serializability proof or tests identified. [Evidence](../Source/HorseGame/Features/PaddockMouth/PaddockMouth.cpp) |
| P3 | Floating-point determinism | P | Generation pins math output; cross-platform runtime physics unverified. [Evidence](../Source/HorseGame/Features/GenerationField/DetMath.h) |

## Performance

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P0 | Frame budget | I | Rolling 80-frame window must fit in 1,000 ms; this is a test gate, not a universal runtime guarantee. [Evidence](../Tools/perf-check.sh) |
| P0 | Frame pacing | P | Rolling windows and maxima are recorded; individual-frame pacing not guaranteed. [Evidence](../Tools/PaddockField/ride.py) |
| P0 | Percentile frame times (p99 / 1 % lows) | P | P99 frame time reported; separate 1% low FPS is not calculated. [Evidence](../Tools/PaddockField/ride.py) |
| P0 | Hitches / stutter | P | Worst window and maximum frame recorded; not all devices and scenes covered. [Evidence](../Tools/perf-check.sh) |
| P0 | Profiling / GPU timers | P | HUD and CSV expose thread and GPU timing where available; hardware coverage unverified. [Evidence](../Source/HorseGame/Features/PlaytestHud/PlaytestHud.cpp) |
| P1 | CPU-bound vs GPU-bound | P | Thread and GPU timings support manual diagnosis; no automated attribution. [Evidence](../Source/HorseGame/Features/PlaytestHud/PlaytestHud.cpp) |
| P1 | Draw calls | P | Counter and batching evidence exists; no project-wide budget found. [Evidence](../Tools/BiomeRecipes/README.md) |
| P1 | Instancing / batching | I | Meadow and woodland use instanced cover batches. [Evidence](../Source/HorseGame/Features/MeadowCover/MeadowCoverActor.cpp) |
| P1 | Shader precompilation / pipeline cache | E | Historical Vulkan run reported PSO precaching; no project cache coverage established. [Evidence](../docs/feature-audit-9bfdabe.md) |
| P2 | Bandwidth-bound / fill-rate-bound | ? | No controlled bandwidth or fill-rate isolation established. [Evidence](../Tools/Weather/csvstat.py) |
| P2 | State changes | ? | No instrumented render-state budget confirmed. [Evidence](../Tools/Weather/csvstat.py) |
| P2 | LOD (level of detail) | I | Optional terrain selects coarser visual meshes by distance. [Evidence](../Source/HorseGame/Features/GroundStreaming/GroundStreaming.h) |
| P2 | HLOD | ? | No authored hierarchical replacement found in inspected text; assets unverified. [Evidence](../Source/HorseGame/Features/GroundStreaming/GroundStreaming.h) |
| P2 | Culling (frustum, occlusion, distance, small-object) | P | Cover explicitly distance-culls; other methods and assets unverified. [Evidence](../Source/HorseGame/Features/MeadowCover/MeadowCoverActor.cpp) |
| P2 | Streaming | P | Optional tile build, apply and retire exist; other world streaming unverified. [Evidence](../Source/HorseGame/Features/GroundStreaming/GroundStreamingActor.cpp) |
| P2 | Asset compression (texture, mesh) | ? | Cooked sizes, compression and targets unmeasured. [Evidence](../Config/DefaultGame.ini) |
| P2 | Shader permutations | E | Engine shader variants were recorded; no project permutation budget verified. [Evidence](../docs/feature-audit-9bfdabe.md) |
| P2 | Time slicing / amortization | P | Tile application and world-browser steps are budgeted; time limit is not preemptive. [Evidence](../Source/HorseGame/Features/GroundStreaming/GroundStreamingActor.cpp) |
| P2 | Job system / multithreading | P | Ground and globe work dispatch engine background jobs; wider scheduling unassessed. [Evidence](../Source/HorseGame/Features/GroundStreaming/GroundStreamingActor.cpp) |
| P2 | Data-oriented design / cache locality | P | Compact geometry arrays and batched builds exist; cache locality unmeasured. [Evidence](../Source/HorseGame/Features/GroundStreaming/GroundStreaming.h) |
| P2 | Memory pools / allocation-free frames | P | Effect and component reuse exist; allocation-free gameplay frames unproven. [Evidence](../Source/HorseGame/Features/PineValley/HoofSpray.cpp) |
| P2 | Dynamic resolution / upscaling | ? | Adaptive resolution or upscaler during gameplay not confirmed. [Evidence](../Config/DefaultEngine.ini) |
| P2 | Overdraw | ? | No measured overdraw target or gate identified. [Evidence](../Tools/Weather/csvstat.py) |
| P3 | GPU-driven rendering | ? | No project-authored pipeline identified; backend untraced. [Evidence](../Config/DefaultEngine.ini) |
| P3 | Indirect draws | ? | No explicit project submission found; backend untraced. [Evidence](../Config/DefaultEngine.ini) |
| P3 | Impostors | ? | No authored switch found in inspected text; assets and engine behavior unverified. [Evidence](../Config/DefaultEngine.ini) |
| P3 | Hierarchical Z-buffer (HZB) | ? | Engine settings alone do not establish active HZB occlusion. [Evidence](../Config/DefaultEngine.ini) |
| P3 | Register pressure / occupancy | ? | No register or occupancy measurements found. [Evidence](../Tools/Weather/csvstat.py) |
| P3 | Async compute | E | Historical Vulkan backend reported support enabled; actual project pass overlap unmeasured. [Evidence](../docs/feature-audit-9bfdabe.md) |
| P3 | Variable rate shading (VRS) | E | Historical backend reported support; active gameplay shading rate unestablished. [Evidence](../docs/feature-audit-9bfdabe.md) |
| P3 | Thermal throttling | ? | A short floor check does not establish sustained temperatures or clocks. [Evidence](../Tools/PaddockField/ride.py) |

## Light

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P1 | PBR (physically based rendering) | I | Lit materials author base color, roughness, specular and normals. [Evidence](../Tools/Weather/shading.py) |
| P1 | Linear colour space | E | Unreal linear color and lighting pipeline; end-to-end output unverified. [Evidence](../Tools/PineValley/import_scene.py) |
| P2 | HDR rendering | ? | Current rendering and display-output mode unverified. [Evidence](../Config/DefaultEngine.ini) |
| P2 | Global illumination (GI) | ? | Dynamic GI was disabled in a historical profile; current runtime unverified. [Evidence](../Tools/Weather/PRODUCTION.md) |
| P2 | Light probes / reflection probes | P | Captured skylight exists; local probe array unconfirmed. [Evidence](../Tools/PineValley/import_scene.py) |
| P2 | Image-based lighting (IBL) | I | Pine Valley uses a real-time captured skylight. [Evidence](../Tools/PineValley/import_scene.py) |
| P2 | Area lights | ? | No source-created rectangular light found; binary assets unverified. [Evidence](../Source/HorseGame/Features/MeadowVista/MeadowVistaActor.cpp) |
| P2 | Emissive surfaces | I | Authored material emissive outputs exist. [Evidence](../Tools/PineValley/import_scene.py) |
| P2 | Physically based sun and sky intensity | P | Directional lux and temperature are configured with art-directed exposure. [Evidence](../Source/HorseGame/Features/MeadowVista/MeadowVistaActor.cpp) |
| P3 | Multi-bounce GI | ? | Dynamic GI was disabled in a historical profile; current runtime unverified. [Evidence](../Tools/Weather/PRODUCTION.md) |
| P3 | Path tracing | ? | No project mode found; runtime permutations unverified. [Evidence](../Config/DefaultEngine.ini) |
| P3 | Ray tracing (hardware ray queries) | ? | Historical target had ray tracing off; current targets unverified. [Evidence](../Config/DefaultEngine.ini) |
| P3 | BVH / BLAS / TLAS | ? | Active structures and runtime path unverified. [Evidence](../Config/DefaultEngine.ini) |
| P3 | Radiance cache / irradiance cache | ? | Active cache path unverified. [Evidence](../Config/DefaultEngine.ini) |
| P3 | DDGI (dynamic diffuse GI probes) | M | No project probe-grid integration found in inspected source. [Evidence](../Source/HorseGame/Features/MeadowVista/MeadowVistaActor.cpp) |
| P3 | Surfels | M | No project surfel lighting integration found in inspected source. [Evidence](../Source/HorseGame/Features/MeadowVista/MeadowVistaActor.cpp) |
| P3 | Voxel GI | M | No project voxel GI integration found in inspected source. [Evidence](../Source/HorseGame/Features/MeadowVista/MeadowVistaActor.cpp) |
| P3 | Screen-space GI (SSGI) | ? | Active renderer path unverified. [Evidence](../Config/DefaultEngine.ini) |
| P3 | ReSTIR (DI / GI) | M | No project integration found in inspected source and configuration. [Evidence](../Config/DefaultEngine.ini) |
| P3 | Importance sampling | ? | Active engine integrator behavior unverified. [Evidence](../Config/DefaultEngine.ini) |
| P3 | Next-event estimation | ? | Active engine integrator behavior unverified. [Evidence](../Config/DefaultEngine.ini) |
| P3 | Russian roulette | ? | Active engine integrator behavior unverified. [Evidence](../Config/DefaultEngine.ini) |
| P3 | Photometric lights / IES profiles | ? | No source integration located; binary assets unverified. [Evidence](../Source/HorseGame/Features/MeadowVista/MeadowVistaActor.cpp) |
| P3 | Light clustering / tiled lighting | E | Engine light-grid work was recorded in the earlier profile; current runtime unverified. [Evidence](../docs/feature-audit-9bfdabe.md) |
| P3 | Caustics | P | Stylized water material pattern; no physical caustic transport established. [Evidence](../Tools/PineValley/import_scene.py) |

## Shadows and darkness

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P1 | Shadow maps | I | Dynamic directional shadow distance is configured. [Evidence](../Source/HorseGame/Features/MeadowVista/MeadowVistaActor.cpp) |
| P1 | Contact shadows | I | Selected sun configures screen-space contact shadows. [Evidence](../Source/HorseGame/Features/Weather/ClimateDirector.cpp) |
| P1 | Shadow bias / acne / peter-panning | ? | No artifact-specific verification identified. [Evidence](../Source/HorseGame/Features/MeadowVista/MeadowVistaActor.cpp) |
| P2 | Cascaded shadow maps | E | Engine cascades were observed in a historical profile; current runtime unverified. [Evidence](../Tools/Weather/PRODUCTION.md) |
| P2 | Virtual shadow maps | ? | Historical profile disabled VSM; current targets unverified. [Evidence](../Tools/Weather/PRODUCTION.md) |
| P2 | Ambient occlusion (SSAO / GTAO / RTAO) | P | Contact darkening exists; specific runtime AO pass unverified. [Evidence](../Tools/Weather/shading.py) |
| P2 | Capsule shadows (characters) | ? | No setup located in source; assets unverified. [Evidence](../Source/HorseGame/Features/RideNaqeeb/NaqeebAnim.cpp) |
| P3 | Ray-traced shadows | ? | Historical profile disabled ray tracing; current targets unverified. [Evidence](../Tools/Weather/PRODUCTION.md) |
| P3 | PCF / PCSS soft shadows | ? | Active shadow filter unverified. [Evidence](../Config/DefaultEngine.ini) |
| P3 | Specular occlusion | ? | Active engine path unverified. [Evidence](../Tools/Weather/shading.py) |
| P3 | Bent normals | ? | No authored channel found; binary assets unverified. [Evidence](../Tools/Weather/shading.py) |

## Materials and surfaces

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P1 | Roughness / metalness workflow | P | Roughness and specular are authored; a metallic-texture workflow is unverified. [Evidence](../Tools/Weather/shading.py) |
| P2 | Translucency / transmission | I | Pine Valley water uses translucent lighting and depth-based opacity. [Evidence](../Tools/PineValley/import_scene.py) |
| P2 | Fresnel | I | Water uses grazing-angle sky and opacity response. [Evidence](../Tools/PineValley/import_scene.py) |
| P2 | Normal mapping | P | Water uses procedural normal perturbation; normal-map textures not established. [Evidence](../Tools/PineValley/import_scene.py) |
| P2 | Triplanar mapping | M | No three-axis texture projection found in inspected source; binary assets uninspected. [Evidence](../Tools/Weather/shading.py) |
| P2 | Decals | P | Fading instanced hoofprint meshes; no projected decal feature found. [Evidence](../Source/HorseGame/Features/Weather/HorseWeathering.cpp) |
| P2 | Weathering / wear masks | I | Coat wetness, mud, dust and snow and ground exposure masks. [Evidence](../Tools/Weather/coats.py) |
| P2 | Wetness / puddles | P | Weather drives wetness and puddle material response; current map and visual coverage vary. [Evidence](../Tools/Weather/shading.py) |
| P2 | Snow / dust accumulation | P | Coat and ground accumulation exists; current map and behavior coverage vary. [Evidence](../Source/HorseGame/Features/Weather/HorseWeathering.cpp) |
| P2 | Texel density | ? | Generators favor vertex color and procedural shading; no target verified. [Evidence](../Tools/Weather/shading.py) |
| P2 | Material layering / blending | P | Surface family blends wetness, snow and slush; no general layer framework established. [Evidence](../Tools/Weather/shading.py) |
| P3 | BRDF | E | Engine-lit material response; exact active shader unverified. [Evidence](../Tools/PineValley/import_scene.py) |
| P3 | GGX / microfacet model | ? | Active engine shader model unverified. [Evidence](../Tools/PineValley/import_scene.py) |
| P3 | Multi-scatter / energy compensation | ? | Active compensation unverified. [Evidence](../Tools/PineValley/import_scene.py) |
| P3 | Clear coat | M | No clear-coat layer found in inspected source; binary assets uninspected. [Evidence](../Tools/Weather/coats.py) |
| P3 | Sheen | P | Coat uses broad soft specular response; dedicated sheen BRDF unverified. [Evidence](../Tools/Weather/coats.py) |
| P3 | Anisotropy | M | No directional highlight model found in inspected source. [Evidence](../Tools/Weather/shading.py) |
| P3 | Subsurface scattering (SSS) | M | No active profile found in inspected source; binary assets uninspected. [Evidence](../Tools/Weather/shading.py) |
| P3 | Thin-film interference | M | No film shader found in inspected source. [Evidence](../Tools/Weather/shading.py) |
| P3 | Parallax occlusion mapping (POM) | M | No height traversal found in inspected source. [Evidence](../Tools/Weather/shading.py) |
| P3 | Displacement / tessellation | P | Vertex wind displaces foliage; no height-surface tessellation workflow found. [Evidence](../Tools/Weather/motion.py) |
| P3 | Detail maps | P | Procedural fine grain exists; dedicated detail textures not identified. [Evidence](../Tools/Weather/shading.py) |
| P3 | Texture bombing / anti-tiling | P | World-space grain varies surfaces; no texture bombing found. [Evidence](../Tools/Weather/shading.py) |
| P3 | Virtual texturing | ? | Active virtual textures not confirmed. [Evidence](../Config/DefaultEngine.ini) |
| P3 | Scanned / photogrammetry materials | M | No scanned-material library found in inspected source. [Evidence](../Tools/Weather/shading.py) |

## Reflections

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P2 | Reflection probes / box projection | P | SkyLight environment capture exists; local box-projected probes not located. [Evidence](../Tools/PineValley/import_scene.py) |
| P2 | Glossy reflections | P | Low-roughness water and puddles authored; current reflection pass not captured. [Evidence](../Tools/Weather/shading.py) |
| P3 | Screen-space reflections (SSR) | E | Engine SSR appeared in a historical profile; current runtime not verified. [Evidence](../Tools/Weather/PRODUCTION.md) |
| P3 | Ray-traced reflections | ? | Hardware ray tracing was off in historical target; current configurations unverified. [Evidence](../Tools/Weather/PRODUCTION.md) |
| P3 | Planar reflections | M | No planar capture found in inspected source; binary maps uninspected. [Evidence](../Tools/PineValley/import_scene.py) |
| P3 | Hybrid reflections (screen-space + ray traced + probe fallback) | ? | Three-stage chain not demonstrated; historical target disabled hardware ray tracing. [Evidence](../Tools/Weather/PRODUCTION.md) |

## Sky, air and water

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P2 | Physically based sky / atmospheric scattering | I | Earlier audit at 9bfdabe: Pine Valley creates SkyAtmosphere and links the directional sun. [import_scene.py L455](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L455) |
| P2 | Aerial perspective | I | Earlier audit at 9bfdabe: Atmospheric sky and distance fog separate the valley layers. [import_scene.py L455](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L455) |
| P2 | Height fog | I | Earlier audit at 9bfdabe: Exponential height fog has authored density, start and falloff. [import_scene.py L455](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L455) |
| P2 | Rain / rain streaks / splashes | I | Earlier audit at 9bfdabe: Precipitation geometry, stream ripples and hoof spray respond to weather and contact. [build_assets.py](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/Weather/build_assets.py) |
| P2 | Shoreline wetness | I | Earlier audit at 9bfdabe: A darkened band is authored just above the stream waterline. [import_scene.py L125](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L125) |
| P3 | Volumetric fog / froxels | ? | Earlier audit at 9bfdabe: Scalability enables fog resources. No confirmed volumetric scene volume found. [Earlier audit](feature-audit-9bfdabe.md) |
| P3 | God rays / light shafts | I | Earlier audit at 9bfdabe: Sun shaft occlusion and bloom are authored for Pine Valley. [import_scene.py L455](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L455) |
| P3 | Volumetric clouds | M | Earlier audit at 9bfdabe: Cloud meshes have custom colouring. No active volume cloud actor found. [import_scene.py L327](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L327) |
| P3 | Participating media | P | Earlier audit at 9bfdabe: Atmospheric scattering and fog approximate media. No dedicated heterogeneous medium simulation. [import_scene.py L455](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L455) |
| P3 | FFT ocean | M | Earlier audit at 9bfdabe: The water is a stream sheet. No spectral ocean simulation found. [import_scene.py L216](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L216) |
| P3 | Foam / whitecaps | I | Earlier audit at 9bfdabe: Shore and rock intersections generate stylized foam. No open-ocean whitecaps. [import_scene.py L216](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L216) |
| P3 | Underwater scattering / absorption | P | Earlier audit at 9bfdabe: Depth changes colour and opacity. No submerged camera scattering model found. [import_scene.py L216](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L216) |
| P3 | Refraction | I | Earlier audit at 9bfdabe: The stream is translucent with a refraction input of 1.03. [import_scene.py L216](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L216) |

## Camera

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P0 | Image stability | P | Camera follow, obstruction and cuts are handled; pixel stability and human comfort unverified. [Evidence](../Source/HorseGame/Features/RideNaqeeb/RideNaqeeb.cpp) |
| P1 | Tone mapping (ACES / AgX) | P | Earlier audit at 9bfdabe: Film slope and toe are tuned. No explicit ACES or AgX selection verified. [import_scene.py L483](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L483) |
| P1 | Exposure / eye adaptation | I | Earlier audit at 9bfdabe: Pine Valley biases exposure, weather adapts it and MeadowLight fixes EV100. [import_scene.py L483](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L483) |
| P1 | TAA (temporal anti-aliasing) | ? | Earlier audit at 9bfdabe: Temporal quality controls are present. No active TAA method established by the profile. [Earlier audit](feature-audit-9bfdabe.md) |
| P1 | Ghosting | ? | Earlier audit at 9bfdabe: A motion sequence needs frame-by-frame review to assess persistence trails. [RideNaqeeb.cpp L265](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Source/HorseGame/Features/RideNaqeeb/RideNaqeeb.cpp#L265) |
| P1 | Temporal stability / flicker | ? | Earlier audit at 9bfdabe: Camera smoothing is tested. No pixel-level temporal flicker test found. [RideNaqeeb.cpp L265](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Source/HorseGame/Features/RideNaqeeb/RideNaqeeb.cpp#L265) |
| P2 | Colour grading / LUT | I | Earlier audit at 9bfdabe: Saturation, contrast and separate highlight and shadow gains are set. [import_scene.py L483](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L483) |
| P2 | White balance | I | Earlier audit at 9bfdabe: A base temperature is authored and adjusted by weather. [import_scene.py L483](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L483) |
| P2 | TAAU / temporal upscaling | ? | Earlier audit at 9bfdabe: TSR scalability parameters alone do not confirm active temporal upscaling. [Earlier audit](feature-audit-9bfdabe.md) |
| P2 | MSAA / FXAA / SMAA | ? | Earlier audit at 9bfdabe: No project selection of these anti-aliasing methods found. [Earlier audit](feature-audit-9bfdabe.md) |
| P2 | Disocclusion | ? | Earlier audit at 9bfdabe: Obstacle sweeps solve camera clipping. No temporal disocclusion evaluation found. [RideNaqeeb.cpp L265](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Source/HorseGame/Features/RideNaqeeb/RideNaqeeb.cpp#L265) |
| P2 | Motion vectors | ? | Earlier audit at 9bfdabe: Renderer velocity counters exist. No confirmed project velocity pass for animated materials. [Earlier audit](feature-audit-9bfdabe.md) |
| P2 | Specular aliasing | ? | Earlier audit at 9bfdabe: No dedicated test for shimmering highlights found. [import_scene.py L216](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L216) |
| P2 | Mip mapping | ? | Earlier audit at 9bfdabe: Texture streaming tracks mip counts. No project mip policy verified. [Earlier audit](feature-audit-9bfdabe.md) |
| P2 | Anisotropic filtering | E | Earlier audit at 9bfdabe: The recorded client sets maximum anisotropy to 8. [Earlier audit](feature-audit-9bfdabe.md) |
| P3 | Physical camera (aperture, shutter, ISO) | M | Earlier audit at 9bfdabe: Exposure controls exist without a lens and shutter simulation for riding. [import_scene.py L483](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L483) |
| P3 | Depth of field / bokeh | ? | Earlier audit at 9bfdabe: Quality settings are present. No authored focus or bokeh treatment found. [Earlier audit](feature-audit-9bfdabe.md) |
| P3 | Motion blur | P | Earlier audit at 9bfdabe: Motion blur is explicitly turned off in Pine Valley. Other maps inherit their settings. [import_scene.py L483](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L483) |
| P3 | Bloom / glare | I | Earlier audit at 9bfdabe: Bloom threshold, intensity and sun shafts are authored. [import_scene.py L483](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L483) |
| P3 | Lens flare | ? | Earlier audit at 9bfdabe: No project-specific flare configuration or confirmed active effect. [Earlier audit](feature-audit-9bfdabe.md) |
| P3 | Chromatic aberration | ? | Earlier audit at 9bfdabe: No explicit colour fringing treatment found. [import_scene.py L483](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L483) |
| P3 | Vignetting | I | Earlier audit at 9bfdabe: Pine Valley sets vignette intensity to 0.35. [import_scene.py L483](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L483) |
| P3 | Film grain / sensor noise | ? | Earlier audit at 9bfdabe: No authored grain effect found in the gameplay grade. [import_scene.py L483](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L483) |
| P3 | Lens distortion | M | Earlier audit at 9bfdabe: No custom lens warp found. [import_scene.py L483](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L483) |
| P3 | Halation | M | Earlier audit at 9bfdabe: No dedicated halation pass found. [import_scene.py L483](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L483) |
| P3 | Denoising (SVGF / a-trous) | M | Earlier audit at 9bfdabe: No project denoiser identified. Hardware ray tracing was disabled. [Earlier audit](feature-audit-9bfdabe.md) |
| P3 | Blue noise / dithering | P | Interleaved-gradient opacity dithering exists; blue noise specifically unverified. [Evidence](../Tools/Weather/build_assets.py) |

## Geometry and detail

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P0 | Silhouette detail | I | Earlier audit at 9bfdabe: Rigged horse, headwear, tail and ears change the visible outline. [HorseLookComponent.cpp](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Source/HorseGame/Features/HorseStyles/HorseLookComponent.cpp) |
| P1 | Skinning / blend shapes | I | Earlier audit at 9bfdabe: Weighted skeletal poses are sampled and mixed at runtime. No morph target dependency. [NaqeebAnim.cpp L30](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Source/HorseGame/Features/RideNaqeeb/NaqeebAnim.cpp#L30) |
| P2 | Alpha testing vs alpha blending | I | Earlier audit at 9bfdabe: Hoof marks use a masked dissolve and stream water uses translucency. [build_assets.py](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/Weather/build_assets.py) |
| P2 | Bevelled edges / edge wear | ? | Earlier audit at 9bfdabe: No consistent bevel or authored edge-wear treatment verified across assets. [HorseLookComponent.cpp](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Source/HorseGame/Features/HorseStyles/HorseLookComponent.cpp) |
| P3 | Virtualized geometry / meshlets | ? | Earlier audit at 9bfdabe: Unreal exposes Nanite counters. Active asset use was not established. [Earlier audit](feature-audit-9bfdabe.md) |
| P3 | Mesh shaders | ? | Earlier audit at 9bfdabe: No project mesh shader pipeline verified. [Earlier audit](feature-audit-9bfdabe.md) |
| P3 | Alpha to coverage | ? | Earlier audit at 9bfdabe: No project setting for alpha-to-coverage found. [shading.py](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/Weather/shading.py) |
| P3 | Order-independent transparency | ? | Earlier audit at 9bfdabe: No project-specific order-independent transparency pass verified. [Earlier audit](feature-audit-9bfdabe.md) |
| P3 | Hair and fur strands | M | Earlier audit at 9bfdabe: The mane and tail follow the low-poly rig. No groom assets found. [NaqeebAnim.cpp L30](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Source/HorseGame/Features/RideNaqeeb/NaqeebAnim.cpp#L30) |
| P3 | Cloth simulation | M | Earlier audit at 9bfdabe: No cloth simulation setup found for wearable items. [HorseLookComponent.cpp](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Source/HorseGame/Features/HorseStyles/HorseLookComponent.cpp) |

## Nature

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P2 | Foliage translucency | P | Earlier audit at 9bfdabe: Backlighting is approximated in the foliage shader. No transmission model confirmed. [import_scene.py L131](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/import_scene.py#L131) |
| P2 | Wind animation (trunk, branch, leaf) | P | Height-based grass and canopy vertex motion; separate trunk and branch simulation unverified. [Evidence](../Tools/Weather/motion.py) |
| P2 | Grass blades | I | Earlier audit at 9bfdabe: Instanced tufts and grass respond to distance and nearby hoof movement. [MeadowCoverActor.cpp L104](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Source/HorseGame/Features/MeadowCover/MeadowCoverActor.cpp#L104) |
| P2 | Procedural scattering | I | Earlier audit at 9bfdabe: Seeded cover generation places plants, trees and rocks using spatial rules. [BiomeRecipes.h](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Source/HorseGame/Features/BiomeRecipes/BiomeRecipes.h) |
| P2 | Biome / ecotope rules | I | Seeded biome recipes and succession use habitat rules; scope varies by slice. [Evidence](../Source/HorseGame/Features/BiomeRecipes/BiomeRecipes.h) |
| P2 | Leaf litter | P | Earlier audit at 9bfdabe: Falling leaves loop visually. No deposited leaf layer found. [model.py L485](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/PineValley/model.py#L485) |
| P2 | Terrain blending (objects into ground) | I | Earlier audit at 9bfdabe: Stream stones are partly buried and aligned with bank slopes. [StreamBanks.h L332](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Source/HorseGame/Features/StreamBanks/StreamBanks.h#L332) |
| P3 | Tree growth models (space colonization, L-systems) | P | Succession models lineage, stage and regrowth; no L-system or space-colonization solver verified. [Evidence](../Source/HorseGame/Features/Succession/Succession.h) |
| P3 | Erosion / hydrology | I | Earlier audit at 9bfdabe: Planet experiments simulate erosion and drainage. Separate from the Paddock field. [README.md L56](https://github.com/fbal98/reincarnated-as-a-horse/blob/9bfdabee10a4000a9b1fe9c71eeeb85480be1d38/Tools/Planet/README.md#L56) |

## Audio

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P0 | Spatial audio / HRTF | P | Spatialized calls and falloff; HRTF and four-player localization are unverified. [Evidence](../Source/HorseGame/Features/PaddockExpression/PaddockExpression.cpp) |
| P1 | Randomized variation (pitch, volume) | I | Nonrepeating hoof takes with varied pitch and volume. [Evidence](../Source/HorseGame/Features/Weather/Soundscape.cpp) |
| P1 | Sound priority / voice limiting | P | Per-horse cooldown and reusable voice; project-wide limits unverified. [Evidence](../Source/HorseGame/Features/PaddockExpression/PaddockExpression.cpp) |
| P2 | Occlusion / obstruction | ? | No explicit obstacle filter found in source; binary assets and engine defaults uninspected. [Evidence](../Source/HorseGame/Features/Weather/Soundscape.cpp) |
| P2 | Reverb zones / convolution reverb | ? | No explicit reverb setup found in source; binary assets and engine defaults uninspected. [Evidence](../Source/HorseGame/Features/Weather/Soundscape.cpp) |
| P2 | Ambience beds | I | Weather-driven wind and rain beds; overall mix not evaluated. [Evidence](../Source/HorseGame/Features/Weather/Soundscape.cpp) |
| P2 | Audio LOD | P | Distance attenuation; no general authored audio LOD policy identified. [Evidence](../Source/HorseGame/Features/Weather/Soundscape.cpp) |
| P3 | Doppler effect | ? | No relative-velocity pitch control found; binary assets and engine defaults uninspected. [Evidence](../Source/HorseGame/Features/Weather/Soundscape.cpp) |
| P3 | Adaptive / dynamic music | ? | No adaptive music state or stems found in source search; binary assets uninspected. [Evidence](../Source/HorseGame/Features/Weather/Soundscape.cpp) |

## Production and quality

| Priority | Original name | Status | Evidence and scope |
| --- | --- | --- | --- |
| P0 | Playtesting | P | Protocol and recorder exist; tracked sheet is blank and human session unestablished. [Evidence](../docs/paddock/playtest.md) |
| P1 | Kill switches / feature flags | P | Startup flags opt into features but cannot disable every default-on feature or act as live kill switches. [Evidence](../Source/HorseGame/Foundation/PastureFeature.cpp) |
| P1 | A/B captures | P | Staged captures support comparison; no automated paired or blinded experiment established. [Evidence](../Tools/PaddockField/ride.py) |
| P1 | Blind review | ? | Unprompted sessions are planned; no recorded blinded review found. [Evidence](../docs/paddock/playtest.md) |
| P1 | Crash reporting | ? | No project-configured end-to-end crash reporting service verified. [Evidence](../Config/DefaultEngine.ini) |
| P1 | Bisecting regressions | ? | Version history and checks support manual bisection; no dedicated workflow or actual bisect verified. [Evidence](../Tools/verify.sh) |
| P2 | Look development | I | Staged review scene and visual review workflow exist. [Evidence](../Tools/MeadowReview/README.md) |
| P2 | Telemetry / heatmaps | P | Manual observation and runtime statistics exist; automated heatmaps unverified. [Evidence](../Tools/Paddock/friday.py) |
| P2 | Visual regression testing | P | Repeatable captures and human comparisons exist; no automated image-diff gate confirmed. [Evidence](../Tools/PaddockField/ride.py) |
| P3 | Reference matching (photo targets) | P | Approved references and side-by-side checks exist; calibrated photo matching unestablished. [Evidence](../Art/References/README.md) |
