"""Alter the 95 offset read and the 98-family HAL detector inventory.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wdxp_step1_alter import SRC, check
from wdxp_step4_manifest import SET_DATA, check_supplement, wkw120list


def selftest():
    flags = ["-DWK_HOST_TEST", "-I" + str(SRC / "qa/vmm_mem_host"), "-I" + str(SRC / "include")]
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        pci = ("vxd_pci.c", "vmm_pci_test.c")
        check(directory, "offset read control", pci[0], None, None, pci[1], flags)
        check(directory, "non-PCI offset read succeeds", pci[0],
              """    if ((ULONG)type != PCI_CONFIGURATION || !buffer || !validHalRequest(bus, slot, offset, length))
        return 0;
    /* NT's answer for an empty slot:""",
              """    if ((ULONG)type == PCI_CONFIGURATION && (!buffer || !validHalRequest(bus, slot, offset, length)))
        return 0;
    /* NT's answer for an empty slot:""",
              pci[1], flags, failure="getByOffset(EisaConfiguration, 0, slot(4, 0), buffer, 5, 7) == 0")
    entries = wkw120list.names()
    check_supplement(entries)
    try:
        check_supplement([entry for entry in entries if (entry["module"], entry["name"]) != SET_DATA])
    except AssertionError as failure:
        if str(failure) != "missing or duplicate HalSetBusData detector":
            raise
    else:
        raise SystemExit("removed HAL-module entry was accepted")
    print("wdxp_step4_alter: accepted non-PCI offset read and removed HAL detector both caught")


if __name__ == "__main__":
    selftest()
