#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Fail when an ELF binary needs a shared library outside an allowlist.

The daemon reaches the car only through NBT Manager (seam S17,
docs/upstream-interface.md): a library beyond the allowed ones means a direct
path came back.

    check_needed.py --readelf READELF BINARY LIB [LIB ...]
"""
import argparse
import re
import subprocess
import sys


def needed(readelf, binary):
    out = subprocess.run([readelf, "-d", binary], check=True, capture_output=True, text=True).stdout
    return re.findall(r"\(NEEDED\)\s+Shared library: \[([^\]]+)\]", out)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--readelf", default="readelf")
    parser.add_argument("binary")
    parser.add_argument("allowed", nargs="+")
    args = parser.parse_args()
    extra = [lib for lib in needed(args.readelf, args.binary) if lib not in args.allowed]
    if extra:
        print(f"{args.binary} needs libraries beyond the allowed ones: {' '.join(extra)}")
        return 1
    print(f"OK: {args.binary} needs only {' '.join(args.allowed)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
