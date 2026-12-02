"""Check that step 2 host tests reject malformed PCI and cache contracts.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wdxp_step1_alter import SRC, check


def selftest():
    pci = ("vxd_pci.c", "vmm_pci_test.c")
    mem = ("vxd_mem.c", "vmm_mem_test.c")
    flags = ["-DWK_HOST_TEST", "-I" + str(SRC / "qa/vmm_mem_host"), "-I" + str(SRC / "include")]
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        for source, test in (pci, mem):
            check(directory, source + " control", source, None, None, test, flags)
        check(directory, "PCI write offset", pci[0],
              "return WkPciWrite(bus, slotDevice(slot), slotFunction(slot), offset, buffer, length);",
              "return WkPciWrite(bus, slotDevice(slot), slotFunction(slot), offset & ~3UL, buffer, length);",
              pci[1], flags, failure="writes[0].offset == 0x11")
        check(directory, "PCI write length", pci[0],
              "return WkPciWrite(bus, slotDevice(slot), slotFunction(slot), offset, buffer, length);",
              "return WkPciWrite(bus, slotDevice(slot), slotFunction(slot), offset, buffer, length - 1);",
              pci[1], flags, failure="setByOffset(PCIConfiguration, 0, slot(4, 0), data, 4, 2) == 2")
        check(directory, "non-PCI write accepted", pci[0],
              """static ULONG NTAPI wkHalSetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot,
    PVOID buffer, ULONG offset, ULONG length)
{
    if ((ULONG)type != PCI_CONFIGURATION || !buffer""",
              """static ULONG NTAPI wkHalSetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot,
    PVOID buffer, ULONG offset, ULONG length)
{
    (void)type;
    if (!buffer""",
              pci[1], flags, failure="setByOffset(EisaConfiguration, 0, slot(4, 0), data, 4, 2) == 0")
        check(directory, "swapped cache mode", mem[0],
              "if (cache != MmCached || lowest.HighPart ||",
              "if (cache != MmNonCached || lowest.HighPart ||",
              mem[1], flags, failure="contigCache(8192, pa(0), pa(-1), pa(0), MmNonCached) == NULL")
        check(directory, "free across allocation families", mem[0],
              "(!specifyBytes || contiguous[slot].SpecifyBytes == specifyBytes)",
              "(!specifyBytes || !contiguous[slot].SpecifyBytes || contiguous[slot].SpecifyBytes == specifyBytes)",
              mem[1], flags, failure="liveContiguous == 2")
    print("wdxp_step2_alter: PCI offset, length, unsupported bus, cache mode and foreign free checked")


if __name__ == "__main__":
    selftest()
