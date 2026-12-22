---
name: ship-prs
description: Ship one or more GitHub PRs end-to-end in Reincarnated as a Horse in 3-5 turns with minimal tokens and full verification quality. Use when asked to review, integrate, merge, or ship open PRs.
---

# Ship PRs (Fast, Low-Token Protocol)

Run everything from the [one checkout](../../../AGENTS.md#fast-agent-workflow), starting with a clean working tree. Never run raw `gh pr diff` / `gh pr view` loops or serial `test-server.sh` chains.

## 5-step loop (target: 3–5 agent turns)

1. **Triage in one call (~2 s, ~400 tokens):**
   ```sh
   ./Tools/pr-ship.sh triage
   ```
   Reads all open PRs in one GraphQL call, fetches heads in one `git fetch`, detects PR stacks and cross-PR conflicts in memory via `git merge-tree`, computes true net-delta line counts (cancelling commits already in `origin/main` or parent PRs), and auto-discovers slice probes.
   Leave `BLOCKED` (draft, failing CI, unresolved threads) and unrequested conflicting PRs open and report why.

2. **Review only the deduplicated net diff (1 turn):**
   ```sh
   ./Tools/pr-ship.sh review <PR...>
   ```
   Runs free static/hygiene checks first (shared-file boundaries, `git diff --check`, conflict markers, Art/References leaks, deprecated UE 5.9 APIs, reserved keys, GC pointer hints) and emits ONLY the unique code diff (excluding `.uasset`/`.png`/already-merged noise).
   Read any large diff files (`build/pr-triage/pr-<N>.diff`) in parallel if not inlined. Check logic, multiplayer authority, regressions, slice isolation, and art/perf rules.

3. **Integrate in topological stack order (~1 s):**
   ```sh
   ./Tools/pr-ship.sh integrate <PR...>
   ```
   Switches the checkout to a `verify/ship-<PRs>` branch at the latest `origin/main`, merges PRs base-first with `--no-ff`, records exact `headRefOid` locks and auto-discovered probes in `build/pr-ship-state.json`.
   If a conflict stops the merge, read ONLY the reported file + line ranges, resolve in one parallel edit turn, run `git add <files> && git commit --no-edit`, then continue.

4. **Verify the exact integrated commit in one shot (~20–45 s):**
   ```sh
   ./Tools/pr-ship.sh verify
   ```
   - Docs-only PRs: runs `doc-check` (relative links, heading anchors, `git diff --check`) in <1 s and skips Unreal build/tests.
   - Code/content/config PRs: runs `./Tools/verify.sh` with all auto-discovered slice probes, incremental non-unity `ccache` build (~3–4 s), parallel unit tests + overlapped probes (~16–20 s), and isolated 80+ FPS `perf-check.sh` (~30 s, automatically covering `RailJumpProbe`).
   - On failure: read ONLY the failing log path printed by `verify.sh`, apply the minimal fix in one turn, commit, and re-run `./Tools/pr-ship.sh verify`.

5. **Publish with SHA locks (~2 s):**
   ```sh
   ./Tools/pr-ship.sh publish
   ```
   Refuses to push unless: working tree is clean, `HEAD == verifiedSha`, `origin/main` did not advance, every PR's GitHub `headRefOid` still matches the reviewed & merged SHA, and `perf-check.sh` passed whenever runtime/visual files changed. Fast-forward pushes `HEAD:refs/heads/main` and verifies the remote tip.
   Then return the checkout to `main`:
   ```sh
   git switch main && git merge --ff-only origin/main && git branch -d verify/ship-<PRs>
   ```

## Hard quality rules (never weaken)

- Never skip `perf-check.sh` when runtime C++, `Content/`, `Art/`, or `Config/` changed. If a local rendered client is open and blocks GPU measurement, report the blocker and do not publish.
- Never push if `origin/main` or any PR's `headRefOid` moved; re-triage/re-integrate and re-verify first.
- Never drop unit tests, slice probes, or semantic diff review to save turns.
