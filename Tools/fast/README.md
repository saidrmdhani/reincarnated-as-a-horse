# Fast checks

Change a gameplay rule and know in about a second whether you broke anything, without launching Unreal. Run Unreal only for behaviour that needs the engine, and only for the checks your change can affect.

```sh
Tools/check                  # lint + every native unit; unchanged units are reused (~0.1 s)
Tools/check Foundation       # one slice's units
Tools/check --fuzz 50        # 50x the property cases under a fresh seed
Tools/fast/plan.py           # which Unreal checks this branch needs, and which are already proven
./Tools/verify.sh --affected # Tools/check, then exactly those Unreal checks (iteration only)
Tools/fast/prove.py          # reintroduce every historical bug; each must still be caught
```

## Three tiers

| Tier | What runs | Typical cost | Catches |
| --- | --- | --- | --- |
| **Native** (`Tools/check`) | Lint, plus the slice's pure C++ compiled by clang with UBT's floating-point semantics. Units that print `digest` lines are also built with GCC at `-O0` and must match. | 0.1 s reused, 0.5–4 s per changed unit | Rules, generation, routes, parsing, determinism, every bug in `regressions.json` |
| **Unreal unit** (`Tools/test-unit.sh`) | Automation tests for the affected slices. `HorseGame.Foundation.RulesMatchEngine` proves the engine still has the values the native tier reasons about. | 20–40 s | Engine wiring, class defaults, collision setup |
| **Multiplayer and rendered** | Probes and `perf-check.sh` the planner selects. | 1–3 min each | Replication, prediction, late joins, real collision, 80 FPS |

A rule belongs in the native tier when it can be stated without the engine. Put it in a plain header (no `CoreMinimal.h`) and have the Unreal code call it. There is only one implementation. Tests never copy a formula.

## Write a native test

Add `Tools/<Slice>/tests.cpp` or `Tools/<Slice>/<topic>.test.cpp`. The runner finds it, and its include path covers `Source/HorseGame`, your feature folder and `Tools/fast`.

```cpp
#include "horsetest.h"
#include "Features/RockCover/RockCover.h"

TEST(boulderIsSolid) { CHECK(rocks::isSolid(rocks::Boulder)); }

// 500 independent cases. A failure prints its case seed and a one-line reproduce command.
PROPERTY(noStoneOnThePath, 500)
{
    genfield::Field f;
    f.seed = g.next();
    ht::note("seed %llu", (unsigned long long)f.seed);   // printed only when the case fails
    for (const auto& s : rocks::plan(f, rocks::meadow(), {0, 0}).stones)
        CHECK(!rocks::onPath(f, s));
}

HORSETEST_MAIN()
```

- **Reproduce** a failure with the printed line, e.g. `HORSE_CASE=3fa1… Tools/check RockCover`. `HORSE_SEED` changes the run seed. `--fuzz N` multiplies every property's cases.
- **Sharding.** A horsetest unit runs as 8 processes. Tests are dealt round robin and property cases by index. Use `SPLIT_TEST` with `ht::mine(i)` to share a long loop.
- **Bug-driven checks.** When you fix a bug, add the property that would have caught it. Then add the reintroduced bug to `regressions.json` so `prove.py` keeps the test honest.
- **Python generators.** Add `Tools/<Slice>/<topic>.test.py` for properties of Python build tools. The runner executes these files with its own Python interpreter on every check. Use `Tools/fast/prove.py <id-prefix> --unit <Slice>/<topic>` to isolate those proofs while keeping lint enabled.

## Lint rules

`Tools/fast/lint.py` runs first, in about 100 ms. To keep a deliberate exception, mark its line with `// lint-ok: <rule> <why>`.

