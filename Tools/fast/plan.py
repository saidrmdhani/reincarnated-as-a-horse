#!/usr/bin/env python3
"""Works out the smallest sound set of Unreal checks a change needs, and which results it can reuse.

    Tools/fast/plan.py                    against origin/main, human summary
    Tools/fast/plan.py --base HEAD~3      against another base
    Tools/fast/plan.py --json plan.json   machine-readable plan (Tools/verify.sh reads this)
    Tools/fast/plan.py --explain          also say why each check was chosen

How a change maps to checks
  docs, art references, *.md            nothing
  Tools/<Slice>/ native tests, slice.json   native tier only (Tools/check)
  Source/...                            Unreal build, then the automation tests and probes of every
                                        slice whose code includes the changed file (transitively)
  a slice that is enabled by default    also every gate probe: its code runs in every session
  Content/Features/<Slice>              that slice's probes and perf scenarios (no build)
  Config/, *.uproject, Build.cs, Tools/*.sh   everything

Each Unreal check gets a key: a hash of exactly the inputs it can observe (the foundation, every
slice enabled by default, the slices it enables, everything those include, Config and the tools that
run it). A check whose key passed before, in any worktree or branch, is reused. Two PRs that touch
different opt-in slices therefore never invalidate each other's probes, and their merge reruns
nothing that either already proved. The unit-test tier loads every class, so it is keyed on all
runtime inputs and runs once per candidate.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CACHE = Path(os.environ.get("HORSE_CACHE", Path.home() / ".cache" / "horse-fast")) / "ue"
SRC = "Source/HorseGame"
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.M)
DOC_RE = re.compile(r"^(docs/|\.agents/|Art/References/)|\.md$|^AGENTS|^CLAUDE")
# Inputs every Unreal check can observe. The planner's own scripts decide what runs, not how it
# behaves, so editing them reuses results instead of invalidating them all.
GLOBAL_RE = re.compile(r"^(Config/|[^/]+\.uproject$|Source/HorseGame/HorseGame\.Build\.cs$|Source/[^/]+\.Target\.cs$|Plugins/|"
                       r"Tools/(server|test-server|test-unit|perf-check)\.sh$)")
# Each kind of check also depends on the script that runs it, and only that one.
RUNNER = {"unit": "Tools/test-unit.sh", "probe": "Tools/test-server.sh", "perf": "Tools/perf-check.sh"}
RUNNERS = set(RUNNER.values())


def git(*args: str) -> str:
    return subprocess.run(["git", *args], capture_output=True, text=True, cwd=ROOT).stdout


def changed_files(base: str) -> list[str]:
    files = set(git("diff", "--name-only", f"{base}...HEAD").split())
    files |= set(git("diff", "--name-only", "HEAD").split())
    files |= set(git("ls-files", "--others", "--exclude-standard").split())
    return sorted(files)


def slice_of(path: str) -> str | None:
    parts = path.split("/")
    if path.startswith(f"{SRC}/Features/") and len(parts) > 3:
        return parts[3]
    if path.startswith(f"{SRC}/Foundation/") or path.startswith(f"{SRC}/Pasture.") or path == f"{SRC}/HorseGame.cpp":
        return "Foundation"
    if path.startswith("Content/Features/") and len(parts) > 2:
        return parts[2]
    if path.startswith("Tools/") and len(parts) > 2 and parts[1] != "fast":
        return parts[1]
    return None


class Model:
    """The repository's slices, their manifests and the include graph of Source/."""

    def __init__(self) -> None:
        self.manifests = {}
        for p in sorted(ROOT.glob("Tools/*/slice.json")):
            self.manifests[p.parent.name] = json.loads(p.read_text())
        self.sources = sorted(str(p.relative_to(ROOT)) for p in (ROOT / SRC).rglob("*") if p.suffix in (".h", ".cpp"))
        self.includes: dict[str, set[str]] = {}
        for f in self.sources:
            text = (ROOT / f).read_text(errors="replace")
            deps = set()
            for inc in INCLUDE_RE.findall(text):
                for base in (str(Path(f).parent), SRC):
                    cand = os.path.normpath(f"{base}/{inc}")
                    if (ROOT / cand).is_file():
                        deps.add(cand)
                        break
            self.includes[f] = deps
        self.included_by: dict[str, set[str]] = {f: set() for f in self.sources}
        for f, deps in self.includes.items():
            for d in deps:
                self.included_by.setdefault(d, set()).add(f)
        # Feature name -> owning slice, from class names (UFooFeature -> Foo).
        self.feature_slice: dict[str, str] = {}
        self.default_slices: set[str] = set()
        for f in self.sources:
            s = slice_of(f)
            text = (ROOT / f).read_text(errors="replace")
            for name in re.findall(r"\bclass\s+(?:\w+_API\s+)?U(\w+)Feature\b", text):
                self.feature_slice.setdefault(name, s)
            if s and re.search(r"bEnabledByDefault\s*=\s*true", text):
                self.default_slices.add(s)

    def dependents(self, files: list[str]) -> set[str]:
        """Every source file that includes one of `files`, transitively, plus the files themselves."""
        seen, stack = set(), [f for f in files if f in self.included_by or f in self.includes]
        while stack:
            f = stack.pop()
            if f in seen:
                continue
            seen.add(f)
            stack.extend(self.included_by.get(f, ()))
        return seen

    def closure(self, files: set[str]) -> set[str]:
        """Every file the given files include, transitively."""
        seen, stack = set(), list(files)
        while stack:
            f = stack.pop()
            if f in seen:
                continue
            seen.add(f)
            stack.extend(self.includes.get(f, ()))
        return seen

    def slice_files(self, s: str) -> set[str]:
        if s == "Foundation":
            return {f for f in self.sources if slice_of(f) == "Foundation"}
        return {f for f in self.sources if f.startswith(f"{SRC}/Features/{s}/")}

    def probes(self) -> list[dict]:
        out = []
        for s, m in self.manifests.items():
            for p in m.get("probes", []):
                pid = p.get("script") or " ".join(p["features"]) + (f" @{p['map'].split('/')[-1]}" if p.get("map") else "")
                out.append({**p, "slice": s, "id": f"probe:{pid}"})
        return out

    def perfs(self) -> list[dict]:
        out = []
        for s, m in self.manifests.items():
            for p in m.get("perf", []):
                pid = (p.get("map", "Entry").split("/")[-1]) + ":" + ",".join(p["features"])
                out.append({**p, "slice": s, "id": f"perf:{pid}"})
        return out


