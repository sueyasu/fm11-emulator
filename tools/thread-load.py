#!/usr/bin/env python3
"""Sample Linux FM-11 host thread CPU usage without modifying the emulator."""
import argparse
import math
import os
from pathlib import Path
import time


def snapshot(pid):
    tasks = Path("/proc") / str(pid) / "task"
    result = {}
    for task in tasks.iterdir():
        try:
            raw = (task / "stat").read_text()
            # comm can contain spaces and parentheses. Split at final ')'.
            left, right = raw.rsplit(")", 1)
            name = left.split("(", 1)[1]
            fields = right.split()  # starts at field 3 (state)
            tid = int(task.name)
            start = int(fields[19])  # field 22 (starttime)
            ticks = int(fields[11]) + int(fields[12])  # fields 14/15
            result[(tid, start)] = (name, ticks)
        except (FileNotFoundError, ProcessLookupError):
            # A thread may exit between directory enumeration and read.
            continue
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pid", type=int, help="PID of fm11-sdl")
    parser.add_argument("--interval", type=float, default=5.0,
                        help="sampling interval in seconds (default 5)")
    parser.add_argument("--count", type=int, default=1,
                        help="number of samples (default 1; 0 = continuous)")
    args = parser.parse_args()
    if args.pid <= 0 or not math.isfinite(args.interval) or args.interval <= 0 or args.count < 0:
        parser.error("PID and interval must be positive; count must be nonnegative")
    hz = os.sysconf("SC_CLK_TCK")
    previous = snapshot(args.pid)
    last = time.monotonic()
    n = 0
    while args.count == 0 or n < args.count:
        time.sleep(args.interval)
        current = snapshot(args.pid)
        now = time.monotonic()
        elapsed = now - last
        rows = []
        for key in previous.keys() & current.keys():
            tid, _ = key
            name, ticks = current[key]
            cpu = 100 * (ticks - previous[key][1]) / (hz * elapsed)
            rows.append((cpu, tid, name))
        print(f"PID {args.pid}  wall={elapsed:.3f}s  (100% = one logical CPU)")
        print(f"{'TID':>8} {'CPU%':>7}  THREAD")
        for cpu, tid, name in sorted(rows, reverse=True):
            print(f"{tid:8d} {cpu:7.2f}  {name}" +
                  (" [frontend]" if tid == args.pid else ""))
        print(f"{'TOTAL':>8} {sum(row[0] for row in rows):7.2f}")
        if previous.keys() != current.keys():
            print("Thread set changed; total covers threads present at both endpoints.")
        print(flush=True)
        previous, last = current, now
        n += 1


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
    except OSError as exc:
        raise SystemExit(f"thread-load: {exc}")
