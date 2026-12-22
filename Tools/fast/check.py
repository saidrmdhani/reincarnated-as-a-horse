#!/usr/bin/env python3
"""Native gameplay checks in seconds, without Unreal.

    Tools/check                      lint, then every native test unit (unchanged units are reused)
    Tools/check Foundation RockCover only these units (a unit is Tools/<Slice>/tests.cpp or *.test.cpp)
    Tools/check --fuzz 20            20x the property cases under a fresh seed
    Tools/check --seed 7             another run seed; HORSE_CASE=<hex> reruns one failing case
    Tools/check --list               units and the files each depends on
    Tools/check --no-cache           rerun everything

A unit's result is stored under a key made of its compiler, flags, seed and the content of every
file it includes (found by scanning #include "..." lines, so no compile is needed to know them).
The key is content-addressed: worktrees, branches and agents share results in ~/.cache/horse-fast,
so a merge whose units' inputs are unchanged reruns nothing.

Units that print `digest <hex>` lines are also built a second way (GCC, -O0, no FMA contraction)
and must print the same digests, which catches generation code that rounds differently per
compiler, optimiser or FMA use.
"""
from __future__ import annotations

import argparse
import concurrent.futures as cf
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))
import lint  # noqa: E402

CACHE = Path(os.environ.get("HORSE_CACHE", Path.home() / ".cache" / "horse-fast"))
BUILD = ROOT / "build" / "fast"
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.M)
SCHEMA = "3"
SHARDS = 8  # Processes per horsetest unit. Fixed, so results are comparable across machines.

COMMON = ["-std=c++20", "-g0", "-Wall", "-Wextra", "-Wshadow", "-Wno-unused-function", "-Wno-unused-parameter",
          "-Wno-sign-compare", "-Wno-missing-field-initializers"]
# Primary build: clang with optimisation and the floating-point semantics UBT uses for the game
# (FPSemanticsMode.Precise adds -ffp-contract=off).
PRIMARY = {"name": "clang", "cxx": ["clang++"], "flags": COMMON + ["-O1", "-ffp-contract=off"]}
# Cross-check build for digests: another compiler, no optimisation, no contraction.
CROSS = {"name": "gcc-O0", "cxx": ["g++"], "flags": COMMON + ["-O0", "-ffp-contract=off"]}


def rel(p: Path) -> str:
    return str(p.relative_to(ROOT))


class Hasher:
    """Content hashes memoised by (mtime, size, inode), persisted between runs."""

    def __init__(self) -> None:
        self.path = BUILD / "hashes.json"
        try:
            self.memo = json.loads(self.path.read_text())
        except (OSError, ValueError):
            self.memo = {}
        self.dirty = False

    def __call__(self, p: Path) -> str:
        st = p.stat()
        stamp = [st.st_mtime_ns, st.st_size, st.st_ino]
        key = str(p)
        hit = self.memo.get(key)
        if hit and hit[0] == stamp:
            return hit[1]
        digest = hashlib.sha1(p.read_bytes()).hexdigest()
        self.memo[key] = [stamp, digest]
        self.dirty = True
        return digest

    def save(self) -> None:
        if self.dirty:
            BUILD.mkdir(parents=True, exist_ok=True)
            tmp = self.path.with_suffix(".tmp")
            tmp.write_text(json.dumps(self.memo))
            tmp.replace(self.path)