class Fingerprints:
    """Content hashes of tracked and working-tree files, using git's blob ids where possible."""

    def __init__(self) -> None:
        self.blob: dict[str, str] = {}
        for line in git("ls-files", "-s", "--", "Source", "Config", "Content", "Tools", "*.uproject").splitlines():
            meta, path = line.split("\t", 1)
            self.blob[path] = meta.split()[1]
        dirty = git("diff", "--name-only", "HEAD").split() + git("ls-files", "--others", "--exclude-standard").split()
        for path in dirty:
            p = ROOT / path
            self.blob[path] = hashlib.sha1(p.read_bytes()).hexdigest() if p.is_file() else "deleted"

    def key(self, label: str, paths: set[str]) -> str:
        h = hashlib.sha256(label.encode())
        for p in sorted(paths):
            h.update(f"|{p}:{self.blob.get(p, 'missing')}".encode())
        return h.hexdigest()[:32]

    def under(self, *prefixes: str) -> set[str]:
        return {p for p in self.blob if p.startswith(prefixes)}


def inputs_for(model: Model, fp: Fingerprints, slices: set[str], extra: set[str]) -> set[str]:
    """What a check enabling `slices` can observe: foundation, default slices, those slices, their includes."""
    observed = {"Foundation"} | model.default_slices | slices
    files: set[str] = set()
    for s in observed:
        files |= model.slice_files(s)
    files = model.closure(files)
    globals_ = {p for p in fp.blob if GLOBAL_RE.search(p) and p not in RUNNERS}
    content = fp.under(*(f"Content/Features/{s}/" for s in observed))
    return files | globals_ | content | extra


