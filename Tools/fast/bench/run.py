#!/usr/bin/env python3
"""Benchmarks the fast tier on this machine. Every scenario runs in a throwaway git worktree with
its own result cache, so the numbers never borrow from earlier runs and the checkout is untouched.

    Tools/fast/bench/run.py [--json build/bench.json] [--repeat 5]

Scenarios
  rule      change a gameplay rule (gallop 772 -> 200, a broken rule; 772 -> 780, a harmless one) and
            time Tools/check to its verdict, with the rest of the suite already proven
  noop      nothing changed: Tools/check and the Unreal plan
  cold      the whole native suite with no stored results (ccache warm), and with ccache off
  legacy    every slice's own Tools/<Slice>/build.sh, one after another (the pre-existing native route)
  merge     20 PRs, each touching a different file, each checked on its own; then all 20 merged.
            Counts the native units and Unreal checks the merge must rerun.
"""
from __future__ import annotations

import argparse
import json
import os
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]


def sh(cmd, cwd, env=None, check=False):
    return subprocess.run(cmd, cwd=cwd, env={**os.environ, **(env or {})}, capture_output=True, text=True, check=check)


def timed(cmd, cwd, env=None):
    t0 = time.perf_counter()
    r = sh(cmd, cwd, env)
    return time.perf_counter() - t0, r


def check_report(wt: Path, env: dict, *args: str) -> tuple[float, dict, int]:
    report = wt / "build" / "bench-report.json"
    report.parent.mkdir(parents=True, exist_ok=True)
    secs, r = timed([sys.executable, "Tools/fast/check.py", "--json", str(report), *args], wt, env)
    return secs, json.loads(report.read_text()), r.returncode


def edit(path: Path, find: str, replace: str) -> str:
    text = path.read_text()
    assert text.count(find) == 1, f"{find!r} in {path}"
    path.write_text(text.replace(find, replace))
    return text


# Twenty independent changes, one per PR, spread over slices the way real work lands: pure rules,
# generators, probe routes and tests, a few of which share a dependent (BiomeRecipes uses the covers).
MERGE_FILES = [
    "Source/HorseGame/Features/DateGrove/Dates.h", "Source/HorseGame/Features/DateGrove/BellyDance.h",
    "Source/HorseGame/Features/MeadowCover/MeadowCover.h", "Source/HorseGame/Features/RockCover/RockCover.h",
    "Source/HorseGame/Features/WoodlandCover/WoodlandCover.h", "Source/HorseGame/Features/MeadowVista/Vista.h",
    "Source/HorseGame/Features/Planet/Sphere.h", "Source/HorseGame/Features/GroundStreaming/Course.h",
    "Source/HorseGame/Features/BiomeRecipes/BiomeProbeRoute.h", "Source/HorseGame/Features/PineValley/ValleyLayout.h",
    "Source/HorseGame/Features/SpinJump/SpinJump.cpp", "Source/HorseGame/Features/HorseStyles/HorseStyles.cpp",
    "Source/HorseGame/Features/TrailMenu/TrailMenu.cpp", "Source/HorseGame/Features/RailFixture/RailFixture.cpp",
    "Source/HorseGame/Features/RideNaqeeb/RideNaqeeb.cpp", "Tools/GenerationField/tests.cpp",
    "Tools/PlanetGround/tests.cpp", "Tools/MeadowReview/tests.cpp", "Tools/Planet/tests.cpp",
    "Source/HorseGame/Features/MeadowReview/MeadowReviewFeature.cpp",
]


# The same work without the five files in slices that run in every session (SpinJump, HorseStyles,
# TrailMenu, RideNaqeeb, PineValley): those changes soundly require every gate probe again.
OPT_IN_FILES = [f for f in MERGE_FILES if not any(s in f for s in ("SpinJump", "HorseStyles", "TrailMenu", "RideNaqeeb", "PineValley"))]


def touch(wt: Path, rel: str, k: int) -> None:
    p = wt / rel
    p.write_text(p.read_text() + f"\n// bench PR {k}\n")


