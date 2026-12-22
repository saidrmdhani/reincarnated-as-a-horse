#!/usr/bin/env python3
"""
Fast, low-token end-to-end PR shipping pipeline for Reincarnated as a Horse.

Subcommands:
  triage [PR...]          Batch-fetch PR metadata + git heads, detect stacks/conflicts/deltas/probes.
  review <PR...>          Run free static checks + emit deduplicated unique code diff packet.
  integrate <PR...>       Merge PRs topologically into the warm verify branch; report exact conflicts.
  verify [verify args]    Run verify.sh with auto-discovered slice probes and stamp verified SHA.
  publish [--dry-run]     Verify HEAD==tested, origin/main unchanged, PR heads unchanged, then push.
  doc-check [BASE]        Validate markdown links, anchors, and git diff --check.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shlex
import subprocess
import sys
import time
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parent.parent
BUILD_DIR = REPO_ROOT / "build"
TRIAGE_DIR = BUILD_DIR / "pr-triage"
MANIFEST_PATH = TRIAGE_DIR / "manifest.json"
STATE_PATH = BUILD_DIR / "pr-ship-state.json"

SHARED_PATH_PATTERNS = (
    re.compile(r"^Source/HorseGame/Pasture\.(h|cpp)$"),
    re.compile(r"^Source/HorseGame/Foundation/"),
    re.compile(r"^Source/HorseGame/Features/RailFixture/"),
    re.compile(r"^Source/HorseGame/HorseGame\.Build\.cs$"),
    re.compile(r"^Source/[^/]+\.Target\.cs$"),
    re.compile(r"^Config/"),
    re.compile(r"^ReincarnatedAsAHorse\.uproject$"),
    re.compile(r"^Tools/[^/]+\.sh$"),
)

CODE_EXTS = {".h", ".hpp", ".c", ".cpp", ".cs", ".py", ".sh", ".ini", ".uproject", ".json", ".xml"}
BINARY_OR_NOISE_EXTS = {
    ".uasset", ".umap", ".blend", ".blend1", ".fbx", ".glb", ".gltf",
    ".png", ".jpg", ".jpeg", ".webp", ".tga", ".bmp", ".mp4", ".mov",
    ".wav", ".ogg", ".bin", ".pak", ".csv",
}
RUNTIME_PREFIXES = ("Content/", "Art/", "Config/", "Source/HorseGame/")
DOC_PREFIXES = ("docs/", "README.md", "AGENTS.md", ".agents/")

RESERVED_KEYS = {
    "EKeys::W": "Foundation", "EKeys::A": "Foundation", "EKeys::S": "Foundation",
    "EKeys::D": "Foundation", "EKeys::One": "Foundation", "EKeys::Two": "Foundation",
    "EKeys::Three": "Foundation", "EKeys::Four": "Foundation", "EKeys::SpaceBar": "Foundation",
    "EKeys::C": "RideNaqeeb",
    "EKeys::H": "HorseStyles", "EKeys::J": "HorseStyles", "EKeys::K": "HorseStyles", "EKeys::L": "HorseStyles",
    "EKeys::E": "RailPlacement", "EKeys::Q": "RailPlacement", "EKeys::R": "RailPlacement",
}


def run(cmd: list[str], cwd: Path = REPO_ROOT, check: bool = True) -> subprocess.CompletedProcess[str]:
    return subprocess.run(cmd, cwd=cwd, text=True, capture_output=True, check=check)


def git(*args: str, cwd: Path = REPO_ROOT, check: bool = True) -> str:
    res = run(["git", *args], cwd=cwd, check=check)
    return res.stdout


def get_owner_repo() -> tuple[str, str]:
    url = git("remote", "get-url", "origin").strip()
    m = re.search(r"github\.com[:/]([^/]+)/([^/.]+?)(?:\.git)?$", url)
    if not m:
        raise RuntimeError(f"Could not parse GitHub owner/repo from origin URL: {url}")
    return m.group(1), m.group(2)


def fetch_open_prs_graphql(owner: str, repo: str, filter_nums: list[int] | None = None) -> list[dict[str, Any]]:
    query = """
    query($owner: String!, $repo: String!) {
      repository(owner: $owner, name: $repo) {
        pullRequests(states: OPEN, first: 50, orderBy: {field: CREATED_AT, direction: ASC}) {
          nodes {
            number
            title
            url
            isDraft
            baseRefName
            headRefName
            headRefOid
            mergeable
            reviewDecision
            additions
            deletions
            changedFiles
            author { login }
            reviewThreads(first: 50) {
              nodes {
                isResolved
                path
                line
                comments(first: 1) {
                  nodes { body author { login } }
                }
              }
            }
            commits(last: 1) {
              nodes {
                commit {
                  statusCheckRollup {
                    state
                    contexts(first: 20) {
                      nodes {
                        __typename
                        ... on CheckRun { name status conclusion }
                        ... on StatusContext { context state }
                      }
                    }
                  }
                }
              }
            }
          }
        }
      }
    }
    """
    res = run([
        "gh", "api", "graphql",
        "-f", f"query={query}",
        "-f", f"owner={owner}",
        "-f", f"repo={repo}",
    ])
    data = json.loads(res.stdout)
    nodes = data["data"]["repository"]["pullRequests"]["nodes"]
    prs = []
    for n in nodes:
        if filter_nums and n["number"] not in filter_nums:
            continue
        unresolved = []
        for t in (n.get("reviewThreads") or {}).get("nodes", []):
            if not t.get("isResolved"):
                c = ((t.get("comments") or {}).get("nodes") or [{}])[0]
                body = (c.get("body") or "").strip().splitlines()[0][:100] if c.get("body") else ""
                unresolved.append({
                    "path": t.get("path"),
                    "line": t.get("line"),
                    "author": (c.get("author") or {}).get("login"),
                    "preview": body,
                })
        ci_state = "NONE"
        ci_failing = []
        ci_pending = []
        commit_nodes = (n.get("commits") or {}).get("nodes") or []
        if commit_nodes:
            rollup = (commit_nodes[0].get("commit") or {}).get("statusCheckRollup")
            if rollup:
                ci_state = rollup.get("state") or "NONE"
                for ctx in (rollup.get("contexts") or {}).get("nodes") or []:
                    if ctx.get("__typename") == "CheckRun":
                        st = ctx.get("status")
                        conc = ctx.get("conclusion")
                        if st != "COMPLETED":
                            ci_pending.append(ctx.get("name"))
                        elif conc not in ("SUCCESS", "NEUTRAL", "SKIPPED"):
                            ci_failing.append(f"{ctx.get('name')}:{conc}")
                    elif ctx.get("__typename") == "StatusContext":
                        st = ctx.get("state")
                        if st == "PENDING":
                            ci_pending.append(ctx.get("context"))
                        elif st not in ("SUCCESS",):
                            ci_failing.append(f"{ctx.get('context')}:{st}")
        prs.append({
            "number": n["number"],
            "title": n["title"],
            "url": n["url"],
            "isDraft": n["isDraft"],
            "baseRefName": n["baseRefName"],
            "headRefName": n["headRefName"],
            "headRefOid": n["headRefOid"],
            "mergeable": n["mergeable"],
            "reviewDecision": n["reviewDecision"],
            "author": (n.get("author") or {}).get("login", "unknown"),
            "unresolvedThreads": unresolved,
            "ciState": ci_state,
            "ciFailing": ci_failing,
            "ciPending": ci_pending,
        })
    return prs


def is_ancestor(a: str, b: str) -> bool:
    return run(["git", "merge-base", "--is-ancestor", a, b], check=False).returncode == 0


def trial_merge_commit(base_commit: str, head_commit: str) -> tuple[bool, str, str, list[str]]:
    """In-memory 3-way merge via git merge-tree --write-tree + commit-tree. Zero worktree mutation."""
    res = run(["git", "merge-tree", "--write-tree", "--name-only", base_commit, head_commit], check=False)
    lines = [l.strip() for l in res.stdout.splitlines() if l.strip()]
    tree_sha = lines[0] if lines else ""
    if res.returncode == 0 and tree_sha:
        commit_sha = run(
            ["git", "commit-tree", tree_sha, "-p", base_commit, "-p", head_commit, "-m", "trial-merge"],
            check=True,
        ).stdout.strip()
        return True, tree_sha, commit_sha, []
    conflicts: list[str] = []
    for l in lines[1:]:
        if l.startswith("CONFLICT"):
            m = re.search(r"Merge conflict in (.+)$|in (.+)$", l)
            if m:
                path = (m.group(1) or m.group(2)).strip()
                if path not in conflicts:
                    conflicts.append(path)
        elif not l.startswith("Auto-merging") and "/" in l and " " not in l:
            if l not in conflicts:
                conflicts.append(l)
    return False, tree_sha, "", conflicts


def diff_numstat(base_ref: str, target_ref: str, three_dot: bool = True) -> list[tuple[int, int, str]]:
    spec = f"{base_ref}...{target_ref}" if three_dot else f"{base_ref}..{target_ref}"
    out = git("diff", "--numstat", spec)
    rows = []
    for line in out.splitlines():
        parts = line.split("\t")
        if len(parts) < 3:
            continue
        add = 0 if parts[0] == "-" else int(parts[0])
        rem = 0 if parts[1] == "-" else int(parts[1])
        rows.append((add, rem, parts[2]))
    return rows


def classify_files(rows: list[tuple[int, int, str]]) -> dict[str, Any]:
    shared = []
    slices = set()
    code_lines = 0
    total_add = 0
    total_rem = 0
    runtime_changed = False
    docs_only = True
    for add, rem, path in rows:
        total_add += add
        total_rem += rem
        ext = Path(path).suffix.lower()
        if any(p.match(path) for p in SHARED_PATH_PATTERNS):
            shared.append(path)
        m = re.match(r"^(?:Source/HorseGame|Content|Tools)/Features/([^/]+)/", path) or re.match(
            r"^(?:Source/HorseGame/Features|Content/Features|Tools)/([^/]+)/", path
        )
        if m and m.group(1) not in ("README.md",):
            seg = m.group(1)
            if seg[0].isupper():
                slices.add(seg)
        if ext in CODE_EXTS:
            code_lines += add + rem
        if not path.startswith(DOC_PREFIXES):
            docs_only = False
        if path.startswith(RUNTIME_PREFIXES) and not re.search(r"(Tests\.cpp|Probe\.(h|cpp))$", path):
            runtime_changed = True
    return {
        "files": len(rows),
        "add": total_add,
        "rem": total_rem,
        "codeLines": code_lines,
        "sharedFiles": sorted(set(shared)),
        "slices": sorted(slices),
        "runtimeChanged": runtime_changed,
        "docsOnly": docs_only and len(rows) > 0,
    }


def discover_probes_for_ref(base_ref: str, head_ref: str, slices: list[str]) -> list[str]:
    """Extract documented test-server.sh probe commands and UPastureProbeFeature classes for touched slices."""
    probes: list[str] = []
    seen: set[str] = set()

    def add_probe(cmd: str) -> None:
        cmd = " ".join(cmd.split())
        if not cmd or cmd in seen:
            return
        # Skip core probes already run by default in verify.sh
        if cmd in ("GallopProbe", "RailFixture RailJumpProbe", "RailFixture RailBlockProbe", "RideNaqeebProbe"):
            return
        seen.add(cmd)
        probes.append(cmd)

    # 1. Parse Tools/<Slice>/README.md at head_ref for ./Tools/test-server.sh invocations
    for sl in slices:
        readme = f"Tools/{sl}/README.md"
        res = run(["git", "show", f"{head_ref}:{readme}"], check=False)
        if res.returncode == 0:
            for line in res.stdout.splitlines():
                # Strip inline comments
                clean = re.sub(r"\s+#.*$", "", line).strip().strip("`")
                m = re.search(r"^(?:((?:[A-Z_]+=[^\s\"']+|(?:[A-Z_]+=\"[^\"]*\")|(?:[A-Z_]+='[^']*'))(?:\s+(?:[A-Z_]+=[^\s\"']+|(?:[A-Z_]+=\"[^\"]*\")|(?:[A-Z_]+='[^']*')))*)\s+)?\.?/?Tools/test-server\.sh\s+(.+)$", clean)
                if m:
                    env_prefix = (m.group(1) or "").strip()
                    args_str = m.group(2).strip().strip("`")
                    if args_str and not args_str.startswith("<"):
                        full_spec = f"{env_prefix} {args_str}".strip() if env_prefix else args_str
                        add_probe(full_spec)

    # 2. Fallback: scan touched *Probe*.h files for UPastureProbeFeature subclasses
    if not probes:
        changed_files = git("diff", "--name-only", f"{base_ref}...{head_ref}").splitlines()
        for f in changed_files:
            if not f.endswith(".h") or "Source/HorseGame/Features/" not in f:
                continue
            m_slice = re.match(r"^Source/HorseGame/Features/([^/]+)/", f)
            sl = m_slice.group(1) if m_slice else ""
            res = run(["git", "show", f"{head_ref}:{f}"], check=False)
            if res.returncode != 0:
                continue
            for m in re.finditer(r"class\s+(?:HORSEGAME_API\s+)?U(\w+Probe)Feature\s*:\s*public\s+UPastureProbeFeature", res.stdout):
                probe_name = m.group(1)
                if sl and sl != probe_name.replace("Probe", ""):
                    add_probe(f"{sl} {probe_name}")
                elif sl:
                    add_probe(f"{sl} {probe_name}")
                else:
                    add_probe(probe_name)
    return probes


def detect_stacks(prs: list[dict[str, Any]], main_sha: str) -> dict[int, int | None]:
    """Return map pr_num -> nearest ancestor pr_num (if stacked on another open PR)."""
    # A PR B is stacked on PR A if A's head is a strict ancestor of B's head (and A is not already in main).
    heads = {p["number"]: p["headRefOid"] for p in prs}
    parents: dict[int, int | None] = {p["number"]: None for p in prs}
    for b in prs:
        bn = b["number"]
        bh = heads[bn]
        ancestors = []
        for a in prs:
            an = a["number"]
            if an == bn:
                continue
            ah = heads[an]
            if ah == bh:
                continue
            if not is_ancestor(ah, main_sha) and is_ancestor(ah, bh):
                ancestors.append(an)
        if ancestors:
            # Pick the most specific ancestor (the one that is NOT an ancestor of another candidate)
            best = ancestors[0]
            for cand in ancestors[1:]:
                if is_ancestor(heads[best], heads[cand]):
                    best = cand
            parents[bn] = best
    return parents


def topo_sort_prs(pr_nums: list[int], parents: dict[int, int | None]) -> list[int]:
    ordered: list[int] = []
    remaining = list(pr_nums)
    while remaining:
        progressed = False
        for n in list(remaining):
            p = parents.get(n)
            if p is None or p not in remaining:
                ordered.append(n)
                remaining.remove(n)
                progressed = True
        if not progressed:
            ordered.extend(remaining)
            break
    return ordered


def cmd_triage(args: argparse.Namespace) -> int:
    t0 = time.monotonic()
    owner, repo = get_owner_repo()
    filter_nums = [int(x.lstrip("#")) for x in args.prs] if args.prs else None
    prs = fetch_open_prs_graphql(owner, repo, filter_nums)
    if not prs:
        print("No matching open PRs.")
        return 0

    # Batch-fetch origin/main and all open PR heads in ONE git fetch call
    refspecs = ["main:refs/remotes/origin/main"] + [
        f"refs/pull/{p['number']}/head:refs/remotes/origin/pr/{p['number']}" for p in prs
    ]
    run(["git", "fetch", "--quiet", "--force", "origin", *refspecs])
    main_sha = git("rev-parse", "origin/main").strip()

    parents = detect_stacks(prs, main_sha)
    ordered_nums = topo_sort_prs([p["number"] for p in prs], parents)
    by_num = {p["number"]: p for p in prs}

    # Evaluate each PR in topological order (including stacked trial-merge commits!)
    virtual_commits: dict[int, str] = {}
    results: list[dict[str, Any]] = []
    for n in ordered_nums:
        p = by_num[n]
        head_ref = f"origin/pr/{n}"
        parent_num = parents.get(n)
        parent_commit = virtual_commits.get(parent_num) if parent_num else None

        # Direct trial merge against origin/main
        clean_main, tree_main, commit_main, conflicts_main = trial_merge_commit(main_sha, head_ref)
        clean_stack = clean_main
        conflicts_stack = conflicts_main
        net_base = main_sha
        net_target = commit_main if clean_main else head_ref
        use_three_dot = not clean_main

        if parent_num and parent_commit:
            # Trial merge onto parent's already-merged virtual commit -> exact net delta over parent+main!
            clean_stack, tree_stack, commit_stack, conflicts_stack = trial_merge_commit(parent_commit, head_ref)
            if clean_stack:
                virtual_commits[n] = commit_stack
                net_base = parent_commit
                net_target = commit_stack
                use_three_dot = False
            else:
                net_base = f"origin/pr/{parent_num}"
                net_target = head_ref
                use_three_dot = True
        elif clean_main:
            virtual_commits[n] = commit_main

        # True net delta (cancels out commits already merged into origin/main or parent PR!)
        rows = diff_numstat(net_base, net_target, three_dot=use_three_dot)
        stats = classify_files(rows)
        probes = discover_probes_for_ref(net_base, net_target, stats["slices"])

        # Determine readiness status
        reasons = []
        if p["baseRefName"] != "main":
            reasons.append(f"base={p['baseRefName']}")
        if p["isDraft"]:
            reasons.append("draft")
        if p["ciFailing"]:
            reasons.append("ci-fail:" + ",".join(p["ciFailing"]))
        if p["unresolvedThreads"]:
            reasons.append(f"unresolved:{len(p['unresolvedThreads'])}")
        if not clean_main:
            if parent_num and clean_stack:
                reasons.append(f"clean-after:#{parent_num}")
            else:
                reasons.append(f"conflicts({len(conflicts_stack)})")

        if any(r.startswith(("base=", "draft", "ci-fail", "unresolved", "conflicts")) for r in reasons):
            status = "BLOCKED" if not any(r.startswith("conflicts") for r in reasons) else "CONFLICT"
        elif parent_num:
            status = f"STACK(#{parent_num})"
        else:
            status = "READY"

        entry = {
            **p,
            "parentPr": parent_num,
            "diffBase": net_base,
            "diffTarget": net_target,
            "diffThreeDot": use_three_dot,
            "cleanOnMain": clean_main,
            "cleanOnStack": clean_stack,
            "conflicts": conflicts_stack,
            "stats": stats,
            "probes": probes,
            "status": status,
            "reasons": reasons,
        }
        results.append(entry)

    # Check if all READY + clean STACK PRs merge cleanly together as ONE batch!
    batch_candidates = [r for r in results if r["status"] == "READY" or (r["status"].startswith("STACK(") and r["cleanOnStack"])]
    batch_commit = main_sha
    batch_clean = []
    batch_conflicts = []
    for r in batch_candidates:
        ok, _tree, new_commit, confs = trial_merge_commit(batch_commit, f"origin/pr/{r['number']}")
        if ok:
            batch_commit = new_commit
            batch_clean.append(r["number"])
        else:
            batch_conflicts.append({"pr": r["number"], "conflicts": confs})

    TRIAGE_DIR.mkdir(parents=True, exist_ok=True)
    manifest = {
        "generatedAt": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
        "mainSha": main_sha,
        "prs": results,
        "batchClean": batch_clean,
        "batchConflicts": batch_conflicts,
    }
    MANIFEST_PATH.write_text(json.dumps(manifest, indent=2) + "\n")

    elapsed = time.monotonic() - t0
    print(f"PR TRIAGE @ origin/main {main_sha[:7]} ({len(results)} open, {elapsed:.1f}s)")
    print(f"{'PR':<5} {'STATUS':<11} {'DELTA(uniq)':<16} {'FLAGS':<22} {'PROBES':<28} TITLE")
    for r in results:
        st = r["stats"]
        delta = f"+{st['add']}/-{st['rem']} ({st['files']}f)"
        flags = []
        if st["sharedFiles"]:
            flags.append(f"shared:{len(st['sharedFiles'])}")
        if st["docsOnly"]:
            flags.append("docs-only")
        elif st["runtimeChanged"]:
            flags.append("perf")
        if r["unresolvedThreads"]:
            flags.append(f"threads:{len(r['unresolvedThreads'])}")
        if r["conflicts"]:
            flags.append("conf:" + ",".join(Path(c).name for c in r["conflicts"][:2]))
        flag_str = ",".join(flags) or "-"
        probe_str = "; ".join(r["probes"]) if r["probes"] else "-"
        if len(probe_str) > 27:
            probe_str = probe_str[:24] + "..."
        title = r["title"][:52]
        print(f"#{r['number']:<4} {r['status']:<11} {delta:<16} {flag_str:<22} {probe_str:<28} {title}")

    if batch_clean:
        pr_arg = " ".join(str(n) for n in batch_clean)
        print(f"\nClean batch ({len(batch_clean)} PRs, 0 cross-conflicts): {pr_arg}")
        print(f"Next: ./Tools/pr-ship.sh review {pr_arg}")
    if batch_conflicts:
        for bc in batch_conflicts:
            print(f"Cross-PR conflict on #{bc['pr']}: {', '.join(bc['conflicts'])}")
    return 0


def check_markdown_links(paths: list[str], ref: str | None = None) -> list[str]:
    """Validate relative file links and heading anchors in markdown files."""
    errors: list[str] = []
    heading_cache: dict[Path, set[str]] = {}

    def get_anchors(md_path: Path) -> set[str]:
        if md_path in heading_cache:
            return heading_cache[md_path]
        anchors: set[str] = set()
        if md_path.is_file():
            seen_counts: dict[str, int] = {}
            for line in md_path.read_text(errors="replace").splitlines():
                m = re.match(r"^#{1,6}\s+(.+?)\s*$", line)
                if not m:
                    continue
                raw = re.sub(r"[`*_~]", "", m.group(1)).strip().lower()
                slug = re.sub(r"[^\w\s-]", "", raw)
                slug = re.sub(r"\s+", "-", slug).strip("-")
                cnt = seen_counts.get(slug, 0)
                seen_counts[slug] = cnt + 1
                anchors.add(slug if cnt == 0 else f"{slug}-{cnt}")
        heading_cache[md_path] = anchors
        return anchors

    link_re = re.compile(r"!?\[[^\]]*\]\(([^)]+)\)")
    for rel in paths:
        if not rel.endswith(".md"):
            continue
        if ref:
            res = run(["git", "show", f"{ref}:{rel}"], check=False)
            if res.returncode != 0:
                continue
            text = res.stdout
        else:
            p = REPO_ROOT / rel
            if not p.is_file():
                continue
            text = p.read_text(errors="replace")
        in_fence = False
        for lineno, line in enumerate(text.splitlines(), 1):
            if line.strip().startswith("```"):
                in_fence = not in_fence
                continue
            if in_fence:
                continue
            for m in link_re.finditer(line):
                target = m.group(1).strip().split()[0]
                if target.startswith(("http://", "https://", "mailto:", "file://", "conversation://")):
                    continue
                file_part, _, anchor = target.partition("#")
                if file_part:
                    dest = (REPO_ROOT / rel).parent / file_part
                    dest = dest.resolve()
                    if not dest.exists():
                        errors.append(f"{rel}:{lineno}: broken link -> {target}")
                        continue
                else:
                    dest = (REPO_ROOT / rel).resolve()
                if anchor and dest.suffix.lower() == ".md":
                    if anchor.lower() not in get_anchors(dest):
                        errors.append(f"{rel}:{lineno}: missing anchor #{anchor} in {dest.name}")
    return errors


def static_scan_diff(diff_text: str, pr_num: int, slices: list[str], shared_files: list[str]) -> list[str]:
    findings: list[str] = []
    if shared_files:
        findings.append(f"WARN #{pr_num}: touches shared foundation file(s): {', '.join(shared_files)}")

    cur_file = ""
    cur_slice = ""
    in_uclass = False
    uclass_has_genbody = False
    uclass_line = ""
    for line in diff_text.splitlines():
        if line.startswith("+++ b/"):
            cur_file = line[6:]
            m = re.match(r"^Source/HorseGame/Features/([^/]+)/", cur_file)
            cur_slice = m.group(1) if m else ""
            in_uclass = False
            if cur_file.startswith("Content/") and "References/" in cur_file:
                findings.append(f"FAIL #{pr_num}: Art/References asset leaked into Content/: {cur_file}")
            if cur_file.startswith(("build/", "Saved/", "Intermediate/", "Binaries/")):
                findings.append(f"FAIL #{pr_num}: build/runtime artifact tracked in diff: {cur_file}")
            continue
        if not line.startswith("+") or line.startswith("+++"):
            continue
        added = line[1:]
        if "<<<<<<<" in added or "=======" in added and len(added.strip()) == 7 or ">>>>>>>" in added:
            findings.append(f"FAIL #{pr_num}: conflict marker in {cur_file}")
        if cur_file.endswith((".h", ".cpp")):
            if "InsertPostProcessVolume" in added:
                findings.append(f"WARN #{pr_num}: deprecated UE5.9 InsertPostProcessVolume in {cur_file}")
            if "bEnabledByDefault = true" in added:
                findings.append(f"INFO #{pr_num}: enables feature by default in {cur_file}")
            for key, owner in RESERVED_KEYS.items():
                if key in added and cur_slice and cur_slice != owner and "Probe" not in cur_file and "Test" not in cur_file:
                    findings.append(f"WARN #{pr_num}: uses reserved key {key} (owned by {owner}) in {cur_file}")
            # Simple raw UObject pointer check in headers (heuristic)
            if cur_file.endswith(".h") and re.search(r"^\s*(U[A-Z]\w+|A[A-Z]\w+)\s*\*\s*\w+\s*(=\s*nullptr)?\s*;", added):
                findings.append(f"INFO #{pr_num}: check UPROPERTY/TObjectPtr GC safety on `{added.strip()}` in {cur_file}")
    return findings


def cmd_review(args: argparse.Namespace) -> int:
    if not MANIFEST_PATH.is_file():
        print("No triage manifest found; running triage first...")
        cmd_triage(argparse.Namespace(prs=args.prs))
    manifest = json.loads(MANIFEST_PATH.read_text())
    by_num = {p["number"]: p for p in manifest["prs"]}
    req_nums = [int(x.lstrip("#")) for x in args.prs]
    missing = [n for n in req_nums if n not in by_num]
    if missing:
        cmd_triage(argparse.Namespace(prs=args.prs))
        manifest = json.loads(MANIFEST_PATH.read_text()) if MANIFEST_PATH.is_file() else {"prs": []}
        by_num = {p["number"]: p for p in manifest.get("prs", [])}
        still_missing = [n for n in req_nums if n not in by_num]
        if still_missing:
            print(f"ERROR: PR(s) not open on GitHub (already merged or closed?): {still_missing}", file=sys.stderr)
            return 2

    TRIAGE_DIR.mkdir(parents=True, exist_ok=True)
    all_findings: list[str] = []
    packet_parts: list[str] = []
    total_code_lines = 0

    for n in req_nums:
        p = by_num[n]
        base = p["diffBase"]
        target = p.get("diffTarget") or f"origin/pr/{n}"
        three_dot = p.get("diffThreeDot", True)
        diff_spec = f"{base}...{target}" if three_dot else f"{base}..{target}"
        rows = diff_numstat(base, target, three_dot=three_dot)

        # Check git diff --check
        chk = run(["git", "diff", "--check", diff_spec], check=False)
        if chk.returncode != 0:
            ws_lines = chk.stdout.strip().splitlines()
            all_findings.append(f"WARN #{n}: git diff --check reported {len(ws_lines)} whitespace issue(s)")

        # Separate code/docs from binary/asset noise
        code_files = []
        asset_files = []
        doc_files = []
        for add, rem, path in rows:
            ext = Path(path).suffix.lower()
            if ext in BINARY_OR_NOISE_EXTS:
                asset_files.append(path)
            else:
                code_files.append((add, rem, path))
                if path.endswith(".md"):
                    doc_files.append(path)

        code_diff = ""
        if code_files:
            code_diff = git("diff", "-U3", diff_spec, "--", *[f[2] for f in code_files])
        all_findings.extend(static_scan_diff(code_diff, n, p["stats"]["slices"], p["stats"]["sharedFiles"]))

        if p["unresolvedThreads"]:
            for t in p["unresolvedThreads"]:
                all_findings.append(f"BLOCK #{n}: unresolved thread at {t['path']}:{t['line']} ({t['author']}): {t['preview']}")

        diff_file = TRIAGE_DIR / f"pr-{n}.diff"
        diff_file.write_text(code_diff)
        code_line_count = len(code_diff.splitlines())
        total_code_lines += code_line_count

        header = [
            f"=== PR #{n}: {p['title']} ===",
            f"Head: {p['headRefOid'][:10]} | Base: {base[:12]} | Status: {p['status']} | Probes: {', '.join(p['probes']) or 'none'}",
            f"Unique code files ({len(code_files)}, {code_line_count} diff lines) -> {diff_file}",
        ]
        for add, rem, path in code_files:
            header.append(f"  +{add:<4} -{rem:<4} {path}")
        if asset_files:
            header.append(f"Binary/asset files ({len(asset_files)}, omitted from diff): " + ", ".join(asset_files[:8]) + (" ..." if len(asset_files) > 8 else ""))
        packet_parts.append("\n".join(header))

    print("\n\n".join(packet_parts))
    print("\n=== STATIC & HYGIENE CHECKS ===")
    if all_findings:
        for f in all_findings[:30]:
            print("  " + f)
        if len(all_findings) > 30:
            print(f"  ... ({len(all_findings) - 30} more)")
    else:
        print("  PASS: 0 static/hygiene issues detected.")

    if args.inline or total_code_lines <= args.max_inline:
        print("\n=== DEDUPLICATED CODE DIFF ===")
        for n in req_nums:
            diff_file = TRIAGE_DIR / f"pr-{n}.diff"
            txt = diff_file.read_text()
            if txt.strip():
                print(f"--- PR #{n} ---")
                print(txt)
    else:
        print(f"\nDiff total is {total_code_lines} lines (> --max-inline {args.max_inline}). Read per-PR diffs in {TRIAGE_DIR}/pr-*.diff or re-run with --inline.")
    return 0


def cmd_integrate(args: argparse.Namespace) -> int:
    req_nums = [int(x.lstrip("#")) for x in args.prs]
    if not req_nums:
        print("Usage: pr-ship.sh integrate <PR...>", file=sys.stderr)
        return 2

    # Ensure dirty tree won't be clobbered
    if git("status", "--porcelain").strip():
        print("ERROR: Working tree is dirty. Commit the changes to their branch, then run integrate again.", file=sys.stderr)
        return 2

    owner, repo = get_owner_repo()
    prs = fetch_open_prs_graphql(owner, repo, req_nums)
    by_num = {p["number"]: p for p in prs}
    missing = [n for n in req_nums if n not in by_num]
    if missing:
        print(f"ERROR: PR(s) not open on GitHub: {missing}", file=sys.stderr)
        return 2

    refspecs = ["main:refs/remotes/origin/main"] + [
        f"refs/pull/{n}/head:refs/remotes/origin/pr/{n}" for n in req_nums
    ]
    run(["git", "fetch", "--quiet", "--force", "origin", *refspecs])
    main_sha = git("rev-parse", "origin/main").strip()

    # Topological order so stacked PRs merge cleanly base-first
    parents = detect_stacks(prs, main_sha)
    ordered = topo_sort_prs(req_nums, parents)

    branch = args.branch or f"verify/ship-{'-'.join(str(n) for n in ordered)}"
    run(["git", "switch", "-C", branch, "origin/main"])

    merged_prs = []
    auto_probes: list[str] = []
    perf_required = False
    docs_only = True

    for n in ordered:
        p = by_num[n]
        head_ref = f"origin/pr/{n}"
        head_sha = git("rev-parse", head_ref).strip()
        if head_sha != p["headRefOid"]:
            print(f"ERROR: PR #{n} head moved during fetch ({p['headRefOid'][:8]} vs {head_sha[:8]}). Re-triage.", file=sys.stderr)
            return 1

        prev_head = git("rev-parse", "HEAD").strip()
        msg = f"Merge #{n}: {p['title']}"
        res = run(["git", "merge", "--no-ff", "-m", msg, head_ref], check=False)
        if res.returncode != 0:
            conf_files = git("diff", "--name-only", "--diff-filter=U").splitlines()
            print(f"CONFLICT while merging PR #{n} ({p['title']}) on branch {branch}:")
            for cf in conf_files:
                # Print exact conflict marker line numbers so LLM reads only those lines
                cpath = REPO_ROOT / cf
                ranges = []
                if cpath.is_file():
                    start = None
                    for idx, l in enumerate(cpath.read_text(errors="replace").splitlines(), 1):
                        if l.startswith("<<<<<<<"):
                            start = idx
                        elif l.startswith(">>>>>>>") and start is not None:
                            ranges.append(f"L{start}-L{idx}")
                            start = None
                print(f"  {cf}  {', '.join(ranges) if ranges else '(binary/delete-modify)'}")
            # Save partial state so verify/publish knows what was intended
            _save_state(branch, main_sha, ordered, by_num, auto_probes, perf_required, docs_only, verified_sha=None)
            print("Resolve conflicts, run `git add <files> && git commit --no-edit`, then re-run remaining PRs or `./Tools/pr-ship.sh verify`.")
            return 3

        # Compute exact net delta introduced by this merge on top of prev_head.
        rows = diff_numstat(prev_head, "HEAD", three_dot=False)
        stats = classify_files(rows)
        probes = discover_probes_for_ref(prev_head, "HEAD", stats["slices"])
        for prb in probes:
            if prb not in auto_probes:
                auto_probes.append(prb)
        if stats["runtimeChanged"]:
            perf_required = True
        if not stats["docsOnly"]:
            docs_only = False

        merged_prs.append({"number": n, "headSha": head_sha, "title": p["title"], "probes": probes})

    head_after = git("rev-parse", "HEAD").strip()
    _save_state(branch, main_sha, ordered, by_num, auto_probes, perf_required, docs_only, verified_sha=None)

    print(f"INTEGRATED {len(ordered)} PR(s) onto {branch} @ {head_after[:8]} (base origin/main {main_sha[:8]})")
    for mp in merged_prs:
        print(f"  #{mp['number']} ({mp['headSha'][:8]}): {mp['title']}")
    print(f"Auto-discovered probes: {', '.join(auto_probes) if auto_probes else 'none (core suite only)'}")
    print(f"Gate: {'docs-only' if docs_only else ('full + perf-check' if perf_required else 'full (no perf needed)')}")
    print("Next: ./Tools/pr-ship.sh verify")
    return 0


def _save_state(
    branch: str,
    base_sha: str,
    ordered: list[int],
    by_num: dict[int, dict[str, Any]],
    auto_probes: list[str],
    perf_required: bool,
    docs_only: bool,
    verified_sha: str | None,
) -> None:
    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    state = {
        "branch": branch,
        "baseSha": base_sha,
        "prs": [
            {
                "number": n,
                "headSha": by_num[n]["headRefOid"],
                "title": by_num[n]["title"],
            }
            for n in ordered
        ],
        "autoProbes": auto_probes,
        "perfRequired": perf_required,
        "docsOnly": docs_only,
        "verifiedSha": verified_sha,
        "verifySummary": None,
    }
    STATE_PATH.write_text(json.dumps(state, indent=2) + "\n")


def cmd_doc_check(args: argparse.Namespace) -> int:
    base = args.base or "origin/main"
    chk = run(["git", "diff", "--check", f"{base}...HEAD"], check=False)
    dirty_chk = run(["git", "diff", "--check"], check=False)
    changed = sorted(set(
        git("diff", "--name-only", f"{base}...HEAD").splitlines()
        + git("diff", "--name-only").splitlines()
    ))
    md_files = [f for f in changed if f.endswith(".md")]
    link_errors = check_markdown_links(md_files)
    ok = chk.returncode == 0 and dirty_chk.returncode == 0 and not link_errors
    if ok:
        print(f"PASS  doc-check ({len(md_files)} markdown file(s), 0 broken links/anchors, git diff --check clean)")
        return 0
    if chk.returncode != 0:
        print("FAIL  git diff --check (committed):")
        print(chk.stdout.strip())
    if dirty_chk.returncode != 0:
        print("FAIL  git diff --check (working tree):")
        print(dirty_chk.stdout.strip())
    for err in link_errors:
        print(f"FAIL  {err}")
    return 1


def cmd_verify(args: argparse.Namespace) -> int:
    state = json.loads(STATE_PATH.read_text()) if STATE_PATH.is_file() else None
    head_sha = git("rev-parse", "HEAD").strip()

    # Always run doc-check if any markdown files changed
    base_ref = state["baseSha"] if state else "origin/main"
    changed = sorted(set(
        git("diff", "--name-only", f"{base_ref}...HEAD").splitlines()
        + [l[3:] for l in git("status", "--porcelain").splitlines() if len(l) > 3]
    ))
    md_changed = [f for f in changed if f.endswith(".md")]
    if md_changed:
        rc_doc = cmd_doc_check(argparse.Namespace(base=base_ref))
        if rc_doc != 0:
            return rc_doc

    docs_only = bool(state and state.get("docsOnly")) and not any(
        not f.startswith(DOC_PREFIXES) for f in changed if f
    )
    if docs_only and not args.force_full:
        if state:
            state["verifiedSha"] = head_sha
            state["verifySummary"] = f"docs-only verified ({len(md_changed)} md files)"
            state["perfPassed"] = True
            STATE_PATH.write_text(json.dumps(state, indent=2) + "\n")
        print(f"VERIFY PASSED (docs-only, HEAD {head_sha[:8]})")
        return 0

    cmd = ["./Tools/verify.sh"]
    if args.cold:
        cmd.append("--cold")
    if args.no_build:
        cmd.append("--no-build")
    if args.perf:
        cmd.append("--perf")
    if args.no_perf:
        cmd.append("--no-perf")
    extra_probes = list(state.get("autoProbes", [])) if state else []
    for ep in args.extra_probe or []:
        if ep not in extra_probes:
            extra_probes.append(ep)
    for ep in extra_probes:
        cmd.extend(["--extra-probe", ep])

    proc = subprocess.run(cmd, cwd=REPO_ROOT, text=True)
    if proc.returncode != 0:
        return proc.returncode

    if state:
        state["verifiedSha"] = head_sha
        state["perfPassed"] = not args.no_perf
        state["verifySummary"] = f"verify.sh passed on {head_sha[:8]} (extra probes: {len(extra_probes)})"
        STATE_PATH.write_text(json.dumps(state, indent=2) + "\n")
    return 0


def cmd_publish(args: argparse.Namespace) -> int:
    if git("status", "--porcelain").strip():
        print("ERROR: Working tree has uncommitted changes. Refusing to publish.", file=sys.stderr)
        return 1
    if not STATE_PATH.is_file():
        print("ERROR: No build/pr-ship-state.json found. Run integrate + verify first.", file=sys.stderr)
        return 1
    state = json.loads(STATE_PATH.read_text())
    head_sha = git("rev-parse", "HEAD").strip()
    if state.get("verifiedSha") != head_sha:
        print(
            f"ERROR: HEAD ({head_sha[:8]}) != verifiedSha ({str(state.get('verifiedSha'))[:8]}). Re-run `./Tools/pr-ship.sh verify`.",
            file=sys.stderr,
        )
        return 1
    if state.get("perfRequired") and not state.get("perfPassed"):
        print("ERROR: Runtime/visual files changed and perf-check was skipped. Re-run `./Tools/pr-ship.sh verify` without --no-perf.", file=sys.stderr)
        return 1

    # 1. Confirm origin/main has not moved
    run(["git", "fetch", "--quiet", "origin", "main"])
    remote_main = git("rev-parse", "origin/main").strip()
    if remote_main != state["baseSha"]:
        print(
            f"ERROR: origin/main moved ({state['baseSha'][:8]} -> {remote_main[:8]}). Re-integrate and re-verify before pushing.",
            file=sys.stderr,
        )
        return 1
    if not is_ancestor(remote_main, head_sha):
        print("ERROR: HEAD is not a fast-forward descendant of origin/main.", file=sys.stderr)
        return 1

    # 2. Confirm every PR head SHA still matches what was reviewed & tested
    owner, repo = get_owner_repo()
    pr_nums = [p["number"] for p in state["prs"]]
    live_prs = {p["number"]: p for p in fetch_open_prs_graphql(owner, repo, pr_nums)}
    for p in state["prs"]:
        n = p["number"]
        live = live_prs.get(n)
        if not live:
            print(f"ERROR: PR #{n} is no longer open on GitHub.", file=sys.stderr)
            return 1
        if live["headRefOid"] != p["headSha"]:
            print(
                f"ERROR: PR #{n} head changed since review ({p['headSha'][:8]} -> {live['headRefOid'][:8]}). Restart review!",
                file=sys.stderr,
            )
            return 1

    if args.dry_run:
        print(f"DRY-RUN PASS: ready to fast-forward push {head_sha[:8]} to origin/main ({len(pr_nums)} PRs locked).")
        return 0

    # 3. Normal fast-forward push (NEVER force-push)
    res = run(["git", "push", "origin", f"{head_sha}:refs/heads/main"], check=False)
    if res.returncode != 0:
        print("ERROR: git push failed:\n" + res.stderr, file=sys.stderr)
        return 1

    ls_out = git("ls-remote", "origin", "refs/heads/main").strip()
    remote_after = ls_out.split()[0] if ls_out else ""
    if remote_after != head_sha:
        print(f"ERROR: Post-push verification mismatch: remote={remote_after[:8]} expected={head_sha[:8]}", file=sys.stderr)
        return 1

    print(f"PUBLISHED {head_sha[:8]} to origin/main ({len(pr_nums)} PRs):")
    for p in state["prs"]:
        print(f"  #{p['number']} ({p['headSha'][:8]}): {p['title']}")
    print(f"Verification: {state.get('verifySummary')}")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(prog="pr-ship.sh", description="Fast end-to-end PR shipping CLI")
    sub = parser.add_subparsers(dest="cmd", required=True)

    p_tr = sub.add_parser("triage", help="Batch-triage open PRs")
    p_tr.add_argument("prs", nargs="*", help="Optional PR numbers to filter")

    p_rv = sub.add_parser("review", help="Static checks + deduplicated diff packet")
    p_rv.add_argument("prs", nargs="+", help="PR numbers to review")
    p_rv.add_argument("--inline", action="store_true", help="Always print diff inline")
    p_rv.add_argument("--max-inline", type=int, default=400, help="Auto-inline diff up to N lines (default 400)")

    p_in = sub.add_parser("integrate", help="Topologically merge PRs onto origin/main in clean branch")
    p_in.add_argument("prs", nargs="+", help="PR numbers to integrate")
    p_in.add_argument("--branch", help="Custom verify branch name")

    p_vf = sub.add_parser("verify", help="Verify integrated commit with auto-discovered slice probes")
    p_vf.add_argument("--cold", action="store_true")
    p_vf.add_argument("--no-build", action="store_true")
    p_vf.add_argument("--perf", action="store_true")
    p_vf.add_argument("--no-perf", action="store_true")
    p_vf.add_argument("--force-full", action="store_true")
    p_vf.add_argument("--extra-probe", action="append", default=[])

    p_pb = sub.add_parser("publish", help="Verify SHA locks and fast-forward push to origin/main")
    p_pb.add_argument("--dry-run", action="store_true")

    p_dc = sub.add_parser("doc-check", help="Validate markdown links/anchors and git diff --check")
    p_dc.add_argument("base", nargs="?", default="origin/main")

    args = parser.parse_args()
    dispatch = {
        "triage": cmd_triage,
        "review": cmd_review,
        "integrate": cmd_integrate,
        "verify": cmd_verify,
        "publish": cmd_publish,
        "doc-check": cmd_doc_check,
    }
    return dispatch[args.cmd](args)


if __name__ == "__main__":
    sys.exit(main())
