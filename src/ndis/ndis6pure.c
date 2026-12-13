/* Pure NDIS 6 to NDIS 5 translation, design record 0085.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ndis6pure.h"
#include "../include/wkvercap.h"

#define U32_MAXIMUM ((WKN6_U32)-1)
#define WKN6_STATUS_MULTICAST_FULL 0xC0010009U
#define COUNT(array) (sizeof(array) / sizeof((array)[0]))

static void clearBytes(void *destination, size_t bytes)
{
    WKN6_U8 *out = destination;
    while (bytes--) *out++ = 0;
}

static void copyBytes(void *destination, const void *source, size_t bytes)
{
    WKN6_U8 *out = destination;
    const WKN6_U8 *in = source;
    while (bytes--) *out++ = *in++;
}

static int headerIs(const WKN6_OBJECT_HEADER *header, unsigned type,
    unsigned revision, size_t bytes)
{
    return header->Type == type && header->Revision == revision &&
        header->Size >= bytes;
}

unsigned WkN6ReportedLevel(int found, WKN6_U32 type, WKN6_U32 bytes,
    WKN6_U32 value, unsigned *notes)
{
    *notes = 0;
    if (!found) return WKN6_LEVEL_620;
    if (type == 4 && bytes == 4 && WkVerCapNdis6Level(value))
        return WkVerCapApply(WKVC_NDIS, WKN6_LEVEL_620, 1, value, notes);
    *notes = WKVC_NOTE_NOT_UNDERSTOOD;
    return WKN6_LEVEL_620;
}

unsigned WkN6ReportedLevelIni(const char *text, unsigned *notes)
{
    unsigned long value = 0;
    if (text) WkVerCapParseText(WKVC_NDIS, text, &value);
    return WkN6ReportedLevel(text != NULL, 4, 4, (WKN6_U32)value, notes);
}

WKN6_U32 WkN6GetVersion(unsigned level)
{
    return (WKN6_U32)WkVerCapNdisApi(level);
}

size_t WkN6CharacteristicsSize(unsigned revision)
{
    static const unsigned sizes[] = {
        0, WKN6_SIZE_CHARACTERISTICS_1, WKN6_SIZE_CHARACTERISTICS_2, WKN6_SIZE_CHARACTERISTICS_3
    };
    return revision < sizeof(sizes) / sizeof(sizes[0]) ? sizes[revision] : 0;
}

void WkN6SetOidRequestRevision(WKN6_OID_REQUEST *request, unsigned minor)
{
    request->Header.Revision = minor >= 50 ? 2 : 1;
    request->Header.Size = minor >= 50 ? WKN6_SIZE_OID_REQUEST_2 : WKN6_SIZE_OID_REQUEST_1;
    request->SwitchId = request->VPortId = request->Flags = 0;
}

WKN6_STATUS WkN6CheckCharacteristics(const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *c,
    WKN6_U8 *effectiveMinor)
{
    unsigned revision, minor, required;
    size_t size;
    if (!c || c->Header.Type != WKN6_OBJECT_MINIPORT_DRIVER_CHARACTERISTICS ||
        c->Header.Size < WKN6_THROUGH(WKN6_MINIPORT_DRIVER_CHARACTERISTICS, MinorNdisVersion))
        return WKN6_STATUS_BAD_CHARACTERISTICS;
    revision = c->Header.Revision;
    minor = c->MinorNdisVersion;
    if (c->MajorNdisVersion == 6 && minor >= 30 && minor <= 89) {
        /* Native NDIS treats a 6.89 table without the full revision 3
         * prefix as 6.70 when it has at least the revision 2 prefix. */
        if (minor == 89 && c->Header.Size >= WKN6_SIZE_CHARACTERISTICS_2 &&
            c->Header.Size < WKN6_SIZE_CHARACTERISTICS_3)
            minor = 70;
        if (minor < 80 && minor % 10) return WKN6_STATUS_BAD_VERSION;
        required = minor >= 80 ? 3 : 2;
        if (revision < required || c->Header.Size < WkN6CharacteristicsSize(required))
            return WKN6_STATUS_BAD_CHARACTERISTICS;
    } else {
        /* Keep the Windows 7 baseline and its revision checks. */
        size = WkN6CharacteristicsSize(revision);
        if (!size || c->Header.Size < size) return WKN6_STATUS_BAD_CHARACTERISTICS;
        if (c->MajorNdisVersion != 6 || (minor != 0 && minor != 1 && minor != 20))
            return WKN6_STATUS_BAD_VERSION;
        if (revision == 3 || (revision == 1 && minor == 20) || (revision == 2 && minor == 0))
            return WKN6_STATUS_BAD_CHARACTERISTICS;
    }
    if (c->Flags & ~WKN6_WDM_DRIVER ||
        !c->InitializeHandlerEx || !c->HaltHandlerEx || !c->UnloadHandler ||
        !c->PauseHandler || !c->RestartHandler || !c->OidRequestHandler ||
        !c->SendNetBufferListsHandler || !c->ReturnNetBufferListsHandler ||
        !c->CancelSendHandler || !c->DevicePnPEventNotifyHandler ||
        !c->ShutdownHandlerEx || !c->CancelOidRequestHandler ||
        (c->CheckForHangHandlerEx && !c->ResetHandlerEx))
        return WKN6_STATUS_BAD_CHARACTERISTICS;
    /* WDK 7.1 ndis.h adds the direct OID entries in revision 2. A driver
     * gives both or neither. The Windows 7 NDIS accepts the RTL8157
     * vendor driver's 6.20 record without them (guest reading: refusing
     * it stopped DriverEntry with c0010005), so 6.20 does not need them. */
    if (revision >= 2 &&
        ((!c->DirectOidRequestHandler != !c->CancelDirectOidRequestHandler) ||
         (minor >= 30 && !c->DirectOidRequestHandler)))
        return WKN6_STATUS_BAD_CHARACTERISTICS;
    if (effectiveMinor) *effectiveMinor = (WKN6_U8)minor;
    return WKN6_STATUS_SUCCESS;
}

enum WKN6_PNP_IRP_ACTION WkN6PnpIrpAction(int closing, int ready, int present,
    int *startSeen)
{
    if (closing || !ready) return WKN6_PNP_IRP_REJECT;
    if (!present) return WKN6_PNP_IRP_SKIP;
    if (startSeen) {
        if (*startSeen) return WKN6_PNP_IRP_REJECT;
        *startSeen = 1;
    }
    return WKN6_PNP_IRP_CALL;
}

WKN6_STATUS WkN6PnpIrpStatus(WKN6_STATUS status)
{
    /* This callback is synchronous. Only the documented success and
     * resource shortage have distinct PnP results. */
    if (status == WKN6_STATUS_SUCCESS || status == WKN6_STATUS_RESOURCES) return status;
    return WKN6_STATUS_FAILURE;
}

void WkN6PnpStartResult(int *startSeen, int succeeded)
{
    if (!succeeded) *startSeen = 0;
}

void WkN6StateInit(WKN6_ADAPTER_STATE *a)
{
    clearBytes(a, sizeof(*a));
    a->State = WKN6_INITIALIZING;
}

int WkN6InitDone(WKN6_ADAPTER_STATE *a)
{
    if (a->State != WKN6_INITIALIZING) return 0;
    a->State = WKN6_PAUSED;
    return 1;
}

int WkN6RestartBegin(WKN6_ADAPTER_STATE *a)
{
    if (a->State != WKN6_PAUSED || a->Receives) return 0;
    a->State = WKN6_RESTARTING;
    return 1;
}

