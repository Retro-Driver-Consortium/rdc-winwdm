"""Check that the test of record 0194's search fails on altered copies, and hold the lines that bind the four services.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
FILE = "host/hapcfind.h"
ALTERED = (
    ("the first of two places taken", "if (places != 1) return 0;", "if (!places) return 0;", "FAIL !WhApcFind"),
    ("one entry and exit are enough", "for (step = 0; step < 8; ++step)", "for (step = 0; step < 1; ++step)", "FAIL "),
    ("a count of any value", "(!value || value == (width == 4 ? 0xffffffffUL : 0xffUL))", "1", "FAIL "),
    ("a place that stays counts", "if (width == 4 ? whApcDword(thread + i) !=", "if (0 && width == 4 ? whApcDword(thread + i) !=", "FAIL "),
    ("the width not given back", "found->Width = (unsigned char)width;", "found->Width = 1;", "id.Width == width"),
    ("the last bytes not read", "for (i = 0; i + width <= WH_APC_BYTES; i += width) {\n        unsigned long", "for (i = 0; i + width < WH_APC_BYTES; i += width) {\n        unsigned long", "FAIL WhApcFind"),
)
BINDINGS = {
    "host/hio120.c": ("if (found && apcId && (place.Offset != apcId->Offset || place.Width != apcId->Width)) apcId = NULL;",
                      "else if (!found && apcId == &apcFound) apcId = NULL;", "else if (found && !apcId) { apcFound = place; apcId = &apcFound; }",
                      "if (!apcReady || apcAgain || apcEnter == nt31EnterCriticalRegion) break;",
                      "apcReady = (BOOLEAN)WhApcVerify(apcId,", "WhNtVersion >= 0x0400 ? 4 : 1,", "if ((apcId || (apcEnter && WhNtVersion >= 0x0350)) &&"),
    "host/hexport.c": ('if (sameImport(name, "KeSetTargetProcessorDpc")) return WhSingleTargetDpc();',),
    "host/hwdmwdf.c": ("return Wh600KmdfImportAllowed(TRUE, TRUE, active, active ? 0 : (int)WhProcessorCount(NULL)) ? (PVOID)keSetTargetProcessorDpc : NULL;",),
    "host/hwdm600.c": ("static VOID NTAPI poSetSystemWake(PIRP irp) { irp->Flags |= WH_600_SYSTEM_WAKE; }",
                       "BOOLEAN NTAPI poGetSystemWake(PIRP irp) { return (BOOLEAN)((irp->Flags & WH_600_SYSTEM_WAKE) != 0); }"),
}


def run(tree):
    image = tree / "probe"
    made = subprocess.run([*CC, "-std=c11", "-Wall", "-O2", str(tree / "qa/hapcfind_test.c"), "-o", str(image)], capture_output=True, text=True, timeout=300)
    if made.returncode:
        raise SystemExit("hapcfind_alter: a copy did not build\n" + made.stderr)
    return subprocess.run([str(image)], capture_output=True, text=True, timeout=120)


def selftest():
    for name, texts in BINDINGS.items():
        have = (SRC / name).read_text(encoding="ascii")
        for text in texts:
            if have.count(text) != 1:
                raise SystemExit("hapcfind_alter: %s does not hold once: %s" % (name, text))
    text = (SRC / FILE).read_text(encoding="ascii")
    with tempfile.TemporaryDirectory() as temp:
        tree = Path(temp)
        for name in (FILE, "qa/hapcfind_test.c"):
            (tree / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(SRC / name, tree / name)
        got = run(tree)
        if got.returncode:
            raise SystemExit("hapcfind_alter: the unaltered copy fails: " + got.stdout)
        for case, old, new, words in ALTERED:
            if text.count(old) != 1:
                raise SystemExit("hapcfind_alter: not one place for " + case)
            (tree / FILE).write_text(text.replace(old, new), encoding="ascii")
            got = run(tree)
            if got.returncode != 1 or words not in got.stdout:
                raise SystemExit("hapcfind_alter: %s: exit %d %s" % (case, got.returncode, got.stdout))
    print("hapcfind_alter: %d altered copies failed their checks, %d bindings held" % (len(ALTERED), sum(map(len, BINDINGS.values()))))


if __name__ == "__main__":
    sys.exit(selftest())
