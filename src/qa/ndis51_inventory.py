"""The inventory of NDIS 5.1's names held against WKNDIS.SYS's exports.

Design record 0043, sections 3.0 and 5: docs/testing/ndis-51-level/inventory.csv
holds every NDIS.SYS name of WDK 7.1's XP-target ndis.lib, and the one 5.0
name the host gives beside them, each with its class, its stdcall argument
bytes, what the host gives and whether the level requires it. This check
classes each name again by the record's patterns, so that a row classed by
hand fails, and holds src/ndis/wkndis.def to the rows: a required row the
host does not export, an export whose argument bytes differ from its row,
and an export outside the inventory or the listed host extensions
(aside from host-owned exports) each fail. The ndisExports runtime table
must hold the same names as the .def exports, except the host-owned exports.
The MSVC-only boot handoff
is also checked against the built image when present. WKN_NDIS_IMPLEMENTED
may be 5.1 only while this check passes.

    python3 qa/ndis51_inventory.py selftest     the cases, then the tree
    python3 qa/ndis51_inventory.py check        the tree, plus the image if built
    python3 qa/ndis51_inventory.py check-image path/to/WKNDIS.SYS

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import csv
import re
import sys
from pathlib import Path

from host_resolve import pe_exports

ROOT = Path(__file__).resolve().parents[2]
INVENTORY = ROOT / "docs" / "testing" / "ndis-51-level" / "inventory.csv"
DEF = ROOT / "src" / "ndis" / "wkndis.def"
SOURCE = ROOT / "src" / "ndis" / "wkndis.c"
PURE = ROOT / "src" / "ndis" / "ndispure.h"
BOOT_EXPORT = "WkNdisSetBootLevels"
HOST_OWN = {"DllInitialize", "WkNdisAnchor", "WkNdisNodes", "WkNdisRouteA2",
            "WkNdisRouteARequestReset", "WkNdisDoorOn", "WkNdisDoorDispatch", "WkNdisDeviceDeleted",
            "WkNdisDeviceDeleting", "WkNdisHostOwns", "WkNdisHostDispatch", "WkNdisHostRetired",
            BOOT_EXPORT}
HOST_EXTENSIONS = {
    "NdisSetPeriodicTimer": "8",
    "NdisDprAcquireReadWriteLock": "12",
    "NdisDprReleaseReadWriteLock": "8",
}

PROTOCOL = {
    "NdisOpenAdapter", "NdisCloseAdapter", "NdisRegisterProtocol", "NdisDeregisterProtocol",
    "NdisRequest", "NdisSend", "NdisSendPackets", "NdisTransferData", "NdisReturnPackets",
    "NdisReset", "NdisCompleteBindAdapter", "NdisCompleteUnbindAdapter",
    "NdisOpenProtocolConfiguration", "NdisGetReceivedPacket", "NdisGetDriverHandle",
    "NdisReEnumerateProtocolBindings", "NdisCancelSendPackets", "NdisQueryPendingIOCount",
    "NdisQueryAdapterInstanceName", "NdisQueryBindInstanceName", "NdisCompletePnPEvent",
    "NdisSetProtocolFilter", "NdisGeneratePartialCancelId", "NdisRegisterTdiCallBack",
    "NdisDeregisterTdiCallBack", "NdisGetPacketCancelId", "NdisSetPacketCancelId",
    "NdisMatchPdoWithPacket",
}
HARDWARE = ("Dma", "SharedMemory", "MapRegister", "IoPort", "IoSpace", "Interrupt", "ReadPort",
            "WritePort", "Pci", "Eisa", "Mca", "Pcmcia", "BusNumber", "PhysicalMapping",
            "PhysicalArray", "AdapterResources", "ImmediateRead", "ImmediateWrite")
STATES = {"supplied", "failing", "to supply", "to supply failing", "absent"}
GIVEN = {"supplied", "failing"}


def classify(name):
    """Record 0043, section 3.0: the first pattern a name matches."""
    if re.match(r"(NdisCo|NdisCl|NdisCm|NdisMCm|NdisMCo)[A-Z]", name):
        return "connection-oriented"
    if name.startswith("NdisIM"):
        return "intermediate"
    if name.startswith("NdisMWan"):
        return "wan"
    if re.match(r"(Eth|Tr|Fddi|Arc)", name):
        return "filter"
    if name in PROTOCOL:
        return "protocol"
    if any(part in name for part in HARDWARE):
        return "hardware"
    return "miniport"


def read_inventory(text):
    rows = list(csv.DictReader(text.splitlines()))
    want = ["name", "class", "in_ndis50_library", "argument_bytes", "host", "required"]
    if not rows or list(rows[0].keys()) != want:
        raise ValueError("inventory header is not " + ",".join(want))
    for number, row in enumerate(rows, 2):
        if None in row or None in row.values():
            raise ValueError(f"inventory line {number} has not {len(want)} fields")
    return rows


def read_def(text):
    """The exports of a .def: name to argument bytes (None for a name with no @n)."""
    out = {}
    exports = False
    for line in text.splitlines():
        line = line.split(";")[0].strip()
        if not line:
            continue
        if line.upper() == "EXPORTS":
            exports = True
            continue
        if not exports:
            continue
        word = line.split()[0]
        name, _, bytes_ = word.partition("@")
        out[name] = bytes_ or None
    return out


def read_table(text):
    """The names resolved at runtime by wkndis.c's ndisExports table."""
    table = re.search(r"\bndisExports\s*\[\s*\]\s*=\s*\{(.*?)\n\};", text, re.S)
    if not table:
        raise ValueError("wkndis.c: no ndisExports table")
    return set(re.findall(r'\{\s*"([^"\n]+)"\s*,\s*\(PVOID\)', table.group(1)))


