/* WKNDIS31.SYS for NT 3.1: the translator that presents each adapter
 * WKNDIS.SYS hosts to NT 3.1's NDIS, which takes only full MAC drivers, as
 * an NDIS 3.0 MAC (design record 0030, section 3.7; question 213). One
 * adapter of the MAC per instance, by NdisRegisterAdapter; the protocols'
 * opens kept with NDIS's Ethernet filter library. Sends, requests, transfers
 * and resets are answered before their handlers return (questions 274, 275
 * and 279); received frames are indicated from the MAC's own NDIS timer
 * (question 276). The shared part is wkntr.c.
 *
 * NT 3.1 runs a driver's later entry points in contexts where its image may
 * not be mapped (RLTKLAN 1.1, record 0030, section 2): DriverEntry copies
 * the image into nonpaged memory, applies its relocations to the copy and
 * runs everything from the copy (question 280; wknimage.c).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define WKT_NT31
#include "wkntrnt.h"
#include "wknimage.h"

#define WKT_UNSUPPORTED_MEDIA    0xC0010019UL   /* NDIS_STATUS_UNSUPPORTED_MEDIA, ndis.h */
#define WKT_CLOSING_INDICATING   0xC001000EUL   /* NDIS_STATUS_CLOSING_INDICATING, ndis.h */

struct ADAPTER;

/* A protocol's open of the adapter. */
typedef struct OPEN {
    struct OPEN *Next;
    struct ADAPTER *Adapter;
    WKT_HANDLE BindingContext;           /* NDIS's, for NdisCompleteCloseAdapter */
    WKT_HANDLE FilterHandle;
    /* this open's own settings, which its queries answer; the adapter is
     * given their union by the filter library (filterChange, addressChange) */
    WKN_U32 Filter, MulticastLength;
    WKN_U8 Multicast[WKT_MULTICAST_MAX * 6];
} OPEN;

typedef struct ADAPTER {
    WKT_NT Nt;
    WKT_HANDLE NdisAdapter;
    WKN_PTR Filter;
    /* The filter library's lock: held around its calls but its receive
     * indication, and held by it when it calls the actions below. */
    WKN_SPIN_LOCK FilterLock;
    WKN_NDIS_TIMER Timer;
    OPEN *Opens;
} ADAPTER;

static WKT_HANDLE wrapper;
static WKT_HANDLE macHandle;
static int lastId;
static int retired;                      /* an adapter retired: its timer may name the copy's code */

static void zero(void *p, ULONG n) { UCHAR *b = p; while (n--) *b++ = 0; }

/* ------------------------------------------------------------ WKT_SYS */

static void kick(void *context) { NdisSetTimer(&((ADAPTER *)context)->Timer, 0); }

static void indicate(void *context, const unsigned char *frame, unsigned length)
{
    ADAPTER *a = context;
    UCHAR *f = (UCHAR *)frame;
    /* The whole frame as the look-ahead, so that no transfer is needed;
     * the filter's lock not held, as its actions may take it. */
    EthFilterIndicateReceive(a->Filter, a, (char *)f, f, WKT_ETH_HEADER, f + WKT_ETH_HEADER,
        length - WKT_ETH_HEADER, length - WKT_ETH_HEADER);
}

static void indicateComplete(void *context) { EthFilterIndicateReceiveComplete(((ADAPTER *)context)->Filter); }

/* A MAC tells its opens of a status through each open's protocol, by a
 * macro over NT 3.1's open block; the statuses NDIS 3.0 takes (the reset's
 * start and end) are not given, since the MAC's resets end before they
 * are answered (question 279). */
static void status(void *context, unsigned long s) { (void)context; (void)s; }
static void resetDone(void *context, unsigned long s) { (void)context; (void)s; }
/* A MAC's refused send is the protocol's to retry: no notice of room. */
static void resources(void *context) { (void)context; }

static VOID WKT_API drainTimer(PVOID s1, PVOID context, PVOID s2, PVOID s3)
{
    (void)s1; (void)s2; (void)s3;
    WkTrDrain(&((ADAPTER *)context)->Nt.Core);
}

/* ------------------------------------------------------------ the filter library's actions (lock held) */

