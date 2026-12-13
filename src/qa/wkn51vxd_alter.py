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
    ("omit the SE delegate result", "        seListener(node, WK51_CONFIG_REMOVE_RESULT, result);",
     "        (void)seListener;"),
    ("wrap unqualified devnodes", "        if (wkN51RoutedNodes[i] == node) return i;",
     "        if (wkN51RoutedNodes[i] == node || wkN51RoutedNodes[i] == 3) return i;"),
    ("read the class during registration", "    unsigned long node = frame[1], address = frame[2];",
     "    unsigned long node = frame[1], address = frame[2]; (void)wkN51NetDevNode(node);"),
    ("skip WKW120's selection of the delegate", "        handler = wkN51ConfigSelect(handler);", "        (void)handler;"),
    ("accept a listener for a pending registration",
     "wkN51Pending[i].NewStamp == wkN51CfgStamps[slot]) {",
     "wkN51Pending[i].NewStamp != wkN51CfgStamps[slot]) {"),
    ("keep CONFIG_REMOVE from the listener", "        function == WKN51_CONFIG_REMOVE;", "        0;"),
    ("keep the registration after its removal", "if (function == WKN51_CONFIG_REMOVE && result == WKN51_CR_SUCCESS) {", "if (0) {"),
    ("keep a removed devnode qualified",
     "            if (route >= 0) wkN51RouteBlocked[route] = 1;", "            (void)route;"),
    ("forget a refused removal's registration", "if (function == WKN51_CONFIG_REMOVE && result == WKN51_CR_SUCCESS) {", "if (function == WKN51_CONFIG_REMOVE) {"),
    ("hide the query-remove from the listener", "heard = function == WKN51_CONFIG_TEST ||", "heard = 0 ||"),
    ("count no listener call", "if (listener || seListener) ++wkN51RemovalCalls;", "(void)0;"),
    ("keep a refused registration", "if (wkN51Pending[record].Used && result != WKN51_CR_SUCCESS) {",
     "if (wkN51Pending[record].Used && result == 0xffffffffUL) {"),
    ("undo over a later registration of the same handler",
     "if (wkN51CfgStamps[slot] == wkN51Pending[record].NewStamp) {", "if (1) {"),
    ("leave a refused registration in a later one's record", "wkN51Pending[i].OldStamp == wkN51Pending[record].NewStamp) {", "0) {"),
    ("share one record", "if (!wkN51Pending[i].Used) record = i;", "record = 0;"),
    ("give the asker of a devnode's handler the thunk", "            *address = handler;", "            (void)address;"),
    ("put a refused handler question right",
     "    if (result != WKN51_CR_SUCCESS || !node || !address) return;",
     "    if (result == 0xffffffffUL || !node || !address) return;"),
    ("give the asker a handler in place of another's",
     "    if (*address == (unsigned long)(size_t)wkN51ConfigThunk) {", "    if (1) {"),
    ("hook registrations without the handler question's hook", "    if (!wkN51GetHooked) {", "    if (0) {"),
    ("accept a listener without a captured handler",
     "        if (slot < 0) {\n            WkN51ProbeRestore(mask);\n            return 0;",
     "        if (0) {\n            WkN51ProbeRestore(mask);\n            return 0;"),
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
    ("allow fallback for a name found in the native table",
     "(!fullLookup || !WkN51FullLookupHas(name->Name))",
     "(!fullLookup || WkN51FullLookupHas(name->Name))"),
    ("choose common buffer mapper on Me", 'entry->Library = "WKN51M.SYS";', "(void)entry;"),
    ("allow an unknown NDIS detector",
     'if (answer < 0) {\n            wkN51Log("detector failed: ", entry->Names[i].Name);',
     'if (answer < -1) {\n            wkN51Log("detector failed: ", entry->Names[i].Name);'),
    ("allow an unknown FE companion detector",
     'if (answer < 0) {\n                    wkN51Log("detector failed: ", name->Name);',
     'if (answer < -1) {\n                    wkN51Log("detector failed: ", name->Name);'),
    ("accept an FE companion without a table handle", "return !rc && !*table ? -1 : rc;", "return rc;"),
    ("cache by export order", "wkN51Detection[detector - 1] = (signed char)answer;",
     "wkN51Detection[i] = (signed char)answer;"),
    ("keep a native name", "return wkN51Detection[number - 1];", "return 0;"),
    ("ignore detector release failure", "if (WkW120PeldrFreeModule(module, 0) != 0) {",
     "if (WkW120PeldrFreeModule(module, 0) > 0) {"),
    ("return the native IAT cell itself", "return iat ? *iat : 0;", "return iat;"),
    ("resolve both ends of the driver extent to its start",
     'WkW120PeldrGetProcAddress(handle, "WkN51ImageEnd", 0)',
     'WkW120PeldrGetProcAddress(handle, "WkN51ImageStart", 0)'),
    ("return a whole section for an interior address",
     "return length - (address - base);", "return length;"),
    ("look only at the first loaded section",
     "for (; count; --count, section += 0x14) {", "for (count = count != 0; count; --count, section += 0x14) {"),
    ("accept addresses beyond a loaded section",
     "address >= base && address - base < length", "address >= base && length"),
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
    ("hook Register_Device_Driver only when Device_Init publishes", "                wkN51ConfigInstall();", "                if (!early) wkN51ConfigInstall();"),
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
    ("continue publication with a missing FE companion detector",
     'wkN51Log("detector missing: ", name->Name);\n                    return 0;',
     'wkN51Log("detector missing: ", name->Name);\n                    continue;'),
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
    ("copy the FE slot beyond the descriptor",
     "for (i = 0; i < WK50_SEND_SLOTS; ++i) dst[i] = src[i];",
     "for (i = 0; i < WK50_SEND_SLOTS; ++i) dst[i] = src[i];\n    dst[6] = src[6];"),
    ("accept an unqualified FE packet", "packet->Reserved[1] != WK50_NATIVE_PACKET", "0"),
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
    ("saturate the packet total", "*total += bufferLength(b);",
     "{ unsigned length = bufferLength(b); *total = length > UINT_MAX - *total ? UINT_MAX : *total + length; }"),
    ("derive a partial ID from the sign of the new count",
     "KIRQL old;\n    ULONG id;\n    KeAcquireSpinLock(&lock, &old);\n    id = cancelCounter++;\n"
     "    KeReleaseSpinLock(&lock, old);\n    return Wk51PartialCancelId(id);",
     "LONG NdisInterlockedIncrement(PLONG);\n"
     "    return Wk51PartialCancelId((ULONG)NdisInterlockedIncrement((PLONG)&cancelCounter) - 1);"),
    ("forget the unload handler on repeat registration", "(*link)->Handler = handler;",
     "(*link)->Handler = NULL;"),
    ("forget a wrapper registration", "*link = record;\n        record = NULL;", "(void)link;"),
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
    ("report no address where native 98's NdisQueryBuffer maps nothing",
     "(void)priority;\n    NdisQueryBuffer(buffer, address, length);",
     "(void)priority;\n    *address = NULL;"),
    ("map a buffer to read its length", "NdisQueryBufferOffset(buffer, &offset, &length);",
     "(void)offset; { PVOID address; NdisQueryBuffer(buffer, &address, &length); }"),
)
SAFE_ALTERED = (
    ("use the legacy mapper on Me", "NdisQueryBufferSafe(buffer, address, length, priority);",
     "(void)priority; NdisQueryBuffer(buffer, address, length);"),
    ("lose the mapping priority", "NdisQueryBufferSafe(buffer, address, length, priority);",
     "NdisQueryBufferSafe(buffer, address, length, 0); (void)priority;"),
    ("lose the first-buffer length on mapping failure",
     "if (!*address) *length = bufferLength(buffer);", "if (!*address) *length = 0;"),
)
COPY_ALTERED = (
    ("use the MDL count for the destination chunk", "count = dstLength - dstOffset;",
     "count = MmGetMdlByteCount(dst) - dstOffset;"),
    ("use the MDL count for the source chunk",
     "if (count > srcLength - srcOffset) count = srcLength - srcOffset;",
     "if (count > MmGetMdlByteCount(src) - srcOffset) count = MmGetMdlByteCount(src) - srcOffset;"),
    ("discard bytes already copied when the next source map fails", "if (!srcAddress) break;",
     "if (!srcAddress) { *done = 0; break; }"),
)
ROUTE_ALTERED = (
    ("skip the companion extent bound", "if (bytes > available) return 0;", "(void)available;"),
    ("skip the companion size cap", "bytes > 16UL * 1024 * 1024", "bytes > 32UL * 1024 * 1024"),
    ("accept a truncated companion PE header", "bytes - pe < 24", "bytes - pe < 4"),
    ("accept a wrong PE signature", "header[pe + 2] || header[pe + 3]) return 0;", "header[pe + 3]) return 0;"),
    ("skip the 9x machine registry path fallback", '            if (!tryOtherPath(status)) break;',
     '            if (!tryOtherPath(status) || i == 0) break;'),
    ("omit the routed Me mapper",
     "    safe = (WKN_SAFE_QUERY)WkN51NativeProbe(WK51_NATIVE_SAFE_QUERY, NULL, NULL);",
     "    safe = NULL;"),
    ("omit the translated Me mapper",
     "        ops.QuerySafe = (WKN_SAFE_QUERY)WkN51NativeProbe(WK51_NATIVE_SAFE_QUERY, NULL, NULL);",
     "        ops.QuerySafe = NULL;"),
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
    ("accept a truncated DWORD",
     "returned < FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(setting)",
     "returned < FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(setting) - 1"),
    ("opt in with any nonzero value", 'if (setting > 1) return FALSE;', '(void)setting;'),
    ("reject the opt-in value", '*enabled = (BOOLEAN)setting;', '*enabled = (BOOLEAN)(setting == 0);'),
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
    ("keep a stale native descriptor", "s->State = COMPLETED;\n            s->Native = NULL;", "s->State = COMPLETED;"),
    ("leak unattached sends at unload", "retireSends(NULL, FALSE);", "(void)d;"),
    ("block a named native pool query", 'equal(module, "ndis.sys", 1) && !name',
     'equal(module, "ndis.sys", 1) && (!name || equal(name, "NdisGetPoolFromPacket", 0))'),
    ("allow an NDIS ordinal from a native companion", 'equal(module, "ndis.sys", 1) && !name',
     'equal(module, "ndis.sys", 1) && name && equal(name, "NdisGetPoolFromPacket", 0)'),
    ("fail a deserialized batch on translation allocation failure",
     "if (deserialized) nativeSendComplete(a, a->Handle, packets[i], status);\n        else",
     "if (deserialized) nativeSendComplete(a, a->Handle, packets[i], WK51_FAILURE);\n        else"),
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
    ("reuse the protocol's ID on the miniport shadow",
     "            s->Miniport.Extension[8] = s->CancelId ? s : NULL;",
     "            s->Miniport.Extension[8] = s->CancelId;"),
    ("ignore cancellation before native dispatch", "if (s->Cancelled) {", "if (s->Cancelled && s->Adapter) {"),
    ("forget cancellation during dispatch", "status == WK51_PENDING && s->Cancelled &&",
     "status == WK51_PENDING && !s->Cancelled &&"),
    ("complete the miniport shadow natively", "packet = s->Native;", "(void)s->Native;"),
    ("complete a routed send twice", "s->State != DISPATCHING && s->State != MINIPORT_PENDING",
     "s->State != COMPLETED && s->State != DISPATCHING && s->State != MINIPORT_PENDING"),
    ("lose the new miniport timer context", "context = t->Context;", "context = t->DefaultContext;"),
    ("lose the native miniport timer context", "miniport->MiniportTimerContext = context;",
     "key->Dpc.DeferredContext = (PVOID)miniport;"),
    ("submit 5.1 to native registration", "translated.MinorNdisVersion = 0;", "translated.MinorNdisVersion = 1;"),
    ("use another adapter's serialization", "else if (a->Attributes & WK51_DESERIALIZE)",
     "else if (adapters->Attributes & WK51_DESERIALIZE)"),
    ("always report AC", "powerProfile = onAc ? 1 : 0;", "powerProfile = onAc ? 1 : 1;"),
    ("publish a native buffer as an MDL",
     "s->Miniport.Packet.Private.Head = s->View.Head;",
     "s->Miniport.Packet.Private.Head = native->Private.Head;"),
    ("keep the borrowed MDL view after terminal send",
     "Wk51MdlDetachView(&mdlRegistry, &s->View);", "(void)s;"),
    ("ignore a translated buffer length change",
     "Wk51MdlAdjustLength(&mdlRegistry, mdl, length);",
     "Wk51MdlAdjustLength(&mdlRegistry, mdl, length - 1);"),
    ("leave the native inline completion slot unwrapped",
     "        block->SendCompleteHandler = (PVOID)routeSendComplete;\n        block->PacketIndicateHandler",
     "        (void)block;\n        block->PacketIndicateHandler"),
    ("lose the late Ethernet indication target",
     "offset == p->IndicateInitial || offset == p->IndicateEthernet",
     "offset == p->IndicateInitial"),
    ("lose the Me callback profile",
     "{0x57c0, 0x1ea0, 0x1f40, 0x11f0, 0x6b80, {0x7b50, 0x75c0}}",
     "{0x57c1, 0x1ea0, 0x1f40, 0x11f0, 0x6b80, {0x7b50, 0x75c0}}"),
    ("lose the Me deserialized send target",
     "offset == p->SendInitial || offset == p->SendDeserialized",
     "offset == p->SendInitial"),
    ("lose the initial send target",
     "offset == p->SendInitial || offset == p->SendDeserialized",
     "offset == p->SendDeserialized"),
    ("lose the Me native media targets",
     "{0x7b50, 0x75c0}", "{0, 0}"),
    ("admit a vendor timer during rundown",
     "if (entry && (a->State == LIVE || a->State == INITIALIZING))",
     "if (entry && a->State != QUIESCED)"),
    ("lose timer-driven reset completion",
     "if (!t->Adapter->SlotsLost)",
     "if (!t->Adapter->SlotsLost && !t->Adapter->Resetting)"),
    ("expose receive MDLs to native NDIS", "packet->Private.Head = r->Twins.Head;",
     "packet->Private.Head = r->Head;"),
    ("leave the native receive chain installed", "packet->Private.Head = r->Head;\n    packet->Private.Tail",
     "packet->Private.Head = r->Twins.Head;\n    packet->Private.Tail"),
    ("lose resource status on inline receive restore",
     "if (r->Resources) packetStatus(packet, WK51_RESOURCES);", "(void)r;"),
    ("skip deferred packet return dispatch", "if (queue) KeInsertQueueDpc(&a->ReturnDpc, NULL, NULL);",
     "(void)queue;"),
    ("send a native buffer to TransferData", "t->Miniport.Packet.Private.Head = t->View.Head;",
     "t->Miniport.Packet.Private.Head = packet->Private.Head;"),
    ("ignore TransferData destination bounds", "if (*done <= t->Limit && status != WK51_PENDING) return status;",
     "if ((void)t, status != WK51_PENDING) return status;"),
    ("keep a native TransferData packet after surprise retirement",
     "for (t = a->Transfers; t; t = t->Next) t->Native = NULL;",
     "for (t = a->Transfers; t; t = t->Next) (void)t;"),
    ("admit an NT-form driver with no cache provider", "(!cacheMap || ops.MapSpecifyCache)",
     "(cacheMap || ops.MapSpecifyCache)"),
    ("call a failed initialization's receive return",
     "if (a->NativeSendComplete && !haltOnFailure) a->State = QUIESCED;",
     "(void)haltOnFailure;"),
    ("halt before the initialization rollback drains its deferred receive",
     "        drop(a, 1); waitIdle(a, 0); stopTimers(a);\n#ifdef WK51_MDL_TRANSLATION\n"
     "        if (haltOnFailure) chars.HaltHandler(a->Context);\n#endif",
     "#ifdef WK51_MDL_TRANSLATION\n"
     "        if (haltOnFailure) chars.HaltHandler(a->Context);\n#endif\n"
     "        drop(a, 1); waitIdle(a, 0); stopTimers(a);"),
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
    ("lose the entry flags", "    call _WkN51ProbeTrace\n    add esp, 8\n    popad\n    popfd",
     "    call _WkN51ProbeTrace\n    add esp, 8\n    popad\n    add esp, 4"),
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
    ("skip the power retry at Init_Complete",
     "cmp eax, 2                    ; Init_Complete: the power registration retry",
     "cmp eax, 0FFh                 ; Init_Complete: the power registration retry"),
    ("drop the power retry call", "    pushad\n    call _WkW120VxdInitComplete\n    popad\n    jmp .done",
     "    pushad\n    times 5 nop\n    popad\n    jmp .done"),
    ("retry on every message but Init_Complete",
     "; Init_Complete: the power registration retry\n    jne .done",
     "; Init_Complete: the power registration retry\n    je .done"),
)


