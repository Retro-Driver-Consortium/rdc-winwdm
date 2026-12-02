"""Alter the 95 offset read, resource binding and 98-family HAL detector inventory.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import csv
import io
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wdxp_step1_alter import SRC, check
from wdxp_step4_manifest import (
    LIB_MODULE, PROFILES, SET_DATA, capabilities, check_supplement,
    check_report_lookup, comparison, original, previous_providers, rows, wkw120list,
)


def check_previous_providers():
    audit = {(LIB_MODULE[row["library"]], row["name"]): row for row in rows("xp-surface.csv")}
    # Today's steps cover disjoint pairs. Introduce an overlap to exercise
    # both chronological precedence and the original/previous CSV columns.
    profile = PROFILES[6]  # 98 FE originally held HalSetBusData
    baseline = original(audit, SET_DATA)
    step1 = (*baseline[:6], "legacy-partial", *baseline[7:])
    step2 = (*baseline[:6], "hosted-pending", *baseline[7:])
    previous = previous_providers(audit, {SET_DATA: step1}, {SET_DATA: step2})
    assert previous[SET_DATA] == step2 and baseline[6] == "held"
    output = comparison(audit, capabilities(audit), previous)
    entry = next(row for row in csv.DictReader(io.StringIO(output))
                 if (row["module"], row["name"], row["profile"]) == (*SET_DATA, profile))
    assert (entry["original provider"], entry["previous provider"], entry["current provider"]) == (
        "held", "hosted-pending", "exact"
    )
    assert (entry["original default"], entry["previous default"]) == ("0", "1")


def check_report_hold():
    loader = (SRC / "kernel/vxd_loader.c").read_text(encoding="ascii")
    lookup = "        a = WkLoaderLookupTables(resourceExports, FALSE, name);\n        if (a) return a;"
    assert loader.count(lookup) == 1
    held = loader.replace(lookup, '''        if (WkPlatKind() == WK_PLATFORM_3X) {
            a = WkLoaderLookupTables(resourceExports, FALSE, name);
            if (a) return a;
        }''')
    try:
        check_report_lookup(held)
    except AssertionError as failure:
        if str(failure) != "resource reports must bind unconditionally in the common VMM lookup":
            raise
    else:
        raise SystemExit("restored Windows 95 resource-report hold was accepted")


def selftest():
    check_previous_providers()
    check_report_hold()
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
        check(directory, "non-PCI offset read writes before refusing", pci[0],
              """    if ((ULONG)type != PCI_CONFIGURATION || !buffer || !validHalRequest(bus, slot, offset, length))
        return 0;
    /* NT's answer for an empty slot:""",
              """    if ((ULONG)type != PCI_CONFIGURATION && buffer && offset && length)
        ((PUCHAR)buffer)[length - 2] = 0;
    if ((ULONG)type != PCI_CONFIGURATION || !buffer || !validHalRequest(bus, slot, offset, length))
        return 0;
    /* NT's answer for an empty slot:""",
              pci[1], flags, failure="buffer[i] == 0xee")
    entries = wkw120list.names()
    check_supplement(entries)
    try:
        check_supplement([entry for entry in entries if (entry["module"], entry["name"]) != SET_DATA])
    except AssertionError as failure:
        if str(failure) != "missing or duplicate HalSetBusData detector":
            raise
    else:
        raise SystemExit("removed HAL-module entry was accepted")
    print("wdxp_step4_alter: prior-step precedence checked; non-PCI success, partial write, removed HAL detector and restored 95 report hold caught")


if __name__ == "__main__":
    selftest()
