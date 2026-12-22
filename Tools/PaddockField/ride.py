#!/usr/bin/env python3
"""Exercise four independent clients in one temporary Paddock session."""
import argparse
import csv
import json
import math
import os
from pathlib import Path
import re
import shlex
import signal
import socket
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
SERVER = ROOT / "Tools/server.sh"
SCENE = "PaddockField,MeadowLight,MeadowBackdrop,RideNaqeeb"
TOYS = "PaddockMouth,PaddockExpression,PaddockToys,PaddockFlop,ActNatural"


THREAD_TIMINGS = ("GameThreadTime", "RenderThreadTime", "GPUTime", "RHIThreadTime")


def read_profile(csv_file):
    """Read captured frames and optional thread times, all in milliseconds."""
    csv.field_size_limit(sys.maxsize)
    with csv_file.open(errors="replace") as log:
        reader = csv.DictReader(log)
        keys = {name.strip(): name for name in (reader.fieldnames or [])}
        if "FrameTime" not in keys:
            raise RuntimeError("CSV has no FrameTime column")
        frames, timings = [], []
        footer_started = footer_complete = False
        for row in reader:
            event = row.get("EVENTS")
            # Unreal CSV may append an exact repeat of the header, followed by a
            # [HasHeaderRowAtEnd] metadata record. Neither is a gameplay frame.
            repeated_header = all(row.get(key) == key for key in reader.fieldnames)
            if not footer_started and repeated_header:
                footer_started = True
                continue
            # The metadata is a key/value list. Its values can occupy any
            # column, including the index used for FrameTime in gameplay rows.
            if event == "[HasHeaderRowAtEnd]" and not footer_complete and (
                    not row.get(keys["FrameTime"]) or (footer_started and row.get(reader.fieldnames[1]) == "1")):
                footer_started = footer_complete = True
                continue
            if footer_started:
                raise RuntimeError(f"unexpected CSV row after footer at line {reader.line_num}")
            value = row.get(keys["FrameTime"])
            try:
                frame = float(value)
            except (TypeError, ValueError):
                raise RuntimeError(f"missing or invalid FrameTime at CSV line {reader.line_num}") from None
            if not math.isfinite(frame) or frame <= 0:
                raise RuntimeError(f"nonpositive or non-finite FrameTime at CSV line {reader.line_num}")
            frames.append(frame)
            sample = {}
            for name in THREAD_TIMINGS:
                value = row.get(keys[name]) if name in keys else None
                try:
                    sample_ms = float(value)
                    if math.isfinite(sample_ms) and sample_ms >= 0:
                        sample[name] = sample_ms
                except (ValueError, TypeError):
                    pass
            timings.append(sample)
        if footer_started and not footer_complete:
            raise RuntimeError("incomplete CSV footer")
    return frames, timings


def profile_statistics(frames, timings):
    """Summarize the slowest contiguous 80 frames and the slowest 1% of frames."""
    if len(frames) < 80 or len(timings) != len(frames):
        raise ValueError("expected at least 80 frames with matching timing samples")
    index = max(range(len(frames) - 79), key=lambda i: sum(frames[i:i + 80]))
    worst = sum(frames[index:index + 80])
    ordered = sorted(frames)
    p99 = ordered[int(.99 * (len(ordered) - 1))]
    # 1% low is the frame rate over the slowest ceil(1%) frames, not 1000/p99.
    slow_count = math.ceil(len(frames) * .01)
    low_fps = 1000 * slow_count / sum(ordered[-slow_count:])
    window = timings[index:index + 80]
    thread_means = {name: sum(row[name] for row in window) / 80
                    for name in THREAD_TIMINGS if all(name in row for row in window)}
    return worst, p99, low_fps, thread_means


