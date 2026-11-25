"""Check that WINWDM's Win16 and Win32 programs link nothing of Open Watcom's
library (docs/roadmap.md, task 0.10; design record 0023, section 5).

    python3 installer/check_rt.py MAP...
    python3 installer/check_rt.py selftest

Reads each Open Watcom link map. Every module the map lists must be an
object file named on the link line or a module of the project's run time
(rt/'s wkrt32.lib or wkrt16.lib); a module taken from any other library is a
failure. Every library in "Libraries Used" must be the run time's or one the
map takes no module from (an import library: it gives imported names only).
Prints one line per map and exits 1 on any failure.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import re
import sys
from pathlib import PurePosixPath

RUNTIME = {"wkrt32.lib", "wkrt16.lib"}


def leaf(path):
    return PurePosixPath(path.replace("\\", "/")).name.lower()


def check(text):
    """Return (modules, libraries, faults) for one map's text."""
    faults = []
    modules = re.findall(r"^Module: (.*)\((.*)\)\s*$", text, re.M)
    used = []
    section = re.search(r"\|\s+Libraries Used\s+\|\s*\n\s*\+-+\+\s*\n(.*?)(?:\n\s*\+-|\Z)", text, re.S)
    if section:
        used = [line.strip() for line in section.group(1).splitlines() if line.strip()]
    if not modules:
        faults.append("no module list (not an Open Watcom map?)")
    taken = set()
    for container, _ in modules:
        name = leaf(container)
        if name.endswith(".lib"):
            taken.add(name)
            if name not in RUNTIME:
                faults.append("module taken from library " + container)
        elif not name.endswith(".obj"):
            faults.append("module from " + container)
    for library in used:
        name = leaf(library)
        if name not in RUNTIME and name in taken:
            faults.append("library gives modules: " + library)
    return modules, used, faults


SAMPLE = """\
Module: build/rt/con32.obj(build/rt/con32.obj)
Module: build/hostctl.obj(build/hostctl.obj)
Module: build/rt/wkrt32.lib(/x/src/rt/rtstr.c)
%s
                        +--------------------+
                        |   Libraries Used   |
                        +--------------------+

/w/lib386/nt/kernel32.lib
build/rt/wkrt32.lib
%s

                        +-----------------------+
"""


def selftest():
    cases = [
        (SAMPLE % ("", ""), 0),
        (SAMPLE % ("Module: /w/lib386/nt/clib3r.lib(strlen)", "/w/lib386/nt/clib3r.lib"), 2),
        (SAMPLE % ("Module: /w/lib386/cstrt.lib(cstrt386)", ""), 1),
        ("no map here", 1),
    ]
    bad = 0
    for i, (text, want) in enumerate(cases):
        got = len(check(text)[2])
        if got != want:
            print("check_rt selftest case %d: %d faults, want %d" % (i, got, want))
            bad += 1
    print("check_rt selftest: %d cases, %d failures" % (len(cases), bad))
    return 1 if bad else 0


def main(argv):
    if argv == ["selftest"]:
        return selftest()
    if not argv:
        print(__doc__.strip().splitlines()[2])
        return 2
    failed = 0
    for path in argv:
        with open(path, encoding="latin-1") as f:
            modules, used, faults = check(f.read())
        runtime = sum(1 for c, _ in modules if leaf(c) in RUNTIME)
        state = "FAIL" if faults else "ok"
        print("%s %s: %d modules (%d from the run time), libraries %s"
              % (state, path, len(modules), runtime, ", ".join(leaf(u) for u in used)))
        for fault in faults:
            print("  " + fault)
        failed |= bool(faults)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
