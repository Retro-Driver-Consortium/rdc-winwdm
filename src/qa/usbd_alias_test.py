"""Check the named USBD bindings in the NT, Windows 95 and Windows 2000 tables.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""

from pathlib import Path
import re


SRC = Path(__file__).resolve().parents[1]
ALIASES = {
    "USBD_CalculateUsbBandwidth": 12,
    "USBD_CreateConfigurationRequest": 8,
    "USBD_GetInterfaceLength": 8,
    "USBD_GetUSBDIVersion": 4,
    "USBD_ParseConfigurationDescriptor": 12,
    "USBD_RegisterHcFilter": 8,
}


def entries(path, table):
    source = (SRC / path).read_text(encoding="ascii")
    rows = source.split(table + "[] = {", 1)[1].split("\n};", 1)[0]
    explicit = re.findall(r'\{ "([^"]+)", \((?:PVOID|void \*)\)&?(\w+) \}', rows)
    implicit = [(name, name) for name in re.findall(r"\bE\((\w+)\)", rows)]
    pairs = explicit + implicit
    assert len(pairs) == len(dict(pairs)), f"{table}: duplicate name"
    return dict(pairs)


def check_aliases(table, has_filter):
    for plain, size in ALIASES.items():
        alias = f"_{plain}@{size}"
        variants = {name for name in table if name.startswith(f"_{plain}@")}
        if plain == "USBD_RegisterHcFilter" and not has_filter:
            assert plain not in table and not variants, "the Windows 95 fallback has no HCD filter chain"
        else:
            assert variants == {alias}, f"{plain}: expected only {alias}, found {variants}"
            assert table[alias] == table[plain], f"{alias}: different address from {plain}"


def main():
    nt = entries("host/hksusb.c", "WhUsbdExports")
    win95 = entries("kernel/usbd_legacy.c", "WkUsbdExports")
    for table, has_filter in ((nt, True), (win95, False)):
        check_aliases(table, has_filter=has_filter)
        for name, size, target in (
            ("USBD_Debug_GetHeap", 16, "USBD_Debug_GetHeap"),
            ("USBD_Debug_RetHeap", 12, "USBD_Debug_RetHeap"),
            ("USBD_Debug_LogEntry", 16, "USBD_Debug_LogEntry"),
            # Windows 7's four (kernel/usbd_w7.c; record 0089, section 3b).
            ("USBD_GetPdoRegistryParameter", 20, "WkUsbdGetPdoRegistryParameter"),
            ("USBD_QueryBusTime", 8, "WkUsbdQueryBusTime"),
            ("USBD_GetRegistryKeyValue", 20, "WkUsbdGetRegistryKeyValue"),
            ("USBD_ValidateConfigurationDescriptor", 20, "WkUsbdValidateConfigurationDescriptor"),
        ):
            alias = f"_{name}@{size}"
            assert table.get(name) == target, f"{name}: expected {target}"
            assert table.get(alias) == target, f"{alias}: expected {target}"
            assert {n for n in table if n.startswith(f"_{name}@")} == {alias}

    win2000 = entries("w120/wkw120stubsys.c", "Wk120SystemUsbd")
    check_aliases(win2000, has_filter=True)
    print("PASS: NT, Windows 95 and Windows 2000 USBD binding tables")


if __name__ == "__main__":
    main()
