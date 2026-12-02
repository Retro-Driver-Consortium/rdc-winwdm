/* What both NT translators share beside wkntr.c (wkntrnt.h).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkntrnt.h"

/* NT 3.1 exports ObDereferenceObject; NT 3.50 and later have the fastcall
 * ObfDereferenceObject, which the 2000 DDK's macro names (RLTKLAN 1.1's
 * NT 3.1 and NT 3.50 to 4.0 import lists, record 0030, section 2). */
#if defined(WKT_NT31)
#undef ObDereferenceObject
NTKERNELAPI VOID NTAPI ObDereferenceObject(PVOID object);
#endif

#if defined(WKT_NT31)
void WktNtAcquireLock(WKN_SPIN_LOCK *lock)
{
    KIRQL oldIrql;
    /* Publish the saved IRQL only after acquiring ownership: a contender
     * must not overwrite the current owner's saved IRQL while spinning. */
    KeAcquireSpinLock((PKSPIN_LOCK)&lock->SpinLock, &oldIrql);
    lock->OldIrql = oldIrql;
}

void WktNtReleaseLock(WKN_SPIN_LOCK *lock)
{
    KeReleaseSpinLock((PKSPIN_LOCK)&lock->SpinLock, lock->OldIrql);
}
#endif

void WktNtLock(void *context) { WktNtAcquireLock(&((WKT_NT *)context)->Lock); }
void WktNtUnlock(void *context) { WktNtReleaseLock(&((WKT_NT *)context)->Lock); }

/* \Device\WkNdis, made by the host when its first miniport registers: its
 * extension starts with the anchor (wkndisif.h). The file object is kept
 * referenced while the instance holds the host. */
const WKN_HOST_INTERFACE *WktNtFindHost(void *context)
{
    static const WCHAR path[] = L"\\Device\\WkNdis";
    WKT_NT *n = context;
    UNICODE_STRING name;
    PFILE_OBJECT file;
    PDEVICE_OBJECT device;
    const WKN_ANCHOR *anchor;
    name.Buffer = (PWSTR)path;
    name.Length = sizeof(path) - sizeof(WCHAR);
    name.MaximumLength = sizeof(path);
    if (!NT_SUCCESS(IoGetDeviceObjectPointer(&name, FILE_READ_DATA, &file, &device))) return NULL;
    anchor = device->DeviceExtension;
    if (!anchor || anchor->Signature != WKN_SIGNATURE || anchor->Version != WKN_VERSION || !anchor->Table) {
        DbgPrint("wkndis: \\Device\\WkNdis is not the host of interface version %lu\n", WKN_VERSION);
        ObDereferenceObject(file);
        return NULL;
    }
    n->HostFile = file;
    return anchor->Table;
}

void WktNtReleaseHost(void *context)
{
    WKT_NT *n = context;
    if (n->HostFile) {
        ObDereferenceObject(n->HostFile);
        n->HostFile = NULL;
    }
}

void WktNtSleep(void *context, unsigned ms)
{
    LARGE_INTEGER interval;
    (void)context;
    /* A 32-bit product, then negated as 64 bits: MSVC calls no helper. */
    interval.QuadPart = -(LONGLONG)(ULONG)(ms * 10000UL);
    KeDelayExecutionThread(KernelMode, FALSE, &interval);
}

static void readNumber(WKT_HANDLE configuration, const WCHAR *keyword, USHORT bytes, int *found, ULONG *value)
{
    WKN_USTRING name;
    WKT_CONFIG_PARAMETER *p = NULL;
    WKT_STATUS status;
    name.Buffer = (WKN_PTR)keyword;
    name.Length = (WKN_U16)(bytes - sizeof(WCHAR));
    name.MaximumLength = (WKN_U16)bytes;
    NdisReadConfiguration(&status, &p, configuration, &name, 0);    /* NdisParameterInteger */
    *found = status == WKN_SUCCESS && p && (p->ParameterType == 0 || p->ParameterType == 1);
    if (*found) *value = p->ParameterData.IntegerData;
}