int WkN6RestartComplete(WKN6_ADAPTER_STATE *a, WKN6_STATUS status)
{
    if (status == WKN6_STATUS_PENDING) return 0;
    if (a->State == WKN6_HALTING && a->HaltRestartPending) {
        a->HaltRestartPending = 0;
        return 1;
    }
    if (a->State != WKN6_RESTARTING) return 0;
    a->State = status == WKN6_STATUS_SUCCESS ? WKN6_RUNNING : WKN6_PAUSED;
    return 1;
}

int WkN6PauseBegin(WKN6_ADAPTER_STATE *a)
{
    if (a->State != WKN6_RUNNING) return 0;
    a->State = WKN6_PAUSING;
    a->PauseDone = 0;
    return 1;
}

static void drainPause(WKN6_ADAPTER_STATE *a)
{
    if (a->State == WKN6_PAUSING && a->PauseDone && !a->Sends && !a->Receives)
        a->State = WKN6_PAUSED;
}

int WkN6PauseComplete(WKN6_ADAPTER_STATE *a)
{
    if (a->State == WKN6_HALTING && a->HaltPausePending) {
        a->HaltPausePending = 0;
        return 1;
    }
    if (a->State != WKN6_PAUSING || a->PauseDone) return 0;
    a->PauseDone = 1;
    drainPause(a);
    return 1;
}

int WkN6Halt(WKN6_ADAPTER_STATE *a, enum WKN6_BENEATH_HALT reason, WKN6_U32 *action)
{
    if (a->State == WKN6_HALTING) return 0;
    switch (reason) {
    case WKN6_STOP_SURPRISE:
        if (a->State == WKN6_INITIALIZING) return 0;
        *action = WKN6_HALT_SURPRISE_REMOVED;
        break;
    case WKN6_STOP_INIT_FAILED:
        if (a->State != WKN6_INITIALIZING && a->State != WKN6_PAUSED) return 0;
        *action = WKN6_HALT_INIT_FAILED;
        break;
    case WKN6_STOP_DISABLED:
    case WKN6_STOP_DEINITIALIZED:
        if (a->State != WKN6_PAUSED) return 0;
        *action = reason == WKN6_STOP_DISABLED ? WKN6_HALT_DISABLED : WKN6_HALT_DEINITIALIZED;
        break;
    default:
        return 0;
    }
    a->HaltPausePending = a->State == WKN6_PAUSING && !a->PauseDone;
    a->HaltRestartPending = a->State == WKN6_RESTARTING;
    a->State = WKN6_HALTING;
    return 1;
}

int WkN6HaltDrained(const WKN6_ADAPTER_STATE *a)
{
    return a->State == WKN6_HALTING && !a->Sends && !a->Receives &&
        !a->ResetPending && !a->ActiveOid && !a->HaltPausePending && !a->HaltRestartPending;
}

WKN6_STATUS WkN6ResetBegin(WKN6_ADAPTER_STATE *a)
{
    if (a->ResetPending) return WKN6_STATUS_RESET_IN_PROGRESS;
    if (a->State != WKN6_RUNNING && a->State != WKN6_PAUSED &&
        a->State != WKN6_PAUSING && a->State != WKN6_RESTARTING)
        return WKN6_STATUS_FAILURE;
    a->ResetPending = 1;
    return WKN6_STATUS_SUCCESS;
}

int WkN6ResetComplete(WKN6_ADAPTER_STATE *a, WKN6_STATUS status,
    int addressingReset, int *notifyAddressingReset)
{
    if (!a->ResetPending || status == WKN6_STATUS_PENDING) return 0;
    a->ResetPending = 0;
    *notifyAddressingReset = addressingReset != 0;
    return 1;
}

WKN6_STATUS WkN6SendAcquire(WKN6_ADAPTER_STATE *a)
{
    if (a->State != WKN6_RUNNING) return WKN6_STATUS_PAUSED;
    if (a->Sends == U32_MAXIMUM) return WKN6_STATUS_RESOURCES;
    ++a->Sends;
    return WKN6_STATUS_SUCCESS;
}

int WkN6SendRelease(WKN6_ADAPTER_STATE *a)
{
    if (!a->Sends) return 0;
    --a->Sends;
    drainPause(a);
    return 1;
}

enum WKN6_RECEIVE_ACTION WkN6ReceiveAcquire(WKN6_ADAPTER_STATE *a)
{
    if ((a->State != WKN6_RUNNING && a->State != WKN6_RESTARTING &&
         a->State != WKN6_PAUSING) || a->Receives == U32_MAXIMUM)
        return WKN6_RX_REFUSE;
    ++a->Receives;
    return a->State == WKN6_RESTARTING ? WKN6_RX_HOLD : WKN6_RX_INDICATE;
}

int WkN6ReceiveRelease(WKN6_ADAPTER_STATE *a)
{
    if (!a->Receives) return 0;
    --a->Receives;
    drainPause(a);
    return 1;
}

WKN6_STATUS WkN6OidBegin(WKN6_ADAPTER_STATE *a, const WKN6_OID_REQUEST *request)
{
    if (!request || (request->RequestType != WKN6_REQUEST_QUERY &&
        request->RequestType != WKN6_REQUEST_QUERY_STATS && request->RequestType != WKN6_REQUEST_SET))
        return WKN6_STATUS_NOT_SUPPORTED;
    if (a->State == WKN6_INITIALIZING || a->State == WKN6_HALTING)
        return WKN6_STATUS_FAILURE;
    /* PENDING is reserved for requests actually submitted to the image.
     * The bridge may queue a busy request in its own storage. */
    if (a->ActiveOid) return WKN6_STATUS_RESOURCES;
    a->ActiveOid = request;
    return WKN6_STATUS_SUCCESS;
}

int WkN6OidComplete(WKN6_ADAPTER_STATE *a, const WKN6_OID_REQUEST *request,
    WKN6_STATUS status)
{
    if (!request || a->ActiveOid != request || status == WKN6_STATUS_PENDING) return 0;
    a->ActiveOid = 0;
    return 1;
}

/* Use only the described MDL byte count; ByteOffset locates the MDL's
 * first byte in its page and is not a NET_BUFFER data offset. */
static int validChain(const WKN6_MDL_OPS *ops, WKN6_PTR mdl)
{
    WKN6_PTR checkpoint = mdl;
    const WKN6_U8 *data;
    WKN6_U32 bytes;
    size_t step = 0, span = 1;

    while (mdl) {
        if (!ops->Describe(ops->Context, mdl, &mdl, &data, &bytes)) return 0;
        if (mdl && mdl == checkpoint) return 0;
        if (++step == span) {
            checkpoint = mdl;
            step = 0;
            if (span <= (size_t)-1 / 2) span *= 2;
        }
    }
    return 1;
}

static int locate(const WKN6_MDL_OPS *ops, WKN6_PTR mdl, WKN6_U32 offset,
    WKN6_PTR *current, WKN6_U32 *inside)
{
    WKN6_PTR next;
    const WKN6_U8 *data;
    WKN6_U32 bytes;

    while (mdl) {
        if (!ops->Describe(ops->Context, mdl, &next, &data, &bytes)) return 0;
        if (offset < bytes) break;
        offset -= bytes;
        mdl = next;
    }
    if (!mdl && offset) return 0;
    *current = mdl;
    *inside = offset;
    return 1;
}

