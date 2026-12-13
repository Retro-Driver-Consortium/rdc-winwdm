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
# New names go after the existing FE detectors to preserve kit filenames.
LATE_EXPORTS = (("NdisMRegisterUnloadHandler", "registerUnload", 8),)
# Exports that 98 SE and Me give natively but 98 FE does not.
SE_ME_EXPORTS = (("NdisGetPoolFromPacket", "packetPool", 4),)
# First Edition only, after every earlier detector (record 0044, section 3.3.2).
FE_STRING_EXPORTS = (("NdisInitializeString", "WkN50InitializeString", 8),)
FE_COV_EXPORTS = (
    ("NdisGetCurrentProcessorCounts", "WkN50ProcessorCounts", 12),
    ("NdisIMCopySendPerPacketInfo", "WkN50CopySendInfo", 8),
    ("NdisMQueryAdapterInstanceName", "WkN50InstanceName", 8),
)
# DEF aliases use explicit stdcall/fastcall decoration and leave the
# cdecl spelling for LINK to decorate.
FE_COMPANIONS = (
    ("ntoskrnl.exe", "feKernel", (
        ("ExFreePoolWithTag", "_Wk51ExFreePoolWithTag@8"),
        ("InterlockedPopEntrySList", "@Wk51InterlockedPopEntrySList@4"),
        ("InterlockedPushEntrySList", "@Wk51InterlockedPushEntrySList@8"),
        ("IoCsqInitialize", "_Wk51IoCsqInitialize@28"),
        ("IoCsqInsertIrp", "_Wk51IoCsqInsertIrp@12"),
        ("IoCsqRemoveNextIrp", "_Wk51IoCsqRemoveNextIrp@8"),
        ("IoReuseIrp", "_Wk51IoReuseIrp@8"),
        ("KeBugCheck", "_Wk51KeBugCheck@4"),
        ("RtlCharToInteger", "_Wk51RtlCharToInteger@12"),
        ("WmiQueryTraceInformation", "_Wk51WmiQueryTraceInformation@20"),
        ("WmiTraceMessage", "Wk51WmiTraceMessage"),
        ("ZwOpenFile", "_Wk51ZwOpenFile@24"),
        ("ZwQuerySystemInformation", "_Wk51QuerySystemInformation@16"),
        ("_aulldvrm", "_Wk51Aulldvrm@0"),
    )),
    ("hal.dll", "feHal", (
        ("KeLowerIrql", "_Wk51KeLowerIrql@4"),
        ("KeRaiseIrqlToDpcLevel", "_Wk51KeRaiseIrqlToDpcLevel@0"),
    )),
)
# Record 0044, sections 3.2.1 and 3.3.2. Me has the common names natively.
FE_SE_EXPORTS = (
    ("NdisClGetProtocolVcContextFromTapiCallId", "WkN51TapiContext", 12),
    ("NdisMCmRequest", "WkN51MCmRequest", 16),
    ("NdisIMCancelInitializeDeviceInstance", "WkN51CancelInitialize", 8),
    ("NdisQueryBindInstanceName", "WkN51QueryBindName", 8),
)
FE_BINDING_EXPORTS = (
    ("NdisSetProtocolFilter", "WkN50SetProtocolFilter", 32),
    ("NdisIMAssociateMiniport", "WkN50AssociateMiniport", 8),
    ("NdisReEnumerateProtocolBindings", "WkN50ReEnumerateBindings", 4),
    ("NdisGetReceivedPacket", "WkN50GetReceivedPacket", 8),
    ("NdisCoAssignInstanceName", "WkN50AssignInstanceName", 12),
)
FE_SE_FIRST_DETECTOR = 70