void WktNtSettings(WKT_HANDLE wrapperContext, int askVersion, WKT_SETTINGS *settings)
{
    static const WCHAR adapterNumber[] = L"AdapterNumber";
    static const WCHAR waitSeconds[] = L"WaitSeconds";
    static const WCHAR ndisVersion[] = L"NdisVersion";
    WKT_HANDLE configuration = NULL;
    WKT_STATUS status;
    int found;
    ULONG value;
    settings->HasNumber = 0;
    settings->Number = 0;
    settings->WaitSeconds = 30;
    settings->Major = 3;
    settings->Minor = 0;
    NdisOpenConfiguration(&status, &configuration, wrapperContext);
    if (status != WKN_SUCCESS) return;
    readNumber(configuration, adapterNumber, sizeof(adapterNumber), &found, &value);
    if (found) { settings->HasNumber = 1; settings->Number = (unsigned)value; }
    readNumber(configuration, waitSeconds, sizeof(waitSeconds), &found, &value);
    if (found && value <= 3600) settings->WaitSeconds = (unsigned)value;
    if (askVersion) {
        /* The system's NDIS version as major in the high and minor in the
         * low 16 bits; where it is not answered the system is taken as
         * NDIS 3.0, the version of every NT before 4.0. */
        readNumber(configuration, ndisVersion, sizeof(ndisVersion), &found, &value);
        if (found && (value >> 16) >= 3) {
            settings->Major = (unsigned)(value >> 16);
            settings->Minor = (unsigned)(value & 0xFFFF);
        }
    }
    NdisCloseConfiguration(configuration);
}

/* An NDIS buffer is the NT MDL: its next at offset 0. */
static WKT_BUFFER nextBuffer(WKT_BUFFER b) { return *(WKT_BUFFER *)b; }

WKT_STATUS WktNtSendPacket(WKT_NT *n, WKN_PACKET *packet, void *binding)
{
    WKN_PIECE pieces[WKT_PIECES];
    unsigned count = 0, total = 0;
    WKT_BUFFER b;
    for (b = packet->Private.Head; b; b = nextBuffer(b)) {
        WKN_PTR address;
        unsigned length;
        NdisQueryBuffer(b, &address, &length);
        if (!length) continue;
        total += length;
        if (count < WKT_PIECES) {
            pieces[count].Data = address;
            pieces[count].Length = length;
        }
        ++count;
    }
    if (count > WKT_PIECES) {
        /* Gathered and given under the gather lock, held until the host
         * has copied the frame (before Send returns), so that two senders
         * (the MAC takes sends from several protocols at once) never share
         * the gather buffer. The host never calls the translator from
         * within Send. */
        WKN_PIECE whole;
        WKT_STATUS s;
        unsigned at = 0;
        if (total > WKT_ETH_FRAME_MAX) return WKN_FAILURE;
        WktNtAcquireLock(&n->GatherLock);
        for (b = packet->Private.Head; b; b = nextBuffer(b)) {
            WKN_PTR address;
            unsigned length, i;
            NdisQueryBuffer(b, &address, &length);
            for (i = 0; i < length; ++i) n->Gather[at + i] = ((const UCHAR *)address)[i];
            at += length;
        }
        whole.Data = n->Gather;
        whole.Length = at;
        s = WkTrSend(&n->Core, &whole, 1, binding);
        WktNtReleaseLock(&n->GatherLock);
        return s;
    }
    return WkTrSend(&n->Core, pieces, count, binding);
}

WKT_STATUS WktNtTransfer(WKT_NT *n, WKN_PACKET *packet, unsigned offset, unsigned bytes, unsigned *transferred)
{
    WKT_BUFFER b;
    unsigned done = 0;
    for (b = packet->Private.Head; b && done < bytes; b = nextBuffer(b)) {
        WKN_PTR address;
        unsigned length, got;
        NdisQueryBuffer(b, &address, &length);
        if (length > bytes - done) length = bytes - done;
        got = WkTrTransfer(&n->Core, offset + done, address, length);
        done += got;
        if (got < length) break;
    }
    *transferred = done;
    return WKN_SUCCESS;
}

PVOID WktNtAllocate(ULONG length)
{
    WKN_PTR p = NULL;
    /* Anywhere: the highest acceptable address -1. */
    if (NdisAllocateMemory(&p, length, 0, 0xFFFFFFFFUL, -1) != WKN_SUCCESS) return NULL;
    return p;
}

void WktNtFree(PVOID p, ULONG length) { NdisFreeMemory(p, length, 0); }