int WkN6NetBufferWindow(WKN6_NET_BUFFER *nb, const WKN6_MDL_OPS *ops,
    WKN6_PTR chain, WKN6_U32 offset, WKN6_U32 length)
{
    WKN6_PTR first, end;
    WKN6_U32 inside, endOffset;
    if (length > U32_MAXIMUM - offset || !validChain(ops, chain) ||
        !locate(ops, chain, offset, &first, &inside) ||
        !locate(ops, first, inside + length, &end, &endOffset))
        return 0;
    nb->MdlChain = chain;
    nb->DataOffset = offset;
    nb->CurrentMdl = first;
    nb->CurrentMdlOffset = inside;
    nb->DataLength = length;
#if WKN6_ALLOCATION_ALIGNMENT == 16
    nb->DataLengthHigh = 0;
#endif
    return 1;
}

WKN6_STATUS WkN6AdvanceNetBufferDataStart(WKN6_NET_BUFFER *nb,
    const WKN6_MDL_OPS *ops, WKN6_U32 bytes, int freeMdls)
{
    WKN6_PTR mdl = nb->MdlChain, next;
    const WKN6_U8 *data;
    WKN6_U32 length;
#if WKN6_ALLOCATION_ALIGNMENT == 16
    if (nb->DataLengthHigh) return WKN6_STATUS_INVALID_LENGTH;
#endif
    if (bytes > nb->DataLength || bytes > U32_MAXIMUM - nb->DataOffset ||
        (freeMdls && (!ops->IsRetreated || !ops->Free)) ||
        !WkN6NetBufferWindow(nb, ops, mdl, nb->DataOffset + bytes, nb->DataLength - bytes))
        return WKN6_STATUS_INVALID_LENGTH;
    if (freeMdls) {
        while (mdl != nb->CurrentMdl && ops->IsRetreated(ops->Context, mdl)) {
            if (!ops->Describe(ops->Context, mdl, &next, &data, &length)) break;
            nb->MdlChain = next;
            nb->DataOffset -= length;
            ops->Free(ops->Context, mdl);
            mdl = next;
        }
    }
    return WKN6_STATUS_SUCCESS;
}

WKN6_STATUS WkN6RetreatNetBufferDataStart(WKN6_NET_BUFFER *nb,
    const WKN6_MDL_OPS *ops, WKN6_U32 bytes, WKN6_U32 backfill)
{
    WKN6_PTR mdl, next;
    const WKN6_U8 *data;
    WKN6_U32 missing, actual;
#if WKN6_ALLOCATION_ALIGNMENT == 16
    if (nb->DataLengthHigh) return WKN6_STATUS_INVALID_LENGTH;
#endif
    if (bytes > U32_MAXIMUM - nb->DataLength) return WKN6_STATUS_INVALID_LENGTH;
    if (bytes <= nb->DataOffset) {
        if (WkN6NetBufferWindow(nb, ops, nb->MdlChain, nb->DataOffset - bytes, nb->DataLength + bytes))
            return WKN6_STATUS_SUCCESS;
        return WKN6_STATUS_INVALID_LENGTH;
    }
    missing = bytes - nb->DataOffset;
    if (missing > U32_MAXIMUM - backfill ||
        nb->DataLength + bytes > U32_MAXIMUM - backfill)
        return WKN6_STATUS_INVALID_LENGTH;
    if (!ops->Prepend || !ops->Free) return WKN6_STATUS_RESOURCES;
    mdl = ops->Prepend(ops->Context, missing + backfill, nb->MdlChain);
    if (!mdl) return WKN6_STATUS_RESOURCES;
    /* Only the last missing bytes of the new MDL join the data window. */
    if (ops->Describe(ops->Context, mdl, &next, &data, &actual) &&
        actual >= missing + backfill &&
        WkN6NetBufferWindow(nb, ops, mdl, actual - missing, nb->DataLength + bytes))
        return WKN6_STATUS_SUCCESS;
    ops->Free(ops->Context, mdl);
    return WKN6_STATUS_INVALID_LENGTH;
}

void WkN6PoolInit(WKN6_POOL *pool, WKN6_BLOCK *blocks, unsigned count)
{
    unsigned i;
    clearBytes(pool, sizeof(*pool));
    pool->Blocks = blocks;
    pool->Capacity = count;
    for (i = count; i; --i) {
        WKN6_BLOCK *block = &blocks[i - 1];
        block->InUse = 0;
        block->NextFree = pool->Free;
        pool->Free = block;
    }
}

WKN6_BLOCK *WkN6PoolAlloc(WKN6_POOL *pool, WKN6_PTR context)
{
    WKN6_BLOCK *block = pool->Free;
    if (!block) { ++pool->Misses; return 0; }
    pool->Free = block->NextFree;
    clearBytes(block, sizeof(*block));
    block->InUse = 1;
    block->List.FirstNetBuffer = &block->Buffer;
    block->List.Context = context;
    block->List.NdisPoolHandle = pool;
    block->Buffer.NdisPoolHandle = pool;
    ++pool->Allocations;
    if (++pool->Live > pool->Peak) pool->Peak = pool->Live;
    return block;
}

static WKN6_BLOCK *findBlock(WKN6_POOL *pool, WKN6_NET_BUFFER_LIST *list)
{
    size_t delta = (size_t)list - (size_t)pool->Blocks;
    size_t index = delta / sizeof(WKN6_BLOCK);
    if (delta % sizeof(WKN6_BLOCK) || index >= pool->Capacity ||
        !pool->Blocks[index].InUse) return 0;
    return &pool->Blocks[index];
}

int WkN6PoolFree(WKN6_POOL *pool, WKN6_NET_BUFFER_LIST *list)
{
    WKN6_BLOCK *block = findBlock(pool, list);
    if (!block || block->Sending) return 0;
    block->InUse = 0;
    block->NextFree = pool->Free;
    pool->Free = block;
    ++pool->Frees;
    --pool->Live;
    return 1;
}

unsigned WkN6PoolLeaks(const WKN6_POOL *pool)
{
    return pool->Live;
}

static int copySend(const WKN6_SEND_PACKET *packet)
{
    unsigned i;
    WKN6_U32 offset = 0;

    if (!packet->CopyBuffer || packet->CopyCapacity < packet->DataLength ||
        (packet->PieceCount && !packet->Pieces)) return 0;
    for (i = 0; i < packet->PieceCount; ++i) {
        const WKN6_PIECE *piece = &packet->Pieces[i];
        if (piece->Length > packet->DataLength - offset ||
            (piece->Length && !piece->Data)) return 0;
        offset += piece->Length;
    }
    if (offset != packet->DataLength) return 0;
    offset = 0;
    for (i = 0; i < packet->PieceCount; ++i) {
        copyBytes(packet->CopyBuffer + offset, packet->Pieces[i].Data, packet->Pieces[i].Length);
        offset += packet->Pieces[i].Length;
    }
    return 1;
}

WKN6_NET_BUFFER_LIST *WkN6TranslateSends(WKN6_POOL *pool, const WKN6_MDL_OPS *ops,
    WKN6_SEND_PACKET *packets, unsigned count, WKN6_PTR source, int copy)
{
    WKN6_NET_BUFFER_LIST *head = 0, *tail = 0;
    unsigned i;
    for (i = 0; i < count; ++i) {
        WKN6_SEND_PACKET *packet = &packets[i];
        WKN6_BLOCK *block = WkN6PoolAlloc(pool, packet->Context);
        WKN6_PTR mdl = packet->MdlChain;
        WKN6_U32 offset = packet->DataOffset;

        packet->Status = WKN6_STATUS_RESOURCES;
        if (!block) continue;
        if (copy) {
            mdl = 0;
            offset = 0;
            if (ops->Make && ops->Free && packet->DataLength && copySend(packet))
                mdl = ops->Make(ops->Context, packet->CopyBuffer, packet->DataLength);
            block->OwnedMdl = mdl;
        }
        if (!mdl || !packet->DataLength ||
            !WkN6NetBufferWindow(&block->Buffer, ops, mdl, offset, packet->DataLength)) {
            if (block->OwnedMdl) ops->Free(ops->Context, block->OwnedMdl);
            WkN6PoolFree(pool, &block->List);
            continue;
        }
        block->Packet = packet->Packet;
        block->Sending = 1;
        block->List.SourceHandle = source;
        block->List.NetBufferListInfo[WKN6_INFO_CANCEL_ID] = packet->CancelId;
        if (tail) tail->Next = &block->List;
        else head = &block->List;
        tail = &block->List;
        packet->Status = WKN6_STATUS_PENDING;
    }
    return head;
}

