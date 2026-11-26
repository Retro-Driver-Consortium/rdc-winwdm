"""The WDM 1.20 pairs each system with a WDM of its own lacks (design record 0039, section 2).

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later

A read-only comparison. The 466 (module, name) pairs of the XP DDK's wdm.lib
(docs/testing/wdm-120-surface/wdm120-surface.csv, columns Module and Name)
are set beside:

  --catalog9x FILE  rdc-usb-windows' docs/gap-analysis/wdm9x.csv: columns
                    module, name and one per system, each cell the VxD that
                    registers the pair there or "missing"; the systems read
                    are 98 FE, 98 SE and ME
  --catalog2k DIR   a folder of Windows 2000 export lists, one subfolder per
                    build (w2k-rtm, w2k-sp1, w2k-sp3, w2k-sp4), each holding
                    <module>.exp files of one exported name a line: ntoskrnl.exp
                    for NTOSKRNL.EXE, hal.exp for HAL.DLL

The module is compared case-insensitively, by its name without the
extension for the 2000 lists. For each system it prints the number of the
surface's pairs that system lacks.

Usage, from src/:
  python3 qa/native_surface.py --catalog9x WDM9X.CSV --catalog2k DIR [--surface CSV]
  python3 qa/native_surface.py selftest      (or --self-test)
"""
import argparse
import csv
import os
import sys

SYSTEMS_9X = ("98 FE", "98 SE", "ME")
BUILDS_2K = ("w2k-rtm", "w2k-sp1", "w2k-sp3", "w2k-sp4")
HERE = os.path.dirname(os.path.abspath(__file__))
SURFACE = os.path.join(HERE, "..", "..", "docs", "testing", "wdm-120-surface", "wdm120-surface.csv")


def stem(module):
    return os.path.splitext(module)[0].lower()


def read_surface(path):
    with open(path, newline="", encoding="ascii") as f:
        return [(r["Module"].lower(), r["Name"]) for r in csv.DictReader(f)]


def read_9x(path):
    """{system: set of (module, name) present}"""
    have = {s: set() for s in SYSTEMS_9X}
    with open(path, newline="", encoding="ascii") as f:
        for r in csv.DictReader(f):
            for s in SYSTEMS_9X:
                if r[s].strip() and r[s].strip() != "missing":
                    have[s].add((r["module"].lower(), r["name"]))
    return have


def read_2k(folder):
    """{build: set of (module stem, name) exported}"""
    have = {}
    for b in BUILDS_2K:
        d = os.path.join(folder, b)
        if not os.path.isdir(d):
            raise SystemExit("native_surface: no %s" % d)
        names = set()
        for fn in sorted(os.listdir(d)):
            if fn.lower().endswith(".exp"):
                with open(os.path.join(d, fn), encoding="ascii") as f:
                    for line in f:
                        n = line.strip()
                        if n and not n.startswith("#"):
                            names.add((stem(fn), n))
        have[b] = names
    return have


def absent(surface, have, by_stem=False):
    key = (lambda m, n: (stem(m), n)) if by_stem else (lambda m, n: (m, n))
    return {s: sum(1 for m, n in surface if key(m, n) not in present) for s, present in have.items()}


def report(surface, have9x, have2k):
    lines = ["pairs %d" % len(surface)]
    a9 = absent(surface, have9x)
    a2 = absent(surface, have2k, by_stem=True)
    lines += ["%s absent %d" % (s, a9[s]) for s in SYSTEMS_9X]
    lines += ["%s absent %d" % (b, a2[b]) for b in BUILDS_2K]
    return lines


def selftest():
    import tempfile
    with tempfile.TemporaryDirectory() as t:
        sur = os.path.join(t, "s.csv")
        with open(sur, "w", newline="") as f:
            f.write("Module,Name\r\nNTOSKRNL.EXE,IoA\r\nNTOSKRNL.EXE,IoB\r\nHAL.DLL,KeF\r\n")
        c9 = os.path.join(t, "9x.csv")
        with open(c9, "w", newline="") as f:
            f.write("module,name,98 FE,98 SE,ME\r\n"
                    "ntoskrnl.exe,IoA,ntkern.vxd,ntkern.vxd,ntkern.vxd\r\n"
                    "ntoskrnl.exe,IoB,missing,ntkern.vxd,ntkern.vxd\r\n"
                    "ntoskrnl.exe,KeF,ntkern.vxd,ntkern.vxd,ntkern.vxd\r\n"
                    "hal.dll,KeF,missing,missing,vtd.vxd\r\n")
        for b, names in (("w2k-rtm", {"ntoskrnl": "IoA", "hal": ""}), ("w2k-sp1", {"ntoskrnl": "IoA\nIoB", "hal": "KeF"}),
                         ("w2k-sp3", {"ntoskrnl": "IoB\n# a comment", "hal": "KeF"}), ("w2k-sp4", {"NTOSKRNL": "IoA\nIoB\nKeF"})):
            os.makedirs(os.path.join(t, b))
            for m, text in names.items():
                with open(os.path.join(t, b, m + ".exp"), "w") as f:
                    f.write(text + "\n")
        got = report(read_surface(sur), read_9x(c9), read_2k(t))
    want = ["pairs 3", "98 FE absent 2", "98 SE absent 1", "ME absent 0",
            "w2k-rtm absent 2", "w2k-sp1 absent 0", "w2k-sp3 absent 1", "w2k-sp4 absent 1"]
    if got != want:
        print("native_surface selftest FAILED: %r != %r" % (got, want))
        sys.exit(1)
    print("native_surface selftest passed")


def main(argv):
    if argv[1:] in (["selftest"], ["--self-test"]):
        selftest()
        return 0
    ap = argparse.ArgumentParser(description="WDM 1.20 pairs absent on each system")
    ap.add_argument("--catalog9x", required=True)
    ap.add_argument("--catalog2k", required=True)
    ap.add_argument("--surface", default=SURFACE)
    a = ap.parse_args(argv[1:])
    for line in report(read_surface(a.surface), read_9x(a.catalog9x), read_2k(a.catalog2k)):
        print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