static WKT_STATUS WKT_API filterChange(unsigned oldFilters, unsigned newFilters, WKT_HANDLE binding,
    WKT_REQUEST *request, WKN_U8 set)
{
    OPEN *o = binding;
    WKN_U8 value[4];
    unsigned long read, needed;
    (void)oldFilters; (void)request; (void)set;
    value[0] = (WKN_U8)newFilters; value[1] = (WKN_U8)(newFilters >> 8);
    value[2] = (WKN_U8)(newFilters >> 16); value[3] = (WKN_U8)(newFilters >> 24);
    return WkTrSet(&o->Adapter->Nt.Core, WKT_OID_GEN_CURRENT_PACKET_FILTER, value, 4, &read, &needed);
}

static WKT_STATUS WKT_API addressChange(unsigned oldCount, char (*oldAddresses)[6], unsigned newCount,
    char (*newAddresses)[6], WKT_HANDLE binding, WKT_REQUEST *request, WKN_U8 set)
{
    OPEN *o = binding;
    unsigned long read, needed;
    (void)oldCount; (void)oldAddresses; (void)request; (void)set;
    return WkTrSet(&o->Adapter->Nt.Core, WKT_OID_802_3_MULTICAST_LIST, newAddresses, newCount * 6, &read, &needed);
}

/* An open whose close waited for an indication in progress. The filter
 * library calls it with the lock held; the protocol is told with it
 * released, since the protocol may call the MAC again from there. */
static void WKT_API closeAction(WKT_HANDLE binding)
{
    OPEN *o = binding;
    ADAPTER *a = o->Adapter;
    WktNtReleaseLock(&a->FilterLock);
    NdisCompleteCloseAdapter(o->BindingContext, WKN_SUCCESS);
    WktNtFree(o, sizeof(*o));
    WktNtAcquireLock(&a->FilterLock);
}

/* ------------------------------------------------------------ the MAC's handlers */

static WKT_STATUS WKT_API openAdapter(WKT_STATUS *openError, WKT_HANDLE *macBinding, unsigned *selected, int *media,
    unsigned count, WKT_HANDLE bindingContext, WKT_HANDLE macAdapterContext, unsigned options, PVOID addressing)
{
    ADAPTER *a = macAdapterContext;
    OPEN *o;
    unsigned i;
    (void)options; (void)addressing;
    *openError = WKN_SUCCESS;
    for (i = 0; i < count; ++i) if (media[i] == 0) break;          /* NdisMedium802_3 */
    if (i == count) return WKT_UNSUPPORTED_MEDIA;
    o = WktNtAllocate(sizeof(*o));
    if (!o) return WKN_RESOURCES;
    zero(o, sizeof(*o));
    o->Adapter = a;
    o->BindingContext = bindingContext;
    WktNtAcquireLock(&a->FilterLock);
    if (!EthNoteFilterOpenAdapter(a->Filter, o, bindingContext, &o->FilterHandle)) {
        WktNtReleaseLock(&a->FilterLock);
        WktNtFree(o, sizeof(*o));
        return WKN_RESOURCES;
    }
    o->Next = a->Opens;
    a->Opens = o;
    WktNtReleaseLock(&a->FilterLock);
    *selected = i;
    *macBinding = o;
    return WKN_SUCCESS;
}

static WKT_STATUS WKT_API closeAdapter(WKT_HANDLE macBinding)
{
    OPEN *o = macBinding, **link;
    ADAPTER *a = o->Adapter;
    WKT_STATUS s;
    WktNtAcquireLock(&a->FilterLock);
    for (link = &a->Opens; *link && *link != o; link = &(*link)->Next) {}
    if (*link) *link = o->Next;
    s = EthDeleteFilterOpenAdapter(a->Filter, o->FilterHandle, NULL);
    if (s != WKN_SUCCESS && s != WKT_CLOSING_INDICATING) {
        o->Next = a->Opens;
        a->Opens = o;
    } else {
        WkTrCancelBinding(&a->Nt.Core, o);
    }
    WktNtReleaseLock(&a->FilterLock);
    if (s == WKT_CLOSING_INDICATING) return WKN_PENDING;        /* closeAction completes it */
    if (s == WKN_SUCCESS) WktNtFree(o, sizeof(*o));
    return s;
}