# Names 98 FE and 98 SE give natively and Me does not: the FDDI filter
# library (record 0044, section 3.3.4). The Dpr forms share the bodies.
# Their detectors are numbered from FDDI_FIRST_DETECTOR, after the numbers
# that v1.3 and its folded branches hold, so no kit file name moves.
FDDI_FIRST_DETECTOR = 80
FDDI_EXPORTS = (
    ("FddiChangeFilterLongAddresses", "fddiChangeLong", 24),
    ("FddiChangeFilterShortAddresses", "fddiChangeShort", 24),
    ("FddiCreateFilter", "fddiCreate", 36),
    ("FddiDeleteFilter", "fddiDelete", 4),
    ("FddiDeleteFilterOpenAdapter", "fddiDeleteOpen", 12),
    ("FddiFilterAdjust", "fddiAdjust", 20),
    ("FddiFilterDprIndicateReceive", "fddiIndicate", 36),
    ("FddiFilterDprIndicateReceiveComplete", "fddiComplete", 4),
    ("FddiFilterIndicateReceive", "fddiIndicate", 36),
    ("FddiFilterIndicateReceiveComplete", "fddiComplete", 4),
    ("FddiNoteFilterOpenAdapter", "fddiNoteOpen", 16),
    ("FddiNumberOfOpenFilterLongAddresses", "fddiOpenLong", 8),
    ("FddiNumberOfOpenFilterShortAddresses", "fddiOpenShort", 8),
    ("FddiQueryGlobalFilterLongAddresses", "fddiGlobalLong", 20),
    ("FddiQueryGlobalFilterShortAddresses", "fddiGlobalShort", 20),
    ("FddiQueryOpenFilterLongAddresses", "fddiQueryLong", 24),
    ("FddiQueryOpenFilterShortAddresses", "fddiQueryShort", 24),
    ("FddiShouldAddressLoopBack", "fddiLoopBack", 12),
)
EXPORTS = tuple(sorted(ORIGINAL_EXPORTS + ADDED_EXPORTS + LATE_EXPORTS +
                       SE_ME_EXPORTS + FE_SE_EXPORTS + FDDI_EXPORTS))
FE_EXPORTS = (
    ("NdisBufferLength", "WkN50BufferLength", 4),
    ("NdisGetVersion", "WkN50GetVersion", 0),
    ("NdisMDeregisterDevice", "WkN50DeregisterDevice", 4),
    ("NdisMRegisterDevice", "WkN50RegisterDevice", 24),
    # A gate name: its detector (the Me gate) is numbered already, so the
    # row adds no detector and moves no kit file name.
    ("NdisQueryBufferSafe", "WkN50QueryBufferSafe", 16),
)
FE_SHARED_EXPORTS = tuple(row for row in ORIGINAL_EXPORTS + ADDED_EXPORTS + LATE_EXPORTS
                          if row[0] not in ("NdisGetVersion", "WkN51NativeProbe"))
FE_GATES = ("NdisMRegisterMiniport", "NdisIMRegisterDevice")
# Second Edition names First Edition publishes: the reader-writer lock trio
# and NdisMSetMiniportSecondary (record 0044, section 3.3.2).
FE_GAP_EXPORTS = (("NdisAcquireReadWriteLock", "WkN50AcquireReadWriteLock", 12),
                  ("NdisInitializeReadWriteLock", "WkN50InitializeReadWriteLock", 4),
                  ("NdisMSetMiniportSecondary", "WkN50SetMiniportSecondary", 8),
                  ("NdisReleaseReadWriteLock", "WkN50ReleaseReadWriteLock", 8))
# Retain the original detector file names when Setup refreshes the kit.
DETECTORS = (tuple(row[0] for row in ORIGINAL_EXPORTS) + GATES +
             tuple(row[0] for row in ADDED_EXPORTS) + FE_GATES +
             tuple(row[0] for row in FE_EXPORTS if row[0] not in GATES and row[0] != "NdisGetVersion") +
             tuple(row[0] for row in LATE_EXPORTS) +
             tuple(row[0] for row in SE_ME_EXPORTS) +
             tuple(row[0] for row in FE_STRING_EXPORTS) +
             tuple(row[0] for row in FE_GAP_EXPORTS) +
             tuple(row[0] for row in FE_COV_EXPORTS))
# The generator and installer stand-ins share this numbered import list.
DETECTOR_IMPORTS = tuple(("ndis.sys", name) for name in DETECTORS) + tuple(
    (module, name) for module, _, entries in FE_COMPANIONS for name, _ in entries
)
def detector_numbers():
    # Leave room for the earlier group without renumbering the binding names.
    assert len(DETECTOR_IMPORTS) < 70
    numbers = dict(enumerate(DETECTOR_IMPORTS, 1))
    binding = (("ndis.sys", row[0]) for row in FE_SE_EXPORTS + FE_BINDING_EXPORTS)
    numbers.update(enumerate(binding, FE_SE_FIRST_DETECTOR))
    # The FDDI names after both runs (record 0044, section 3.3.4).
    assert max(numbers) < FDDI_FIRST_DETECTOR
    numbers.update((number, ("ndis.sys", row[0]))
                   for number, row in enumerate(FDDI_EXPORTS, FDDI_FIRST_DETECTOR))
    return numbers


