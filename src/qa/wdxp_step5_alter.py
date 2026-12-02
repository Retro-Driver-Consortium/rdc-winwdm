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
        lookup_flags = ["-I" + str(SRC / "qa/vmm_hio_host"), "-I" + str(SRC / "include")]
        lookup_helpers = ("kernel/vxd_approx.c", "kernel/wdmcpu.c")
        check(directory, "ownership lookup control", "vxd_lookup.c", None, None,
              "vmm_approx_test.c", lookup_flags, helpers=lookup_helpers)
        check(directory, "98/Me ownership lookup exposed", "vxd_lookup.c",
              "if (vmmVersion != 0x0400 || halModule || !optedIn)",
              "if (vmmVersion < 0x0400 || halModule || !optedIn)",
              "vmm_approx_test.c", lookup_flags, helpers=lookup_helpers,
              failure="WkVxdXpMemoryLookup(laterVmm[i], FALSE, TRUE, owned) == NULL")
    print("wdxp_step5_alter: mismatched cache mode, foreign free and 98/Me opt-in binding caught")


if __name__ == "__main__":
    selftest()
