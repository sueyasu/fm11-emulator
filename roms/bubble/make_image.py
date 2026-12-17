#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Combine the assembled 32-page test program with deterministic page data."""
import argparse
from pathlib import Path

PAGE_SIZE = 64
PAGES = 2048
PROGRAM_PAGES = 32


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("program", type=Path)
    parser.add_argument("image", type=Path)
    args = parser.parse_args()
    program = args.program.read_bytes()
    if len(program) != PROGRAM_PAGES * PAGE_SIZE:
        parser.error("diagnostic program must occupy exactly 2048 bytes")
    image = bytearray(program)
    for page in range(PROGRAM_PAGES, PAGES):
        hi, lo = divmod(page, 256)
        image.extend(bytes((hi, lo)) + bytes(((hi ^ lo) + i) & 0xff for i in range(PAGE_SIZE - 2)))
    args.image.write_bytes(image)


if __name__ == "__main__":
    main()
