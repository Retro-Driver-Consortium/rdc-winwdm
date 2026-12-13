/* WKNDIS3.SYS for NT 3.50, 3.51 and 4.0: the translator that presents each
 * adapter WKNDIS.SYS hosts to the system's NDIS as an NDIS 3.0 miniport
 * (design record 0030, section 3.7). Registered serialized, so that the
 * system's NDIS calls it one handler at a time. Classified OIDs may pend,
 * and sends are answered before their handler returns (question 275). What the
 * host gives later is indicated from the miniport's own timer, which the
 * system's NDIS runs as it runs the miniport's other handlers (question
 * 276). The shared part is wkntr.c.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkntrnt.h"

#define WKT_UNSUPPORTED_MEDIA 0xC0010019UL   /* NDIS_STATUS_UNSUPPORTED_MEDIA, ndis.h */
#define WKT_ERROR_ADAPTER_NOT_FOUND 0xC000138BUL  /* NDIS_ERROR_CODE_ADAPTER_NOT_FOUND, netevent.h */

void __cdecl NdisWriteErrorLogEntry(WKT_HANDLE handle, WKN_U32 code, WKN_U32 count, ...);

typedef struct {
    WKT_NT Nt;
    WKT_HANDLE Handle;                   /* the system's handle of this miniport adapter */
    WKN_MINIPORT_TIMER Timer, OidTimer;
    WKT_OIDS Oids;
} MINI;

static WKT_HANDLE wrapper;
static int lastId;

static void zero(void *p, ULONG n) { UCHAR *b = p; while (n--) *b++ = 0; }

/* ------------------------------------------------------------ WKT_SYS */

static void kick(void *context) { NdisSetTimer((WKN_NDIS_TIMER *)&((MINI *)context)->Timer, 0); }

/* The system's Ethernet filter for this adapter, as NdisMEthIndicateReceive
 * reads it; none until the system's NDIS has made it. */
static WKN_PTR filterOf(MINI *m) { return *(WKN_PTR *)((UCHAR *)m->Handle + WKT_BLOCK_ETHDB); }

static void indicate(void *context, const unsigned char *frame, unsigned length)
{
    MINI *m = context;
    WKN_PTR filter = filterOf(m);
    UCHAR *f = (UCHAR *)frame;
    if (!filter) return;
    /* The whole frame as the look-ahead, so that no transfer is needed. */
    EthFilterDprIndicateReceive(filter, m, (char *)f, f, WKT_ETH_HEADER, f + WKT_ETH_HEADER,
        length - WKT_ETH_HEADER, length - WKT_ETH_HEADER);
}

static void indicateComplete(void *context)
{
    WKN_PTR filter = filterOf(context);
    if (filter) EthFilterDprIndicateReceiveComplete(filter);
}

static void status(void *context, unsigned long s)
{
    MINI *m = context;
    NdisMIndicateStatus(m->Handle, s, NULL, 0);
    NdisMIndicateStatusComplete(m->Handle);
}

static void resetDone(void *context, unsigned long s) { NdisMResetComplete(((MINI *)context)->Handle, s, FALSE); }
static void resources(void *context) { NdisMSendResourcesAvailable(((MINI *)context)->Handle); }

static void oidDone(void *context, int set, unsigned long status)
{
    MINI *m = context;
    if (set) NdisMSetInformationComplete(m->Handle, status);
    else NdisMQueryInformationComplete(m->Handle, status);
}

static VOID WKT_API drainTimer(PVOID s1, PVOID context, PVOID s2, PVOID s3)
{
    (void)s1; (void)s2; (void)s3;
    WkTrDrain(&((MINI *)context)->Nt.Core);
}

static VOID WKT_API discoveryTimeout(PVOID s1, PVOID context, PVOID s2, PVOID s3)
{
    (void)s1; (void)s2; (void)s3;
    WkTrOidDiscoveryTimeout(&((MINI *)context)->Nt.Core);
}