WKN6_STATUS WkN6SendStatus(WKN6_STATUS status)
{
    switch (status) {
    case WKN6_STATUS_SUCCESS:
        return WKN6_STATUS_SUCCESS;
    case WKN6_STATUS_PAUSED:
    case WKN6_STATUS_RESOURCES:
        return WKN6_STATUS_RESOURCES;
    case WKN6_STATUS_REQUEST_ABORTED:
    case WKN6_STATUS_SEND_ABORTED:
        return WKN6_STATUS_REQUEST_ABORTED;
    default:
        return WKN6_STATUS_FAILURE;
    }
}

int WkN6CompleteSend(WKN6_POOL *pool, const WKN6_MDL_OPS *ops,
    WKN6_NET_BUFFER_LIST *list, WKN6_PTR *packet, WKN6_STATUS *status)
{
    WKN6_BLOCK *block = findBlock(pool, list);
    if (!block || !block->Sending) return 0;
    *packet = block->Packet;
    *status = WkN6SendStatus(list->Status);
    if (block->OwnedMdl) ops->Free(ops->Context, block->OwnedMdl);
    block->Sending = 0;
    return WkN6PoolFree(pool, list);
}

static WKN6_PTR receiveMdl(const WKN6_MDL_OPS *ops, const WKN6_NET_BUFFER *nb,
    WKN6_RX_PACKET *packet, int copy)
{
    WKN6_PTR mdl, next;
    const WKN6_U8 *data;
    WKN6_U32 offset, bytes, take, remaining = nb->DataLength;
    WKN6_U8 *out = packet->CopyBuffer;
    WKN6_NET_BUFFER checked;

#if WKN6_ALLOCATION_ALIGNMENT == 16
    if (nb->DataLengthHigh) return 0;
#endif
    if (!remaining || !WkN6NetBufferWindow(&checked, ops, nb->MdlChain, nb->DataOffset, remaining) ||
        nb->CurrentMdl != checked.CurrentMdl || nb->CurrentMdlOffset != checked.CurrentMdlOffset)
        return 0;
    mdl = checked.CurrentMdl;
    offset = checked.CurrentMdlOffset;
    if (!ops->Describe(ops->Context, mdl, &next, &data, &bytes)) return 0;
    if (!copy && remaining <= bytes - offset && ops->Partial && data)
        return ops->Partial(ops->Context, mdl, offset, remaining);
    if (!out || packet->CopyCapacity < remaining || !ops->Make) return 0;
    while (remaining) {
        if (!data && bytes > offset) return 0;
        take = bytes - offset;
        if (take > remaining) take = remaining;
        if (take) copyBytes(out, data + offset, take);
        out += take;
        remaining -= take;
        offset = 0;
        if (remaining && (!next || !ops->Describe(ops->Context, next, &next, &data, &bytes)))
            return 0;
    }
    return ops->Make(ops->Context, packet->CopyBuffer, nb->DataLength);
}

static int validBuffers(const WKN6_NET_BUFFER *nb)
{
    const WKN6_NET_BUFFER *slow = nb, *fast = nb;
    while (fast && fast->Next) {
        slow = slow->Next;
        fast = ((const WKN6_NET_BUFFER *)fast->Next)->Next;
        if (slow == fast) return 0;
    }
    return 1;
}

unsigned WkN6TranslateReceive(WKN6_RX_LIST *owner, const WKN6_RX_OPS *ops,
    WKN6_NET_BUFFER_LIST *list, WKN6_U32 flags, int copy, WKN6_U32 frameLimit,
    WKN6_RX_PACKET *packets, unsigned capacity)
{
    const WKN6_NET_BUFFER *nb;
    unsigned count = 0;
    int resources = (flags & WKN6_RECEIVE_RESOURCES) != 0;
    owner->Ops = ops;
    owner->List = list;
    owner->Resources = resources;
    owner->Packets = packets;
    owner->PacketCount = 0;
    owner->References = 1;
    owner->Publishing = 1;
    if (capacity >= 0x7fffffffU) capacity = 0x7ffffffeU;
    if (!validBuffers(list->FirstNetBuffer)) return 0;
    for (nb = list->FirstNetBuffer; nb && count < capacity; nb = nb->Next) {
        WKN6_RX_PACKET *packet = &packets[count];
        WKN6_PTR mdl;
        packet->Live = 0;
        packet->Ops = ops;
        if ((frameLimit && nb->DataLength > frameLimit) || !ops->Mdl->Free) continue;
        mdl = receiveMdl(ops->Mdl, nb, packet, copy || resources);
        if (!mdl) continue;
        packet->Owner = owner;
        packet->Mdl = mdl;
        packet->Length = nb->DataLength;
        packet->Status = resources ? WKN6_STATUS_RESOURCES : WKN6_STATUS_SUCCESS;
        ops->Add(ops->Context, &owner->References, 1);
        packet->Live = 1;
        ++count;
    }
    owner->PacketCount = count;
    return count;
}

static void releaseReceive(WKN6_RX_LIST *owner, WKN6_U32 flags)
{
    if (owner->Ops->Add(owner->Ops->Context, &owner->References, -1) == 0 &&
        !owner->Resources)
        owner->Ops->ReturnList(owner->Ops->Context, owner->List, flags);
}

void WkN6FinishReceive(WKN6_RX_LIST *owner, WKN6_U32 flags)
{
    unsigned i;
    if (!owner->Ops->Claim(owner->Ops->Context, &owner->Publishing)) return;
    if (owner->Resources) {
        for (i = 0; i < owner->PacketCount; ++i)
            WkN6ReturnPacket(&owner->Packets[i], flags);
    }
    releaseReceive(owner, flags);
}

int WkN6ReturnPacket(WKN6_RX_PACKET *packet, WKN6_U32 flags)
{
    WKN6_RX_LIST *owner;
    const WKN6_RX_OPS *ops = packet->Ops;
    const WKN6_MDL_OPS *mdl;
    if (!ops || !ops->Claim(ops->Context, &packet->Live)) return 0;
    owner = packet->Owner;
    mdl = ops->Mdl;
    mdl->Free(mdl->Context, packet->Mdl);
    releaseReceive(owner, flags);
    return 1;
}

/* WDK 7.1 ntddndis.h: expose the legacy Ethernet OIDs and vendor OIDs.
 * Link parameters, moderation and statistics are internal requests. */