LOADER_HOOK_ALTERED = (
    ("call the wrong load service", "12h, 8", "13h, 8"),
    ("copy too few arguments", "12h, 8", "12h, 7"),
    ("skip the chain", "    call %%chain", "    nop"),
    ("chain without restoring entry flags", "    popfd\n    call %%chain", "    nop\n    call %%chain"),
    ("lose the loader result", "push eax                      ; loader result", "push edx"),
    ("report the copied frame", "36 + 4 * (%3 + 1)", "36"),
    ("skip restoring returned flags", "    popfd\n    lea esp, [esp + 4 * (%3 + 1)]",
     "    nop\n    lea esp, [esp + 4 * (%3 + 1)]"),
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


REGISTER_HOOK_ALTERED = (
    ("skip restoring the registration's returned flags", "    popad\n    popfd\n    lea esp, [esp+4]",
     "    popad\n    nop\n    lea esp, [esp+4]"),
    ("chain the registration without its entry flags", "    jz .passthrough\n    popad\n    popfd",
     "    jz .passthrough\n    popad\n    nop"),
    ("chain passthrough without its entry flags", ".passthrough:\n    popad\n    popfd",
     ".passthrough:\n    popad\n    nop"),
    ("call the predecessor for passthrough", "    jz .passthrough", "    nop\n    nop"),
    ("move the stack by ADD after the registration", "    lea esp, [esp+16]", "    add esp, 16"),
    ("clobber entry EAX with the registration record", "    mov [esp+36], eax\n    test eax, eax",
     "    mov [esp+28], eax\n    test eax, eax"),
    ("give the completion the answer as the record", "    push dword [esp+36]           ; the record",
     "    push eax"),
    ("copy the registration arguments from the wrong place", "%rep 4\n    push dword [esp+20]",
     "%rep 4\n    push dword [esp+16]"),
)


def register_entry_matches(code, calls):
    # _WkN51HookRegisterDriver hooks CONFIGMG service 0Eh (record 0119, section 4.7).
    entries = re.findall(rb"\x56\xb8\x0e\x00\x33\x00\xbe(.{4})\xcd\x20\x90\x00\x01\x00"
                         rb"\x0f\x93\xc0\x0f\xb6\xc0\x5e\xc3", code, re.DOTALL)
    if len(entries) != 1:
        return False
    entry, = struct.unpack("<I", entries[0])
    if code[entry - 8:entry - 4] != bytes.fromhex("eb 06 ff 25"):
        return False
    # The observer's record stays outside the saved registers.
    head = bytes.fromhex("6a 00 9c 60 fc 8d 4c 24 28 51 e8")
    observe = entry + len(head)
    if code[entry:observe] != head or calls.get(observe) != b"_WkN51ObserveRegisterDriver":
        return False
    # The record kept; the four arguments copied last to first; the chain.
    test = bytes.fromhex("83 c4 04 89 44 24 24 85 c0 74")
    branch = observe + 4 + len(test)
    if code[observe + 4:branch] != test:
        return False
    passthrough = branch + 1 + struct.unpack_from("<b", code, branch)[0]
    copy = bytes.fromhex("61 9d") + bytes.fromhex("ff 74 24 14") * 4 + b"\xe8"
    chain = branch + 1 + len(copy)
    if (code[branch + 1:chain] != copy or
            chain + 4 + struct.unpack_from("<i", code, chain)[0] != entry - 6):
        return False
    # CONFIGMG's flags and registers saved with the stack moved by LEA; the
    # answer and the record to the completion; all restored; the record
    # dropped by LEA; CONFIGMG's EAX returned.
    after = bytes.fromhex("8d 64 24 10 9c 60 fc ff 74 24 24 50 e8")
    done = chain + 4 + len(after)
    if code[chain + 4:done] != after or calls.get(done) != b"_WkN51RegisterDriverDone":
        return False
    # The zero-record path restores the entry frame and tail-chains.
    tail = bytes.fromhex("61 9d 8d 64 24 04 eb")
    return (code[done + 4:done + 14] == bytes.fromhex("83 c4 08 61 9d 8d 64 24 04 c3") and
            passthrough == done + 14 and code[passthrough:passthrough + len(tail)] == tail and
            passthrough + len(tail) + 1 +
            struct.unpack_from("<b", code, passthrough + len(tail))[0] == entry - 6)


HANDLER_HOOK_ALTERED = (
    ("hook a different service for the handler question", "mov eax, 0033006Fh", "mov eax, 0033006Eh"),
    ("copy too few arguments of the handler question", "%rep 3\n    push dword [esp+12]",
     "%rep 2\n    push dword [esp+12]"),
    ("copy the handler question's arguments from the wrong place", "%rep 3\n    push dword [esp+12]",
     "%rep 3\n    push dword [esp+8]"),
    ("skip the handler question's service", "    call handler_chain", "    times 5 nop"),
    ("move the stack by ADD after the handler question", "    lea esp, [esp+12]\n    pushfd",
     "    add esp, 12\n    pushfd"),
    ("give the completion the return address as the arguments",
     "    lea ecx, [esp+40]             ; the caller's arguments", "    lea ecx, [esp+36]"),
    ("lose the answer to the handler question",
     "    push eax                      ; CONFIGMG's answer\n    call _WkN51GetHandlerDone",
     "    push ebx\n    call _WkN51GetHandlerDone"),
    ("leave the handler question's answer as CONFIGMG gave it", "    call _WkN51GetHandlerDone", "    times 5 nop"),
    ("lose the handler question's returned registers",
     "    call _WkN51GetHandlerDone\n    add esp, 8\n    popad", "    call _WkN51GetHandlerDone\n    add esp, 8\n    nop"),
    ("lose the handler question's returned flags",
     "    call _WkN51GetHandlerDone\n    add esp, 8\n    popad\n    popfd",
     "    call _WkN51GetHandlerDone\n    add esp, 8\n    popad\n    nop"),
)


def handler_entry_matches(code, calls):
    # _WkN51HookGetHandler hooks CONFIGMG service 6Fh (record 0119, section 4.7).
    entries = re.findall(rb"\x56\xb8\x6f\x00\x33\x00\xbe(.{4})\xcd\x20\x90\x00\x01\x00"
                         rb"\x0f\x93\xc0\x0f\xb6\xc0\x5e\xc3", code, re.DOTALL)
    if len(entries) != 1:
        return False
    entry, = struct.unpack("<I", entries[0])
    if code[entry - 8:entry - 4] != bytes.fromhex("eb 06 ff 25"):
        return False
    slot, = struct.unpack_from("<I", code, entry - 4)
    if slot % 4 or code[slot:slot + 4] != b"\0" * 4:
        return False
    # The three arguments copied last to first with the entry flags; the chain.
    copy = bytes.fromhex("ff 74 24 0c") * 3 + b"\xe8"
    chain = entry + len(copy)
    if code[entry:chain] != copy or chain + 4 + struct.unpack_from("<i", code, chain)[0] != entry - 6:
        return False
    # The copy dropped by LEA; CONFIGMG's flags and registers saved; its
    # answer and the caller's own arguments to the completion; all restored.
    after = bytes.fromhex("8d 64 24 0c 9c 60 fc 8d 4c 24 28 51 50 e8")
    done = chain + 4 + len(after)
    return (code[chain + 4:done] == after and calls.get(done) == b"_WkN51GetHandlerDone" and
            code[done + 4:done + 10] == bytes.fromhex("83 c4 08 61 9d c3"))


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
    for label, old, new in ((("unaltered", "", ""),) + HOOK_ALTERED + LOADER_HOOK_ALTERED +
                            DEVLOADER_HOOK_ALTERED + REGISTER_HOOK_ALTERED + HANDLER_HOOK_ALTERED):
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
            # Init_Complete then retries the power registration (issue 0010);
            # Sys_Critical_Init skips it to the same exit.
            probe = re.match(rb"\x60\x50\xe8(?P<call>.{4})\x83\xc4\x04\x61"
                             rb"\x83\xf8\x02\x75(?P<skip>.)\x60\xe8(?P<retry>.{4})\x61\xeb(?P<done>.)",
                             code[complete:], re.DOTALL)
            dispatch_matches = (calls.get(control + dispatch.start("trace")) == b"_WkN51ProbeTrace" and
                                calls.get(control + dispatch.start("gate")) == b"_WkN51ProbeControl" and
                                calls.get(control + dispatch.start("init")) == b"_WkW120VxdDeviceInit" and
                                critical == complete and probe and
                                calls.get(complete + probe.start("call")) == b"_WkN51ProbeControl" and
                                calls.get(complete + probe.start("retry")) == b"_WkW120VxdInitComplete")
            if dispatch_matches:
                done = complete + probe.end() + struct.unpack("<b", probe["done"])[0]
                skip = complete + probe.end("skip") + struct.unpack("<b", probe["skip"])[0]
                dispatch_matches = code[done:done + 2] == b"\xf8\xc3" and skip == done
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
                devloader_entry_matches(code, calls) and register_entry_matches(code, calls) and
                handler_entry_matches(code, calls)) == bool(old):
            raise RuntimeError(f"{label}: unexpected control or hook ABI result")
    print(f"WKN51 control trace, gate dispatch and hook chain: "
          f"{len(HOOK_ALTERED + LOADER_HOOK_ALTERED + DEVLOADER_HOOK_ALTERED + REGISTER_HOOK_ALTERED + HANDLER_HOOK_ALTERED)}"
          f" altered copies caught")


