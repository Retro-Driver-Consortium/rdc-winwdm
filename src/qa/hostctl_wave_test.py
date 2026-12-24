# The place of WDMWAVE.DLL (hostctl.c, placeWaveDll): hostctl_wave_test.c over
# the function itself, then the same with one fault planted at a time.
# Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
# SPDX-License-Identifier: GPL-2.0-or-later
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
UNDER = "hostctl_wave_under_test.h"
ALTERATIONS = (
    ("the DLL in use moved to a name that is taken", "        if (GetFileAttributes(old) == 0xFFFFFFFF && GetLastError() == ERROR_FILE_NOT_FOUND) return 1;", "        return 1;", "an earlier one is replaced"),
    ("a file beside it taken for its content", "        if (GetFileAttributes(old) == 0xFFFFFFFF && GetLastError() == ERROR_FILE_NOT_FOUND) return 1;",
     "        if (GetFileAttributes(old) == 0xFFFFFFFF) return 1;\n        if (ourWave(old)) return swapRemove(NULL, old);", "make them ours"),
    ("a stage under a name of the DLL's", "    if (!diskMakeTemp(NULL, folder, stage)) return 0;", "    strcpy(stage, to);\n    strcpy(strrchr(stage, '.') + 1, \"NEW\");", "stay when they are another's"),
    ("a name for the old one asked for before it is needed", "    if (f->replace(f->context, stage, to)) return HC_SWAP_DONE;",
     "    if (!f->spare(f->context, to, old)) goto failed;\n    if (f->replace(f->context, stage, to)) return HC_SWAP_DONE;", "needs no other name"),
    ("another's DLL replaced", "else if (!ourWave(to) || (waveKeep && !waveUnnamed(to)))", "else if (waveKeep && !waveUnnamed(to))", "no other program's"),
    ("a DLL in use replaced", "else if (!ourWave(to) || (waveKeep && !waveUnnamed(to)))", "else if (!ourWave(to))", "that an entry names"),
    ("one that came meanwhile replaced", "        swapRemove(NULL, stage);\n        return 0;\n", "        swapRemove(NULL, stage);\n", "came meanwhile"),
)


def between(source, start, end):
    at = source.index(start)
    return source[at:source.index(end, at)]


def run(folder, code):
    (folder / UNDER).write_text(code, encoding="ascii")
    subprocess.run(shlex.split(os.environ.get("CC", "cc")) + ["-std=c11", "-Wall", "-Wextra", "-Werror", "-O1", "-Wno-unused-function", "-I", str(folder), "-I", str(SRC / "qa"),
                   str(SRC / "qa/hostctl_wave_test.c"), "-o", str(folder / "test")], check=True)
    return subprocess.run([str(folder / "test")], capture_output=True, text=True, timeout=60)


def main():
    source = (SRC / "qa/hostctl.c").read_text(encoding="ascii")
    library = (SRC / "qa/hostctl_lib.h").read_text(encoding="ascii")
    code = (between(library, "typedef struct {\n    void *context;\n    int (*same)(void *context, const char *a", "\n}\n\n") + "\n}\n" +
            between(source, "static int swapSame(", "/* The wave, MIDI and mixer entries of [Drivers32] and the one DLL") +
            between(source, "/* A free name beside WDMWAVE.DLL", "/* 1 the same file, 0 another one or none, -1 not known. */") +
            between(source, "/* 1 when an entry's VALUE is TO, by its name", "/* Under lockDrivers32, which other programs"))
    with tempfile.TemporaryDirectory() as name:
        folder = Path(name)
        done = run(folder, code)
        print(done.stdout.strip())
        if done.returncode:
            return 1
        caught = 0
        for what, old, new, told in ALTERATIONS:
            assert code.count(old) == 1, (what, code.count(old))
            done = run(folder, code.replace(old, new))
            if done.returncode and told in done.stdout:
                caught += 1
            else:
                print("not caught:", what)
        print("hostctl_wave_test: %d of %d altered copies caught" % (caught, len(ALTERATIONS)))
        return caught != len(ALTERATIONS)


if __name__ == "__main__":
    sys.exit(main())
