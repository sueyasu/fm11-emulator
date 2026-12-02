#!/usr/bin/env python3
"""Check that a clean default release configuration has no test targets."""
import argparse
from pathlib import Path
import re
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("build", type=Path)
parser.add_argument("--built", action="store_true")
args = parser.parse_args()
build = args.build.resolve()
source = Path(__file__).resolve().parents[1]
cmake = (source / "CMakeLists.txt").read_text()
test_targets = set(re.findall(r"add_executable\(\s*([^\s)]+)\s+tests/", cmake))
if not test_targets:
    raise SystemExit("No development targets found; check audit parser")
cache = (build / "CMakeCache.txt").read_text()
if not re.search(r"^FM11_BUILD_TESTS:BOOL=OFF$", cache, re.M):
    raise SystemExit("Release configuration must disable FM11_BUILD_TESTS")
targets = subprocess.check_output(
    ["cmake", "--build", str(build), "--target", "help"], text=True
)
found = sorted(t for t in test_targets if re.search(
    r"(?m)^\s*(?:\.\.\.\s+)?"+re.escape(t)+r"(?=\s|:|$)", targets))
if found:
    raise SystemExit("Unexpected test targets: " + ", ".join(found))
ctest = subprocess.check_output(
    ["ctest", "--test-dir", str(build), "-N"], text=True
)
if not re.search(r"Total Tests:\s*0\s*$", ctest):
    raise SystemExit("Release configuration unexpectedly registers CTest tests")
if args.built:
    unexpected = sorted(t for t in test_targets if (build / t).exists())
    if unexpected:
        raise SystemExit("Unexpected test executables: " + ", ".join(unexpected))
    if not (build / "fm11-sdl").is_file():
        raise SystemExit("Missing release emulator")
print(f"Release inventory OK: {len(test_targets)} developer executables excluded")