static WKT_STATUS WKT_API send(WKT_HANDLE macBinding, WKN_PACKET *packet)
{
    OPEN *o = macBinding, *open;
    ADAPTER *a = o->Adapter;
    WKT_STATUS s = WKN_FAILURE;
    /* Close removes the open under the same lock. A staged send must
     * reach the host before close can mark that open's sends. */
    WktNtAcquireLock(&a->FilterLock);
    for (open = a->Opens; open && open != o; open = open->Next) ;
    if (open) s = WktNtSendPacket(&a->Nt, packet, o);
    WktNtReleaseLock(&a->FilterLock);
    return s;
}

static WKT_STATUS WKT_API transferData(WKT_HANDLE macBinding, WKT_HANDLE receiveContext, unsigned offset, unsigned bytes,
    WKN_PACKET *packet, unsigned *transferred)
{
    (void)receiveContext;
    return WktNtTransfer(&((OPEN *)macBinding)->Adapter->Nt, packet, offset, bytes, transferred);
}

/* The host's reset (record 0030, section 3.4b) asked, the protocol answered
 * at once: the host gives the miniport its addressing settings back itself
 * (question 279). */
static WKT_STATUS WKT_API reset(WKT_HANDLE macBinding)
{
    WkTrReset(&((OPEN *)macBinding)->Adapter->Nt.Core);
    return WKN_SUCCESS;
}

static WKT_STATUS answer(ADAPTER *a, OPEN *o, WKT_REQUEST *r)
{
    unsigned long done = 0, needed = 0, value;
    const WKN_U8 *b = r->InformationBuffer;
    WKT_STATUS s;
    if (r->RequestType != WKT_REQUEST_SET && o &&
            (r->Oid == WKT_OID_GEN_CURRENT_PACKET_FILTER || r->Oid == WKT_OID_802_3_MULTICAST_LIST)) {
        /* the open's own setting */
        unsigned long n;
        WKN_U8 filter[4], *from = filter;
        WktNtAcquireLock(&a->FilterLock);
        if (r->Oid == WKT_OID_GEN_CURRENT_PACKET_FILTER) {
            filter[0] = (WKN_U8)o->Filter; filter[1] = (WKN_U8)(o->Filter >> 8);
            filter[2] = (WKN_U8)(o->Filter >> 16); filter[3] = (WKN_U8)(o->Filter >> 24);
            n = 4;
        } else {
            from = o->Multicast;
            n = o->MulticastLength;
        }
        if (r->InformationBufferLength < n) {
            needed = n;
            s = WKT_INVALID_LENGTH;
        } else {
            unsigned long i;
            for (i = 0; i < n; ++i) ((WKN_U8 *)r->InformationBuffer)[i] = from[i];
            done = n;
            s = WKN_SUCCESS;
        }
        WktNtReleaseLock(&a->FilterLock);
    } else if (r->RequestType != WKT_REQUEST_SET) {
        s = WkTrQuery(&a->Nt.Core, r->Oid, r->InformationBuffer, r->InformationBufferLength, &done, &needed);
    } else if (o && r->Oid == WKT_OID_GEN_CURRENT_PACKET_FILTER) {
        /* Through the filter library, which keeps each open's filter and
         * gives the adapter their union (filterChange). */
        if (r->InformationBufferLength < 4) { needed = 4; s = WKT_INVALID_LENGTH; }
        else {
            value = (unsigned long)b[0] | ((unsigned long)b[1] << 8) | ((unsigned long)b[2] << 16) | ((unsigned long)b[3] << 24);
            if (value & ~0x2FUL) s = WKN_NOT_SUPPORTED;
            else {
                WktNtAcquireLock(&a->FilterLock);
                s = EthFilterAdjust(a->Filter, o->FilterHandle, r, (unsigned)value, TRUE);
                if (s == WKN_SUCCESS) o->Filter = value;
                WktNtReleaseLock(&a->FilterLock);
                done = 4;
            }
        }
    } else if (o && r->Oid == WKT_OID_802_3_MULTICAST_LIST) {
        if (r->InformationBufferLength % 6) { needed = (r->InformationBufferLength / 6 + 1) * 6; s = WKT_INVALID_LENGTH; }
        else if (r->InformationBufferLength > WKT_MULTICAST_MAX * 6) s = WKN_MULTICAST_FULL;
        else {
            WktNtAcquireLock(&a->FilterLock);
            s = EthChangeFilterAddresses(a->Filter, o->FilterHandle, r, r->InformationBufferLength / 6,
                (char (*)[6])r->InformationBuffer, TRUE);
            if (s == WKN_SUCCESS) {
                unsigned long i;
                for (i = 0; i < r->InformationBufferLength; ++i) o->Multicast[i] = b[i];
                o->MulticastLength = r->InformationBufferLength;
            }
            WktNtReleaseLock(&a->FilterLock);
            done = r->InformationBufferLength;
        }
    } else {
        s = WkTrSet(&a->Nt.Core, r->Oid, r->InformationBuffer, r->InformationBufferLength, &done, &needed);
    }
    r->BytesDone = (unsigned)done;
    r->BytesNeeded = (unsigned)needed;
    return s;
}

