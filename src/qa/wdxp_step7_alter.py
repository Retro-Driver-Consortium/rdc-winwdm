"""Exercise altered attached-process and version-condition paths.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import subprocess
import sys
import tempfile

from wdxp_step1_alter import SRC, check


def selftest():
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        check(directory, "version conditions control", "wdxpversion.c", None, None,
              "wdxpversion_test.c", [])
        check(directory, "compare minor after the major decided the match", "wdxpversion.c",
              "            ordered = 1;\n            break;", "            ordered = 1;",
              "wdxpversion_test.c", [])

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
                   "kernel/wdxpversion.c", "kernel/wdmrtl.c", "kernel/wdmsvc.c", "kernel/wdmpower.c",
                   "kernel/wdmext.c", "kernel/wdmrange.c", "kernel/wdmsd.c", "kernel/bitmap.c",
                   "kernel/csq.c", "kernel/remove_lock.c", "kernel/wdremovedbg.c", "kernel/memory.c", "host/hmathc.c")
        check(directory, "2000 identity and version resolver control", "wkw120.c",
              None, None, "wkw120_test.c", flags, helpers=helpers)
        check(directory, "attached process incorrectly replaced by creator ID", "wkw120.c",
              "RtlInitUnicodeString(&alias, process);",
              "RtlInitUnicodeString(&alias, process);\n"
              "                { static const WCHAR creator[] = "
              "{ 'P','s','G','e','t','C','u','r','r','e','n','t','P','r','o','c','e','s','s','I','d',0 }; "
              "RtlInitUnicodeString(&alias, creator); }",
              "wkw120_test.c", flags, helpers=helpers, failure="process == currentProcessFixture")
        check(directory, "native version availability bypasses opt in", "wkw120.c",
              'opted && WkW120PsGetVersion && WkW120NameIs(name, "RtlVerifyVersionInfo")',
              'WkW120PsGetVersion && WkW120NameIs(name, "RtlVerifyVersionInfo")',
              "wkw120_test.c", flags, helpers=helpers, failure="lookup(&verifyName) == NULL")
        check(directory, "option cannot replace a missing version provider", "wkw120.c",
              'opted && WkW120PsGetVersion && WkW120NameIs(name, "RtlVerifyVersionInfo")',
              'opted && WkW120NameIs(name, "RtlVerifyVersionInfo")',
              "wkw120_test.c", flags, helpers=helpers, failure="lookup(&verifyName) == NULL")
    print("wdxp_step7_alter: attached process alias, version hierarchy and capability gates caught")


if __name__ == "__main__":
    selftest()
