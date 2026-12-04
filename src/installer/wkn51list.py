"""Emit the VxD table, its detectors and the export definition together.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import sys
from pathlib import Path

from mkdetect import image

ORIGINAL_EXPORTS = (
    ("NdisAllocateFromBlockPool", "allocateBlock", 4),
    ("NdisCancelSendPackets", "cancelSend", 8),
    ("NdisCopyFromPacketToPacketSafe", "copyPackets", 28),
    ("NdisCreateBlockPool", "createPool", 16),
    ("NdisDestroyBlockPool", "destroyPool", 4),
    ("NdisFreeToBlockPool", "freeBlock", 4),
    ("NdisGeneratePartialCancelId", "partialId", 0),
    ("NdisGetFirstBufferFromPacketSafe", "firstBuffer", 24),
    ("NdisGetPacketCancelId", "getCancel", 4),
    ("NdisGetRoutineAddress", "routineAddress", 4),
    ("NdisGetSharedDataAlignment", "alignment", 0),
    ("NdisGetVersion", "version", 0),
    ("NdisIMGetCurrentPacketStack", "packetStack", 8),
    ("NdisIMNotifyPnPEvent", "notify", 8),
    ("NdisQueryPendingIOCount", "pending", 8),
    ("NdisSetPacketCancelId", "setCancel", 8),
    ("NdisSetPacketStatus", "setStatus", 16),
)
GATES = ("NdisMRegisterDevice", "NdisQueryBufferSafe")
ADDED_EXPORTS = (("NdisMGetDmaAlignment", "dmaAlignment", 4),
                 ("WkN51NativeProbe", "resolveNative", 12),
                 ("NdisPacketSize", "packetSize", 4))
EXPORTS = tuple(sorted(ORIGINAL_EXPORTS + ADDED_EXPORTS))
FE_EXPORTS = (
    ("NdisBufferLength", "WkN50BufferLength", 4),
    ("NdisGetVersion", "WkN50GetVersion", 0),
    ("NdisMDeregisterDevice", "WkN50DeregisterDevice", 4),
    ("NdisMRegisterDevice", "WkN50RegisterDevice", 24),
)
FE_SHARED_EXPORTS = tuple(row for row in EXPORTS
                          if row[0] not in ("NdisGetVersion", "WkN51NativeProbe"))
FE_GATES = ("NdisMRegisterMiniport", "NdisIMRegisterDevice")
# Retain the original detector file names when Setup refreshes the kit.
DETECTORS = (tuple(row[0] for row in ORIGINAL_EXPORTS) + GATES +
             tuple(row[0] for row in ADDED_EXPORTS) + FE_GATES +
             tuple(row[0] for row in FE_EXPORTS if row[0] not in GATES and row[0] != "NdisGetVersion"))


def generate(directory):
    directory.mkdir(parents=True, exist_ok=True)
    detect = directory / "detect"
    detect.mkdir(exist_ok=True)
    rows = ["#include \"wkw120vxd.h\"", "",
            "static const WKW120_NAME names[] = {"]
    exports = ["EXPORTS"]
    numbers = {name: number for number, name in enumerate(DETECTORS, 1)}
    for name, symbol, width in EXPORTS:
        number = numbers[name]
        rows.append(f'    {{ "{name}", {number}, 0, -1 }},')
        exports.append(f"    {name}=_{symbol}@{width}")
    rows.extend(("};", "const WKW120_ENTRY WkW120Entries[] = {",
                 '    { "ndis.sys", "WKN51L.SYS", "WkN51Initialize", names,',
                 "      sizeof(names) / sizeof(names[0]) }",
                 "};", "const unsigned short WkW120EntryCount = 1;"))
    rows.extend(("", "static const WKW120_NAME feNames[] = {"))
    fe_exports = ["EXPORTS"]
    for name, symbol, width in sorted(FE_EXPORTS + FE_SHARED_EXPORTS):
        rows.append(f'    {{ "{name}", {numbers[name]}, 0, -1 }},')
        fe_exports.append(f"    {name}=_{symbol}@{width}")
    rows.extend(("};", "const WKW120_ENTRY WkN50Entry =",
                 '    { "ndis.sys", "WKN50F.SYS", "WkN50Initialize", feNames,',
                 "      sizeof(feNames) / sizeof(feNames[0]) };"))
    fe_exports.extend(("    WkN50Initialize=_WkN50Initialize@0",
                       "    WkW120SetRegistered=_WkW120SetRegistered@8"))
    header = ("extern const WKW120_ENTRY WkN50Entry;",
              f"#define WKN50_MINIPORT {numbers[FE_GATES[0]]}",
              f"#define WKN50_IM_DEVICE {numbers[FE_GATES[1]]}",
              f'#define WKN50_DEREGISTER {numbers["NdisMDeregisterDevice"]}',
              f"#define WKN51_EXPORT_COUNT {len(EXPORTS)}",
              f"#define WKN51_DETECTOR_COUNT {len(DETECTORS)}",
              f"#define WKN51_NATIVE_NDIS {numbers[GATES[0]]}",
              f"#define WKN51_SAFE_QUERY {numbers[GATES[1]]}")
    exports.extend(("    WkN51Initialize=_WkN51Initialize@0",
                    "    WkN51PowerSource=_WkN51PowerSource@4",
                    "    WkN51SetNativeLookup=_WkN51SetNativeLookup@4",
                    "    WkW120SetRegistered=_WkW120SetRegistered@8"))
    for file, lines in (("wkn51names.c", rows), ("wkn51detect.h", header),
                        ("wkn51l.def", exports), ("wkn50f.def", fe_exports)):
        (directory / file).write_bytes(("\r\n".join(lines) + "\r\n").encode("ascii"))
    for name, number in numbers.items():
        (detect / f"WKD{number:05d}.SYS").write_bytes(image("ndis.sys", name))


if __name__ == "__main__":
    generate(Path(sys.argv[1]))