def available_port():
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def settings():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--map", default="/Engine/Maps/Entry")
    parser.add_argument("--port", type=int, default=available_port())
    parser.add_argument("--seed", type=int, default=70)
    parser.add_argument("--route", choices=["hill", "flat"], default="hill")
    parser.add_argument("--features", help="comma-separated list, excluding the probe")
    parser.add_argument("--flags", default="", help="extra shared game arguments")
    parser.add_argument("--bare", action="store_true")
    parser.add_argument("--fail-rider", type=int, choices=range(1, 5))
    parser.add_argument("--stress", action="store_true")
    parser.add_argument("--views", action="store_true", help="capture screenshots on an untimed stress ride")
    parser.add_argument("--rejoin-stress", action="store_true")
    parser.add_argument("--lag", type=int, default=0)
    parser.add_argument("--loss", type=int, default=0)
    parser.add_argument("--timeout", type=int, default=180)
    args = parser.parse_args()
    args.stress |= args.rejoin_stress or args.views
    if args.stress and args.fail_rider:
        parser.error("--fail-rider belongs to the four-rider route")
    return args


class Session:
    def __init__(self, args):
        self.args = args
        self.procs = {}
        self.files = {}
        self.text = {}
        (ROOT / "build").mkdir(exist_ok=True)
        self.folder = Path(tempfile.mkdtemp(prefix="paddock-", dir=ROOT / "build"))
        print(self.folder, flush=True)
        self.deadline = time.monotonic() + args.timeout
        features = args.features or (SCENE + "," + TOYS if args.stress else SCENE)
        probe = "PaddockStressProbe" if args.stress else "PaddockRideProbe"
        self.shared = [f"-PastureFeatures={features},{probe}", "-MeadowHour=16",
                       f"-FieldSeed={args.seed}", "-NoAssetRegistryCacheWrite", "-NoVerifyGC",
                       *shlex.split(args.flags)]
        if args.bare:
            self.shared.append("-PaddockBare")
        if args.route == "flat":
            self.shared.append("-PaddockFlat")
        self.env = dict(os.environ, PORT=str(args.port), MAP=args.map, BIND="127.0.0.1")
        revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
        self.note(json.dumps(dict(vars(args), revision=revision, shared=self.shared)))

    def note(self, message):
        print(message, flush=True)
        with (self.folder / "result").open("a") as output:
            print(message, file=output)

    def launch(self, name):
        a = self.args
        cmd = [str(SERVER)]
        if name == "host":
            cmd += ["run"]
        else:
            cmd += ["join", f"127.0.0.1:{a.port}?Name=Rider{name}", "-unattended",
                    "-stdout", "-FullStdOutLogOutput"]
            if name == "1" and a.stress:
                cmd += ["-RenderOffscreen", "-windowed", "-ResX=1920", "-ResY=1080", "-NoVSync",
                        "-ExecCmds=t.MaxFPS 150"]
                if a.views:
                    cmd += ["-PaddockViews"]
                else:
                    cmd += ["-csvStartOnEvent=PaddockLive", "-csvCaptureOnEventFrameCount=3300"]
            else:
                cmd += ["-nullrhi", "-nosound", "-ExecCmds=t.MaxFPS 60"]
            if name == "late":
                cmd += ["-PaddockLate"]
            if name == str(a.fail_rider):
                cmd += ["-PaddockFail"]
            if a.lag or a.loss:
                cmd += [f"-PktLag={a.lag}", f"-PktLoss={a.loss}"]
        path = self.folder / name
        with path.open("wb") as log:
            self.procs[name] = subprocess.Popen(cmd + self.shared, cwd=ROOT, env=self.env,
                                                stdout=log, stderr=subprocess.STDOUT)
        self.files[name] = path.open(errors="replace")
        self.text[name] = ""

    def stop(self, name):
        proc = self.procs.pop(name)
        proc.terminate()
        try:
            proc.wait(timeout=8)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
        self.files[name].close()

    def wait(self, condition, reason):
        while time.monotonic() < self.deadline:
            for name, proc in self.procs.items():
                self.text[name] += self.files[name].read()
                failure = re.search(r"PastureProbe FAIL .*", self.text[name])
                if failure:
                    raise RuntimeError(f"{name}: {failure.group()}")
                if proc.poll() is not None:
                    raise RuntimeError(f"{name} exited {proc.returncode} during {reason}")
            if condition():
                return
            time.sleep(.25)
        raise RuntimeError(f"timeout after {self.args.timeout}s waiting for {reason}")

    def roster(self, names, phase):
        pattern = re.compile(rf"PaddockRide {phase} id=(\d+) roster=([\d,]+) seed=(\d+) ground=(\w+) solids=(\w+)")
        self.wait(lambda: all(pattern.search(self.text[n]) for n in names), phase)
        reports = [pattern.search(self.text[n]).groups() for n in names]
        ids = {r[0] for r in reports}
        layout = reports[0][1:]
        if len(ids) != 4 or set(layout[0].split(",")) != ids or any(r[1:] != layout for r in reports):
            raise RuntimeError(f"inconsistent owners, terrain or cover: {reports}")
        if int(layout[1]) != self.args.seed:
            raise RuntimeError(f"incorrect seed: {layout}")
        self.note(f"{phase}: roster, seed, ground, solids = {layout}")
        return reports

    def run(self):
        a = self.args
        self.launch("host")
        self.wait(lambda: f"listening on port {a.port}" in self.text["host"], "server")
        for name in ("2", "3", "4", "1"):
            self.launch(name)
        if a.stress:
            self.wait(lambda: "PaddockStress begin" in self.text["1"], "stress warmup")
            until = time.monotonic() + (24 if a.views else 35)
            passed = "PastureProbe PASS PaddockStressProbe"
            self.wait(lambda: all(passed in self.text[n] for n in "1234") and
                      time.monotonic() >= until and (a.views or "Writing CSV to file :" in self.text["1"]),
                      "four stress outcomes and a completed CSV")
            if not a.views:
                self.profile()
            if a.rejoin_stress:
                self.stop("4")
                self.launch("late")
                self.wait(lambda: passed in self.text["late"], "late stress client")
            return
        before = self.roster("1234", "moving")
        self.stop("4")
        self.launch("late")
        after = self.roster(["1", "2", "3", "late"], "return")
        if (before[0][2:] != after[0][2:] or before[-1][0] == after[-1][0] or
                [r[0] for r in before[:3]] != [r[0] for r in after[:3]]):
            raise RuntimeError("unexpected roster change or terrain changed on return")

    def profile(self):
        engine = Path(os.getenv("UE_ROOT", Path.home() / ".local/opt/UnrealEngine-5.9.0"))
        path = re.search(r"Writing CSV to file :\s*([^\r\n]+)", self.text["1"])[1].strip()
        csv_file = (engine / "Engine/Binaries/Linux" / path).resolve()
        frames, timings = read_profile(csv_file)
        if sum(frames) < 20000 or len(frames) < 80:
            raise RuntimeError("short gameplay sample")
        worst, p99, low_fps, thread_means = profile_statistics(frames, timings)
        self.note(f"{csv_file} | 1920x1080, default quality, 4 players, {sum(frames)/1000:.2f}s, "
                  f"worst 80 frames {worst:.2f} ms, p99 {p99:.2f} ms, "
                  f"1% low {low_fps:.1f} FPS, max {max(frames):.2f} ms")
        if thread_means:
            report = ", ".join(f"{name} {value:.2f} ms" for name, value in thread_means.items())
            self.note(f"worst 80-frame window thread means: {report}")
        if worst > 1000:
            raise RuntimeError("below 80 FPS")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(143))
    session = Session(settings())
    try:
        session.run()
        session.note("PASS")
    except Exception as exc:
        session.note(f"FAIL: {exc}")
        sys.exit(1)
    finally:
        for label in reversed(list(session.procs)):
            session.stop(label)