STUB_ALTERED = (
    ("drop the kit report", 'valid = queryReportVersion(kit, L"Ndis51ReportVersion", &enabled);',
     'valid = FALSE;'),
    ("ignore an explicit adapter zero",
     'if (queryReportVersion(parameters, L"WkNdis51ReportVersion", &enabled))',
     'if (queryReportVersion(parameters, L"WkNdis51ReportVersion", &enabled) && enabled)'),
    ("accept a malformed report", 'if (setting > 1) return FALSE;', '(void)setting;'),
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
    ("adopt without a companion", "if (ops->exists(ops->context, path) != 1) return 0;\n        if (!ops->readFile) return 0;\n        *why = hcNetCheckCompanion",
     "if (!ops->readFile) return 0;\n        *why = hcNetCheckCompanion"),
    ("accept a companion whose bytes differ from the driver",
     " || memcmp(driver, bytes, driverSize))\n        return HC_COMPANION_INVALID;\n    return HC_COMPANION_MATCH;",
     ")\n        return HC_COMPANION_INVALID;\n    (void)driver;\n    return HC_COMPANION_MATCH;"),
    ("hide an invalid DOS companion name",
     '*why = "cannot form a DOS name for the companion";', '*why = "adopted";'),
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
    "NdisClGetProtocolVcContextFromTapiCallId": "WkN51TapiContext",
    "NdisCopyFromPacketToPacketSafe": "copyPackets",
    "NdisCreateBlockPool": "createPool",
    "NdisDestroyBlockPool": "destroyPool",
    "NdisFreeToBlockPool": "freeBlock",
    "NdisGeneratePartialCancelId": "partialId",
    "NdisGetFirstBufferFromPacketSafe": "firstBuffer",
    "NdisGetPacketCancelId": "getCancel",
    "NdisGetPoolFromPacket": "packetPool",
    "NdisGetRoutineAddress": "routineAddress",
    "NdisGetSharedDataAlignment": "alignment",
    "NdisGetVersion": "version",
    "NdisIMCancelInitializeDeviceInstance": "WkN51CancelInitialize",
    "NdisIMGetCurrentPacketStack": "packetStack",
    "NdisIMNotifyPnPEvent": "notify",
    "NdisMCmRequest": "WkN51MCmRequest",
    "NdisMGetDmaAlignment": "dmaAlignment",
    "NdisMRegisterUnloadHandler": "registerUnload",
    "NdisPacketSize": "packetSize",
    "NdisQueryBindInstanceName": "WkN51QueryBindName",
    "NdisQueryPendingIOCount": "pending",
    "NdisSetPacketCancelId": "setCancel",
    "NdisSetPacketStatus": "setStatus",
}


