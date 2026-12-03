"""Check that the EOF regression test detects a skipped file size query.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import tempfile
from pathlib import Path

from wdxp_step1_alter import SRC, check


def selftest():
    flags = ["-DWK_HOST_TEST", "-I" + str(SRC / "include"), "-I" + str(SRC / "qa/vmm_file_host")]
    helpers = ("kernel/vxd_hio.c", "kernel/vxd_sched.c", "kernel/vxd_obj.c", "host/hmathc.c")
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        check(directory, "system file read control", "vxd_file.c", None, None,
              "vmm_file_test.c", flags, helpers=helpers)
        check(directory, "system file read skips size query", "vxd_file.c",
              "if (!write && length) {\n        /* Windows 95 leaves ECX",
              "if (FALSE) {\n        /* Windows 95 leaves ECX",
              "vmm_file_test.c", flags, helpers=helpers,
              failure="iosb.Status == cases[i].Status && iosb.Information == cases[i].Moved")
    print("vmm_file_alter: skipped file size query caught")


if __name__ == "__main__":
    selftest()
