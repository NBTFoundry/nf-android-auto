#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Checks what this adapter assumes about NBT-AAD's daemon against the pinned
sources, so that moving the pin to a release that changed one of them fails
the build instead of the car:

- every value in src/protocol.hpp with an "upstream: <file>" note is in that
  file (a quoted word, a path ending in it, or the number);
- every row of src/settings.def follows NBT Manager's setting rules, and its
  daemon variable or flag name, and each word it gives, are in the daemon's
  sources;
- every log line start the adapter watches for (a "// upstream log: <file>"
  line in src/*.cpp, then the constant) begins a string in that file;
- every number of the package's MOST policy (release/package.base,
  --bridge-most: function blocks, functions, device-control keys) is a hex
  constant in the daemon's sources;
- every service of its SOME/IP policy (--bridge-someip) is one too;
- every role and interface of its DSI policy (--bridge-dsi) is a quoted word
  in the daemon's sources, and every id a number there.

    check_protocol.py --upstream third_party/nbt-aad/milestone-7
"""
import argparse
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from settings_table import read  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FACT = re.compile(r'^\s*const\s+(?:char\s+(\w+)\[\]\s*=\s*"([^"]*)"|unsigned\s+(\w+)\s*=\s*(\d+))'
                  r'\s*;\s*//\s*upstream:\s*(\S+)')
KEY = re.compile(r"^[a-z][a-z0-9_]{0,15}$")
CHOICE = re.compile(r"^[a-z0-9_-]{1,12}$")
LOG_NOTE = re.compile(r'^\s*//\s*upstream log:\s*(\S+)\s*$')
LOG_LINE = re.compile(r'^\s*const\s+char\s+(\w+)\[\]\s*=\s*"([^"]*)"\s*;')
GENERIC_VALUES = {"-", "0", "1"}  # no word to find: unset, off, on


def has_word(text, word):
    return re.search(r'"(?:[^"\n]*/)?%s"' % re.escape(word), text) is not None


def sources(upstream):
    texts = []
    for folder in ("src", "include"):
        for base, _, names in os.walk(os.path.join(upstream, folder)):
            for name in names:
                if name.endswith((".cpp", ".hpp", ".h", ".c")):
                    with open(os.path.join(base, name), errors="replace") as f:
                        texts.append(f.read())
    return "\n".join(texts)


def check_facts(upstream, errors):
    count = 0
    with open(os.path.join(ROOT, "src/protocol.hpp")) as f:
        for number, line in enumerate(f, 1):
            match = FACT.match(line)
            if not match:
                continue
            count += 1
            name = match.group(1) or match.group(3)
            path = os.path.join(upstream, os.path.relpath(match.group(5), "milestone-7"))
            try:
                with open(path, errors="replace") as source:
                    text = source.read()
            except OSError:
                errors.append("protocol.hpp:%d %s: no %s" % (number, name, path))
                continue
            found = has_word(text, match.group(2)) if match.group(1) else \
                re.search(r"\b%s\b" % match.group(4), text)
            if not found:
                errors.append("protocol.hpp:%d %s = %s: not in %s" % (
                    number, name, match.group(2) or match.group(4), match.group(5)))
    return count


def check_log_lines(upstream, errors):
    count = 0
    src = os.path.join(ROOT, "src")
    for name in sorted(os.listdir(src)):
        if not name.endswith(".cpp"):
            continue
        with open(os.path.join(src, name)) as f:
            lines = f.read().split("\n")
        for number, (note_line, line) in enumerate(zip(lines, lines[1:]), 2):
            note = LOG_NOTE.match(note_line)
            match = LOG_LINE.match(line) if note else None
            if not note:
                continue
            if not match:
                errors.append("%s:%d: an upstream log note without a constant after it" % (name, number))
                continue
            count += 1
            path = os.path.join(upstream, os.path.relpath(note.group(1), "milestone-7"))
            try:
                with open(path, errors="replace") as source:
                    text = source.read()
            except OSError:
                errors.append("%s:%d %s: no %s" % (name, number, match.group(1), path))
                continue
            if '"' + match.group(2) not in text:
                errors.append("%s:%d %s = %r: no string in %s begins so" % (
                    name, number, match.group(1), match.group(2), note.group(1)))
    return count


def check_settings(upstream, errors):
    rows = read(os.path.join(ROOT, "src/settings.def"))
    text = sources(upstream)
    if not 1 <= len(rows) <= 12:
        errors.append("settings.def: %d rows (the manager takes 1 to 12)" % len(rows))
    keys = set()
    for row in rows:
        where = "settings.def %s" % row.key
        if not KEY.match(row.key) or row.key in keys:
            errors.append("%s: key not [a-z][a-z0-9_]{0,15} or repeated" % where)
        keys.add(row.key)
        if not (1 <= len(row.label) <= 24 and row.label == row.label.strip() and "|" not in row.label
                and row.label.isprintable() and row.label.isascii()):
            errors.append("%s: label must be 1-24 printable ASCII characters, no '|'" % where)
        if not 1 <= len(row.choices) <= 6 or len(set(row.choices)) != len(row.choices) or \
                not all(CHOICE.match(c) for c in row.choices):
            errors.append("%s: 1-6 distinct choices of [a-z0-9_-]{1,12}" % where)
        if row.default not in row.choices:
            errors.append("%s: default %r is not a choice" % (where, row.default))
        if row.x86 is not None and (not row.x86 or len(set(row.x86)) != len(row.x86) or
                                    not set(row.x86) <= set(row.choices) or row.default not in row.x86):
            errors.append("%s: x86 choices %r: distinct choices of the row, its default among them" %
                          (where, row.x86))
        if len(row.values) != len(row.choices):
            errors.append("%s: %d values for %d choices" % (where, len(row.values), len(row.choices)))
        if row.kind not in ("AA_ENV", "AA_FLAG"):
            errors.append("%s: kind %s" % (where, row.kind))
        if row.kind == "AA_FLAG" and not set(row.values) <= {"0", "1"}:
            errors.append("%s: a flag's values are 0 or 1" % where)
        targets = row.target.split("+") if row.kind == "AA_ENV" else [row.target]
        for target in targets:
            if not has_word(text, target):
                errors.append("%s: %s is not in the daemon's sources" % (where, target))
        for value in row.values:
            parts = value.split("+") if row.kind == "AA_ENV" else [value]
            if len(parts) != len(targets):
                errors.append("%s: value %r does not give each of %s" % (where, value, row.target))
            for part in parts:
                if part not in GENERIC_VALUES and not has_word(text, part):
                    errors.append("%s: value %r is not in the daemon's sources" % (where, part))
    return len(rows)


def has_hex(text, digits):
    return re.search(r"\b0x0*%s\b" % (digits.lstrip("0") or "0"), text, re.I) is not None


def check_most_policy(upstream, errors):
    with open(os.path.join(ROOT, "release/package.base")) as f:
        lines = [line.strip() for line in f]
    if "--bridge-most" not in lines:
        return 0
    policy = lines[lines.index("--bridge-most") + 1]
    text = sources(upstream)
    count = 0
    for rule in policy.split(","):
        kind, _, target = rule.partition(":")
        parts = target.split(".")
        wanted = [parts[0] + parts[1]] if kind == "ctl" else \
            [p for p in (parts[0], parts[2] if len(parts) > 2 else "*") if p != "*"]
        for digits in wanted:
            count += 1
            if not has_hex(text, digits):
                errors.append("package.base most policy %s: 0x%s is not in the daemon's sources" % (rule, digits))
    return count


def check_someip_policy(upstream, errors):
    with open(os.path.join(ROOT, "release/package.base")) as f:
        lines = [line.strip() for line in f]
    if "--bridge-someip" not in lines:
        return 0
    policy = lines[lines.index("--bridge-someip") + 1]
    text = sources(upstream)
    count = 0
    for rule in policy.split(","):
        service = rule.split(":")[1]
        count += 1
        if not has_hex(text, service):
            errors.append("package.base someip policy %s: 0x%s is not in the daemon's sources" % (rule, service))
    return count


def check_dsi_policy(upstream, errors):
    with open(os.path.join(ROOT, "release/package.base")) as f:
        lines = [line.strip() for line in f]
    if "--bridge-dsi" not in lines:
        return 0
    policy = lines[lines.index("--bridge-dsi") + 1]
    text = sources(upstream)
    count = 0
    for rule in policy.split(","):
        name, _, requests, notifications = rule.split(":")
        for word in name.split("."):
            count += 1
            if '"%s"' % word not in text:
                errors.append("package.base dsi policy %s: \"%s\" is not in the daemon's sources" % (name, word))
        for items in (requests, notifications):
            for item in items.split("+") if items != "-" else []:
                for number in item.split("-"):
                    count += 1
                    if not has_hex(text, number) and not re.search(r"=\s*%d\s*;" % int(number, 16), text):
                        errors.append("package.base dsi policy %s: 0x%s is not in the daemon's sources" % (
                            name, number))
    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--upstream", required=True, help="NBT-AAD's milestone folder")
    args = parser.parse_args()
    errors = []
    facts = check_facts(args.upstream, errors) + check_log_lines(args.upstream, errors)
    settings = check_settings(args.upstream, errors)
    most = (check_most_policy(args.upstream, errors) + check_someip_policy(args.upstream, errors)
            + check_dsi_policy(args.upstream, errors))
    if errors:
        print("The pinned NBT-AAD differs from what the adapter assumes:")
        print("\n".join("  " + e for e in errors))
        sys.exit(1)
    print("OK: %d protocol facts, %d settings and %d MOST, SOME/IP and DSI policy numbers match %s" % (
        facts, settings, most, args.upstream))


if __name__ == "__main__":
    main()