static const WKN6_U32 ownOids[] = {
    WKN6_OID_GEN_SUPPORTED_LIST, WKN6_OID_GEN_HARDWARE_STATUS,
    WKN6_OID_GEN_MEDIA_SUPPORTED, WKN6_OID_GEN_MEDIA_IN_USE,
    WKN6_OID_GEN_MAXIMUM_LOOKAHEAD, WKN6_OID_GEN_MAXIMUM_FRAME_SIZE,
    WKN6_OID_GEN_LINK_SPEED, WKN6_OID_GEN_TRANSMIT_BUFFER_SPACE,
    WKN6_OID_GEN_RECEIVE_BUFFER_SPACE, WKN6_OID_GEN_TRANSMIT_BLOCK_SIZE,
    WKN6_OID_GEN_RECEIVE_BLOCK_SIZE, WKN6_OID_GEN_VENDOR_ID,
    WKN6_OID_GEN_VENDOR_DESCRIPTION, WKN6_OID_GEN_CURRENT_PACKET_FILTER,
    WKN6_OID_GEN_CURRENT_LOOKAHEAD, WKN6_OID_GEN_DRIVER_VERSION,
    WKN6_OID_GEN_MAXIMUM_TOTAL_SIZE, WKN6_OID_GEN_MAC_OPTIONS,
    WKN6_OID_GEN_MEDIA_CONNECT_STATUS, WKN6_OID_GEN_VENDOR_DRIVER_VERSION,
    WKN6_OID_GEN_XMIT_OK, WKN6_OID_GEN_RCV_OK, WKN6_OID_GEN_XMIT_ERROR,
    WKN6_OID_GEN_RCV_ERROR, WKN6_OID_GEN_RCV_NO_BUFFER,
    WKN6_OID_802_3_PERMANENT_ADDRESS, WKN6_OID_802_3_CURRENT_ADDRESS,
    WKN6_OID_802_3_MULTICAST_LIST, WKN6_OID_802_3_MAXIMUM_LIST_SIZE,
    WKN6_OID_802_3_RCV_ERROR_ALIGNMENT, WKN6_OID_802_3_XMIT_ONE_COLLISION,
    WKN6_OID_802_3_XMIT_MORE_COLLISIONS
};

static int hasOid(const WKN6_U32 *list, unsigned count, WKN6_U32 oid)
{
    unsigned i;
    for (i = 0; i < count; ++i)
        if (list[i] == oid) return 1;
    return 0;
}

static int legacyOid(WKN6_U32 oid)
{
    return (oid >= 0x00010101U && oid <= 0x00010119U) ||
        oid == 0x00010201U || oid == 0x00010202U ||
        (oid >= 0x00020201U && oid <= 0x00020212U) ||
        (oid >= 0x01010101U && oid <= 0x01010105U) ||
        (oid >= 0x01020101U && oid <= 0x01020103U) ||
        (oid >= 0x01020201U && oid <= 0x01020207U) ||
        (oid >> 24) == 0xffU;
}

static WKN6_STATUS answerQuery(WKN6_OID_QUERY *query, const void *source, WKN6_U32 bytes)
{
    if (query->InformationBufferLength < bytes) {
        query->BytesNeeded = bytes;
        return WKN6_STATUS_BUFFER_TOO_SHORT;
    }
    if (bytes && !query->InformationBuffer) return WKN6_STATUS_INVALID_DATA;
    copyBytes(query->InformationBuffer, source, bytes);
    query->BytesWritten = bytes;
    return WKN6_STATUS_SUCCESS;
}

static WKN6_U32 counterWidth(WKN6_U32 oid)
{
    return oid == WKN6_OID_GEN_XMIT_OK || oid == WKN6_OID_GEN_RCV_OK ||
        oid == WKN6_OID_GEN_RCV_NO_BUFFER ? sizeof(WKN6_U64) : sizeof(WKN6_U32);
}

static int extraOid(const WKN6_OID_ATTRIBUTES *a, unsigned i)
{
    WKN6_U32 oid = a->ImageOids[i];
    return legacyOid(oid) && !hasOid(ownOids, COUNT(ownOids), oid) &&
        !hasOid(a->ImageOids, i, oid);
}

static WKN6_STATUS supportedList(const WKN6_OID_ATTRIBUTES *a, WKN6_OID_QUERY *query)
{
    WKN6_U32 bytes = sizeof(ownOids);
    unsigned i;
    WKN6_U8 *out = query->InformationBuffer;
    for (i = 0; i < a->ImageOidCount; ++i) {
        if (!extraOid(a, i)) continue;
        if (bytes > U32_MAXIMUM - sizeof(WKN6_U32)) return WKN6_STATUS_FAILURE;
        bytes += sizeof(WKN6_U32);
    }
    if (query->InformationBufferLength < bytes) {
        query->BytesNeeded = bytes;
        return WKN6_STATUS_BUFFER_TOO_SHORT;
    }
    if (!out) return WKN6_STATUS_INVALID_DATA;
    copyBytes(out, ownOids, sizeof(ownOids));
    out += sizeof(ownOids);
    for (i = 0; i < a->ImageOidCount; ++i) {
        if (extraOid(a, i)) {
            copyBytes(out, &a->ImageOids[i], sizeof(WKN6_U32));
            out += sizeof(WKN6_U32);
        }
    }
    query->BytesWritten = bytes;
    return WKN6_STATUS_SUCCESS;
}

void WkN6OidValuesInit(WKN6_OID_VALUES *values, const WKN6_OID_ATTRIBUTES *a,
    WKN6_U8 *multicast, WKN6_U32 capacity)
{
    clearBytes(values, sizeof(*values));
    values->Lookahead = a->Lookahead;
    values->Multicast = multicast;
    values->MulticastCapacity = capacity;
}

static void initOid(WKN6_OID_REQUEST *request, WKN6_U32 type, WKN6_U32 oid,
    WKN6_PTR buffer, WKN6_U32 bytes)
{
    clearBytes(request, sizeof(*request));
    request->Header.Type = WKN6_OBJECT_OID_REQUEST;
    WkN6SetOidRequestRevision(request, 0);
    request->RequestType = type;
    request->RequestId = request;
    if (type == WKN6_REQUEST_SET) {
        request->Data.Set.Oid = oid;
        request->Data.Set.InformationBuffer = buffer;
        request->Data.Set.InformationBufferLength = bytes;
    } else {
        request->Data.Query.Oid = oid;
        request->Data.Query.InformationBuffer = buffer;
        request->Data.Query.InformationBufferLength = bytes;
    }
}

static WKN6_STATUS validateSet(const WKN6_OID_ATTRIBUTES *a, const WKN6_OID_VALUES *values,
    WKN6_OID_SET *set)
{
    WKN6_U32 value, bytes = set->InformationBufferLength;

    switch (set->Oid) {
    case WKN6_OID_GEN_CURRENT_PACKET_FILTER:
    case WKN6_OID_GEN_CURRENT_LOOKAHEAD:
        if (bytes != sizeof(value)) {
            set->BytesNeeded = sizeof(value);
            return WKN6_STATUS_INVALID_LENGTH;
        }
        if (!set->InformationBuffer) return WKN6_STATUS_INVALID_DATA;
        copyBytes(&value, set->InformationBuffer, sizeof(value));
        if (set->Oid == WKN6_OID_GEN_CURRENT_PACKET_FILTER && (value & ~a->SupportedFilters))
            return WKN6_STATUS_NOT_SUPPORTED;
        if (set->Oid == WKN6_OID_GEN_CURRENT_LOOKAHEAD && value > a->Lookahead)
            return WKN6_STATUS_INVALID_DATA;
        return WKN6_STATUS_SUCCESS;
    case WKN6_OID_802_3_MULTICAST_LIST:
        if (bytes % WKN6_ETHERNET_ADDRESS) return WKN6_STATUS_INVALID_LENGTH;
        if (bytes / WKN6_ETHERNET_ADDRESS > a->MaxMulticast) return WKN6_STATUS_MULTICAST_FULL;
        if (bytes > values->MulticastCapacity) return WKN6_STATUS_RESOURCES;
        if (bytes && (!set->InformationBuffer || !values->Multicast)) return WKN6_STATUS_INVALID_DATA;
        return WKN6_STATUS_SUCCESS;
    default:
        return WKN6_STATUS_NOT_SUPPORTED;
    }
}