# The FDDI filter library Me lacks (record 0044, section 3.3.4); the Dpr
# forms share the bodies. Widths: the Windows 2000 DDK's ndis.lib, as
# ndis/wkn51sys.c's generated argument blocks give them.
FDDI_ENTRY_POINTS = {
    "FddiChangeFilterLongAddresses": "fddiChangeLong",
    "FddiChangeFilterShortAddresses": "fddiChangeShort",
    "FddiCreateFilter": "fddiCreate",
    "FddiDeleteFilter": "fddiDelete",
    "FddiDeleteFilterOpenAdapter": "fddiDeleteOpen",
    "FddiFilterAdjust": "fddiAdjust",
    "FddiFilterDprIndicateReceive": "fddiIndicate",
    "FddiFilterDprIndicateReceiveComplete": "fddiComplete",
    "FddiFilterIndicateReceive": "fddiIndicate",
    "FddiFilterIndicateReceiveComplete": "fddiComplete",
    "FddiNoteFilterOpenAdapter": "fddiNoteOpen",
    "FddiNumberOfOpenFilterLongAddresses": "fddiOpenLong",
    "FddiNumberOfOpenFilterShortAddresses": "fddiOpenShort",
    "FddiQueryGlobalFilterLongAddresses": "fddiGlobalLong",
    "FddiQueryGlobalFilterShortAddresses": "fddiGlobalShort",
    "FddiQueryOpenFilterLongAddresses": "fddiQueryLong",
    "FddiQueryOpenFilterShortAddresses": "fddiQueryShort",
    "FddiShouldAddressLoopBack": "fddiLoopBack",
}