class Unit:
    def __init__(self, source: Path):
        self.source = source
        self.is_script = source.suffix == ".py"
        slice_name = source.parent.name
        self.slice = slice_name
        self.name = slice_name if source.name == "tests.cpp" else f"{slice_name}/{source.stem.removesuffix('.test')}"
        feature = ROOT / "Source/HorseGame/Features" / slice_name
        foundation = ROOT / "Source/HorseGame" / slice_name
        self.include_dirs = [ROOT / "Source/HorseGame", ROOT / "Tools/fast"]
        for d in (feature, foundation):
            if d.is_dir():
                self.include_dirs.append(d)
        # A slice that already builds natively names its extra include folders in its build.sh.
        build = source.parent / "build.sh"
        if build.is_file():
            for flag in re.findall(r'(?<![\w-])-I(Source/[\w/.-]+)', build.read_text()):
                d = ROOT / flag
                if d.is_dir() and d not in self.include_dirs:
                    self.include_dirs.append(d)
        self.deps: list[Path] = []
        self.sharded = False

    def scan(self) -> None:
        seen: dict[Path, None] = {}
        stack = [self.source]
        while stack:
            f = stack.pop()
            if f in seen:
                continue
            seen[f] = None
            try:
                text = f.read_text(errors="replace")
            except OSError:
                continue
            for inc in INCLUDE_RE.findall(text):
                for base in [f.parent, *self.include_dirs]:
                    cand = (base / inc).resolve()
                    if cand.is_file():
                        stack.append(cand)
                        break
        self.deps = sorted(seen)
        self.sharded = any(d.name == "horsetest.h" for d in self.deps)

    def key(self, hasher: Hasher, config: dict, env: dict, toolid: str) -> str:
        h = hashlib.sha256()
        h.update(f"{SCHEMA}|{toolid}|{' '.join(config['flags'])}|{json.dumps(env, sort_keys=True)}".encode())
        for d in self.deps:
            h.update(f"|{rel(d)}:{hasher(d)}".encode())
        return h.hexdigest()[:32]


def discover() -> list[Unit]:
    units = [Unit(p) for p in sorted(ROOT.glob("Tools/*/tests.cpp"))]
    units += [Unit(p) for p in sorted(ROOT.glob("Tools/*/*.test.cpp"))]
    units += [Unit(p) for p in sorted(ROOT.glob("Tools/*/*.test.py"))]
    return units


def tool_identity(config: dict) -> str:
    exe = shutil.which(config["cxx"][0])
    if not exe:
        return "missing"
    st = os.stat(exe)
    memo = BUILD / f"toolid-{config['name']}.json"
    try:
        cached = json.loads(memo.read_text())
        if cached["stamp"] == [st.st_mtime_ns, st.st_size]:
            return cached["id"]
    except (OSError, ValueError, KeyError):
        pass
    out = subprocess.run([exe, "--version"], capture_output=True, text=True).stdout.splitlines()[0]
    BUILD.mkdir(parents=True, exist_ok=True)
    memo.write_text(json.dumps({"stamp": [st.st_mtime_ns, st.st_size], "id": out}))
    return out


