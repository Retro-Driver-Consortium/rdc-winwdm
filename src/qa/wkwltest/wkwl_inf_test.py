"""Hold the fixture INF to the native Win9x network binding read in QEMU.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
from pathlib import Path


def native_binding(text):
    sections = {}
    for row in text.splitlines():
        row = row.split(";", 1)[0].strip().lower()
        if not row:
            continue
        if row.startswith("[") and row.endswith("]"):
            section = sections.setdefault(row[1:-1], set())
        else:
            section.add(row)
    registry = sections.get("wkwltest.reg9x", set())
    return (
        {
            "hkr,ndis,logdrivername,,wkwltest",
            "hkr,ndis,majorndisversion,1,03",
            "hkr,ndis,minorndisversion,1,0a",
            r"hkr,ndi\install,ndis3,,wkwltest.install9x",
            r'hkr,ndi\interfaces,defupper,,"ndis3"',
            r'hkr,ndi\interfaces,upperrange,,"ndis3"',
        }.issubset(registry)
        and "copyfiles=wkwltest.files9x" in sections.get("wkwltest.install9x", set())
        and "wkwltest.sys" in sections.get("wkwltest.files9x", set())
    )


def main():
    text = Path(__file__).with_name("wkwltest.inf").read_text(encoding="ascii")
    assert native_binding(text)
    changes = (
        ("HKR,NDIS,MajorNdisVersion", "HKR,,MajorNdisVersion"),
        ("MinorNdisVersion,1,0A", "MinorNdisVersion,1,00"),
        ('DefUpper,,"ndis3"', 'DefUpper,,"ndis2,ndis3"'),
        ("[WKWLTEST.install9x]", "[unused]"),
    )
    for old, new in changes:
        assert text.count(old) == 1, old
        assert not native_binding(text.replace(old, new, 1)), old
    print(f"wkwl_inf: native binding and {len(changes)} altered copies passed")


if __name__ == "__main__":
    main()
