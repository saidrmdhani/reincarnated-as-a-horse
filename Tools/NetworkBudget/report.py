#!/usr/bin/env python3
"""Report Unreal client network-rate counters from a gameplay CSV capture."""

import argparse
import csv
import json
import math
from pathlib import Path
import sys

FIELDS = ("FrameTime", "Replication/InRate", "Replication/OutRate")


def report(path, warmup, minimum):
    samples = []
    skipped = 0.0
    csv.field_size_limit(sys.maxsize)
    with Path(path).open(encoding="utf-8", errors="replace", newline="") as stream:
        reader = csv.DictReader(stream)
        if not reader.fieldnames or any(name not in reader.fieldnames for name in FIELDS):
            raise ValueError("CSV is missing FrameTime or Replication/InRate and OutRate")
        for line, row in enumerate(reader, 2):
            if row.get("EVENTS") in ("EVENTS", "[HasHeaderRowAtEnd]"):
                break
            try:
                frame_ms, incoming, outgoing = (float(row[name]) for name in FIELDS)
            except (KeyError, TypeError, ValueError) as exc:
                raise ValueError(f"invalid counter at CSV line {line}") from exc
            if not all(math.isfinite(v) for v in (frame_ms, incoming, outgoing)) or frame_ms <= 0 or incoming < 0 or outgoing < 0:
                raise ValueError(f"invalid counter at CSV line {line}")
            seconds = frame_ms / 1000
            omit = min(seconds, max(0, warmup - skipped))
            skipped += omit
            if seconds > omit:
                samples.append((seconds - omit, incoming, outgoing))

    duration = sum(s[0] for s in samples)
    if not math.isfinite(duration):
        raise ValueError("nonfinite aggregate duration")
    if duration < minimum:
        raise ValueError(f"only {duration:.2f} seconds after warmup; require {minimum:.2f}")
    if not any(inc for _, inc, _ in samples) or not any(out for _, _, out in samples):
        raise ValueError("a network rate counter is zero throughout; collection is unverified")

    def summary(index):
        mean = sum((s[0] / duration) * s[index] for s in samples)
        if not math.isfinite(mean):
            raise ValueError("nonfinite aggregate network rate")
        return {
            "mean_bytes_per_second": mean,
            "max_sampled_bytes_per_second": max(s[index] for s in samples),
        }

    return {"duration_seconds": duration, "warmup_seconds": skipped,
            "download": summary(1), "upload": summary(2)}


def positive(value):
    number = float(value)
    if not math.isfinite(number) or number <= 0:
        raise argparse.ArgumentTypeError("must be a finite positive number")
    return number


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", help="CSV from one gameplay client, not the server")
    parser.add_argument("--players", type=int, required=True, help="manually verified active player count")
    parser.add_argument("--warmup-seconds", type=float, default=2.0)
    parser.add_argument("--min-seconds", type=positive, default=10.0)
    parser.add_argument("--download-budget-bytes-per-second", type=positive, help="maximum sampled download rate in bytes per second")
    parser.add_argument("--upload-budget-bytes-per-second", type=positive, help="maximum sampled upload rate in bytes per second")
    parser.add_argument("--require-budget", action="store_true", help="reject a report when budgets are not supplied")
    args = parser.parse_args(argv)
    if args.players < 2 or not math.isfinite(args.warmup_seconds) or args.warmup_seconds < 0:
        parser.error("players must be at least 2 and warmup must be finite and nonnegative")
    if (args.download_budget_bytes_per_second is None) != (args.upload_budget_bytes_per_second is None):
        parser.error("specify both download and upload budgets, or neither")
    if args.require_budget and args.download_budget_bytes_per_second is None:
        parser.error("--require-budget needs both download and upload budgets")
    try:
        result = report(args.csv, args.warmup_seconds, args.min_seconds)
    except (OSError, csv.Error, ValueError) as exc:
        print(f"network budget: {exc}", file=sys.stderr)
        return 2
    result.update(source=str(args.csv), players_attested=args.players, scope="single client")
    result["budget"] = "not evaluated: budgets not supplied"
    if args.download_budget_bytes_per_second is not None:
        result["budget"] = {
            "download_bytes_per_second": args.download_budget_bytes_per_second,
            "upload_bytes_per_second": args.upload_budget_bytes_per_second,
            "passed": result["download"]["max_sampled_bytes_per_second"] <= args.download_budget_bytes_per_second
                      and result["upload"]["max_sampled_bytes_per_second"] <= args.upload_budget_bytes_per_second,
        }
    print(json.dumps(result, indent=2, allow_nan=False))
    return 1 if isinstance(result["budget"], dict) and not result["budget"]["passed"] else 0


if __name__ == "__main__":
    sys.exit(main())
