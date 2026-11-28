"""Emit the VxD table, its detectors and the export definition together.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import sys
from pathlib import Path

from mkdetect import image

EXPORTS = (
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


def generate(directory):
    directory.mkdir(parents=True, exist_ok=True)
    detect = directory / "detect"
    detect.mkdir(exist_ok=True)
    rows = ["#include \"wkw120vxd.h\"", "",
            "static const WKW120_NAME names[] = {"]
    exports = ["EXPORTS"]
    for number, (name, symbol, width) in enumerate(EXPORTS, 1):
        rows.append(f'    {{ "{name}", {number}, 0, -1 }},')
        exports.append(f"    {name}=_{symbol}@{width}")
    rows.extend(("};", "const WKW120_ENTRY WkW120Entries[] = {",
                 '    { "ndis.sys", "WKN51L.SYS", "WkN51Initialize", names,',
                 "      sizeof(names) / sizeof(names[0]) }",
                 "};", "const unsigned short WkW120EntryCount = 1;"))
    header = (f"#define WKN51_EXPORT_COUNT {len(EXPORTS)}",
              f"#define WKN51_NATIVE_NDIS {len(EXPORTS) + 1}",
              f"#define WKN51_SAFE_QUERY {len(EXPORTS) + 2}")
    exports.extend(("    WkN51Initialize=_WkN51Initialize@0",
                    "    WkW120SetRegistered=_WkW120SetRegistered@8"))
    for file, lines in (("wkn51names.c", rows), ("wkn51detect.h", header),
                        ("wkn51l.def", exports)):
        (directory / file).write_bytes(("\r\n".join(lines) + "\r\n").encode("ascii"))
    names = tuple(row[0] for row in EXPORTS) + GATES
    for number, name in enumerate(names, 1):
        (detect / f"WKD{number:05d}.SYS").write_bytes(image("ndis.sys", name))


if __name__ == "__main__":
    generate(Path(sys.argv[1]))