def fddi_widths():
    text = (SRC / "ndis/wkn51sys.c").read_text(encoding="ascii")
    found = {name: width for width, name in
             re.findall(r"unsigned char Bytes\[(\d+)\]; \} WK51_ARGS_(Fddi\w+);", text)}
    if set(found) != set(FDDI_ENTRY_POINTS):
        raise RuntimeError("the 2000 DDK argument blocks do not name the 18 FDDI entry points")
    return found


def check_definition(path, widths):
    expected = ["EXPORTS"]
    widths = dict(widths)
    fddi = fddi_widths()
    for name in ("FddiFilterDprIndicateReceive", "FddiFilterDprIndicateReceiveComplete"):
        if widths[name] != fddi[name]:
            raise RuntimeError(f"{name}: the XP and 2000 libraries disagree on its width")
    widths.update(fddi)
    entries = dict(LIBRARY_ENTRY_POINTS, **FDDI_ENTRY_POINTS)
    expected.extend(f"{name}=_{entries[name]}@{widths[name]}" for name in sorted(entries))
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
        definition.replace("=_registerUnload@8", "=_registerUnload@4"),
        definition.replace("=_fddiCreate@36", "=_fddiCreate@32"),
        definition.replace("FddiFilterIndicateReceive=_fddiIndicate@36\n", ""),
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
    del fe_widths["NdisGetPoolFromPacket"]
    fe_widths.update({
        "NdisBufferLength": "WkN50BufferLength@4",
        "NdisGetVersion": "WkN50GetVersion@0",
        "NdisMDeregisterDevice": "WkN50DeregisterDevice@4",
        "NdisMRegisterDevice": "WkN50RegisterDevice@24",
        "NdisInitializeString": "WkN50InitializeString@8",
        "NdisGetCurrentProcessorCounts": "WkN50ProcessorCounts@12",
        "NdisIMCopySendPerPacketInfo": "WkN50CopySendInfo@8",
        "NdisMQueryAdapterInstanceName": "WkN50InstanceName@8",
        "NdisQueryBufferSafe": "WkN50QueryBufferSafe@16",
        "NdisCoAssignInstanceName": "WkN50AssignInstanceName@12",
        "NdisGetReceivedPacket": "WkN50GetReceivedPacket@8",
        "NdisIMAssociateMiniport": "WkN50AssociateMiniport@8",
        "NdisReEnumerateProtocolBindings": "WkN50ReEnumerateBindings@4",
        "NdisSetProtocolFilter": "WkN50SetProtocolFilter@32",
        "NdisAcquireReadWriteLock": "WkN50AcquireReadWriteLock@12",
        "NdisInitializeReadWriteLock": "WkN50InitializeReadWriteLock@4",
        "NdisMSetMiniportSecondary": "WkN50SetMiniportSecondary@8",
        "NdisReleaseReadWriteLock": "WkN50ReleaseReadWriteLock@8",
        "WkN50Initialize": "WkN50Initialize@0",
        "WkW120SetRegistered": "WkW120SetRegistered@8",
    })

    fe_companions = {
        "ntoskrnl.exe": {
            "ExFreePoolWithTag": "_Wk51ExFreePoolWithTag@8",
            "InterlockedPopEntrySList": "@Wk51InterlockedPopEntrySList@4",
            "InterlockedPushEntrySList": "@Wk51InterlockedPushEntrySList@8",
            "IoCsqInitialize": "_Wk51IoCsqInitialize@28",
            "IoCsqInsertIrp": "_Wk51IoCsqInsertIrp@12",
            "IoCsqRemoveNextIrp": "_Wk51IoCsqRemoveNextIrp@8",
            "IoReuseIrp": "_Wk51IoReuseIrp@8",
            "KeBugCheck": "_Wk51KeBugCheck@4",
            "RtlCharToInteger": "_Wk51RtlCharToInteger@12",
            "WmiQueryTraceInformation": "_Wk51WmiQueryTraceInformation@20",
            "WmiTraceMessage": "Wk51WmiTraceMessage",
            "ZwOpenFile": "_Wk51ZwOpenFile@24",
            "ZwQuerySystemInformation": "_Wk51QuerySystemInformation@16",
            "_aulldvrm": "_Wk51Aulldvrm@0",
        },
        "hal.dll": {
            "KeLowerIrql": "_Wk51KeLowerIrql@4",
            "KeRaiseIrqlToDpcLevel": "_Wk51KeRaiseIrqlToDpcLevel@0",
        },
    }
    aliases = {name: "_" + symbol for name, symbol in fe_widths.items()}
    for module, entries in fe_companions.items():
        stem = module.split(".")[0]
        if native("w98fe", stem + "-ndis50.exp") != entries.keys() or native("w98fe", stem + ".exp") & entries.keys():
            raise RuntimeError(f"{module} First Edition supplement disagrees with its catalogs")
        aliases.update(entries)

    def matches_fe(text):
        lines = text.splitlines()
        return lines[0] == "EXPORTS" and sorted(lines[1:]) == sorted(
            f"    {name}={symbol}" for name, symbol in aliases.items())

    definition = (root / "wkn50f.def").read_text(encoding="ascii")
    if not matches_fe(definition):
        raise RuntimeError("First Edition export definition differs from the documented ABI")
    altered = (
        definition.replace("    NdisGetRoutineAddress=_routineAddress@4\n", ""),
        definition.replace("NdisSetProtocolFilter=_WkN50SetProtocolFilter@32", "NdisSetProtocolFilter=_WkN50SetProtocolFilter@28"),
        definition.replace("NdisGetVersion=_WkN50GetVersion@0", "NdisGetVersion=_version@0"),
        definition.replace("    WkW120SetRegistered=_WkW120SetRegistered@8\n", ""),
        definition + "    WkN51NativeProbe=_resolveNative@12\n",
    )
    if any(matches_fe(copy) for copy in altered):
        raise RuntimeError("First Edition export definition accepted an altered export")
    print(f"wkn50f export definition: {len(aliases)} aliases, {len(altered)} altered copies caught")
    fe_exports = native("w98fe", "ndis50.exp")
    if fe_exports != fe_widths.keys() - {"WkN50Initialize", "WkW120SetRegistered"}:
        raise RuntimeError("First Edition supplement catalog differs from its export definition")
    unload = "NdisMRegisterUnloadHandler"
    if unload in native("w98se", "ndis.exp") or unload not in native("me", "ndis.exp"):
        raise RuntimeError("native unload registration differs between Second Edition and Me")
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
                         (20, "NdisMGetDmaAlignment"), (21, "WkN51NativeProbe"), (22, "NdisPacketSize"),
                         (23, "NdisMRegisterMiniport"), (24, "NdisIMRegisterDevice"),
                         (25, "NdisBufferLength"), (26, "NdisMDeregisterDevice"),
                         (27, "NdisMRegisterUnloadHandler"), (28, "NdisGetPoolFromPacket"),
                         (29, "NdisInitializeString")):
        image = detectors / f"WKD{number:05d}.SYS"
        if imports["imports"](image.read_bytes()) != {("ndis.sys", name)}:
            raise RuntimeError(f"{image.name} does not detect {name}")

    detected = {pair for file in detectors.glob("WKD*.SYS") for pair in imports["imports"](file.read_bytes())}
    for module, entries in fe_companions.items():
        if not {(module, name) for name in entries} <= detected:
            raise RuntimeError(f"missing module-qualified First Edition detector for {module}")
    fe_static = imports["parse_list"]((lists / "wkn50f.sys.allow").read_text(encoding="ascii"))
    imports["check_systems"](fe_static, ["w98fe"], native)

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
    # WKN6R.SYS, the NDIS 6.20 routed stub (record 0119, section 4.1): the same rule.
    route6 = imports["parse_list"]((lists / "wkn6r.sys.allow").read_text(encoding="ascii"))
    if private not in route6:
        raise RuntimeError("NDIS 6.20 routed stub lacks its private resolver import")
    imports["check_systems"](route6 - {private}, ["w98se", "me"], native)
    sys.path.insert(0, str(SRC / "installer"))
    from wkn51probe import NDIS5_SHARED_PROVIDERS, companion, required_imports
    imports["check_systems"](NDIS5_SHARED_PROVIDERS, ["w98se", "me"], native)
    rows = {("ndis.sys", "NdisMRegisterMiniport"), ("ndis.sys", "NdisRegisterProtocol"),
            ("ndis.sys", "NdisReadConfiguration"), ("usbd.sys", "#123"),
            ("vendor.sys", "VendorEntry")}
    expected = rows - {("ndis.sys", "NdisMRegisterMiniport")}
    data = companion(rows, "fixture.sys")
    if imports["imports"](data) != rows or required_imports(data) != expected:
        raise RuntimeError("native companion lost a forwarded override, module or ordinal")

    demo_source = '/* native */ E("Forwarded", wrapper), E("Local", replacement), E("Other", other)'
    demo_rows = {("ndis.sys", "Forwarded"), ("ndis.sys", "Local"), ("ndis.sys", "Ordinary"),
                 ("vendor.sys", "Local")}
    demo = companion(demo_rows, "demo.sys")
    selected = required_imports(demo, demo_source)
    if selected != demo_rows - {("ndis.sys", "Local")}:
        raise RuntimeError("forwarding overrides must keep their native companion imports")
    if required_imports(demo, demo_source.replace("/* native */ ", "", 1)) != (
            selected - {("ndis.sys", "Forwarded")}):
        raise RuntimeError("the companion ignored the forwarding marker")
    # The stub's own kernel names (Wk51Kernel) and its unload handler are
    # never bound through the companion: 98 SE lacks both, Me the first.
    xp_rows = {("ntoskrnl.exe", "_vsnwprintf"), ("ntoskrnl.exe", "KeSetEvent"),
               ("ndis.sys", "NdisMRegisterUnloadHandler"), ("ndis.sys", "NdisAllocatePacket"),
               ("usbd.sys", "_vsnwprintf")}
    if required_imports(companion(xp_rows, "xp.sys")) != xp_rows - {
            ("ntoskrnl.exe", "_vsnwprintf"), ("ndis.sys", "NdisMRegisterUnloadHandler")}:
        raise RuntimeError("the companion binds a name the routed stub answers itself")
    kernel_demo = 'K("Mine", mine), E("Local", replacement)'
    kernel_rows = {("ntoskrnl.exe", "Mine"), ("hal.dll", "Mine"), ("ndis.sys", "Mine"),
                   ("ntoskrnl.exe", "Local")}
    if required_imports(companion(kernel_rows, "kernel.sys"), kernel_demo) != kernel_rows - {
            ("ntoskrnl.exe", "Mine")}:
        raise RuntimeError("a kernel-table name was dropped outside ntoskrnl.exe")
    additions = {("ntoskrnl.exe", "KeBugCheck"), ("ntoskrnl.exe", "RtlCharToInteger"),
                 ("ntoskrnl.exe", "ZwOpenFile"), ("ntoskrnl.exe", "WmiTraceMessage"),
                 ("ntoskrnl.exe", "WmiQueryTraceInformation"), ("hal.dll", "KeLowerIrql"),
                 ("hal.dll", "KeRaiseIrqlToDpcLevel")}
    mismatched = {("ntoskrnl.exe", "KeLowerIrql"), ("hal.dll", "KeBugCheck")}
    if required_imports(companion(additions | mismatched, "coverage.sys")) != mismatched:
        raise RuntimeError("NDIS 5 coverage excluded the wrong module-qualified imports")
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
    probe = companion(expected, "fixture.sys.W51.SYS", data)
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
        extent = {}
        for i in range(names):
            name_rva, = struct.unpack_from("<I", data, pe.offset(strings + i * 4, 4))
            ordinal, = struct.unpack_from("<H", data, pe.offset(ordinals + i * 2, 2))
            address, = struct.unpack_from("<I", data, pe.offset(addresses + ordinal * 4, 4))
            name = pe.string(name_rva)
            if name in ("WkN51ImageStart", "WkN51ImageEnd"):
                extent[name] = address
            elif imports_by_cell.pop(address, None) != name:
                return False
        start = extent.get("WkN51ImageStart", 0)
        end = extent.get("WkN51ImageEnd", 0)
        if imports_by_cell or end - start != len(original) or end >= exports:
            return False
        offset = pe.offset(start, len(original))
        return data[offset:offset + len(original)] == original

    original = data
    if not cells(probe):
        raise RuntimeError("companion exports do not point to the IAT cells and original image")
    altered = bytearray(probe)
    export_rva, = struct.unpack_from("<I", probe, 0x40 + 24 + 0x60)
    functions_offset = export_rva - 0x1000 + 0x200 + 40
    struct.pack_into("<I", altered, functions_offset + 8, 0)
    if cells(altered):
        raise RuntimeError("native probe test accepted an altered address")
    altered = bytearray(probe)
    start_rva, = struct.unpack_from("<I", probe, functions_offset + 4)
    altered[start_rva - 0x1000 + 0x200] ^= 1
    if cells(altered):
        raise RuntimeError("native probe test accepted altered driver bytes")
    print("WKN51 native probe: IAT cells and original bytes verified, three altered copies caught")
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
    # The routed stub's shared 98-family pieces are altered where wkn51.c includes them.
    library = library.replace('#include "wkn9xroute.h"', (SRC / "ndis/wkn9xroute.h").read_text(encoding="ascii"), 1)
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
            # The table's first name (the FDDI names sort first) and the name
            # applyWithoutDetectors (qa/wkn51vxd_test.c) looks up.
            r'("(?:FddiChangeFilterLongAddresses|NdisCopyFromPacketToPacketSafe)", )\d+',
            r'\g<1>0', shared_names)
        if changed != 2:
            raise RuntimeError("expected two names for the detector-free fixture")
        fe_names, changed = re.subn(r'("ExFreePoolWithTag", )\d+', r'\g<1>0', fe_names)
        if changed != 1:
            raise RuntimeError("expected one FE companion for the detector-free fixture")
        names.write_text(without_detectors + marker + fe_names, encoding="ascii")
        check_altered(platform, source, exe, vxd_command + [str(probe_file)],
                      NO_DETECTOR_ALTERED, runs=(("--no-detector",),))
        names.write_text(original_names, encoding="ascii")
        decoder = (SRC / "ndis/ndisexp.c").read_text(encoding="ascii")
        command = compiler + ["-I" + str(SRC / "ndis"), str(SRC / "qa/ndisexp_test.c"),
                              str(source), "-o", str(exe)]
        check_altered(decoder, source, exe, command, EXPORT_PROBE_ALTERED)
        command = compiler + ["-m32", "-DWK50_TEST", "-I" + str(SRC / "qa"),
                              str(SRC / "qa/wkn50fe_test.c"), str(source), "-o", str(exe)]
        fe = (SRC / "ndis/wkn50fe.c").read_text(encoding="ascii")
        check_altered(fe, source, exe, command, FE_ALTERED)
        command = compiler + [
            "-DWK51_TEST", "-DWK51_9X", "-I" + str(SRC / "ndis"),
            str(SRC / "qa/wkn51lib_test.c"), str(SRC / "ndis/ndis51.c"), str(SRC / "ndis/ndisfddi.c"),
            str(source), "-o", str(exe),
        ]
        check_altered(library, source, exe, command, LIBRARY_ALTERED + MAPPER_ALTERED)
        safe_command = command + ["-DWK51_QUERY_SAFE"]
        check_altered(library, source, exe, safe_command, SAFE_ALTERED)
        copy_source = (SRC / "ndis/wknpacketsafe.h").read_text(encoding="ascii")
        check_altered(library.replace('#include "wknpacketsafe.h"', copy_source),
                      source, exe, safe_command, COPY_ALTERED)
        command = compiler + [
            "-pthread", "-fshort-wchar", "-DWK51_TEST", f'-DWK51_SOURCE="{source.as_posix()}"',
            "-I" + str(SRC / "ndis"), str(SRC / "qa/wkn51_test.c"),
            str(SRC / "ndis/ndis51.c"), str(SRC / "ndis/wkn51fmt.c"), str(SRC / "host/hmathc.c"),
            "-o", str(exe),
        ]
        timer_file = SRC / "ndis/wkn51timer.h"
        stub = library.replace('#include "wkn51timer.h"', timer_file.read_text(encoding="ascii"))
        check_altered(library, source, exe, command, STUB_ALTERED)
        check_altered(stub, source, exe, command + ["-DWK51_ROUTE_9X", str(SRC / "kernel/pebind.c"),
                                                     str(SRC / "ndis/ndisfddi.c")],
                      ROUTE_ALTERED)
        command = compiler + [f'-DPROBE_IO_SOURCE="{source.as_posix()}"',
                              str(SRC / "qa/wkwltest/wkwlprobeio_test.c"), "-o", str(exe)]
        check_altered((SRC / "qa/wkwltest/wkwlprobeio.h").read_text(encoding="ascii"),
                      source, exe, command, PROBE_IO_ALTERED)
        command = compiler + [f'-DHOSTCTL_LIB_SOURCE="{source.as_posix()}"', "-I" + str(SRC / "qa"),
                              str(SRC / "qa/hostctl_net_alter_test.c"),
                              str(SRC / "rt/rtsha256.c"), "-o", str(exe)]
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
    print(f"wkn51 library altered copies: {len(LIBRARY_ALTERED + MAPPER_ALTERED + SAFE_ALTERED + COPY_ALTERED)} caught")
    print(f"wkn51 Windows 2000 stub altered copies: {len(STUB_ALTERED)} caught")
    print(f"wkn51 route altered copies: {len(ROUTE_ALTERED)} caught")


if __name__ == "__main__":
    main()
