#!/usr/bin/env python3
"""Exercise the normal fm11-sdl execution path without any display server.

The temporary ROMs are deliberately self-contained: the main and display
CPUs execute endless BRA loops. This exercises independent guest workers,
the host-independent clock, signal shutdown and absence of SDL_Init.
"""
import os
import signal
import subprocess
import sys
import tempfile
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: sdl_no_gui_integration.py FM11_SDL_BINARY", file=sys.stderr)
        return 2

    binary = sys.argv[1]
    with tempfile.TemporaryDirectory(prefix="fm11-no-gui-") as directory:
        root = Path(directory)
        main_rom = bytearray(0x1000)
        # F000: BRA F000; reset vector FFFE -> F000.
        main_rom[0:2] = b"\x20\xfe"
        main_rom[-2:] = b"\xf0\x00"
        display_rom = bytearray(0x5000)
        # C000: BRA C000; display reset vector FFFE -> C000.
        display_rom[0x1000:0x1002] = b"\x20\xfe"
        display_rom[-2:] = b"\xc0\x00"
        (root / "main.bin").write_bytes(main_rom)
        (root / "display.bin").write_bytes(display_rom)
        (root / "machine.conf").write_text(
            "[main_6809]\ninstalled = true\n"
            "[main_8088]\ninstalled = false\nrom =\n"
            "[optional_cpu]\ntype = none\n"
            "[display_cpu]\nank_rom =\nkanji_rom =\nkanji2_rom =\n"
            "[serial]\nserial0 = none\n",
            encoding="ascii",
        )

        # An unavailable video backend makes accidental SDL_Init fail.
        env = dict(os.environ)
        env.pop("DISPLAY", None)
        env.pop("WAYLAND_DISPLAY", None)
        env["SDL_VIDEODRIVER"] = "fm11-nonexistent-video-backend"
        env["SDL_AUDIODRIVER"] = "fm11-nonexistent-audio-backend"
        base = [
            binary, "--no-gui", "--config", str(root / "machine.conf"),
            "--main-rom", str(root / "main.bin"),
            "--rom", str(root / "display.bin"),
            "--speed", "1",
        ]
        result = subprocess.run(
            base + ["--run-for-ms", "180"], cwd=root,
            env=env, capture_output=True, text=True, timeout=12,
        )
        if result.returncode != 0 or "headless mode active" not in result.stdout:
            print("Timed headless run failed:", result, file=sys.stderr)
            return 1
        if "FM-11 execution: headless" not in result.stderr:
            print("Headless startup marker missing:", result, file=sys.stderr)
            return 2

        # Both controller options share the RAW/D88
        # mount path. Use a nonzero drive to verify slot selection.
        raw2d = root / "disk2d.img"
        raw2hd = root / "disk2hd.img"
        raw2d.write_bytes(bytes(40 * 2 * 16 * 256))
        raw2hd.write_bytes(bytes(77 * 2 * 26 * 256))
        for option, image, channel in (
            ("--floppy-2d", raw2d, "2D"),
            ("--floppy-2hd", raw2hd, "2HD"),
        ):
            mounted = subprocess.run(
                base + [option, str(image), "--floppy-drive", "2",
                        "--run-for-ms", "80"],
                cwd=root, env=env, capture_output=True, text=True, timeout=12,
            )
            if mounted.returncode or f"Mounted {channel} FDD2: {image}" not in mounted.stderr:
                print("CLI floppy mount failed:", mounted, file=sys.stderr)
                return 6

        # Missing or invalid saved media must not prevent startup, and
        # must not suppress mounting of other, valid drives.
        missing = root / "deleted.d88"
        bad = root / "bad.img"
        bad.write_bytes(b"invalid")
        cfg = root / "machine.conf"
        original = cfg.read_text(encoding="ascii")
        try:
            cfg.write_text(
                original + "\n[floppy_2d]\n"
                + f"drive0 = {missing}\ndrive1 = {raw2d}\n"
                + f"[floppy_2hd]\ndrive0 = {bad}\ndrive2 = {raw2hd}\n"
                + f"[hdd]\nimage = {root / 'deleted-hdd.img'}\n",
                encoding="ascii",
            )
            recovered = subprocess.run(
                base + ["--run-for-ms", "80"], cwd=root,
                env=env, capture_output=True, text=True, timeout=12,
            )
            expected = (
                "Warning: ejecting 2D FDD0:",
                "Warning: ejecting 2HD FDD0:",
                "Warning: ejecting MDC HDD0:",
                f"Mounted 2D FDD1: {raw2d}",
                f"Mounted 2HD FDD2: {raw2hd}",
            )
            if recovered.returncode or any(msg not in recovered.stderr for msg in expected):
                print("Saved media recovery failed:", recovered, file=sys.stderr)
                return 8
            # Recovery is session-local: never rewrite a user's config.
            if str(missing) not in cfg.read_text(encoding="ascii"):
                return 9
        finally:
            cfg.write_text(original, encoding="ascii")

        # Optional hardware is disabled by default, even if an old INI
        # still contains media paths. Enabling one device must not enable
        # another; disabled media paths must never be opened.
        bubble = root / "cassette.bub"
        bubble.write_bytes(bytes(128 * 1024))
        tape = root / "cassette.t77"
        tape.write_bytes(b"XM7 TAPE IMAGE 0")
        printer = root / "printer.raw"
        media = (
            f"\n[bubble]\ndrive0 = {bubble}\n"
            f"[cmt]\nimage = {tape}\n"
            f"[printer]\noutput = {printer}\n"
        )
        markers = (f"Mounted bubble 0: {bubble}", f"Mounted CMT: {tape}",
                   f"Attached printer output: {printer}")
        try:
            for enabled in ((), ("bubble",), ("cmt",), ("printer",)):
                switches = (("\n[hardware]\n" +
                             "".join(f"{name} = true\n" for name in enabled))
                            if enabled else "")
                cfg.write_text(original + media + switches, encoding="ascii")
                configured = subprocess.run(
                    base + ["--run-for-ms", "80"], cwd=root,
                    env=env, capture_output=True, text=True, timeout=12,
                )
                if configured.returncode or any(
                    (marker in configured.stderr) != (name in enabled)
                    for name, marker in zip(("bubble", "cmt", "printer"), markers)
                ) or printer.exists() != ("printer" in enabled):
                    print("Optional media enable switch failed:", enabled, configured,
                          file=sys.stderr)
                    return 10
        finally:
            cfg.write_text(original, encoding="ascii")

        # Removed options must be rejected rather than silently accepted.
        for option in ("--floppy2d", "--floppy-d88", "--beep-test", "--test-pattern",
                       "--trace-boot", "--trace-fdc", "--trace-inkey",
                       "--trace-cpm80", "--trace-kanji", "--diagnostics"):
            rejected = subprocess.run(
                base + [option, "--run-for-ms", "80"],
                cwd=root, env=env, capture_output=True, text=True, timeout=12,
            )
            if rejected.returncode != 2:
                print("Obsolete CLI option accepted:", rejected, file=sys.stderr)
                return 7

        # Confirm that the debug monitor can be constructed without ImGui
        # or a video driver, and that SIGTERM takes the normal sync path.
        process = subprocess.Popen(
            base + ["--monitor"], cwd=root, env=env,
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, text=True,
        )
        try:
            import time
            time.sleep(0.3)
            if process.poll() is not None:
                out, err = process.communicate(timeout=3)
                print("Monitor stopped early:", out, err, file=sys.stderr)
                return 3
            process.send_signal(signal.SIGTERM)
            out, err = process.communicate(timeout=8)
            if process.returncode != 0:
                print("SIGTERM shutdown failed:", out, err, file=sys.stderr)
                return 4
            if "Debug Monitor" not in out:
                print("Monitor startup missing:", out, err, file=sys.stderr)
                return 5
        finally:
            if process.poll() is None:
                process.kill()
                process.communicate()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
