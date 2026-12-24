# WDMHOST.SYS when a registration is undone (hostctl.c, hostPrepare and
# hostRemove): hostctl_image_test.c over the functions themselves, then the
# same with one fault planted at a time.
# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
ALTERATIONS = (
    ("the image removed by its name", "    if (!hostImageOurs) return 1;\n", "", "there before stays"),
    ("an image that was there taken for this run's", "        hostImageOurs = !replace && placed == HC_PLACED;", "        hostImageOurs = !replace;", "there before stays"),
    ("a look at the disk believed in place of the move", "    int placed;\n    (void)context;\n    if (!to[0]", "    int placed, there = diskExists(NULL, to);\n    (void)context;\n    if (!to[0]", "there before stays",
     "        hostImageOurs = !replace && placed == HC_PLACED;", "        hostImageOurs = !there;"),
    ("this run's own left", "        hostImageOurs = !replace && placed == HC_PLACED;", "        ;", "this run placed goes"),
)


def between(source, start, end):
    at = source.index(start)
    return source[at:source.index(end, at)]


def run(folder, code):
    (folder / "hostctl_image_under_test.h").write_text(code, encoding="ascii")
    subprocess.run(shlex.split(os.environ.get("CC", "cc")) + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O1", "-Wno-unused-function", "-Wno-unused-parameter", "-Wno-unused-variable",
                   "-I", str(folder), str(SRC / "qa/hostctl_image_test.c"), "-o", str(folder / "test")], check=True)
    return subprocess.run([str(folder / "test")], capture_output=True, text=True, timeout=60)


def main():
    source = (SRC / "qa/hostctl.c").read_text(encoding="ascii")
    library = (SRC / "qa/hostctl_lib.h").read_text(encoding="ascii")
    unregister = between(source, "static int hostUnregister(int argc", "\n}\n")
    if "    hostImageOurs = 1;\n    result = HcHostUnregister(&hostOps, drivers);" not in unregister:
        print("host unregister does not remove the image it is asked to remove")
        return 1
    code = (between(library, "typedef struct {\n    void *context;\n    int (*makeTemp)", "static int HcPlaceLibrary(") +
            between(library, "typedef struct {\n    void *context;\n    int (*remove)(void *context, const char *path);\n    int (*open)", "/* WDMHOST's service is reserved") +
            between(library, "static int HcHostInstall(", "/* Drivers32 transactions") +
            between(source, "static int hostImageOurs;", "static int hostOpen(") +
            between(source, "static int sameImage(", "/* System32\\Drivers in FOLDER"))
    with tempfile.TemporaryDirectory() as name:
        folder = Path(name)
        done = run(folder, code)
        print(done.stdout.strip())
        if done.returncode:
            return 1
        caught = 0
        for what, old, new, told, *more in ALTERATIONS:
            altered = code
            for before, after in ((old, new), *zip(more[::2], more[1::2])):
                assert altered.count(before) == 1, (what, altered.count(before))
                altered = altered.replace(before, after)
            done = run(folder, altered)
            if done.returncode and told in done.stdout:
                caught += 1
            else:
                print("not caught:", what)
        print("hostctl_image_test: %d of %d altered copies caught" % (caught, len(ALTERATIONS)))
        return caught != len(ALTERATIONS)


if __name__ == "__main__":
    sys.exit(main())