| Rule | Bug it came from |
| --- | --- |
| `ue-log-unbraced` | #80 did not compile: `UE_LOG` was the unbraced body of an `if` with an `else`. |
| `capsule-as-body`, `body-literal` | #76 and #79 measured contact with the 34 cm capsule, but the body reaches 156 cm. Use `horse::reach()` or `horse::sphereContact()`. |
| `gait-literal` | A copied gallop speed stops matching after the gait is retuned. |
| `stale-ground-press` | A jump pressed in the frame a server correction arrived was spent on ground the horse had already left. |
| `fparse-separator` | #82 lost two of the three anchor numbers because `FParse::Value` stops at a comma. |
| `manifest`, `key-conflict`, `undeclared-key` | Probes, features and input keys are declared per slice, not in shared lists. |

## Slice manifests

Each slice declares its Unreal checks and inputs in `Tools/<Slice>/slice.json`. No slice edits `verify.sh`, `test-server.sh` or a shared key table.

```json
{
  "keys": ["T"],                 // bound during play; unique across slices (lint)
  "menuKeys": ["Enter"],         // only while this slice's own menu has focus
  "reads": ["SpaceBar"],         // watched, not owned
  "probes": [
    {"features": ["DateGrove", "DateGroveProbe"], "passes": 2},
    {"features": ["GroundStreaming", "GroundStreamingProbe"], "script": "Tools/GroundStreaming/test-session.sh"},
    {"features": ["RailFixture", "RailJumpProbe"], "gate": true}
  ],
  "perf": [{"map": "/Game/Features/PineValley/PineTrail", "features": ["DateGrove", "DateGroveProbe"], "frames": 11000}]
}
```

`gate` probes run whenever code that runs in every session changes, including the foundation and any slice with `bEnabledByDefault = true`. `passes` is the number of `PastureProbe PASS` lines each client owes.

## How the planner decides

`Tools/fast/plan.py` maps changed files to the checks they can affect:

1. **Classify each file.**
   - Docs and art references affect nothing.
   - `Tools/<Slice>/` affects the native tier.
   - `Source/` needs a build, plus the slices whose code includes the file, transitively.
   - `Content/Features/<Slice>` affects that slice.
   - `Config/`, the `.uproject`, `Build.cs` and the run scripts affect everything.
2. **Choose the checks.**
   - Affected slices contribute their automation prefixes and manifest probes, plus any probe that enables one of their features.
   - A default-enabled slice or the foundation adds every gate probe.
   - Runtime or visual changes add the affected slices' perf scenarios.
3. **Key each check.** The key hashes everything the check can observe: the foundation, every default-enabled slice, the slices it enables, their transitive includes, Config, its content and the run scripts. Unit tests load every class, so they are keyed on all runtime inputs. A key that already passed in any worktree is reused from `~/.cache/horse-fast/ue`.

**Why reuse is sound.** An opt-in feature's code runs only in sessions that enable it, and its class constructors run in the unit tier, which every runtime change reruns. Two PRs that touch different opt-in slices therefore leave each other's probe keys unchanged. Merging them reruns only the checks that observe both. The build always runs once per candidate.

## Shared resources

- **Unreal builds** queue on `/tmp/horse-ubt.lock` (`Tools/server.sh`) and wait on UBT's own mutex with `-WaitMutex`.
- **Rendered benchmarks** queue on `/tmp/horse-gpu.lock`. If a rendered client outside the queue is running, such as a player's own game, `perf-check.sh` exits 2 and the planner reports the check as *not measured*. That never counts as a pass.
- **Probe ports** come from the OS, so parallel probes and other worktrees never collide.
- **Native results and ccache** are shared and content-addressed, so a result proven in one worktree is valid in all of them.

## Known limits

- Character movement physics, prediction and replication are engine behaviour. They stay in probes and Unreal tests. The native tier checks the rules those systems are configured with: body boxes, turn sweep, substeps, saved-move flags, the jump buffer and the rail window.
- Per-probe reuse assumes an opt-in feature has no effect unless enabled. A feature that changes shared state from a constructor breaks that assumption. Flag such a feature `bEnabledByDefault` or make it inert until enabled.
- `-GroundSeed` values other than 73 can place a boulder on the arena approach, north of the keep-out. `approachIsClearOnTheProbesCourse` guards seed 73 only.