static WKT_STATUS WKT_API request(WKT_HANDLE macBinding, WKT_REQUEST *r)
{
    OPEN *o = macBinding;
    return answer(o->Adapter, o, r);
}

static WKT_STATUS WKT_API queryGlobalStatistics(WKT_HANDLE macAdapterContext, WKT_REQUEST *r)
{
    return answer(macAdapterContext, NULL, r);
}

static VOID WKT_API unloadMac(WKT_HANDLE macContext) { (void)macContext; }

/* An adapter whose instance was claimed: released, its timer cancelled,
 * its record not freed, since NDIS 3.0 gives a driver no way to know that a
 * firing the cancel did not stop has run; such a firing finds the instance
 * stopped and returns at once (WkTrDrain). */
static void retire(ADAPTER *a)
{
    retired = 1;
    WkTrStop(&a->Nt.Core);              /* no callback of the host comes after it, so no kick */
    KeCancelTimer((PKTIMER)&a->Timer.Timer);
}

/* An adapter whose instance claimed nothing: its timer never set. */
static void freeAdapter(ADAPTER *a)
{
    WktNtFree(a, sizeof(*a));
}

static WKT_STATUS WKT_API addAdapter(WKT_HANDLE macContext, WKT_HANDLE configuration, WKN_USTRING *name)
{
    ADAPTER *a;
    WKT_SETTINGS settings;
    WKT_ADAPTER_INFORMATION info;
    WKT_STATUS s;
    (void)macContext;
    a = WktNtAllocate(sizeof(*a));
    if (!a) return WKN_RESOURCES;
    zero(a, sizeof(*a));
    WktNtSettings(configuration, 0, &settings);
    KeInitializeSpinLock((PKSPIN_LOCK)&a->Nt.Lock.SpinLock);
    KeInitializeSpinLock((PKSPIN_LOCK)&a->Nt.GatherLock.SpinLock);
    KeInitializeSpinLock((PKSPIN_LOCK)&a->FilterLock.SpinLock);
    a->Nt.Sys.Context = a;
    a->Nt.Sys.Lock = WktNtLock;
    a->Nt.Sys.Unlock = WktNtUnlock;
    a->Nt.Sys.Kick = kick;
    a->Nt.Sys.FindHost = WktNtFindHost;
    a->Nt.Sys.ReleaseHost = WktNtReleaseHost;
    a->Nt.Sys.Sleep = WktNtSleep;
    a->Nt.Sys.Indicate = indicate;
    a->Nt.Sys.IndicateComplete = indicateComplete;
    a->Nt.Sys.Status = status;
    a->Nt.Sys.ResetDone = resetDone;
    a->Nt.Sys.SendResources = resources;
    /* NT 3.1's NDIS is NDIS 3.0 (record 0030, section 3.6). */
    WkTrInit(&a->Nt.Core, &a->Nt.Sys, ++lastId, 3, 0);
    NdisInitializeTimer(&a->Timer, (WKN_PTR)drainTimer, a);
    s = WkTrStart(&a->Nt.Core, settings.HasNumber, settings.Number, settings.WaitSeconds);
    if (s != WKN_SUCCESS) {
        DbgPrint("wkndis31: no hosted adapter to claim within %u seconds\n", settings.WaitSeconds);
        if (a->Nt.Core.EverClaimed) retire(a); else freeAdapter(a);
        return WKN_ADAPTER_NOT_FOUND;
    }
    /* No ports, no DMA, no map registers, an internal adapter: every field 0. */
    zero(&info, sizeof(info));
    s = NdisRegisterAdapter(&a->NdisAdapter, macHandle, a, configuration, name, &info);
    if (s != WKN_SUCCESS) {
        DbgPrint("wkndis31: NdisRegisterAdapter failed (%08lx)\n", s);
        retire(a);
        return s;
    }
    if (!EthCreateFilter(WKT_MULTICAST_MAX, addressChange, filterChange, closeAction, a->Nt.Core.Current,
            &a->FilterLock, &a->Filter)) {
        DbgPrint("wkndis31: EthCreateFilter failed\n");
        retire(a);
        NdisDeregisterAdapter(a->NdisAdapter);
        return WKN_RESOURCES;
    }
    WkTrOpen(&a->Nt.Core);
    return WKN_SUCCESS;
}

