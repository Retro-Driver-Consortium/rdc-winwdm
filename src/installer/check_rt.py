"""Check that WINWDM's Win16 and Win32 programs link nothing of Open Watcom's
library (docs/roadmap.md, task 0.10; design record 0023, section 5.2).

    python3 installer/check_rt.py [--root SRC] [--library NAME] MAP...
    python3 installer/check_rt.py selftest

Reads each Open Watcom link map, as the linker wrote it from SRC (default:
the current folder). Every module the map lists must be an object file of
SRC/build (this build's own) or a module of the project's run time,
wkrt32.lib or wkrt16.lib of SRC/build; a module taken from any other
library, or an object from anywhere else (a start-up object of a compiler,
say), is a failure. Every library in "Libraries Used" must be the run
time's or one the map takes no module from (an import library: it gives
imported names only). Prints one line per map and exits 1 on any failure.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import posixpath
import re
import sys

RUNTIME = {"wkrt32.lib", "wkrt16.lib"}


def norm(path, base):
    path = path.replace("\\", "/")
    if not posixpath.isabs(path) and not re.match(r"^[A-Za-z]:/", path):
        path = posixpath.join(base, path)
    return posixpath.normpath(path)


def leaf(path):
    return posixpath.basename(path.replace("\\", "/")).lower()


def check(text, base, extra=()):
    """Return (modules, libraries, faults) for one map's text, its paths
    resolved against base, the folder the linker ran in; extra are further
    project libraries (--library) allowed beside the run time's."""
    faults = []
    build = posixpath.join(posixpath.normpath(base), "build") + "/"
    allowed = RUNTIME | set(extra)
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
        ours = norm(container, base).startswith(build)
        if name.endswith(".lib") or (name.endswith(".a") and name in allowed):
            taken.add(name)
            if name not in allowed or not ours:
                faults.append("module taken from library " + container)
        elif not name.endswith(".obj"):
            faults.append("module from " + container)
        elif not ours:
            faults.append("object from outside this build: " + container)
    for library in used:
        name = leaf(library)
        if name not in allowed and name in taken:
            faults.append("library gives modules: " + library)
    return modules, used, faults


SAMPLE = """\
Module: build/rt/con32.obj(build/rt/con32.obj)
Module: /x/src/build/obj/NT3/SETUP/gui.obj(/x/src/build/obj/NT3/SETUP/gui.obj)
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
        (SAMPLE % ("Module: /w/lib386/nt/cstrt386.obj(cstrt386.obj)", ""), 1),
        (SAMPLE % ("Module: /w/lib386/nt/wkrt32.lib(strlen)", ""), 1),
        (SAMPLE % ("Module: ../other/build/x.obj(x.obj)", ""), 1),
        ("no map here", 1),
    ]
    bad = 0
    for i, (text, want) in enumerate(cases):
        got = len(check(text, "/x/src")[2])
        if got != want:
            print("check_rt selftest case %d: %d faults, want %d" % (i, got, want))
            bad += 1
    if check("Module: C:\\src\\build\\audio.obj(audio.obj)", "C:/src")[2]:
        print("check_rt selftest: absolute Windows object in the build")
        bad += 1
    print("check_rt selftest: %d cases, %d failures" % (len(cases) + 1, bad))
    return 1 if bad else 0


def main(argv):
    if argv == ["selftest"]:
        return selftest()
    root = "."
    if argv[:1] == ["--root"] and len(argv) > 1:
        root, argv = argv[1], argv[2:]
    extra = []
    while argv[:1] == ["--library"] and len(argv) > 1:
        extra.append(argv[1])
        argv = argv[2:]
    if not argv:
        print(__doc__.strip().splitlines()[2])
        return 2
    import os
    base = os.path.abspath(root).replace("\\", "/")
    failed = 0
    for path in argv:
        with open(path, encoding="latin-1") as f:
            modules, used, faults = check(f.read(), base, extra)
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
