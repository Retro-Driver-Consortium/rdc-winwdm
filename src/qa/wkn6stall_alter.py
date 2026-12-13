"""Check that wkn6load9x_test catches regressions of the routed image's stall form.

Record 0119, amendment "Stall polls at PASSIVE_LEVEL": each altered copy of
src/ndis/wkn6load9x.c is built into the loader's host test, and each altered
copy of src/ndis/wkn6sys.c into the 98-family glue's test; each must fail.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import os
import shlex
import shutil
import subprocess
import sys
import tempfile

SRC = Path(__file__).resolve().parents[1]
CC = shlex.split(os.environ.get("CC", "cc"))
FLAGS = ["-std=c99", "-Wall", "-Wextra", "-Werror", "-O2", "-fshort-wchar"]
LOADER = "wkn6load9x.c"

CASES = (
    # No wait: the poll spins as before.
    ("    KeDelayExecutionThread(KernelMode, FALSE, &interval);\n}", "    (void)interval;\n}"),
    # The resolver entry dropped: the companion's native stall is bound.
    ("        { NULL, NULL, 0, localStallImport, NULL },\n", ""),
    # Waiting above PASSIVE_LEVEL.
    ("    if (stallQuiet || KeGetCurrentIrql() != PASSIVE_LEVEL) {",
     "    if (stallQuiet || KeGetCurrentIrql() > DISPATCH_LEVEL) {"),
    # The stall itself skipped on the passive path.
    ("    before = KeQueryInterruptTime();\n    KeStallExecutionProcessor(microseconds);",
     "    before = KeQueryInterruptTime();"),
    # A gap of exactly 1 ms taken as the end of the run.
    ("before - stallRunEnd > STALL_RUN_GAP", "before - stallRunEnd >= STALL_RUN_GAP"),
    # A run that never ends at a gap.
    ("before < stallRunEnd || before - stallRunEnd > STALL_RUN_GAP", "before < stallRunEnd"),
    # Only the clock counts.
    ("after - stallRunStart >= STALL_RUN_LIMIT || stallRunSum >= STALL_RUN_LIMIT",
     "after - stallRunStart >= STALL_RUN_LIMIT"),
    # The run kept after the wait.
    ("    stallRunOpen = 0;\n    interval.QuadPart", "    interval.QuadPart"),
    # A wait of another length.
    ("#define STALL_YIELD_INTERVAL (-10000)", "#define STALL_YIELD_INTERVAL (-100000)"),
    # The resolver answering every module's name.
    ("!sameName(module, \"hal.dll\") || ", "!module || "),
    # NdisStallExecution's form not the same form.
    ("void WkN6Sys9xStall(ULONG microseconds)\n{\n    localStallExecutionProcessor(microseconds);",
     "void WkN6Sys9xStall(ULONG microseconds)\n{\n    KeStallExecutionProcessor(microseconds);"),
    # Quiet not checked.
    ("    if (stallQuiet || KeGetCurrentIrql() != PASSIVE_LEVEL) {", "    if (KeGetCurrentIrql() != PASSIVE_LEVEL) {"),
    # Quiet never set.
    ("    stallQuiet = quiet ? 1 : 0;", "    (void)quiet;\n    stallQuiet = 0;"),
)

GLUE = "wkn6sys.c"
GLUE_CASES = (
    # The glue's NdisStallExecution back on the system's stall.
    ("    WkN6Sys9xStall(microseconds);\n}", "    KeStallExecutionProcessor(microseconds);\n}"),
    # The image's shutdown called without the quiet hold.
    ("        WkN6Sys9xStallQuiet(1);\n", ""),
    # The hold left on after the shutdown.
    ("        WkN6Sys9xStallQuiet(0);\n", ""),
)


def build(root, loader_text):
    """The test at root/qa, the loader at root/ndis; every other include from SRC."""
    (root / "qa").mkdir(exist_ok=True)
    (root / "ndis").mkdir(exist_ok=True)
    shutil.copyfile(SRC / "qa/wkn6load9x_test.c", root / "qa/wkn6load9x_test.c")
    (root / "ndis" / LOADER).write_text(loader_text, encoding="ascii")
    objects = []
    for name in ("wkcng", "wkcngalg", "wkcngtab"):
        obj = root / (name + ".o")
        if not obj.exists():
            subprocess.run([*CC, "-DWK_HOST_TEST", "-I" + str(SRC / "qa/cng_host"), *FLAGS, "-c",
                            str(SRC / "kernel" / (name + ".c")), "-o", str(obj)], check=True)
        objects.append(str(obj))
    image = root / "wkn6load9x_test"
    subprocess.run([*CC, *FLAGS, "-I" + str(SRC / "qa/wkndis_host"), "-I" + str(SRC / "qa"),
                    "-I" + str(SRC / "ndis"), str(root / "qa/wkn6load9x_test.c"),
                    str(SRC / "kernel/pebind.c"), str(SRC / "rt/rtsha256.c"), *objects,
                    "-o", str(image)], check=True)
    return subprocess.run([str(image)], cwd=root, capture_output=True, timeout=120)


def build_glue(root, glue_text):
    """The 98-family glue test (mk/ndis.mk, build/wkn6sys9x_test) over root/ndis/wkn6sys.c."""
    (root / "qa").mkdir(exist_ok=True)
    (root / "ndis").mkdir(exist_ok=True)
    for name in ("wkn6sys9x_test.c", "wkn6sys_test.c"):
        shutil.copyfile(SRC / "qa" / name, root / "qa" / name)
    (root / "ndis" / GLUE).write_text(glue_text, encoding="ascii")
    image = root / "wkn6sys9x_test"
    subprocess.run([*CC, *FLAGS, "-DWK6SYS_TEST", "-DWKN6_NDIS50", "-DWKN6_ROUTE_9X",
                    "-I" + str(SRC / "qa/wkndis_host"), "-I" + str(SRC / "qa"), "-I" + str(SRC / "ndis"),
                    str(root / "qa/wkn6sys9x_test.c"), str(SRC / "ndis/ndis6pure.c"), "-o", str(image)],
                   check=True)
    # The library catalogue is read from src (qa/wkn6_library_test.h).
    return subprocess.run([str(image)], cwd=SRC, capture_output=True, timeout=300)


def selftest():
    original = (SRC / "ndis" / LOADER).read_text(encoding="ascii")
    with tempfile.TemporaryDirectory(prefix="wkn6stall-") as temporary:
        root = Path(temporary)
        build(root, original).check_returncode()
        for before, after in CASES:
            assert original.count(before) == 1, before
            result = build(root, original.replace(before, after))
            assert result.returncode != 0, before
        glue = (SRC / "ndis" / GLUE).read_text(encoding="ascii")
        glue_root = root / "glue"
        glue_root.mkdir()
        build_glue(glue_root, glue).check_returncode()
        for before, after in GLUE_CASES:
            assert glue.count(before) == 1, before
            result = build_glue(glue_root, glue.replace(before, after))
            assert result.returncode != 0, before
    print("wkn6stall_alter: %d altered copies caught" % (len(CASES) + len(GLUE_CASES)))


if __name__ == "__main__":
    if sys.argv[1:] != ["selftest"]:
        raise SystemExit("usage: wkn6stall_alter.py selftest")
    selftest()