static void startDiscoveryTimer(void *context)
{
    MINI *m = context;
    NdisSetTimer((WKN_NDIS_TIMER *)&m->OidTimer, WKT_OID_DISCOVERY_MS);
}

/* ------------------------------------------------------------ the miniport's handlers */

static WKT_STATUS WKT_API initialize(WKT_STATUS *openError, unsigned *selected, int *media, unsigned count,
    WKT_HANDLE handle, WKT_HANDLE configuration)
{
    MINI *m;
    WKT_SETTINGS settings;
    unsigned i;
    WKT_STATUS s;
    *openError = WKN_SUCCESS;
    for (i = 0; i < count; ++i) if (media[i] == 0) break;          /* NdisMedium802_3 */
    if (i == count) return WKT_UNSUPPORTED_MEDIA;
    m = WktNtAllocate(sizeof(*m));
    if (!m) return WKN_RESOURCES;
    zero(m, sizeof(*m));
    WktNtSettings(configuration, 1, &settings);
    NdisAllocateSpinLock(&m->Nt.Lock);
    NdisAllocateSpinLock(&m->Nt.GatherLock);
    m->Handle = handle;
    m->Nt.Sys.Context = m;
    m->Nt.Sys.Lock = WktNtLock;
    m->Nt.Sys.Unlock = WktNtUnlock;
    m->Nt.Sys.Kick = kick;
    m->Nt.Sys.FindHost = WktNtFindHost;
    m->Nt.Sys.ReleaseHost = WktNtReleaseHost;
    m->Nt.Sys.Sleep = WktNtSleep;
    m->Nt.Sys.Indicate = indicate;
    m->Nt.Sys.IndicateComplete = indicateComplete;
    m->Nt.Sys.Status = status;
    m->Nt.Sys.ResetDone = resetDone;
    m->Nt.Sys.SendResources = resources;
    WkTrInit(&m->Nt.Core, &m->Nt.Sys, ++lastId, settings.Major, settings.Minor);
    m->Oids.Complete = oidDone;
    m->Oids.DiscoveryTimer = startDiscoveryTimer;
    m->Oids.Allocate = WktNtAllocate;
    m->Oids.Free = WktNtFree;
    m->Nt.Core.Oids = &m->Oids;
    NdisMSetAttributes(handle, m, FALSE, 0);                        /* NdisInterfaceInternal */
    NdisMInitializeTimer(&m->Timer, handle, (WKN_PTR)drainTimer, m);
    NdisMInitializeTimer(&m->OidTimer, handle, (WKN_PTR)discoveryTimeout, m);
    s = WkTrStart(&m->Nt.Core, settings.HasNumber, settings.Number, settings.WaitSeconds);
    if (s != WKN_SUCCESS) {
        DbgPrint("wkndis3: no hosted adapter to claim within %u seconds\n", settings.WaitSeconds);
        NdisWriteErrorLogEntry(handle, WKT_ERROR_ADAPTER_NOT_FOUND, 0);
        if (m->Nt.Core.EverClaimed) {
            /* a claim let go: its timer may have been set; kept as a halt keeps it */
            WKN_U8 cancelled;
            NdisMCancelTimer(&m->Timer, &cancelled);
            NdisMCancelTimer(&m->OidTimer, &cancelled);
        } else {
            NdisFreeSpinLock(&m->Nt.GatherLock);
            NdisFreeSpinLock(&m->Nt.Lock);
            WktNtFree(m, sizeof(*m));
        }
        return WKN_ADAPTER_NOT_FOUND;
    }
    *selected = i;
    WkTrOpen(&m->Nt.Core);
    return WKN_SUCCESS;
}

/* The record is not freed: NDIS 3.0 gives a driver no way to know that a
 * firing of its timer the cancel did not stop has run, and such a firing
 * finds the instance stopped and returns at once (WkTrDrain). A halt is
 * rare on these systems, which have no removal of an adapter. */
static VOID WKT_API halt(PVOID context)
{
    MINI *m = context;
    WKN_U8 cancelled;
    WkTrStop(&m->Nt.Core);              /* no callback of the host comes after it, so no kick */
    NdisMCancelTimer(&m->Timer, &cancelled);
    NdisMCancelTimer(&m->OidTimer, &cancelled);
}

