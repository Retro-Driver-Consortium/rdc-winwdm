"""Check that DMA and memory fixtures catch altered release and mask rules.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))

from wdxp_step1_alter import SRC, check


def main():
    flags = ["-DWK_HOST_TEST", "-I" + str(SRC / "qa/vmm_mem_host"),
             "-I" + str(SRC / "include")]
    memory = ("kernel/wdxpcache.c", "kernel/wdxppool.c")
    dma = (*memory, "kernel/vxd_vdmad.c", "kernel/vxd_crashdma.c", "kernel/vxd_mem.c")
    dma_test = "vmm_dma_test.c"
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        check(directory, "common buffer tuple", "vxd_dma.c",
              "if (common->Address == address) {",
              "if (common->Address == address && common->Length == length) {",
              dma_test, flags, helpers=dma, failure="debugCount == debug + 1")
        check(directory, "map count", "vxd_dma.c",
              "if (map && map != &crashMap && !map->Busy",
              "if (map && map->Count == count && map != &crashMap && !map->Busy",
              dma_test, flags, helpers=dma, failure="liveContiguous == contiguousBefore")
        check(directory, "retire on stop", "vxd_dma.c",
              "if (removal) a->Retired = TRUE;",
              "(void)removal; a->Retired = TRUE;",
              dma_test, flags, helpers=dma, failure="unavailable after stop")
        check(directory, "speed validation on non-EISA", "vxd_vdmad.c",
              "interfaceType != Eisa) || channel == 4",
              "interfaceType != Eisa) || description->DmaSpeed != Compatible || channel == 4",
              dma_test, flags, helpers=(*memory, "kernel/vxd_crashdma.c",
                                       "kernel/vxd_mem.c", "kernel/vxd_dma.c"),
              failure="WkSlaveDmaOpen(&sample, device, &d)")
        check(directory, "release pages while masked", "vxd_crashdma.c",
              "    WkPlatRestore(token);\n    if (release) WkContiguousFree(page);",
              "    if (release) WkContiguousFree(page);\n    WkPlatRestore(token);",
              dma_test, flags, helpers=(*memory, "kernel/vxd_dma.c",
                                       "kernel/vxd_vdmad.c", "kernel/vxd_mem.c"),
              failure="FAIL WkPlatFreePages called with interrupts masked")
        check(directory, "protect while masked", "vxd_mem.c",
              "    WkPlatRestore(token);\n    if (WkPlatProtectFrames((PVOID)first, pages, writable))",
              "    if (WkPlatProtectFrames((PVOID)first, pages, writable))",
              "vmm_mem_test.c", flags, helpers=memory,
              failure="FAIL WkPlatProtectFrames called with interrupts masked")
    print("vmm_dma_memory_alter: common buffers, map counts, stop, slave speed and memory masks checked")


if __name__ == "__main__":
    main()
