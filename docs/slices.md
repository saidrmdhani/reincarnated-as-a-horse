# Build a slice

Use this guide when adding a playable action, world object, biome or game mechanic. Pick an [initial slice](module-map.md#first-playtest) or a [new experiment](world-slices.md). Keep one player action, its rules, feedback, assets and tests together.

## Start

1. Branch from the latest `origin/main` in the [one checkout](../AGENTS.md#fast-agent-workflow), then check the baseline:

   ```sh
   git fetch origin main
   git switch -c slice/place-a-rail origin/main
   ./Tools/verify.sh --no-perf
   ```

2. Identify the owned folders, one successful action and one rejection. Use the [handoff example](module-map.md#handoff-example) when another agent takes over.

## Choose a test setup

- **World object.** Spawn a fixed prop on the server and expose one interaction. Check its state after a second player joins. Replicate ongoing state separately from one-time effects such as a bell sound.
- **Biome.** Start in a [separate level](#build-a-separate-level). Give the route an entrance, a visible destination and a return path. Check both player starts, collision and readability at a gallop.
- **Game mechanic.** Use a fixed object or a small supply of temporary items. Test one accepted action and one rejected action through the same interface players use. Check that repeating a request cannot duplicate a reward.

## Own your files

Each slice owns one folder per kind of file, named after the slice in PascalCase. Keep feature-specific asset scripts in `Tools/<Slice>/`, as in [Ride Naqeeb](../README.md#ride-naqeeb).

| Slice | Source | Content | Feature name |
| --- | --- | --- | --- |
| Ride Naqeeb | `Source/HorseGame/Features/RideNaqeeb/` | `Content/Features/RideNaqeeb/` | `RideNaqeeb` |
| Horse styles | `Source/HorseGame/Features/HorseStyles/` | `Content/Features/HorseStyles/` | `HorseStyles` |
| Place a rail | `Source/HorseGame/Features/RailPlacement/` | `Content/Features/RailPlacement/` | `RailPlacement` |
| Clear a rail | `Source/HorseGame/Features/RailScoring/` | `Content/Features/RailScoring/` | `RailScoring` |
| Find the jump | `Source/HorseGame/Features/FindTheJump/` | `Content/Features/FindTheJump/` | `FindTheJump` |
| Spin jump | `Source/HorseGame/Features/SpinJump/` | none | `SpinJump` |
| Horse gaze | `Source/HorseGame/Features/HorseGaze/` | none | `HorseGaze` |
| Date grove | `Source/HorseGame/Features/DateGrove/` | none | `DateGrove` |
| Passerby | `Source/HorseGame/Features/Passerby/` | none | `Passerby` |
| Online play | `Source/HorseGame/Features/OnlinePlay/` | none | `OnlinePlay` |
| Health and happiness | `Source/HorseGame/Features/HorseMeters/` | none | `HorseMeters` |
| Neigh | `Source/HorseGame/Features/Neigh/` | none | `Neigh` |
| Ground stir | `Source/HorseGame/Features/GroundStir/` | `Content/Features/GroundStir/` | `GroundStir` |
| Meadow life | `Source/HorseGame/Features/MeadowLife/` | `Content/Features/MeadowLife/` | `MeadowLife` |
| Water wake | `Source/HorseGame/Features/WaterWake/` | `Content/Features/WaterWake/` | `WaterWake` |
| Ride film | `Source/HorseGame/Features/RideFilm/` | none | `RideFilm` |
| George | `Source/HorseGame/Features/George/` | none | `George` |
| Act natural | `Source/HorseGame/Features/ActNatural/` | none | `ActNatural` |

The foundation owns shared runtime files including `Pasture.h`, `Pasture.cpp`, `Foundation/`, `Features/RailFixture/`, `Config/`, the `.uproject`, `HorseGame.Build.cs` and `Tools/*.sh`. Coordinate shared changes with the integrator and land them separately. Give each shared map or Blueprint one editor at a time. Use a private test level while a dependency is pending.

Check existing bindings before choosing an input. Coordinate new shared bindings separately. These keys are reserved.

| Keys | Owner |
| --- | --- |
| W A S D, 1–4, Space | Movement (foundation) |
| Space, second tap within 0.3 s of a jump | Spin jump (high jump) |
| C | Ride Naqeeb (camera) |
| Right mouse button held, mouse movement while held | Horse gaze (look around). The foundation treats it as free look, so the mouse never steers then |
| H, J, K, L | Horse styles (wardrobe slots) |
| E, Q, R | Place a rail (place, remove, rotate) |
| T | Date grove (eat a date) |
| F | Bridge span (build, repair) |
| N | Neigh (tap to call, hold to draw a breath) |
| Z | Paddock: act natural (graze, or stop) |
| Esc, Tab, I | Trail menu (menu, herd, invite) |
| F6 | Playtest HUD (debug menu; F, P and X only while it is open) |
| Controller left / right sticks | Camera-relative movement / camera look |
| Controller D-pad up / down, bottom button, right-stick click | Gait / jump and spin / camera view |
| Controller menu button, D-pad or left stick, bottom / right buttons | Open and navigate trail menu and Rebirth Office |
| Paddock: controller face left / right / top, shoulders and triggers | Bite / release / kick, call / flop, gaze |
| Paddock: D-pad left / right; hold View + D-pad; left-stick click | Offer tail / brace; recovery and reset voting; Paddock guide |
| Paddock: hold View + left trigger | Act natural |

## Attach to the game

Subclass [`UPastureFeature`](../Source/HorseGame/Foundation/PastureFeature.h) in the feature folder. Unreal creates enabled features on the server and each client. This example assumes the slice defines a replicated `URailPlacementComponent`.

```cpp
UCLASS()
class URailPlacementFeature : public UPastureFeature
{
    GENERATED_BODY()
public:
    // Server and every client, for each horse, including horses that reach a late joiner.
    virtual void HorseReady(AHorseRunner& Horse) override
    {
        // Server-created and replicated, so the owning player can call its Server RPCs.
        AddReplicatedComponent<URailPlacementComponent>(Horse);
    }
};
```

- **Enable a feature.** While developing, pass the same flag to the server and clients. For example, `-PastureFeatures=RailFixture,RailPlacement` enables the fixed rail and the example slice. The name drops the class's leading `U` and trailing `Feature`. Set `bEnabledByDefault = true` in the constructor when ready for normal play. Test that configuration too. Keep test probes opt-in.
- **Arena-wide setup** goes in `OnWorldBeginPlay`. Spawn replicated actors there when `World.GetNetMode() != NM_Client`, as [RailFixture.cpp](../Source/HorseGame/Features/RailFixture/RailFixture.cpp) does.
- **Per-horse behaviour** goes in a component added from `HorseReady`. Use `AddReplicatedComponent` for anything with Server RPCs or replicated state. Add a plain component with `NewObject` and `RegisterComponent` for client-only visuals.
- **Movement and gait** are read-only for slices: `Horse.Gait`, `Horse.GetVelocity()`, `Horse.GetCharacterMovement()->IsFalling()` and `AHorseRunner::GaitSpeed`. Ride Naqeeb may hide `Horse.GetPlaceholder()` and tune `Horse.GetBoom()`. Spin jump may launch its own horse upward once per jump, on the rider and the server together.

### Share poses and shapes

- **Move Naqeeb's bones.** Call `UNaqeebMesh::SetTurns` with your slice's name every frame, and an empty pose when you finish. Each slice's turns add to the gait without clearing another's. Set `still` to hold a bone away from the gait.
- **Build low-poly shapes.** [LowPoly.h](../Source/HorseGame/Foundation/LowPoly.h) is plain C++, so poses and triangles can be tested without Unreal. `LowPolyMesh::AddSection` uploads the triangles.

## Use the rail fixture

Every rail is an `ARailFixture` ([RailFixture.h](../Source/HorseGame/Features/RailFixture/RailFixture.h)): a plain 10 × 300 × 60 cm box that blocks horses, replicates and is always relevant.

- **Rail space.** The origin is on the ground under the middle of the rail. +X is the forward crossing direction, Y runs along the rail and Z is up. Use `Rail->ToRailSpace(Location)` instead of world coordinates.
- **Fixed rail.** `-PastureFeatures=RailFixture` spawns one rail on the server at `PastureRail::FixedTransform()`, the arena origin facing +X, 18 m ahead of the player starts. Clear a rail tests against this rail.
- **Placing a rail.** Spawn `ARailFixture` on the server with its origin on the ground and a yaw-only rotation, so rail-space Z stays up. Placement keeps ownership in its own data, keyed by the actor.
- **Scoring a rail.** Find rails with `TActorIterator<ARailFixture>` and read horse positions in rail space. Keep scoring independent of who placed a rail.
- **Marking a destination.** Place an `ARailFixture` at the end of the trail in the test level.
- **Jumpable at a gallop.** With the current capsule and jump, a galloping horse clears the rail when it takes off between 4.7 m and 2 m before the rail. `HorseGame.RailFixture.JumpableAtGallop` checks this against the horse's defaults, and `RailJumpProbe` and `RailBlockProbe` prove that both clients see a clean jump and a blocked horse. Raise any change to the capsule, jump or gait speeds with the foundation owner, because it moves this window.

## Sample the generation field

World-generation modules (ground cover, rocks, trees, biome rules and light) read the [generation field](../Tools/GenerationField/README.md) instead of editing a map. It owns `Source/HorseGame/Features/GenerationField/` and `Tools/GenerationField/`, and adds the opt-in features `GenerationField`, `FieldMarkers` and `GenerationFieldProbe`. `-PastureFeatures=GenerationField` builds two seeded 10 × 10 m patches with a hill, a path and a keep-out area 10 m ahead of the arena starts.

- **Read the field.** Call `AGenerationField::Find(World)->WhenBuilt(...)` on each peer. Ask `genfield::candidates` for one patch at a time with your own `genfield::layerId("YourLayer")`. Copy the example in [FieldMarkers.cpp](../Source/HorseGame/Features/GenerationField/FieldMarkers.cpp).
- **Keep your layer in your slice.** Put its code in your own feature folder. Derive what it places from the replicated seed on every peer rather than replicating each object.
- **Test on the fixture.** Run `./Tools/GenerationField/build.sh` offline and `./Tools/test-server.sh GenerationField GenerationFieldProbe` with your feature added.

## Build a separate level

The built-in arena (floor, walls, sun and player starts) appears only in the default `/Engine/Maps/Entry` map. A level such as `Content/Features/FindTheJump/TrailTest` brings its own ground, light and at least two Player Start actors. Run it on the server with:

```sh
MAP=/Game/Features/FindTheJump/TrailTest ./Tools/server.sh run
```

Clients load whatever map the server runs.

## Test your slice

For a new gameplay rule, keep these checks beside the code. For a terrain or art change, also follow the [rendered gameplay check](contributing.md#rendered-gameplay-check).

- **Native first.** Write the rule in a plain C++ header in your feature folder, with no `CoreMinimal.h`, and call it from Unreal. Test it in `Tools/<Slice>/tests.cpp` or `*.test.cpp` with `TEST` and seeded `PROPERTY` checks, then run `Tools/check <Slice>`. It takes about a second and needs no engine. Probe routes, stop distances and command-line parsing belong here too. See [Fast checks](../Tools/fast/README.md).
- **Declare your Unreal checks** in `Tools/<Slice>/slice.json`: probes, the PASS count each client owes, perf scenarios and keys. `./Tools/verify.sh --affected` runs the probes when your slice, or anything it includes, changes; `test-server.sh` reads the PASS count from it.
- **Unit tests.** Add `IMPLEMENT_SIMPLE_AUTOMATION_TEST` tests named `HorseGame.<Slice>.*`, as in [RailFixtureTests.cpp](../Source/HorseGame/Features/RailFixture/RailFixtureTests.cpp). Run `./Tools/test-unit.sh HorseGame.<Slice>`.
- **Two-client probe.** Subclass `UPastureProbe` and `UPastureProbeFeature` ([PastureProbe.h](../Source/HorseGame/Foundation/PastureProbe.h)). `Drive` sends the local player's ordinary inputs and `Watch` checks what the other player sees. Call `Pass` or `Fail` once. Run `./Tools/test-server.sh <YourFeature> <YourProbe>` and add `RailFixture` when you need the fixed rail. Write one probe for the success case and one for the rejected or failed action.
- **Listen-server probe.** `./Tools/test-server.sh --listen <YourFeature> <YourProbe>` starts a headless listen server with `./Tools/server.sh host` and one client. The host rides too, so both logs must pass. `UPastureProbe` runs only on clients; a listen probe also runs on the host's own horse. Pass it to `./Tools/verify.sh` as `--extra-probe "--listen <YourFeature> <YourProbe>"`.

`./Tools/test-server.sh` passes when both clients log `PastureProbe PASS`. Logs stay under `build/network-*`. If a client never joins, inspect its log and the host log. Fix the connection and rerun. A timeout is a failed check.

## Integrate

Document the exact probe commands beside the feature so others can repeat them. When the slice works alone, test it with the features it interacts with. Follow [Verify the candidate](contributing.md#verify-the-candidate) and [Publish](contributing.md#publish) for the final checks, automatic shipping and requested PRs.