static WKN6_U32 speed100(WKN6_U64 speed)
{
    WKN6_U32 high, low, remainder, part, result;

    if (speed >= (WKN6_U64)U32_MAXIMUM * 100U) return U32_MAXIMUM;
    /* Divide in base 65536 so the freestanding x86 build needs no
     * compiler library for 64-bit division. */
    high = (WKN6_U32)(speed >> 32);
    low = (WKN6_U32)speed;
    part = (high << 16) | (low >> 16);
    result = part / 100U;
    remainder = part % 100U;
    return (result << 16) | (((remainder << 16) | (low & 0xffffU)) / 100U);
}

int WkN6OidAnswer(const WKN6_OID_ATTRIBUTES *a, const WKN6_LINK *link,
    const WKN6_OID_VALUES *values, enum WKN6_STATE state, WKN6_OID_REQUEST *request,
    WKN6_OID_TRANSACTION *tx, WKN6_STATUS *status)
{
    WKN6_U32 value = 0, oid, length;
    WKN6_U16 driverVersion = 0x0500U;
    WKN6_U8 vendor[4];
    WKN6_OID_QUERY *query = &request->Data.Query;
    WKN6_OID_SET *set = &request->Data.Set;
    const char *description;
    WKN6_U64 speed;

    *status = WKN6_STATUS_NOT_SUPPORTED;
    tx->CounterOid = 0;
    if (request->RequestType == WKN6_REQUEST_METHOD) {
        request->Data.Method.BytesWritten = request->Data.Method.BytesRead =
            request->Data.Method.BytesNeeded = 0;
        return 0;
    }
    if (request->RequestType == WKN6_REQUEST_SET) {
        set->BytesRead = set->BytesNeeded = 0;
        if (request->PortNumber) return 0;
        oid = set->Oid;
        if (hasOid(ownOids, COUNT(ownOids), oid)) {
            *status = validateSet(a, values, set);
            if (*status != WKN6_STATUS_SUCCESS) return 0;
        } else if (!legacyOid(oid) || !hasOid(a->ImageOids, a->ImageOidCount, oid)) {
            return 0;
        }
        if (set->InformationBufferLength && !set->InformationBuffer) {
            *status = WKN6_STATUS_INVALID_DATA;
            return 0;
        }
        initOid(&tx->ImageRequest, WKN6_REQUEST_SET, oid,
            set->InformationBuffer, set->InformationBufferLength);
        *status = WKN6_STATUS_PENDING;
        return 1;
    }
    if (request->RequestType != WKN6_REQUEST_QUERY && request->RequestType != WKN6_REQUEST_QUERY_STATS)
        return 0;
    query->BytesWritten = query->BytesNeeded = 0;
    if (request->PortNumber) return 0;
    oid = query->Oid;
    switch (oid) {
    case WKN6_OID_GEN_SUPPORTED_LIST:
        *status = supportedList(a, query);
        return 0;
    case WKN6_OID_GEN_HARDWARE_STATUS:
        value = state == WKN6_RUNNING ? 0 : 4;
        break;
    case WKN6_OID_GEN_MEDIA_SUPPORTED:
    case WKN6_OID_GEN_MEDIA_IN_USE:
        value = a->Medium;
        break;
    case WKN6_OID_GEN_MAXIMUM_LOOKAHEAD:
        value = a->Lookahead;
        break;
    case WKN6_OID_GEN_CURRENT_LOOKAHEAD:
        value = values->Lookahead;
        break;
    case WKN6_OID_GEN_MAXIMUM_FRAME_SIZE:
        value = a->Mtu;
        break;
    case WKN6_OID_GEN_MAXIMUM_TOTAL_SIZE:
    case WKN6_OID_GEN_TRANSMIT_BLOCK_SIZE:
    case WKN6_OID_GEN_RECEIVE_BLOCK_SIZE:
        value = a->Mtu > U32_MAXIMUM - WKN6_ETHERNET_HEADER ?
            U32_MAXIMUM : a->Mtu + WKN6_ETHERNET_HEADER;
        break;
    case WKN6_OID_GEN_TRANSMIT_BUFFER_SPACE:
        value = a->TxSpace;
        break;
    case WKN6_OID_GEN_RECEIVE_BUFFER_SPACE:
        value = a->RxSpace;
        break;
    case WKN6_OID_GEN_LINK_SPEED:
        speed = link->XmitSpeed == WKN6_LINK_SPEED_UNKNOWN ? a->MaxXmitSpeed : link->XmitSpeed;
        value = speed == WKN6_LINK_SPEED_UNKNOWN ? 0 : speed100(speed);
        break;
    case WKN6_OID_GEN_VENDOR_ID:
        copyBytes(vendor, a->Permanent, 3);
        vendor[3] = 0;
        *status = answerQuery(query, vendor, sizeof(vendor));
        return 0;
    case WKN6_OID_GEN_VENDOR_DESCRIPTION:
        description = a->Description ? a->Description : "";
        length = 1;
        while (*description++) ++length;
        *status = answerQuery(query, a->Description ? a->Description : "", length);
        return 0;
    case WKN6_OID_GEN_VENDOR_DRIVER_VERSION:
        value = a->DriverVersion;
        break;
    case WKN6_OID_GEN_DRIVER_VERSION:
        *status = answerQuery(query, &driverVersion, sizeof(driverVersion));
        return 0;
    case WKN6_OID_GEN_MAC_OPTIONS:
        /* VLAN, priority and MAC address overwrite are not exposed. */
        value = a->MacOptions & 0x0000013fU;
        break;
    case WKN6_OID_GEN_MEDIA_CONNECT_STATUS:
        value = link->MediaStatus;
        break;
    case WKN6_OID_GEN_CURRENT_PACKET_FILTER:
        value = values->Filter;
        break;
    case WKN6_OID_802_3_PERMANENT_ADDRESS:
    case WKN6_OID_802_3_CURRENT_ADDRESS:
        *status = answerQuery(query, oid == WKN6_OID_802_3_PERMANENT_ADDRESS ?
            a->Permanent : a->Current, WKN6_ETHERNET_ADDRESS);
        return 0;
    case WKN6_OID_802_3_MAXIMUM_LIST_SIZE:
        value = a->MaxMulticast;
        break;
    case WKN6_OID_802_3_MULTICAST_LIST:
        *status = answerQuery(query, values->Multicast, values->MulticastBytes);
        return 0;
    case WKN6_OID_802_3_RCV_ERROR_ALIGNMENT:
    case WKN6_OID_802_3_XMIT_ONE_COLLISION:
    case WKN6_OID_802_3_XMIT_MORE_COLLISIONS:
        break;
    case WKN6_OID_GEN_XMIT_OK:
    case WKN6_OID_GEN_RCV_OK:
    case WKN6_OID_GEN_XMIT_ERROR:
    case WKN6_OID_GEN_RCV_ERROR:
    case WKN6_OID_GEN_RCV_NO_BUFFER:
        if (query->InformationBufferLength < sizeof(value) || !query->InformationBuffer) {
            *status = answerQuery(query, &value, sizeof(value));
            if (*status == WKN6_STATUS_BUFFER_TOO_SHORT) query->BytesNeeded = counterWidth(oid);
            return 0;
        }
        clearBytes(&tx->Statistics, sizeof(tx->Statistics));
        tx->Statistics.Header.Type = WKN6_OBJECT_DEFAULT;
        tx->Statistics.Header.Revision = 1;
        tx->Statistics.Header.Size = WKN6_SIZE_STATISTICS_1;
        tx->CounterOid = oid;
        initOid(&tx->ImageRequest, WKN6_REQUEST_QUERY_STATS, WKN6_OID_GEN_STATISTICS,
            &tx->Statistics, WKN6_SIZE_STATISTICS_1);
        *status = WKN6_STATUS_PENDING;
        return 1;
    default:
        if (!legacyOid(oid) || !hasOid(a->ImageOids, a->ImageOidCount, oid)) return 0;
        if (query->InformationBufferLength && !query->InformationBuffer) {
            *status = WKN6_STATUS_INVALID_DATA;
            return 0;
        }
        initOid(&tx->ImageRequest, request->RequestType, oid,
            query->InformationBuffer, query->InformationBufferLength);
        *status = WKN6_STATUS_PENDING;
        return 1;
    }
    *status = answerQuery(query, &value, sizeof(value));
    return 0;
}

