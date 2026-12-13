"""Which table serves the names Windows 2000 lacks that the Windows 7 RTL8157 driver imports
(design record 0122): the WKN6.SYS table build (src/ndis/wkn6xp2.c) consults the 6.00 table
(kernel/wdm600.c, w120/wk600nt.c), the services' table (kernel/wdmsvc.c) and the runtime's
(kernel/wdmrtl.c) on 2000. Reads the sources and the 2000 catalogs; fails on a change of who serves a
name or on a name left without a provider. The NT supplement supplies
RtlRandomEx on 2000 ahead of the portable provider used on the 98 family.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import re
import sys
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
ROOT = SRC.parent
NAMES = ["KeGetCurrentProcessorNumberEx", "IoWMIOpenBlock", "IoWMIQueryAllData", "RtlRandomEx", "_vsnwprintf"]
# The tables the 2000 build of the shim consults after the system exports.
TABLES = [("w120/wk600nt.c", "Wk600NtLookupSupplement"), ("kernel/wdm600.c", "Wk600Exports"),
          ("kernel/wdmsvc.c", "WkSvcExports"), ("kernel/wdmrtl.c", "WkRtlExports")]


def table_rows(path, anchor):
    text = (SRC / path).read_text(encoding="ascii")
    start = text.index(anchor)
    end = text.index("{ NULL, NULL }" if "{ NULL, NULL }" in text[start:] else "{ 0, 0 }", start)
    return set(re.findall(r'\{\s*"(\w+)"\s*,', text[start:end]))


def main():
    served = {n: [] for n in NAMES}
    for path, anchor in TABLES:
        rows = table_rows(path, anchor)
        for name in NAMES:
            if name in rows:
                served[name].append(path)
    lacking = []
    for name in NAMES:
        catalogs = [d.name for d in (ROOT / "scripts/imports/systems").iterdir()
                    if d.name.startswith("w2k-") and name in (d / "ntoskrnl.exp").read_text().split()]
        if catalogs:
            print("FAIL %s is exported by %s, so 2000 needs no table for it" % (name, catalogs))
            return 1
        print("%-30s %s" % (name, ", ".join(served[name]) or "NO PROVIDER"))
        if not served[name]:
            lacking.append(name)
    expected = {"KeGetCurrentProcessorNumberEx": {"kernel/wdm600.c", "w120/wk600nt.c"},
                "IoWMIOpenBlock": {"kernel/wdmsvc.c"}, "IoWMIQueryAllData": {"kernel/wdmsvc.c"},
                "_vsnwprintf": {"kernel/wdmrtl.c"}, "RtlRandomEx": {"w120/wk600nt.c", "kernel/wdm600.c"}}
    resolver = (SRC / "ndis/wkn6xp2.c").read_text(encoding="ascii").split("PVOID WkXp2Lookup", 1)[1]
    if not (resolver.index("systemAddress(name)") < resolver.index("Wk600NtLookupSupplement(name)") <
            resolver.index("tableAddress(Wk600Exports, name)")):
        print("FAIL WKN6 changed the order of system, NT supplement and portable providers")
        return 1
    for name, files in expected.items():
        if set(served[name]) != files:
            print("FAIL %s: served by %s, expected %s" % (name, served[name], sorted(files)))
            return 1
    if lacking:
        print("FAIL names without a provider: %s" % lacking)
        return 1
    print("wkn6names: all 5 names served on 2000")
    return 0


if __name__ == "__main__":
    sys.exit(main())
