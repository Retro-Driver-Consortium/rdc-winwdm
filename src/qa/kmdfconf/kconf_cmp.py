"""Compare two logs of the KMDF conformance client line for line.

  python kconf_cmp.py <reference kc.log> <other kc.log> [--names A B]

Each log holds lines "KC <seq> <tag> <key>=<value> ... i=<irql>" (kconf.c).
The sequence number is dropped before comparing, so one line more or fewer
shifts nothing after it; the lines are aligned (difflib) and every
difference is listed with the lines of both sides around it.

No line is dropped silently. Before the comparison each log is checked on
its own: a line that is not a well-formed client line is a fault (a "KC"
line cut short, two lines run together, a byte that is not printable ASCII,
an IRQL missing or given twice, a last line not ended by a line feed, or
any other text in the log), and so is a sequence number that does not
follow the one before it (a gap, a repeat, a restart at 1 anywhere but on
the first line of a driver load, "DriverEntry built=" or "KcEntry built=",
or such a first line with another number). The number may have up to ten
digits (the client counts in a ULONG); a longer or larger one is a fault.
Lines are split at a line feed only (a carriage return before it is
dropped). Every fault is listed and counts as a difference.

Prints a summary and exits 0 when the logs are identical and fault-free, 1
when they differ or a log has a fault, 2 on an unreadable log or one that
holds nothing at all.

Copyright (c) 2026 Retro Driver Consortium.
Contributors: ages2001 and yeokm1.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import difflib
import re
import sys

LINE = re.compile(r"^KC (\d{1,10}) ([!-~]+(?: [!-~]+)*) i=(\d+)$")
LOAD = re.compile(r"^(DriverEntry|KcEntry) built=")
EMBEDDED = re.compile(r"KC \d")
ULONG_MAX = 0xFFFFFFFF


def split_lines(data):
    """Splits a capture (str) at line feeds only; returns (lines, the unterminated last line or None)."""
    parts = data.split("\n")
    tail = parts.pop()
    lines = [p[:-1] if p.endswith("\r") else p for p in parts]
    return lines, (tail if tail else None)


def parse(lines, unterminated=None):
    """Returns (records, faults): records are (seq, text without the number), faults are messages.
    unterminated: a last line that had no line feed (a fault of its own)."""
    out, faults = [], []
    prev = None
    lines = list(lines)
    for n, line in enumerate(lines, 1):
        m = LINE.match(line)
        if (not m or EMBEDDED.search(line, 3) or line.count(" i=") != 1 or int(m.group(1)) > ULONG_MAX):
            faults.append("line %d malformed: %r" % (n, line[:120]))
            continue
        seq = int(m.group(1))
        text = line[len("KC ") + len(m.group(1)) + 1:]
        if LOAD.match(text):
            if seq != 1:
                faults.append("line %d driver load numbered %d, not 1" % (n, seq))
        elif prev is None:
            faults.append("line %d starts at %d, not at 1 on a driver load" % (n, seq))
        elif seq != prev + 1:
            faults.append("line %d sequence %d after %d" % (n, seq, prev))
        prev = seq
        out.append((seq, text))
    if unterminated is not None:
        faults.append("line %d not ended by a line feed: %r" % (len(lines) + 1, unterminated[:120]))
    return out, faults


def load(path):
    """Returns (records, faults) of a log file; raises OSError when it cannot be read."""
    with open(path, "rb") as f:
        lines, tail = split_lines(f.read().decode("latin-1"))
    return parse(lines, tail)


def compare(a, b, names=("A", "B"), write=print):
    """Returns the number of differing blocks; writes the report through write."""
    ta = [t for _, t in a]
    tb = [t for _, t in b]
    sm = difflib.SequenceMatcher(None, ta, tb, autojunk=False)
    blocks = 0
    for tag, i1, i2, j1, j2 in sm.get_opcodes():
        if tag == "equal":
            continue
        blocks += 1
        write("difference %d: %s lines %d-%d, %s lines %d-%d" % (
            blocks, names[0], a[i1][0] if i1 < len(a) else -1, a[i2 - 1][0] if i2 > i1 else -1,
            names[1], b[j1][0] if j1 < len(b) else -1, b[j2 - 1][0] if j2 > j1 else -1))
        if i1 > 0:
            write("    before: %s" % ta[i1 - 1])
        for t in ta[i1:i2]:
            write("  - %s %s" % (names[0], t))
        for t in tb[j1:j2]:
            write("  + %s %s" % (names[1], t))
    write("summary: %s %d lines, %s %d lines, %d differing blocks, %d identical lines" % (
        names[0], len(ta), names[1], len(tb), blocks, sum(n for _, _, n in sm.get_matching_blocks())))
    return blocks


def compare_logs(la, lb, names=("A", "B"), write=print):
    """la, lb: (records, faults) each. Returns faults plus differing blocks; every fault is written."""
    faults = 0
    for name, (_, fs) in zip(names, (la, lb)):
        for f in fs:
            write("fault %s: %s" % (name, f))
        faults += len(fs)
    blocks = compare(la[0], lb[0], names, write)
    if faults:
        write("faults: %d (each counts as a difference)" % faults)
    return faults + blocks


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("reference")
    ap.add_argument("other")
    ap.add_argument("--names", nargs=2, default=("reference", "other"))
    a = ap.parse_args(argv)
    try:
        la, lb = load(a.reference), load(a.other)
    except OSError as e:
        print("cannot read a log: %s" % e)
        return 2
    for name, (recs, faults) in zip(a.names, (la, lb)):
        if not recs and not faults:
            print("the %s log holds nothing" % name)
            return 2
    return 1 if compare_logs(la, lb, tuple(a.names)) else 0


if __name__ == "__main__":
    sys.exit(main())
