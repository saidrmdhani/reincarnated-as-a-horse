#!/usr/bin/env python3
"""Runs the Unreal checks a plan (Tools/fast/plan.py) still needs, and records what passed.

    Tools/fast/ue_checks.py plan.json [--no-build] [--jobs 3] [--no-perf]

Probes run in parallel on ports the OS hands out, so agents in other worktrees never collide.
Rendered performance runs queue on one machine-wide GPU lock (Tools/perf-check.sh takes it), so a
benchmark never shares the GPU with another agent's benchmark. Every pass is stored under its
check key in ~/.cache/horse-fast/ue, where any checkout with the same inputs reuses it.
"""
from __future__ import annotations

import argparse
import concurrent.futures as cf
import json
import os
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CACHE = Path(os.environ.get("HORSE_CACHE", Path.home() / ".cache" / "horse-fast")) / "ue"


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def run(cmd: list[str], log: Path, env: dict | None = None) -> tuple[int, float]:
    t0 = time.perf_counter()
    with log.open("w") as out:
        code = subprocess.run(cmd, stdout=out, stderr=subprocess.STDOUT, cwd=ROOT, env={**os.environ, **(env or {})}).returncode
    return code, time.perf_counter() - t0


def record(check: dict, log: Path, seconds: float) -> None:
    CACHE.mkdir(parents=True, exist_ok=True)
    head = subprocess.run(["git", "rev-parse", "HEAD"], capture_output=True, text=True, cwd=ROOT).stdout.strip()
    (CACHE / f"{check['key']}.json").write_text(json.dumps(
        {"id": check["id"], "commit": head, "worktree": str(ROOT), "seconds": round(seconds, 1), "log": str(log),
         "at": time.strftime("%Y-%m-%dT%H:%M:%S")}))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("plan")
    ap.add_argument("--no-build", action="store_true")
    ap.add_argument("--no-perf", action="store_true")
    ap.add_argument("--jobs", type=int, default=int(os.environ.get("VERIFY_JOBS", "3")))
    ap.add_argument("--logs", default=None)
    args = ap.parse_args()
    plan = json.loads(Path(args.plan).read_text())
    logs = Path(args.logs or ROOT / "build" / f"ue-checks-{int(time.time())}")
    logs.mkdir(parents=True, exist_ok=True)
    todo = [c for c in plan["checks"] if not c["reused"]]
    for c in plan["checks"]:
        if c["reused"]:
            print(f"REUSE {c['id']}")
    if args.no_perf:
        for c in [c for c in todo if c["kind"] == "perf"]:
            print(f"SKIP  {c['id']} (--no-perf: publication stays blocked until it passes)")
        todo = [c for c in todo if c["kind"] != "perf"]
    if not todo:
        print("Nothing to run in Unreal.")
        return 0

    failed = 0
    if plan["build"] and not args.no_build:
        code, secs = run([str(ROOT / "Tools/server.sh"), "build"], logs / "build.log")
        print(f"{'PASS' if code == 0 else 'FAIL'}  build ({secs:.0f}s)")
        if code:
            print((logs / "build.log").read_text()[-3000:])
            return 1

    for c in [c for c in todo if c["kind"] == "unit"]:
        log = logs / "unit.log"
        code, secs = run([str(ROOT / "Tools/test-unit.sh"), c["filter"]], log)
        summary = log.read_text().strip().splitlines()[-1:] or [""]
        print(f"{'PASS' if code == 0 else 'FAIL'}  {c['id']} ({secs:.0f}s) {summary[0]}")
        if code:
            failed += 1
            print("\n".join(log.read_text().splitlines()[-20:]))
            return 1  # Probes would only repeat the failure.
        record(c, log, secs)

    def probe(c: dict) -> tuple[dict, int, float, Path]:
        log = logs / (c["id"].replace(":", "_").replace("/", "_").replace(" ", "_") + ".log")
        env = {"PORT": str(free_port())}
        if c.get("map"):
            env["MAP"] = c["map"]
        cmd = ["bash", str(ROOT / c["script"])] if c.get("script") else [str(ROOT / "Tools/test-server.sh"), *c["features"]]
        code, secs = run(cmd, log, env)
        return c, code, secs, log

    probes = [c for c in todo if c["kind"] == "probe"]
    with cf.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        for c, code, secs, log in pool.map(probe, probes):
            print(f"{'PASS' if code == 0 else 'FAIL'}  {c['id']} ({secs:.0f}s)")
            if code:
                failed += 1
                print("\n".join("      " + l for l in log.read_text(errors="replace").splitlines()[-15:]))
            else:
                record(c, log, secs)

    inconclusive = 0
    for c in [c for c in todo if c["kind"] == "perf"]:
        log = logs / (c["id"].replace(":", "_").replace("/", "_").replace(",", "-") + ".log")
        env = {"PORT": str(free_port()), "FEATURES": ",".join(c["features"]), "CSV_FRAMES": str(c.get("frames", 6000))}
        if c.get("map"):
            env["MAP"] = c["map"]
        if c.get("riders"):
            env["RIDERS"] = str(c["riders"])
        code, secs = run([str(ROOT / "Tools/perf-check.sh")], log, env)
        verdict = log.read_text(errors="replace").strip().splitlines()[-1:] or [""]
        if code == 2:
            inconclusive += 1
            print(f"WAIT  {c['id']} ({secs:.0f}s) GPU shared with another rendered client; not measured")
        else:
            print(f"{'PASS' if code == 0 else 'FAIL'}  {c['id']} ({secs:.0f}s) {verdict[0]}")
            if code:
                failed += 1
            else:
                record(c, log, secs)
    if failed or inconclusive:
        print(f"{failed} failed, {inconclusive} not measured. Logs: {logs}")
        return 1
    print(f"All {len(todo)} Unreal checks passed. Logs: {logs}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
