"""Check that zone, timer and registry alterations fail the step 9 tests.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import subprocess
import sys
import tempfile

from wdxp_step1_alter import CC, FLAGS, SRC, check


def header_case(directory, path, before, after):
    source = SRC / path
    content = source.read_text(encoding="ascii")
    assert content.count(before) == 1, path
    altered = directory / source.name
    altered.write_text(content.replace(before, after), encoding="ascii")
    probe = directory / "headers"
    subprocess.run([*CC, *FLAGS, "-m32", "-I" + str(directory),
                    "-I" + str(SRC / "kernel"), "-I" + str(SRC / "host"),
                    "-I" + str(SRC / "qa/wkw120_host"),
                    str(SRC / "qa/wdxp_step9_test.c"), "-o", str(probe)], check=True)
    run = subprocess.run([str(probe)], cwd=directory, capture_output=True, text=True)
    assert run.returncode and "Assertion" in run.stderr, (path, run)
    altered.unlink()


def selftest():
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        header_case(directory, "kernel/wdxpreinit.h", "if (scope) {",
                    "if (scope) { routine(driver, context, 1);")
        header_case(directory, "kernel/wdxpreinit.h", "if (scope.BootAllowed || overlapping",
                    "if (overlapping")
        header_case(directory, "kernel/wdxpzone.h", "at < used", "at + zone->BlockSize < used")
        header_case(directory, "host/hxptimer.h", "if (period) return STATUS_NOT_SUPPORTED;", "(void)period;")
        subprocess.run([sys.executable, str(SRC / "installer/mkw120sys.py"),
                        "--out", str(directory)], capture_output=True, check=True)
        generated = directory / "wkw120vxdlist.c"
        subprocess.run([sys.executable, "-I", "-B", str(SRC / "installer/wkw120list.py"),
                        str(generated)], check=True)
        kit = SRC / "qa/wkw120_host"
        flags = ["-D_NTDDK_", "-DWK_W120_REMOVE", "-DWKW120_TEST_HOOKS", "-DWK_W600_98", "-DWK_HOST_TEST", "-DWK_AVS_QUALIFICATION",
                 "-DWK_AVS_QEMU_MAP98", "-include", str(kit / "ntddk.h"),
                 "-I" + str(kit), "-I" + str(SRC / "include"), "-pthread"]
        helpers = (directory / "wkw120tab.c", generated, "kernel/wkw120mem.c", "kernel/wkw120opt.c", "kernel/wkw120mdl2k.c",
                   "kernel/wkw120vxd.c", "kernel/wdm600.c", "kernel/wdmcpu.c",
                   "kernel/wdxpversion.c", "kernel/wdmrtl.c", "kernel/wdmsvc.c", "kernel/wdmpower.c", "kernel/wdmext.c", "kernel/wdmrange.c",
                   "kernel/wdmsd.c", "kernel/bitmap.c", "kernel/csq.c", "kernel/remove_lock.c", "kernel/wdremovedbg.c",
                   "kernel/memory.c", "host/hmathc.c")
        close = "    ZwClose(key);\n    return STATUS_SUCCESS;\n}"
        for label, original, altered, diagnostic in (
            ("control", None, None, None),
            ("leaked key", close, "    return STATUS_SUCCESS;\n}", "closedCount == closes + 1"),
        ):
            check(directory, label, "wkw120.c", original, altered, "wkw120_test.c", flags,
                  helpers=helpers, failure=diagnostic)
    print("wdxp_step9_alter: early reinit, zone last block, NT 3.51 timer period, registry handle close caught")


if __name__ == "__main__":
    selftest()
