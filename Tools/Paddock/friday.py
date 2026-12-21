#!/usr/bin/env python3
"""Private facilitator notes. Never reads game logs, player identities, audio or chat."""
from datetime import datetime
from pathlib import Path
import subprocess
import time

root = Path(__file__).resolve().parents[2]
folder = root / "build" / "friday"
folder.mkdir(parents=True, exist_ok=True)
path = folder / datetime.now().strftime("%Y%m%d-%H%M%S.md")
revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=root, text=True).strip()
print("Use A–D only. Avoid names, addresses and personal details.")
print("Log distinct causes once. Enter 'end' when the group stops.")
print("Events: laugh, activity, surprise, silent, rescue, sabotage, frustration, excluded, prompt, overtime, note")
setup = input("Settings, latency, previous experience and seed > ")
input("Press Enter when all four have control. ")
start = time.monotonic()
counts = {"activity": 0, "surprise": 0}
first = None
with path.open("x") as log:
    def record(line):
        print(line, file=log, flush=True)
    record(f"# Friday ride\n\nBuild `{revision}` · Paddock · {setup}\n")
    print(path)
    while True:
        entry = input("> ").strip()
        elapsed = int(time.monotonic() - start)
        if entry == "end":
            break
        kind, _, note = entry.partition(" ")
        if not note:
            print("Enter an event and a short observation.")
            continue
        if kind == "laugh" and first is None:
            first = f"{elapsed}s"
        if kind in counts:
            counts[kind] += 1
        record(f"- {elapsed//60:02}:{elapsed%60:02} **{kind}** {note}")
    record(f"\nFirst laugh {first or 'unobserved'}. Elapsed {elapsed}s. "
           f"Activities {counts['activity']}. Surprises {counts['surprise']}.")
    for label in ("Voluntary minutes excluding interruptions", "Recovery and who felt trapped",
                  "Voluntary overtime", "Return requested", "Keep, change or cut and why",
                  "One variable for the next trial"):
        record(f"\n**{label}** " + input(label + " > "))
    record("\n**Actual next-day return** Pending observation.")
print("Record actual returns separately. Review for privacy before sharing.")