def plan_keys(wt: Path) -> dict:
    out = wt / "build" / "bench-plan.json"
    sh([sys.executable, "Tools/fast/plan.py", "--base", "HEAD", "--json", str(out)], wt, check=True)
    return json.loads(out.read_text())


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--json")
    ap.add_argument("--repeat", type=int, default=5)
    ap.add_argument("--only", nargs="*")
    args = ap.parse_args()
    results: dict = {"machine": {"cpus": os.cpu_count(), "uname": " ".join(os.uname())}}
    head = sh(["git", "rev-parse", "HEAD"], ROOT).stdout.strip()
    tmp = Path(tempfile.mkdtemp(prefix="horse-bench-"))
    wt = tmp / "wt"
    sh(["git", "worktree", "add", "--detach", str(wt), head], ROOT, check=True)
    for d in ("Source", "Tools"):  # Benchmark the working tree, including uncommitted changes.
        shutil.rmtree(wt / d)
        shutil.copytree(ROOT / d, wt / d, ignore=shutil.ignore_patterns("__pycache__"))
    sh(["git", "add", "-A"], wt, check=True)
    sh(["git", "-c", "user.name=bench", "-c", "user.email=bench@localhost", "commit", "-qm", "bench base", "--allow-empty"], wt)
    env = {"HORSE_CACHE": str(tmp / "cache")}
    want = lambda name: not args.only or name in args.only
    try:
        if want("cold"):
            secs, rep, _ = check_report(wt, {**env, "HORSE_CACHE": str(tmp / "cold1")})
            secs2, _, _ = check_report(wt, {**env, "HORSE_CACHE": str(tmp / "cold2"), "HORSE_NO_CCACHE": "1"})
            results["cold"] = {"seconds_ccache_warm": round(secs, 2), "seconds_no_ccache": round(secs2, 2), "units": len(rep["units"])}
            print(f"cold     whole native suite, {len(rep['units'])} units: {secs:.2f}s (ccache warm), {secs2:.2f}s (no ccache)")
        # Prime the bench cache with the unchanged tree.
        check_report(wt, env)
        if want("noop"):
            runs = [timed([sys.executable, "Tools/fast/check.py"], wt, env)[0] for _ in range(args.repeat)]
            plan_s = [timed([sys.executable, "Tools/fast/plan.py", "--base", "HEAD"], wt, env)[0] for _ in range(args.repeat)]
            results["noop"] = {"check_median_s": round(statistics.median(runs), 3), "plan_median_s": round(statistics.median(plan_s), 3)}
            print(f"noop     Tools/check {statistics.median(runs):.3f}s, plan {statistics.median(plan_s):.3f}s (median of {args.repeat})")
        if want("rule"):
            rules = wt / "Source/HorseGame/Foundation/HorseGaits.h"
            find = "{153.f, 348.f, 486.67f, 772.f}"
            out = {}
            for label, value, expect in (("broken", "200.f", 1), ("harmless", "780.f", 0)):
                times, verdicts, first = [], [], []
                for i in range(args.repeat):
                    original = edit(rules, find, find.replace("772.f", value))
                    # Unique per repeat so no result from the previous repeat is reused.
                    rules.write_text(rules.read_text() + f"\n// repeat {label} {i}\n")
                    secs, rep, code = check_report(wt, env)
                    rules.write_text(original)
                    times.append(secs)
                    verdicts.append(code)
                    if rep.get("first_failure_s") is not None:
                        first.append(rep["first_failure_s"])
                    failed = sorted(u["unit"] for u in rep["units"] if not u["ok"])
                out[label] = {"median_s": round(statistics.median(times), 3), "min_s": round(min(times), 3), "max_s": round(max(times), 3),
                              "verdict_correct": all((c != 0) == bool(expect) for c in verdicts), "failed_units": failed,
                              "units_rerun": sum(1 for u in rep["units"] if not u["cached"]),
                              "first_failure_median_s": round(statistics.median(first), 3) if first else None}
                print(f"rule     gallop -> {value:<6} {statistics.median(times):.2f}s median ({min(times):.2f}-{max(times):.2f}), "
                      f"{'FAIL as expected' if expect else 'PASS as expected'}: {out[label]['verdict_correct']}, "
                      f"{out[label]['units_rerun']} unit(s) rebuilt"
                      + (f", first failure reported after {statistics.median(first):.2f}s" if first else ""))
            results["rule"] = out
        if want("legacy"):
            t0 = time.perf_counter()
            ok = 0
            scripts = sorted((wt / "Tools").glob("*/build.sh"))
            for s in scripts:
                ok += sh(["bash", str(s)], wt, {"HORSE_NO_CCACHE": "1"}).returncode == 0
            secs = time.perf_counter() - t0
            results["legacy"] = {"seconds": round(secs, 2), "scripts": len(scripts), "passed": ok}
            print(f"legacy   {len(scripts)} Tools/*/build.sh run one after another: {secs:.2f}s ({ok} passed)")
        for scenario, files in (("merge", MERGE_FILES), ("merge-optin", OPT_IN_FILES)):
          if want(scenario):
              base_plan_ids = None
              pr_native_secs, pr_native_runs, proven_keys = [], [], set()
              for k, rel in enumerate(files):
                  original = (wt / rel).read_text()
                  touch(wt, rel, k)
                  secs, rep, code = check_report(wt, env)
                  plan = plan_keys(wt)
                  proven_keys |= {c["key"] for c in plan["checks"]}
                  pr_native_secs.append(secs)
                  pr_native_runs.append(sum(1 for u in rep["units"] if not u["cached"]))
                  pr_ue = len(plan["checks"])
                  (wt / rel).write_text(original)
                  print(f"{scenario:<8} PR {k + 1:2d} {rel.split('/')[-1]:<24} native {secs:5.2f}s ({pr_native_runs[-1]} unit(s) run), "
                        f"Unreal checks {pr_ue}")
              for k, rel in enumerate(files):
                  touch(wt, rel, k)
              secs, rep, code = check_report(wt, env)
              plan = plan_keys(wt)
              ue_total = len(plan["checks"])
              ue_new = [c["id"] for c in plan["checks"] if c["key"] not in proven_keys]
              native_new = [u["unit"] for u in rep["units"] if not u["cached"]]
              results[scenario] = {
                  "prs": len(files),
                  "pr_native_seconds_median": round(statistics.median(pr_native_secs), 2),
                  "pr_native_seconds_total": round(sum(pr_native_secs), 2),
                  "merge_native_seconds": round(secs, 2), "merge_native_units_rerun": native_new,
                  "merge_ue_checks_needed": ue_total, "merge_ue_checks_rerun": ue_new,
              }
              print(f"{scenario:<8} all {len(files)} merged: native {secs:.2f}s, {len(native_new)} unit(s) rerun {native_new}; "
                    f"Unreal {len(ue_new)} of {ue_total} checks rerun {ue_new}")
    finally:
        sh(["git", "worktree", "remove", "--force", str(wt)], ROOT)
        shutil.rmtree(tmp, ignore_errors=True)
    if args.json:
        Path(args.json).write_text(json.dumps(results, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
