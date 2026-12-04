"""Build the supplicant library's console probe WPACHECK.EXE (design record
0036, sections 3.6 and 3.10, step 4; roadmap question 496). The library
libwkwpa.a is built by mk/wpaport.mk with the i686 MinGW-w64 GCC freestanding;
this script links it, with Open Watcom 2, into a console program with the run
time of src/rt, and runs the link map and import checks.

    python build_wpalib.py [--src DIR] [--out DIR] [--watcom DIR] [--nasm FILE]

The run time is built first by build_w32.py's W32 class (unchanged). The
program is wpa_check.c, compiled as gui.mk's W32CC compiles the programs and
linked as its W32_CON links a console program, with the archive, the run time
and the advapi32 import library (kernel32 the linker's "system nt" adds), each
path relative to src so that check_rt.py's map reads the modules as this
build's own. The link's map is held to check_rt.py with the archive allowed as
a project library, and the image to scripts/check-imports.py, whose list is
drafted here when it is missing.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from build_w32 import W32  # noqa: E402
from kits import tools_kit, tools_file  # noqa: E402
from check_i386 import check as check_i386  # noqa: E402

ALLOW_HEADER = (
    "# wpacheck.exe.allow: the imports of src/build/WPACHECK.EXE, the supplicant library's console probe\n"
    "# (scripts/check-imports.py; the format in README.md here). Drafted with check-imports.py --report from\n"
    "# the image built from source with the library of src/wpa and the run time of src/rt (design record 0036,\n"
    "# section 7, step 4). Whether the systems it runs on export each name is not read by this check\n"
    "# (README.md here).\n"
)


def draft_allow(root, exe):
    """Write scripts/imports/wpacheck.exe.allow from the image's imports, when
    it is not already there."""
    path = os.path.join(root, "scripts", "imports", "wpacheck.exe.allow")
    if os.path.isfile(path):
        return path
    import subprocess
    check = os.path.join(root, "scripts", "check-imports.py")
    r = subprocess.run([sys.executable, "-B", check, "--report", exe],
                       cwd=root, stdout=subprocess.PIPE)
    rows = [line for line in r.stdout.decode("ascii").splitlines() if "!" in line]
    with open(path, "w", newline="") as f:
        f.write(ALLOW_HEADER)
        f.write("\n")
        for row in rows:
            f.write(row + "\n")
    return path


def main(argv):
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    root = os.path.dirname(here)
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--src", default=here)
    p.add_argument("--out", default=None)
    p.add_argument("--watcom", default=os.environ.get("WATCOM") or tools_kit(["watcom"], "h/stdio.h"))
    p.add_argument("--nasm", default=os.environ.get("WK_NASM") or tools_file("nasm/nasm.exe"))
    a = p.parse_args(argv)
    if a.out is None:
        a.out = os.path.join(a.src, "build")
    if not os.path.isfile(os.path.join(a.watcom, "h", "stdio.h")):
        print("build_wpalib: no Open Watcom 2 tree at %r" % a.watcom)
        return 1
    if not (a.nasm and os.path.isfile(a.nasm)):
        print("build_wpalib: no NASM at %r" % a.nasm)
        return 1
    b = W32(a.src, a.out, a.watcom, a.nasm)
    rt = b.runtime()
    obj = os.path.join(a.out, "wpa_check.obj")
    b.cc("wpa-check", os.path.join("qa", "wpa_check.c"), obj, ["-wx", "-we", "-i=wpa/port"])
    archive = os.path.join(a.out, "wpa", "libwkwpa.a")
    if not os.path.isfile(archive):
        print("build_wpalib: %s is missing: build it with make build/wpa/libwkwpa.a first" % archive)
        return 1
    exe = os.path.join(a.out, "WPACHECK.EXE")
    # W32_CON of gui.mk, but with every path relative to src, so that the map
    # check_rt.py reads names the modules as this build's own (its paths
    # resolve against src; an absolute Windows path would not).
    rel = lambda path: os.path.relpath(path, a.src).replace(os.sep, "/")
    b.run("WPACHECK-link", [b.tool("wlink"), "system", "nt", "option",
                            "quiet,nodefaultlibs,dosseg", "runtime", "console=3.10",
                            "option", "start=_cstart_", "file", rel(os.path.join(a.out, "rt", "con32.obj")),
                            "name", rel(exe), "option", "map=" + rel(os.path.splitext(exe)[0]) + ".map",
                            "file", rel(obj), "library",
                            ",".join([rel(rt), rel(archive), "advapi32"])])
    b.run("wpa-check-rt", [sys.executable, "-B", "installer/check_rt.py", "--root", a.src,
                          "--library", "libwkwpa.a", os.path.join(a.out, "WPACHECK.map")])
    draft_allow(root, exe)
    b.run("wpa-check-imports", [sys.executable, "-B", os.path.join(root, "scripts", "check-imports.py"),
                                exe])
    if check_i386(exe):
        return 1
    print("build_wpalib: WPACHECK.EXE linked; check_rt, check-imports and check_i386 passed")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
