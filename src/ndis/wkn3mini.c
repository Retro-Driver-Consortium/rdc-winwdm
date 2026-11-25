/* WKNDIS3.SYS for NT 3.50, 3.51 and 4.0: the translator that presents each
 * adapter WKNDIS.SYS hosts to the system's NDIS as an NDIS 3.0 miniport
 * (design record 0030, section 3.7). Registered serialized, so that the
 * system's NDIS calls it one handler at a time; every request and send is
 * answered before its handler returns (questions 274 and 275), and what the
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
    WKN_MINIPORT_TIMER Timer;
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

static VOID WKT_API drainTimer(PVOID s1, PVOID context, PVOID s2, PVOID s3)
{
    (void)s1; (void)s2; (void)s3;
    WkTrDrain(&((MINI *)context)->Nt.Core);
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
    NdisMSetAttributes(handle, m, FALSE, 0);                        /* NdisInterfaceInternal */
    NdisMInitializeTimer(&m->Timer, handle, (WKN_PTR)drainTimer, m);
    s = WkTrStart(&m->Nt.Core, settings.HasNumber, settings.Number, settings.WaitSeconds);
    if (s != WKN_SUCCESS) {
        DbgPrint("wkndis3: no hosted adapter to claim within %u seconds\n", settings.WaitSeconds);
        NdisWriteErrorLogEntry(handle, WKT_ERROR_ADAPTER_NOT_FOUND, 0);
        if (m->Nt.Core.EverClaimed) {
            /* a claim let go: its timer may have been set; kept as a halt keeps it */
            WKN_U8 cancelled;
            NdisMCancelTimer(&m->Timer, &cancelled);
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
}

static WKT_STATUS WKT_API query(PVOID context, WKN_U32 oid, PVOID buffer, WKN_U32 length, WKN_U32 *written, WKN_U32 *needed)
{
    return WkTrQuery(&((MINI *)context)->Nt.Core, oid, buffer, length, written, needed);
}

static WKT_STATUS WKT_API set(PVOID context, WKN_U32 oid, PVOID buffer, WKN_U32 length, WKN_U32 *read, WKN_U32 *needed)
{
    return WkTrSet(&((MINI *)context)->Nt.Core, oid, buffer, length, read, needed);
}

static WKT_STATUS WKT_API send(PVOID context, WKN_PACKET *packet, unsigned flags)
{
    (void)flags;
    return WktNtSendPacket(&((MINI *)context)->Nt, packet);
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

/* No interrupt: present for a system's NDIS that calls them. */
static VOID WKT_API isr(WKN_U8 *recognized, WKN_U8 *queue, PVOID context)
{
    (void)context;
    *recognized = FALSE;
    *queue = FALSE;
}
static VOID WKT_API noInterrupt(PVOID context) { (void)context; }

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
    c.DisableInterruptHandler = (WKN_PTR)noInterrupt;
    c.EnableInterruptHandler = (WKN_PTR)noInterrupt;
    c.HaltHandler = (WKN_PTR)halt;
    c.HandleInterruptHandler = (WKN_PTR)noInterrupt;
    c.InitializeHandler = (WKN_PTR)initialize;
    c.ISRHandler = (WKN_PTR)isr;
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