static WKN6_U64 counterValue(const WKN6_STATISTICS_INFO *s, WKN6_U32 oid)
{
    WKN6_U32 flags = s->SupportedStatistics;
    WKN6_U64 value = 0;
    switch (oid) {
    case WKN6_OID_GEN_XMIT_OK:
        if (flags & WKN6_STATS_OUT_UNICAST_PACKETS) value += s->OutUnicastPackets;
        if (flags & WKN6_STATS_OUT_MULTICAST_PACKETS) value += s->OutMulticastPackets;
        if (flags & WKN6_STATS_OUT_BROADCAST_PACKETS) value += s->OutBroadcastPackets;
        return value;
    case WKN6_OID_GEN_RCV_OK:
        if (flags & WKN6_STATS_IN_UNICAST_PACKETS) value += s->InUnicastPackets;
        if (flags & WKN6_STATS_IN_MULTICAST_PACKETS) value += s->InMulticastPackets;
        if (flags & WKN6_STATS_IN_BROADCAST_PACKETS) value += s->InBroadcastPackets;
        return value;
    case WKN6_OID_GEN_XMIT_ERROR:
        if (flags & WKN6_STATS_OUT_ERRORS) return s->OutErrors;
        break;
    case WKN6_OID_GEN_RCV_ERROR:
        if (flags & WKN6_STATS_IN_ERRORS) return s->InErrors;
        break;
    case WKN6_OID_GEN_RCV_NO_BUFFER:
        /* The receive-discard total includes receive errors. */
        return s->InDiscards - s->InErrors;
    }
    return 0;
}

WKN6_STATUS WkN6OidFinish(WKN6_OID_VALUES *values, WKN6_OID_REQUEST *request,
    const WKN6_OID_TRANSACTION *tx, WKN6_STATUS status)
{
    WKN6_OID_QUERY *query = &request->Data.Query;
    const WKN6_OID_QUERY *imageQuery = &tx->ImageRequest.Data.Query;
    const WKN6_OID_SET *imageSet = &tx->ImageRequest.Data.Set;
    WKN6_U64 value = 0;
    WKN6_U32 width, low;

    if (status == WKN6_STATUS_PENDING) return status;
    if (request->RequestType == WKN6_REQUEST_SET) {
        WKN6_OID_SET *set = &request->Data.Set;
        if (imageSet->BytesRead > set->InformationBufferLength) return WKN6_STATUS_INVALID_DATA;
        set->BytesRead = imageSet->BytesRead;
        set->BytesNeeded = imageSet->BytesNeeded;
        if (status != WKN6_STATUS_SUCCESS) return status;
        switch (set->Oid) {
        case WKN6_OID_GEN_CURRENT_PACKET_FILTER:
            copyBytes(&values->Filter, set->InformationBuffer, sizeof(values->Filter));
            break;
        case WKN6_OID_GEN_CURRENT_LOOKAHEAD:
            copyBytes(&values->Lookahead, set->InformationBuffer, sizeof(values->Lookahead));
            break;
        case WKN6_OID_802_3_MULTICAST_LIST:
            copyBytes(values->Multicast, set->InformationBuffer, set->InformationBufferLength);
            values->MulticastBytes = set->InformationBufferLength;
            break;
        }
        return status;
    }
    if (!tx->CounterOid) {
        if (imageQuery->BytesWritten > query->InformationBufferLength) return WKN6_STATUS_INVALID_DATA;
        query->BytesWritten = imageQuery->BytesWritten;
        query->BytesNeeded = imageQuery->BytesNeeded;
        return status;
    }
    width = counterWidth(tx->CounterOid);
    if (status == WKN6_STATUS_SUCCESS) {
        if (imageQuery->BytesWritten != WKN6_SIZE_STATISTICS_1 ||
            !headerIs(&tx->Statistics.Header, WKN6_OBJECT_DEFAULT, 1, WKN6_SIZE_STATISTICS_1) ||
            tx->Statistics.Header.Size > imageQuery->BytesWritten)
            return WKN6_STATUS_INVALID_DATA;
        value = counterValue(&tx->Statistics, tx->CounterOid);
    } else if (status != WKN6_STATUS_NOT_SUPPORTED || tx->CounterOid == WKN6_OID_GEN_RCV_NO_BUFFER) {
        if (imageQuery->BytesNeeded) query->BytesNeeded = width;
        return status;
    }
    if (width == sizeof(value)) {
        if (query->InformationBufferLength >= width)
            return answerQuery(query, &value, width);
        if (query->InformationBufferLength < sizeof(low)) {
            query->BytesNeeded = width;
            return WKN6_STATUS_BUFFER_TOO_SHORT;
        }
        query->BytesNeeded = 0;
    }
    low = (WKN6_U32)value;
    return answerQuery(query, &low, sizeof(low));
}

int WkN6ReplayNext(WKN6_REPLAY *replay, const WKN6_OID_ATTRIBUTES *a,
    const WKN6_OID_VALUES *values, const WKN6_LINK *link, int first, WKN6_OID_REQUEST *request)
{
    unsigned step;
    while (replay->Step < 5) {
        step = replay->Step++;
        switch (step) {
        case 0:
            replay->Filter = first ? 0 : values->Filter;
            initOid(request, WKN6_REQUEST_SET, WKN6_OID_GEN_CURRENT_PACKET_FILTER,
                &replay->Filter, sizeof(replay->Filter));
            return 1;
        case 1:
            initOid(request, WKN6_REQUEST_SET, WKN6_OID_802_3_MULTICAST_LIST,
                first ? 0 : values->Multicast, first ? 0 : values->MulticastBytes);
            return 1;
        case 2:
            if (first) break;
            replay->Lookahead = values->Lookahead;
            initOid(request, WKN6_REQUEST_SET, WKN6_OID_GEN_CURRENT_LOOKAHEAD,
                &replay->Lookahead, sizeof(replay->Lookahead));
            return 1;
        case 3:
            if (!first || !hasOid(a->ImageOids, a->ImageOidCount, WKN6_OID_GEN_LINK_PARAMETERS)) break;
            clearBytes(&replay->Link, sizeof(replay->Link));
            replay->Link.Header.Type = WKN6_OBJECT_DEFAULT;
            replay->Link.Header.Revision = 1;
            replay->Link.Header.Size = WKN6_SIZE_LINK_PARAMETERS_1;
            replay->Link.MediaDuplexState = link->Duplex;
            replay->Link.XmitLinkSpeed = link->XmitSpeed;
            replay->Link.RcvLinkSpeed = link->RcvSpeed;
            replay->Link.PauseFunctions = link->PauseFunctions;
            replay->Link.AutoNegotiationFlags = link->AutoNegotiationFlags;
            initOid(request, WKN6_REQUEST_SET, WKN6_OID_GEN_LINK_PARAMETERS,
                &replay->Link, WKN6_SIZE_LINK_PARAMETERS_1);
            return 1;
        case 4:
            if (!first || !hasOid(a->ImageOids, a->ImageOidCount, WKN6_OID_GEN_INTERRUPT_MODERATION)) break;
            clearBytes(&replay->Moderation, sizeof(replay->Moderation));
            replay->Moderation.Header.Type = WKN6_OBJECT_DEFAULT;
            replay->Moderation.Header.Revision = 1;
            replay->Moderation.Header.Size = WKN6_SIZE_INTERRUPT_MODERATION_1;
            replay->Moderation.InterruptModeration = WKN6_INTERRUPT_MODERATION_DISABLED;
            initOid(request, WKN6_REQUEST_SET, WKN6_OID_GEN_INTERRUPT_MODERATION,
                &replay->Moderation, WKN6_SIZE_INTERRUPT_MODERATION_1);
            return 1;
        }
    }
    return 0;
}