def compile_and_run(unit: Unit, config: dict, env: dict, timeout: float) -> dict:
    out_dir = BUILD / config["name"]
    out_dir.mkdir(parents=True, exist_ok=True)
    binary = out_dir / unit.name.replace("/", "--")
    cxx = list(config["cxx"])
    if shutil.which("ccache") and not os.environ.get("HORSE_NO_CCACHE"):
        cxx = ["ccache", *cxx]
    cmd = [*cxx, *config["flags"], *[f"-I{d}" for d in unit.include_dirs], str(unit.source), "-o", str(binary)]
    t0 = time.perf_counter()
    comp = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT)
    t1 = time.perf_counter()
    if comp.returncode != 0:
        return {"ok": False, "stage": "compile", "output": comp.stdout + comp.stderr, "compile_s": t1 - t0, "run_s": 0}
    shards = SHARDS if unit.sharded and "HORSE_CASE" not in env else 1
    procs = []
    for k in range(shards):
        run_env = {**os.environ, **env, "HORSE_UNIT": unit.name, "HORSE_SHARD": f"{k}/{shards}"}
        procs.append(subprocess.Popen([str(binary)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, cwd=ROOT,
                                      env=run_env))
    outputs, code = [], 0
    deadline = time.monotonic() + timeout
    for p in procs:
        try:
            out, _ = p.communicate(timeout=max(1, deadline - time.monotonic()))
            outputs.append(out)
            code = code or p.returncode
        except subprocess.TimeoutExpired:
            p.kill()
            outputs.append((p.communicate()[0] or "") + f"\nTIMEOUT after {timeout}s")
            code = 124
    output = "\n".join(outputs)
    t2 = time.perf_counter()
    return {"ok": code == 0, "stage": "run", "output": output, "compile_s": t1 - t0, "run_s": t2 - t1,
            "digests": re.findall(r"^digest\s+([0-9a-fA-F]+)", output, re.M)}


def run_unit(unit: Unit, hasher_keys: dict, env: dict, use_cache: bool, timeout: float) -> dict:
    if unit.is_script:
        # Run the Python properties directly so imported generator changes are always observed.
        start = time.perf_counter()
        try:
            run = subprocess.run([sys.executable, str(unit.source)], capture_output=True, text=True,
                                 cwd=ROOT, env={**os.environ, **env}, timeout=timeout)
            ok, output = run.returncode == 0, run.stdout + run.stderr
        except subprocess.TimeoutExpired:
            ok, output = False, f"TIMEOUT after {timeout}s"
        result = {"ok": ok, "stage": "run", "output": output, "compile_s": 0, "run_s": time.perf_counter() - start}
        return {"unit": unit.name, "ok": ok, "cached": False, "primary": result}

    results = {}
    for cfg in (PRIMARY, CROSS):
        key = hasher_keys[(unit.name, cfg["name"])]
        cached = CACHE / "results" / f"{key}.json"
        if use_cache and cached.is_file():
            res = json.loads(cached.read_text())
            res["cached"] = True
        else:
            if cfg is CROSS and not results[PRIMARY["name"]].get("digests"):
                break  # Only digest-printing units need the cross-check build.
            res = compile_and_run(unit, cfg, env, timeout)
            res["cached"] = False
            if res["ok"] or res["stage"] == "run":
                cached.parent.mkdir(parents=True, exist_ok=True)
                tmp = cached.with_suffix(f".{os.getpid()}.tmp")
                tmp.write_text(json.dumps({k: v for k, v in res.items() if k != "cached"}))
                tmp.replace(cached)
        results[cfg["name"]] = res
        if cfg is PRIMARY and (not res["ok"] or not res.get("digests")):
            break
    primary = results[PRIMARY["name"]]
    verdict = {"unit": unit.name, "ok": primary["ok"], "cached": primary["cached"], "primary": primary}
    cross = results.get(CROSS["name"])
    if cross is not None:
        verdict["cross"] = cross
        verdict["cached"] = verdict["cached"] and cross["cached"]
        if not cross["ok"]:
            verdict["ok"] = False
            verdict["why"] = f"{CROSS['name']} build failed"
        elif cross.get("digests") != primary.get("digests"):
            verdict["ok"] = False
            verdict["why"] = (f"digests differ between {PRIMARY['name']} and {CROSS['name']} builds: "
                              f"{primary.get('digests')} vs {cross.get('digests')}")
    return verdict


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("units", nargs="*", help="unit names or slice names (default: all)")
    ap.add_argument("--seed", type=int, default=int(os.environ.get("HORSE_SEED", "1")))
    ap.add_argument("--fuzz", type=int, default=0, help="multiply property cases and pick a fresh seed")
    ap.add_argument("--no-cache", action="store_true")
    ap.add_argument("--no-lint", action="store_true")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    ap.add_argument("--timeout", type=float, default=120)
    ap.add_argument("--json", help="write a machine-readable report here")
    args = ap.parse_args()

    t_start = time.perf_counter()
    if args.fuzz:
        if "HORSE_SEED" not in os.environ and args.seed == 1:
            args.seed = int.from_bytes(os.urandom(4), "little")
    env = {"HORSE_SEED": str(args.seed), "HORSE_CASES": str(max(1, args.fuzz or 1))}
    if os.environ.get("HORSE_CASE"):
        env["HORSE_CASE"] = os.environ["HORSE_CASE"]

    ok = True
    report: dict = {"seed": args.seed, "units": [], "lint": []}
    if not args.no_lint:
        t0 = time.perf_counter()
        problems, files = lint.run(ROOT)
        t1 = time.perf_counter()
        report["lint"] = problems
        status = "PASS" if not problems else "FAIL"
        print(f"{status}  lint            {len(lint.RULE_NAMES)} rules over {files} files ({(t1 - t0) * 1000:.0f} ms)")
        for p in problems:
            print(f"      {p}")
        ok &= not problems

    units = discover()
    if args.units:
        wanted = set(args.units)
        units = [u for u in units if u.name in wanted or u.slice in wanted]
        missing = wanted - {u.name for u in units} - {u.slice for u in units}
        if missing:
            print(f"No such unit: {', '.join(sorted(missing))}")
            return 2
    hasher = Hasher()
    keys = {}
    for u in units:
        if u.is_script:
            u.deps = [u.source]
            continue
        u.scan()
        for cfg in (PRIMARY, CROSS):
            keys[(u.name, cfg["name"])] = u.key(hasher, cfg, env, tool_identity(cfg))
    hasher.save()

    if args.list:
        for u in units:
            print(f"{u.name}: {', '.join(rel(d) for d in u.deps)}")
        return 0

    width = max((len(u.name) for u in units), default=10)
    with cf.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        futures = {pool.submit(run_unit, u, keys, env, not args.no_cache, args.timeout): u for u in units}
        verdicts = []
        first_failure = None
        for f in cf.as_completed(futures):
            v = f.result()
            v["done_at"] = time.perf_counter() - t_start
            verdicts.append(v)
            # Report a failure the moment it is known; the slower dependents keep running.
            if not v["ok"] and first_failure is None:
                first_failure = v["done_at"]
                print(f"FAIL  {v['unit']} after {first_failure:.2f}s; details below once the other units finish", flush=True)
    verdicts.sort(key=lambda v: v["unit"])
    report["first_failure_s"] = first_failure
    ran = 0
    for v in verdicts:
        p = v["primary"]
        if v["cached"]:
            how = "reused"
        else:
            ran += 1
            how = f"built {p['compile_s']:.2f}s ran {p['run_s']:.2f}s"
            if "cross" in v and not v["cross"]["cached"]:
                how += f" +{CROSS['name']} {v['cross']['compile_s'] + v['cross']['run_s']:.2f}s"
        if "cross" in v and v["ok"]:
            how += f", {len(p['digests'])} digest(s) agree across compilers"
        print(f"{'PASS' if v['ok'] else 'FAIL'}  {v['unit']:<{width}}  {how}")
        if not v["ok"]:
            ok = False
            if v.get("why"):
                print(f"      {v['why']}")
            out = p["output"] if not p["ok"] else v.get("cross", p)["output"]
            lines = [l for l in out.splitlines() if l.strip()]
            for line in lines[-25:]:
                print(f"      {line}")
            if p["stage"] == "run" and "reproduce:" not in out:
                print(f"      reproduce: HORSE_SEED={args.seed} Tools/check {v['unit']}")
        report["units"].append({**{k: v[k] for k in ("unit", "ok", "cached")}, "done_at": round(v["done_at"], 3)})
    elapsed = time.perf_counter() - t_start
    print(f"{'PASS' if ok else 'FAIL'}  {len(verdicts)} units ({len(verdicts) - ran} reused, {ran} run), seed {args.seed}, "
          f"{elapsed:.2f}s")
    if args.json:
        report["ok"], report["seconds"] = ok, elapsed
        Path(args.json).write_text(json.dumps(report, indent=1))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
