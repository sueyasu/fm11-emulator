#!/usr/bin/env python3
"""Run SingleStepTests/z80 v1 via the production FM-11 Z80Core adapter."""
import argparse
import json
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

MAGIC = b"SSTZ80A2"
COUNTERS = ("TOTAL", "PASS", "FAIL", "REG", "FLAGS", "RAM", "IO", "TSTATE", "BUS", "Q")


def state(s):
    pair = lambda hi, lo: (s[hi] << 8) | s[lo]
    return struct.pack("<19H", s["pc"], s["sp"], pair("a", "f"),
                       pair("b", "c"), pair("d", "e"), pair("h", "l"),
                       s["ix"], s["iy"], s["i"], s["r"], s["af_"],
                       s["bc_"], s["de_"], s["hl_"], s["wz"], s["im"],
                       s["iff1"], s["iff2"], s["q"])


def ram(entries):
    return struct.pack("<I", len(entries)) + b"".join(
        struct.pack("<HB", a, v) for a, v in entries)


def access(entries):
    return struct.pack("<I", len(entries)) + b"".join(
        struct.pack("<HBB", a, v, k) for a, v, k in entries)


def pack_test(case):
    initial, final = case["initial"], case["final"]
    cycles = case["cycles"]
    ports = [(a, v, {"r": 2, "w": 3}[k])
             for a, v, k in case.get("ports", [])]
    bus = []
    port_index = 0
    # v1 uses one simplified request pulse per transaction. Read data
    # appears on the following sample; writes carry data on the pulse.
    for index, (address, value, pins) in enumerate(cycles):
        if pins == "----":
            continue
        if pins not in ("r-m-", "-wm-", "r--i", "-w-i"):
            raise ValueError(f"unexpected bus pins {pins!r}")
        kind = {"r-m-": 0, "-wm-": 1, "r--i": 2, "-w-i": 3}[pins]
        if kind in (0, 2) and value is None:
            value = cycles[index + 1][1]
        if kind >= 2:
            if port_index >= len(ports) or ports[port_index] != (address, value, kind):
                raise ValueError("port list and cycle stream disagree")
            port_index += 1
        bus.append((address, value, kind))
    if port_index != len(ports):
        raise ValueError("missing port pulse")
    return (state(initial) + state(final) + struct.pack("<I", len(cycles))
            + ram(initial["ram"]) + ram(final["ram"]) + access(ports) + access(bus))


def run_file(path, runner, limit):
    cases = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(cases, list) or not cases:
        raise ValueError("expected nonempty case array")
    if limit:
        cases = cases[:limit]
    with tempfile.TemporaryDirectory(prefix="fm11-z80-") as tmp:
        packed = Path(tmp) / "cases.bin"
        with packed.open("wb") as out:
            out.write(MAGIC + struct.pack("<I", len(cases)))
            for case in cases:
                out.write(pack_test(case))
        result = subprocess.run([str(runner.resolve()), str(packed)],
                                capture_output=True, text=True, timeout=120)
    output = (result.stdout + result.stderr).strip()
    match = re.search(r"^TOTAL=.*$", result.stdout, re.M)
    if result.returncode not in (0, 1) or not match:
        raise RuntimeError(output or f"runner exited {result.returncode}")
    counts = {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", match[0])}
    if (set(counts) != set(COUNTERS) or counts["TOTAL"] != len(cases)
            or counts["PASS"] + counts["FAIL"] != len(cases)
            or bool(counts["FAIL"]) != bool(result.returncode)):
        raise RuntimeError("invalid runner summary")
    return counts, output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data-dir", type=Path, default=Path("external/z80-tests/v1"))
    parser.add_argument("--runner", type=Path, default=Path("build/fm11-z80-singlestep"))
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--opcode", action="append", help='repeatable: 00, "ed b0", "dd cb __ 46"')
    group.add_argument("--all", action="store_true")
    parser.add_argument("--limit", type=int, default=100, help="cases per file; 0 = all")
    parser.add_argument("--fail-fast", action="store_true")
    args = parser.parse_args()
    if args.limit < 0:
        parser.error("--limit must be nonnegative")
    if not args.runner.is_file() or not args.data_dir.is_dir():
        parser.error("runner or v1 data directory missing")
    available = {p.stem.lower(): p for p in sorted(args.data_dir.glob("*.json"))}
    if args.all:
        paths = list(available.values())
    else:
        paths = []
        for name in args.opcode or ["00"]:
            key = " ".join(name.lower().split())
            if key not in available:
                parser.error(f"opcode not found: {name}")
            if available[key] not in paths:
                paths.append(available[key])
    if not paths:
        parser.error("no opcode data")
    total = dict.fromkeys(COUNTERS, 0)
    passed = failed = errors = 0
    for path in paths:
        try:
            counts, output = run_file(path, args.runner, args.limit)
            bad = bool(counts["FAIL"])
            failed += bad
            passed += not bad
            for k in total:
                total[k] += counts[k]
            print(f"{path.stem.upper()}: {'FAIL' if bad else 'PASS'} {output}", flush=True)
        except (ValueError, KeyError, TypeError, IndexError, OSError,
                struct.error, RuntimeError, subprocess.TimeoutExpired) as exc:
            errors += 1
            bad = True
            print(f"{path.stem.upper()}: ERROR {exc}", flush=True)
        if bad and args.fail_fast:
            break
    print(f"OPCODES PASS={passed} FAIL={failed} ERROR={errors} SELECTED={len(paths)}")
    print("CASES " + " ".join(f"{k}={v}" for k, v in total.items()))
    return 2 if errors else int(bool(failed))


if __name__ == "__main__":
    sys.exit(main())
