#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Writes the host tests' stand-in for the daemon as the adapter sees the
real one: a program carrying the audio library. A shell line starts the
Python stand-in (tests/fake_nbt_aad.py) with "--copy <its own path>", so the
adapter's leftover check finds its copy in the command line; the shell never
reads the bytes appended after that line. The appended part follows the
SDK's payload layout (tools/nbt_payload.py, which takes ELF programs only).

    host_daemon.py SDK_TOOLS PYTHON STAND_IN OUT
"""
import os
import struct
import sys


def main():
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    tools, python, stand_in, out = sys.argv[1:]
    sys.path.insert(0, tools)
    from nbt_payload import TRAILER_MAGIC  # noqa: E402

    head = b'#!/bin/sh\nexec %s %s --copy "$0" "$@"\n' % (python.encode(), os.path.abspath(stand_in).encode())
    body = b"fake nbt-asound.so\n"
    with open(out + ".tmp", "wb") as f:
        f.write(head + body + TRAILER_MAGIC + struct.pack("<Q", len(body)))
    os.chmod(out + ".tmp", 0o755)
    os.replace(out + ".tmp", out)


if __name__ == "__main__":
    main()
