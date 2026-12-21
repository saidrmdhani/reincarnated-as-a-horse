# Reincarnated as a Horse — Paddock priorities

309 entries across 16 original categories. The priorities are recommendations for the first four-player playtest. They describe what to evaluate, including problems to prevent. Existing Unreal features may already cover a need.

**First decision** — Can four friends see the same event, understand who caused it, get free and choose to try again? Keep gameplay at 80 FPS or above throughout.

| Priority | Entries | When to act |
| --- | ---: | --- |
| P0 | 44 | Check for the first playtest. A failure could invalidate the test. |
| P1 | 68 | Tune after the first playable works, guided by observed friction. |
| P2 | 97 | Revisit as the world, audience or hardware range expands. |
| P3 | 100 | Defer until a specific design need or measurement justifies it. |

## Category index

| Category | P0 | P1 | P2 | P3 | Total |
| --- | ---: | ---: | ---: | ---: | ---: |
| [Game feel](#game-feel) | 9 | 13 | 7 | 8 | 37 |
| [Fun and motivation](#fun-and-motivation) | 11 | 6 | 9 | 6 | 32 |
| [Responsiveness](#responsiveness) | 2 | 2 | 2 | 3 | 9 |
| [Interface](#interface) | 1 | 9 | 6 | 2 | 18 |
| [Responsiveness and multiplayer](#responsiveness-and-multiplayer) | 12 | 15 | 6 | 4 | 37 |
| [Performance](#performance) | 5 | 4 | 14 | 8 | 31 |
| [Light](#light) | 0 | 2 | 7 | 16 | 25 |
| [Shadows and darkness](#shadows-and-darkness) | 0 | 3 | 4 | 4 | 11 |
| [Materials and surfaces](#materials-and-surfaces) | 0 | 1 | 10 | 14 | 25 |
| [Reflections](#reflections) | 0 | 0 | 2 | 4 | 6 |
| [Sky, air and water](#sky-air-and-water) | 0 | 0 | 5 | 8 | 13 |
| [Camera](#camera) | 1 | 5 | 9 | 12 | 27 |
| [Geometry and detail](#geometry-and-detail) | 1 | 1 | 2 | 6 | 10 |
| [Nature](#nature) | 0 | 0 | 7 | 2 | 9 |
| [Audio](#audio) | 1 | 2 | 4 | 2 | 9 |
| [Production and quality](#production-and-quality) | 1 | 5 | 3 | 1 | 10 |

Categories follow the source order. Within each category, entries are grouped by priority and retain their original order within each tier.

## Game feel

Can riders brake on the hill, kick with intent and recover from a fall? Can a friend see the wind-up?

| Priority | Original name |
| --- | --- |
| P0 | Camera damping / smoothing |
| P0 | Acceleration curves |
| P0 | Deceleration / friction curves |
| P0 | Slope handling |
| P0 | Animation principles (anticipation, follow-through, overshoot) |
| P0 | Ragdoll / active ragdoll |
| P0 | Readability / telegraphing |
| P0 | Weight / heft |
| P0 | Momentum preservation |
| P1 | Coyote time |
| P1 | Jump buffering |
| P1 | Input buffering |
| P1 | Camera lead / look-ahead |
| P1 | Air control |
| P1 | Step-up / step offset |
| P1 | Animation cancelling |
| P1 | Easing curves |
| P1 | Inverse kinematics (IK) / foot planting |
| P1 | Procedural animation |
| P1 | Feedback layering (sound + visual + haptic) |
| P1 | Input dead zones / response curves |
| P1 | Turn rate / sensitivity curves |
| P2 | Impact frame |
| P2 | Variable jump height |
| P2 | Corner correction |
| P2 | Ledge forgiveness |
| P2 | Squash and stretch |
| P2 | Juice |
| P2 | Haptics / rumble |
| P3 | Hitstop |
| P3 | Screen shake / trauma |
| P3 | Apex hang / gravity modulation |
| P3 | Fast fall |
| P3 | Root motion |
| P3 | Motion matching |
| P3 | Adaptive triggers |
| P3 | Aim assist / magnetism |

## Fun and motivation

Do friends invent another use for a bale or ask to go again without a score or quest?

| Priority | Original name |
| --- | --- |
| P0 | Core loop |
| P0 | Emergence |
| P0 | Systemic design |
| P0 | Affordance |
| P0 | Signifiers |
| P0 | Intrinsic vs extrinsic motivation |
| P0 | Player agency |
| P0 | Player expression |
| P0 | Sandbox / toybox |
| P0 | Teach by doing |
| P0 | Social presence |
| P1 | Flow |
| P1 | Mastery curve |
| P1 | Risk vs reward |
| P1 | Meaningful choice |
| P1 | Onboarding / first-time user experience (FTUE) |
| P1 | Replayability |
| P2 | Discoverability / secrets |
| P2 | Difficulty curve / pacing |
| P2 | Environmental storytelling |
| P2 | Ambient life |
| P2 | Points of interest density |
| P2 | Weenies / landmarks (navigation magnets) |
| P2 | Diegetic UI |
| P2 | Daily rhythm / day-night routines |
| P2 | Photo mode |
| P3 | Meta loop |
| P3 | Variable reward |
| P3 | Rubber-banding (difficulty) |
| P3 | Golden path |
| P3 | Breadcrumbing |
| P3 | Collections / completionism |

## Responsiveness

Does the player immediately know whether a grip succeeded, failed or was released?

| Priority | Original name |
| --- | --- |
| P0 | Perceived latency |
| P0 | Instant feedback |
| P1 | Graceful degradation |
| P1 | Debounce / throttle |
| P2 | Optimistic UI |
| P2 | Prefetching |
| P3 | Progressive enhancement |
| P3 | Skeleton screens / placeholders |
| P3 | Loading masking (corridors, elevators, fades) |

## Interface

Can someone find the controls, follow a call with sound off and reduce camera motion?

| Priority | Original name |
| --- | --- |
| P0 | Accessibility (remapping, subtitles, colour-blind modes, motion comfort) |
| P1 | Progressive disclosure |
| P1 | Visual hierarchy |
| P1 | Hick's law |
| P1 | Recognition over recall |
| P1 | Consistency / standards |
| P1 | Mental model |
| P1 | Contextual prompts |
| P1 | Focus states / controller navigation |
| P1 | Readable text at distance (legibility) |
| P2 | Information scent |
| P2 | Gestalt principles |
| P2 | Fitts's law |
| P2 | Wayfinding |
| P2 | Safe area / overscan |
| P2 | Localization |
| P3 | Minimap / compass |
| P3 | Waypoints / markers |

## Responsiveness and multiplayer

Do four riders agree on who holds a bale? Can each rider get free even if a friend disconnects?

| Priority | Original name |
| --- | --- |
| P0 | Client-side prediction |
| P0 | Server reconciliation |
| P0 | Rubber-banding (network) |
| P0 | Entity interpolation |
| P0 | Authoritative server |
| P0 | Systems correctness |
| P0 | Liveness |
| P0 | Race conditions |
| P0 | Idempotency |
| P0 | Atomicity |
| P0 | Invariants |
| P0 | Regression gates |
| P1 | Tick rate |
| P1 | Jitter buffer |
| P1 | Clock synchronization |
| P1 | Input-to-photon latency |
| P1 | Bandwidth budget |
| P1 | Cheat resistance |
| P1 | Deadlock freedom |
| P1 | Livelock |
| P1 | Starvation |
| P1 | Eventual consistency |
| P1 | Determinism |
| P1 | Fixed timestep |
| P1 | Vacuously true |
| P1 | Fuzzing |
| P1 | Property-based testing |
| P2 | Extrapolation / dead reckoning |
| P2 | Snapshot compression / delta encoding |
| P2 | Interest management / relevancy |
| P2 | Linearizability |
| P2 | Large-world coordinates / origin rebasing |
| P2 | Golden / snapshot tests |
| P3 | Lag compensation / rewind |
| P3 | Rollback netcode |
| P3 | Serializability |
| P3 | Floating-point determinism |

## Performance

Keep the 80 FPS floor during four-player gameplay. Measure from the riding camera, including spills and resets.

| Priority | Original name |
| --- | --- |
| P0 | Frame budget |
| P0 | Frame pacing |
| P0 | Percentile frame times (p99 / 1 % lows) |
| P0 | Hitches / stutter |
| P0 | Profiling / GPU timers |
| P1 | CPU-bound vs GPU-bound |
| P1 | Draw calls |
| P1 | Instancing / batching |
| P1 | Shader precompilation / pipeline cache |
| P2 | Bandwidth-bound / fill-rate-bound |
| P2 | State changes |
| P2 | LOD (level of detail) |
| P2 | HLOD |
| P2 | Culling (frustum, occlusion, distance, small-object) |
| P2 | Streaming |
| P2 | Asset compression (texture, mesh) |
| P2 | Shader permutations |
| P2 | Time slicing / amortization |
| P2 | Job system / multithreading |
| P2 | Data-oriented design / cache locality |
| P2 | Memory pools / allocation-free frames |
| P2 | Dynamic resolution / upscaling |
| P2 | Overdraw |
| P3 | GPU-driven rendering |
| P3 | Indirect draws |
| P3 | Impostors |
| P3 | Hierarchical Z-buffer (HZB) |
| P3 | Register pressure / occupancy |
| P3 | Async compute |
| P3 | Variable rate shading (VRS) |
| P3 | Thermal throttling |

## Light

Can riders distinguish the horse, cart and hill at a glance in the existing lighting?

| Priority | Original name |
| --- | --- |
| P1 | PBR (physically based rendering) |
| P1 | Linear colour space |
| P2 | HDR rendering |
| P2 | Global illumination (GI) |
| P2 | Light probes / reflection probes |
| P2 | Image-based lighting (IBL) |
| P2 | Area lights |
| P2 | Emissive surfaces |
| P2 | Physically based sun and sky intensity |
| P3 | Multi-bounce GI |
| P3 | Path tracing |
| P3 | Ray tracing (hardware ray queries) |
| P3 | BVH / BLAS / TLAS |
| P3 | Radiance cache / irradiance cache |
| P3 | DDGI (dynamic diffuse GI probes) |
| P3 | Surfels |
| P3 | Voxel GI |
| P3 | Screen-space GI (SSGI) |
| P3 | ReSTIR (DI / GI) |
| P3 | Importance sampling |
| P3 | Next-event estimation |
| P3 | Russian roulette |
| P3 | Photometric lights / IES profiles |
| P3 | Light clustering / tiled lighting |
| P3 | Caustics |

## Shadows and darkness

Can riders tell when a bale touches the cart or a hoof leaves the ground?

| Priority | Original name |
| --- | --- |
| P1 | Shadow maps |
| P1 | Contact shadows |
| P1 | Shadow bias / acne / peter-panning |
| P2 | Cascaded shadow maps |
| P2 | Virtual shadow maps |
| P2 | Ambient occlusion (SSAO / GTAO / RTAO) |
| P2 | Capsule shadows (characters) |
| P3 | Ray-traced shadows |
| P3 | PCF / PCSS soft shadows |
| P3 | Specular occlusion |
| P3 | Bent normals |

## Materials and surfaces

Can players distinguish the surfaces they interact with while moving?

| Priority | Original name |
| --- | --- |
| P1 | Roughness / metalness workflow |
| P2 | Translucency / transmission |
| P2 | Fresnel |
| P2 | Normal mapping |
| P2 | Triplanar mapping |
| P2 | Decals |
| P2 | Weathering / wear masks |
| P2 | Wetness / puddles |
| P2 | Snow / dust accumulation |
| P2 | Texel density |
| P2 | Material layering / blending |
| P3 | BRDF |
| P3 | GGX / microfacet model |
| P3 | Multi-scatter / energy compensation |
| P3 | Clear coat |
| P3 | Sheen |
| P3 | Anisotropy |
| P3 | Subsurface scattering (SSS) |
| P3 | Thin-film interference |
| P3 | Parallax occlusion mapping (POM) |
| P3 | Displacement / tessellation |
| P3 | Detail maps |
| P3 | Texture bombing / anti-tiling |
| P3 | Virtual texturing |
| P3 | Scanned / photogrammetry materials |

## Reflections

Revisit when a reflective surface matters to the scene or helps a rider navigate.

| Priority | Original name |
| --- | --- |
| P2 | Reflection probes / box projection |
| P2 | Glossy reflections |
| P3 | Screen-space reflections (SSR) |
| P3 | Ray-traced reflections |
| P3 | Planar reflections |
| P3 | Hybrid reflections (screen-space + ray traced + probe fallback) |

## Sky, air and water

Revisit when the play area expands and riders need to judge distance, weather or water.

| Priority | Original name |
| --- | --- |
| P2 | Physically based sky / atmospheric scattering |
| P2 | Aerial perspective |
| P2 | Height fog |
| P2 | Rain / rain streaks / splashes |
| P2 | Shoreline wetness |
| P3 | Volumetric fog / froxels |
| P3 | God rays / light shafts |
| P3 | Volumetric clouds |
| P3 | Participating media |
| P3 | FFT ocean |
| P3 | Foam / whitecaps |
| P3 | Underwater scattering / absorption |
| P3 | Refraction |

## Camera

Keep the horizon stable through a tumble. Check whether moving hooves and bales leave distracting trails.

| Priority | Original name |
| --- | --- |
| P0 | Image stability |
| P1 | Tone mapping (ACES / AgX) |
| P1 | Exposure / eye adaptation |
| P1 | TAA (temporal anti-aliasing) |
| P1 | Ghosting |
| P1 | Temporal stability / flicker |
| P2 | Colour grading / LUT |
| P2 | White balance |
| P2 | TAAU / temporal upscaling |
| P2 | MSAA / FXAA / SMAA |
| P2 | Disocclusion |
| P2 | Motion vectors |
| P2 | Specular aliasing |
| P2 | Mip mapping |
| P2 | Anisotropic filtering |
| P3 | Physical camera (aperture, shutter, ISO) |
| P3 | Depth of field / bokeh |
| P3 | Motion blur |
| P3 | Bloom / glare |
| P3 | Lens flare |
| P3 | Chromatic aberration |
| P3 | Vignetting |
| P3 | Film grain / sensor noise |
| P3 | Lens distortion |
| P3 | Halation |
| P3 | Denoising (SVGF / a-trous) |
| P3 | Blue noise / dithering |

## Geometry and detail

Can another rider recognise a head turn, grip or kick from across the play area?

| Priority | Original name |
| --- | --- |
| P0 | Silhouette detail |
| P1 | Skinning / blend shapes |
| P2 | Alpha testing vs alpha blending |
| P2 | Bevelled edges / edge wear |
| P3 | Virtualized geometry / meshlets |
| P3 | Mesh shaders |
| P3 | Alpha to coverage |
| P3 | Order-independent transparency |
| P3 | Hair and fur strands |
| P3 | Cloth simulation |

## Nature

Keep the runout and hooves visible. Revisit vegetation variety as the field expands into a valley.

| Priority | Original name |
| --- | --- |
| P2 | Foliage translucency |
| P2 | Wind animation (trunk, branch, leaf) |
| P2 | Grass blades |
| P2 | Procedural scattering |
| P2 | Biome / ecotope rules |
| P2 | Leaf litter |
| P2 | Terrain blending (objects into ground) |
| P3 | Tree growth models (space colonization, L-systems) |
| P3 | Erosion / hydrology |

## Audio

Can a rider locate a friend by their call among four horses and a rolling cart?

| Priority | Original name |
| --- | --- |
| P0 | Spatial audio / HRTF |
| P1 | Randomized variation (pitch, volume) |
| P1 | Sound priority / voice limiting |
| P2 | Occlusion / obstruction |
| P2 | Reverb zones / convolution reverb |
| P2 | Ambience beds |
| P2 | Audio LOD |
| P3 | Doppler effect |
| P3 | Adaptive / dynamic music |

## Production and quality

Observe friends playing without instructions. Record where they get stuck and what they choose to repeat.

| Priority | Original name |
| --- | --- |
| P0 | Playtesting |
| P1 | Kill switches / feature flags |
| P1 | A/B captures |
| P1 | Blind review |
| P1 | Crash reporting |
| P1 | Bisecting regressions |
| P2 | Look development |
| P2 | Telemetry / heatmaps |
| P2 | Visual regression testing |
| P3 | Reference matching (photo targets) |
