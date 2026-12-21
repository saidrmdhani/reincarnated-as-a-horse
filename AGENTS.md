# Reincarnated as a Horse

## Fast agent workflow

Follow these steps whenever you start or resume changes. Honor requests to keep work local or PR-only.

1. **Stay in your slice.** Fetch `origin/main` and start new work from that tip (or rebase unpublished work onto it; merge `origin/main` into shared branches to preserve history). Do **not** review, merge, or verify unrelated open PRs on startup. Only integrate open PRs when explicitly asked—then combine ready PRs into one batch in the warm verify checkout and verify once instead of serial PR-by-PR rebuilds.
2. **Reuse one warm checkout.** For isolated verification or clean-base integration, reuse the persistent warm worktree (`../horse-verify`, or `$HORSE_VERIFY_DIR`) instead of creating fresh `/tmp/horse-*` worktrees from scratch.
3. **Check natively, then verify only what changed.** While iterating, run `Tools/check`. It runs lint and every native unit in about a second and reuses unchanged results. Put new rules in plain headers that Unreal calls, with a seeded `PROPERTY` beside them ([Fast checks](Tools/fast/README.md)). Before publishing, run `./Tools/verify.sh`. It runs `Tools/check`, then only the Unreal builds, unit tests, probes and perf scenarios that the change can affect (`Tools/fast/plan.py`), and reuses any check whose inputs already passed in any worktree. `--all` runs the old fixed set. Never run serial `test-server.sh` chains or manual `sleep` polling loops. Use `--cold` only after UHT/header/module-layout changes or when an editor was open.
4. **Keep threads lean.** Keep one narrow task per thread. Compact (`/compact`) or hand off to a fresh thread before context passes ~90k tokens, and batch related file reads, edits, and shell commands into single turns instead of burning high-context round-trips on tiny commands.
5. **Check remote before pushing.** Fetch `origin/main` before publishing. If `main` advanced, [integrate and repeat verification](docs/contributing.md#publish) before pushing.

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

Read [Art Direction](.agents/skills/art-direction/SKILL.md) before designing, implementing or reviewing **anything players see**, including procedural output, camera changes, animation, effects and UI. Open the relevant visual references before making choices. Compare the result in context, fix the weakest visible detail and check again.

Keep one **low-poly diorama** world across every slice. Review world changes from the gameplay camera at normal play size. Keep the route clear and the rider’s silhouette and gait readable. For characters, creatures, rigs and wearables, also use [Character Art](.agents/skills/character-art/SKILL.md).

## Environment references

Use the [PolyZ reference board](Art/References/PolyZ/index.html) when designing and reviewing environments. Apply these ideas to original low-poly dioramas. Keep the screenshots out of the game build.

- **Lighting and depth** — Use gaps in the [pine canopy](Art/References/PolyZ/01-sun-through-the-pines.jpg) to backlight Naqeeb’s mane. Keep the detail of [distant ridges](Art/References/PolyZ/04-snow-above-the-meadow.jpg) above the horse’s silhouette.
- **Trail visibility** — Frame a [pale track](Art/References/PolyZ/02-a-clear-line-through-camp.jpg) with darker props. Follow the [shoreline curve](Art/References/PolyZ/03-a-trail-along-the-shore.jpg) to show the next turn and keep tall grass clear of the hooves.
- **Landmarks and terrain** — Let a [distinct roofline](Art/References/PolyZ/05-a-landmark-beyond-the-roofs.jpg) guide players toward a settlement. Shape [rock ledges](Art/References/PolyZ/06-faceted-rock-shelves.jpg) with a few broad planes.
