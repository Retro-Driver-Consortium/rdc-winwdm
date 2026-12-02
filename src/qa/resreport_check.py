#!/usr/bin/env python3
"""Check the lines of WKRRA.SYS, WKRRB.SYS and WKRRC.SYS (src/qa/resreport_drv.c)
against the answers of design record 0064 section 2.

  resreport_check.py LOG        LOG: a debug console log (or C:\\RRES.TXT) holding the lines
                                "RR <role><number> <status> <conflict>"
  resreport_check.py selftest   the checks run over made-up logs, each altered

Prints PASS or FAIL for every call and exits 0 when all of the 44 calls match.
Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import re
import sys

OK, BAD = "00000000", "C0000018"

# id -> (status, conflict flag, what the call shows)
EXPECTED = [
    ("A01", OK, "0", "a claim"),
    ("A02", OK, "0", "a new list replaces the first"),
    ("A03", OK, "0", "the device's list, the same range, the same owner"),
    ("A04", OK, "0", "release"),
    ("A10", BAD, "1", "keyboard port is the system's"),
    ("A11", BAD, "1", "interrupt controller ports are the system's"),
    ("A12", BAD, "1", "keyboard interrupt is the system's"),
    ("A13", BAD, "1", "floppy DMA channel is the system's"),
    ("A14", BAD, "1", "video memory is the system's"),
    ("A15", OK, "1", "overridden: claimed, conflict reported"),
    ("A16", OK, "0", "release"),
    ("A20", OK, "0", "mixed list of ports and an interrupt"),
    ("A21", OK, "0", "the device's memory and DMA"),
    ("B01", OK, "0", "the range A replaced is free"),
    ("B02", OK, "0", "release"),
    ("B03", BAD, "1", "A's exclusive range"),
    ("B04", OK, "1", "overridden"),
    ("B05", OK, "0", "release"),
    ("B06", BAD, "1", "inside A's range"),
    ("B07", OK, "0", "the first port after A's range"),
    ("B08", OK, "0", "release"),
    ("B10", OK, "0", "shared with a shared claim"),
    ("B11", OK, "0", "release"),
    ("B12", BAD, "1", "exclusive against a shared claim"),
    ("B13", BAD, "1", "driver exclusive against another driver"),
    ("B14", BAD, "1", "shared against a driver exclusive claim"),
    ("B15", BAD, "1", "A's interrupt, exclusive"),
    ("B16", BAD, "1", "A's exclusive interrupt, shared"),
    ("B17", OK, "0", "release"),
    ("B18", BAD, "1", "A's device memory"),
    ("B19", BAD, "1", "A's device DMA channel"),
    ("B20", OK, "0", "B's own claim"),
    ("B21", BAD, "1", "a failed replace"),
    ("B30", BAD, "1", "detection against A's claim"),
    ("B31", OK, "0", "detection of a free range"),
    ("B32", BAD, "1", "detection against A's claim, again"),
    ("B33", OK, "0", "usage for what the driver detected, as the device's list"),
    ("B34", OK, "0", "detection released"),
    ("B35", OK, "0", "detection left held"),
    ("C01", BAD, "1", "the failed replace kept B's driver list"),
    ("C02", BAD, "1", "B's device list"),
    ("C03", BAD, "1", "B's detection claim against a usage report"),
    ("C04", BAD, "1", "B's detection claim against a detection"),
    ("C05", BAD, "1", "A's claim, once more"),
]


def read(text):
    return {m.group(1): (m.group(2).upper(), m.group(3))
            for m in re.finditer(r"^RR ([ABC][0-9]{2}) ([0-9A-Fa-f]{8}) ([-01])\s*$", text, re.M)}


def check(text):
    got = read(text)
    rows, ok = [], True
    for ident, status, conflict, what in EXPECTED:
        have = got.get(ident)
        good = have == (status, conflict)
        ok = ok and good
        rows.append(("PASS" if good else "FAIL", ident, what,
                     "" if good else "expected %s %s, got %s" % (status, conflict, " ".join(have) if have else "no line")))
    return ok, rows


def selftest():
    good = "".join("RR %s %s %s\r\n" % (i, s, c) for i, s, c, _ in EXPECTED)
    wrong = 0
    ok, _ = check(good)
    if not ok:
        print("selftest: the made-up good log failed")
        wrong += 1
    for i, (ident, status, conflict, _) in enumerate(EXPECTED):
        for alt in (("RR %s %s %s" % (ident, status, conflict),
                     "RR %s %s %s" % (ident, OK if status == BAD else BAD, conflict)),
                    ("RR %s %s %s" % (ident, status, conflict),
                     "RR %s %s %s" % (ident, status, "0" if conflict == "1" else "1")),
                    ("RR %s %s %s" % (ident, status, conflict), "")):
            text = good.replace(alt[0], alt[1], 1)
            if check(text)[0]:
                print("selftest: altering %s was not caught" % ident)
                wrong += 1
    print("selftest: %d calls, %d wrong" % (len(EXPECTED), wrong))
    return 1 if wrong else 0


def main(argv):
    if len(argv) == 2 and argv[1] == "selftest":
        return selftest()
    if len(argv) != 2:
        print(__doc__)
        return 2
    with open(argv[1], "rb") as f:
        text = f.read().decode("latin-1").replace("\r\n", "\n")
    ok, rows = check(text)
    for r in rows:
        print("%s  %s  %s  %s" % r)
    print("%s: %d of %d calls match" % ("PASS" if ok else "FAIL", sum(1 for r in rows if r[0] == "PASS"), len(rows)))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