static VOID WKT_API removeAdapter(WKT_HANDLE macAdapterContext)
{
    ADAPTER *a = macAdapterContext;
    retire(a);
    EthDeleteFilter(a->Filter);
    NdisDeregisterAdapter(a->NdisAdapter);
}

/* DriverEntry of the copy. */
static NTSTATUS NTAPI macEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    static const WCHAR macName[] = L"WKNDIS31";
    WKT_MAC_CHARS c;
    WKT_STATUS s;
    NdisInitializeWrapper(&wrapper, driver, path, NULL);
    zero(&c, sizeof(c));
    c.MajorNdisVersion = 3;
    c.MinorNdisVersion = 0;
    c.OpenAdapterHandler = (WKN_PTR)openAdapter;
    c.CloseAdapterHandler = (WKN_PTR)closeAdapter;
    c.SendHandler = (WKN_PTR)send;
    c.TransferDataHandler = (WKN_PTR)transferData;
    c.ResetHandler = (WKN_PTR)reset;
    c.RequestHandler = (WKN_PTR)request;
    c.QueryGlobalStatisticsHandler = (WKN_PTR)queryGlobalStatistics;
    c.UnloadMacHandler = (WKN_PTR)unloadMac;
    c.AddAdapterHandler = (WKN_PTR)addAdapter;
    c.RemoveAdapterHandler = (WKN_PTR)removeAdapter;
    c.Name.Buffer = (WKN_PTR)macName;
    c.Name.Length = sizeof(macName) - sizeof(WCHAR);
    c.Name.MaximumLength = sizeof(macName);
    /* NDIS calls addAdapter for each configured adapter within this call. */
    NdisRegisterMac(&s, &macHandle, wrapper, driver, &c, sizeof(c));
    if (s != WKN_SUCCESS) {
        DbgPrint("wkndis31: NdisRegisterMac failed (%08lx)\n", s);
        NdisTerminateWrapper(wrapper, NULL);
    }
    return (NTSTATUS)s;
}

/* The image's entry, run from the image as NT 3.1 loaded it: the copy made
 * and its own entry called. Nothing here writes the image's data. */
NTSTATUS DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    const UCHAR *base = WkImageBase((const UCHAR *)macEntry);
    ULONG size = base ? WkImageSize(base) : 0, i;
    UCHAR *copy;
    NTSTATUS status;
    NTSTATUS (NTAPI *entry)(PDRIVER_OBJECT, PUNICODE_STRING);
    if (!size) {
        DbgPrint("wkndis31: the image's headers were not found\n");
        return STATUS_UNSUCCESSFUL;
    }
    copy = WktNtAllocate(size);
    if (!copy) return STATUS_INSUFFICIENT_RESOURCES;
    for (i = 0; i < size; ++i) copy[i] = base[i];
    if (!WkImageRelocate(copy, size, (ULONG)(copy - base))) {
        DbgPrint("wkndis31: the image's relocations could not be applied to its copy\n");
        WktNtFree(copy, size);
        return STATUS_UNSUCCESSFUL;
    }
    entry = (NTSTATUS (NTAPI *)(PDRIVER_OBJECT, PUNICODE_STRING))(copy + ((const UCHAR *)macEntry - base));
    status = entry(driver, path);
    /* A failed registration leaves nothing of the copy in use, unless an
     * adapter was retired, whose timer may still name the copy's code. */
    if (!NT_SUCCESS(status) && !*(const int *)(copy + ((const UCHAR *)&retired - base))) WktNtFree(copy, size);
    return status;
}
