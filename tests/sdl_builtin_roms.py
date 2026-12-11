#!/usr/bin/env python3
"""Verify build-tree builtin ROM startup from an unrelated directory."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

binary = Path(sys.argv[1]).resolve()
roms = binary.parent / "roms/compatible"
for name, size in (("boot6809.bin", 4096), ("boot8088.bin", None),
                   ("display6809.bin", 20480), ("display6309.bin", 20480),
                   ("ank.bin", 4096), ("kanji.bin", 131072), ("kanji2.bin", 131072)):
    p = roms / name
    if not p.is_file() or (size is not None and p.stat().st_size != size):
        raise SystemExit(f"Missing or invalid build-tree ROM: {p}")

with tempfile.TemporaryDirectory(prefix="fm11-builtin-") as directory:
    root = Path(directory)
    env = dict(os.environ)
    env["XDG_CONFIG_HOME"] = str(root)
    env["SDL_VIDEODRIVER"] = "fm11-nonexistent-video-backend"
    env["SDL_AUDIODRIVER"] = "fm11-nonexistent-audio-backend"
    for cpu in ("6809", "6309"):
        config = root / "machine.conf"
        config.write_text(
            "[DIPSW]\nmain_cpu = 6809\n"
            "[main_6809]\ninstalled = true\nrom = builtin\n"
            "[main_8088]\ninstalled = true\nrom = builtin\n"
            "[display_cpu]\ncpu = " + cpu + "\nrom = builtin\n"
            "ank_rom = builtin\nkanji_rom = builtin\nkanji2_rom = builtin\n"
            "[serial]\nserial0 = none\n", encoding="ascii")
        result = subprocess.run(
            [str(binary), "--config", str(config), "--no-gui",
             "--speed", "1", "--run-for-ms", "150"],
            cwd=root, env=env, capture_output=True, text=True, timeout=12)
        if result.returncode or "headless mode active" not in result.stdout:
            print(result.stdout, result.stderr, file=sys.stderr)
            raise SystemExit(f"Builtin ROM startup failed ({cpu})")
