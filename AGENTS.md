# Reincarnated as a Horse

## Fast agent workflow

Follow these steps whenever you start or resume changes. Honor requests to keep work local or PR-only.

1. **Stay in your slice.** Fetch `origin/main` and start new work from that tip (or rebase unpublished work onto it; merge `origin/main` into shared branches to preserve history). Do **not** review, merge, or verify unrelated open PRs on startup.
2. **Claim the issue first.** Before branching or editing for a GitHub issue, assign it to the contributor running the session: `gh issue edit <N> --add-assignee @me`. If someone else is already assigned, stop and ask; never remove or replace another contributor's assignment. Issues you only read or mention stay as they are.
3. **Ship PRs with `./Tools/pr-ship.sh`.** When asked to review, integrate, or ship open PRs, follow [Ship PRs](.agents/skills/ship-prs/SKILL.md) in the persistent warm checkout (`../horse-verify`, or `$HORSE_VERIFY_DIR`). Never run manual `gh pr view`/`gh pr diff` loops or serial PR-by-PR rebuilds: `triage` -> `review` -> `integrate` -> `verify` -> `publish` handles GraphQL metadata, stack ordering, in-memory conflict checks, net-delta diff deduplication, static scans, auto-discovered slice probes, and head-SHA locking in 3–5 turns.
4. **Reuse one warm checkout.** For isolated verification or clean-base integration, reuse `../horse-verify` instead of creating fresh `/tmp/horse-*` worktrees. `Tools/server.sh` serializes UBT builds with `flock /tmp/horse-ubt.lock`, shares one UnrealEd PCH (`~/.cache/horse-ue59-pch/UnrealEd`), and canonicalizes worktree paths for cross-worktree `ccache` hits.
5. **Verify in one shot.** Run `Tools/check` first: lint and every native rule test in about a second ([Fast checks](Tools/fast/README.md)); put new rules in plain headers that Unreal calls. While iterating, run `./Tools/verify.sh --slice <TestPrefix> --probe "<Feature> <Probe>" --no-perf`. Before publishing, run `./Tools/verify.sh` (skips UBT when `Source/` is unchanged, runs unit tests and overlapped multiplayer probes with `-DisablePython -trace=none -NoAssetRegistryCacheWrite`, auto-caps `VERIFY_JOBS` by free RAM, deduplicates `RailJumpProbe` when `perf-check.sh` runs it, and coordinates exclusive GPU capture via `flock /tmp/horse-gpu.lock`). Never run serial `test-server.sh` chains or manual `ps`/`sleep` polling loops. Use `--cold` only after UHT/header/module-layout changes or when an editor was open.
6. **Keep threads lean.** Keep one narrow task per thread. Repo configs (`.codex/config.toml` and `.claude/settings.json`) cap context at 256k and auto-compact at 80% (~205k); for long multi-milestone work, still split threads or `/compact` early and batch related reads, edits, and shell commands into single turns.
7. **Check remote before pushing.** `./Tools/pr-ship.sh publish` enforces `HEAD == verifiedSha`, `origin/main` unchanged, and every PR head SHA unchanged before fast-forward pushing. For direct slice branches, fetch `origin/main` and repeat verification if `main` advanced before pushing.

## Daily workflow

When asked to play, build, catch up, suggest ideas or publish, follow [Play and build with friends](docs/contributing.md). Let players explore without unsolicited tasks or spoilers. For creative decisions, use the [vision](docs/vision.md). For priorities, use the [living roadmap](docs/roadmap.md). A player can choose any idea.

For ordinary builds, [verify the integrated commit](docs/contributing.md#verify-the-candidate) and automatically [publish it](docs/contributing.md#publish) when all required checks pass. A request for a PR or local work takes precedence.

## Project skills

Open the relevant guide in [`.agents/skills/`](.agents/skills/) as needed. Follow this project's slice layout, multiplayer rules and verification steps when adapting examples.

- **Unreal Engine** — [C++ Gameplay](.agents/skills/unreal-cpp-gameplay/SKILL.md) and [Behavior Trees](.agents/skills/unreal-behavior-trees/SKILL.md)
- **Riding and feedback** — [Game Feel](.agents/skills/game-feel/SKILL.md), [Audio Design](.agents/skills/audio-design/SKILL.md), [Camera Systems](.agents/skills/camera-systems/SKILL.md) and [Physics Tuning](.agents/skills/physics-tuning/SKILL.md)
- **World and characters** — [Game AI](.agents/skills/game-ai/SKILL.md) and [Procedural Generation](.agents/skills/procedural-gen/SKILL.md)
- **Experiments** — [Prototype Fast](.agents/skills/prototype-fast/SKILL.md)

These guides and their references come from [awesome-gamedev-agent-skills v3.1.0](https://github.com/gamedev-skills/awesome-gamedev-agent-skills/tree/2edd54a2af7234030770e862b155057df79988be/skills) under the [Apache 2.0 license](.agents/skills/LICENSE). See the [upstream notice](.agents/skills/NOTICE).

## Gameplay performance

**80+ FPS is a hard minimum during gameplay.** For any change that can affect runtime performance, [measure a rendered multiplayer client](docs/contributing.md#rendered-gameplay-check) from the gameplay camera. Block automatic publication if performance falls below the floor or remains unverified.

## Slices

Declare a slice's probes, perf scenarios and input keys in `Tools/<Slice>/slice.json`, never in a shared script or table. When you fix a bug, add a property that fails on it and an entry to `Tools/fast/regressions.json`. `Tools/fast/prove.py` must keep catching every entry.

Before changing gameplay code, read [Build a slice](docs/slices.md). Keep a slice's code, assets and tests in its own feature folders, and attach it through `UPastureFeature`. Changes to shared files land separately.

## Art direction

**Use only [Art/References](Art/References/README.md) for repository visual references.** Follow any references the user explicitly supplies. [ValidationCaptures](ValidationCaptures/README.md), `Saved/`, `build/` and previews in documentation show project output. Never use them as art direction, even when a filename says “reference”. Keep new validation captures in `ValidationCaptures/Local/`.

Read [Art Direction](.agents/skills/art-direction/SKILL.md) before designing, implementing or reviewing **anything players see**, including procedural output, camera changes, animation, effects and UI. Open the relevant visual references before making choices. Compare the result in context, fix the weakest visible detail and check again.

Keep one **low-poly diorama** world across every slice. Review world changes from the gameplay camera at normal play size. Keep the route clear and the rider’s silhouette and gait readable. For characters, creatures, rigs and wearables, also use [Character Art](.agents/skills/character-art/SKILL.md).

## Environment references

Use the [PolyZ reference board](Art/References/PolyZ/index.html) when designing and reviewing environments. Apply these ideas to original low-poly dioramas. Keep the screenshots out of the game build.

- **Lighting and depth** — Use gaps in the [pine canopy](Art/References/PolyZ/01-sun-through-the-pines.jpg) to backlight Naqeeb’s mane. Keep the detail of [distant ridges](Art/References/PolyZ/04-snow-above-the-meadow.jpg) above the horse’s silhouette.
- **Trail visibility** — Frame a [pale track](Art/References/PolyZ/02-a-clear-line-through-camp.jpg) with darker props. Follow the [shoreline curve](Art/References/PolyZ/03-a-trail-along-the-shore.jpg) to show the next turn and keep tall grass clear of the hooves.
- **Landmarks and terrain** — Let a [distinct roofline](Art/References/PolyZ/05-a-landmark-beyond-the-roofs.jpg) guide players toward a settlement. Shape [rock ledges](Art/References/PolyZ/06-faceted-rock-shelves.jpg) with a few broad planes.