def check_table(exports, table):
    """Both loaders and NdisGetRoutineAddress must reach the same names."""
    faults = []
    for name in sorted(table - set(exports)):
        faults.append(f"{name}: in ndisExports and not exported")
    for name in sorted(set(exports) - HOST_OWN - table):
        faults.append(f"{name}: exported and not in ndisExports")
    return faults


def check(rows, exports):
    """The faults, as lines; none when the exports meet the inventory."""
    faults = []
    names = set()
    required = 0
    for row in rows:
        name = row["name"]
        if name in names:
            faults.append(f"{name}: twice in the inventory")
        names.add(name)
        if classify(name) != row["class"]:
            faults.append(f"{name}: classed {row['class']}, the patterns give {classify(name)}")
        if row["host"] not in STATES:
            faults.append(f"{name}: host state {row['host']!r} unknown")
        if row["required"] not in ("yes", "no"):
            faults.append(f"{name}: required {row['required']!r} is not yes or no")
        if (row["required"] == "yes") != (row["host"] != "absent"):
            faults.append(f"{name}: required {row['required']} with host {row['host']}")
        if row["required"] != "yes":
            if name in exports:
                faults.append(f"{name}: exported but marked absent")
            continue
        required += 1
        if name not in exports:
            faults.append(f"{name}: required and not exported")
            continue
        args = row["argument_bytes"]
        if args == "cdecl":
            if exports[name] is not None:
                faults.append(f"{name}: cdecl in the library, @{exports[name]} in the exports")
        elif exports[name] != args:
            faults.append(f"{name}: @{args} in the library, @{exports[name]} in the exports")
    for name, args in HOST_EXTENSIONS.items():
        if exports.get(name) != args:
            faults.append(f"{name}: host extension must be exported as @{args}")
    for name in exports:
        if name not in names and name not in HOST_OWN and name not in HOST_EXTENSIONS:
            faults.append(f"{name}: exported and not in the inventory")
    return faults, required


def complete(rows):
    """Whether every required row reads given (supplied or failing): the gate of WKN_NDIS_IMPLEMENTED 5.1."""
    return all(row["host"] in GIVEN for row in rows if row["required"] == "yes")


