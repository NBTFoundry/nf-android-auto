#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Writes the header that names the NBT-AAD version the pin builds (its
NBT_AAD_BUILD, in the pinned src/main.cpp), for the phone page.

    aad_version.py UPSTREAM/src/main.cpp OUT.h
"""
import re
import sys


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    source, out = sys.argv[1:]
    with open(source) as f:
        build = re.search(r'^#define NBT_AAD_BUILD "v?([0-9][0-9A-Za-z.-]{0,40})"', f.read(), re.M)
    if not build:
        sys.exit("%s: no NBT_AAD_BUILD" % source)
    with open(out, "w") as f:
        f.write('#define NF_AA_AAD_VERSION "%s"\n' % build.group(1))


if __name__ == "__main__":
    main()
