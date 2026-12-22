# Play and build with friends

Use these instructions when a player asks to play, build, catch up or find inspiration. The phrases below are examples of requests to a coding agent. The agent runs the commands in this repository. Players currently need a source checkout and Unreal Engine. A packaged launcher is a [future goal](roadmap.md#someday). For the reasoning behind these choices, see the [workflow design](superpowers/specs/2026-12-20-daily-play-design.md).

## Let's play

1. Fetch `origin/main`. Keep unfinished work intact. Fast-forward a clean local main when possible. On a dirty, divergent or feature checkout, commit unfinished work to its own branch, then switch to the requested revision. Follow [Keep one checkout](../AGENTS.md#fast-agent-workflow) when someone else is using it. Never discard someone's work to start a session.
2. Confirm the host and client use compatible builds. If the host is behind, use its revision for this visit or offer a local session. Keep an ongoing gathering running.
3. Follow [Run local multiplayer](../README.md#run-local-multiplayer). Build on first use and after changes to the engine, project settings or source. Join the configured host. When the host shares a ride code and `.env.eos` is set up, [join by code](../README.md#play-online) from the TrailMenu first. With no host, start a loopback server and join it locally. Confirm the client entered the map. On failure report the failed step and log location.
4. Leave the player in the game. Save briefings, suggestions and spoilers for when they ask.

## What's new?

Read the integrated Git history since the player's last known revision. If that revision is unknown, say which range you used. Summarize what they can try and where to find it. Distinguish available features from experiments behind a flag. Leave the punchline for the player to discover.

## Inspire me

Look at recent changes, the [vision](vision.md) and the [roadmap](roadmap.md). Suggest a few things a friend could try tonight, including one response to someone else's creation. For example, after a friend adds a toll bridge, offer to build a suspiciously cheap ferry. Wait for a choice before editing.

## Let's build

1. Turn the idea into one action and one observable result for another player. Check the [ordered backlog](backlog.md), [playtest slices](module-map.md) or [wider catalog](world-slices.md) if useful. Ideas outside these lists are welcome.
2. Follow [Build a slice](slices.md) for isolation, ownership, integration and probes. Infer routine details. Ask only about decisions that change the player's intent or another contributor's work.
3. Keep the server responsible for shared outcomes. Give clients immediate feedback and an explanation for rejected actions. With a temporary prop or test level the slice should work without another contributor's unfinished feature.
4. Commit only the intended changes on the feature branch. Explain the visible behavior in the commit message. Update the owning guide if a rule changed and the roadmap only if priorities changed.

## Verify the candidate

Fetch and integrate the latest remote main on the feature branch. Review the full diff against that base. Test the exact commit to publish. Each new commit or integration invalidates earlier results.

For code, content, configuration or build changes, commit the candidate, then run verification in the [one checkout](../AGENTS.md#fast-agent-workflow) with the editor closed. If a server or client is running from it, ask before stopping it. `./Tools/verify.sh` skips UBT when `Source/` is unchanged (or builds incrementally in ~3–4 s with non-unity 8-core `ccache`), runs unit tests and overlapped multiplayer probes in parallel on distinct ports, deduplicates `RailJumpProbe` when `perf-check.sh` runs it, and automatically runs `./Tools/perf-check.sh` whenever runtime C++, `Content/`, `Art/`, or `Config/` files changed:

```sh
./Tools/verify.sh
```

When integrating open PRs, use `./Tools/pr-ship.sh` (`triage` -> `review` -> `integrate` -> `verify` -> `publish`) to batch-triage via one GraphQL call, deduplicate stacked diffs, auto-discover slice probes, and lock every reviewed PR head SHA before pushing. Pass `--extra-probe "<Feature> <Probe>"` (repeatable) to `./Tools/verify.sh` for manual slice-specific multiplayer probes so they run in parallel with the core suite. Pass `--cold` after reflected header/module changes or if Unreal Editor was open. While iterating on one slice, use `./Tools/verify.sh --slice HorseGame.<Slice> --probe "<Feature> <Probe>" --no-perf`.

Require a successful build, every expected test accounted for, and both clients passing each probe. Run all additional gameplay probes documented by the affected slices, including successful and rejected actions. Check late joins for persistent session state and a restart when changing saved data. For runtime or visual changes, ensure `./Tools/perf-check.sh` passes (or run it directly with `--perf`). For documentation alone, run `./Tools/pr-ship.sh doc-check` (validates relative links, anchors, and `git diff --check` against the base).

### Rendered gameplay check

Use the [gameplay performance requirement](../AGENTS.md#gameplay-performance). Record the candidate commit, hardware, build, resolution, quality settings, map, enabled features and player count. Compare with the same setup on the baseline where one exists. For the first measurement, save the result as the baseline. Keep the normal gameplay camera. A client using `-nullrhi` can supply the second player but cannot provide rendering measurements. Frame caps used by headless probes apply only to those probes.

For a repeatable arena run, use the single-command runner (which checks for competing rendered clients, starts the server, rendered client and headless peer, verifies both clients passed, and enforces the rolling 80-frame <= 1,000 ms floor over >= 20 seconds):

```sh
./Tools/perf-check.sh
```

Override `FEATURES`, `MAP`, `PORT`, or `CSV_FRAMES` to profile a new biome or mechanic in its own scene. If the run fails, profile the slow scene, fix the bottleneck and repeat under the same conditions. Mark absent measurements as unverified. Averages alone cannot establish a pass.

## Publish

For normal development, automatically push the tested commit to remote `main` when all required checks pass. No extra “ship it” prompt is needed. If the user requests a PR, push the feature branch and open the PR instead. Respect repository protections and instructions to keep work local.

- **Remote moved.** Fetch again. Integrate the new tip into the isolated branch, review the combined change and repeat the checks. Use a normal fast-forward push. Never force-push main.
- **Failure or missing check.** Keep the work on its branch. Diagnose, fix and retest. For an unresolved conflict, missing permission or unavailable measurement, report the blocker. Do not publish to main. An explicitly requested review PR can document an unresolved check.
- **Success.** Verify the remote contains the tested commit. Report what to try, test results and the commit or PR link. A Git push makes source available on the next sync. It does not update a running server or a friend's open client.