def cases():
    head = "name,class,in_ndis50_library,argument_bytes,host,required\n"
    rows = read_inventory(head + "NdisSend,protocol,yes,12,absent,no\n"
                          "NdisAllocateMemory,miniport,yes,20,supplied,yes\n"
                          "NdisMMapIoSpace,hardware,yes,20,failing,yes\n"
                          "NdisWriteErrorLogEntry,miniport,yes,cdecl,supplied,yes\n")
    exports = read_def("LIBRARY X\nEXPORTS\n    NdisAllocateMemory@20\n    NdisMMapIoSpace@20\n"
                       "    NdisWriteErrorLogEntry\n    DllInitialize@4\n    NdisSetPeriodicTimer@8\n"
                       "    NdisDprAcquireReadWriteLock@12\n    NdisDprReleaseReadWriteLock@8\n")
    table = read_table('static ENTRY ndisExports[] = {\n'
                       '    { "NdisAllocateMemory", (PVOID)NdisAllocateMemory },\n'
                       '    { "NdisMMapIoSpace", (PVOID)NdisMMapIoSpace },\n'
                       '    { "NdisWriteErrorLogEntry", (PVOID)NdisWriteErrorLogEntry },\n'
                       '    { "NdisSetPeriodicTimer", (PVOID)NdisSetPeriodicTimer },\n'
                       '    { "NdisDprAcquireReadWriteLock", (PVOID)NdisDprAcquireReadWriteLock },\n'
                       '    { "NdisDprReleaseReadWriteLock", (PVOID)NdisDprReleaseReadWriteLock },\n};')
    results = []
    results.append(check_table(exports, table) == [])
    results.append(check_table(exports, table | {"NdisFoo"}) ==
                   ["NdisFoo: in ndisExports and not exported"])
    results.append(check_table(exports, table - {"NdisMMapIoSpace"}) ==
                   ["NdisMMapIoSpace: exported and not in ndisExports"])
    results.append(check_table(dict(exports, WkNdisAnchor=None, WkNdisNodes=None, WkNdisSetBootLevels="8",
                                    WkNdisRouteA2="0"), table) == [])
    results.append(check(rows, exports)[0] == [])
    results.append(complete(rows))
    results.append(classify("NdisCloseConfiguration") == "miniport")
    results.append(classify("NdisClOpenAddressFamily") == "connection-oriented")
    results.append(classify("NdisCopyBuffer") == "miniport")
    results.append(classify("NdisMRegisterMiniport") == "miniport")
    results.append(classify("NdisMRegisterIoPortRange") == "hardware")
    results.append(classify("EthFilterDprIndicateReceive") == "filter")
    missing = dict(exports)
    del missing["NdisMMapIoSpace"]
    results.append(any("required and not exported" in f for f in check(rows, missing)[0]))
    wrong = dict(exports, NdisAllocateMemory="16")
    results.append(any("@20 in the library, @16" in f for f in check(rows, wrong)[0]))
    wrong = dict(exports, NdisDprAcquireReadWriteLock="8")
    results.append(check(rows, wrong)[0] ==
                   ["NdisDprAcquireReadWriteLock: host extension must be exported as @12"])
    missing = dict(exports)
    del missing["NdisDprReleaseReadWriteLock"]
    results.append(check(rows, missing)[0] ==
                   ["NdisDprReleaseReadWriteLock: host extension must be exported as @8"])
    extra = dict(exports, NdisFoo="4")
    results.append(any("NdisFoo: exported and not in the inventory" in f for f in check(rows, extra)[0]))
    absent = dict(exports, NdisSend="12")
    results.append(any("exported but marked absent" in f for f in check(rows, absent)[0]))
    hand = read_inventory(head + "NdisMMapIoSpace,miniport,yes,20,failing,yes\n")
    results.append(any("the patterns give hardware" in f for f in check(hand, {"NdisMMapIoSpace": "20"})[0]))
    cdecl = dict(exports, NdisWriteErrorLogEntry="8")
    results.append(any("cdecl in the library" in f for f in check(rows, cdecl)[0]))
    for bad in ("name,class,in_ndis50_library,argument_bytes,host\nNdisSend,protocol,yes,12,absent\n",
                head + "NdisSend,protocol,yes,12,absent\n",
                head + "NdisSend,protocol,yes,12,absent,no,extra\n"):
        try:
            read_inventory(bad)
            results.append(False)
        except ValueError:
            results.append(True)
    twice = read_inventory(head + "NdisSend,protocol,yes,12,absent,no\nNdisSend,protocol,yes,12,absent,no\n")
    results.append(any("twice in the inventory" in f for f in check(twice, {})[0]))
    todo = read_inventory(head + "NdisCreateBlockPool,miniport,no,16,to supply,yes\n")
    results.append(not complete(todo))
    results.append(any("required and not exported" in f for f in check(todo, {})[0]))
    return results


def main(argv):
    mode = argv[1] if len(argv) > 1 else "check"
    if mode == "check-image" and len(argv) == 3:
        image = Path(argv[2])
    elif mode in ("check", "selftest") and len(argv) <= 2:
        built = ROOT / "src" / "build" / "WKNDIS.SYS"
        image = built if built.is_file() else None
    else:
        print(__doc__)
        return 2
    if mode == "selftest":
        results = cases()
        if not all(results):
            print(f"ndis51_inventory: case {results.index(False) + 1} of {len(results)} failed")
            return 1
        print(f"ndis51_inventory: {len(results)} cases passed")
    rows = read_inventory(INVENTORY.read_text(encoding="ascii"))
    exports = read_def(DEF.read_text(encoding="ascii"))
    faults, required = check(rows, exports)
    faults.extend(check_table(exports, read_table(SOURCE.read_text(encoding="ascii"))))
    if image is not None:
        missing = (set(exports) | {BOOT_EXPORT}) - pe_exports(image)
        faults.extend(f"{name}: missing from {image.name}" for name in sorted(missing))
        if not missing:
            print(f"ndis51_inventory: {image.name} exports {BOOT_EXPORT} and the .def names")
    gate = complete(rows)
    level = re.search(r"#define WKN_NDIS_IMPLEMENTED (0x[0-9a-fA-F]+)u",
                      PURE.read_text(encoding="ascii"))
    if not level:
        faults.append("ndispure.h: no WKN_NDIS_IMPLEMENTED")
    elif int(level.group(1), 16) >= 0x501 and not gate:
        faults.append("ndispure.h: WKN_NDIS_IMPLEMENTED reports 5.1 while the inventory is not complete")
    for fault in faults:
        print("FAIL " + fault)
    print(f"ndis51_inventory: {len(rows)} rows, {required} required, {len(faults)} faults; "
          f"level 5.1 {'complete' if gate else 'not complete'}")
    return 1 if faults else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
