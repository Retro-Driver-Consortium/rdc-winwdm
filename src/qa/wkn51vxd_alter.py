"""Check that the fake loader and native library tests detect regressions.

Copyright (c) 2026 Retro Driver Consortium.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import csv
import os
import re
import runpy
import shlex
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

SRC = Path(__file__).resolve().parents[1]
ALTERED = (
    ("skip unknown native gate", "if (native < 0)", "if (native < -1)"),
    ("load FE without its publication callback",
     "!WkW120PeldrGetProcAddress(*module, WKW120_SET_REGISTERED, 0)) {",
     "(!firstEdition && !WkW120PeldrGetProcAddress(*module, WKW120_SET_REGISTERED, 0))) {"),
    ("skip FE miniport detector", "long miniport = wkReadDetection(WKN50_MINIPORT);", "long miniport = 1;"),
    ("overlap the FE native ordinals", "publication.OrdinalBase = 0x1000;", "publication.OrdinalBase = 1;"),
    ("mix the FE register thunk with native deregistration", "detector == WKN50_DEREGISTER && answer",
     "detector == WKN50_DEREGISTER && !answer"),
    ("skip FE intermediate device detector", "long imDevice = wkReadDetection(WKN50_IM_DEVICE);", "long imDevice = 1;"),
    ("mislabel an unknown FE detector", "if (miniport < 0 || imDevice < 0)",
     "if (miniport < -1 || imDevice < -1)"),
    ("mislabel the unexpected safe query", 'wkN51Log("unexpected native gate present: ", "NdisQueryBufferSafe");',
     'wkN51Log("native gate absent: ", "NdisMRegisterDevice");'),
    ("choose common buffer mapper on Me", 'entry->Library = "WKN51M.SYS";', "(void)entry;"),
    ("allow an unknown detector", "if (answer < 0) {", "if (answer < -1) {"),
    ("cache by export order", "wkN51Detection[detector - 1] = (signed char)answer;",
     "wkN51Detection[i] = (signed char)answer;"),
    ("keep a native name", "return wkN51Detection[number - 1];", "return 0;"),
    ("ignore detector release failure", "if (WkW120PeldrFreeModule(module, 0) != 0) {",
     "if (WkW120PeldrFreeModule(module, 0) > 0) {"),
    ("return the native IAT cell itself", "return iat ? *iat : 0;", "return iat;"),
    ("requery the initialization service for the DOS fallback",
     "return wkN51WindowsDirectory[0] ? wkN51WindowsDirectory : 0;",
     "return (void *)WkW120ConfigDirectory();"),
    ("requery the initialization service for the companion",
     "dir = wkN51WindowsDirectory;", "dir = WkW120ConfigDirectory();"),
    ("omit the companion's SYSTEM folder",
     r'for (dir = "SYSTEM\\"; *dir; ++dir) *end++ = *dir;', '(void)dir;'),
    ("omit the companion separator",
     r"if (end[-1] != '\\') *end++ = '\\';", "(void)end;"),
    ("duplicate a trailing companion separator",
     r"if (end[-1] != '\\') *end++ = '\\';", r"*end++ = '\\';"),
    ("lose the resident directory",
     "wkN51WindowsDirectory[i] = dir[i];", "wkN51WindowsDirectory[i] = 0;"),
    ("ignore AC notifications", "function == 7 &&", "function == 8 &&"),
    ("accept unknown AC state", "status.AcLine <= 1", "status.AcLine != 0"),
    ("lose native probe on unload", "if (handle) WkW120PeldrFreeModule(handle, 0);", "(void)handle;"),
    ("publish twice", "if (wkN51TablePublished || wkN51Publishing) return;",
     "if (wkN51Publishing) return;"),
    ("skip the Device_Init fallback", "    WkN51Publish(0);", "    (void)0;"),
    ("accept a missing table handle", "if (!rc && *table) {", "if (!rc) {"),
    ("ignore the node's problem status", "        (status & WKN51_DN_HAS_PROBLEM) && problem ==", "        problem =="),
    ("count other problem codes",
     "(status & WKN51_DN_HAS_PROBLEM) && problem == WKN51_CM_PROB_DEVLOADER_FAILED;",
     "(status & WKN51_DN_HAS_PROBLEM) && problem != 0;"),
    ("lose the pre-publication count", 'wkN51ReportDevNodes("Device_Init before ndis.sys publication");',
     'if (publication->Early) wkN51ReportDevNodes("Device_Init before ndis.sys publication");'),
    ("count a different class as Net", "    return (className[0] == 'N'",
     "    if (className[0] == 'U') return 1;\n    return (className[0] == 'N'"),
    ("reject a differently cased Net class", "className[0] == 'N' || className[0] == 'n'",
     "className[0] == 'N'"),
    ("skip nested nodes", "    if (WkN51GetChild(&next, node, 0) == 0) return next;\n", ""),
    ("publish a name found by the hook", "if (!hooked && !detected) missing[kept++]", "if (!detected) missing[kept++]"),
    ("silence detector disagreements", 'wkN51Log("full lookup disagrees with detector: ", name->Name);',
     "(void)name;"),
    ("publish above the ordinal range", "kept && (unsigned)(kept - 1) > UINT_MAX - base",
     "kept && (unsigned)(kept - 1) > UINT_MAX - base / 2"),
    ("drop the supplement on ordinal overflow", 'wkN51Log("supplement exceeds the ordinal range", "");',
     'wkN51Log("supplement exceeds the ordinal range", "");\n        entry->Count = 0;'),
    ("skip native lookup and power at a nonzero base",
     "if (!setLookup) return 0;",
     "if (!setLookup || ((const WKN51_PUBLICATION *)ctx)->OrdinalBase) return 0;"),
    ("shadow a confirmed native name on ordinal overflow",
     "if (haveNames && WkN51FullLookupHas(name->Name)) continue;", "(void)haveNames;"),
    ("register at the legacy base during full lookup", "if (override) ordinalBase = override;",
     "if (override && override == 0x1000) ordinalBase = override;"),
)

NO_DETECTOR_ALTERED = (
    ("require a detector for fallback", "if (!*firstEdition) continue;",
     "if (!*firstEdition && WkN51FullLookupBase()) continue;"),
    ("publish names without either reading", "if (!name->Detect) continue;",
     "if (!name->Detect && haveNames) continue;"),
    ("ignore a hooked name without a detector", "if (!hooked && !detected) missing[kept++]",
     "if ((!name->Detect || !hooked) && !detected) missing[kept++]"),
    ("omit an absent name without a detector", "if (!hooked && !detected) missing[kept++]",
     "if (name->Detect && !hooked && !detected) missing[kept++]"),
)


FE_ALTERED = (
    ("read the NT MDL byte count",
     "    PVOID va;\n    unsigned len;\n\n    NdisQueryBuffer(buffer, &va, &len);\n    return len;",
     "    return MmGetMdlByteCount(buffer);"),
    ("skip shared initialization", "return WkN51Initialize();", "return 0;"),
    ("discard native requests", "owner ? owner->Native[major]", "owner ? NULL"),
    ("leave a new device initializing", "device->Flags &= ~DO_DEVICE_INITIALIZING;", "(void)device;"),
    ("retain a failed link's device", "deleteControl(control);\n            goto done;", "goto done;"),
    ("deregister with the link still present", "return IoDeleteSymbolicLink(&control->Alias);", "return STATUS_SUCCESS;"),
    ("keep hooks after the last control device", "detach = !--owner->Devices && !owner->Unloading;", "detach = !owner->Devices-- && !owner->Unloading;"),
    ("skip native unload", "if (nativeUnload && nativeUnload != unloadControl) nativeUnload(driver);", "(void)nativeUnload;"),
    ("leave an unload-time device", "unlinkControl(control);\n        deleteControl(control);",
     "(void)control;"),
    ("remove dispatch before native teardown finishes", "detach = !--owner->Devices && !owner->Unloading;",
     "detach = !--owner->Devices && (!owner->Unloading || !control->Alias.Length);"),
    ("leave the unload hook after deregistration", "driver->DriverUnload = owner->NativeUnload;",
     "(void)driver;"),
    ("register before native dispatch is ready", "!driver->MajorFunction[IRP_MJ_CREATE]",
     "0"),
    ("skip cleanup when native unload is absent", "driver->DriverUnload = unloadControl;",
     "if (owner->NativeUnload) driver->DriverUnload = unloadControl;"),
    ("lose the original link name", "control->Alias.Buffer[i] = alias->Buffer[i];", "control->Alias.Buffer[i] = 0;"),
    ("report the native version", "return 0x00050000UL;", "return 0x00040001UL;"),
)


LIBRARY_ALTERED = (
    ("read the first buffer's MDL count", "queryBuffer(*first, va, length, priority);",
     "queryBuffer(*first, va, length, priority); *length = MmGetMdlByteCount(*first);"),
    ("walk the MDL link", "b = Wk51NextBuffer(*first)", "b = (*first)->Next"),
    ("check the destination offset against the MDL count", "if (doff >= dl)",
     "if (doff >= MmGetMdlByteCount(dm))"),
    ("check the source offset against the MDL count", "if (soff >= sl)",
     "if (soff >= MmGetMdlByteCount(sm))"),
    ("wrap the packet total", "if (span > UINT_MAX - *total)", "if (0)"),
    ("derive a partial ID from the sign of the new count",
     "KIRQL old;\n    ULONG id;\n    KeAcquireSpinLock(&lock, &old);\n    id = cancelCounter++;\n"
     "    KeReleaseSpinLock(&lock, old);\n    return Wk51PartialCancelId(id);",
     "LONG NdisInterlockedIncrement(PLONG);\n"
     "    return Wk51PartialCancelId((ULONG)NdisInterlockedIncrement((PLONG)&cancelCounter) - 1);"),
    ("keep notifying a stopped subscriber", "*link = listener->Next;", "(void)link;"),
    ("report 5.1 to an unrouted driver", "return 0x00050000;", "return 0x00050001;"),
    ("use shared-data alignment for DMA", "return HalGetDmaAlignmentRequirement();", "return alignment();"),
    ("omit lock initialization", "KeInitializeSpinLock(&lock);\n    return 0;", "return 0;"),
    ("retain the old publication", "published = names;", "if (!published) published = names;"),
    ("include the first unpublished name", "i < publishedCount;", "i < publishedCount + (published != NULL);"),
    ("fold the published name", "equal(published[i].Name, ascii, 0)", "equal(published[i].Name, ascii, 1)"),
    ("accept inconsistent descriptor spacing", "stride == address[2] - address[1] &&", "stride &&"),
    ("accept inconsistent OOB offsets", "oob != packets[1]->Private.NdisPacketOobOffset ||\n        oob != packets[2]->Private.NdisPacketOobOffset", "0"),
)
MAPPER_ALTERED = (
    ("omit the native address output on a later buffer",
     "NdisQueryBuffer(buffer, &unused, &length);",
     "(void)unused; NdisQueryBuffer(buffer, NULL, &length);"),
    ("use the safe mapper on Second Edition", "(void)priority;\n    NdisQueryBuffer(buffer, address, length);",
     "NdisQueryBufferSafe(buffer, address, length, priority);"),
)
SAFE_ALTERED = (
    ("omit the native address output after a failed safe mapping",
     "if (!*address) *length = bufferLength(buffer);",
     "if (!*address) NdisQueryBuffer(buffer, NULL, length);"),
    ("use the legacy mapper on Me", "NdisQueryBufferSafe(buffer, address, length, priority);",
     "(void)priority; NdisQueryBuffer(buffer, address, length);"),
    ("lose the mapping priority", "NdisQueryBufferSafe(buffer, address, length, priority);",
     "NdisQueryBufferSafe(buffer, address, length, 0); (void)priority;"),
    ("discard copied bytes on mapping failure", "if (!dv || !sv) break;", "if (!dv || !sv) { *done = 0; break; }"),
)
ROUTE_ALTERED = (
    ("use the sign as the send completion trace count",
     'traceSend(&traces, "send complete", status);',
     'LONG NdisInterlockedIncrement(PLONG);\n'
     '        if ((ULONG)NdisInterlockedIncrement((PLONG)&traces) <= 24) routeStatus("send complete", status);'),
    ("use the sign as the miniport send trace count",
     'traceSend(&traces, "miniport send return", r);',
     'LONG NdisInterlockedIncrement(PLONG);\n'
     '        if ((ULONG)NdisInterlockedIncrement((PLONG)&traces) <= 24) routeStatus("miniport send return", r);'),
    ("trace a prepared native send past the limit", "if (traces < 24) {", "if (traces <= 24) {"),
    ("drop the last prepared native send trace", "if (traces < 24) {", "if (traces < 23) {"),
    ("trace the wrong native send status",
     'if (trace) routeStatus("prepared native send", *status);',
     'if (trace) routeStatus("prepared native send", WK51_FAILURE);'),
    ("accept a truncated DWORD", "available >= 4", "available >= 3"),
    ("opt in with any nonzero value", "length == 4 && value == 1", "length == 4 && value != 0"),
    ("reject the opt-in value", "length == 4 && value == 1", "length == 4 && value == 0"),
    ("accept a nonnumeric Net instance", "path->Buffer[i] > L'9'", "path->Buffer[i] > L'z'"),
    ("allow a non-leaf companion name",
     "if (!WkN51DosCompanion(leaf, n - 1)) return 0;",
     "(void)WkN51DosCompanion(leaf, n - 1);"),
    ("skip the bound native probe", "return WkN51NativeProbe(WK51_NATIVE_FIND, nativeLease, symbol);",
     "(void)symbol; return NULL;"),
    ("reject a single-send resource retry", "s->State == PREPARED || s->State == QUEUED", "s->State == PREPARED"),
    ("carry an old cancellation into a resubmission", "s->Cancelled = FALSE;", "(void)s;"),
    ("cancel a resource-refused send", "if (!s->NativeOwned || s->Binding != binding", "if (s->Binding != binding"),
    ("leave native sends attached at halt", "retireSends(a->Handle, FALSE);", "(void)a;"),
    ("leave native sends attached on surprise removal", "retireSends(a->Handle, TRUE);", "(void)a;"),
    ("discard the late-completion guard", "if (surprise && !s->RemovalHold)", "if (surprise && s->RemovalHold)"),
    ("keep a retired adapter handle", "if (!surprise) s->Adapter = NULL;", "(void)surprise;"),
    ("keep a stale native descriptor", "s->Native = NULL;", "(void)s;"),
    ("leak unattached sends at unload", "retireSends(NULL, FALSE);", "(void)d;"),
    ("look up an unsupported native pool query", '!name || equal(name, "NdisGetPoolFromPacket", 0)', "!name"),
    ("allow an NDIS ordinal from a native companion", '!name || equal(name, "NdisGetPoolFromPacket", 0)',
     'name && equal(name, "NdisGetPoolFromPacket", 0)'),
    ("fail a deserialized batch on translation allocation failure",
     "if (deserialized) NdisMSendComplete(a->Handle, packets[i], status);\n        else",
     "if (deserialized) NdisMSendComplete(a->Handle, packets[i], WK51_FAILURE);\n        else"),
    ("retain native ownership after deserialized allocation failure",
     "if (deserialized || status == WK51_ABORTED) put = endOwnership(s);",
     "if (status == WK51_ABORTED) put = endOwnership(s);"),
    ("report resources for a canceled batch send",
     "if (status == WK51_RESOURCES && s->Cancelled) status = WK51_ABORTED;",
     "if (status == WK51_RESOURCES && s->Cancelled) status = WK51_RESOURCES;"),
    ("retain native ownership for a serialized canceled batch send",
     "if (deserialized || status == WK51_ABORTED) put = endOwnership(s);",
     "if (deserialized) put = endOwnership(s);"),
    ("drop the native ownership reference", "s->Refs += 2;", "s->Refs += 1;"),
    ("send an ineligible native packet", "if (s && s->State != QUEUED) *status = WK51_FAILURE;",
     "if (s && s->State != QUEUED) *status = WK51_OK;"),
    ("omit the DOS device name", 'dos[] = "\\\\DosDevices\\\\"',
     'dos[] = "\\\\SystemRoot\\\\"'),
    ("reject a companion value absent from an older adoption",
     "if (status == STATUS_OBJECT_NAME_NOT_FOUND) return 1;",
     "if (status == STATUS_OBJECT_NAME_NOT_FOUND) return 0;"),
    ("accept an invalid companion registry type",
     "value->Type == REG_SZ && ", ""),
    ("accept an odd byte count in the companion value",
     "!(value->DataLength % sizeof(WCHAR))", "1"),
    ("accept companion data beyond the registry response",
     "value->DataLength <= returned - header &&", "value->DataLength <= capacity - header &&"),
    ("refuse the rooted relative Net key", "start != 17 && ", ""),
    ("bypass the per-image version thunk", 'E("NdisGetVersion", version)',
     'E("NdisGetVersion", alignment)'),
    ("match only the ID", "s->Binding != binding || s->CancelId != id", "((void)binding, s->CancelId != id)"),
    ("match only the binding", "s->Binding != binding || s->CancelId != id", "s->Binding != binding"),
    ("reuse the protocol's ID on the miniport shadow", "s->CancelId ? s : NULL", "s->CancelId"),
    ("ignore cancellation before native dispatch", "if (s->Cancelled) {", "if (s->Cancelled && s->Adapter) {"),
    ("forget cancellation during dispatch", "status == WK51_PENDING && s->Cancelled &&",
     "status == WK51_PENDING && !s->Cancelled &&"),
    ("complete the miniport shadow natively", "packet = s->Native;", "(void)s->Native;"),
    ("complete a routed send twice", "s->State != DISPATCHING && s->State != MINIPORT_PENDING",
     "s->State != COMPLETED && s->State != DISPATCHING && s->State != MINIPORT_PENDING"),
    ("lose the new miniport timer context", "m->MiniportTimerContext = c;", "t->Dpc.DeferredContext = c; (void)m;"),
    ("submit 5.1 to native registration", "translated.MinorNdisVersion = 0;", "translated.MinorNdisVersion = 1;"),
    ("use another adapter's serialization", "else if (a->Attributes & WK51_DESERIALIZE)",
     "else if (adapters->Attributes & WK51_DESERIALIZE)"),
    ("always report AC", "powerProfile = onAc ? 1 : 0;", "powerProfile = onAc ? 1 : 1;"),
    ("skip the 9x halt notification", "if (notify) tellSurprise(a);", "(void)notify;"),
    ("mislabel surprise removal", "chars.PnPEventNotifyHandler(a->Context, WK51_SURPRISE, NULL, 0);",
     "chars.PnPEventNotifyHandler(a->Context, 6, NULL, 0);"),
)


EXPORT_PROBE_ALTERED = (
    ("accept an absent call object",
     "    if (!object || !object->Code",
     "    if (!object) return WKN_EXP_OK;\n    if (!object->Code"),
    ("omit the signature hit", "++image->Result->ScanHits;", "(void)image->Result->ScanHits;"),
    ("count an unreadable call as accepted",
     "if (!call.HasPushes || call.Ambiguous) return WKN_EXP_PUSHES;",
     "if (!call.HasPushes || call.Ambiguous) { ++image->Result->AcceptedCalls; return WKN_EXP_PUSHES; }"),
    ("omit the name terminator from the hash",
     "        do {\n            hash = (hash ^ *name) * 16777619u;\n        } while (*name++);",
     "        while (*name) hash = (hash ^ *name++) * 16777619u;"),
    ("hash only the low half of each ordinal", "for (j = 0; j < 4; ++j)", "for (j = 0; j < 2; ++j)"),
    ("wrap the system table's next ordinal",
     "if (args[FUNCTIONS] > UINT_MAX - args[BASE]) return WKN_EXP_ORDINAL;",
     "(void)args;"),
)

LOADER_TRACE_ALTERED = (
    ("trace with a zero DWORD", "traceValue == 1", "traceValue <= 1"),
    ("accept the wrong registry type", "traceType == 4 && ", ""),
    ("accept a short registry value", "traceSize == 4 && ", ""),
    ("ignore a registry query failure", "traceStatus == 0 && ", "(traceStatus == 0 || traceStatus == 2) && "),
    ("drop the loader status", 'kind, result, name[0] ? name : "?"', 'kind, 0u, name[0] ? name : "?"'),
    ("read the output module handle as the file name", "stack ? dword(stack + 8) : 0",
     "stack ? dword(stack + 4) : 0"),
    ("read the DLL buffer for an undefined import", "sizeOffset = 24;", "sizeOffset = 16;"),
    ("ignore the error buffer size", "dword(stack + sizeOffset));", "sizeof(name));"),
    ("report missing names on success", "result == (unsigned)UNDEFINED_IMPORT",
     "(result == 0 || result == (unsigned)UNDEFINED_IMPORT)"),
    ("trace successful procedure lookups", " || (service == GET_PROC_ADDRESS && result)", ""),
    ("skip the late gate", "if (trace && !loaderEnabled) installLoaderTrace();", "(void)trace;"),
)

DEVLOADER_ALTERED = (
    ("disable early publication without a service key", "*early = !message;", "*early = 0;"),
    ("enable early publication on zero", "earlyValue == 0", "earlyValue == 1"),
    ("require DWORD 1 for early publication", "earlyValue == 0", "earlyValue != 1"),
    ("accept a wrong early registry type", "earlyType == 4 && ", ""),
    ("accept a short early registry value", "earlySize == 4 && ", ""),
    ("treat a missing value as DWORD zero", "earlyStatus == 0 && ", "(earlyStatus == 0 || earlyStatus == 2) && "),
    ("ignore zero if registry close fails", "        *trace = traceStatus",
     "        if (closeStatus) *early = !message;\n        *trace = traceStatus"),
    ("publish before full lookup can apply", "earlyEnabled = early && !captureApply;",
     "earlyEnabled = early;"),
    ("match only by name", "earlyEnabled && id == 0x28 &&", "earlyEnabled && id != 0 &&"),
    ("match only by id", "i == 4 &&", "i >= 4 &&"),
    ("publish with only tracing enabled", "if (earlyEnabled && id", "if ((earlyEnabled || loaderEnabled) && id"),
    ("skip installing for early publication alone", "if (trace || earlyEnabled) installDevLoaderHook();",
     "if (trace) installDevLoaderHook();"),
    ("leave early publication active at Device_Init", "        earlyEnabled = 0;", "        (void)earlyEnabled;"),
    ("omit the DDB name", 'probeLog("Register_DevLoader ddb=%s", name)', 'probeLog("Register_DevLoader ddb=?")'),
)

LOOKUP_PROBE_ALTERED = (
    ("gate the entry trace on the registry value", 'probeLog("control msg=%x", message);',
     'if (enabled) probeLog("control msg=%x", message);'),
    ("omit the entry trace", 'probeLog("control msg=%x", message);', "(void)message;"),
    ("trace the count instead of the message", 'probeLog("control msg=%x", message);',
     '(void)message; probeLog("control msg=%x", *count);'),
    ("cap the control trace at 63", "if (*count >= 64) return;", "if (*count >= 63) return;"),
    ("cap the control trace at 65", "if (*count >= 64) return;", "if (*count >= 65) return;"),
    ("ignore the probe value", "size == 4 && value == 1", "size == 4"),
    ("ignore a close failure", "queryStatus == 0 && closeStatus == 0", "queryStatus == 0"),
    ("misreport the failed open status", "(unsigned)openStatus, query, close, data", "0u, query, close, data"),
    ("swap the query and close statuses", "(unsigned)openStatus, query, close, data",
     "(unsigned)openStatus, close, query, data"),
    ("omit the late gate line",
     '    probeLog("gate msg=%s read=%x/%s/%s value=%s",',
     '    if (!message) probeLog("gate msg=%s read=%x/%s/%s value=%s",'),
    ("omit the early gate line",
     '    probeLog("gate msg=%s read=%x/%s/%s value=%s",',
     '    if (message) probeLog("gate msg=%s read=%x/%s/%s value=%s",'),
    ("hook a readable off gate", "if (enabled) {\n            observing =",
     "if (!enabled) {\n            observing ="),
    ("install the hook without opt-in", "if (enabled) {\n            observing =",
     "if (message == 0) {\n            observing ="),
    ("install the hook at Device_Init", "        if (enabled) scanNdis();",
     "        if (enabled && !observing) observing = WkN51ProbeHook();\n        if (enabled) scanNdis();"),
    ("log removal when off", 'if (enabled) probeLog("hook remove=%s"',
     'probeLog("hook remove=%s"'),
    ("ignore the probe type", "type == 4 && size == 4 && value == 1", "size == 4 && value == 1"),
    ("ignore the probe size", "type == 4 && size == 4 && value == 1", "type == 4 && value == 1"),
    ("miss critical init", "if (message == 0) {", "if (message == 3) {"),
    ("walk even when the probe is off", "if (enabled) scanNdis();", "scanNdis();"),
    ("report before Init_Complete", "enabled && message == 2", "enabled && message == 3"),
    ("query a different DDB", "WkN51ProbeGetDdb(0x28)", "WkN51ProbeGetDdb(0x27)"),
    ("drop the service table pointer", "control, dword(ddb + DDB_SERVICES)", "control, 0u"),
    ("shorten the device name", "        name[8] = 0;", "        name[7] = name[8] = 0;"),
    ("ignore DDB next", "next = dword(ddb + DDB_NEXT);", "next = 0;"),
    ("walk one extra DDB", "i < DDB_LIMIT; ++i", "i <= DDB_LIMIT; ++i"),
    ("read only the first PTE of a range", "page <= last; ++page", "page <= last; page += last - page + 1"),
    ("accept a non-present PTE", "&& (entry & 1);", "&& entry;"),
    ("read without masking interrupts", "unsigned i, flags = WkN51ProbeMask();", "unsigned i, flags = 0x200;"),
    ("shorten the page runs", "8 * 1024 * 1024", "4 * 1024 * 1024"),
    ("drop the upper page", "(last - first + 1) << PAGE_SHIFT", "(last - first) << PAGE_SHIFT"),
    ("scan the DDB run twice", 'scanRun("control", &controlRun);', 'scanRun("control", &ddbRun);'),
    ("scan matching runs twice",
     "if (ddbRun.Object.Start != controlRun.Object.Start || ddbRun.Object.Length != controlRun.Object.Length)",
     "if (controlRun.Object.Length)"),
    ("skip the scan after a failed hook", '        if (enabled) scanNdis();', '        if (enabled && hookReading.Seen) scanNdis();'),
    ("continue when a snapshot page disappears", "            goto release;",
     "            if (!offset) goto release;\n            break;"),
    ("scan only within each page", "        for (i = 0; i < sizeof(signature)",
     "        if ((offset & (PAGE_BYTES - 1)) > PAGE_BYTES - sizeof(signature)) continue;\n"
     "        for (i = 0; i < sizeof(signature)"),
    ("scan for a different service", "{ 0xcd, 0x20, 0x0c, 0, 0x27, 0 }", "{ 0xcd, 0x20, 0x0d, 0, 0x27, 0 }"),
    ("stop counting at the log cap", "if (++hits > HIT_LIMIT) continue;", "if (hits == HIT_LIMIT) break;\n        ++hits;"),
    ("log more than 64 hits", "if (++hits > HIT_LIMIT) continue;", "if (++hits > HIT_LIMIT + 1) continue;"),
    ("omit the scan's table hash", '        recordTable("scan", site, status, &report, &scanReading);',
     '        (void)scanReading;'),
    ("lose the hook's caller", "phase, state, caller, statusName(status)", "phase, state, 0u, statusName(status)"),
    ("validate only the return address", "liveRead(0, frame, 4 + sizeof(args))", "liveRead(0, frame, 4)"),
    ("lose the hook failure report", 'probeLog("hook install=%s"',
     'probeLog("hook install status=%s"'),
    ("label all calls Device_Init", 'phase = "Sys_Critical_Init";', 'phase = "Device_Init";'),
    ("lose the phase of an unreadable hook frame",
     'probeLog("hook phase=%s state=%x frame=%x status=unreadable", phase, state, call->Frame);',
     'probeLog("hook frame=%x status=unreadable", call->Frame);'),
    ("omit the hook's table hash", '    recordTable("hook", caller, status, &call->Report, &hookReading);',
     '    (void)hookReading;'),
    ("keep observing after unhook fails", "            observing = 0;", "            observing = 1;"),
    ("skip the unhook", "removed = WkN51ProbeUnhook();", "removed = 0;"),
    ("report a refused hook table as unseen",
     "    reading->Seen = 1;\n    if (status != WKN_EXP_OK)",
     "    reading->Seen = status == WKN_EXP_OK;\n    if (status != WKN_EXP_OK)"),
    ("ignore the names and ordinals hash",
     "scanReading.Tables[i].Hash == hookReading.Tables[j].Hash", "hookReading.Tables[j].Hash"),
    ("invert hash agreement", 'if (j == hookReading.Count) return "disagree";',
     'if (j == hookReading.Count) return "agree";'),
    ("apply with any nonzero DWORD", "applyValue == 1", "applyValue != 0"),
    ("apply with the wrong type", "applyType == 4 && applySize == 4", "applySize == 4"),
    ("apply with a short DWORD", "applyType == 4 && applySize == 4", "applyType == 4"),
    ("apply when the late probe gate is off", "applyReady = apply && captureApply &&",
     "applyReady = captureApply &&"),
    ("trust the apply value on an early query error",
     '*apply = WkW120RegQueryValueEx(key, "FullLookupApply", 0, &applyType,\n'
     "                &applyValue, &applySize) == 0 &&",
     '*apply = (WkW120RegQueryValueEx(key, "FullLookupApply", 0, &applyType,\n'
     "                &applyValue, &applySize) == 0 || message == 0) &&"),
    ("trust the apply value on a late query error",
     '*apply = WkW120RegQueryValueEx(key, "FullLookupApply", 0, &applyType,\n'
     "                &applyValue, &applySize) == 0 &&",
     '*apply = (WkW120RegQueryValueEx(key, "FullLookupApply", 0, &applyType,\n'
     "                &applyValue, &applySize) == 0 || message == 1) &&"),
    ("discard the captured name bytes", "nativeNames[pending.Bytes++] = *name;",
     "nativeNames[pending.Bytes++] = *name ? 'x' : 0;"),
    ("use the highest named ordinal", "if (table->LayerBase > pending.Base) pending.Base = table->LayerBase;",
     "if (table->LayerBase > pending.Base) pending.Base = table->HighestOrdinal + 1;"),
    ("use the last table's end", "if (table->LayerBase > pending.Base) pending.Base = table->LayerBase;",
     "pending.Base = table->LayerBase;"),
    ("apply a partial hook reading", "&& !native.Incomplete && !pendingFrame && native.Base;",
     "&& !pendingFrame && native.Base;"),
    ("commit rejected registrations", "status == 0 && !native.Incomplete",
     "(void)status, !native.Incomplete"),
    ("publish the snapshot before chaining", "pending.Incomplete = !stageTable(&call);",
     "pending.Incomplete = !stageTable(&call);\n        native = pending;"),
    ("allow unreadable module names", "!call->Readable || !call->Report.Module", "!call->Readable"),
    ("allow duplicates across hook calls", "if (hasName(name, pending.Count))", "if (!name)"),
    ("suppress the fallback diagnostic", 'if (apply && !applyReady) probeLog("full lookup was not available");',
     "(void)apply;"),
)

HOOK_ALTERED = (
    ("omit the call at control entry", "    call _WkN51ProbeTrace", "    times 5 nop"),
    ("redirect the control trace", "    call _WkN51ProbeTrace", "    call _WkW120VxdKernel32"),
    ("redirect the hook observer", "    call _WkN51ProbeObserve", "    call _WkW120VxdKernel32"),
    ("pass the wrong message register", "    push eax\n    call _WkN51ProbeTrace",
     "    push ebx\n    call _WkN51ProbeTrace"),
    ("lose the entry flags", "    popfd\n%endif\n    cld", "    add esp, 4\n%endif\n    cld"),
    ("place the trace after the critical message check",
     "    pushfd\n    pushad\n    cld\n    push dword probe_control_count",
     "    cmp eax, 0\n    je .probe\n    pushfd\n    pushad\n    cld\n    push dword probe_control_count"),
    ("skip the critical gate dispatch", "cmp eax, 0                    ; Sys_Critical_Init",
     "cmp eax, 3                    ; Sys_Critical_Init"),
    ("skip the Init_Complete diagnostic dispatch", "cmp eax, 2                    ; Init_Complete",
     "cmp eax, 3                    ; Init_Complete"),
    ("restore the appy-time service thunk",
     "WKW120_VXDCALL _WkN51ReadRegistryValue, 0033003Eh, 7\n",
     "WKW120_VXDCALL _WkN51ReadRegistryValue, 0033003Eh, 7\n"
     "WKW120_VXDCALL _WkN51CallAtAppyTime, 0033004Eh, 3\n"),
    ("skip the device gate dispatch", "    push eax\n    call _WkN51ProbeControl\n    add esp, 4",
     "    push eax\n    times 5 nop\n    add esp, 4"),
    ("pass the preamble as the hook entry", "mov esi, probe_hook", "mov esi, probe_hook - 8"),
    ("pass the preamble to unhook", "mov esi, probe_hook\n    int 20h\n    dd 0001011Ch",
     "mov esi, probe_hook - 8\n    int 20h\n    dd 0001011Ch"),
    ("leave the observer flags on the stack", "    popfd\n    ; VXDLDR.H",
     "    nop\n    ; VXDLDR.H"),
    ("forward one too few arguments", "%rep 9\n    push dword [esp+36]",
     "%rep 8\n    push dword [esp+36]"),
    ("bypass the previous service", "    call probe_chain", "    times 5 nop"),
    ("pass the wrong service status", "    push eax                     ; previous service's PELDR status",
     "    push ebx"),
    ("skip completing the snapshot", "    call _WkN51ProbeComplete", "    times 5 nop"),
    ("lose the service return registers", "    add esp, 8\n    popad", "    add esp, 8\n    nop"),
    ("lose the service return flags", "    add esp, 8\n    popad\n    popfd",
     "    add esp, 8\n    popad\n    nop"),
)


LOADER_HOOK_ALTERED = (
    ("call the wrong load service", "12h, 8", "13h, 8"),
    ("copy too few arguments", "12h, 8", "12h, 7"),
    ("skip the chain", "    call %%chain", "    nop"),
    ("chain without restoring entry flags", "    popfd\n    call %%chain", "    nop\n    call %%chain"),
    ("lose the loader result", "push eax                      ; loader result", "push edx"),
    ("report the copied frame", "36 + 4 * (%3 + 1)", "36"),
    ("skip restoring returned flags", "    popfd\n    lea esp", "    nop\n    lea esp"),
    ("leave the saved flags on the stack", "lea esp, [esp + 4 * (%3 + 1)]", "lea esp, [esp + 4 * %3]"),
)


DEVLOADER_HOOK_ALTERED = (
    ("hook a different CONFIGMG service", "mov eax, 00330032h", "mov eax, 00330033h"),
    ("observe after the original service", "    call _WkN51ObserveDevLoader", "    jmp devloader_chain"),
    ("leave registers altered on chaining", "    popad\n    popfd\n    jmp devloader_chain",
     "    add esp, 32\n    popfd\n    jmp devloader_chain"),
    ("leave flags altered on chaining", "    popfd\n    jmp devloader_chain",
     "    add esp, 4\n    jmp devloader_chain"),
    ("leave the observer argument on the stack", "    call _WkN51ObserveDevLoader\n    add esp, 4",
     "    call _WkN51ObserveDevLoader\n    nop"),
    ("skip the original service", "    jmp devloader_chain\n\nalign", "    ret\n\nalign"),
)


def coff_call_targets(data, code):
    symbols, count = struct.unpack_from("<II", data, 8)
    strings = symbols + count * 18
    relocations, = struct.unpack_from("<I", data, 44)
    reloc_count, = struct.unpack_from("<H", data, 52)
    targets = {}
    for i in range(reloc_count):
        operand, symbol, kind = struct.unpack_from("<IIH", data, relocations + 10 * i)
        # IMAGE_REL_I386_REL32 with no addend calls the symbol itself.
        if kind != 0x14 or code[operand:operand + 4] != b"\0" * 4:
            continue
        name = data[symbols + symbol * 18:symbols + symbol * 18 + 8]
        if name[:4] == b"\0" * 4:
            start = strings + struct.unpack_from("<I", name, 4)[0]
            name = data[start:data.index(b"\0", start)]
        targets[operand] = name.rstrip(b"\0")
    return targets


def loader_entries_match(code, calls):
    slots = set()
    for service, argc in ((7, 3), (11, 3), (17, 4), (18, 8)):
        register = re.findall(rb"\x56\xb8" + bytes((service, 0, 0x27, 0)) +
                              rb"\xbe(.{4})\xcd\x20\x90\x00\x01\x00\x0f\x93\xc0\x0f\xb6\xc0\x5e\xc3",
                              code, re.DOTALL)
        if len(register) != 1:
            return False
        entry, = struct.unpack("<I", register[0])
        if code[entry - 8:entry - 4] != bytes.fromhex("eb 06 ff 25"):
            return False
        slot, = struct.unpack_from("<I", code, entry - 4)
        if slot in slots or slot % 4 or code[slot:slot + 4] != b"\0" * 4:
            return False
        slots.add(slot)

        # PUSH [ESP+constant] gets args from last to first as ESP moves.
        frame = 4 * (argc + 1)
        before = b"\x9c" + bytes((0xff, 0x74, 0x24, frame)) * argc
        before += bytes((0xff, 0x74, 0x24, argc * 4, 0x9d, 0xe8))
        chain = entry + len(before)
        if code[entry:chain] != before or chain + 4 + struct.unpack_from("<i", code, chain)[0] != entry - 6:
            return False
        after = bytes((0x9c, 0x60, 0xfc, 0x8d, 0x4c, 0x24, 36 + frame, 0x51, 0x50, 0x6a, service, 0xe8))
        observer = chain + 4 + len(after)
        if code[chain + 4:observer] != after or calls.get(observer) != b"_WkN51LoaderObserve":
            return False
        if code[observer + 4:observer + 14] != bytes((0x83, 0xc4, 12, 0x61, 0x9d, 0x8d, 0x64, 0x24, frame, 0xc3)):
            return False
    return True


def devloader_entry_matches(code, calls):
    entries = re.findall(rb"\x56\xb8\x32\x00\x33\x00\xbe(.{4})\xcd\x20"
                         rb"(?:\x90\x00|\x1c\x01)\x01\x00\x0f\x93\xc0\x0f\xb6\xc0\x5e\xc3",
                         code, re.DOTALL)
    if len(entries) != 2 or entries[0] != entries[1]:
        return False
    entry, = struct.unpack("<I", entries[0])
    return (code[entry - 8:entry - 4] == bytes.fromhex("eb 06 ff 25") and
            code[entry:entry + 9] == bytes.fromhex("9c 60 fc 8d 4c 24 24 51 e8") and
            calls.get(entry + 9) == b"_WkN51ObserveDevLoader" and
            code[entry + 13:entry + 20] == bytes.fromhex("83 c4 04 61 9d eb e6"))


def check_hook_entry(root):
    original = (SRC / "kernel/wkw120vxd.asm").read_text(encoding="ascii")
    source, obj = root / "hook.asm", root / "hook.obj"
    assembler = shlex.split(os.environ.get("NASM", "nasm"))
    # In the COFF image the entry immediates are offsets in .text.
    for label, old, new in (("unaltered", "", ""),) + HOOK_ALTERED + LOADER_HOOK_ALTERED + DEVLOADER_HOOK_ALTERED:
        if old and old not in original:
            raise RuntimeError(f"{label}: original missing")
        source.write_text(original.replace(old, new, 1) if old else original, encoding="ascii")
        subprocess.run(assembler + ["-f", "win32", "-DWK_N51_VXD", "-o", str(obj), str(source)], check=True)
        data = obj.read_bytes()
        if data[20:28] != b".text\0\0\0":
            raise RuntimeError("expected .text as the first COFF section")
        size, offset = struct.unpack_from("<II", data, 36)
        code = data[offset:offset + size]
        calls = coff_call_targets(data, code)
        entries = re.findall(rb"\xb8\x0c\x00\x27\x00\xbe(.{4})\xcd\x20(?:\x90\x00|\x1c\x01)\x01\x00",
                             code, re.DOTALL)
        # Start at the DDB's control pointer. Trace with the original EAX
        # before any dispatch and restore the stack, flags and registers.
        control, = struct.unpack_from("<I", code, 24)
        dispatch = re.match(
            rb"\x9c\x60\xfc\x68.{4}\x50\xe8(?P<trace>.{4})\x83\xc4\x08\x61\x9d"
            rb"\xfc\x83\xf8\x00\x74(?P<critical>.)\x83\xf8\x02\x74(?P<complete>.)\x83\xf8\x01\x75."
            rb"\x60\xfc\x50\xe8(?P<gate>.{4})\x83\xc4\x04\xe8(?P<init>.{4})\x61",
            code[control:], re.DOTALL)
        dispatch_matches = False
        if dispatch:
            critical, complete = (control + dispatch.end(branch) + struct.unpack("<b", dispatch[branch])[0]
                                  for branch in ("critical", "complete"))
            probe = re.match(rb"\x60\x50\xe8(?P<call>.{4})\x83\xc4\x04\x61\xeb(?P<done>.)",
                             code[complete:], re.DOTALL)
            dispatch_matches = (calls.get(control + dispatch.start("trace")) == b"_WkN51ProbeTrace" and
                                calls.get(control + dispatch.start("gate")) == b"_WkN51ProbeControl" and
                                calls.get(control + dispatch.start("init")) == b"_WkW120VxdDeviceInit" and
                                critical == complete and probe and
                                calls.get(complete + probe.start("call")) == b"_WkN51ProbeControl")
            if dispatch_matches:
                done = complete + probe.end() + struct.unpack("<b", probe["done"])[0]
                dispatch_matches = code[done:done + 2] == b"\xf8\xc3"
        # CONFIGMG Call_At_Appy_Time must never be invoked by the VxD.
        appy_call = bytes.fromhex("cd 20 4e 00 33 00")
        matches = False
        if len(entries) == 2 and entries[0] == entries[1]:
            entry, = struct.unpack("<I", entries[0])
            # Check the argument copy, the call through the VMM slot, and
            # completion with the original frame and the chained status.
            hook = re.match(
                rb"\x9c\x60\xfc\x8d\x4c\x24\x24\x51\xe8(?P<observe>.{4})"
                rb"\x83\xc4\x04\x61\x9d(?:\xff\x74\x24\x24){9}\xe8(?P<chain>.{4})"
                rb"\x8d\x64\x24\x24\x9c\x60\xfc\x8d\x4c\x24\x24\x50\x51\xe8(?P<complete>.{4})"
                rb"\x83\xc4\x08\x61\x9d\xc3", code[entry:], re.DOTALL)
            matches = (code[entry - 8:entry - 4] == bytes.fromhex("eb 06 ff 25") and hook and
                       calls.get(entry + hook.start("observe")) == b"_WkN51ProbeObserve" and
                       entry + hook.end("chain") + struct.unpack("<i", hook["chain"])[0] == entry - 6 and
                       calls.get(entry + hook.start("complete")) == b"_WkN51ProbeComplete")
        if bool(matches and dispatch_matches and appy_call not in code and loader_entries_match(code, calls) and
                devloader_entry_matches(code, calls)) == bool(old):
            raise RuntimeError(f"{label}: unexpected control or hook ABI result")
    print(f"WKN51 control trace, gate dispatch and hook chain: {len(HOOK_ALTERED + LOADER_HOOK_ALTERED + DEVLOADER_HOOK_ALTERED)} altered copies caught")


STUB_ALTERED = (
    ("lose the Windows 2000 pool export", 'E("NdisGetPoolFromPacket", packetPool)',
     'E("NdisGetPoolFromPacket", NULL), E("HiddenPool", packetPool)'),
    ("return the packet instead of its pool", "return p->Private.Pool;", "return (PUCHAR)p + 1;"),
)


PROBE_IO_ALTERED = (
    ("mistake the sign for the first completion",
     "first = s->Completions == 0;\n    ++s->Completions;",
     "first = NdisInterlockedIncrement(&s->Completions) == 1;"),
    ("try an ANSI binding on unrelated errors",
     "status != NDIS_STATUS_ADAPTER_NOT_FOUND || version != 5", "(void)status, version != 5"),
    ("omit the ANSI binding terminator",
     "storage[4] = 0;", "(void)storage;"),
    ("match a different native adapter path",
     "if (c != (WCHAR)prefix[i]) return FALSE;", "(void)c;"),
    ("accept a nonnumeric instance",
     "if (c < '0' || c > '9') return FALSE;", "(void)c;"),
    ("keep the device prefix in the native instance",
     "WCHAR c = wide->Buffer[path + i];", "WCHAR c = wide->Buffer[i];"),
    ("stop after a native protocol version refusal",
     "if (status != NDIS_STATUS_BAD_VERSION) return status;", "return status;"),
    ("try native 5.0 on every protocol registration result",
     "if (status != NDIS_STATUS_BAD_VERSION) return status;", "(void)status;"),
    ("truncate the native 5.0 protocol characteristics",
     "(PNDIS_PROTOCOL_CHARACTERISTICS)chars, sizeof(*chars));",
     "(PNDIS_PROTOCOL_CHARACTERISTICS)chars, sizeof(NDIS30_PROTOCOL_CHARACTERISTICS));"),
    ("wait indefinitely in CREATE", "unloading ? 0 : PROBE_TIMEOUT", "unloading ? 0 : 0"),
    ("free a pending send", 'unloading, "native send completion timed out", i)) return FALSE;',
     'unloading, "native send completion timed out", i)) (void)i;'),
    ("close during a pending open", 'unloading, "native open timed out", i)) return FALSE;',
     'unloading, "native open timed out", i)) (void)i;'),
    ("deregister during a pending close", 'unloading, "native close timed out", i)) return FALSE;',
     'unloading, "native close timed out", i)) (void)i;'),
)
NET_ADOPTION_ALTERED = (
    ("adopt without a companion", "if (!ops->exists(ops->context, path)) return 0;\n        length = shortName",
     "(void)path;\n        length = shortName"),
    ("hide an invalid DOS companion name",
     '*why = "cannot form a DOS name for the companion";', '(void)why;'),
    ("adopt over an existing saved companion",
     "before[HC_NET_IMAGE].present || before[HC_NET_COMPANION].present) return 0;",
     "before[HC_NET_IMAGE].present) return 0;"),
    ("omit the saved companion", "companion->present = 1;", "companion->present = 0;"),
    ("lose the original DeviceVxDs", "after[HC_NET_SAVED_VXDS] = before[HC_NET_VXDS];", "(void)before;"),
    ("discard the original DeviceVxDs on undo", "after[HC_NET_VXDS] = before[HC_NET_SAVED_VXDS];", "(void)before;"),
)


# The 9x library entry points, by public NDIS name. The argument byte counts
# come independently from the XP NDIS inventory.
LIBRARY_ENTRY_POINTS = {
    "NdisAllocateFromBlockPool": "allocateBlock",
    "NdisCancelSendPackets": "cancelSend",
    "NdisCopyFromPacketToPacketSafe": "copyPackets",
    "NdisCreateBlockPool": "createPool",
    "NdisDestroyBlockPool": "destroyPool",
    "NdisFreeToBlockPool": "freeBlock",
    "NdisGeneratePartialCancelId": "partialId",
    "NdisGetFirstBufferFromPacketSafe": "firstBuffer",
    "NdisGetPacketCancelId": "getCancel",
    "NdisGetRoutineAddress": "routineAddress",
    "NdisGetSharedDataAlignment": "alignment",
    "NdisGetVersion": "version",
    "NdisIMGetCurrentPacketStack": "packetStack",
    "NdisIMNotifyPnPEvent": "notify",
    "NdisMGetDmaAlignment": "dmaAlignment",
    "NdisPacketSize": "packetSize",
    "NdisQueryPendingIOCount": "pending",
    "NdisSetPacketCancelId": "setCancel",
    "NdisSetPacketStatus": "setStatus",
}


def check_definition(path, widths):
    expected = ["EXPORTS"]
    expected.extend(f"{name}=_{symbol}@{widths[name]}" for name, symbol in LIBRARY_ENTRY_POINTS.items())
    expected.extend(("WkN51NativeProbe=_resolveNative@12", "WkN51Initialize=_WkN51Initialize@0",
                     "WkN51PowerSource=_WkN51PowerSource@4",
                     "WkN51SetNativeLookup=_WkN51SetNativeLookup@4",
                     "WkW120SetRegistered=_WkW120SetRegistered@8"))

    def matches(text):
        return [line.strip() for line in text.splitlines()] == expected

    definition = path.read_text(encoding="ascii")
    if not matches(definition):
        raise RuntimeError("native NDIS export definition differs from the expected aliases or argument widths")
    altered = (
        definition.replace("=_cancelSend@8", "=_cancelSend@4"),
        definition.replace("=_allocateBlock@4", "=_freeBlock@4").replace("NdisFreeToBlockPool=_freeBlock@4",
                                                                        "NdisFreeToBlockPool=_allocateBlock@4"),
    )
    if any(matches(copy) for copy in altered):
        raise RuntimeError("native NDIS export definition accepted an altered alias or width")
    print(f"wkn51 export definition: {len(expected) - 1} aliases, {len(altered)} altered copies caught")


def check_tdi_catalogs(catalog):
    for system in ("w98se", "me", "w2k-rtm", "w2k-sp1", "w2k-sp3", "w2k-sp4"):
        names = catalog(system, "ndis.exp")
        if "NdisDeregisterTdiCallBack" in names or (
            ("NdisRegisterTdiCallBack" in names) != system.startswith("w2k-")
        ):
            raise RuntimeError(f"{system} contradicts the TDI ownership finding in record 0044")


def check_fixture_imports(root, stub, widths):
    # The fixture's PE imports are held to this list by check-imports.
    scripts = SRC.parent / "scripts"
    lists = scripts / "imports"
    imports = runpy.run_path(str(scripts / "check-imports.py"))
    native = imports["disk_catalog"](lists)
    check_tdi_catalogs(native)
    fixture = imports["parse_list"]((lists / "ndis51-wkwltest.sys.allow").read_text(encoding="ascii"))
    old_names = set(re.findall(r'^    \{ "([^"]+)",', (SRC / "ndis/wkn51sys.c").read_text(
        encoding="ascii").split("Wk51SystemNdis[] = {", 1)[1].split("};", 1)[0], re.MULTILINE))
    stub_names = set(re.findall(r'\bE\("([^"]+)"', stub))
    fe_fixture = imports["parse_list"]((lists / "ndisfe-wkwltest.sys.allow").read_text(encoding="ascii"))
    fe_widths = {name: f"{symbol}@{widths[name]}" for name, symbol in LIBRARY_ENTRY_POINTS.items()}
    fe_widths.update({
        "NdisBufferLength": "WkN50BufferLength@4",
        "NdisGetVersion": "WkN50GetVersion@0",
        "NdisMDeregisterDevice": "WkN50DeregisterDevice@4",
        "NdisMRegisterDevice": "WkN50RegisterDevice@24",
        "WkN50Initialize": "WkN50Initialize@0",
        "WkW120SetRegistered": "WkW120SetRegistered@8",
    })

    def matches_fe(text):
        return text.splitlines() == ["EXPORTS"] + [f"    {name}=_{fe_widths[name]}" for name in sorted(fe_widths)]

    definition = (root / "wkn50f.def").read_text(encoding="ascii")
    if not matches_fe(definition):
        raise RuntimeError("First Edition export definition differs from the documented ABI")
    altered = (
        definition.replace("    NdisGetRoutineAddress=_routineAddress@4\n", ""),
        definition.replace("NdisGetVersion=_WkN50GetVersion@0", "NdisGetVersion=_version@0"),
        definition.replace("    WkW120SetRegistered=_WkW120SetRegistered@8\n", ""),
        definition + "    WkN51NativeProbe=_resolveNative@12\n",
    )
    if any(matches_fe(copy) for copy in altered):
        raise RuntimeError("First Edition export definition accepted an altered export")
    print(f"wkn50f export definition: {len(fe_widths)} aliases, {len(altered)} altered copies caught")
    fe_exports = native("w98fe", "ndis50.exp")
    if fe_exports != fe_widths.keys() - {"WkN50Initialize", "WkW120SetRegistered"}:
        raise RuntimeError("First Edition supplement catalog differs from its export definition")
    fe_native = native("w98fe", "ndis.exp")
    if len(fe_native) != 261 or fe_exports & fe_native:
        raise RuntimeError("First Edition supplement overlaps the native registration array")
    imports["check_systems"](fe_fixture, ["w98fe"], lambda system, file:
        native(system, file) | fe_exports if file == "ndis.exp" else native(system, file))
    imports["check_systems"](fixture, ["w98fe"], lambda system, file:
        native(system, file) | fe_exports if file == "ndis.exp" else native(system, file))
    for name in ("NdisGetFirstBufferFromPacketSafe", "NdisCopyFromPacketToPacketSafe"):
        if name not in fe_exports:
            raise RuntimeError(f"First Edition lacks the fixture's runtime lookup for {name}")
    fixture_supplement = {name for module, name in fe_fixture if module == "ndis.sys"} & fe_exports
    for missing in sorted(fixture_supplement):
        try:
            imports["check_systems"](fe_fixture, ["w98fe"], lambda system, file:
                native(system, file) | (fe_exports - {missing}) if file == "ndis.exp" else native(system, file))
        except imports["Fault"] as error:
            if str(error) != f"w98fe lacks ndis.sys!{missing}":
                raise
        else:
            raise RuntimeError(f"First Edition fixture bound without {missing}")
    print("WKN50F fixture imports: native and supplement catalogs, four altered tables refused")
    detectors = root / "detect"
    for number, name in ((18, "NdisMRegisterDevice"), (19, "NdisQueryBufferSafe"),
                         (20, "NdisMGetDmaAlignment"), (21, "WkN51NativeProbe"), (22, "NdisPacketSize")):
        image = detectors / f"WKD{number:05d}.SYS"
        if imports["imports"](image.read_bytes()) != {("ndis.sys", name)}:
            raise RuntimeError(f"{image.name} does not detect {name}")

    def check(system, supplements):
        def catalog(platform, file):
            names = native(platform, file)
            if file != "ndis.exp":
                return names
            if platform.startswith("w2k-"):
                # WKN51 resolves only the native names represented by
                # imports of the stub itself, then adds its own routines.
                names = names & old_names
            return names | supplements

        imports["check_systems"](fixture, [system], catalog)

    targets = {system: set(LIBRARY_ENTRY_POINTS) for system in ("w98se", "me")}
    targets.update(dict.fromkeys(("w2k-rtm", "w2k-sp1", "w2k-sp3", "w2k-sp4"), stub_names))
    for system, supplements in targets.items():
        check(system, supplements)
        try:
            check(system, supplements - {"NdisGetVersion"})
        except imports["Fault"] as error:
            if str(error) != f"{system} lacks ndis.sys!NdisGetVersion":
                raise
        else:
            raise RuntimeError(f"{system} accepted the fixture without the version override")
    print("WKN51 fixture imports: six system catalogs, six altered tables refused")
    route = imports["parse_list"]((lists / "wkn51r.sys.allow").read_text(encoding="ascii"))
    private = ("ndis.sys", "WkN51NativeProbe")
    if private not in route:
        raise RuntimeError("routed stub lacks its private resolver import")
    imports["check_systems"](route - {private}, ["w98se", "me"], native)
    sys.path.insert(0, str(SRC / "installer"))
    from wkn51probe import companion, required_imports
    rows = {("ndis.sys", "NdisMRegisterMiniport"), ("ndis.sys", "NdisRegisterProtocol"),
            ("usbd.sys", "#123"), ("vendor.sys", "VendorEntry")}
    expected = rows - {("ndis.sys", "NdisMRegisterMiniport")}
    data = companion(rows, "fixture.sys")
    if imports["imports"](data) != rows or required_imports(data) != expected:
        raise RuntimeError("native companion lost a module, ordinal or override")
    ordinal_driver = companion({("NDIS.SYS", "#1")}, "ordinal.sys")

    def reject_ordinal(read_imports):
        try:
            read_imports(ordinal_driver)
        except ValueError as error:
            if str(error) == "routed miniports must import NDIS functions by name":
                return True
            raise
        return False

    if not reject_ordinal(required_imports):
        raise RuntimeError("native companion generator accepted an NDIS ordinal")
    probe_file = SRC / "installer/wkn51probe.py"
    altered_probe = probe_file.read_text(encoding="ascii").replace(
        'if module == "ndis.sys" and any(name.startswith("#") for name in names):',
        'if module == "ndis.sys" and any(name.startswith("@") for name in names):')
    altered_exports = {"__file__": str(probe_file), "__name__": "altered_probe"}
    exec(compile(altered_probe, str(probe_file), "exec"), altered_exports)
    if reject_ordinal(altered_exports["required_imports"]):
        raise RuntimeError("the NDIS ordinal case did not detect an altered companion generator")
    probe = companion(expected, "fixture.sys.W51.SYS")
    if imports["imports"](probe) != expected:
        raise RuntimeError("native companion does not bind the required imports")

    def cells(data):
        pe = imports["Image"](data)
        imports_by_cell = {}
        for descriptor in pe.descriptors(1, 20):
            ilt, _, _, module, iat = struct.unpack_from("<5I", data, descriptor)
            thunk, = struct.unpack_from("<I", data, pe.offset(ilt, 4))
            name = "#" + str(thunk & 0xffff) if thunk & 0x80000000 else pe.string(thunk + 2)
            imports_by_cell[iat] = pe.string(module) + "!" + name
        exports, = struct.unpack_from("<I", data, 0x40 + 24 + 0x60)
        header = pe.offset(exports, 40)
        _, names, addresses, strings, ordinals = struct.unpack_from("<5I", data, header + 20)
        for i in range(names):
            name_rva, = struct.unpack_from("<I", data, pe.offset(strings + i * 4, 4))
            ordinal, = struct.unpack_from("<H", data, pe.offset(ordinals + i * 2, 2))
            address, = struct.unpack_from("<I", data, pe.offset(addresses + ordinal * 4, 4))
            if imports_by_cell.pop(address, None) != pe.string(name_rva):
                return False
        return not imports_by_cell

    if not cells(probe):
        raise RuntimeError("native probe exports do not point to their IAT cells")
    altered = bytearray(probe)
    export_rva, = struct.unpack_from("<I", probe, 0x40 + 24 + 0x60)
    struct.pack_into("<I", altered, export_rva - 0x1000 + 0x200 + 40, 0)
    if cells(altered):
        raise RuntimeError("native probe test accepted an altered address")
    print("WKN51 native probe: name and ordinal cells verified, two altered copies caught")
    try:
        check_tdi_catalogs(lambda system, file: native(system, file) | {"NdisDeregisterTdiCallBack"})
    except RuntimeError:
        pass
    else:
        raise RuntimeError("TDI catalog check accepted an invented native deregistration export")


def check_altered(original, source, exe, command, altered, runs=((),)):
    for label, old, new in (("unaltered", "", ""),) + altered:
        if old and original.count(old) != 1:
            raise RuntimeError(f"{label}: expected one original")
        source.write_text(original.replace(old, new, 1) if old else original, encoding="ascii")
        subprocess.run(command, check=True)
        trials = [subprocess.run([str(exe), *args], cwd=SRC, capture_output=True, timeout=60,
                                 env=dict(os.environ, WK51_TEST_FAIL_FAST="1")) for args in runs]
        exits = {trial.returncode for trial in trials}
        if not exits <= {0, 1} or (1 in exits) != bool(old):
            for trial in trials:
                print(trial.stdout.decode("ascii", errors="replace"), end="")
            raise RuntimeError(f"{label}: unexpected exits {exits}")


def main():
    platform = (SRC / "kernel/wkw120vxd_plat.c").read_text(encoding="ascii")
    library = (SRC / "ndis/wkn51.c").read_text(encoding="ascii")
    compiler = shlex.split(os.environ.get("CC", "cc")) + ["-std=c11", "-Wall", "-Wextra", "-Werror"]
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        check_hook_entry(root)
        subprocess.run([sys.executable, "-B", str(SRC / "installer/wkn51list.py"), str(root)], check=True)
        inventory = SRC.parent / "docs/testing/ndis-51-level/inventory.csv"
        with inventory.open(encoding="ascii", newline="") as source:
            widths = {row["name"]: row["argument_bytes"] for row in csv.DictReader(source)}
        check_definition(root / "wkn51l.def", widths)
        check_fixture_imports(root, library, widths)
        source = root / "altered.c"
        exe = root / ("test.exe" if os.name == "nt" else "test")
        vxd_command = compiler + [
            "-DWK_N51_VXD", "-DWK_N51_VXD_TEST", "-I" + str(root),
            "-I" + str(SRC / "kernel"), "-I" + str(SRC / "include"),
            str(SRC / "qa/wkn51vxd_test.c"), str(SRC / "kernel/wkw120vxd.c"),
            str(root / "wkn51names.c"), str(SRC / "ndis/ndisexp.c"), str(source), "-o", str(exe),
        ]
        probe_file = SRC / "kernel/wkw120vxd_probe.c"
        check_altered(platform, source, exe, vxd_command + [str(probe_file)], ALTERED,
                      runs=((), ("C:\\WINDOWS\\", "empty")))
        check_altered(probe_file.read_text(encoding="ascii"), source, exe,
                      vxd_command + [str(SRC / "kernel/wkw120vxd_plat.c")], LOOKUP_PROBE_ALTERED + LOADER_TRACE_ALTERED + DEVLOADER_ALTERED)
        names = root / "wkn51names.c"
        original_names = names.read_text(encoding="ascii")
        shared_names, marker, fe_names = original_names.partition("static const WKW120_NAME feNames[]")
        without_detectors, changed = re.subn(
            r'("(?:NdisAllocateFromBlockPool|NdisCopyFromPacketToPacketSafe)", )\d+',
            r'\g<1>0', shared_names)
        if changed != 2:
            raise RuntimeError("expected two names for the detector-free fixture")
        names.write_text(without_detectors + marker + fe_names, encoding="ascii")
        check_altered(platform, source, exe, vxd_command + [str(probe_file)],
                      NO_DETECTOR_ALTERED, runs=(("--no-detector",),))
        names.write_text(original_names, encoding="ascii")
        decoder = (SRC / "ndis/ndisexp.c").read_text(encoding="ascii")
        command = compiler + ["-I" + str(SRC / "ndis"), str(SRC / "qa/ndisexp_test.c"),
                              str(source), "-o", str(exe)]
        check_altered(decoder, source, exe, command, EXPORT_PROBE_ALTERED)
        command = compiler + ["-DWK50_TEST", "-I" + str(SRC / "qa"),
                              str(SRC / "qa/wkn50fe_test.c"), str(source), "-o", str(exe)]
        fe = (SRC / "ndis/wkn50fe.c").read_text(encoding="ascii")
        check_altered(fe, source, exe, command, FE_ALTERED)
        command = compiler + [
            "-DWK51_TEST", "-DWK51_9X", "-I" + str(SRC / "ndis"),
            str(SRC / "qa/wkn51lib_test.c"), str(SRC / "ndis/ndis51.c"), str(source), "-o", str(exe),
        ]
        check_altered(library, source, exe, command, LIBRARY_ALTERED + MAPPER_ALTERED)
        check_altered(library, source, exe, command + ["-DWK51_QUERY_SAFE"], SAFE_ALTERED)
        command = compiler + [
            "-pthread", "-DWK51_TEST", f'-DWK51_SOURCE="{source.as_posix()}"',
            "-I" + str(SRC / "ndis"), str(SRC / "qa/wkn51_test.c"),
            str(SRC / "ndis/ndis51.c"), "-o", str(exe),
        ]
        check_altered(library, source, exe, command, STUB_ALTERED)
        check_altered(library, source, exe, command + ["-DWK51_ROUTE_9X"], ROUTE_ALTERED)
        command = compiler + [f'-DPROBE_IO_SOURCE="{source.as_posix()}"',
                              str(SRC / "qa/wkwltest/wkwlprobeio_test.c"), "-o", str(exe)]
        check_altered((SRC / "qa/wkwltest/wkwlprobeio.h").read_text(encoding="ascii"),
                      source, exe, command, PROBE_IO_ALTERED)
        command = compiler + [f'-DHOSTCTL_LIB_SOURCE="{source.as_posix()}"', "-I" + str(SRC / "qa"),
                              str(SRC / "qa/hostctl_test.c"), "-o", str(exe)]
        check_altered((SRC / "qa/hostctl_lib.h").read_text(encoding="ascii"),
                      source, exe, command, NET_ADOPTION_ALTERED)
    print(f"WKWLTEST completion waits: {len(PROBE_IO_ALTERED)} altered copies caught")
    print(f"HOSTCTL Net adoption: {len(NET_ADOPTION_ALTERED)} altered copies caught")
    print(f"wkn51vxd altered copies: {len(ALTERED)} caught")
    print(f"NDIS export probe diagnostics altered copies: {len(EXPORT_PROBE_ALTERED)} caught")
    print(f"WKN51 full lookup probe altered copies: {len(LOOKUP_PROBE_ALTERED)} caught")
    print(f"WKN51 loader trace altered copies: {len(LOADER_TRACE_ALTERED)} caught")
    print(f"WKN51 devloader observer altered copies: {len(DEVLOADER_ALTERED)} caught")
    print(f"WKN51 full lookup without detectors: {len(NO_DETECTOR_ALTERED)} altered copies caught")
    print(f"wkn50fe control altered copies: {len(FE_ALTERED)} caught")
    print(f"wkn51 library altered copies: {len(LIBRARY_ALTERED + MAPPER_ALTERED + SAFE_ALTERED)} caught")
    print(f"wkn51 Windows 2000 stub altered copies: {len(STUB_ALTERED)} caught")
    print(f"wkn51 route altered copies: {len(ROUTE_ALTERED)} caught")


if __name__ == "__main__":
    main()
