"""Check that production memory changes cannot bypass cache or page ownership.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wdxp_step1_alter import SRC, check


def selftest():
    source, test = "vxd_mem.c", "vmm_mem_test.c"
    flags = ["-DWK_HOST_TEST", "-I" + str(SRC / "qa/vmm_mem_host"), "-I" + str(SRC / "include")]
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        check(directory, "memory control", source, None, None, test, flags)
        check(directory, "mismatched cache mode on release", source,
              "if (cache == MmCached && bytes)", "if (cache <= MmCached && bytes)",
              test, flags, failure="liveContiguous == 1 && nonPaged(owned)")
        check(directory, "foreign mapping freed", source,
              "if (contiguous[slot].Address == address &&",
              "if (contiguous[slot].Bytes && (!specifyBytes || contiguous[slot].Address == address) &&",
              test, flags, failure="liveContiguous == 1 && valid(owned) && nonPaged(owned)")
    print("wdxp_step5_alter: mismatched cache mode and foreign mapping free both caught")


if __name__ == "__main__":
    selftest()