static WKT_STATUS WKT_API query(PVOID context, WKN_U32 oid, PVOID buffer, WKN_U32 length, WKN_U32 *written, WKN_U32 *needed)
{
    WKT *t = &((MINI *)context)->Nt.Core;
    WKT_STATUS status = WkTrQuery(t, oid, buffer, length, written, needed);
    if (status == WKN_NOT_SUPPORTED) status = WkTrForwardOid(t, 0, oid, buffer, length, written, needed);
    return status;
}

static WKT_STATUS WKT_API set(PVOID context, WKN_U32 oid, PVOID buffer, WKN_U32 length, WKN_U32 *read, WKN_U32 *needed)
{
    WKT *t = &((MINI *)context)->Nt.Core;
    WKT_STATUS status = WkTrSet(t, oid, buffer, length, read, needed);
    if (status == WKN_NOT_SUPPORTED) status = WkTrForwardOid(t, 1, oid, buffer, length, read, needed);
    return status;
}

static WKT_STATUS WKT_API send(PVOID context, WKN_PACKET *packet, unsigned flags)
{
    (void)flags;
    return WktNtSendPacket(&((MINI *)context)->Nt, packet, NULL);
}

/* A reset is the host's (record 0030, section 3.4b): it gives the
 * addressing settings back itself, so the system is told none was lost. */
static WKT_STATUS WKT_API reset(WKN_U8 *addressing, PVOID context)
{
    *addressing = FALSE;
    return WkTrReset(&((MINI *)context)->Nt.Core) == WKN_PENDING ? WKN_PENDING : WKN_SUCCESS;
}

static WKT_STATUS WKT_API transfer(WKN_PACKET *packet, unsigned *transferred, PVOID context, PVOID receiveContext,
    unsigned offset, unsigned bytes)
{
    (void)receiveContext;
    return WktNtTransfer(&((MINI *)context)->Nt, packet, offset, bytes, transferred);
}

/* The host watches the miniport (record 0030, section 3.7). */
static WKN_U8 WKT_API checkForHang(PVOID context) { (void)context; return FALSE; }

static WKT_STATUS WKT_API reconfigure(WKT_STATUS *openError, PVOID context, WKT_HANDLE configuration)
{
    (void)context; (void)configuration;
    *openError = WKN_SUCCESS;
    return WKN_NOT_SUPPORTED;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    WKT_MINIPORT_CHARS c;
    WKT_STATUS s;
    NdisInitializeWrapper(&wrapper, driver, path, NULL);
    zero(&c, sizeof(c));
    c.MajorNdisVersion = 3;
    c.MinorNdisVersion = 0;
    c.CheckForHangHandler = (WKN_PTR)checkForHang;
    /* No interrupt is registered (no NdisMRegisterInterrupt), so the four
     * interrupt handlers stay NULL: NT 4.0's NDIS.SYS calls
     * KeSynchronizeExecution on the miniport's interrupt object around a
     * reset or halt for each non-NULL Disable or Enable handler, and that
     * object is NULL here (record 0030, section 3.7). */
    c.HaltHandler = (WKN_PTR)halt;
    c.InitializeHandler = (WKN_PTR)initialize;
    c.QueryInformationHandler = (WKN_PTR)query;
    c.ReconfigureHandler = (WKN_PTR)reconfigure;
    c.ResetHandler = (WKN_PTR)reset;
    c.SendHandler = (WKN_PTR)send;
    c.SetInformationHandler = (WKN_PTR)set;
    c.TransferDataHandler = (WKN_PTR)transfer;
    s = NdisMRegisterMiniport(wrapper, &c, sizeof(c));
    if (s != WKN_SUCCESS) {
        DbgPrint("wkndis3: NdisMRegisterMiniport failed (%08lx)\n", s);
        NdisTerminateWrapper(wrapper, NULL);
    }
    return (NTSTATUS)s;
}
