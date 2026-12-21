# Game development checklist

This is a working inventory of the terms in the request, not a promise that every technique belongs in this game. **I** = implemented for the stated scope; **P** = partial; **M** = no project implementation found in the inspected source/configuration; **B** = blocked; **?** = not yet assessed. Engine capabilities alone do not establish project use. A test pass does not establish player enjoyment or hardware support. Keep uncertain items uncertain, and update evidence and status when work ships.

The next playable is the four-player Paddock; use the [roadmap](roadmap.md) to prioritize game feel, movement, physics, animation, camera, emergent play and multiplayer reliability. Defer rendering techniques that do not serve the game. The current performance gate is an 80 FPS rolling window, measured from a rendered multiplayer client. Key evidence: [riding checks](../Tools/RideNaqeeb/README.md), [Paddock checks](../Tools/Paddock/README.md), [verification rules](contributing.md#verify-the-candidate), [movement implementation](../Source/HorseGame/Foundation/RidingMovement.cpp), [camera and motion](../Source/HorseGame/Features/RideNaqeeb/RidingFeel.h), [feedback](../Source/HorseGame/Features/GameFeelFeedback/GameFeelFeedback.cpp), [menu](../Source/HorseGame/Features/TrailMenu/TrailMenu.cpp), and [weather and audio](../Tools/Weather/README.md).

Audit checkpoint: source at `24883f2`; items marked `?` have not been assessed, and the absence of a blocker does not imply completion. Update this checklist with each verified increment.

## Game feel

- I — Coyote time: 0.12 s movement window, with replay and multiplayer checks.
- I — Jump buffering: 0.15 s landing window, with cancellation and multiplayer checks.
- P — Input buffering: jump buffering exists; other actions have not been generally audited.
- ? — Hitstop
- ? — Impact frame
- ? — Screen shake / trauma
- P — Camera lead / look-ahead: follow and turn response exist; intentional look-ahead needs assessment.
- I — Camera damping / smoothing: local follow and collision recovery are implemented and tested.
- P — Acceleration curves: gait-dependent acceleration exists; authored curves are not established.
- ? — Deceleration / friction curves
- P — Air control: riding uses a bounded air-steering setting with trajectory and momentum tests; player tuning and physical-controller feel remain unverified.
- P — Variable jump height: holding an accepted jump adds a modest rise; tap, replay and multiplayer probes cover the arc. Player tuning and physical-controller feel remain unverified.
- P — Apex hang / gravity modulation: an accepted held jump receives reduced gravity near the top of its ascent; broader apex tuning is not assessed.
- ? — Fast fall
- ? — Corner correction
- P — Ledge forgiveness: coyote time exists; broader ledge behavior is unassessed.
- ? — Step-up / step offset
- P — Slope handling: Unreal movement and slope-aware pose exist; full gameplay coverage is unassessed.
- ? — Animation cancelling
- P — Animation principles (anticipation, follow-through, overshoot): gait blending, landing and kick anticipation exist; overall quality needs playtesting.
- P — Squash and stretch: launch and landing squash exists; other actions are unassessed.
- P — Easing curves: camera and gait easing exist; whole-game coverage is unassessed.
- ? — Root motion
- M — Motion matching: no project implementation found in inspected source/configuration.
- ? — Inverse kinematics (IK) / foot planting
- P — Procedural animation: riding and Paddock overlays exist; scope and visual quality vary.
- P — Ragdoll / active ragdoll: the Paddock uses a bounded capsule and loose visual pose, not a full active ragdoll.
- P — Juice: landing, gait, voice and kick feedback exist; playtest and coverage remain open.
- P — Feedback layering (sound + visual + haptic): some cues combine layers; not all events or hardware are verified.
- P — Haptics / rumble: adjustable local landing and kick requests are tested with simulated input; physical hardware remains unverified.
- M — Adaptive triggers: no project implementation found in inspected source/configuration.
- ? — Aim assist / magnetism
- P — Input dead zones / response curves: radial controller dead zone and look curve exist; physical controller validation remains open.
- P — Turn rate / sensitivity curves: controller look speed is adjustable; broader sensitivity tuning is unassessed.
- P — Readability / telegraphing: Paddock call, kick and recovery cues exist; a real playtest is needed.
- ? — Weight / heft
- P — Momentum preservation: Paddock flop carries bounded velocity; other transitions are unassessed.

## Fun and motivation

- P — Core loop: Paddock interactions exist; the four-friend playtest is still required.
- ? — Meta loop
- ? — Flow
- P — Emergence: physical toys, reversible interactions and a bounded standing-rider nudge exist; player-created outcomes need observation.
- P — Systemic design: shared grip, kick and recovery rules exist; wider systemic coverage is unassessed.
- ? — Affordance
- ? — Signifiers
- ? — Discoverability / secrets
- ? — Variable reward
- ? — Intrinsic vs extrinsic motivation
- ? — Mastery curve
- ? — Difficulty curve / pacing
- ? — Rubber-banding (difficulty)
- ? — Risk vs reward
- ? — Meaningful choice
- P — Player agency: recovery, consent and reset voting exist; broader playtest evidence is missing.
- ? — Player expression
- P — Sandbox / toybox: Paddock toys support shared play; enjoyment is unverified.
- ? — Environmental storytelling
- ? — Ambient life
- ? — Points of interest density
- ? — Weenies / landmarks (navigation magnets)
- ? — Golden path
- ? — Breadcrumbing
- ? — Onboarding / first-time user experience (FTUE)
- ? — Teach by doing
- ? — Diegetic UI
- P — Social presence: replicated horses, calls and shared interactions exist; real-player outcomes remain unverified.
- ? — Collections / completionism
- ? — Daily rhythm / day-night routines
- M — Photo mode: no in-game photo-mode implementation found in inspected source/configuration.
- ? — Replayability

## Responsiveness

- P — Perceived latency: riding predicts locally, and bite presses are resolved in server order even before grip replication; responsiveness across the game remains unassessed.
- ? — Optimistic UI
- ? — Graceful degradation
- ? — Progressive enhancement
- ? — Skeleton screens / placeholders
- P — Instant feedback: local riding and some cues respond immediately; whole-game latency is unassessed.
- ? — Debounce / throttle
- ? — Prefetching
- ? — Loading masking (corridors, elevators, fades)

## Interface

- ? — Progressive disclosure
- ? — Information scent
- P — Visual hierarchy: the trail menu and Paddock guide have been reviewed at play size; broader coverage is unassessed.
- ? — Gestalt principles
- ? — Fitts's law
- ? — Hick's law
- ? — Recognition over recall
- ? — Consistency / standards
- ? — Mental model
- ? — Wayfinding
- ? — Minimap / compass
- ? — Waypoints / markers
- P — Contextual prompts: Paddock recovery and grip prompts exist; wider coverage is unassessed.
- P — Focus states / controller navigation: trail menu and office have keyboard/controller navigation; physical hardware remains unverified.
- ? — Readable text at distance (legibility)
- ? — Safe area / overscan
- P — Accessibility (remapping, subtitles, colour-blind modes, motion comfort): reduced motion and vibration settings exist; Paddock keyboard remapping is implemented; riding/controller remapping, captions and colour modes need assessment.
- ? — Localization

## Responsiveness and multiplayer

- P — Client-side prediction: riding movement uses Unreal prediction and custom saved moves; not all actions are predicted.
- P — Server reconciliation: riding movement supports corrections and replay; coverage outside riding is unassessed.
- P — Rubber-banding (network): riding corrects prediction, and ground-streaming probes count large local position deviations; their causes and wider coverage are unassessed.
- P — Entity interpolation: Naqeeb's visual mesh inherits the character's network smoothing; other replicated entities are unassessed.
- ? — Extrapolation / dead reckoning
- ? — Lag compensation / rewind
- M — Rollback netcode: no project implementation found in inspected source/configuration.
- P — Authoritative server: shared Paddock interactions and riding checks are server-controlled; audit remaining systems.
- ? — Tick rate
- ? — Snapshot compression / delta encoding
- ? — Interest management / relevancy
- ? — Jitter buffer
- P — Clock synchronization: weather and meadow gusts use Unreal's server-world time; accuracy and drift are unmeasured.
- ? — Input-to-photon latency
- ? — Bandwidth budget
- P — Cheat resistance: server validates several shared actions; comprehensive adversarial review is missing.
- ? — Systems correctness
- ? — Liveness
- ? — Deadlock freedom
- ? — Livelock
- ? — Starvation
- P — Race conditions: contested grips and rapid bite/release ordering have targeted checks; other systems remain unassessed.
- ? — Linearizability
- ? — Serializability
- ? — Eventual consistency
- P — Idempotency: repeated spin request identifiers and duplicate bridge builds are rejected; other actions are unassessed.
- P — Atomicity: bridge history writes use a temporary file and rename; wider transaction and durability guarantees are unassessed.
- P — Determinism: some generated-world checks compare clients; global simulation determinism is not established.
- P — Fixed timestep: riding movement uses bounded substeps; no global fixed-step guarantee is established.
- P — Floating-point determinism: GenerationField uses deterministic math and a pinned golden digest; broader cross-platform simulation is unverified.
- ? — Large-world coordinates / origin rebasing
- P — Invariants: generated-field tests check rideability and geometry properties over many seeds; project-wide invariant coverage is incomplete.
- ? — Vacuously true: a test-logic concern, not a standalone game feature; audit assertions for meaningful preconditions.
- ? — Fuzzing
- P — Property-based testing: generated-field tests sweep seeds and check rideability and geometry properties; coverage is limited to those systems.
- P — Golden / snapshot tests: GenerationField checks a deterministic-math golden digest; broader snapshot coverage is unassessed.
- P — Regression gates: automated tests, multiplayer probes and an 80 FPS floor exist; coverage is incomplete.

## Performance

- I — Frame budget: the project enforces 80 FPS in rendered multiplayer gameplay.
- P — Frame pacing: rolling 80-frame windows and worst frames are checked; wider hardware coverage is missing.
- P — Percentile frame times (p99 / 1 % lows): runners report p99 frame time; 1% lows are not separately reported.
- P — Hitches / stutter: frame-time maxima and windows are recorded; all devices and scenes are not covered.
- P — CPU-bound vs GPU-bound: the playtest HUD and CSV tools report CPU-thread and GPU frame timings for manual diagnosis; scene and hardware coverage is incomplete.
- ? — Bandwidth-bound / fill-rate-bound
- ? — Draw calls
- ? — State changes
- P — Instancing / batching: meadow and woodland use hierarchical instanced mesh batches; other systems are unassessed.
- ? — GPU-driven rendering
- ? — Indirect draws
- ? — LOD (level of detail)
- ? — HLOD
- ? — Impostors
- P — Culling (frustum, occlusion, distance, small-object): meadow and woodland instances have explicit distance culls; the other methods are unassessed.
- ? — Hierarchical Z-buffer (HZB)
- P — Streaming: ground streaming code exists; coverage and performance are unassessed.
- ? — Asset compression (texture, mesh)
- ? — Shader precompilation / pipeline cache
- ? — Shader permutations
- ? — Register pressure / occupancy
- ? — Async compute
- P — Time slicing / amortization: ground streaming budgets tile application and WorldBrowser steps work over time; broader coverage is unassessed.
- P — Job system / multithreading: ground-streaming tile builds and globe work use background tasks; project-wide scheduling is unassessed.
- ? — Data-oriented design / cache locality
- P — Memory pools / allocation-free frames: hoof spray reuses bounded instance slots; allocation-free gameplay frames are unproven.
- ? — Dynamic resolution / upscaling
- ? — Variable rate shading (VRS)
- P — Profiling / GPU timers: rendered frame CSVs and the playtest HUD report GPU frame timing where available; broader GPU timer coverage is unassessed.
- ? — Overdraw
- ? — Thermal throttling

## Light

- ? — PBR (physically based rendering)
- ? — Linear colour space
- ? — HDR rendering
- ? — Global illumination (GI)
- ? — Multi-bounce GI
- ? — Path tracing
- ? — Ray tracing (hardware ray queries)
- ? — BVH / BLAS / TLAS
- ? — Radiance cache / irradiance cache
- ? — DDGI (dynamic diffuse GI probes)
- ? — Surfels
- ? — Voxel GI
- ? — Screen-space GI (SSGI)
- ? — ReSTIR (DI / GI)
- ? — Importance sampling
- ? — Next-event estimation
- ? — Russian roulette
- ? — Light probes / reflection probes
- ? — Image-based lighting (IBL)
- ? — Area lights
- ? — Photometric lights / IES profiles
- ? — Light clustering / tiled lighting
- ? — Emissive surfaces
- ? — Caustics
- ? — Physically based sun and sky intensity

## Shadows and darkness

- ? — Shadow maps
- ? — Cascaded shadow maps
- ? — Virtual shadow maps
- ? — Ray-traced shadows
- ? — PCF / PCSS soft shadows
- ? — Contact shadows
- ? — Shadow bias / acne / peter-panning
- ? — Ambient occlusion (SSAO / GTAO / RTAO)
- ? — Specular occlusion
- ? — Bent normals
- ? — Capsule shadows (characters)

## Materials and surfaces

- ? — BRDF
- ? — GGX / microfacet model
- ? — Multi-scatter / energy compensation
- ? — Clear coat
- ? — Sheen
- ? — Anisotropy
- ? — Subsurface scattering (SSS)
- ? — Translucency / transmission
- ? — Thin-film interference
- ? — Fresnel
- ? — Roughness / metalness workflow
- ? — Normal mapping
- ? — Parallax occlusion mapping (POM)
- ? — Displacement / tessellation
- ? — Detail maps
- ? — Triplanar mapping
- ? — Texture bombing / anti-tiling
- ? — Decals
- ? — Weathering / wear masks
- P — Wetness / puddles: weather code includes wetness and puddles; visual and performance coverage is unassessed.
- P — Snow / dust accumulation: weather code includes snow; accumulation behavior is unassessed.
- ? — Texel density
- ? — Virtual texturing
- ? — Scanned / photogrammetry materials
- ? — Material layering / blending

## Reflections

- ? — Screen-space reflections (SSR)
- ? — Ray-traced reflections
- ? — Planar reflections
- ? — Reflection probes / box projection
- ? — Glossy reflections
- ? — Hybrid reflections (screen-space + ray traced + probe fallback)

## Sky, air and water

- ? — Physically based sky / atmospheric scattering
- ? — Aerial perspective
- ? — Volumetric fog / froxels
- ? — God rays / light shafts
- ? — Volumetric clouds
- ? — Participating media
- ? — Height fog
- P — Rain / rain streaks / splashes: weather and hoof effects exist; the full list is unassessed.
- ? — FFT ocean
- ? — Foam / whitecaps
- ? — Shoreline wetness
- ? — Underwater scattering / absorption
- ? — Refraction

## Camera

- ? — Tone mapping (ACES / AgX)
- ? — Exposure / eye adaptation
- ? — Colour grading / LUT
- ? — White balance
- ? — Physical camera (aperture, shutter, ISO)
- ? — Depth of field / bokeh
- ? — Motion blur
- ? — Bloom / glare
- ? — Lens flare
- ? — Chromatic aberration
- ? — Vignetting
- ? — Film grain / sensor noise
- ? — Lens distortion
- ? — Halation
- P — Image stability: camera collision and follow tests exist; complete visual stability is unassessed.
- ? — TAA (temporal anti-aliasing)
- ? — TAAU / temporal upscaling
- ? — MSAA / FXAA / SMAA
- ? — Ghosting
- ? — Disocclusion
- ? — Motion vectors
- ? — Denoising (SVGF / a-trous)
- ? — Specular aliasing
- ? — Mip mapping
- ? — Anisotropic filtering
- ? — Temporal stability / flicker
- ? — Blue noise / dithering

## Geometry and detail

- ? — Virtualized geometry / meshlets
- ? — Mesh shaders
- ? — Alpha to coverage
- ? — Alpha testing vs alpha blending
- ? — Order-independent transparency
- ? — Hair and fur strands
- ? — Cloth simulation
- ? — Skinning / blend shapes
- ? — Silhouette detail
- ? — Bevelled edges / edge wear

## Nature

- ? — Foliage translucency
- ? — Wind animation (trunk, branch, leaf)
- ? — Grass blades
- P — Procedural scattering: biome and cover generation exist; distribution and quality need evaluation.
- ? — Biome / ecotope rules
- ? — Tree growth models (space colonization, L-systems)
- ? — Leaf litter
- ? — Terrain blending (objects into ground)
- ? — Erosion / hydrology

## Audio

- P — Spatial audio / HRTF: Paddock calls use spatial attenuation; HRTF and whole-game coverage are unverified.
- ? — Occlusion / obstruction
- ? — Reverb zones / convolution reverb
- ? — Doppler effect
- P — Ambience beds: weather includes wind and rain beds; whole-game mix is unassessed.
- ? — Randomized variation (pitch, volume)
- ? — Audio LOD
- ? — Adaptive / dynamic music
- ? — Sound priority / voice limiting

## Production and quality

- ? — Kill switches / feature flags
- ? — A/B captures
- ? — Blind review
- P — Reference matching (photo targets): project art references and visual review exist; photo-target matching is not established.
- P — Look development: art-direction guidance and rendered review exist; full pipeline coverage is unassessed.
- ? — Telemetry / heatmaps
- P — Playtesting: a four-friend protocol exists; automated probes do not replace a real session.
- ? — Crash reporting
- ? — Bisecting regressions
- ? — Visual regression testing
