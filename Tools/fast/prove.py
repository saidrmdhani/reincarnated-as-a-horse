#!/usr/bin/env python3
"""Reintroduces every bug in Tools/fast/regressions.json and proves the fast tier still catches it.

    Tools/fast/prove.py            all regressions, in parallel
    Tools/fast/prove.py 80-        only ids starting with 80-
    Tools/fast/prove.py 130- --unit PineValley/stream-ends
                                  run the named unit and lint for these mutations
    Tools/fast/prove.py --json r   write a report

Each regression is applied to a private copy of Source/ and Tools/ (the checkout is never touched),
then that copy's Tools/check runs. The proof holds when the run fails AND every expected check
(`lint:<rule>` or `unit:<name>`) is among the failures. Each proof uses a private cache primed with the
unmutated tree, so it rebuilds exactly what the mutation touched.
"""
from __future__ import annotations

import argparse
import concurrent.futures as cf
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def snapshot(dest: Path) -> None:
    for top in ("Source", "Tools"):
        shutil.copytree(ROOT / top, dest / top, ignore=shutil.ignore_patterns("__pycache__", "*.jpg", "*.gif", "*.png"))
    (dest / "Content").mkdir()  # The asset lint only needs paths; none of these proofs use it.


def prove(reg: dict, work: Path, units: list[str]) -> dict:
    dest = work / reg["id"]
    snapshot(dest)
    target = dest / reg["file"]
    text = target.read_text()
    if text.count(reg["find"]) != 1:
        return {**reg, "ok": False, "why": f"pattern found {text.count(reg['find'])} times in {reg['file']}; update regressions.json"}
    target.write_text(text.replace(reg["find"], reg["replace"]))
    t0 = time.perf_counter()
    run = subprocess.run([sys.executable, str(dest / "Tools/fast/check.py"), "--json", str(dest / "report.json"), *units],
                         capture_output=True, text=True, cwd=dest, env={**os.environ, "HORSE_CACHE": str(work / "cache")})
    seconds = time.perf_counter() - t0
    report = json.loads((dest / "report.json").read_text())
    failed = {f"unit:{u['unit']}" for u in report["units"] if not u["ok"]}
    failed |= {f"lint:{m.group(1)}" for p in report["lint"] if (m := re.search(r": ([a-z-]+): ", p))}
    missing = [c for c in reg["caught_by"] if c not in failed]
    ok = run.returncode != 0 and not missing
    why = "" if ok else (f"expected {', '.join(missing)} to fail" if missing else "the suite passed with the bug in place")
    first = report.get("first_failure_s")
    if report["lint"]:
        first = 0.0 if first is None else first  # Lint reports before any unit runs.
        first = min(first, seconds) if first else seconds_lint(run.stdout, seconds)
    return {**reg, "ok": ok, "why": why, "seconds": seconds, "first_failure_s": first, "failed": sorted(failed), "output": run.stdout}


def seconds_lint(stdout: str, fallback: float) -> float:
    m = re.search(r"lint .*\((\d+) ms\)", stdout)
    return int(m.group(1)) / 1000 if m else fallback


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("prefix", nargs="?", default="")
    ap.add_argument("--json")
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--unit", action="append", default=[], help="limit each run to this unit or slice (repeatable)")
    args = ap.parse_args()
    regs = [r for r in json.loads((ROOT / "Tools/fast/regressions.json").read_text()) if r["id"].startswith(args.prefix)]
    with tempfile.TemporaryDirectory(prefix="horse-prove-") as tmp:
        # A private cache, primed with the unmutated tree: each proof rebuilds exactly what its bug
        # touches, never reuses an earlier proof's result, and the timings are honest.
        base = subprocess.run([sys.executable, str(ROOT / "Tools/fast/check.py"), *args.unit], capture_output=True, text=True, cwd=ROOT,
                              env={**os.environ, "HORSE_CACHE": str(Path(tmp) / "cache")})
        if base.returncode != 0:
            print("The unmutated tree fails Tools/check; fix that first.\n" + base.stdout[-2000:])
            return 1
        with cf.ThreadPoolExecutor(max_workers=args.jobs) as pool:
            results = list(pool.map(lambda r: prove(r, Path(tmp), args.unit), regs))
    width = max(len(r["id"]) for r in results)
    for r in results:
        caught = ", ".join(c.split(":", 1)[1] for c in r["caught_by"])
        if r["ok"]:
            first = r.get("first_failure_s")
            print(f"CAUGHT  {r['id']:<{width}}  reported {first if first is not None else r['seconds']:5.2f}s, suite done {r['seconds']:5.2f}s"
                  f"  by {caught}  (was: {r['found_by']})")
        else:
            print(f"MISSED  {r['id']:<{width}}  {r.get('why')}")
            for line in r.get("output", "").splitlines()[-15:]:
                print(f"        {line}")
    missed = [r for r in results if not r["ok"]]
    print(f"{'PASS' if not missed else 'FAIL'}  {len(results) - len(missed)}/{len(results)} reintroduced bugs caught")
    if args.json:
        Path(args.json).write_text(json.dumps([{k: v for k, v in r.items() if k != "output"} for r in results], indent=1))
    return 1 if missed else 0


if __name__ == "__main__":
    sys.exit(main())
