# SPDX-License-Identifier: MPL-2.0
"""Reads src/settings.def, the application's one settings table (its format
is described at the top of that file)."""
import re
from collections import namedtuple

# x86: the choices the original NBT's package offers (AA_CHOICES_X86), else None.
Row = namedtuple("Row", "key label default choices kind target values x86")

_ROW = re.compile(r"^AA_SETTING\((.*)\)$", re.S)
_X86 = re.compile(r"^AA_CHOICES_X86\((.*)\)$", re.S)
_ARG = re.compile(r'\s*("(?:[^"\\]|\\.)*"|[A-Za-z_][A-Za-z0-9_]*)\s*(?:,|$)')


def _args(text):
    out, pos = [], 0
    while pos < len(text):
        match = _ARG.match(text, pos)
        if not match:
            raise ValueError("cannot read %r" % text[pos:])
        token = match.group(1)
        out.append(token[1:-1] if token.startswith('"') else token)
        pos = match.end()
    return out


def read(path):
    """The rows, in order. A row may continue on the next lines; its
    AA_CHOICES_X86 line, if any, follows it."""
    rows, current = [], ""
    with open(path) as f:
        for line in f:
            text = line.strip()
            if not text or text.startswith("//"):
                continue
            current = current + " " + text if current else text
            if current.count("(") != current.count(")"):
                continue
            match = _ROW.match(current)
            x86 = _X86.match(current)
            if match:
                key, label, default, choices, kind, target, values = _args(match.group(1))
                rows.append(Row(key, label, default, choices.split(","), kind, target, values.split(","), None))
            elif x86:
                key, choices = _args(x86.group(1))
                if not rows or rows[-1].key != key or rows[-1].x86 is not None:
                    raise ValueError("AA_CHOICES_X86 not right after its row: %r" % current)
                rows[-1] = rows[-1]._replace(x86=choices.split(","))
            else:
                raise ValueError("not a row: %r" % current)
            current = ""
    if current:
        raise ValueError("unfinished row: %r" % current)
    return rows