def generate(directory):
    directory.mkdir(parents=True, exist_ok=True)
    detect = directory / "detect"
    detect.mkdir(exist_ok=True)
    rows = ["#include \"wkw120vxd.h\"", "",
            "static const WKW120_NAME names[] = {"]
    exports = ["EXPORTS"]
    detectors = detector_numbers()
    numbers = {pair: number for number, pair in detectors.items()}
    ndis_numbers = {name: number for (module, name), number in numbers.items()
                    if module == "ndis.sys"}
    for name, symbol, width in EXPORTS:
        number = ndis_numbers[name]
        rows.append(f'    {{ "{name}", {number}, 0, -1 }},')
        exports.append(f"    {name}=_{symbol}@{width}")
    rows.extend(("};", "const WKW120_ENTRY WkW120Entries[] = {",
                 '    { "ndis.sys", "WKN51L.SYS", "WkN51Initialize", names,',
                 "      sizeof(names) / sizeof(names[0]) }",
                 "};", "const unsigned short WkW120EntryCount = 1;"))
    rows.extend(("", "static const WKW120_NAME feNames[] = {"))
    fe_exports = ["EXPORTS"]
    for name, symbol, width in sorted(FE_EXPORTS + FE_SHARED_EXPORTS + FE_STRING_EXPORTS +
                                      FE_GAP_EXPORTS + FE_COV_EXPORTS +
                                      FE_SE_EXPORTS + FE_BINDING_EXPORTS):
        rows.append(f'    {{ "{name}", {ndis_numbers[name]}, 0, -1 }},')
        fe_exports.append(f"    {name}=_{symbol}@{width}")
    rows.extend(("};", "const WKW120_ENTRY WkN50Entry =",
                 '    { "ndis.sys", "WKN50F.SYS", "WkN50Initialize", feNames,',
                 "      sizeof(feNames) / sizeof(feNames[0]) };"))
    for module, array, entries in FE_COMPANIONS:
        rows.append(f"static const WKW120_NAME {array}Names[] = {{")
        for name, symbol in sorted(entries):
            rows.append(f'    {{ "{name}", {numbers[module, name]}, 0, -1 }},')
            fe_exports.append(f"    {name}={symbol}")
        rows.extend(("};", f"const WKW120_ENTRY WkN50{array[2:]}Entry =",
                     f'    {{ "{module}", "WKN50F.SYS", "WkN50Initialize", {array}Names,',
                     f"      sizeof({array}Names) / sizeof({array}Names[0]) }};"))
    fe_exports.extend(("    WkN50Initialize=_WkN50Initialize@0",
                       "    WkW120SetRegistered=_WkW120SetRegistered@8"))
    header = ("extern const WKW120_ENTRY WkN50Entry;",
              "extern const WKW120_ENTRY WkN50KernelEntry, WkN50HalEntry;",
              f"#define WKN50_MINIPORT {ndis_numbers[FE_GATES[0]]}",
              f"#define WKN50_IM_DEVICE {ndis_numbers[FE_GATES[1]]}",
              f'#define WKN50_DEREGISTER {ndis_numbers["NdisMDeregisterDevice"]}',
              f'#define WKN50_GAP_FIRST {ndis_numbers[FE_GAP_EXPORTS[0][0]]}',
              f'#define WKN50_GAP_COUNT {len(FE_GAP_EXPORTS)}',
              f"#define WKN51_EXPORT_COUNT {len(EXPORTS)}",
              f"#define WKN51_FE_SE_FIRST {FE_SE_FIRST_DETECTOR}",
              f"#define WKN51_FE_SE_COUNT {len(FE_SE_EXPORTS)}",
              f"#define WKN50_BINDING_COUNT {len(FE_BINDING_EXPORTS)}",
              f"#define WKN51_DETECTOR_COUNT {max(detectors)}",
              f"#define WKN51_FDDI_COUNT {len(FDDI_EXPORTS)}",
              f"#define WKN51_FDDI_FIRST {FDDI_FIRST_DETECTOR}",
              f"#define WKN51_NATIVE_NDIS {ndis_numbers[GATES[0]]}",
              f"#define WKN51_SAFE_QUERY {ndis_numbers[GATES[1]]}")
    exports.extend(("    WkN51Initialize=_WkN51Initialize@0",
                    "    WkN51PowerSource=_WkN51PowerSource@4",
                    "    WkN51SetNativeLookup=_WkN51SetNativeLookup@4",
                    "    WkW120SetRegistered=_WkW120SetRegistered@8"))
    for file, lines in (("wkn51names.c", rows), ("wkn51detect.h", header),
                        ("wkn51l.def", exports), ("wkn50f.def", fe_exports)):
        (directory / file).write_bytes(("\r\n".join(lines) + "\r\n").encode("ascii"))
    for number, (module, name) in sorted(detectors.items()):
        (detect / f"WKD{number:05d}.SYS").write_bytes(image(module, name))


if __name__ == "__main__":
    generate(Path(sys.argv[1]))