int WkN6LinkInit(WKN6_LINK *link, const WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES *a)
{
    unsigned revision = a->Header.Revision;
    if ((revision != 1 && revision != 2) ||
        !headerIs(&a->Header, WKN6_OBJECT_ADAPTER_GENERAL, revision,
            revision == 1 ? WKN6_SIZE_GENERAL_1 : WKN6_SIZE_GENERAL_2) ||
        a->MediaType != WKN6_MEDIUM_802_3 || a->MacAddressLength != WKN6_ETHERNET_ADDRESS ||
        a->MediaConnectState > WKN6_MEDIA_DISCONNECTED)
        return 0;
    clearBytes(link, sizeof(*link));
    link->Connect = a->MediaConnectState;
    link->MediaStatus = link->Connect == WKN6_MEDIA_CONNECTED ? 0 : 1;
    link->Duplex = a->MediaDuplexState;
    link->XmitSpeed = a->XmitLinkSpeed;
    link->RcvSpeed = a->RcvLinkSpeed;
    link->PauseFunctions = a->SupportedPauseFunctions;
    link->AutoNegotiationFlags = a->AutoNegotiationFlags;
    return 1;
}

typedef struct WKN6_OPER_STATE {
    WKN6_OBJECT_HEADER Header;
    WKN6_U32 OperationalStatus;
    WKN6_U32 OperationalStatusFlags;
} WKN6_OPER_STATE;

WKN6_STATUS_RESULT WkN6MapStatus(WKN6_LINK *link, const WKN6_STATUS_INDICATION *ind)
{
    WKN6_STATUS_RESULT result = { WKN6_STATUS_DROP, WKN6_STATUS_INVALID_DATA, 0, 0 };
    WKN6_LINK_STATE state;
    WKN6_OPER_STATE oper;
    WKN6_U32 speed, low, high;
    WKN6_U64 oldSpeed = link->XmitSpeed;

    if (!ind || !headerIs(&ind->Header, WKN6_OBJECT_STATUS_INDICATION,
        1, WKN6_SIZE_STATUS_INDICATION_1)) return result;
    result.Code = ind->StatusCode;
    if (ind->DestinationHandle || ind->PortNumber) return result;
    switch (ind->StatusCode) {
    case WKN6_STATUS_LINK_STATE:
        if (!ind->StatusBuffer || ind->StatusBufferSize < WKN6_SIZE_LINK_STATE_1) return result;
        copyBytes(&state, ind->StatusBuffer, WKN6_SIZE_LINK_STATE_1);
        if (!headerIs(&state.Header, WKN6_OBJECT_DEFAULT, 1, WKN6_SIZE_LINK_STATE_1) ||
            state.Header.Size > ind->StatusBufferSize ||
            state.MediaConnectState > WKN6_MEDIA_DISCONNECTED) return result;
        link->Duplex = state.MediaDuplexState;
        link->XmitSpeed = state.XmitLinkSpeed;
        link->RcvSpeed = state.RcvLinkSpeed;
        link->PauseFunctions = state.PauseFunctions;
        link->AutoNegotiationFlags = state.AutoNegotiationFlags;
        if (state.MediaConnectState != WKN6_MEDIA_UNKNOWN && state.MediaConnectState != link->Connect) {
            link->Connect = state.MediaConnectState;
            link->MediaStatus = link->Connect == WKN6_MEDIA_CONNECTED ? 0 : 1;
            result.Code = link->MediaStatus ? WKN6_STATUS_MEDIA_DISCONNECT : WKN6_STATUS_MEDIA_CONNECT;
            break;
        }
        if (link->XmitSpeed != WKN6_LINK_SPEED_UNKNOWN && link->XmitSpeed != oldSpeed &&
            (oldSpeed == WKN6_LINK_SPEED_UNKNOWN || speed100(oldSpeed) != speed100(link->XmitSpeed))) {
            result.Code = WKN6_STATUS_LINK_SPEED_CHANGE;
            result.Speed100 = speed100(link->XmitSpeed);
            break;
        }
        result.Action = WKN6_STATUS_RECORD;
        return result;
    case WKN6_STATUS_LINK_SPEED_CHANGE:
        /* The legacy DWORD indication has no NDIS 6 payload form. */
        if (!ind->StatusBuffer || ind->StatusBufferSize != sizeof(speed)) return result;
        copyBytes(&speed, ind->StatusBuffer, sizeof(speed));
        /* Multiply the two 16-bit halves without a compiler runtime. */
        low = (speed & 0xffffU) * 100U;
        high = (speed >> 16) * 100U + (low >> 16);
        link->XmitSpeed = link->RcvSpeed = ((WKN6_U64)(high >> 16) << 32) |
            ((high & 0xffffU) << 16) | (low & 0xffffU);
        if (link->XmitSpeed != oldSpeed) {
            result.Speed100 = speed;
            break;
        }
        result.Action = WKN6_STATUS_RECORD;
        return result;
    case WKN6_STATUS_OPER_STATUS:
        if (!ind->StatusBuffer || ind->StatusBufferSize < sizeof(oper)) return result;
        copyBytes(&oper, ind->StatusBuffer, sizeof(oper));
        if (!headerIs(&oper.Header, WKN6_OBJECT_DEFAULT, 1, sizeof(oper)) ||
            oper.Header.Size > ind->StatusBufferSize) return result;
        link->OperStatus = oper.OperationalStatus;
        link->OperStatusFlags = oper.OperationalStatusFlags;
        result.Action = WKN6_STATUS_RECORD;
        return result;
    case WKN6_STATUS_PACKET_FILTER:
        if (!ind->StatusBuffer || ind->StatusBufferSize != sizeof(link->IndicatedFilter)) return result;
        copyBytes(&link->IndicatedFilter, ind->StatusBuffer, sizeof(link->IndicatedFilter));
        result.Action = WKN6_STATUS_RECORD;
        return result;
    case WKN6_STATUS_RESET_START:
    case WKN6_STATUS_RESET_END:
        result.Action = WKN6_STATUS_RECORD;
        return result;
    default:
        return result;
    }
    result.Action = WKN6_STATUS_PASS;
    result.Complete = 1;
    return result;
}
