#!/usr/bin/env python3
"""Validate the production embedded GLSL without creating a GL context."""
import pathlib
import re
import subprocess
import sys
import tempfile

source = pathlib.Path(sys.argv[1]).read_text(encoding="utf-8")
validator = sys.argv[2]
with tempfile.TemporaryDirectory() as directory:
    paths = []
    for name, stage in (("vertexSource", "vert"), ("fragmentSource", "frag")):
        match = re.search(r'\b' + name + r'\s*=\s*R"GLSL\((.*?)\)GLSL"', source, re.S)
        if not match:
            raise SystemExit("missing production shader: " + name)
        path = pathlib.Path(directory) / ("renderer." + stage)
        path.write_text(match.group(1), encoding="utf-8")
        paths.append(str(path))
        subprocess.run([validator, "-S", stage, str(path)], check=True)
    subprocess.run([validator, "-l", *paths], check=True)
print("PASS: production vertex/fragment GLSL syntax and interface linking")