def make_plan(base: str, explain: bool = False, files: list[str] | None = None) -> dict:
    model, fp = Model(), Fingerprints()
    changed = files if files is not None else changed_files(base)
    why: dict[str, list[str]] = {}

    def because(check: str, reason: str) -> None:
        why.setdefault(check, []).append(reason)

    runtime_changed = [f for f in changed if f.startswith((f"{SRC}/", "Content/", "Config/")) or GLOBAL_RE.search(f)]
    docs_only = all(DOC_RE.search(f) for f in changed)
    everything = any(GLOBAL_RE.search(f) for f in changed)
    affected: set[str] = set()
    if everything:
        affected = set(model.manifests) | {"Foundation"}
        for f in changed:
            if GLOBAL_RE.search(f):
                because("*", f"{f} is shared by every check")
    else:
        source_changes = [f for f in changed if f.startswith(f"{SRC}/")]
        for f in model.dependents(source_changes):
            s = slice_of(f)
            if s:
                affected.add(s)
        for f in changed:
            if f.startswith("Content/Features/"):
                affected.add(slice_of(f))
        if any(s in model.default_slices or s == "Foundation" for s in affected):
            because("gate", "a slice that runs in every session changed: " +
                    ", ".join(sorted(s for s in affected if s in model.default_slices or s == "Foundation")))

    plan: dict = {"base": base, "changed": changed, "docs_only": docs_only, "affected": sorted(affected),
                  "build": any(f.startswith((f"{SRC}/", "Config/")) or f.endswith((".uproject", ".Build.cs", ".Target.cs")) for f in changed),
                  "checks": []}
    native = any(f.startswith((f"{SRC}/", "Tools/")) for f in changed)
    plan["native"] = native

    def add(check: dict, key: str) -> None:
        hit = (CACHE / f"{key}.json").is_file()
        plan["checks"].append({**check, "key": key, "reused": hit, "why": why.get(check["id"], []) + why.get("*", [])})

    if not runtime_changed:
        return plan

    # Unit tests load every class in the module, so they see all runtime inputs.
    all_runtime = fp.under(f"{SRC}/", "Config/", "Content/") | {p for p in fp.blob if GLOBAL_RE.search(p) and p not in RUNNERS}
    all_runtime |= {RUNNER["unit"]}
    prefixes = sorted({"HorseGame" if s == "Foundation" or everything else f"HorseGame.{s}" for s in affected})
    if "HorseGame" in prefixes:
        prefixes = ["HorseGame"]
    if prefixes:
        add({"id": "unit:" + "+".join(prefixes), "kind": "unit", "filter": "+".join(prefixes)}, fp.key("unit:" + "+".join(prefixes), all_runtime))

    gate_needed = everything or any(s in model.default_slices or s == "Foundation" for s in affected)
    for p in model.probes():
        enables = {model.feature_slice.get(f, p["slice"]) for f in p["features"]} | {p["slice"]}
        reason = None
        if everything:
            reason = "global change"
        elif p["slice"] in affected:
            reason = f"{p['slice']} changed"
        elif enables & affected:
            reason = f"enables {', '.join(sorted(enables & affected))}"
        elif gate_needed and p.get("gate"):
            reason = "gate probe for a change that runs in every session"
        if not reason:
            continue
        because(p["id"], reason)
        extra = ({p["script"]} if p.get("script") else set()) | {RUNNER["probe"]}
        extra |= {f"Tools/{p['slice']}/slice.json"}  # its probe list and PASS counts
        add({"id": p["id"], "kind": "probe", "features": p["features"], "script": p.get("script"), "map": p.get("map"),
             "passes": p.get("passes", 1)},
            fp.key(p["id"], inputs_for(model, fp, enables, extra)))

    visual = [f for f in runtime_changed if not re.search(r"(Tests\.cpp|Probe\.(h|cpp))$", f)]
    if visual:
        for p in model.perfs():
            enables = {model.feature_slice.get(f, p["slice"]) for f in p["features"]} | {p["slice"]}
            hit = everything or p["slice"] in affected or bool(enables & affected) or (gate_needed and p["slice"] == "Foundation")
            if not hit:
                continue
            because(p["id"], "runtime or visual change in what it renders")
            add({"id": p["id"], "kind": "perf", "features": p["features"], "map": p.get("map"), "frames": p.get("frames", 6000),
                 "riders": p.get("riders", 2)},
                fp.key(p["id"], inputs_for(model, fp, enables, {RUNNER["perf"]})))
    if not explain:
        for c in plan["checks"]:
            c.pop("why", None)
    return plan


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--base", default=os.environ.get("HORSE_BASE", "origin/main"))
    ap.add_argument("--json")
    ap.add_argument("--explain", action="store_true")
    ap.add_argument("--files", nargs="*", help="plan for these changed paths instead of the git diff (what-if)")
    args = ap.parse_args()
    plan = make_plan(args.base, args.explain, args.files)
    if args.json:
        Path(args.json).write_text(json.dumps(plan, indent=1))
    print(f"{len(plan['changed'])} changed file(s) since {args.base}; affected slices: {', '.join(plan['affected']) or 'none'}")
    print(f"  native tier: {'Tools/check' if plan['native'] else 'nothing to run'}")
    print(f"  Unreal build: {'yes' if plan['build'] else 'no'}")
    todo = [c for c in plan["checks"] if not c["reused"]]
    for c in plan["checks"]:
        print(f"  {'reuse' if c['reused'] else 'run  '} {c['id']}" + (f"  ({'; '.join(c['why'])})" if c.get("why") else ""))
    if not plan["checks"]:
        print("  no Unreal checks needed" + (" (documentation only)" if plan["docs_only"] else ""))
    else:
        print(f"  {len(todo)} to run, {len(plan['checks']) - len(todo)} reused")
    return 0


if __name__ == "__main__":
    sys.exit(main())
