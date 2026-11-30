#!/usr/bin/env python3
"""Summarize a sh4-60fps telemetry CSV (item 04).

Reads one `run-*.csv` from `local/telemetry/` and prints the numbers item 05
compares: present interval, Present cost, tick deltas, period/dt agreement, and
per-state frame counts. No third-party packages.

Usage:
  python tools\\analyze-telemetry.py [--between-marks] [path ...]

Without a path it analyzes every `local/telemetry/run-*.csv` file.
`--between-marks` keeps only the rows between the first two MARK rows (the
route), which is what item 05 compares.
"""

from __future__ import annotations

import argparse
import csv
import math
import statistics
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TELEMETRY = ROOT / "local" / "telemetry"


def percentile(values: list[float], fraction: float) -> float:
    if not values:
        return 0.0
    ordered = sorted(values)
    index = max(0, min(len(ordered) - 1, math.ceil(fraction * len(ordered)) - 1))
    return ordered[index]


def number(row: dict[str, str], key: str, default: float = 0.0) -> float:
    value = (row.get(key) or "").strip()
    if not value:
        return default
    try:
        return float(value)
    except ValueError:
        return default


def analyze(path: Path, between_marks: bool = False) -> int:
    rows: list[dict[str, str]] = []
    mark_indices: list[int] = []
    with path.open(newline="", encoding="utf-8") as handle:
        reader = csv.DictReader(handle)
        for row in reader:
            if (row.get("t_ms") or "").strip().upper() == "MARK":
                mark_indices.append(len(rows))
                continue
            if not (row.get("frame") or "").strip():
                continue
            rows.append(row)

    if between_marks:
        if len(mark_indices) < 2:
            print(f"{path.name}: need two MARK rows for --between-marks", file=sys.stderr)
            return 1
        rows = rows[mark_indices[0] : mark_indices[1]]

    if not rows:
        print(f"{path.name}: no data rows")
        return 1

    marks = len(mark_indices) if not between_marks else 2

    frames = [number(r, "frame") for r in rows]
    times = [number(r, "t_ms") for r in rows]
    ticks = [int(number(r, "tick")) for r in rows]
    period = [number(r, "period_us") for r in rows]
    dt = [number(r, "dt_used") for r in rows]
    pre = [number(r, "pre_us") for r in rows]
    present = [number(r, "present_us") for r in rows]
    intervals = [b - a for a, b in zip(times, times[1:]) if b >= a]
    tick_deltas: dict[int, int] = {}
    for a, b in zip(ticks, ticks[1:]):
        delta = b - a
        tick_deltas[delta] = tick_deltas.get(delta, 0) + 1
    states: dict[int, int] = {}
    for r in rows:
        state = int(number(r, "state", -1))
        states[state] = states.get(state, 0) + 1

    duration = (times[-1] - times[0]) / 1000.0 if len(times) > 1 else 0.0
    mean_interval = statistics.fmean(intervals) if intervals else 0.0
    print(f"{path.name}")
    print(f"  rows={len(rows)} marks={marks} duration={duration:.2f}s frames={int(frames[-1] - frames[0] + 1)}")
    print(f"  frame interval ms: mean={mean_interval:.3f} "
          f"median={percentile(intervals, 0.5):.3f} p95={percentile(intervals, 0.95):.3f} "
          f"p99={percentile(intervals, 0.99):.3f}")
    print(f"  present_us: mean={statistics.fmean(present):.1f} "
          f"median={percentile(present, 0.5):.1f} p95={percentile(present, 0.95):.1f} "
          f"p99={percentile(present, 0.99):.1f} max={max(present):.1f}")
    print(f"  pre_us: mean={statistics.fmean(pre):.1f} median={percentile(pre, 0.5):.1f} "
          f"p95={percentile(pre, 0.95):.1f} p99={percentile(pre, 0.99):.1f}")
    print(f"  period_us: mode={statistics.mode(period):.0f} "
          f"dt_used mode={statistics.mode(dt):.6f}")
    print(f"  tick deltas: {dict(sorted(tick_deltas.items()))}")
    print(f"  states: {dict(sorted(states.items()))}")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("paths", nargs="*", help="CSV files (default: local/telemetry/run-*.csv)")
    parser.add_argument("--between-marks", action="store_true",
                        help="analyze only the rows between the first two MARK rows")
    args = parser.parse_args()

    paths = [Path(arg) for arg in args.paths]
    if not paths:
        paths = sorted(TELEMETRY.glob("run-*.csv"))
    if not paths:
        print(f"no telemetry CSV in {TELEMETRY}", file=sys.stderr)
        return 1
    failed = 0
    for path in paths:
        if not path.is_file():
            print(f"missing: {path}", file=sys.stderr)
            failed += 1
            continue
        failed += analyze(path, between_marks=args.between_marks)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
