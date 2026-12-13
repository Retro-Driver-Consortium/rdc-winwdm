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
    memory_helpers = ("kernel/wdxpcache.c", "kernel/wdxppool.c")
    flags = ["-DWK_HOST_TEST", "-I" + str(SRC / "qa/vmm_mem_host"), "-I" + str(SRC / "include")]
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        for source, test in (pci, mem):
            check(directory, source + " control", source, None, None, test, flags,
                  helpers=memory_helpers if source == mem[0] else ())
        check(directory, "PCI write offset", pci[0],
              "return WkPciWrite(bus, device, function, offset, buffer, length);",
              "return WkPciWrite(bus, device, function, offset & ~3UL, buffer, length);",
              pci[1], flags, failure="writes[0].offset == 0x11")
        check(directory, "PCI write length", pci[0],
              "return WkPciWrite(bus, device, function, offset, buffer, length);",
              "return WkPciWrite(bus, device, function, offset, buffer, length - 1);",
              pci[1], flags, failure="setByOffset(PCIConfiguration, 0, slot(4, 0), data, 4, 2) == 2")
        check(directory, "non-PCI write accepted", pci[0],
              """static ULONG NTAPI wkHalSetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot,
    PVOID buffer, ULONG offset, ULONG length)
{
    ULONG device = slotDevice(slot), function = slotFunction(slot);
    if (type == Cmos)
        return !offset && WkPlatKind() == WK_PLATFORM_95 ? vxdCmosTransfer(bus, slot, buffer, length, TRUE) : 0;
    if ((ULONG)type != PCI_CONFIGURATION || !buffer""",
              """static ULONG NTAPI wkHalSetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot,
    PVOID buffer, ULONG offset, ULONG length)
{
    ULONG device = slotDevice(slot), function = slotFunction(slot);
    if (type == Cmos)
        return !offset && WkPlatKind() == WK_PLATFORM_95 ? vxdCmosTransfer(bus, slot, buffer, length, TRUE) : 0;
    if (!buffer""",
              pci[1], flags, failure="setByOffset(EisaConfiguration, 0, slot(4, 0), data, 4, 2) == 0")
        check(directory, "CMOS read ignores nonzero offset", pci[0],
              """if (type == Cmos)
        return !offset && WkPlatKind() == WK_PLATFORM_95 ? vxdCmosTransfer(bus, slot, buffer, length, FALSE) : 0;""",
              """if (type == Cmos)
        return WkPlatKind() == WK_PLATFORM_95 ? vxdCmosTransfer(bus, slot, buffer, length, FALSE) : 0;""",
              pci[1], flags, failure="getAt(Cmos, 0, 0xfe, output, 9, sizeof(output)) == 0")
        check(directory, "CMOS write ignores nonzero offset", pci[0],
              """if (type == Cmos)
        return !offset && WkPlatKind() == WK_PLATFORM_95 ? vxdCmosTransfer(bus, slot, buffer, length, TRUE) : 0;""",
              """if (type == Cmos)
        return WkPlatKind() == WK_PLATFORM_95 ? vxdCmosTransfer(bus, slot, buffer, length, TRUE) : 0;""",
              pci[1], flags, failure="setAt(Cmos, 1, 0xffff, tail, 9, sizeof(tail)) == 0")
        check(directory, "CMOS write routed to read", pci[0],
              "vxdCmosTransfer(bus, slot, buffer, length, TRUE)",
              "vxdCmosTransfer(bus, slot, buffer, length, FALSE)",
              pci[1], flags, failure="output[0] == 0x11")
        check(directory, "write to an active bridge", pci[0],
              "== CONFIG_BRIDGE_HEADER &&",
              "== CONFIG_CARDBUS_HEADER &&",
              pci[1], flags, failure="set(PCIConfiguration, 0, slot(1, 0), data, sizeof(data)) == 0")
        check(directory, "swapped cache mode", mem[0],
              "if (cache != MmCached || lowest.HighPart ||",
              "if (cache != MmNonCached || lowest.HighPart ||",
              mem[1], flags, helpers=memory_helpers,
              failure="contigCache(8192, pa(0), pa(-1), pa(0), MmNonCached) == NULL")
        check(directory, "free across allocation families", mem[0],
              "(!specifyBytes || contiguous[slot].SpecifyBytes == specifyBytes)",
              "(!specifyBytes || !contiguous[slot].SpecifyBytes || contiguous[slot].SpecifyBytes == specifyBytes)",
              mem[1], flags, helpers=memory_helpers, failure="liveContiguous == 2")
    print("wdxp_step2_alter: PCI offset and length, CMOS offset and writes, unsupported bus, cache and free checked")


if __name__ == "__main__":
    selftest()
