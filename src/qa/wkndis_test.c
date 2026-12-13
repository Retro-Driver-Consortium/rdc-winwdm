/* Host test of WKNDIS.SYS's kernel side (src/ndis/wkndis.c, design record
 * 0030): the host image built for the build host over the test kernel
 * (qa/wkndis_kern.c), a fake NDIS 5.0 miniport and a fake translator
 * client. Each scenario runs in a process of its own under many seeds, each
 * seed one interleaving of the processors; a scenario fails on a broken
 * check, a fault (memory freed is made unreadable), a deadlock or a wait
 * past a virtual minute.
 *
 * The door scenarios read the supplicant's door (src/ndis/wkndwpa.c, design
 * record 0036, section 3.3) over the same host, the fake miniport answering
 * the 802.11 OIDs.
 *
 * Usage: wkndis_test [seeds [scenario]]
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include "wkndis_kern.h"
#include "wkndis.h"
#include "wkndishw.h"
#include "wkndisabi.h"
#include "ndispure.h"
#include "ndis51.h"
#include "wkndisif.h"
#include "wknwpa.h"
#include "../include/wknwpaif.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef WKN_RESET_IN_PROGRESS
#define WKN_RESET_IN_PROGRESS 0xC001000DUL
#endif
#define WKN_REQUEST_ABORTED 0xC001000CUL

typedef unsigned int UINT;
#include "../ndis/wkn6routea.h"

const WK_ROUTE_A_HOST *NTAPI WkNdisRouteA2(void);

typedef ULONG NST;

/* ------------------------------------------------------------ the host's names */

void NdisMGetDeviceProperty(PVOID, PDEVICE_OBJECT *, PDEVICE_OBJECT *, PDEVICE_OBJECT *, PVOID *, PVOID *);
void NdisInitializeWrapper(PVOID *wrapper, PVOID s1, PVOID s2, PVOID s3);
NST NdisMRegisterMiniport(PVOID wrapper, void *chars, UINT length);
void NdisTerminateWrapper(PVOID wrapper, PVOID system);
NST NdisAllocateMemoryWithTag(PVOID *address, UINT length, ULONG tag);
void NdisWriteErrorLogEntry(PVOID handle, ULONG code, ULONG count, ...);
void NdisMSetAttributesEx(PVOID h, PVOID ctx, UINT hang, ULONG attributes, ULONG type);
void NdisMInitializeTimer(WKN_MINIPORT_TIMER *t, PVOID h, PVOID fn, PVOID ctx);
void NdisMSetTimer(WKN_MINIPORT_TIMER *t, UINT ms);
void NdisMCancelTimer(WKN_MINIPORT_TIMER *t, PBOOLEAN cancelled);
void NdisMSetPeriodicTimer(WKN_MINIPORT_TIMER *t, UINT ms);
void NdisInitializeTimer(WKN_NDIS_TIMER *t, PVOID fn, PVOID ctx);
void NdisSetTimer(WKN_NDIS_TIMER *t, UINT ms);
void NdisSetPeriodicTimer(WKN_NDIS_TIMER *t, UINT ms);
void NdisCancelTimer(WKN_NDIS_TIMER *t, PBOOLEAN cancelled);
void NdisAllocatePacketPool(NST *s, PVOID *pool, UINT n, UINT reserved);
UINT NdisSystemProcessorCount(void);
void NdisGetCurrentSystemTime(PLARGE_INTEGER t);
void NdisGetSystemUpTime(PULONG ms);
void NdisMSleep(ULONG microseconds);
ULONG NdisInterlockedIncrement(PLONG p);
ULONG NdisInterlockedDecrement(PLONG p);
PLIST_ENTRY NdisInterlockedInsertHeadList(PLIST_ENTRY head, PLIST_ENTRY entry, WKN_SPIN_LOCK *lock);
void NdisMRegisterAdapterShutdownHandler(PVOID h, PVOID context, PVOID handler);
void NdisMDeregisterAdapterShutdownHandler(PVOID h);
typedef struct { KEVENT Event; } T_NDIS_EVENT;
void NdisInitializeEvent(T_NDIS_EVENT *e);
void NdisSetEvent(T_NDIS_EVENT *e);
void NdisResetEvent(T_NDIS_EVENT *e);
BOOLEAN NdisWaitEvent(T_NDIS_EVENT *e, UINT ms);
typedef struct _T_WORK_ITEM {
    PVOID Context;
    void (*Routine)(struct _T_WORK_ITEM *item, PVOID context);
    UCHAR Reserved[8 * sizeof(PVOID)];
} T_WORK_ITEM;
NST NdisScheduleWorkItem(T_WORK_ITEM *item);
void NdisInitUnicodeString(PUNICODE_STRING d, PCWSTR s);
void NdisInitializeString(PUNICODE_STRING d, PUCHAR s);
void NdisAllocateSpinLock(WKN_SPIN_LOCK *l);
void NdisFreeSpinLock(WKN_SPIN_LOCK *l);
void NdisQueryBufferSafe(PMDL b, PVOID *va, UINT *length, UINT priority);
void NdisFreePacketPool(PVOID pool);
void NdisAllocatePacket(NST *s, WKN_PACKET **p, PVOID pool);
void NdisFreePacket(WKN_PACKET *p);
void NdisAllocateBufferPool(NST *s, PVOID *pool, UINT n);
void NdisFreeBufferPool(PVOID pool);
void NdisAllocateBuffer(NST *s, PMDL *b, PVOID pool, PVOID va, UINT length);
void NdisFreeBuffer(PMDL b);
NST NdisAllocateMemory(PVOID *p, UINT length, UINT flags, PHYSICAL_ADDRESS highest);
void NdisFreeMemory(PVOID p, UINT length, UINT flags);
void NdisOpenConfiguration(NST *s, PVOID *h, PVOID wrapperContext);
void NdisReadConfiguration(NST *s, PVOID *parameter, PVOID h, PUNICODE_STRING keyword, ULONG type);
void NdisWriteConfiguration(NST *s, PVOID h, PUNICODE_STRING keyword, ULONG *parameter);
void NdisCloseConfiguration(PVOID h);
void NdisReadNetworkAddress(NST *s, PVOID *address, UINT *length, PVOID h);
extern const WKN_ANCHOR WkNdisAnchor;
void WkNdisNodes(void);
VOID NTAPI WkNdisSetIrqQuery(WKN_QUERY_CONTROLLER_IRQS query);
UINT NdisGetVersion(void);

/* NDIS_CONFIGURATION_PARAMETER as the host gives it on the build host. */
typedef struct {
    ULONG Type;
    union {
        ULONG Integer;
        UNICODE_STRING String;
        struct { USHORT Length; PVOID Buffer; } Binary;
    } Data;
} CPARAM;

/* NDIS 5.1's characteristics, the miniport's copy; a 5.0 miniport's ends
 * at Co. */
typedef struct {
    UCHAR MajorNdisVersion, MinorNdisVersion;
    USHORT Filler;
    UINT Reserved;
    PVOID CheckForHangHandler, DisableInterruptHandler, EnableInterruptHandler, HaltHandler,
        HandleInterruptHandler, InitializeHandler, ISRHandler, QueryInformationHandler,
        ReconfigureHandler, ResetHandler, SendHandler, SetInformationHandler, TransferDataHandler;
    PVOID ReturnPacketHandler, SendPacketsHandler, AllocateCompleteHandler;
    PVOID Co[6];
    PVOID CancelSendPacketsHandler, PnPEventNotifyHandler, AdapterShutdownHandler;
    PVOID Reserved51[4];
} CHARS;

#define OID_PERMANENT 0x01010101UL
#define OID_MULTICAST 0x01010103UL
#define OID_FILTER    0x0001010EUL
#define OID_LOOKAHEAD 0x0001010FUL
#define OID_SPEED     0x00010107UL
#define OID_TEST_SLOW 0xFF000001UL       /* the fake miniport pends it */
#define DESERIALIZE 0x20UL
#define IGNORE_TIMEOUTS 0x03UL           /* NDIS_ATTRIBUTE_IGNORE_PACKET_TIMEOUT and _REQUEST_TIMEOUT */

/* ------------------------------------------------------------ the fake miniport */

typedef struct MPA MPA;
typedef struct {
    ULONG Attributes;
    UINT HangSeconds;
    int SendPackets;                     /* SendPacketsHandler instead of SendHandler */
    int Timer;                           /* a miniport timer set every ms while running */
    int NoHang;                          /* no CheckForHangHandler */
    unsigned char Mac[6];
    NST (*OnSend)(MPA *a, WKN_PACKET *p);
    NST (*OnRequest)(MPA *a, int set, ULONG oid, PVOID buffer, ULONG length, PULONG done);
    BOOLEAN (*OnHang)(MPA *a);
    NST (*OnReset)(MPA *a, PBOOLEAN addressing);
    void (*OnInitialize)(MPA *a, PVOID config);
    void (*OnInterrupt)(MPA *a);
    void (*OnShutdown)(MPA *a);
    void (*OnHalt)(MPA *a);
    NST InitStatus;
    void (*OnCancel)(PVOID context, PVOID id);
    int Ndis51;                          /* registers NDIS 5.1 characteristics */
    int Junk51;                          /* a 5.0 miniport whose longer structure holds 5.1 handlers */
    int SurpriseKeepsSends;              /* its surprise notification completes no send */
    int HaltCompletesSends;              /* its halt completes the sends it still holds, late */
    int SurpriseFiresHeld;               /* its device interrupts as it is told, and HandleInterrupt is held */
    int SurpriseDeregisters;             /* it deregisters its interrupt when told of the removal */
} MPCONF;

struct MPA {
    PVOID Handle;
    WKN_MINIPORT_BLOCK *Block;
    MPCONF Conf;
    int Inside, Halted, Stop;
    unsigned Halts, SendCalls, Requests, Resets, Hangs, Returns, TimerRuns;
    unsigned SetsOf[4];                  /* filter, multicast, lookahead, other */
    ULONG LastFilter;
    unsigned char LastMulticast[12];
    WKN_PACKET *Pending[256];
    unsigned PendingCount;
    int RequestPending, ResetPending;
    PVOID RequestBuffer;
    ULONG RequestLength, RequestOid;
    PULONG RequestDone;
    unsigned char Sent[64][64];
    unsigned SentCount;
    WKN_MINIPORT_TIMER Timer;
    int Indicating[4];                   /* indications in progress, by the id in a packet's reserved area */
    unsigned TransfersPending;
    WKN_PACKET *Td[8];
    unsigned TdCount;
    unsigned char Payload[8][64];
    int Events[8];                       /* MiniportPnPEventNotify's, in order */
    unsigned EventCount, RequestsAtEvent[8], HaltsAtEvent[8];
    WKN_MINIPORT_INTERRUPT Irq;
    unsigned Isrs, Disables, Enables, Interrupts, Synchronizes;
    BOOLEAN RecognizeIrq, DeferIrq;
    BOOLEAN IrqAtSurprise;               /* the interrupt connected when the surprise removal was told */
    unsigned HaltMasks;                  /* its halt masked the device through NdisMSynchronizeWithInterrupt */
};

static MPCONF conf;
static BOOLEAN pciInterruptTest;
static MPA *adapters[16];
static unsigned adapterCount;
static PVOID wrapper;

static PUCHAR packetData(WKN_PACKET *p, ULONG *length)
{
    PMDL m = p->Private.Head;
    *length = m ? m->ByteCount : 0;
    return m ? (PUCHAR)MmGetMdlVirtualAddress(m) : NULL;
}

static WKN_PACKET_OOB *oobOf(WKN_PACKET *p) { return (WKN_PACKET_OOB *)((PUCHAR)p + p->Private.NdisPacketOobOffset); }

static void enter(MPA *a, int level)
{
    if (a->Halted) kern_fail("miniport handler called after its halt");
    if (kern_irql() != level) kern_fail("miniport handler at IRQL %d, not %d", kern_irql(), level);
    if (kern_locks()) kern_fail("miniport handler called with a host spin lock held");
    if (!(a->Conf.Attributes & DESERIALIZE) && a->Inside) kern_fail("two handlers of a serialized miniport at once");
    ++a->Inside;
}
static void leave(MPA *a) { --a->Inside; }

/* returned-then-withdrawn: the adapter whose loop its timer function
 * holds, stalling, while holdLoop is set; loopHeld once it does. */
static MPA *volatile holdLoopOf;
static volatile int holdLoop, loopHeld;
static void mpTimer(PVOID s1, PVOID context, PVOID s2, PVOID s3)
{
    MPA *a = context;
    (void)s1; (void)s2; (void)s3;
    enter(a, DISPATCH_LEVEL);
    ++a->TimerRuns;
    while (holdLoop && a == holdLoopOf) { loopHeld = 1; kern_stall(1); }
    if (!a->Stop) NdisMSetTimer(&a->Timer, 1);
    leave(a);
}

static NST mpInitialize(NST *openError, UINT *selected, int *media, UINT count, PVOID handle, PVOID config)
{
    MPA *a = calloc(1, sizeof(*a));
    (void)openError; (void)media;
    KCHECK(kern_irql() == PASSIVE_LEVEL && count >= 1);
    a->Handle = handle;
    a->Block = handle;
    a->Conf = conf;
    adapters[adapterCount++] = a;
    *selected = 0;
    NdisMSetAttributesEx(handle, a, a->Conf.HangSeconds, a->Conf.Attributes, 0);
    if (a->Conf.OnInitialize) a->Conf.OnInitialize(a, config);
    if (a->Conf.Timer) {
        NdisMInitializeTimer(&a->Timer, handle, (PVOID)mpTimer, a);
        NdisMSetTimer(&a->Timer, 1);
    }
    return a->Conf.InitStatus;
}

static int mpCompleteSend(MPA *a, NST status);
static void mpHalt(PVOID context)
{
    MPA *a = context;
    BOOLEAN cancelled;
    unsigned i;
    KCHECK(kern_irql() == PASSIVE_LEVEL);
    if (a->Halts++) kern_fail("halt called twice");
    if (a->Conf.HaltCompletesSends) while (mpCompleteSend(a, WKN_FAILURE)) ;
    if (a->PendingCount) kern_fail("halt with %u sends still in the miniport", a->PendingCount);
    if (a->RequestPending) kern_fail("halt with a request still in the miniport");
    if (a->ResetPending) kern_fail("halt with a reset still in the miniport");
    if (a->TransfersPending) kern_fail("halt with %u transfers still pending", a->TransfersPending);
    for (i = 0; i < 4; ++i) if (a->Indicating[i]) kern_fail("halt during an indication");
    if (a->Conf.OnHalt) a->Conf.OnHalt(a);
    a->Stop = 1;
    if (a->Conf.Timer) {
        NdisMCancelTimer(&a->Timer, &cancelled);
        kern_sleep(5);                   /* a timer function already queued finishes, as a miniport must wait for */
    }
    a->Halted = 1;
}

static NST mpSendOne(MPA *a, WKN_PACKET *p)
{
    ULONG length;
    PUCHAR d = packetData(p, &length);
    ++a->SendCalls;
    if (!(p->Private.NdisPacketFlags & 0x80)) kern_fail("host packet not marked allocated by NDIS");
    if (a->SentCount < 64) { memcpy(a->Sent[a->SentCount], d, length < 64 ? length : 64); ++a->SentCount; }
    if (a->Conf.OnSend) return a->Conf.OnSend(a, p);
    return WKN_SUCCESS;
}

static NST mpSend(PVOID context, WKN_PACKET *p, UINT flags)
{
    MPA *a = context;
    NST s;
    (void)flags;
    enter(a, DISPATCH_LEVEL);
    s = mpSendOne(a, p);
    if (s == WKN_PENDING) a->Pending[a->PendingCount++] = p;
    leave(a);
    return s;
}

static void mpSendPackets(PVOID context, WKN_PACKET **packets, UINT count)
{
    MPA *a = context;
    UINT i;
    enter(a, DISPATCH_LEVEL);
    for (i = 0; i < count; ++i) {
        NST s = mpSendOne(a, packets[i]);
        if (a->Conf.Attributes & DESERIALIZE) {
            if (s == WKN_PENDING) a->Pending[a->PendingCount++] = packets[i];
            else ((void (*)(PVOID, WKN_PACKET *, NST))a->Block->SendCompleteHandler)(a->Handle, packets[i], s);
        } else {
            oobOf(packets[i])->Status = (long)s;
            if (s == WKN_PENDING) a->Pending[a->PendingCount++] = packets[i];
        }
    }
    leave(a);
}

/* Completes the oldest send pending in the miniport. */
static int mpCompleteSend(MPA *a, NST status)
{
    WKN_PACKET *p;
    unsigned i;
    if (!a->PendingCount) return 0;
    p = a->Pending[0];
    for (i = 1; i < a->PendingCount; ++i) a->Pending[i - 1] = a->Pending[i];
    --a->PendingCount;
    ((void (*)(PVOID, WKN_PACKET *, NST))a->Block->SendCompleteHandler)(a->Handle, p, status);
    return 1;
}

static NST mpRequest(MPA *a, int set, ULONG oid, PVOID buffer, ULONG length, PULONG done, PULONG needed)
{
    NST s = WKN_SUCCESS;
    enter(a, DISPATCH_LEVEL);
    if (a->RequestPending) kern_fail("a request given while another is pending in the miniport");
    ++a->Requests;
    *needed = 0;
    *done = 0;
    if (a->Conf.OnRequest) s = a->Conf.OnRequest(a, set, oid, buffer, length, done);
    else if (oid == OID_TEST_SLOW) s = WKN_PENDING;
    else if (!set && oid == OID_PERMANENT) {
        if (length < 6) { *needed = 6; s = WKN_FAILURE; } else { memcpy(buffer, a->Conf.Mac, 6); *done = 6; }
    } else if (!set && oid == OID_SPEED) {
        *(ULONG *)buffer = 100000;
        *done = sizeof(ULONG);
    } else if (set) {
        *done = length;
    }
    if (set && s == WKN_SUCCESS) {
        if (oid == OID_FILTER) { ++a->SetsOf[0]; a->LastFilter = *(ULONG *)buffer; }
        else if (oid == OID_MULTICAST) { ++a->SetsOf[1]; memcpy(a->LastMulticast, buffer, length < 12 ? length : 12); }
        else if (oid == OID_LOOKAHEAD) ++a->SetsOf[2];
        else ++a->SetsOf[3];
    }
    if (s == WKN_PENDING) { a->RequestPending = set ? 2 : 1; a->RequestBuffer = buffer; a->RequestLength = length; a->RequestOid = oid; a->RequestDone = done; }
    leave(a);
    return s;
}

static NST mpQuery(PVOID c, ULONG oid, PVOID b, ULONG l, PULONG d, PULONG n) { return mpRequest(c, 0, oid, b, l, d, n); }
static NST mpSet(PVOID c, ULONG oid, PVOID b, ULONG l, PULONG d, PULONG n) { return mpRequest(c, 1, oid, b, l, d, n); }

/* Completes the request pending in the miniport, writing its buffer first. */
static int mpCompleteRequest(MPA *a, NST status)
{
    int kind = a->RequestPending;
    if (!kind) return 0;
    /* Both addresses (0x01010102 is OID_802_3_CURRENT_ADDRESS), so that a
       request completed late, the door's deadline winning, answers what an
       immediate one answers. */
    if (kind == 1 && (a->RequestOid == OID_PERMANENT || a->RequestOid == 0x01010102UL) && a->RequestLength >= 6) { memcpy(a->RequestBuffer, a->Conf.Mac, 6); *a->RequestDone = 6; }
    else if (kind == 1 && a->RequestLength >= 4) memset(a->RequestBuffer, 0x5A, 4);
    a->RequestPending = 0;
    ((void (*)(PVOID, NST))(kind == 2 ? a->Block->SetCompleteHandler : a->Block->QueryCompleteHandler))(a->Handle, status);
    return 1;
}

static BOOLEAN mpHang(PVOID context)
{
    MPA *a = context;
    BOOLEAN hung = FALSE;
    enter(a, DISPATCH_LEVEL);
    ++a->Hangs;
    if (a->Conf.OnHang) hung = a->Conf.OnHang(a);
    leave(a);
    return hung;
}

static NST mpReset(PBOOLEAN addressing, PVOID context)
{
    MPA *a = context;
    NST s = WKN_SUCCESS;
    enter(a, DISPATCH_LEVEL);
    if (a->ResetPending) kern_fail("reset handler entered while a reset is pending");
    ++a->Resets;
    *addressing = FALSE;
    if (a->Conf.OnReset) s = a->Conf.OnReset(a, addressing);
    if (s == WKN_PENDING) a->ResetPending = 1 + (*addressing ? 1 : 0);
    leave(a);
    return s;
}

static int mpCompleteReset(MPA *a, NST status)
{
    int kind = a->ResetPending;
    if (!kind) return 0;
    a->ResetPending = 0;
    ((void (*)(PVOID, NST, BOOLEAN))a->Block->ResetCompleteHandler)(a->Handle, status, kind == 2);
    return 1;
}

static void mpReturn(PVOID context, WKN_PACKET *p)
{
    MPA *a = context;
    int id = p->MiniportReserved[0];
    enter(a, DISPATCH_LEVEL);
    if (!(a->Conf.Attributes & DESERIALIZE)) kern_fail("return handler called for a serialized miniport's packet");
    ULONG length;
    PUCHAR d = packetData(p, &length);
    (void)id;
    if (p->MiniportReserved[1] != 1) kern_fail("packet returned that is not out (state %u)", p->MiniportReserved[1]);
    p->MiniportReserved[1] = 2;
    /* The miniport owns it again: its buffer reused at once, so that a
     * frame the host had not finished copying shows. */
    memset(d, 0xFF, length);
    ++a->Returns;
    leave(a);
}

static NST mpTransfer(WKN_PACKET *p, UINT *transferred, PVOID context, PVOID receiveContext, UINT offset, UINT bytes)
{
    MPA *a = context;
    unsigned n = (unsigned)(ULONG_PTR)receiveContext;
    ULONG length;
    PUCHAR d = packetData(p, &length);
    (void)offset;
    if (a->Halted) kern_fail("transfer after halt");
    if (n & 0x100) {                     /* later, by mpCompleteTransfer */
        p->MiniportReserved[0] = (UCHAR)(n & 0xFF);
        ++a->TransfersPending;
        if (a->TdCount < 8) a->Td[a->TdCount++] = p;
        return WKN_PENDING;
    }
    memcpy(d, a->Payload[n & 7], bytes < length ? bytes : length);
    *transferred = bytes;
    if (n & 0x600) {                     /* completed before the handler returns */
        ((void (*)(PVOID, WKN_PACKET *, NST, UINT))a->Block->TDCompleteHandler)(a->Handle, p, WKN_SUCCESS, bytes);
        if (n & 0x200) return WKN_PENDING;
        kern_point();                    /* and answered at once as well, against the rules */
    }
    return WKN_SUCCESS;
}

static void mpCompleteTransfer(MPA *a, WKN_PACKET *p, unsigned bytes)
{
    ULONG length;
    PUCHAR d = packetData(p, &length);
    memcpy(d, a->Payload[p->MiniportReserved[0] & 7], bytes < length ? bytes : length);
    --a->TransfersPending;
    ((void (*)(PVOID, WKN_PACKET *, NST, UINT))a->Block->TDCompleteHandler)(a->Handle, p, WKN_SUCCESS, bytes);
}

/* MiniportPnPEventNotify (record 0030, section 3.4e): at PASSIVE_LEVEL, no
 * host lock held, never after the halt, and for this serialized miniport
 * never beside another of its handlers; the power profile AC in a ULONG of
 * four bytes, the surprise removal with no buffer. At the surprise removal
 * the miniport fails the sends it holds, as one with a WDM lower edge
 * cancels the IRPs they wait on: without the event they would never
 * complete. */
static BOOLEAN holdIrqHandle, irqHandleHeld;   /* defined with the interrupt fakes below */
static void mpPnpEvent(PVOID context, int event, PVOID buffer, ULONG length)
{
    MPA *a = context;
    KIRQL old;
    int k;
    enter(a, PASSIVE_LEVEL);
    for (k = 0; k < 10; ++k) kern_point();   /* room for another handler to come in */
    if (a->EventCount < 8) {
        a->RequestsAtEvent[a->EventCount] = a->Requests;
        a->HaltsAtEvent[a->EventCount] = a->Halts;
        a->Events[a->EventCount] = event;
    }
    ++a->EventCount;
    if (event == 5) {                    /* NdisDevicePnPEventPowerProfileChanged */
        if (!buffer || length != 4 || *(unsigned *)buffer != 1) kern_fail("power profile not AC in four bytes");
    } else if (event == 2) {             /* NdisDevicePnPEventSurpriseRemoved */
        if (buffer || length) kern_fail("surprise removal with a buffer");
        /* The interrupt stays connected through the notification and the drain. */
        a->IrqAtSurprise = kern_irq_connected() && a->Irq.InterruptObject;
        if (pciInterruptTest && !a->Conf.SurpriseKeepsSends) KCHECK(a->IrqAtSurprise);
        if (a->Conf.SurpriseDeregisters) {
            NdisMDeregisterInterrupt(&a->Irq);
            KCHECK(!kern_irq_connected() && !a->Irq.InterruptObject);
        }
        if (a->Conf.SurpriseFiresHeld) {
            unsigned w;
            holdIrqHandle = TRUE;
            KCHECK(kern_irq_fire());
            for (w = 0; w < 100 && !irqHandleHeld; ++w) kern_sleep(1);   /* HandleInterrupt is in it */
            KCHECK(irqHandleHeld);
        }
        if (!a->Conf.SurpriseKeepsSends) {
            KeRaiseIrql(DISPATCH_LEVEL, &old);
            while (mpCompleteSend(a, WKN_FAILURE)) ;
            KeLowerIrql(old);
        }
    } else kern_fail("PnP event %d not sent by NDIS 5.1", event);
    leave(a);
}
static void mpCancelNever(PVOID context, PVOID id) { (void)context; (void)id; kern_fail("CancelSendPacketsHandler called"); }
static void mpShutdownNever(PVOID context) { (void)context; kern_fail("AdapterShutdownHandler called"); }
static void mpPnpNever(PVOID c, int e, PVOID b, ULONG l) { (void)c; (void)e; (void)b; (void)l; kern_fail("a 5.0 miniport's PnP event called"); }

static BOOLEAN irqInitialize, irqHandleHeld, holdIrqHandle;
static KIRQL irqLevel;

/* pci-interrupt-during: the status the device raises, its mask (an interrupt is
 * asserted while a status is raised and the mask is open), and what its ISR
 * latched for HandleInterrupt. */
typedef struct { volatile unsigned Status, Latched; volatile BOOLEAN Unmasked; } IRQ_DEVICE;
static IRQ_DEVICE *irqDevice;

static volatile int isrHold, isrHeld;   /* pci-retire-isr: the ISR held before it answers */
static WKN_ADAPTER *isrWatch;           /* pci-retire-after-quiet: what the held ISR found */
static volatile int isrSawHeldSend;
static void mpIsr(PBOOLEAN recognized, PBOOLEAN deferred, PVOID context)
{
    MPA *a = context;
    KCHECK(!a->Halted && kern_irql() == irqLevel);
    KCHECK(!*recognized && !*deferred);
    ++a->Isrs;
    if (isrHold && isrWatch) {           /* a send still held: given and not completed */
        WKN_SEND *s;
        for (s = isrWatch->InMiniport; s; s = s->Next) if (!s->Completed) isrSawHeldSend = 1;
    }
    while (isrHold) { isrHeld = 1; kern_stall(1); }
    if (irqDevice) {                     /* an RTL8139-shaped device: mask, acknowledge, latch */
        if (!irqDevice->Status || !irqDevice->Unmasked) return;
        irqDevice->Unmasked = FALSE;
        irqDevice->Latched |= irqDevice->Status;
        irqDevice->Status = 0;
        *recognized = *deferred = TRUE;
        return;
    }
    *recognized = a->RecognizeIrq;
    *deferred = a->DeferIrq;
}

static void mpDisableInterrupt(PVOID context)
{
    MPA *a = context;
    KCHECK(!a->Halted && kern_irql() == irqLevel);
    ++a->Disables;
}

static void mpEnableInterrupt(PVOID context)
{
    MPA *a = context;
    enter(a, DISPATCH_LEVEL);
    KCHECK(kern_irq_connected() && a->Interrupts > a->Enables);
    ++a->Enables;
    leave(a);
}

static void mpHandleInterrupt(PVOID context)
{
    MPA *a = context;
    enter(a, DISPATCH_LEVEL);
    KCHECK(!irqInitialize && ((WKN_ADAPTER *)a->Handle)->Running);
    ++a->Interrupts;
    if (a->Conf.OnInterrupt) a->Conf.OnInterrupt(a);
    while (holdIrqHandle) { irqHandleHeld = TRUE; kern_stall(1); }
    leave(a);
}

static void mpCharacteristics(CHARS *c)
{
    memset(c, 0, sizeof(*c));
    c->MajorNdisVersion = 5;
    if (conf.Ndis51) {
        c->MinorNdisVersion = 1;
        c->PnPEventNotifyHandler = (PVOID)mpPnpEvent;
        c->CancelSendPacketsHandler = (PVOID)conf.OnCancel;
        c->AdapterShutdownHandler = conf.OnShutdown ? (PVOID)conf.OnShutdown : (PVOID)mpShutdownNever;
    } else if (conf.Junk51) {
        c->PnPEventNotifyHandler = (PVOID)mpPnpNever;
        c->CancelSendPacketsHandler = (PVOID)mpCancelNever;
        c->AdapterShutdownHandler = conf.OnShutdown ? (PVOID)conf.OnShutdown : (PVOID)mpShutdownNever;
    }
    if (!conf.NoHang) c->CheckForHangHandler = (PVOID)mpHang;
    c->HaltHandler = (PVOID)mpHalt;
    c->InitializeHandler = (PVOID)mpInitialize;
    if (pciInterruptTest) {
        c->ISRHandler = (PVOID)mpIsr;
        c->DisableInterruptHandler = (PVOID)mpDisableInterrupt;
        c->EnableInterruptHandler = (PVOID)mpEnableInterrupt;
        c->HandleInterruptHandler = (PVOID)mpHandleInterrupt;
    }
    c->QueryInformationHandler = (PVOID)mpQuery;
    c->ResetHandler = (PVOID)mpReset;
    c->SetInformationHandler = (PVOID)mpSet;
    c->TransferDataHandler = (PVOID)mpTransfer;
    c->ReturnPacketHandler = (PVOID)mpReturn;
    if (conf.SendPackets) c->SendPacketsHandler = (PVOID)mpSendPackets; else c->SendHandler = (PVOID)mpSend;
}

/* ------------------------------------------------------------ the fake translator */

enum { EV_SEND, EV_REQUEST, EV_RESET, EV_RECEIVE, EV_STATUS, EV_WITHDRAWN, EV_RETURNED };
typedef struct { int Kind, Client; void *Handle; ULONG_PTR Cookie; ULONG Status; } EVENT;
static EVENT events[4096];
static unsigned eventCount;

typedef struct {
    int Id;
    void *Handle;
    int Withdrawn;
    WKN_CLIENT C;
    unsigned Receives, Statuses, Resets, Returned;
    int InReturned;                      /* inside its Returned */
    ULONG ResetStatus;                   /* the last ResetDone's */
    unsigned char LastFrame[1600];
    unsigned LastLength;
    unsigned char Frames[16][64];
    unsigned char Done[1024];            /* by cookie: completions seen */
    ULONG Status[1024];
} CLIENT;
static CLIENT clients[4];
static const WKN_HOST_INTERFACE *host;

static void note(int kind, CLIENT *c, ULONG_PTR cookie, ULONG status)
{
    if (kern_locks()) kern_fail("translator called with a host spin lock held");
    if (c->Withdrawn && kind != EV_RETURNED) kern_fail("callback %d to a withdrawn handle", kind);
    if (c->InReturned) kern_fail("callback %d during Returned", kind);
    if (eventCount < 4096) {
        EVENT *e = &events[eventCount++];
        e->Kind = kind; e->Client = c->Id; e->Handle = c->Handle; e->Cookie = cookie; e->Status = status;
    }
}

static void clReceive(void *x, const unsigned char *frame, unsigned length)
{
    CLIENT *c = x;
    note(EV_RECEIVE, c, 0, 0);
    if (c->Receives < 16) memcpy(c->Frames[c->Receives], frame, length < 64 ? length : 64);
    ++c->Receives;
    memcpy(c->LastFrame, frame, length < sizeof(c->LastFrame) ? length : sizeof(c->LastFrame));
    c->LastLength = length;
}
static void clStatus(void *x, unsigned long status, const void *b, unsigned l) { CLIENT *c = x; (void)b; (void)l; note(EV_STATUS, c, 0, status); ++c->Statuses; }
static void clStatusComplete(void *x) { (void)x; }
static void done(CLIENT *c, int kind, void *cookie, unsigned long status)
{
    ULONG_PTR k = (ULONG_PTR)cookie;
    note(kind, c, k, status);
    if (k >= 1024 || !k) kern_fail("completion of cookie %lu that was never given", (unsigned long)k);
    if ((k >> 8) != (ULONG_PTR)c->Id) kern_fail("client %d given the completion of client %lu's cookie", c->Id, (unsigned long)(k >> 8));
    if (c->Done[k]++) kern_fail("cookie %lu completed twice", (unsigned long)k);
    c->Status[k] = status;
}
static void (*sendDoneHook)(CLIENT *c, ULONG_PTR k, unsigned long status);   /* pci-retire-races */
static void clSendDone(void *x, void *cookie, unsigned long status)
{
    done(x, EV_SEND, cookie, status);
    if (sendDoneHook) sendDoneHook(x, (ULONG_PTR)cookie, status);
}
static void clRequestDone(void *x, void *cookie, unsigned long status, unsigned long d, unsigned long n) { (void)d; (void)n; done(x, EV_REQUEST, cookie, status); }
static void clResetDone(void *x, unsigned long status) { CLIENT *c = x; note(EV_RESET, c, 0, status); c->ResetStatus = status; ++c->Resets; }
static void clWithdrawn(void *x) { CLIENT *c = x; note(EV_WITHDRAWN, c, 0, 0); c->Withdrawn = 1; }
static int returnedIndicates;           /* returned-alone: a frame indicated during Returned */
static void clReturned(void *x, void *adapter)
{
    CLIENT *c = x;
    if (!c->Withdrawn) kern_fail("Returned before Withdrawn");
    {
        int k;
        c->InReturned = 1;               /* other processors run meanwhile */
        if (returnedIndicates && adapterCount >= 2) {
            /* The adapter's miniport indicates a frame meanwhile. */
            MPA *a = adapters[adapterCount - 1];
            unsigned char f[60];
            KIRQL old;
            memset(f, 0x77, sizeof(f));
            KeRaiseIrql(DISPATCH_LEVEL, &old);
            ((void (*)(PVOID, PVOID, PCHAR, PVOID, UINT, PVOID, UINT, UINT))a->Block->EthRxIndicateHandler)(
                a->Block->EthDB, NULL, (PCHAR)f, f, 14, f + 14, 46, 46);
            KeLowerIrql(old);
        }
        for (k = 0; k < 50; ++k) kern_point();
        c->InReturned = 0;
    }
    c->Withdrawn = 0;
    c->Handle = adapter;
    ++c->Returned;
    note(EV_RETURNED, c, 0, 0);
}

static void clientInit(CLIENT *c, int id)
{
    memset(c, 0, sizeof(*c));
    c->Id = id;
    c->C.Context = c;
    c->C.Receive = clReceive;
    c->C.Status = clStatus;
    c->C.StatusComplete = clStatusComplete;
    c->C.SendDone = clSendDone;
    c->C.RequestDone = clRequestDone;
    c->C.ResetDone = clResetDone;
    c->C.Withdrawn = clWithdrawn;
    c->C.Returned = clReturned;
}

static unsigned long claim(CLIENT *c, int id)
{
    clientInit(c, id);
    return host->Claim(id, 0, 0, 0, &c->C, &c->Handle);
}

static void *cookie(CLIENT *c, unsigned n) { return (void *)(ULONG_PTR)(((unsigned)c->Id << 8) | (n & 0xFF)); }

/* A send of a 60-byte frame whose first byte is tag: 1 when the host took
 * it (a completion follows), 0 when refused at once. */
static int sendFrame(CLIENT *c, unsigned n, unsigned char tag)
{
    unsigned char frame[60];
    WKN_PIECE piece;
    unsigned long s;
    memset(frame, tag, sizeof(frame));
    piece.Data = frame;
    piece.Length = sizeof(frame);
    s = host->Send(c->Handle, &piece, 1, cookie(c, n));
    if (s == WKN_PENDING) return 1;
    if (s != WKN_ADAPTER_REMOVED && s != WKN_RESOURCES && s != WKN_FAILURE) kern_fail("send answered %08lx", s);
    return 0;
}

static int request(CLIENT *c, unsigned n, int set, ULONG oid, void *buffer, ULONG length)
{
    unsigned long d, need, s;
    s = host->Request(c->Handle, set, oid, buffer, length, &d, &need, cookie(c, n));
    if (s == WKN_PENDING) return 1;
    if (s != WKN_ADAPTER_REMOVED) {
        c->Done[(ULONG_PTR)cookie(c, n)]++;
        c->Status[(ULONG_PTR)cookie(c, n)] = s;
    }
    return 0;
}

/* Waits up to ms virtual milliseconds for a cookie's completion. */
static int awaitDone(CLIENT *c, unsigned n, unsigned ms)
{
    while (!c->Done[(ULONG_PTR)cookie(c, n)] && ms--) kern_sleep(1);
    return c->Done[(ULONG_PTR)cookie(c, n)];
}

/* ------------------------------------------------------------ the rig */

typedef struct { PDEVICE_OBJECT Pdo, Fdo; MPA *A; } RIG;
static PDRIVER_OBJECT driver;
static long basePool, baseMdl, baseDevice, baseKey;

#ifdef WKNDIS_TEST_RECORDING
PVOID NTAPI WkNdisDeviceDeleting(PDEVICE_OBJECT);
VOID NTAPI WkNdisDeviceDeleted(PVOID);
#endif

static void loadMiniport(void)
{
    CHARS c;
    NST s;
#ifdef WKNDIS_TEST_RECORDING
    /* The handshake every shipped backend makes before any registration
       (WDMHOST.SYS's hload.c, WINWDM.386's vxd_loader.c): from here on the
       host records its devices and is told of each deletion. */
    WkNdisDeviceDeleted(NULL);
    kern_delete_report(WkNdisDeviceDeleting, WkNdisDeviceDeleted);
#endif
    driver = kern_make_driver();
    NdisInitializeWrapper(&wrapper, driver, NULL, NULL);
    KCHECK(wrapper != NULL);
    mpCharacteristics(&c);
    s = NdisMRegisterMiniport(wrapper, &c, conf.Ndis51 || conf.Junk51 ? 0x7C : 0x60);
    if (s != WKN_SUCCESS) kern_fail("registration answered %08lx", s);
    KCHECK(driver->DriverExtension->AddDevice != NULL);
    host = WkNdisAnchor.Table;
    KCHECK(WkNdisAnchor.Signature == WKN_SIGNATURE && host != NULL);
    basePool = kern_outstanding(KM_POOL);
    baseMdl = kern_outstanding(KM_MDL);
    baseDevice = kern_outstanding(KM_DEVICE);
    baseKey = kern_outstanding(KM_KEY);
}

static void startAdapter(RIG *r)
{
    NTSTATUS s;
    unsigned before = adapterCount;
    r->Pdo = kern_make_pdo();
    s = driver->DriverExtension->AddDevice(driver, r->Pdo);
    KCHECK(NT_SUCCESS(s));
    r->Fdo = r->Pdo->AttachedDevice;
    KCHECK(r->Fdo != NULL);
    s = kern_pnp(r->Fdo, IRP_MN_START_DEVICE);
    if (!NT_SUCCESS(s)) kern_fail("start answered %08x", (unsigned)s);
    KCHECK(adapterCount == before + 1);
    r->A = adapters[before];
}

static void removeAdapter(RIG *r, int surprise)
{
    PDEVICE_OBJECT fdo = r->Fdo;
    if (surprise) KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_SURPRISE_REMOVAL)));
    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
    KCHECK(r->A->Halts == 1);
    KCHECK(kern_pdo_seen(r->Pdo, IRP_MN_REMOVE_DEVICE) == 1);
    r->Fdo = NULL;
}

static void noLeaks(void)
{
    kern_quiesce();
    if (kern_outstanding(KM_POOL) != basePool) kern_fail("%ld pool blocks left over", kern_outstanding(KM_POOL) - basePool);
    if (kern_outstanding(KM_MDL) != baseMdl) kern_fail("%ld MDLs left over", kern_outstanding(KM_MDL) - baseMdl);
    if (kern_outstanding(KM_DEVICE) != baseDevice) kern_fail("%ld device allocations left over", kern_outstanding(KM_DEVICE) - baseDevice);
    if (kern_outstanding(KM_KEY) != baseKey) kern_fail("%ld registry keys left open", kern_outstanding(KM_KEY) - baseKey);
}

static void defaults(void)
{
    static const unsigned char mac[6] = { 0x02, 0x00, 0x4C, 0x4F, 0x4F, 0x50 };
    memset(&conf, 0, sizeof(conf));
    memcpy(conf.Mac, mac, 6);
    conf.HangSeconds = 2;
}

/* ------------------------------------------------------------ scenarios */

/* Start, the address read, a claim, sends, a request, receives, a status,
 * removal: the basic path, with nothing left over. */
static void sBasic(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    WKN_PACKET *p[2];
    PVOID pool, bpool;
    PMDL b[2];
    NST s;
    unsigned char rx[2][60];
    ULONG speed = 0;
    int i;
    (void)x;
    defaults();
    loadMiniport();
    KCHECK(kern_named("\\Device\\WkNdis") != NULL);
    startAdapter(&r);
    KCHECK(r.A->Requests >= 1);          /* the permanent address */
    KCHECK(claim(c, 1) == WKN_SUCCESS && c->Handle);
    for (i = 1; i <= 3; ++i) KCHECK(sendFrame(c, (unsigned)i, (unsigned char)(0x10 + i)));
    for (i = 1; i <= 3; ++i) KCHECK(awaitDone(c, (unsigned)i, 1000) && c->Status[(ULONG_PTR)cookie(c, (unsigned)i)] == WKN_SUCCESS);
    KCHECK(r.A->SentCount == 3 && r.A->Sent[0][0] == 0x11 && r.A->Sent[2][0] == 0x13);
    KCHECK(request(c, 10, 0, OID_SPEED, &speed, sizeof(speed)));
    KCHECK(awaitDone(c, 10, 1000) && speed == 100000);
    {
        unsigned long done = 1, needed = 1;
        KCHECK(host->Request(c->Handle, 0, OID_SPEED, &speed, 0xffffffffUL, &done, &needed,
            cookie(c, 11)) == WKN_RESOURCES);
        KCHECK(!done && !needed && !c->Done[(ULONG_PTR)cookie(c, 11)]);
    }
    NdisAllocatePacketPool(&s, &pool, 4, 16);
    KCHECK(s == WKN_SUCCESS);
    NdisAllocateBufferPool(&s, &bpool, 4);
    for (i = 0; i < 2; ++i) {
        memset(rx[i], 0xA0 + i, sizeof(rx[i]));
        NdisAllocatePacket(&s, &p[i], pool);
        KCHECK(s == WKN_SUCCESS && (p[i]->Private.NdisPacketFlags & 0x80));
        NdisAllocateBuffer(&s, &b[i], bpool, rx[i], sizeof(rx[i]));
        p[i]->Private.Head = p[i]->Private.Tail = b[i];
        p[i]->Private.Count = 1;
        p[i]->Private.TotalLength = sizeof(rx[i]);
        oobOf(p[i])->Status = (long)WKN_SUCCESS;
        p[i]->MiniportReserved[0] = 3;
    }
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        ((void (*)(PVOID, WKN_PACKET **, UINT))r.A->Block->PacketIndicateHandler)(r.A->Handle, p, 2);
        ((void (*)(PVOID, NST, PVOID, UINT))r.A->Block->StatusHandler)(r.A->Handle, WKN_MEDIA_CONNECT, NULL, 0);
        ((void (*)(PVOID))r.A->Block->StatusCompleteHandler)(r.A->Handle);
        KeLowerIrql(old);
    }
    for (i = 0; i < 1000 && (c->Receives < 2 || !c->Statuses); ++i) kern_sleep(1);
    KCHECK(c->Receives == 2 && c->Frames[0][0] == 0xA0 && c->Frames[1][0] == 0xA1 && c->Statuses == 1);
    for (i = 0; i < 2; ++i) { KCHECK((NST)oobOf(p[i])->Status == WKN_SUCCESS); NdisFreeBuffer(b[i]); NdisFreePacket(p[i]); }
    NdisFreePacketPool(pool);
    NdisFreeBufferPool(bpool);
    host->Release(1);
    removeAdapter(&r, 0);
    noLeaks();
}

/* Registration: 5.2 and 4.0 refused as a bad version, a short 5.0 or 5.1
 * and one without its required handlers as bad characteristics; 5.1 of its
 * length taken. */
static void sRegistration(void *x)
{
    CHARS c;
    PVOID w;
    (void)x;
    defaults();
    driver = kern_make_driver();
    NdisInitializeWrapper(&w, driver, NULL, NULL);
    mpCharacteristics(&c);
    c.MinorNdisVersion = 2;
    KCHECK(NdisMRegisterMiniport(w, (PVOID)1, 0) == WKN_BAD_CHARACTERISTICS);
    KCHECK(NdisMRegisterMiniport(w, (PVOID)1, 1) == WKN_BAD_CHARACTERISTICS);
    KCHECK(NdisMRegisterMiniport(w, &c, 0x7C) == WKN_BAD_VERSION);
    c.MinorNdisVersion = 1;
    KCHECK(NdisMRegisterMiniport(w, &c, 0x6C) == WKN_BAD_CHARACTERISTICS);
    KCHECK(NdisMRegisterMiniport(w, &c, 0x60) == WKN_BAD_CHARACTERISTICS);
    c.MajorNdisVersion = 4; c.MinorNdisVersion = 0;
    KCHECK(NdisMRegisterMiniport(w, &c, 0x48) == WKN_BAD_VERSION);
    c.MajorNdisVersion = 5;
    KCHECK(NdisMRegisterMiniport(w, &c, 0x50) == WKN_BAD_CHARACTERISTICS);
    c.HaltHandler = NULL;
    KCHECK(NdisMRegisterMiniport(w, &c, 0x60) == WKN_BAD_CHARACTERISTICS);
    mpCharacteristics(&c);
    c.ResetHandler = NULL;               /* required in NDIS 5 */
    KCHECK(NdisMRegisterMiniport(w, &c, 0x60) == WKN_BAD_CHARACTERISTICS);
    c.MinorNdisVersion = 1;
    KCHECK(NdisMRegisterMiniport(w, &c, 0x7C) == WKN_BAD_CHARACTERISTICS);
    mpCharacteristics(&c);
    c.MinorNdisVersion = 1;
    KCHECK(NdisMRegisterMiniport(w, &c, 0x7C) == WKN_SUCCESS);
}

/* Sends pending in the miniport, completed by another
 * processor at any point after the handler; each completed once, and the
 * removal not held by a send counted twice. */
static NST pendSend(MPA *a, WKN_PACKET *p) { (void)a; (void)p; return WKN_PENDING; }
/* The send scenarios run again with the miniport's SendPacketsHandler. */
static int sendPacketsVariant;
static void completerBody(void *x)
{
    MPA *a = x;
    while (!a->Stop) {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        while (mpCompleteSend(a, WKN_SUCCESS)) ;
        KeLowerIrql(old);
        kern_sleep(1);
    }
}
static void sSendRace(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    int i, t;
    (void)x;
    defaults();
    conf.OnSend = pendSend;
    conf.SendPackets = sendPacketsVariant;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    t = kern_spawn(completerBody, r.A, "device");
    for (i = 1; i <= 12; ++i) KCHECK(sendFrame(c, (unsigned)i, (unsigned char)i));
    for (i = 1; i <= 12; ++i) KCHECK(awaitDone(c, (unsigned)i, 2000));
    host->Release(1);
    removeAdapter(&r, 1);
    while (!kern_done(t)) kern_sleep(1);
    noLeaks();
}

/* A deserialized miniport's send refused for
 * resources is final, and the sends after it still go. */
static NST refuseFirst(MPA *a, WKN_PACKET *p) { (void)p; return a->SendCalls == 1 ? WKN_RESOURCES : WKN_SUCCESS; }
static void sDeserializedResources(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    (void)x;
    defaults();
    conf.Attributes = DESERIALIZE;
    conf.OnSend = refuseFirst;
    conf.SendPackets = sendPacketsVariant;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    KCHECK(sendFrame(c, 1, 1) && sendFrame(c, 2, 2));
    KCHECK(awaitDone(c, 1, 1000) && c->Status[(ULONG_PTR)cookie(c, 1)] == WKN_RESOURCES);
    KCHECK(awaitDone(c, 2, 1000) && c->Status[(ULONG_PTR)cookie(c, 2)] == WKN_SUCCESS);
    KCHECK(r.A->SendCalls == 2);
    host->Release(1);
    removeAdapter(&r, 0);
    noLeaks();
}

/* A serialized miniport's handlers one at a time,
 * timers, hang checks and resets included, from several processors; and
 * work queued while one runs not lost (the last send still goes). */
static BOOLEAN hungSometimes(MPA *a) { return (a->Hangs % 3) == 0; }
static void trafficBody(void *x)
{
    CLIENT *c = &clients[0];
    unsigned base = (unsigned)(ULONG_PTR)x, i;
    unsigned long d, n;
    static ULONG spd[2];
    for (i = 0; i < 8; ++i) {
        sendFrame(c, base + i, (unsigned char)i);
        host->Request(c->Handle, 0, OID_SPEED, &spd[base & 1], sizeof(ULONG), &d, &n, cookie(c, base + 100 + i));
        if (i == 3) host->Reset(c->Handle);
        kern_sleep(1);
    }
}
static void sSerialized(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    int t1, t2;
    unsigned i;
    (void)x;
    defaults();
    conf.Timer = 1;
    conf.HangSeconds = 1;
    conf.OnHang = hungSometimes;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    t1 = kern_spawn(trafficBody, (void *)(ULONG_PTR)1, "translator");
    kern_sleep(1500);
    t2 = kern_spawn(trafficBody, (void *)(ULONG_PTR)20, "translator2");
    while (!kern_done(t1) || !kern_done(t2)) kern_sleep(1);
    for (i = 0; i < 8; ++i) KCHECK(awaitDone(c, 1 + i, 3000) && awaitDone(c, 20 + i, 3000));
    for (i = 0; i < 8; ++i) KCHECK(awaitDone(c, 101 + i, 3000) && awaitDone(c, 120 + i, 3000));
    KCHECK(r.A->TimerRuns > 0 && r.A->Hangs > 0);
    KCHECK(sendFrame(c, 50, 0x50) && awaitDone(c, 50, 3000));
    host->Release(1);
    removeAdapter(&r, 0);
    noLeaks();
}

/* Removal while the miniport
 * completes sends, indicates status and receives and runs its timer from
 * other processors: nothing touched after it is freed, one halt after the
 * last send, no callback after Withdrawn. */
static void busyDevice(void *x)
{
    MPA *a = x;
    unsigned char h[14], la[46];
    memset(h, 0xEE, sizeof(h));
    memset(la, 0x77, sizeof(la));
    while (!a->Stop) {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        mpCompleteSend(a, WKN_SUCCESS);
        ((void (*)(PVOID, NST, PVOID, UINT))a->Block->StatusHandler)(a->Handle, WKN_MEDIA_CONNECT, NULL, 0);
        ((void (*)(PVOID))a->Block->StatusCompleteHandler)(a->Handle);
        ((void (*)(PVOID, PVOID, PCHAR, PVOID, UINT, PVOID, UINT, UINT))a->Block->EthRxIndicateHandler)(
            a->Block->EthDB, NULL, (PCHAR)h, h, 14, la, 46, 46);
        ((void (*)(PVOID))a->Block->EthRxCompleteHandler)(a->Block->EthDB);
        KeLowerIrql(old);
        kern_sleep(1);
    }
}
static void removerBody(void *x) { RIG *r = x; removeAdapter(r, 1); }
static void sRemovalRace(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    int dev, rem;
    unsigned i;
    (void)x;
    defaults();
    conf.OnSend = pendSend;
    conf.Timer = 1;
    conf.HangSeconds = 1;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    dev = kern_spawn(busyDevice, r.A, "device");
    for (i = 1; i <= 6; ++i) sendFrame(c, i, (unsigned char)i);
    kern_sleep(1 + (unsigned)(kern_now() % 5));
    rem = kern_spawn(removerBody, &r, "pnp");
    for (i = 7; i <= 30 && !kern_done(rem); ++i) { sendFrame(c, i, (unsigned char)i); kern_sleep(1); }
    while (!kern_done(rem) || !kern_done(dev)) kern_sleep(1);
    KCHECK(c->Withdrawn == 1);
    host->Release(1);
    noLeaks();
}

/* Two receives made whole by transfers pending at
 * once, completed the other way round, and a third by a transfer finished
 * at once: each frame whole and its own. */
static void sTransfers(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    unsigned char h[14], la[16];
    WKN_PACKET *first = NULL, *second = NULL;
    int i;
    (void)x;
    defaults();
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    memset(r.A->Payload[1], 0x11, 64);
    memset(r.A->Payload[2], 0x22, 64);
    memset(h, 0xEE, sizeof(h));
    memset(la, 0x33, sizeof(la));
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        ((void (*)(PVOID, PVOID, PCHAR, PVOID, UINT, PVOID, UINT, UINT))r.A->Block->EthRxIndicateHandler)(
            r.A->Block->EthDB, (PVOID)(ULONG_PTR)0x101, (PCHAR)h, h, 14, la, 16, 60);
        ((void (*)(PVOID, PVOID, PCHAR, PVOID, UINT, PVOID, UINT, UINT))r.A->Block->EthRxIndicateHandler)(
            r.A->Block->EthDB, (PVOID)(ULONG_PTR)0x102, (PCHAR)h, h, 14, la, 16, 60);
        KeLowerIrql(old);
    }
    KCHECK(r.A->TransfersPending == 2);
    first = r.A->Td[0];
    second = r.A->Td[1];
    KCHECK(first && second && first != second);
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        mpCompleteTransfer(r.A, second, 44);
        mpCompleteTransfer(r.A, first, 44);
        KeLowerIrql(old);
    }
    for (i = 0; i < 1000 && c->Receives < 2; ++i) kern_sleep(1);
    KCHECK(c->Receives == 2);
    KCHECK(c->Frames[0][14] == 0x33 && c->Frames[0][30] == 0x22);
    KCHECK(c->Frames[1][14] == 0x33 && c->Frames[1][30] == 0x11);
    /* A third finished by the transfer handler itself. */
    memset(r.A->Payload[3], 0x44, 64);
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        ((void (*)(PVOID, PVOID, PCHAR, PVOID, UINT, PVOID, UINT, UINT))r.A->Block->EthRxIndicateHandler)(
            r.A->Block->EthDB, (PVOID)(ULONG_PTR)0x003, (PCHAR)h, h, 14, la, 16, 60);
        KeLowerIrql(old);
    }
    for (i = 0; i < 1000 && c->Receives < 3; ++i) kern_sleep(1);
    KCHECK(c->Receives == 3);
    KCHECK(c->Frames[2][14] == 0x33 && c->Frames[2][30] == 0x44);
    /* A fourth completed by the miniport inside its transfer handler, which
     * then answers pending; a fifth completed there and answered at once as
     * well: each frame given once. */
    memset(r.A->Payload[4], 0x55, 64);
    memset(r.A->Payload[5], 0x66, 64);
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        ((void (*)(PVOID, PVOID, PCHAR, PVOID, UINT, PVOID, UINT, UINT))r.A->Block->EthRxIndicateHandler)(
            r.A->Block->EthDB, (PVOID)(ULONG_PTR)0x204, (PCHAR)h, h, 14, la, 16, 60);
        ((void (*)(PVOID, PVOID, PCHAR, PVOID, UINT, PVOID, UINT, UINT))r.A->Block->EthRxIndicateHandler)(
            r.A->Block->EthDB, (PVOID)(ULONG_PTR)0x405, (PCHAR)h, h, 14, la, 16, 60);
        KeLowerIrql(old);
    }
    for (i = 0; i < 1000 && c->Receives < 5; ++i) kern_sleep(1);
    kern_sleep(5);
    KCHECK(c->Receives == 5);
    KCHECK(c->Frames[3][30] == 0x55 && c->Frames[4][30] == 0x66);
    host->Release(1);
    removeAdapter(&r, 0);
    noLeaks();
}

/* Packet indications from
 * two processors at once, each frame whole and its own; a deserialized
 * miniport's packets given back by its return handler once each, only after
 * the host has finished with them (the miniport reuses a buffer the moment
 * it is returned), and never a packet it marked resources; a serialized
 * miniport's by the status it reads on return. NDIS 5 gives a deserialized
 * miniport a packet back only through its return handler, at no promised
 * point after the indication returns. */
typedef struct { MPA *A; int Id; PVOID Pool, Buffers; } INDICATOR;
static void indicatorBody(void *x)
{
    INDICATOR *in = x;
    MPA *a = in->A;
    WKN_PACKET *p[3];
    PMDL b[3];
    static unsigned char data[2][3][60];
    NST s;
    int round, i;
    for (round = 0; round < 4; ++round) {
        for (i = 0; i < 3; ++i) {
            memset(data[in->Id][i], 0x40 + in->Id * 16 + i, 60);
            NdisAllocatePacket(&s, &p[i], in->Pool);
            KCHECK(s == WKN_SUCCESS);
            NdisAllocateBuffer(&s, &b[i], in->Buffers, data[in->Id][i], 60);
            p[i]->Private.Head = p[i]->Private.Tail = b[i];
            p[i]->Private.Count = 1;
            p[i]->Private.TotalLength = 60;
            p[i]->MiniportReserved[0] = (UCHAR)in->Id;
            p[i]->MiniportReserved[1] = 1;
            oobOf(p[i])->Status = (long)(i == 2 ? WKN_RESOURCES : WKN_SUCCESS);
        }
        {
            KIRQL old;
            if (round & 1) KeRaiseIrql(DISPATCH_LEVEL, &old);
            a->Indicating[in->Id] = 1;
            ((void (*)(PVOID, WKN_PACKET **, UINT))a->Block->PacketIndicateHandler)(a->Handle, p, 3);
            a->Indicating[in->Id] = 0;
            if (round & 1) KeLowerIrql(old);
        }
        /* Resources: ours on return. Others: a serialized miniport's on return
         * by their status; a deserialized one's once returned. */
        for (i = 0; i < 3; ++i) {
            if (i == 2) p[i]->MiniportReserved[1] = 2;
            else if (!(a->Conf.Attributes & DESERIALIZE)) {
                KCHECK((NST)oobOf(p[i])->Status == WKN_SUCCESS);
                p[i]->MiniportReserved[1] = 2;
            }
        }
        for (i = 0; i < 3; ++i) {
            unsigned w = 0;
            while (p[i]->MiniportReserved[1] != 2 && w++ < 2000) kern_sleep(1);
            KCHECK(p[i]->MiniportReserved[1] == 2);
            NdisFreeBuffer(b[i]);
            NdisFreePacket(p[i]);
        }
    }
}
static void indications(int deserialized)
{
    RIG r;
    CLIENT *c = &clients[0];
    INDICATOR in[2];
    int t[2], i;
    NST s;
    defaults();
    conf.Attributes = deserialized ? DESERIALIZE : 0;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    for (i = 0; i < 2; ++i) {
        in[i].A = r.A;
        in[i].Id = i;
        NdisAllocatePacketPool(&s, &in[i].Pool, 8, 16);
        NdisAllocateBufferPool(&s, &in[i].Buffers, 8);
        t[i] = kern_spawn(indicatorBody, &in[i], i ? "device2" : "device1");
    }
    while (!kern_done(t[0]) || !kern_done(t[1])) kern_sleep(1);
    for (i = 0; i < 1000 && c->Receives < 24; ++i) kern_sleep(1);
    KCHECK(c->Receives == 24);
    for (i = 0; i < 16; ++i) {
        unsigned char v = c->Frames[i][0];
        KCHECK(v >= 0x40 && v < 0x60 && c->Frames[i][59] == v);
    }
    KCHECK(r.A->Returns == (deserialized ? 16u : 0u));
    for (i = 0; i < 2; ++i) { NdisFreePacketPool(in[i].Pool); NdisFreeBufferPool(in[i].Buffers); }
    host->Release(1);
    removeAdapter(&r, 0);
    noLeaks();
}
static void sSendRacePackets(void *x) { sendPacketsVariant = 1; sSendRace(x); }
static void sDeserializedResourcesPackets(void *x) { sendPacketsVariant = 1; sDeserializedResources(x); }
static void sLifecycle(void *x);
static void sLifecyclePackets(void *x) { sendPacketsVariant = 1; sLifecycle(x); }
static void sIndicationsDeserialized(void *x) { (void)x; indications(1); }
static void sIndicationsSerialized(void *x) { (void)x; indications(0); }

/* An adapter withdrawn and one of the same address
 * started again: the instance gets Withdrawn, then Returned with a new
 * handle that works; the old handle is refused. */
static void sReclaim(void *x)
{
    RIG r1, r2;
    CLIENT *c = &clients[0];
    void *old;
    unsigned i;
    (void)x;
    defaults();
    loadMiniport();
    startAdapter(&r1);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    old = c->Handle;
    removeAdapter(&r1, 1);
    KCHECK(c->Withdrawn == 1);
    startAdapter(&r2);
    for (i = 0; i < 1000 && !c->Returned; ++i) kern_sleep(1);   /* delivered by the new adapter's loop */
    KCHECK(c->Returned == 1 && !c->Withdrawn && c->Handle);
    KCHECK(sendFrame(c, 1, 0x61) && awaitDone(c, 1, 1000));
    KCHECK(r2.A->SentCount == 1 && r2.A->Sent[0][0] == 0x61);
    {
        WKN_PIECE piece;
        unsigned char f[60];
        memset(f, 0, sizeof(f));
        piece.Data = f;
        piece.Length = 60;
        if (old != c->Handle) KCHECK(host->Send(old, &piece, 1, cookie(c, 2)) == WKN_ADAPTER_REMOVED);
    }
    host->Release(1);
    removeAdapter(&r2, 0);
    noLeaks();
}

/* Timers initialised again and again leave nothing
 * behind once their adapter is gone. */
static void plainTimer(PVOID d, PVOID c, PVOID a, PVOID b) { (void)d; (void)a; (void)b; ++*(unsigned *)c; }
static void timersInit(MPA *a, PVOID config)
{
    static WKN_NDIS_TIMER t;
    static unsigned fired;
    int i;
    BOOLEAN cancelled;
    (void)config;
    for (i = 0; i < 10; ++i) NdisInitializeTimer(&t, (PVOID)plainTimer, &fired);
    NdisSetTimer(&t, 5);
    kern_sleep(10);
    KCHECK(fired == 1);
    NdisSetTimer(&t, 5);
    NdisCancelTimer(&t, &cancelled);
    KCHECK(cancelled);
    NdisSetPeriodicTimer(&t, 5);
    kern_sleep(20);
    KCHECK(fired == 2);
    for (i = 0; i < 10; ++i) NdisMInitializeTimer(&a->Timer, a->Handle, (PVOID)mpTimer, a);
}
static void sTimers(void *x)
{
    RIG r;
    (void)x;
    defaults();
    conf.OnInitialize = timersInit;
    loadMiniport();
    startAdapter(&r);
    removeAdapter(&r, 0);
    noLeaks();
}

/* Packets the host allocates are marked
 * allocated by NDIS; contiguous and noncached memory refused. */
static void sPacketsMemory(void *x)
{
    PVOID pool, p;
    WKN_PACKET *pk;
    NST s;
    PHYSICAL_ADDRESS hi;
    (void)x;
    defaults();
    loadMiniport();
    NdisAllocatePacketPool(&s, &pool, 2, 8);
    NdisAllocatePacket(&s, &pk, pool);
    KCHECK(s == WKN_SUCCESS && (pk->Private.NdisPacketFlags & 0x80));
    NdisFreePacket(pk);
    NdisFreePacketPool(pool);
    hi.QuadPart = -1;
    p = (PVOID)1;
    KCHECK(NdisAllocateMemory(&p, 64, 1, hi) != WKN_SUCCESS && p == NULL);
    p = (PVOID)1;
    KCHECK(NdisAllocateMemory(&p, 64, 2, hi) != WKN_SUCCESS && p == NULL);
    KCHECK(NdisAllocateMemory(&p, 64, 0, hi) == WKN_SUCCESS && p);
    NdisFreeMemory(p, 64, 0);
    KCHECK(NdisAllocateMemoryWithTag(&p, 64, 0x12345678) == WKN_SUCCESS && p);
    NdisFreeMemory(p, 64, 0);
    p = (PVOID)1;
    kern_fail_pool_after(1);
    KCHECK(NdisAllocateMemoryWithTag(&p, 64, 0x12345678) == WKN_FAILURE && !p);
    {
        char bytes[12];
        PMDL mdl = (PMDL)1;
        kern_fail_mdl();
        NdisAllocateBuffer(&s, &mdl, NULL, bytes, sizeof(bytes));
        KCHECK(s == WKN_FAILURE && !mdl);
        NdisAllocateBuffer(&s, &mdl, NULL, bytes, sizeof(bytes));
        KCHECK(s == WKN_SUCCESS && mdl && mdl->ByteCount == sizeof(bytes));
        NdisFreeBuffer(mdl);
    }
    noLeaks();
}

/* Configuration types kept,
 * strings of any length read and written whole, nothing cut short. */
void kern_host_netcfg(PDEVICE_OBJECT device, WCHAR expected[39]);
static WCHAR configInstanceId[39];
static PDEVICE_OBJECT configPdo;
NTSTATUS NTAPI DllInitialize(PUNICODE_STRING path);
VOID NTAPI WkNdisSetBootLevels(ULONG cap, ULONG ignore);
unsigned WkNdisAccepted(void);
static void configInit(MPA *a, PVOID config)
{
    NST s;
    PVOID h;
    CPARAM *p, *first, w;
    UNICODE_STRING k;
    static WCHAR big[400];
    static WCHAR separated[] = L"00-aa-FF-1b";
    static WCHAR odd[] = L"001";
    static WCHAR invalid[] = L"0200000000ABZZ";
    static WCHAR badSeparator[] = L"00--ff";
    static WCHAR overflow[] = L"4294967296";
    static const UCHAR blob[] = { 1, 0, 3, 4 }, updated[] = { 0, 0xFE, 0xFF };
    static UCHAR large[4097];
    PVOID firstAddress;
    static WCHAR got[400];
    ULONG type, length = sizeof(got);
    UINT n;
    PVOID addr;
    unsigned i;
    (void)a;
    NdisOpenConfiguration(&s, &h, config);
    KCHECK(s == WKN_SUCCESS);
    RtlInitUnicodeString(&k, L"NetCfgInstanceId");
    NdisReadConfiguration(&s, (PVOID *)&p, h, &k, 2);
    KCHECK(s == WKN_SUCCESS && p && p->Type == 2 &&
           p->Data.String.Length == sizeof(configInstanceId) - sizeof(WCHAR) &&
           !memcmp(p->Data.String.Buffer, configInstanceId, sizeof(configInstanceId)));
    RtlInitUnicodeString(&k, L"Long");
    NdisReadConfiguration(&s, (PVOID *)&p, h, &k, 2);
    KCHECK(s == WKN_SUCCESS && p->Type == 2 && p->Data.String.Length == 300 * 2 && p->Data.String.Buffer[299] == 'x');
    RtlInitUnicodeString(&k, L"Multi");
    NdisReadConfiguration(&s, (PVOID *)&p, h, &k, 3);
    KCHECK(s == WKN_SUCCESS && p->Type == 3 && p->Data.String.Buffer[0] == 'a' && p->Data.String.Buffer[2] == 'b');
    RtlInitUnicodeString(&k, L"Number");
    NdisReadConfiguration(&s, (PVOID *)&p, h, &k, 0);
    KCHECK(s == WKN_SUCCESS && p->Type == 0 && p->Data.Integer == 1234);
    RtlInitUnicodeString(&k, L"Hex");
    NdisReadConfiguration(&s, (PVOID *)&p, h, &k, 1);
    KCHECK(s == WKN_SUCCESS && p->Data.Integer == 0x1F);
    RtlInitUnicodeString(&k, L"Blob");
    NdisReadConfiguration(&s, (PVOID *)&first, h, &k, 4);
    KCHECK(s == WKN_SUCCESS && first->Type == 4 && first->Data.Binary.Length == sizeof(blob));
    KCHECK(!memcmp(first->Data.Binary.Buffer, blob, sizeof(blob)));
    w.Type = 4;
    w.Data.Binary.Length = sizeof(updated);
    w.Data.Binary.Buffer = (PVOID)updated;
    NdisWriteConfiguration(&s, h, &k, (ULONG *)&w);
    KCHECK(s == WKN_SUCCESS);
    NdisReadConfiguration(&s, (PVOID *)&p, h, &k, 4);
    KCHECK(s == WKN_SUCCESS && p->Type == 4 && p->Data.Binary.Length == sizeof(updated));
    KCHECK(!memcmp(p->Data.Binary.Buffer, updated, sizeof(updated)));
    KCHECK(!memcmp(first->Data.Binary.Buffer, blob, sizeof(blob)));
    w.Data.Binary.Buffer = NULL;
    NdisWriteConfiguration(&s, h, &k, (ULONG *)&w);
    KCHECK(s == WKN_FAILURE);
    w.Data.Binary.Length = sizeof(large);
    w.Data.Binary.Buffer = large;
    NdisWriteConfiguration(&s, h, &k, (ULONG *)&w);
    KCHECK(s == WKN_RESOURCES);
    w.Type = 5;
    NdisWriteConfiguration(&s, h, &k, (ULONG *)&w);
    KCHECK(s == WKN_NOT_SUPPORTED);
    w.Type = 4;
    for (i = 1; i <= 2; ++i) {
        kern_fail_pool_after(i);
        p = (CPARAM *)1;
        NdisReadConfiguration(&s, (PVOID *)&p, h, &k, 4);
        KCHECK(s == WKN_RESOURCES && p == (CPARAM *)1);   /* a failure leaves it, as Windows */
    }
    w.Data.Binary.Length = 0;
    w.Data.Binary.Buffer = NULL;
    NdisWriteConfiguration(&s, h, &k, (ULONG *)&w);
    KCHECK(s == WKN_SUCCESS);
    NdisReadConfiguration(&s, (PVOID *)&p, h, &k, 4);
    KCHECK(s == WKN_SUCCESS && p->Type == 4 && !p->Data.Binary.Length);
    RtlInitUnicodeString(&k, L"Overflow");
    kern_reg_set(configPdo, "Overflow", REG_SZ, overflow, sizeof(overflow));
    p = (CPARAM *)2;
    NdisReadConfiguration(&s, (PVOID *)&p, h, &k, 0);
    KCHECK(s == WKN_FAILURE && p == (CPARAM *)2);
    RtlInitUnicodeString(&k, L"Long");
    NdisReadConfiguration(&s, (PVOID *)&p, h, &k, 4);
    KCHECK(s == WKN_FAILURE && p == (CPARAM *)2);
    NdisReadConfiguration(&s, (PVOID *)&p, h, &k, 0);
    KCHECK(s != WKN_SUCCESS);
    for (i = 0; i < 350; ++i) big[i] = (WCHAR)('A' + i % 26);
    w.Type = 2;
    w.Data.String.Buffer = big;
    w.Data.String.Length = 350 * 2;
    w.Data.String.MaximumLength = 350 * 2;
    RtlInitUnicodeString(&k, L"Written");
    NdisWriteConfiguration(&s, h, &k, (ULONG *)&w);
    KCHECK(s == WKN_SUCCESS);
    KCHECK(kern_reg_get(configPdo, "Written", &type, got, &length));
    KCHECK(type == REG_SZ && length == 351 * 2 && got[349] == big[349] && got[350] == 0);
    NdisReadNetworkAddress(&s, &addr, &n, h);
    KCHECK(s == WKN_SUCCESS && n == 6 && ((PUCHAR)addr)[5] == 0xAB);
    firstAddress = addr;
    kern_reg_set(configPdo, "NetworkAddress", REG_SZ, separated, sizeof(separated));
    NdisReadNetworkAddress(&s, &addr, &n, h);
    KCHECK(s == WKN_SUCCESS && n == 4 && !memcmp(addr, "\x00\xAA\xFF\x1B", n));
    KCHECK(addr != firstAddress && ((PUCHAR)firstAddress)[5] == 0xAB);
    for (i = 1; i <= 2; ++i) {
        kern_fail_pool_after(i);
        NdisReadNetworkAddress(&s, &addr, &n, h);
        KCHECK(s == WKN_FAILURE && !addr && !n);
    }
    kern_reg_set(configPdo, "NetworkAddress", REG_SZ, odd, sizeof(odd));
    NdisReadNetworkAddress(&s, &addr, &n, h);
    KCHECK(s == WKN_FAILURE && !addr && !n);
    kern_reg_set(configPdo, "NetworkAddress", REG_SZ, invalid, sizeof(invalid));
    NdisReadNetworkAddress(&s, &addr, &n, h);
    KCHECK(s == WKN_FAILURE && !addr && !n);
    kern_reg_set(configPdo, "NetworkAddress", REG_SZ, badSeparator, sizeof(badSeparator));
    NdisReadNetworkAddress(&s, &addr, &n, h);
    KCHECK(s == WKN_FAILURE && !addr && !n);
    kern_reg_set(configPdo, "NetworkAddress", REG_BINARY, blob, sizeof(blob));
    NdisReadNetworkAddress(&s, &addr, &n, h);
    KCHECK(s == WKN_FAILURE && !addr && !n);
    NdisCloseConfiguration(h);
}
/* Design record 0117, section 4: with NDIS 6.20 saved, an NDIS 5 miniport
 * is told 5.1 by NdisGetVersion, and the NdisVersion keyword of its own
 * handles, the root and its subkeys opened by name and by index, is the
 * registry's: a value stored there is returned as stored in each numeric
 * format (REG_DWORD; REG_SZ read as decimal and as hexadecimal), and a
 * keyword not stored fails. The kit answers the keyword itself only on the
 * NDIS 6 layer's handles, with the saved level, whatever is stored. */
void NdisOpenConfigurationKeyByName(NST *s, PVOID h, PUNICODE_STRING name, PVOID *subkey);
void NdisOpenConfigurationKeyByIndex(NST *s, PVOID h, ULONG index, PUNICODE_STRING name, PVOID *subkey);
static PDEVICE_OBJECT keywordPdo;
static const WCHAR keywordDecimal[] = L"393236", keywordHex[] = L"60014";
static const ULONG keyword620 = 0x00060014U, roamStored = 70;
static void keywordRead(PVOID h, ULONG type, NST want, ULONG value)
{
    NST s;
    CPARAM *p = (CPARAM *)1;
    UNICODE_STRING k;
    RtlInitUnicodeString(&k, L"NdisVersion");
    NdisReadConfiguration(&s, (PVOID *)&p, h, &k, type);
    KCHECK(s == want && (want != WKN_SUCCESS ? p == (CPARAM *)1 : (p && p->Type == type && p->Data.Integer == value)));
}
/* RegROAMSensitiveLevel (record 0143): 127 on the layer's handles, the stored
 * value on an NDIS 5 miniport's. */
static void roamRead(PVOID h, ULONG type, ULONG value, const WCHAR *name)
{
    NST s;
    CPARAM *p = (CPARAM *)1;
    UNICODE_STRING k;
    RtlInitUnicodeString(&k, name);
    NdisReadConfiguration(&s, (PVOID *)&p, h, &k, type);
    KCHECK(s == WKN_SUCCESS && p && p->Type == type && p->Data.Integer == value);
}
/* The stored form of each subkey: none, a DWORD, decimal and hex text. */
static void keywordSubkey(PVOID sub, const WCHAR *name, ULONG nameBytes)
{
    if (nameBytes == sizeof(L"Empty") - sizeof(WCHAR) && !memcmp(name, L"Empty", nameBytes)) {
        keywordRead(sub, 0, WKN_FAILURE, 0);
        keywordRead(sub, 1, WKN_FAILURE, 0);
    } else if (nameBytes == sizeof(L"Dword") - sizeof(WCHAR) && !memcmp(name, L"Dword", nameBytes)) {
        keywordRead(sub, 0, WKN_SUCCESS, 0x00060014U);
        keywordRead(sub, 1, WKN_SUCCESS, 0x00060014U);
    } else if (nameBytes == sizeof(L"Decimal") - sizeof(WCHAR) && !memcmp(name, L"Decimal", nameBytes)) {
        keywordRead(sub, 0, WKN_SUCCESS, 393236U);
        keywordRead(sub, 1, WKN_SUCCESS, 0x393236U);
    } else if (nameBytes == sizeof(L"Hex") - sizeof(WCHAR) && !memcmp(name, L"Hex", nameBytes)) {
        keywordRead(sub, 0, WKN_SUCCESS, 60014U);
        keywordRead(sub, 1, WKN_SUCCESS, 0x00060014U);
    } else {
        KCHECK(!"a subkey of the keyword rig");
    }
}
static void keywordInit(MPA *a, PVOID config)
{
    static const WCHAR *const names[] = { L"Empty", L"Dword", L"Decimal", L"Hex" };
    static const char hostPath[] = "\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WDMHOST";
    static const WCHAR hostPathW[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WDMHOST";
    static const ULONG stored51 = 0x00050001U;
    NST s;
    PVOID h, sub, layer;
    UNICODE_STRING k, name, path;
    unsigned i, j, seen = 0;
    (void)a;
    WkNdisSetBootLevels(0x614, 0);
    KCHECK(DllInitialize(NULL) == STATUS_SUCCESS && NdisGetVersion() == 0x00050001U &&
           WkNdisAccepted() == 0x501 && WkNdisRouteA2()->Version() == 0x614);
    NdisOpenConfiguration(&s, &h, config);
    KCHECK(s == WKN_SUCCESS);
    /* The root handle: not stored, then stored in each format. */
    keywordRead(h, 0, WKN_FAILURE, 0);
    keywordRead(h, 1, WKN_FAILURE, 0);
    kern_reg_set(keywordPdo, "NdisVersion", REG_DWORD, &keyword620, sizeof(keyword620));
    keywordRead(h, 0, WKN_SUCCESS, 0x00060014U);
    keywordRead(h, 1, WKN_SUCCESS, 0x00060014U);
    kern_reg_set(keywordPdo, "NdisVersion", REG_SZ, keywordDecimal, sizeof(keywordDecimal));
    keywordRead(h, 0, WKN_SUCCESS, 393236U);
    keywordRead(h, 1, WKN_SUCCESS, 0x393236U);
    kern_reg_set(keywordPdo, "NdisVersion", REG_SZ, keywordHex, sizeof(keywordHex));
    keywordRead(h, 0, WKN_SUCCESS, 60014U);
    keywordRead(h, 1, WKN_SUCCESS, 0x00060014U);
    kern_reg_set(keywordPdo, "RegROAMSensitiveLevel", REG_DWORD, &roamStored, sizeof(roamStored));
    roamRead(h, 0, 70, L"RegROAMSensitiveLevel");
    roamRead(h, 1, 70, L"RegROAMSensitiveLevel");
    /* Its subkeys, by name and by index. */
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        RtlInitUnicodeString(&k, names[i]);
        NdisOpenConfigurationKeyByName(&s, h, &k, &sub);
        KCHECK(s == WKN_SUCCESS && sub);
        if (s != WKN_SUCCESS) continue;
        keywordSubkey(sub, k.Buffer, k.Length);
        NdisCloseConfiguration(sub);
    }
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        NdisOpenConfigurationKeyByIndex(&s, h, i, &name, &sub);
        KCHECK(s == WKN_SUCCESS && sub && name.Buffer);
        if (s != WKN_SUCCESS) continue;
        for (j = 0; j < sizeof(names) / sizeof(names[0]); ++j) {
            RtlInitUnicodeString(&k, names[j]);
            if (RtlEqualUnicodeString(&k, &name, FALSE)) seen |= 1u << j;
        }
        keywordSubkey(sub, name.Buffer, name.Length);
        NdisCloseConfiguration(sub);
    }
    KCHECK(seen == 15);
    NdisCloseConfiguration(h);
    /* The layer's handle: the saved level, over what is stored. */
    kern_host_key(hostPath);
    RtlInitUnicodeString(&path, hostPathW);
    KCHECK(WkNdisRouteA2()->OpenDriverKey(&path, &layer) == WKN_SUCCESS);
    keywordRead(layer, 0, WKN_SUCCESS, 0x00060014U);
    keywordRead(layer, 1, WKN_SUCCESS, 0x00060014U);
    kern_host_set("NdisVersion", REG_DWORD, &stored51, sizeof(stored51));
    keywordRead(layer, 0, WKN_SUCCESS, 0x00060014U);
    keywordRead(layer, 1, WKN_SUCCESS, 0x00060014U);
    roamRead(layer, 0, 127, L"RegROAMSensitiveLevel");   /* absent: still 127 */
    kern_host_set("RegROAMSensitiveLevel", REG_DWORD, &roamStored, sizeof(roamStored));
    roamRead(layer, 0, 127, L"regroamsensitivelevel");
    roamRead(layer, 1, 127, L"RegROAMSensitiveLevel");
    NdisCloseConfiguration(layer);
    kern_host_key(NULL);
    WkNdisSetBootLevels(0, 0);
    KCHECK(DllInitialize(NULL) == STATUS_SUCCESS && NdisGetVersion() == 0x00050001U &&
           WkNdisRouteA2()->Version() == 0);
}
static void sNdis6Keyword(void *x)
{
    RIG r;
    static const char *const subkeys[] = { "Empty", "Dword", "Decimal", "Hex" };
    unsigned i;
    (void)x;
    defaults();
    conf.OnInitialize = keywordInit;
    loadMiniport();
    r.Pdo = keywordPdo = kern_make_pdo();
    for (i = 0; i < sizeof(subkeys) / sizeof(subkeys[0]); ++i) kern_reg_subkey(r.Pdo, subkeys[i]);
    kern_reg_set(r.Pdo, "Dword\\NdisVersion", REG_DWORD, &keyword620, sizeof(keyword620));
    kern_reg_set(r.Pdo, "Decimal\\NdisVersion", REG_SZ, keywordDecimal, sizeof(keywordDecimal));
    kern_reg_set(r.Pdo, "Hex\\NdisVersion", REG_SZ, keywordHex, sizeof(keywordHex));
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, r.Pdo)));
    r.Fdo = r.Pdo->AttachedDevice;
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_START_DEVICE)));
    r.A = adapters[adapterCount - 1];
    removeAdapter(&r, 0);
    noLeaks();
}

static void sConfiguration(void *x)
{
    RIG r;
    static WCHAR text[301], multi[5] = { 'a', 0, 'b', 0, 0 }, num[5] = { '1', '2', '3', '4', 0 }, hex[3] = { '1', 'f', 0 };
    static WCHAR address[13] = { '0', '2', '0', '0', '0', '0', '0', '0', '0', '0', 'A', 'B', 0 };
    unsigned i;
    unsigned char blob[4] = { 1, 0, 3, 4 };
    (void)x;
    defaults();
    conf.OnInitialize = configInit;
    loadMiniport();
    /* The values go on the device before it starts: AddDevice below is the
     * rig's, so they are put on the next device made. */
    for (i = 0; i < 300; ++i) text[i] = 'x';
    text[300] = 0;
    {
        NTSTATUS st;
        r.Pdo = configPdo = kern_make_pdo();
        kern_host_netcfg(r.Pdo, configInstanceId);
        kern_reg_set(r.Pdo, "Long", REG_SZ, text, sizeof(text));
        kern_reg_set(r.Pdo, "Multi", REG_MULTI_SZ, multi, sizeof(multi));
        kern_reg_set(r.Pdo, "Number", REG_SZ, num, sizeof(num));
        kern_reg_set(r.Pdo, "Hex", REG_SZ, hex, sizeof(hex));
        kern_reg_set(r.Pdo, "Blob", REG_BINARY, blob, sizeof(blob));
        kern_reg_set(r.Pdo, "NetworkAddress", REG_SZ, address, sizeof(address));
        st = driver->DriverExtension->AddDevice(driver, r.Pdo);
        KCHECK(NT_SUCCESS(st));
        r.Fdo = r.Pdo->AttachedDevice;
        KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_START_DEVICE)));
        r.A = adapters[adapterCount - 1];
    }
    removeAdapter(&r, 0);
    noLeaks();
}

/* Record 0069, section 10, where no host wrote it (Windows 95): WKNDIS
 * writes NetCfgInstanceId before the miniport's initialization reads it,
 * from the device's driver key name: the same name gives the same value,
 * another name another; a value already there is kept; with no driver key
 * name none is written. */
static WCHAR suppliedId[39];
static NST suppliedStatus;
static unsigned suppliedReads;
static void netcfgInit(MPA *a, PVOID config)
{
    NST s;
    PVOID h;
    CPARAM *p;
    UNICODE_STRING k;
    (void)a;
    ++suppliedReads;
    NdisOpenConfiguration(&s, &h, config);
    KCHECK(s == WKN_SUCCESS);
    RtlInitUnicodeString(&k, L"NetCfgInstanceId");
    NdisReadConfiguration(&s, (PVOID *)&p, h, &k, 2);
    suppliedStatus = s;
    if (s == WKN_SUCCESS) {
        KCHECK(p->Type == 2 && p->Data.String.Length == 38 * sizeof(WCHAR) && p->Data.String.Buffer);
        memcpy(suppliedId, p->Data.String.Buffer, 38 * sizeof(WCHAR));
    }
    NdisCloseConfiguration(h);
}
static void netcfgStart(RIG *r, const WCHAR *driverKey, const WCHAR *existing)
{
    NTSTATUS st;
    unsigned reads = suppliedReads, made = adapterCount;
    memset(suppliedId, 0, sizeof(suppliedId));
    suppliedStatus = WKN_FAILURE;
    r->Pdo = kern_make_pdo();                       /* a device of its own: no value left by another */
    if (driverKey) kern_driver_key_name(r->Pdo, driverKey);
    if (existing) kern_reg_set(r->Pdo, "NetCfgInstanceId", REG_SZ, existing, 39 * sizeof(WCHAR));
    st = driver->DriverExtension->AddDevice(driver, r->Pdo);
    KCHECK(NT_SUCCESS(st));
    r->Fdo = r->Pdo->AttachedDevice;
    KCHECK(NT_SUCCESS(kern_pnp(r->Fdo, IRP_MN_START_DEVICE)));
    KCHECK(suppliedReads == reads + 1 && adapterCount == made + 1);
    r->A = adapters[adapterCount - 1];
}
static void sNetCfgSupply(void *x)
{
    RIG r;
    static const WCHAR prefix[] = L"{574B4E44-4953-8000-";
    static const WCHAR kept[39] = L"{11111111-2222-3333-4444-555555555555}";
    WCHAR first[39], stored[39];
    ULONG type, length;
    unsigned i;
    (void)x;
    defaults();
    conf.OnInitialize = netcfgInit;
    loadMiniport();
    /* NT (no nodes asked for): the host's rule stands, nothing written. */
    netcfgStart(&r, L"USB\\0002", NULL);
    length = sizeof(stored);
    KCHECK(suppliedStatus != WKN_SUCCESS && !kern_reg_get(r.Pdo, "NetCfgInstanceId", &type, stored, &length));
    removeAdapter(&r, 0);
    WkNdisNodes();                                  /* Windows 95 */
    netcfgStart(&r, L"USB\\0002", NULL);
    KCHECK(suppliedStatus == WKN_SUCCESS && !memcmp(suppliedId, prefix, 20 * sizeof(WCHAR)));
    KCHECK(suppliedId[24] == '-' && suppliedId[37] == '}' &&
           (suppliedId[20] == '8' || suppliedId[20] == '9' || suppliedId[20] == 'A' || suppliedId[20] == 'B'));
    for (i = 20; i < 37; ++i)
        KCHECK(i == 24 || (suppliedId[i] >= '0' && suppliedId[i] <= '9') || (suppliedId[i] >= 'A' && suppliedId[i] <= 'F'));
    length = sizeof(stored);
    KCHECK(kern_reg_get(r.Pdo, "NetCfgInstanceId", &type, stored, &length) && type == REG_SZ &&
           length == sizeof(stored) && !stored[38] && !memcmp(stored, suppliedId, 38 * sizeof(WCHAR)));
    memcpy(first, suppliedId, sizeof(first));
    removeAdapter(&r, 0);
    netcfgStart(&r, L"usb\\0002", NULL);         /* the same name in another case: the same value */
    KCHECK(suppliedStatus == WKN_SUCCESS && !memcmp(first, suppliedId, 38 * sizeof(WCHAR)));
    removeAdapter(&r, 0);
    netcfgStart(&r, L"USB\\0003", NULL);
    KCHECK(suppliedStatus == WKN_SUCCESS && memcmp(first, suppliedId, 38 * sizeof(WCHAR)));
    removeAdapter(&r, 0);
    netcfgStart(&r, L"USB\\0002", kept);         /* the installer's value stays */
    KCHECK(suppliedStatus == WKN_SUCCESS && !memcmp(suppliedId, kept, 38 * sizeof(WCHAR)));
    removeAdapter(&r, 0);
    netcfgStart(&r, NULL, NULL);                    /* no name: nothing written, the read fails */
    length = sizeof(stored);
    KCHECK(suppliedStatus != WKN_SUCCESS && !kern_reg_get(r.Pdo, "NetCfgInstanceId", &type, stored, &length));
    removeAdapter(&r, 0);
    noLeaks();
}

/* The anchor, and \Device\WkNdis answering create
 * and close. */
static void sAnchor(void *x)
{
    PDEVICE_OBJECT d;
    (void)x;
    defaults();
    loadMiniport();
    KCHECK(WkNdisAnchor.Signature == WKN_SIGNATURE && WkNdisAnchor.Version >= 1 && WkNdisAnchor.Table);
    KCHECK(WkNdisAnchor.Table->Size >= sizeof(WKN_HOST_INTERFACE));
    d = kern_named("\\Device\\WkNdis");
    KCHECK(d && ((WKN_ANCHOR *)d->DeviceExtension)->Signature == WKN_SIGNATURE);
    KCHECK(kern_irp(d, IRP_MJ_CREATE, 0) == STATUS_SUCCESS);
    KCHECK(kern_irp(d, IRP_MJ_CLOSE, 0) == STATUS_SUCCESS);
    KCHECK(kern_irp(d, IRP_MJ_DEVICE_CONTROL, 0) == STATUS_INVALID_DEVICE_REQUEST);
}

/* A handle used after its adapter is gone, and calls
 * on it racing the removal: refused, never a fault. */
static void stormBody(void *x)
{
    CLIENT *c = x;
    unsigned i;
    unsigned long d, n;
    static ULONG v;
    for (i = 1; i <= 40; ++i) {
        sendFrame(c, i, (unsigned char)i);
        if (i % 4 == 0) host->Request(c->Handle, 0, OID_SPEED, &v, sizeof(v), &d, &n, cookie(c, 100 + i));
        if (i % 9 == 0) host->Reset(c->Handle);
    }
}
static void sStaleHandle(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    int t, rem;
    unsigned long d, n;
    ULONG v;
    (void)x;
    defaults();
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    t = kern_spawn(stormBody, c, "translator");
    kern_sleep((unsigned)(kern_now() % 3));
    rem = kern_spawn(removerBody, &r, "pnp");
    while (!kern_done(t) || !kern_done(rem)) kern_sleep(1);
    KCHECK(host->Request(c->Handle, 0, OID_SPEED, &v, sizeof(v), &d, &n, cookie(c, 200)) == WKN_ADAPTER_REMOVED);
    KCHECK(host->Reset(c->Handle) == WKN_ADAPTER_REMOVED);
    KCHECK(!sendFrame(c, 201, 1));
    host->Release(1);
    noLeaks();
}

/* A serialized miniport's send refused for resources
 * after the withdrawal began: the removal still ends, the send completed
 * once. */
static NST refuseLate(MPA *a, WKN_PACKET *p)
{
    unsigned i;
    (void)p;
    if (a->SendCalls != 1) return WKN_SUCCESS;
    for (i = 0; i < 400 && !clients[0].Withdrawn; ++i) kern_point();
    return WKN_RESOURCES;
}
static void sResourcesWithdrawn(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    int rem, taken;
    (void)x;
    defaults();
    conf.OnSend = refuseLate;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    rem = kern_spawn(removerBody, &r, "pnp");
    taken = sendFrame(c, 1, 1);
    while (!kern_done(rem)) kern_sleep(1);
    KCHECK(!taken || c->Done[(ULONG_PTR)cookie(c, 1)] == 1);
    host->Release(1);
    noLeaks();
}

/* Resources reported by another processor while the
 * handler that refuses for resources is still running: the send is given
 * again without any further notification. */
static void resourcesBody(void *x)
{
    MPA *a = x;
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    ((void (*)(PVOID))a->Block->SendResourcesHandler)(a->Handle);
    KeLowerIrql(old);
}
static int resourcesThread;
static NST refuseWhileSignalled(MPA *a, WKN_PACKET *p)
{
    unsigned i;
    (void)p;
    if (a->SendCalls != 1) return WKN_SUCCESS;
    resourcesThread = kern_spawn(resourcesBody, a, "device");
    for (i = 0; i < 2000 && !kern_done(resourcesThread); ++i) kern_point();
    return WKN_RESOURCES;
}
static void sResourcesWakeup(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    (void)x;
    defaults();
    conf.OnSend = refuseWhileSignalled;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    KCHECK(sendFrame(c, 1, 1));
    if (!awaitDone(c, 1, 5000)) kern_fail("a send refused for resources never given again after resources were reported");
    KCHECK(c->Status[(ULONG_PTR)cookie(c, 1)] == WKN_SUCCESS && r.A->SendCalls == 2);
    host->Release(1);
    removeAdapter(&r, 0);
    noLeaks();
}

/* Resets asked from two processors and by the hang
 * check at once, on a deserialized miniport whose resets pend: never two in
 * the miniport, each translator reset answered once, the removal not held. */
static NST pendReset(MPA *a, PBOOLEAN addressing) { (void)a; (void)addressing; return WKN_PENDING; }
static BOOLEAN alwaysHung(MPA *a) { (void)a; return TRUE; }
static void resetterBody(void *x)
{
    CLIENT *c = x;
    unsigned i;
    for (i = 0; i < 4; ++i) {
        unsigned long s = host->Reset(c->Handle);
        if (s == WKN_PENDING) ++c->Done[1000];
        else if (s != WKN_RESET_IN_PROGRESS && s != WKN_ADAPTER_REMOVED) kern_fail("reset answered %08lx", s);
        kern_sleep(300);                 /* across the one-second hang check */
    }
}
static void resetCompleter(void *x)
{
    MPA *a = x;
    while (!a->Stop) {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        mpCompleteReset(a, WKN_SUCCESS);
        KeLowerIrql(old);
        kern_sleep(2);
    }
}
static void sResetReservation(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    int t1, t2, dev;
    unsigned i;
    (void)x;
    defaults();
    conf.Attributes = DESERIALIZE;
    conf.OnReset = pendReset;
    conf.OnHang = alwaysHung;
    conf.HangSeconds = 1;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    dev = kern_spawn(resetCompleter, r.A, "device");
    t1 = kern_spawn(resetterBody, c, "translator1");
    t2 = kern_spawn(resetterBody, c, "translator2");
    while (!kern_done(t1) || !kern_done(t2)) kern_sleep(1);
    for (i = 0; i < 3000 && c->Resets < c->Done[1000]; ++i) kern_sleep(1);
    KCHECK(c->Resets == c->Done[1000]);
    if (!r.A->Hangs) kern_fail("no hang check ran while the translators reset");
    {
        /* The hang check's own reset: given to the miniport, told to no
         * translator. */
        unsigned before = r.A->Resets, told = c->Resets;
        kern_sleep(1500);
        if (r.A->Resets == before) kern_fail("the hang check's TRUE led to no reset");
        KCHECK(c->Resets == told);
    }
    host->Release(1);
    removeAdapter(&r, 0);
    while (!kern_done(dev)) kern_sleep(1);
    noLeaks();
}

/* While a reset is in the miniport no request reaches
 * it; a send and a request left in the miniport by the reset are settled
 * once when it completes, and requests flow again. */
static NST pendResetTwice(MPA *a, PBOOLEAN addressing) { (void)addressing; return a->Resets <= 2 ? WKN_PENDING : WKN_SUCCESS; }
static void completeResetNow(MPA *a)
{
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    mpCompleteReset(a, WKN_SUCCESS);
    KeLowerIrql(old);
}
static void sResetSuspends(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    ULONG slow = 0, speed = 0;
    unsigned requestsBefore;
    (void)x;
    defaults();
    conf.OnSend = pendSend;
    conf.OnReset = pendResetTwice;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    /* A send and a request left in the miniport by a reset. */
    KCHECK(sendFrame(c, 1, 1));
    KCHECK(request(c, 2, 0, OID_TEST_SLOW, &slow, sizeof(slow)));
    kern_sleep(5);
    KCHECK(r.A->PendingCount == 1 && r.A->RequestPending);
    KCHECK(host->Reset(c->Handle) == WKN_PENDING);
    kern_sleep(5);
    KCHECK(r.A->ResetPending);
    r.A->PendingCount = 0;               /* the miniport abandons them, as a reset allows */
    r.A->RequestPending = 0;
    completeResetNow(r.A);
    if (!awaitDone(c, 1, 1000)) kern_fail("a send abandoned by a reset never completed");
    if (!awaitDone(c, 2, 1000)) kern_fail("a request abandoned by a reset never completed");
    /* No request reaches the miniport while a reset is in it. */
    KCHECK(host->Reset(c->Handle) == WKN_PENDING);
    kern_sleep(5);
    KCHECK(r.A->ResetPending);
    requestsBefore = r.A->Requests;
    KCHECK(request(c, 3, 0, OID_SPEED, &speed, sizeof(speed)));
    kern_sleep(5);
    if (r.A->Requests != requestsBefore) kern_fail("a request reached the miniport during its reset");
    completeResetNow(r.A);
    KCHECK(awaitDone(c, 3, 1000) && speed == 100000);
    KCHECK(c->Resets == 2);
    host->Release(1);
    removeAdapter(&r, 0);
    noLeaks();
}

/* A reset that resets the addressing: the packet
 * filter and multicast list set before are set again before the reset is
 * reported done. */
static NST addressingReset(MPA *a, PBOOLEAN addressing) { (void)a; *addressing = TRUE; return WKN_PENDING; }
static void sAddressingReset(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    ULONG filter = 0x0B;
    unsigned char multi[12] = { 1, 0, 0x5E, 0, 0, 1, 1, 0, 0x5E, 0, 0, 2 };
    unsigned filters, multis;
    unsigned i;
    (void)x;
    defaults();
    conf.OnReset = addressingReset;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    KCHECK(request(c, 1, 1, OID_FILTER, &filter, sizeof(filter)) && awaitDone(c, 1, 1000));
    KCHECK(request(c, 2, 1, OID_MULTICAST, multi, sizeof(multi)) && awaitDone(c, 2, 1000));
    filters = r.A->SetsOf[0];
    multis = r.A->SetsOf[1];
    r.A->LastFilter = 0;
    memset(r.A->LastMulticast, 0, 12);
    KCHECK(host->Reset(c->Handle) == WKN_PENDING);
    kern_sleep(5);
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        mpCompleteReset(r.A, WKN_SUCCESS);
        KeLowerIrql(old);
    }
    for (i = 0; i < 1000 && !c->Resets; ++i) kern_sleep(1);
    KCHECK(c->Resets == 1);
    if (r.A->SetsOf[0] != filters + 1 || r.A->LastFilter != 0x0B) kern_fail("packet filter not set again after an addressing reset");
    if (r.A->SetsOf[1] != multis + 1 || memcmp(r.A->LastMulticast, multi, 12)) kern_fail("multicast list not set again after an addressing reset");
    host->Release(1);
    removeAdapter(&r, 0);
    noLeaks();
}

/* An addressing reset whose settings cannot all be given back: a replay the
 * miniport fails, and a replay with no pool, each make the reset's ResetDone
 * a failure; a multicast list longer than a replay keeps is refused before
 * the miniport sees it (question 250). */
static NST failMulticastAfterReset(MPA *a, int set, ULONG oid, PVOID buffer, ULONG length, PULONG done)
{
    if (!set && oid == OID_PERMANENT && length >= 6) { memcpy(buffer, a->Conf.Mac, 6); *done = 6; return WKN_SUCCESS; }
    if (set && oid == OID_MULTICAST && a->Resets) return WKN_FAILURE;
    if (set) *done = length;
    return WKN_SUCCESS;
}
static void addressingResetOnce(RIG *r, CLIENT *c, unsigned resets, int noPool)
{
    unsigned i;
    KCHECK(host->Reset(c->Handle) == WKN_PENDING);
    for (i = 0; i < 1000 && !r->A->ResetPending; ++i) kern_sleep(1);
    KCHECK(r->A->ResetPending);
    if (noPool) kern_fail_pool_after(1);
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        mpCompleteReset(r->A, WKN_SUCCESS);
        KeLowerIrql(old);
    }
    for (i = 0; i < 1000 && c->Resets < resets; ++i) kern_sleep(1);
    KCHECK(c->Resets == resets);
    kern_fail_pool_after(0);
}
/* An addressing reset answered at once, its replays then given no pool. */
static NST addressingResetNoPool(MPA *a, PBOOLEAN addressing) { (void)a; *addressing = TRUE; kern_fail_pool_after(1); return WKN_SUCCESS; }
static void sAddressingFailures(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    ULONG filter = 0x0B;
    unsigned char multi[12] = { 1, 0, 0x5E, 0, 0, 1, 1, 0, 0x5E, 0, 0, 2 };
    static unsigned char tooMany[33 * 6];
    unsigned before, i;
    (void)x;
    defaults();
    conf.OnReset = addressingReset;
    conf.OnRequest = failMulticastAfterReset;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    KCHECK(request(c, 1, 1, OID_FILTER, &filter, sizeof(filter)) && awaitDone(c, 1, 1000));
    KCHECK(request(c, 2, 1, OID_MULTICAST, multi, sizeof(multi)) && awaitDone(c, 2, 1000));
    before = r.A->Requests;
    if (request(c, 3, 1, OID_MULTICAST, tooMany, sizeof(tooMany))) KCHECK(awaitDone(c, 3, 1000));
    if (c->Status[(ULONG_PTR)cookie(c, 3)] != WKN_MULTICAST_FULL) kern_fail("a multicast list of 33 addresses answered %08lx", (unsigned long)c->Status[(ULONG_PTR)cookie(c, 3)]);
    if (r.A->Requests != before) kern_fail("a multicast list of 33 addresses reached the miniport");
    /* The miniport fails the multicast list given back. */
    addressingResetOnce(&r, c, 1, 0);
    if (c->ResetStatus == WKN_SUCCESS) kern_fail("an addressing reset whose replay failed reported success");
    /* No pool for the replays. */
    conf.OnRequest = NULL;
    r.A->Conf.OnRequest = NULL;
    addressingResetOnce(&r, c, 2, 1);
    if (c->ResetStatus == WKN_SUCCESS) kern_fail("an addressing reset with no pool for its replays reported success");
    /* And with both, success again. */
    addressingResetOnce(&r, c, 3, 0);
    if (c->ResetStatus != WKN_SUCCESS) kern_fail("an addressing reset answered %08lx", (unsigned long)c->ResetStatus);
    host->Release(1);
    removeAdapter(&r, 0);
    /* One setting saved and its one replay with no pool, so that no replay
     * is left to carry the failure: the reset completed later, then
     * answered at once by its handler. */
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    KCHECK(request(c, 5, 1, OID_FILTER, &filter, sizeof(filter)) && awaitDone(c, 5, 1000));
    addressingResetOnce(&r, c, 1, 1);
    if (c->ResetStatus == WKN_SUCCESS) kern_fail("an addressing reset completed later whose one replay had no pool reported success");
    r.A->Conf.OnReset = addressingResetNoPool;
    KCHECK(host->Reset(c->Handle) == WKN_PENDING);
    for (i = 0; i < 1000 && c->Resets < 2; ++i) kern_sleep(1);
    kern_fail_pool_after(0);
    KCHECK(c->Resets == 2);
    if (c->ResetStatus == WKN_SUCCESS) kern_fail("an addressing reset answered at once whose one replay had no pool reported success");
    host->Release(1);
    removeAdapter(&r, 0);
    noLeaks();
}

/* A miniport with no hang check (question 248): a send it holds, then a
 * request, past two hang periods leads to a reset; with its attributes
 * ignoring packet and request time-outs, the same are left in it. */
static void sTimeouts(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    ULONG slow = 0;
    unsigned i;
    (void)x;
    defaults();
    conf.NoHang = 1;
    conf.HangSeconds = 1;
    conf.OnSend = pendSend;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    KCHECK(sendFrame(c, 1, 1));
    kern_sleep(1900);
    if (r.A->Resets) kern_fail("a send held less than two hang periods led to a reset");
    for (i = 0; i < 1300 && !r.A->Resets; ++i) kern_sleep(1);
    if (!r.A->Resets) kern_fail("a send held three hang periods by a miniport with no hang check led to no reset");
    KCHECK(awaitDone(c, 1, 1000) && c->Status[(ULONG_PTR)cookie(c, 1)] == WKN_REQUEST_ABORTED);
    r.A->PendingCount = 0;               /* the miniport abandons it, as a reset allows */
    host->Release(1);
    removeAdapter(&r, 0);
    conf.OnSend = NULL;
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    KCHECK(request(c, 2, 0, OID_TEST_SLOW, &slow, sizeof(slow)));
    kern_sleep(1900);
    if (r.A->Resets) kern_fail("a request held less than two hang periods led to a reset");
    for (i = 0; i < 1300 && !r.A->Resets; ++i) kern_sleep(1);
    if (!r.A->Resets) kern_fail("a request held three hang periods by a miniport with no hang check led to no reset");
    KCHECK(awaitDone(c, 2, 1000) && c->Status[(ULONG_PTR)cookie(c, 2)] == WKN_REQUEST_ABORTED);
    r.A->RequestPending = 0;
    host->Release(1);
    removeAdapter(&r, 0);
    conf.Attributes = IGNORE_TIMEOUTS;
    conf.OnSend = pendSend;
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    KCHECK(sendFrame(c, 3, 3));
    KCHECK(request(c, 4, 0, OID_TEST_SLOW, &slow, sizeof(slow)));
    kern_sleep(10000);
    if (r.A->Resets) kern_fail("a miniport ignoring time-outs was reset");
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        mpCompleteSend(r.A, WKN_SUCCESS);
        mpCompleteRequest(r.A, WKN_SUCCESS);
        KeLowerIrql(old);
    }
    KCHECK(awaitDone(c, 3, 1000) && awaitDone(c, 4, 1000));
    host->Release(1);
    removeAdapter(&r, 0);
    noLeaks();
}

/* A miniport timer initialized when the host has no pool for its record
 * (question 249): its firings still never enter a serialized miniport
 * beside another handler, with traffic and resets from two processors. */
#define HOST_TIMERS_INLINE 16             /* ndis/wkndis.h, WKN_TIMER_INLINE */
static WKN_MINIPORT_TIMER spareTimers[HOST_TIMERS_INLINE];
static void spareTimer(PVOID s1, PVOID context, PVOID s2, PVOID s3) { (void)s1; (void)context; (void)s2; (void)s3; }
static void timerNoRecordInit(MPA *a, PVOID config)
{
    int i;
    (void)config;
    for (i = 0; i < HOST_TIMERS_INLINE; ++i) NdisMInitializeTimer(&spareTimers[i], a->Handle, (PVOID)spareTimer, a);
    kern_fail_pool_after(1);
    NdisMInitializeTimer(&a->Timer, a->Handle, (PVOID)mpTimer, a);
    kern_fail_pool_after(0);
    KCHECK(kern_logged("no record for a miniport timer") >= 1);
    NdisMSetTimer(&a->Timer, 1);
}
static void sTimerNoRecord(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    int t1, t2;
    unsigned i;
    (void)x;
    defaults();
    conf.HangSeconds = 1;
    conf.OnHang = hungSometimes;
    conf.OnInitialize = timerNoRecordInit;
    loadMiniport();
    startAdapter(&r);
    r.A->Conf.Timer = 1;                 /* its halt cancels the timer its initialize set */
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    t1 = kern_spawn(trafficBody, (void *)(ULONG_PTR)1, "translator");
    t2 = kern_spawn(trafficBody, (void *)(ULONG_PTR)20, "translator2");
    while (!kern_done(t1) || !kern_done(t2)) kern_sleep(1);
    for (i = 0; i < 8; ++i) KCHECK(awaitDone(c, 1 + i, 3000) && awaitDone(c, 20 + i, 3000));
    KCHECK(r.A->TimerRuns > 0);
    host->Release(1);
    removeAdapter(&r, 0);
    noLeaks();
}

/* An adapter given back by address whose miniport indicates a frame
 * while the translator's Returned runs, other processors running
 * meanwhile: nothing reaches the instance before its Returned has returned
 * (question 262), and the frame comes after it. */
static void releaseLoop(void *x)
{
    (void)x;
    kern_sleep(20);
    holdLoop = 0;
}
static void sReturnedAlone(void *x)
{
    RIG r1, r2;
    CLIENT *c = &clients[0];
    unsigned i;
    (void)x;
    defaults();
    loadMiniport();
    startAdapter(&r1);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    removeAdapter(&r1, 1);
    KCHECK(c->Withdrawn == 1);
    returnedIndicates = 1;
    startAdapter(&r2);
    for (i = 0; i < 1000 && !c->Returned; ++i) kern_sleep(1);
    KCHECK(c->Returned == 1);
    for (i = 0; i < 1000 && !c->Receives; ++i) kern_sleep(1);
    KCHECK(c->Receives == 1);
    host->Release(1);
    removeAdapter(&r2, 0);
    noLeaks();
}

/* An adapter given back to an instance at the end of the old adapter's
 * withdrawal, and itself withdrawn while its Returned is still queued (its
 * loop held by its timer function): the instance gets Returned, then
 * Withdrawn, nothing else (question 262). */
static RIG oldRig;
static void removeOld(void *x) { (void)x; removeAdapter(&oldRig, 1); }
static void sReturnedThenWithdrawn(void *x)
{
    RIG rb;
    CLIENT *c = &clients[0];
    unsigned i;
    int rm, rel;
    (void)x;
    defaults();
    conf.OnSend = pendSend;
    loadMiniport();
    startAdapter(&oldRig);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    KCHECK(sendFrame(c, 1, 1));
    for (i = 0; i < 1000 && !oldRig.A->PendingCount; ++i) kern_sleep(1);
    KCHECK(oldRig.A->PendingCount == 1);
    rm = kern_spawn(removeOld, NULL, "removal");   /* waits for the send */
    kern_sleep(5);
    conf.OnSend = NULL;
    conf.Timer = 1;
    startAdapter(&rb);                   /* ready during the old withdrawal: kept for the instance */
    holdLoopOf = rb.A;
    holdLoop = 1;
    for (i = 0; i < 1000 && !loopHeld; ++i) kern_sleep(1);
    KCHECK(loopHeld);
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        mpCompleteSend(oldRig.A, WKN_SUCCESS);
        KeLowerIrql(old);
    }
    while (!kern_done(rm)) kern_sleep(1);
    KCHECK(c->Withdrawn == 1 && c->Returned == 0);
    rel = kern_spawn(releaseLoop, NULL, "device");
    removeAdapter(&rb, 1);
    while (!kern_done(rel)) kern_sleep(1);
    KCHECK(c->Returned == 1 && c->Withdrawn == 1);
    host->Release(1);
    noLeaks();
}

/* The permanent-address read at start (question 261): a miniport that
 * holds it is reset after two hang periods and its start fails, halted
 * once; one whose attributes waive request time-outs is waited for; a read
 * with no pool, one the miniport fails and one of four bytes each fail the
 * start; no adapter that failed is published to translators. */
static NST holdAddress(MPA *a, int set, ULONG oid, PVOID buffer, ULONG length, PULONG done)
{
    (void)a; (void)buffer; (void)length; (void)done;
    if (!set && oid == OID_PERMANENT) return WKN_PENDING;
    return WKN_SUCCESS;
}
static NST failAddress(MPA *a, int set, ULONG oid, PVOID buffer, ULONG length, PULONG done)
{
    (void)a; (void)buffer; (void)length; (void)done;
    return !set && oid == OID_PERMANENT ? WKN_FAILURE : WKN_SUCCESS;
}
static NST shortAddress(MPA *a, int set, ULONG oid, PVOID buffer, ULONG length, PULONG done)
{
    (void)length;
    if (!set && oid == OID_PERMANENT) { memcpy(buffer, a->Conf.Mac, 4); *done = 4; }
    return WKN_SUCCESS;
}
static NST resetDropsRequest(MPA *a, PBOOLEAN addressing) { (void)addressing; a->RequestPending = 0; return WKN_SUCCESS; }
/* A reset that fails the held query first and completes itself later; the
 * fake's halt refuses to run while the reset is still in it. */
static NST resetFailsQueryThenPends(MPA *a, PBOOLEAN addressing)
{
    (void)addressing;
    mpCompleteRequest(a, WKN_FAILURE);
    return WKN_PENDING;
}
static void completeResetLater(void *x)
{
    unsigned index = (unsigned)(ULONG_PTR)x;
    KIRQL old;
    while (adapterCount <= index || !adapters[index]->ResetPending) kern_sleep(1);
    kern_sleep(50);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    mpCompleteReset(adapters[index], WKN_SUCCESS);
    KeLowerIrql(old);
}
static void noPoolAfterInitialize(MPA *a, PVOID config) { (void)a; (void)config; kern_fail_pool_after(1); }
static void answerAddressLater(void *x)
{
    MPA *a;
    KIRQL old;
    (void)x;
    while (adapterCount < 3 || !adapters[2]->RequestPending) kern_sleep(1);
    a = adapters[2];
    kern_sleep(8000);                    /* past three hang periods of two seconds */
    if (a->Resets) kern_fail("a miniport waiving request time-outs was reset during its address read");
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    mpCompleteRequest(a, WKN_SUCCESS);
    KeLowerIrql(old);
}
static void failedStart(void (*init)(MPA *, PVOID), NST (*onRequest)(MPA *, int, ULONG, PVOID, ULONG, PULONG), int resets)
{
    RIG r;
    unsigned before = adapterCount;
    conf.OnInitialize = init;
    conf.OnRequest = onRequest;
    r.Pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, r.Pdo)));
    r.Fdo = r.Pdo->AttachedDevice;
    if (NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_START_DEVICE))) kern_fail("a start whose address read failed succeeded");
    kern_fail_pool_after(0);
    KCHECK(adapterCount == before + 1);
    r.A = adapters[before];
    KCHECK(r.A->Halts == 1 && (int)r.A->Resets == resets);
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_REMOVE_DEVICE)));
    KCHECK(r.A->Halts == 1);
}
static void sAddressRead(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    int t;
    (void)x;
    defaults();
    conf.OnReset = resetDropsRequest;
    loadMiniport();
    failedStart(NULL, holdAddress, 1);
    /* The reset fails the query, then completes 50 ms later: the halt
     * after it. */
    conf.OnReset = resetFailsQueryThenPends;
    t = kern_spawn(completeResetLater, (void *)(ULONG_PTR)adapterCount, "device");
    failedStart(NULL, holdAddress, 1);
    while (!kern_done(t)) kern_sleep(1);
    conf.OnReset = resetDropsRequest;
    /* Waived: waited for, then started. */
    conf.Attributes = IGNORE_TIMEOUTS;
    conf.OnRequest = holdAddress;
    t = kern_spawn(answerAddressLater, NULL, "device");
    startAdapter(&r);
    while (!kern_done(t)) kern_sleep(1);
    KCHECK(r.A->Resets == 0);
    conf.Attributes = 0;
    failedStart(noPoolAfterInitialize, NULL, 0);
    failedStart(NULL, failAddress, 0);
    failedStart(NULL, shortAddress, 0);
    /* Only the adapter that started is there to claim. */
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    host->Release(1);
    KCHECK(claim(c, 2) == WKN_SUCCESS);
    {
        void *h = NULL;
        KCHECK(host->Claim(3, 0, 0, 0, &clients[1].C, &h) == WKN_ADAPTER_NOT_FOUND && !h);
    }
    host->Release(2);
    removeAdapter(&r, 0);
    noLeaks();
}

static const UINT pciSlot = 3 | (2 << 5);
static ULONG rawMemory;
static unsigned unmapsAtHalt;
static PCM_RESOURCE_LIST startRaw, startTranslated;

static PHYSICAL_ADDRESS physical(ULONGLONG address)
{
    PHYSICAL_ADDRESS p;
    p.QuadPart = address;
    return p;
}

static void pciInitialize(MPA *a, PVOID config)
{
    UCHAR bytes[8], u8;
    USHORT u16;
    ULONG u32;
    UINT size;
    WKN_STATUS status;
    PVOID assigned, raw, translated, port, memoryPort, first, second, bad;
    PVOID h = a->Handle;
    union {
        CM_PARTIAL_RESOURCE_LIST List;
        UCHAR Bytes[sizeof(CM_PARTIAL_RESOURCE_LIST) + 2 * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR)];
    } out;

    NdisMGetDeviceProperty(h, NULL, NULL, NULL, &raw, &translated);
    KCHECK(raw && translated && raw != startRaw && translated != startTranslated && raw != translated);
    KCHECK(!memcmp(raw, startRaw, sizeof(out.Bytes) + FIELD_OFFSET(CM_RESOURCE_LIST, List) +
        FIELD_OFFSET(CM_FULL_RESOURCE_DESCRIPTOR, PartialResourceList)));
    KCHECK(!memcmp(translated, startTranslated, sizeof(out.Bytes) + FIELD_OFFSET(CM_RESOURCE_LIST, List) +
        FIELD_OFFSET(CM_FULL_RESOURCE_DESCRIPTOR, PartialResourceList)));
    size = 0;
    NdisMQueryAdapterResources(&status, config, NULL, &size);
    KCHECK(status == 0xC0010016UL && size == sizeof(out.Bytes));
    --size;
    memset(&out, 0xcc, sizeof(out));
    NdisMQueryAdapterResources(&status, config, &out, &size);
    KCHECK(status == 0xC0010016UL && size == sizeof(out.Bytes) && out.Bytes[0] == 0xcc);
    ++size;
    NdisMQueryAdapterResources(&status, config, &out, &size);
    KCHECK(status == WKN_SUCCESS && size == sizeof(out.Bytes) && out.List.Count == 3);
    KCHECK(NdisMPciAssignResources(h, ~0UL, &assigned) == WKN_SUCCESS);
    KCHECK(assigned == &((PCM_RESOURCE_LIST)raw)->List[0].PartialResourceList);
    KCHECK(!memcmp(&out, assigned, size));
    KCHECK(NdisMPciAssignResources(NULL, pciSlot, &bad) == WKN_FAILURE && !bad);

    KCHECK(NdisReadPciSlotInformation(h, pciSlot, 0, bytes, 2) == 2 && bytes[0] == 0xec && bytes[1] == 0x10);
    NdisOverrideBusNumber(config, h, 4);
    KCHECK(NdisImmediateReadPciSlotInformation(config, pciSlot, 0, bytes, 2) == 2);
    bytes[0] = 0xaa;
    bytes[1] = 0xbb;
    KCHECK(NdisImmediateWritePciSlotInformation(config, pciSlot, 254, bytes, sizeof(bytes)) == 2);
    memset(bytes, 0, sizeof(bytes));
    KCHECK(NdisReadPciSlotInformation(h, pciSlot, 254, bytes, sizeof(bytes)) == 2);
    KCHECK(bytes[0] == 0xaa && bytes[1] == 0xbb && bytes[2] == 0);
    KCHECK(NdisWritePciSlotInformation(h, pciSlot, 0x44, bytes, 1) == 1);
    KCHECK(!NdisReadPciSlotInformation(h, pciSlot + 1, 0, bytes, sizeof(bytes)));
    KCHECK(!NdisReadPciSlotInformation(h, pciSlot | 0x100, 0, bytes, sizeof(bytes)));
    KCHECK(!NdisReadPciSlotInformation(h, pciSlot, 256, bytes, sizeof(bytes)));
    KCHECK(!NdisReadPciSlotInformation(h, pciSlot, 0, bytes, 0));
    KCHECK(!NdisReadPciSlotInformation(h, pciSlot, 0, NULL, sizeof(bytes)));
    KCHECK(!NdisReadPciSlotInformation(NULL, pciSlot, 0, bytes, sizeof(bytes)));
    kern_pci_empty(1);
    KCHECK(!NdisWritePciSlotInformation(h, pciSlot, 0, bytes, 2));
    KCHECK(!NdisReadPciSlotInformation(h, pciSlot, 1, bytes, 2));
    KCHECK(!NdisReadPciSlotInformation(h, pciSlot, 0, bytes, 1));
    KCHECK(NdisReadPciSlotInformation(h, pciSlot, 0, bytes, sizeof(bytes)) == 2);
    KCHECK(bytes[0] == 0xff && bytes[1] == 0xff && bytes[2] == 0);
    kern_pci_empty(0);

    NdisImmediateWritePortUchar(config, 0x100, 0x12);
    NdisImmediateReadPortUchar(config, 0x100, &u8);
    KCHECK(u8 == 0x12 && kern_last_pci_port() == 0x300);
    NdisImmediateWritePortUshort(config, 0x102, 0x3456);
    NdisImmediateReadPortUshort(config, 0x102, &u16);
    KCHECK(u16 == 0x3456 && kern_last_pci_port() == 0x302);
    NdisImmediateWritePortUlong(config, 0x104, 0x789abcde);
    NdisImmediateReadPortUlong(config, 0x104, &u32);
    KCHECK(u32 == 0x789abcde && kern_last_pci_port() == 0x304);
    NdisImmediateReadPortUlong(config, 0x10f, &u32);
    KCHECK(!u32);

    KCHECK(NdisMRegisterIoPortRange(&bad, h, 0x100, 0) == WKN_FAILURE && !bad);
    KCHECK(NdisMRegisterIoPortRange(&bad, h, 0x10f, 2) == WKN_FAILURE && !bad);
    kern_fail_pool_after(1);
    KCHECK(NdisMRegisterIoPortRange(&bad, h, 0x100, 8) == WKN_RESOURCES && !bad);
    KCHECK(NdisMRegisterIoPortRange(&port, h, 0x100, 8) == WKN_SUCCESS);
    KCHECK((ULONG_PTR)port == 0x300);
    NdisMDeregisterIoPortRange(h, 0x101, 8, port);
    NdisMDeregisterIoPortRange(h, 0x100, 7, port);
    NdisMDeregisterIoPortRange(h, 0x100, 8, (PUCHAR)port + 1);
    KCHECK(NdisMRegisterIoPortRange(&bad, h, 0x107, 2) == 0xC001001EUL && !bad);
    NdisImmediateReadPortUchar(config, 0x100, &u8);
    KCHECK(!u8);
    NdisMDeregisterIoPortRange(h, 0x100, 8, port);
    NdisMDeregisterIoPortRange(h, 0x100, 8, port);
    NdisImmediateReadPortUchar(config, 0x100, &u8);
    KCHECK(u8 == 0x12 && kern_last_pci_port() == 0x300);
    KCHECK(NdisMRegisterIoPortRange(&port, h, 0x100, 8) == WKN_SUCCESS);

    KCHECK(NdisMMapIoSpace(&bad, h, physical(rawMemory - 1), 4) == WKN_FAILURE && !bad);
    KCHECK(NdisMMapIoSpace(&bad, h, physical(rawMemory + 0xff), 2) == WKN_FAILURE && !bad);
    KCHECK(NdisMMapIoSpace(&bad, h, physical(rawMemory), 0) == WKN_FAILURE && !bad);
    kern_fail_pci_mapping(1);
    KCHECK(NdisMRegisterIoPortRange(&bad, h, 0x200, 4) == WKN_RESOURCES && !bad);
    KCHECK(NdisMMapIoSpace(&bad, h, physical(rawMemory), 8) == WKN_RESOURCES && !bad);
    kern_fail_pci_mapping(0);
    KCHECK(NdisMMapIoSpace(&first, h, physical(rawMemory), 8) == WKN_SUCCESS && first);
    NdisMUnmapIoSpace(h, first, 7);
    KCHECK(kern_unmaps() == unmapsAtHalt);
    NdisMUnmapIoSpace(h, first, 8);
    NdisMUnmapIoSpace(h, first, 8);
    KCHECK(kern_unmapped_address(unmapsAtHalt++) == rawMemory + 0x1000);
    KCHECK(NdisMMapIoSpace(&first, h, physical(rawMemory + 8), 8) == WKN_SUCCESS && first);
    KCHECK(NdisMRegisterIoPortRange(&memoryPort, h, 0x200, 4) == WKN_SUCCESS && memoryPort);
    KCHECK(NdisMMapIoSpace(&second, h, physical(rawMemory + 16), 8) == WKN_SUCCESS && second != first);
}

static void pciHalt(MPA *a)
{
    PVOID raw, translated;
    NdisMGetDeviceProperty(a->Handle, NULL, NULL, NULL, &raw, &translated);
    KCHECK(raw && translated && kern_unmaps() == unmapsAtHalt);
    KCHECK(((PCM_RESOURCE_LIST)raw)->List[0].BusNumber == 2);
}

static void checkPciRelease(void)
{
    KCHECK(kern_unmaps() == unmapsAtHalt + 3);
    KCHECK(kern_unmapped_address(unmapsAtHalt++) == rawMemory + 0x1010);
    KCHECK(kern_unmapped_address(unmapsAtHalt++) == 0x8000);
    KCHECK(kern_unmapped_address(unmapsAtHalt++) == rawMemory + 0x1008);
}

static NST failPciAddress(MPA *a, int set, ULONG oid, PVOID buffer, ULONG length, PULONG done)
{
    (void)a; (void)set; (void)buffer; (void)length; (void)done;
    KCHECK(oid == OID_PERMANENT);
    return WKN_FAILURE;
}

static void sPciHardware(void *x)
{
    struct { CM_RESOURCE_LIST List; CM_PARTIAL_RESOURCE_DESCRIPTOR Extra[2]; } raw, translated;
    unsigned attempt;
    (void)x;
    memset(&raw, 0, sizeof(raw));
    raw.List.Count = 1;
    raw.List.List[0].InterfaceType = PCIBus;
    raw.List.List[0].BusNumber = 2;
    raw.List.List[0].PartialResourceList.Version = raw.List.List[0].PartialResourceList.Revision = 1;
    raw.List.List[0].PartialResourceList.Count = 3;
    raw.List.List[0].PartialResourceList.PartialDescriptors[0].Type = CmResourceTypePort;
    raw.List.List[0].PartialResourceList.PartialDescriptors[0].Flags = CM_RESOURCE_PORT_IO;
    raw.List.List[0].PartialResourceList.PartialDescriptors[0].u.Port.Start = physical(0x100);
    raw.List.List[0].PartialResourceList.PartialDescriptors[0].u.Port.Length = 16;
    raw.Extra[0].Type = CmResourceTypePort;
    raw.Extra[0].Flags = CM_RESOURCE_PORT_IO;
    raw.Extra[0].u.Port.Start = physical(0x200);
    raw.Extra[0].u.Port.Length = 16;
    raw.Extra[1].Type = CmResourceTypeMemory;
    raw.Extra[1].u.Memory.Length = 256;
    memcpy(&translated, &raw, sizeof(translated));
    translated.List.List[0].PartialResourceList.PartialDescriptors[0].u.Port.Start = physical(0x300);
    translated.Extra[0].Type = CmResourceTypeMemory;
    translated.Extra[0].u.Memory.Start = physical(0x8000);
    translated.Extra[0].u.Memory.Length = 16;
    startRaw = &raw.List;
    startTranslated = &translated.List;
    defaults();
    conf.OnInitialize = pciInitialize;
    conf.OnHalt = pciHalt;
    loadMiniport();
    for (attempt = 0; attempt < 3; ++attempt) {
        PDEVICE_OBJECT pdo = kern_make_pdo(), fdo;
        unsigned before = adapterCount;
        unsigned pass;
        KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
        fdo = pdo->AttachedDevice;
        kern_pci_location(pdo, 2, 3, 2);
        kern_fail_pool_after(2);
        KCHECK(kern_pci_start(fdo, startRaw, startTranslated) == STATUS_INSUFFICIENT_RESOURCES);
        KCHECK(adapterCount == before);
        conf.InitStatus = attempt == 1 ? WKN_FAILURE : WKN_SUCCESS;
        conf.OnRequest = attempt == 2 ? failPciAddress : NULL;
        for (pass = 0; pass < (attempt ? 1U : 2U); ++pass) {
            rawMemory = 0x10000 + pass * 0x10000;
            raw.Extra[1].u.Memory.Start = physical(rawMemory);
            translated.Extra[1].u.Memory.Start = physical(rawMemory + 0x1000);
            raw.List.List[0].BusNumber = 2;
            if (attempt) {
                KCHECK(kern_pci_start(fdo, startRaw, startTranslated) == STATUS_UNSUCCESSFUL);
                KCHECK(adapters[before]->Halts == (attempt == 2));
            } else {
                KCHECK(kern_pci_start(fdo, startRaw, startTranslated) == STATUS_SUCCESS);
                raw.List.List[0].BusNumber = 0;
                if (!pass) KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_STOP_DEVICE)));
                else {
                    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
                    fdo = NULL;
                }
                KCHECK(adapters[before + pass]->Halts == 1);
            }
            checkPciRelease();
        }
        if (fdo) KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
        noLeaks();
    }
    KCHECK(kern_logged("releasing NdisMRegisterIoPortRange") == 8);
    KCHECK(kern_logged("releasing NdisMMapIoSpace") == 8);
}

static unsigned dmaCallbacks, dmaAtHalt;
static BOOLEAN dmaInitReturned, dmaAsyncFails;
static PVOID dmaAsyncContext;


static void dmaAllocateComplete(PVOID context, PVOID va, PHYSICAL_ADDRESS *pa, ULONG size, PVOID cookie)
{
    MPA *a = context;
    enter(a, DISPATCH_LEVEL);
    KCHECK(dmaInitReturned && cookie == dmaAsyncContext && size == 123);
    if (dmaAsyncFails) KCHECK(!va && !pa->QuadPart);
    else {
        KCHECK(va && !((ULONG_PTR)va & (PAGE_SIZE - 1)) && pa->QuadPart == 0x200000);
        KCHECK(!((PUCHAR)va)[0] && !((PUCHAR)va)[size - 1]);
        /* This path must free from a passive worker, not the loop DPC. */
        NdisMFreeSharedMemory(a->Handle, size, TRUE, va, *pa);
    }
    ++dmaCallbacks;
    leave(a);
}

static void dmaInitialize(MPA *a, PVOID config)
{
    WKN_CHARS *chars = &((WKN_ADAPTER *)a->Handle)->Driver->Chars;
    PVOID h = a->Handle, va;
    PHYSICAL_ADDRESS pa;
    unsigned at, i;
    union { UCHAR Bytes[3 * PAGE_SIZE]; void *Align; } buffer;
    struct { PHYSICAL_ADDRESS Address; UINT Length; } units[2];
    PMDL mdl;
    UCHAR *edge = (PUCHAR)(((ULONG_PTR)buffer.Bytes + PAGE_SIZE - 1) & ~((ULONG_PTR)PAGE_SIZE - 1)) + PAGE_SIZE - 8;
    UINT count;
    WKN_STATUS status;
    (void)config;
    dmaInitReturned = FALSE;
    kern_dma_fault = KD_REFUSE_ADAPTER;
    NdisMAllocateSharedMemory(h, 1, TRUE, &va, &pa);
    KCHECK(!va && !pa.QuadPart);
    kern_dma_fault = KD_REFUSE_COMMON;
    NdisMAllocateSharedMemory(h, 1, TRUE, &va, &pa);
    KCHECK(!va && !pa.QuadPart && kern_dma_description.Master && kern_dma_description.Dma32BitAddresses &&
        kern_dma_description.InterfaceType == PCIBus && kern_dma_description.BusNumber == 2);
    kern_dma_fault = KD_UNALIGNED;
    NdisMAllocateSharedMemory(h, 1, TRUE, &va, &pa);
    KCHECK(!va && !pa.QuadPart);
    kern_dma_fault = KD_ABOVE_LIMIT;
    NdisMAllocateSharedMemory(h, 1, TRUE, &va, &pa);
    KCHECK(!va && !pa.QuadPart);
    kern_dma_fault = 0;
    NdisMAllocateSharedMemory(h, PAGE_SIZE + 1, TRUE, &va, &pa);
    KCHECK(va && pa.QuadPart == 0x200000 && !((ULONG_PTR)va & (PAGE_SIZE - 1)));
    KCHECK(kern_dma_bytes == 2 * PAGE_SIZE && kern_dma_cached);
    for (i = 0; i < 2 * PAGE_SIZE; ++i) KCHECK(!((PUCHAR)va)[i]);
    NdisMFreeSharedMemory(h, PAGE_SIZE, TRUE, va, pa); /* still owned */
    NdisMFreeSharedMemory(h, PAGE_SIZE + 1, TRUE, va, pa);
    KCHECK(NdisMGetDmaAlignment(h) == 32);
    chars->AllocateCompleteHandler = NULL;
    KCHECK(NdisMAllocateSharedMemoryAsync(h, 123, TRUE, NULL) == WKN_RESOURCES);
    chars->AllocateCompleteHandler = (PVOID)dmaAllocateComplete;
    KCHECK(NdisMAllocateSharedMemoryAsync(h, 0, TRUE, NULL) == WKN_RESOURCES);
    dmaAsyncContext = a;
    KCHECK(NdisMAllocateSharedMemoryAsync(h, 123, TRUE, dmaAsyncContext) == WKN_PENDING);

    KCHECK(NdisMAllocateMapRegisters(h, 3, 3, 2, 1500) == WKN_RESOURCES);
    KCHECK(NdisMAllocateMapRegisters(h, 3, 1, 0, 1500) == WKN_RESOURCES);
    KCHECK(NdisMAllocateMapRegisters(h, 3, 1, 33, 1500) == WKN_RESOURCES);
    kern_dma_fault = KD_FEW_REGISTERS;
    KCHECK(NdisMAllocateMapRegisters(h, 3, 1, 2, 1500) == WKN_RESOURCES);
    kern_dma_fault = KD_REFUSE_GRANT;
    kern_dma_refuse_after = 1;
    at = kern_dma_count;
    KCHECK(NdisMAllocateMapRegisters(h, 3, 2, 2, 1500) == WKN_RESOURCES);
    KCHECK(kern_dma_count == at + 3 && kern_dma_events[at] == KD_GRANT &&
        kern_dma_events[at + 1] == KD_FREE_MAP && kern_dma_events[at + 2] == KD_PUT);
    KCHECK(kern_dma_description.Dma64BitAddresses && !kern_dma_description.Dma32BitAddresses &&
        kern_dma_description.DmaChannel == 3 && kern_dma_description.MaximumLength == 1500);
    kern_dma_fault = 0;
    KCHECK(NdisMAllocateMapRegisters(h, 3, 0, 1, 1500) == WKN_SUCCESS);
    KCHECK(!kern_dma_description.Dma32BitAddresses && !kern_dma_description.Dma64BitAddresses);
    NdisMFreeMapRegisters(h);
    NdisMFreeMapRegisters(h);
    KCHECK(NdisMAllocateMapRegisters(h, 3, 1, 2, 1500) == WKN_SUCCESS);
    KCHECK(kern_dma_description.Dma32BitAddresses && !kern_dma_description.Dma64BitAddresses);
    KCHECK(NdisMAllocateMapRegisters(h, 3, 1, 1, 1500) == WKN_RESOURCES);

    NdisAllocateBuffer(&status, &mdl, NULL, edge, 16);
    KCHECK(status == WKN_SUCCESS);
    NdisMStartBufferPhysicalMapping(h, mdl, 2, FALSE, units, &count);
    KCHECK(!count);
    kern_dma_fault = KD_REFUSE_MAP;
    NdisMStartBufferPhysicalMapping(h, mdl, 1, TRUE, units, &count);
    KCHECK(!count);
    kern_dma_fault = KD_ABOVE_LIMIT;
    NdisMStartBufferPhysicalMapping(h, mdl, 1, TRUE, units, &count);
    KCHECK(!count && kern_dma_events[kern_dma_count - 1] == KD_FLUSH);
    kern_dma_fault = 0;
    count = 0;  /* output only */
    NdisMStartBufferPhysicalMapping(h, mdl, 1, FALSE, units, &count);
    KCHECK(count == 2 && units[0].Address.QuadPart == 0x500000 && units[0].Length == 8 &&
        units[1].Address.QuadPart == 0x500008 && units[1].Length == 8 && !kern_dma_write);
    NdisMStartBufferPhysicalMapping(h, mdl, 1, TRUE, units, &count);
    KCHECK(!count);
    at = kern_dma_count;
    NdisMCompleteBufferPhysicalMapping(h, mdl, 1);
    KCHECK(kern_dma_count == at + 2 && kern_dma_events[at] == KD_FLUSH &&
        kern_dma_events[at + 1] == KD_FLUSH && !kern_dma_write);
    NdisMCompleteBufferPhysicalMapping(h, mdl, 1);
    KCHECK(kern_dma_count == at + 2);
    NdisFreeBuffer(mdl);

    kern_dma_fault = KD_NO_SCATTER;
    KCHECK(NdisMInitializeScatterGatherDma(h, FALSE, 1514) == WKN_RESOURCES);
    kern_dma_fault = 0;
    KCHECK(NdisMInitializeScatterGatherDma(h, TRUE, 1514) == WKN_SUCCESS);
    KCHECK(kern_dma_description.Master && kern_dma_description.ScatterGather &&
        kern_dma_description.Dma64BitAddresses && kern_dma_description.MaximumLength == 1514);
    NdisMAllocateSharedMemory(h, 77, FALSE, &va, &pa);
    KCHECK(va && !kern_dma_cached);
    if (dmaAsyncFails) kern_dma_fault = KD_REFUSE_COMMON;
    dmaInitReturned = TRUE;
}

static void dmaHalt(MPA *a)
{
    (void)a;
    dmaAtHalt = kern_dma_count;
}

static NST scatterSend(MPA *a, WKN_PACKET *packet)
{
    PVOID *extension = (PVOID *)(oobOf(packet) + 1);
    PSCATTER_GATHER_LIST list = extension[5];
    KCHECK(list && list->NumberOfElements == 2 && list->Elements[0].Address.QuadPart == 0x600000 &&
        list->Elements[1].Address.QuadPart == 0x700000 &&
        list->Elements[0].Length == 30 && list->Elements[1].Length == 30);
    (void)a;
    return WKN_PENDING;
}

static void checkDmaRelease(unsigned at)
{
    KCHECK(kern_dma_count == at + 6);
    KCHECK(kern_dma_events[at] == KD_FREE_COMMON && kern_dma_events[at + 1] == KD_PUT &&
        kern_dma_events[at + 2] == KD_FREE_MAP && kern_dma_events[at + 3] == KD_FREE_MAP &&
        kern_dma_events[at + 4] == KD_PUT && kern_dma_events[at + 5] == KD_PUT);
}

static void narrowDmaInitialize(MPA *a, PVOID config)
{
    PVOID va;
    PHYSICAL_ADDRESS pa;
    (void)config;
    KCHECK(NdisMGetDmaAlignment(a->Handle) == 1);
    KCHECK(NdisMInitializeScatterGatherDma(a->Handle, FALSE, 1514) == WKN_NOT_SUPPORTED);
    KCHECK(NdisMAllocateMapRegisters(a->Handle, 0, 0, 1, 1514) == WKN_NOT_SUPPORTED);
    NdisMAllocateSharedMemory(a->Handle, 1, FALSE, &va, &pa);
    KCHECK(va && pa.QuadPart == 0x200000 && kern_dma_description.Master &&
        !kern_dma_description.Dma32BitAddresses && !kern_dma_description.Dma64BitAddresses);
    NdisMFreeSharedMemory(a->Handle, 1, FALSE, va, pa);
}

static void sPciDma(void *x)
{
    CM_RESOURCE_LIST raw = {0};
    RIG r;
    CLIENT *c = &clients[0];
    unsigned pass, at;
    (void)x;
    raw.Count = 1;
    raw.List[0].InterfaceType = PCIBus;
    raw.List[0].BusNumber = 2;
    defaults();
    conf.Ndis51 = 1;
    conf.Attributes = 8;
    conf.OnInitialize = dmaInitialize;
    conf.OnHalt = dmaHalt;
    conf.OnSend = scatterSend;
    loadMiniport();
    r.Pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, r.Pdo)));
    r.Fdo = r.Pdo->AttachedDevice;
    for (pass = 0; pass != 2; ++pass) {
        unsigned remaining = 50;
        dmaAsyncFails = pass != 0;
        KCHECK(kern_pci_start(r.Fdo, &raw, &raw) == STATUS_SUCCESS);
        r.A = adapters[pass];
        while (dmaCallbacks != pass + 1 && remaining--) kern_sleep(1);
        KCHECK(dmaCallbacks == pass + 1);
        kern_dma_fault = 0;
        /* Drain the passive free before taking the send's DMA event baseline. */
        kern_quiesce();
        remaining = 50;
        while (kern_work_pending() && remaining--) kern_sleep(1);
        KCHECK(!kern_work_pending());
        KCHECK(claim(c, 1) == WKN_SUCCESS);
        at = kern_dma_count;
        KCHECK(sendFrame(c, 3 * pass, 0x31));
        remaining = 50;
        while (!r.A->PendingCount && remaining--) kern_sleep(1);
        KCHECK(r.A->PendingCount == 1);
        KCHECK(kern_dma_count == at + 1 && kern_dma_events[at] == KD_GET_SCATTER);
        KCHECK(mpCompleteSend(r.A, WKN_SUCCESS));
        KCHECK(awaitDone(c, 3 * pass, 50) && c->Status[(ULONG_PTR)cookie(c, 3 * pass)] == WKN_SUCCESS);
        kern_quiesce();
        KCHECK(kern_dma_count == at + 2 && kern_dma_events[at + 1] == KD_PUT_SCATTER);
        kern_dma_fault = KD_REFUSE_SCATTER;
        KCHECK(sendFrame(c, 3 * pass + 1, 0x32));
        KCHECK(awaitDone(c, 3 * pass + 1, 50) &&
            c->Status[(ULONG_PTR)cookie(c, 3 * pass + 1)] == WKN_RESOURCES && r.A->SendCalls == 1);
        kern_dma_fault = KD_ABOVE_LIMIT;
        KCHECK(sendFrame(c, 3 * pass + 2, 0x33));
        KCHECK(awaitDone(c, 3 * pass + 2, 50) &&
            c->Status[(ULONG_PTR)cookie(c, 3 * pass + 2)] == WKN_RESOURCES && r.A->SendCalls == 1);
        kern_dma_fault = 0;
        host->Release(1);
        KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_STOP_DEVICE)));
        checkDmaRelease(dmaAtHalt);

    }
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_REMOVE_DEVICE)));
    noLeaks();

    r.Pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, r.Pdo)));
    r.Fdo = r.Pdo->AttachedDevice;
    conf.InitStatus = WKN_FAILURE;
    dmaAsyncFails = FALSE;
    at = kern_dma_count;
    KCHECK(kern_pci_start(r.Fdo, &raw, &raw) == STATUS_UNSUCCESSFUL);
    KCHECK(adapters[2]->Halts == 0 && dmaCallbacks == 2 && kern_dma_count > at + 6);
    checkDmaRelease(kern_dma_count - 6);
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_REMOVE_DEVICE)));
    noLeaks();
    KCHECK(kern_logged("releasing NdisMAllocateSharedMemory") == 3);
    KCHECK(kern_logged("releasing NdisMAllocateMapRegisters") == 3);

    conf.InitStatus = WKN_SUCCESS;
    conf.Attributes = 0;
    conf.OnInitialize = narrowDmaInitialize;
    r.Pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, r.Pdo)));
    r.Fdo = r.Pdo->AttachedDevice;
    KCHECK(kern_pci_start(r.Fdo, &raw, &raw) == STATUS_SUCCESS);
    r.A = adapters[3];
    removeAdapter(&r, 0);
    noLeaks();
}

static void isaDmaInitialize(MPA *a, PVOID config)
{
    struct { BOOLEAN Demand, Auto, Specified; DMA_WIDTH Width; DMA_SPEED Speed; ULONG Port, Channel; } desc;
    UCHAR buffer[PAGE_SIZE + 16];
    PUCHAR at = (PUCHAR)(((ULONG_PTR)buffer + PAGE_SIZE - 1) & ~((ULONG_PTR)PAGE_SIZE - 1));
    PVOID channel;
    PMDL mdl;
    WKN_STATUS status;
    (void)config;
    memset(&desc, 0, sizeof(desc));
    desc.Width = Width8Bits;
    desc.Speed = Compatible;
    desc.Demand = desc.Specified = TRUE;
    desc.Channel = 3;
    kern_dma_fault = KD_NO_SLAVE;
    KCHECK(NdisMRegisterDmaChannel(&channel, a->Handle, 1, FALSE, &desc, 128) == WKN_RESOURCES && !channel);
    KCHECK(NdisMRegisterDmaChannel(&channel, a->Handle, 1, FALSE, &desc, 128) == WKN_RESOURCES && !channel);
    NdisSetupDmaTransfer(&status, channel, NULL, 0, 0, FALSE);
    KCHECK(status == WKN_RESOURCES);
    NdisCompleteDmaTransfer(&status, channel, NULL, 0, 0, FALSE);
    KCHECK(status == WKN_RESOURCES && !NdisMReadDmaCounter(channel));
    NdisMDeregisterDmaChannel(channel);
    NdisMDeregisterDmaChannel(channel);
    kern_dma_fault = 0;
    KCHECK(NdisMRegisterDmaChannel(&channel, a->Handle, 1, FALSE, &desc, 128) == WKN_SUCCESS && channel);
    KCHECK(kern_dma_description.InterfaceType == Isa && !kern_dma_description.Master &&
        kern_dma_description.DmaChannel == 3 && kern_dma_description.DemandMode);
    NdisAllocateBuffer(&status, &mdl, NULL, at, 16);
    KCHECK(status == WKN_SUCCESS);
    NdisSetupDmaTransfer(&status, channel, mdl, 8, 9, TRUE);
    KCHECK(status == WKN_RESOURCES);
    kern_dma_fault = KD_REFUSE_GRANT;
    NdisSetupDmaTransfer(&status, channel, mdl, 2, 8, TRUE);
    KCHECK(status == WKN_RESOURCES);
    kern_dma_fault = 0;
    NdisSetupDmaTransfer(&status, channel, mdl, 2, 8, TRUE);
    KCHECK(status == WKN_SUCCESS && kern_dma_write && NdisMReadDmaCounter(channel) == 17);
    NdisCompleteDmaTransfer(&status, channel, mdl, 2, 7, TRUE);
    KCHECK(status == WKN_RESOURCES && NdisMReadDmaCounter(channel) == 17);
    kern_dma_fault = KD_REFUSE_FLUSH;
    NdisCompleteDmaTransfer(&status, channel, mdl, 2, 8, TRUE);
    KCHECK(status == WKN_FAILURE && !NdisMReadDmaCounter(channel));
    kern_dma_fault = 0;
    NdisSetupDmaTransfer(&status, channel, mdl, 2, 8, FALSE);
    KCHECK(status == WKN_SUCCESS && !kern_dma_write);
    NdisCompleteDmaTransfer(&status, channel, mdl, 2, 8, FALSE);
    KCHECK(status == WKN_SUCCESS && !NdisMReadDmaCounter(channel));
    NdisFreeBuffer(mdl);
    NdisMDeregisterDmaChannel(channel);
    KCHECK(NdisMRegisterDmaChannel(&channel, a->Handle, 1, FALSE, &desc, 128) == WKN_SUCCESS && channel);
}

static void sIsaDma(void *x)
{
    CM_RESOURCE_LIST raw = {0};
    RIG r;
    (void)x;
    raw.Count = 1;
    raw.List[0].InterfaceType = Isa;
    defaults();
    conf.OnInitialize = isaDmaInitialize;
    conf.OnHalt = dmaHalt;
    loadMiniport();
    r.Pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, r.Pdo)));
    r.Fdo = r.Pdo->AttachedDevice;
    KCHECK(kern_pci_start(r.Fdo, &raw, &raw) == STATUS_SUCCESS);
    r.A = adapters[0];
    removeAdapter(&r, 0);
    noLeaks();
    KCHECK(kern_dma_count == dmaAtHalt + 1 && kern_dma_events[dmaAtHalt] == KD_PUT);
    KCHECK(kern_logged("NdisMRegisterDmaChannel not supported") == 1);
    KCHECK(kern_logged("NdisMDeregisterDmaChannel not supported") == 1);
    KCHECK(kern_logged("NdisSetupDmaTransfer not supported") == 1);
    KCHECK(kern_logged("NdisCompleteDmaTransfer not supported") == 1);
    KCHECK(kern_logged("NdisMReadDmaCounter not supported") == 1);
}

static BOOLEAN irqShared;
static ULONG irqMode;
static UINT irqBusVector;
static BOOLEAN irqSyncAnswer;

static BOOLEAN NTAPI mpSynchronizeIrq(PVOID context)
{
    MPA *a = context;
    KCHECK(kern_irql() == irqLevel && kern_irq_connected());
    ++a->Synchronizes;
    return irqSyncAnswer;
}

static WKN_STATUS registerPciInterrupt(MPA *a)
{
    return NdisMRegisterInterrupt(&a->Irq, a->Handle, irqBusVector, 11, irqShared, irqShared, irqMode);
}

static void initPciInterrupt(MPA *a, PVOID config)
{
    WKN_ADAPTER *hostAdapter = a->Handle;
    WKN_CHARS *chars = &hostAdapter->Driver->Chars;
    PVOID saved;
    unsigned calls = kern_irq_connects();
    (void)config;

    KCHECK(!NdisMSynchronizeWithInterrupt(&a->Irq, mpSynchronizeIrq, a));
    KCHECK(!NdisMSynchronizeWithInterrupt((PVOID)1, mpSynchronizeIrq, a));
    NdisMDeregisterInterrupt(&a->Irq);
    KCHECK(NdisMRegisterInterrupt(NULL, a->Handle, irqBusVector, 11, TRUE, TRUE, irqMode) == WKN_FAILURE);
    KCHECK(NdisMRegisterInterrupt(&a->Irq, NULL, irqBusVector, 11, TRUE, TRUE, irqMode) == WKN_FAILURE);
    KCHECK(NdisMRegisterInterrupt(&a->Irq, a->Handle, irqBusVector, 11, FALSE, TRUE, irqMode) == WKN_FAILURE);
    KCHECK(NdisMRegisterInterrupt(&a->Irq, a->Handle, irqBusVector, 11, TRUE, TRUE, 2) == WKN_FAILURE);
    KCHECK(NdisMRegisterInterrupt(&a->Irq, a->Handle, irqBusVector, 12, TRUE, TRUE, irqMode) == 0xC001001EUL);
    KCHECK(NdisMRegisterInterrupt(&a->Irq, a->Handle, irqBusVector + 1, 11, TRUE, TRUE, irqMode) == 0xC001001EUL);
    saved = chars->HandleInterruptHandler;
    chars->HandleInterruptHandler = NULL;
    KCHECK(registerPciInterrupt(a) == WKN_FAILURE);
    chars->HandleInterruptHandler = saved;
    saved = chars->ISRHandler;
    chars->ISRHandler = NULL;
    KCHECK(NdisMRegisterInterrupt(&a->Irq, a->Handle, irqBusVector, 11, TRUE, TRUE, irqMode) == WKN_FAILURE);
    chars->ISRHandler = saved;
    saved = chars->DisableInterruptHandler;
    chars->DisableInterruptHandler = NULL;
    KCHECK(NdisMRegisterInterrupt(&a->Irq, a->Handle, irqBusVector, 11, FALSE, FALSE, irqMode) == WKN_FAILURE);
    chars->DisableInterruptHandler = saved;
    KCHECK(kern_irq_connects() == calls);

    kern_irq_status(STATUS_INSUFFICIENT_RESOURCES);
    KCHECK(registerPciInterrupt(a) == WKN_RESOURCES && !a->Irq.InterruptObject);
    kern_irq_status(STATUS_CONFLICTING_ADDRESSES);
    KCHECK(registerPciInterrupt(a) == 0xC001001EUL && !a->Irq.InterruptObject);
    kern_irq_status(STATUS_UNSUCCESSFUL);
    KCHECK(registerPciInterrupt(a) == WKN_FAILURE && !a->Irq.InterruptObject);
    kern_irq_status(STATUS_SUCCESS);

    irqInitialize = TRUE;
    KCHECK(registerPciInterrupt(a) == WKN_SUCCESS);
    KCHECK(registerPciInterrupt(a) == WKN_FAILURE);
    KCHECK(kern_irq_connects() == calls + 4);
    KCHECK(a->Irq.InterruptObject && a->Irq.Miniport == a->Block &&
        a->Irq.MiniportIsr == mpIsr && a->Irq.MiniportDpc == mpHandleInterrupt &&
        !a->Irq.DpcCount && !a->Irq.MiniportIdField &&
        a->Irq.SharedInterrupt == irqShared && a->Irq.IsrRequested == irqShared);
    KCHECK(!NdisMSynchronizeWithInterrupt(&a->Irq, NULL, a));
    irqSyncAnswer = TRUE;
    KCHECK(NdisMSynchronizeWithInterrupt(&a->Irq, mpSynchronizeIrq, a));
    irqSyncAnswer = FALSE;
    KCHECK(!NdisMSynchronizeWithInterrupt(&a->Irq, mpSynchronizeIrq, a) && a->Synchronizes == 2);

    a->RecognizeIrq = a->DeferIrq = TRUE;
    KCHECK(kern_irq_fire() && kern_irq_fire());
    kern_quiesce();
    KCHECK(a->Isrs == 2 && !a->Disables && !a->Interrupts);
    irqInitialize = FALSE;
}

static void refusePciInterrupt(MPA *a, PVOID config)
{
    unsigned calls = kern_irq_connects();
    (void)config;
    KCHECK(registerPciInterrupt(a) == (((WKN_ADAPTER *)a->Handle)->RawResources ?
        0xC001001EUL : WKN_RESOURCES));
    KCHECK(kern_irq_connects() == calls && !a->Irq.InterruptObject);
}

/* NDIS 5.1 MiniportHalt (ff549451): with its interrupt still registered the
 * miniport masks the device through NdisMSynchronizeWithInterrupt, then
 * deregisters the interrupt, which disconnects it; one it deregistered
 * earlier stays disconnected. */
static BOOLEAN NTAPI mpMaskIrq(PVOID context)
{
    MPA *a = context;
    KCHECK(kern_irql() == irqLevel && kern_irq_connected());
    ++a->HaltMasks;
    return TRUE;
}
static BOOLEAN haltKeepsInterrupt;      /* a halt that leaves it to the host */
static void haltPciInterrupt(MPA *a)
{
    unsigned disconnects = kern_irq_disconnects();
    KCHECK(!irqHandleHeld);
    if (haltKeepsInterrupt) {
        KCHECK(kern_irq_connected() && a->Irq.InterruptObject);
        return;
    }
    if (a->Irq.InterruptObject) {
        KCHECK(kern_irq_connected());
        KCHECK(NdisMSynchronizeWithInterrupt(&a->Irq, mpMaskIrq, a) && a->HaltMasks == 1);
        NdisMDeregisterInterrupt(&a->Irq);
        KCHECK(kern_irq_disconnects() == disconnects + 1 && !kern_irq_connected() && !a->Irq.InterruptObject);
        disconnects = kern_irq_disconnects();
    }
    KCHECK(!kern_irq_connected());
    NdisMDeregisterInterrupt(&a->Irq);
    KCHECK(kern_irq_disconnects() == disconnects);
    KCHECK(!NdisMSynchronizeWithInterrupt(&a->Irq, mpSynchronizeIrq, a));
}

static void deregisterPciInterrupt(void *context)
{
    MPA *a = context;
    NdisMDeregisterInterrupt(&a->Irq);
    KCHECK(!irqHandleHeld && !a->Irq.InterruptObject);
    NdisMDeregisterInterrupt(&a->Irq);
}

static void surprisePciInterrupt(void *context)
{
    PDEVICE_OBJECT fdo = context;
    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_SURPRISE_REMOVAL)));
}

static void irqTestTimer(PVOID unused1, PVOID context, PVOID unused2, PVOID unused3)
{
    MPA *a = context;
    (void)unused1; (void)unused2; (void)unused3;
    enter(a, DISPATCH_LEVEL);
    loopHeld = 1;
    while (holdLoop) kern_stall(1);
    leave(a);
}

static void sPciInterrupt(void *x)
{
    CM_RESOURCE_LIST raw, translated;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR r, t;
    PDEVICE_OBJECT pdo, fdo;
    MPA *a;
    int worker;
    unsigned i;
    KIRQL old;
    (void)x;
    memset(&raw, 0, sizeof(raw));
    raw.Count = 1;
    raw.List[0].InterfaceType = PCIBus;
    raw.List[0].PartialResourceList.Count = 1;
    r = &raw.List[0].PartialResourceList.PartialDescriptors[0];
    r->Type = CmResourceTypeInterrupt;
    r->u.Interrupt.Level = 11;
    translated = raw;
    t = &translated.List[0].PartialResourceList.PartialDescriptors[0];
    defaults();
    conf.Ndis51 = 1;
    conf.Attributes = 0x80;              /* NDIS_ATTRIBUTE_SURPRISE_REMOVE_OK */
    conf.OnInitialize = initPciInterrupt;
    conf.OnHalt = haltPciInterrupt;
    pciInterruptTest = TRUE;
    loadMiniport();
    pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
    fdo = pdo->AttachedDevice;
    irqBusVector = r->u.Interrupt.Vector = 12;
    irqLevel = t->u.Interrupt.Level = 7;
    t->u.Interrupt.Vector = 0x37;
    t->u.Interrupt.Affinity = 2;
    irqMode = LevelSensitive;
    irqShared = TRUE;
    kern_irq_expect(0x37, irqLevel, 2, TRUE, LevelSensitive);
    KCHECK(kern_pci_start(fdo, &raw, &translated) == STATUS_SUCCESS);
    a = adapters[0];
    kern_quiesce();
    KCHECK(a->Interrupts == 1 && !a->Enables && kern_irq_synchronizes() == 3);
    KCHECK(registerPciInterrupt(a) == WKN_FAILURE);
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    irqSyncAnswer = TRUE;
    KCHECK(NdisMSynchronizeWithInterrupt(&a->Irq, mpSynchronizeIrq, a) && kern_irql() == DISPATCH_LEVEL);
    KeLowerIrql(old);

    a->RecognizeIrq = a->DeferIrq = FALSE;
    KCHECK(!kern_irq_fire());
    a->RecognizeIrq = TRUE;
    KCHECK(kern_irq_fire());
    kern_quiesce();
    KCHECK(a->Interrupts == 1 && a->Isrs == 4);

    NdisMInitializeTimer(&a->Timer, a->Handle, irqTestTimer, a);
    holdLoop = 1;
    NdisMSetTimer(&a->Timer, 1);
    for (i = 0; i < 100 && !loopHeld; ++i) kern_sleep(1);
    KCHECK(loopHeld);
    a->DeferIrq = TRUE;
    KCHECK(kern_irq_fire());
    kern_sleep(5);
    KCHECK(a->Interrupts == 1);
    holdLoop = 0;
    kern_quiesce();
    KCHECK(a->Interrupts == 2 && a->Isrs == 5);
    holdIrqHandle = TRUE;
    KCHECK(kern_irq_fire());
    for (i = 0; i < 100 && !irqHandleHeld; ++i) kern_sleep(1);
    KCHECK(irqHandleHeld);
    KCHECK(kern_irq_fire());              /* another DPC while HandleInterrupt runs */
    worker = kern_spawn(deregisterPciInterrupt, a, "deregister interrupt");
    for (i = 0; i < 100 && kern_irq_connected(); ++i) kern_sleep(1);
    KCHECK(!kern_irq_connected());
    KCHECK(!kern_done(worker) && !kern_irq_fire());
    irqHandleHeld = holdIrqHandle = FALSE;
    for (i = 0; i < 100 && !kern_done(worker); ++i) kern_sleep(1);
    KCHECK(kern_done(worker));
    KCHECK(a->Interrupts == 3 && kern_irq_disconnects() == 1);
    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_STOP_DEVICE)) && a->Halts == 1);

    irqBusVector = r->u.Interrupt.Vector = 9;
    irqLevel = t->u.Interrupt.Level = 8;
    t->u.Interrupt.Vector = 11;
    t->u.Interrupt.Affinity = 1;
    irqMode = Latched;
    irqShared = FALSE;
    kern_irq_expect(11, irqLevel, 1, FALSE, Latched);
    KCHECK(kern_pci_start(fdo, &raw, &translated) == STATUS_SUCCESS);
    a = adapters[1];
    kern_quiesce();
    KCHECK(a->Interrupts == 1 && a->Enables == 1 && !a->Disables);
    KCHECK(kern_irq_fire());
    kern_quiesce();
    KCHECK(a->Interrupts == 2 && a->Enables == 2 && a->Disables == 1 && a->Isrs == 2);
    /* A DPC removed from the provider queue but not entered still holds
     * the adapter. The miniport's own deregistration inside its halt
     * disconnects and waits for it; the work it queues then is dropped. */
    kern_hold_dpc(&((WKN_ADAPTER *)a->Handle)->Interrupt.Dpc);
    KCHECK(kern_irq_fire());
    for (i = 0; i < 100 && !kern_dpc_waiting(); ++i) kern_sleep(1);
    KCHECK(kern_dpc_waiting());
    worker = kern_spawn(surprisePciInterrupt, fdo, "surprise interrupt removal");
    for (i = 0; i < 100 && kern_irq_connected(); ++i) kern_sleep(1);
    KCHECK(!kern_irq_connected() && !kern_done(worker) && a->Halts == 1 && a->HaltMasks == 1);
    kern_hold_dpc(NULL);
    for (i = 0; i < 100 && !kern_done(worker); ++i) kern_sleep(1);
    KCHECK(kern_done(worker) && a->Halts == 1 && a->Interrupts == 2);
    KCHECK(kern_irq_disconnects() == 2 && !kern_irq_connected());
    KCHECK(a->EventCount == 2 && a->Events[1] == 2 && !a->HaltsAtEvent[1]);
    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
    noLeaks();

    /* The miniport fails after an ISR asks for deferred work. The host
     * disconnects without delivering the latched work or calling halt. */
    conf.InitStatus = WKN_FAILURE;
    pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
    fdo = pdo->AttachedDevice;
    KCHECK(kern_pci_start(fdo, &raw, &translated) == STATUS_UNSUCCESSFUL);
    a = adapters[2];
    /* Its storage is not written after its initialize failed (it may be gone):
     * the object pointer the connect left there is still there. */
    KCHECK(!a->Halts && !a->Interrupts && kern_irq_disconnects() == 3 && !kern_irq_connected());
    KCHECK(a->Irq.InterruptObject != NULL);
    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
    noLeaks();

    conf.InitStatus = WKN_SUCCESS;
    conf.OnRequest = failPciAddress;
    pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
    fdo = pdo->AttachedDevice;
    KCHECK(kern_pci_start(fdo, &raw, &translated) == STATUS_UNSUCCESSFUL);
    KCHECK(adapters[3]->Halts == 1 && kern_irq_disconnects() == 4);
    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
    noLeaks();

    conf.OnRequest = NULL;
    conf.OnInitialize = refusePciInterrupt;
    for (i = 0; i < 5; ++i) {
        pdo = kern_make_pdo();
        KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
        fdo = pdo->AttachedDevice;
        t->Type = i == 2 ? CmResourceTypeMemory : CmResourceTypeInterrupt;
        t->u.Interrupt.Vector = i == 3 ? 0 : 11;
        t->u.Interrupt.Affinity = i == 4 ? 0 : 1;
        KCHECK(kern_pci_start(fdo, i ? &raw : NULL, i > 1 ? &translated : NULL) == STATUS_SUCCESS);
        KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
        noLeaks();
    }

    conf.OnInitialize = initPciInterrupt;
    t->u.Interrupt.Affinity = 1;
    pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
    fdo = pdo->AttachedDevice;
    KCHECK(kern_pci_start(fdo, &raw, &translated) == STATUS_SUCCESS);
    a = adapters[adapterCount - 1];
    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_STOP_DEVICE)));
    KCHECK(kern_irq_disconnects() == 5 && a->Halts == 1);
    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
    noLeaks();
}

static unsigned pciSendHang, pciInterruptCauses;
#define PCI_TX_IRQ 1
#define PCI_RX_IRQ 2

static NST pciTrafficSend(MPA *a, WKN_PACKET *packet)
{
    (void)packet;
    pciSendHang = a->Hangs;
    return WKN_PENDING;
}

static BOOLEAN pciTrafficHang(MPA *a)
{
    return a->PendingCount && a->Hangs - pciSendHang >= 2;
}

static NST pciTrafficReset(MPA *a, PBOOLEAN addressing)
{
    KCHECK(kern_irq_connected());
    a->PendingCount = 0;                 /* the reset abandons the wedged send */
    a->LastFilter = 0;
    *addressing = TRUE;
    return WKN_PENDING;
}

static void pciTrafficIrq(MPA *a)
{
    unsigned causes = pciInterruptCauses;
    pciInterruptCauses = 0;
    KCHECK(a->Irq.InterruptObject);
    irqSyncAnswer = TRUE;
    KCHECK(NdisMSynchronizeWithInterrupt(&a->Irq, mpSynchronizeIrq, a));
    if (causes & PCI_TX_IRQ) KCHECK(mpCompleteSend(a, WKN_SUCCESS));
    if (causes & PCI_RX_IRQ) {
        UCHAR frame[60];
        KCHECK(a->LastFilter == 1);        /* directed traffic */
        memset(frame, 0x5a, sizeof(frame));
        memcpy(frame, a->Conf.Mac, 6);
        ((void (*)(PVOID, PVOID, PCHAR, PVOID, UINT, PVOID, UINT, UINT))a->Block->EthRxIndicateHandler)(
            a->Block->EthDB, NULL, (PCHAR)frame, frame, 14, frame + 14, 46, 46);
    }
}

static void initPciTraffic(MPA *a, PVOID config)
{
    PVOID buffer;
    PHYSICAL_ADDRESS physical;
    (void)config;
    KCHECK(NdisMAllocateMapRegisters(a->Handle, 0, 1, 1, 2048) == WKN_SUCCESS);
    NdisMAllocateSharedMemory(a->Handle, PAGE_SIZE, FALSE, &buffer, &physical);
    KCHECK(buffer && physical.QuadPart);
    KCHECK(registerPciInterrupt(a) == WKN_SUCCESS);
    a->RecognizeIrq = a->DeferIrq = TRUE;
}

static void sPciInterruptReset(void *x)
{
    CM_RESOURCE_LIST raw = {0}, translated;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR line;
    PDEVICE_OBJECT pdo, fdo;
    CLIENT *c = &clients[0];
    WKN_ADAPTER *adapter;
    MPA *a;
    ULONG filter = 1;
    unsigned i, dmaEvents, interrupts;
    (void)x;
    defaults();
    conf.HangSeconds = 1;
    conf.Attributes = 8;                  /* NDIS_ATTRIBUTE_BUS_MASTER */
    conf.SendPackets = 1;
    conf.OnSend = pciTrafficSend;
    conf.OnHang = pciTrafficHang;
    conf.OnReset = pciTrafficReset;
    conf.OnInitialize = initPciTraffic;
    conf.OnInterrupt = pciTrafficIrq;
    conf.OnHalt = haltPciInterrupt;
    pciInterruptTest = irqShared = TRUE;
    irqMode = LevelSensitive;
    irqBusVector = 20;
    irqLevel = 10;
    raw.Count = 1;
    raw.List[0].InterfaceType = PCIBus;
    raw.List[0].PartialResourceList.Count = 1;
    line = &raw.List[0].PartialResourceList.PartialDescriptors[0];
    line->Type = CmResourceTypeInterrupt;
    line->u.Interrupt.Level = 11;
    line->u.Interrupt.Vector = irqBusVector;
    translated = raw;
    line = &translated.List[0].PartialResourceList.PartialDescriptors[0];
    line->u.Interrupt.Vector = 0xb2;
    line->u.Interrupt.Level = irqLevel;
    line->u.Interrupt.Affinity = 1;
    kern_irq_expect(0xb2, irqLevel, 1, TRUE, LevelSensitive);
    loadMiniport();
    pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
    fdo = pdo->AttachedDevice;
    KCHECK(kern_pci_start(fdo, &raw, &translated) == STATUS_SUCCESS);
    a = adapters[0];
    adapter = a->Handle;
    dmaEvents = kern_dma_count;
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    KCHECK(request(c, 1, TRUE, OID_FILTER, &filter, sizeof(filter)) && awaitDone(c, 1, 100));

    KCHECK(sendFrame(c, 2, 0x22));
    kern_quiesce();
    KCHECK(a->PendingCount == 1 && !c->Done[(ULONG_PTR)cookie(c, 2)]);
    pciInterruptCauses = PCI_TX_IRQ | PCI_RX_IRQ;
    KCHECK(kern_irq_fire() && awaitDone(c, 2, 100));
    kern_quiesce();
    KCHECK(c->Status[(ULONG_PTR)cookie(c, 2)] == WKN_SUCCESS && c->Receives == 1);
    kern_sleep(2100);
    KCHECK(a->Hangs >= 2 && !a->Resets);

    KCHECK(sendFrame(c, 3, 0x33));         /* no interrupt for this send */
    for (i = 0; i < 150 && !a->ResetPending; ++i) kern_sleep(20);
    KCHECK(a->Resets == 1 && a->ResetPending && kern_irq_disconnects() == 0);
    KCHECK(registerPciInterrupt(a) == WKN_FAILURE);     /* still connected */
    NdisMDeregisterInterrupt(&a->Irq);                  /* passive reset worker */
    KCHECK(!kern_irq_connected() && !kern_irq_fire());
    kern_irq_status(STATUS_INSUFFICIENT_RESOURCES);
    KCHECK(registerPciInterrupt(a) == WKN_RESOURCES && !kern_irq_connected());
    kern_irq_status(STATUS_SUCCESS);
    interrupts = a->Interrupts;
    kern_irq_fire_on_connect();                         /* an assertion before connect returns */
    KCHECK(registerPciInterrupt(a) == WKN_SUCCESS);
    kern_quiesce();
    KCHECK(a->Interrupts == interrupts + 1 && kern_irq_connects() == 3 && kern_irq_disconnects() == 1);
    KCHECK(kern_dma_count == dmaEvents && adapter->DmaMaps && adapter->CommonDma);
    completeResetNow(a);
    KCHECK(awaitDone(c, 3, 100) && c->Status[(ULONG_PTR)cookie(c, 3)] == WKN_REQUEST_ABORTED);
    kern_quiesce();
    KCHECK(a->LastFilter == filter && a->SetsOf[0] == 2);

    KCHECK(sendFrame(c, 4, 0x44));
    kern_quiesce();
    KCHECK(a->PendingCount == 1);
    pciInterruptCauses = PCI_TX_IRQ;
    KCHECK(kern_irq_fire() && awaitDone(c, 4, 100));
    pciInterruptCauses = PCI_RX_IRQ;
    KCHECK(kern_irq_fire());
    kern_quiesce();
    KCHECK(c->Status[(ULONG_PTR)cookie(c, 4)] == WKN_SUCCESS && c->Receives == 2 &&
        c->LastLength == 60 && !memcmp(c->LastFrame, a->Conf.Mac, 6));
    kern_sleep(2100);
    KCHECK(a->Resets == 1);
    NdisMDeregisterInterrupt(&a->Irq);
    KCHECK(registerPciInterrupt(a) == WKN_FAILURE);     /* reset already complete */
    host->Release(1);
    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
    noLeaks();
}

/* pci-interrupt-during: an interrupt that arrives while the miniport is inside
 * its send or its HandleInterrupt (an RTL8139 raises transmit and receive inside
 * the transmit-status write; a receive lands while HandleInterrupt runs). The ISR
 * masks the device and latches the status; HandleInterrupt opens the mask again
 * at its end, which asserts the line at once when a status is raised. Every
 * latched status must reach a HandleInterrupt; a receive is never left. */
#define DURING_TX 1
#define DURING_RX 2
enum { DURING_NONE, DURING_MASKED, DURING_OPEN, DURING_TWICE };
static IRQ_DEVICE duringDevice;
static int duringMode;

static void duringRaise(unsigned status)
{
    duringDevice.Status |= status;
    if (duringDevice.Unmasked) kern_irq_fire();
}

static void duringUnmask(void)
{
    duringDevice.Unmasked = TRUE;
    if (duringDevice.Status) KCHECK(kern_irq_fire());
}

static NST duringSend(MPA *a, WKN_PACKET *packet)
{
    (void)a; (void)packet;
    duringRaise(DURING_TX | DURING_RX);  /* inside the transmit-status write */
    return WKN_SUCCESS;
}

static void duringIrq(MPA *a)
{
    unsigned causes = duringDevice.Latched;
    int mode = duringMode;
    duringDevice.Latched = 0;
    duringMode = mode == DURING_TWICE ? DURING_OPEN : DURING_NONE;
    KCHECK(!duringDevice.Unmasked && causes);
    if (causes & DURING_RX) {
        UCHAR frame[60];
        memset(frame, 0x5a, sizeof(frame));
        memcpy(frame, a->Conf.Mac, 6);
        ((void (*)(PVOID, PVOID, PCHAR, PVOID, UINT, PVOID, UINT, UINT))a->Block->EthRxIndicateHandler)(
            a->Block->EthDB, NULL, (PCHAR)frame, frame, 14, frame + 14, 46, 46);
        ((void (*)(PVOID))a->Block->EthRxCompleteHandler)(a->Block->EthDB);
    }
    if (mode == DURING_MASKED) duringRaise(DURING_RX);  /* lands while masked */
    duringUnmask();
    if (mode == DURING_OPEN || mode == DURING_TWICE) duringRaise(DURING_RX);  /* after the mask opened */
}

static void initDuring(MPA *a, PVOID config)
{
    (void)config;
    KCHECK(registerPciInterrupt(a) == WKN_SUCCESS);
    duringDevice.Unmasked = TRUE;
}

static void sPciInterruptDuring(void *x)
{
    CM_RESOURCE_LIST raw = {0}, translated;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR line;
    PDEVICE_OBJECT pdo, fdo;
    CLIENT *c = &clients[0];
    MPA *a;
    ULONG filter = 1;
    unsigned n;
    (void)x;
    defaults();
    conf.OnSend = duringSend;
    conf.OnInitialize = initDuring;
    conf.OnInterrupt = duringIrq;
    conf.OnHalt = haltPciInterrupt;
    pciInterruptTest = irqShared = TRUE;
    memset(&duringDevice, 0, sizeof(duringDevice));
    irqDevice = &duringDevice;
    irqMode = LevelSensitive;
    irqBusVector = 24;
    irqLevel = 10;
    raw.Count = 1;
    raw.List[0].InterfaceType = PCIBus;
    raw.List[0].PartialResourceList.Count = 1;
    line = &raw.List[0].PartialResourceList.PartialDescriptors[0];
    line->Type = CmResourceTypeInterrupt;
    line->u.Interrupt.Level = 11;
    line->u.Interrupt.Vector = irqBusVector;
    translated = raw;
    line = &translated.List[0].PartialResourceList.PartialDescriptors[0];
    line->u.Interrupt.Vector = 0xb2;
    line->u.Interrupt.Level = irqLevel;
    line->u.Interrupt.Affinity = 1;
    kern_irq_expect(0xb2, irqLevel, 1, TRUE, LevelSensitive);
    loadMiniport();
    pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
    fdo = pdo->AttachedDevice;
    KCHECK(kern_pci_start(fdo, &raw, &translated) == STATUS_SUCCESS);
    a = adapters[0];
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    KCHECK(request(c, 1, TRUE, OID_FILTER, &filter, sizeof(filter)) && awaitDone(c, 1, 100));

    /* The status raised inside the send: one HandleInterrupt takes both. */
    duringMode = DURING_NONE;
    KCHECK(sendFrame(c, 2, 0x22) && awaitDone(c, 2, 100));
    kern_quiesce();
    KCHECK(c->Status[(ULONG_PTR)cookie(c, 2)] == WKN_SUCCESS);
    KCHECK(a->Interrupts == 1 && c->Receives == 1);
    KCHECK(duringDevice.Unmasked && !duringDevice.Status && !duringDevice.Latched);

    /* A receive that lands while HandleInterrupt has the device masked: the
     * line asserts when the mask opens, and HandleInterrupt runs again. */
    duringMode = DURING_MASKED;
    KCHECK(sendFrame(c, 3, 0x33) && awaitDone(c, 3, 100));
    kern_quiesce();
    KCHECK(a->Interrupts == 3 && c->Receives == 3);
    KCHECK(duringDevice.Unmasked && !duringDevice.Status && !duringDevice.Latched);

    /* A receive after the mask opened, HandleInterrupt still running: the ISR
     * runs inside it and HandleInterrupt runs again after it returns. */
    duringMode = DURING_OPEN;
    KCHECK(sendFrame(c, 4, 0x44) && awaitDone(c, 4, 100));
    kern_quiesce();
    KCHECK(a->Interrupts == 5 && c->Receives == 5);
    KCHECK(duringDevice.Unmasked && !duringDevice.Status && !duringDevice.Latched);

    /* Twice in a row, then a send with no interrupt work left over. */
    duringMode = DURING_TWICE;
    KCHECK(sendFrame(c, 5, 0x55) && awaitDone(c, 5, 100));
    kern_quiesce();
    KCHECK(a->Interrupts == 8 && c->Receives == 8);
    KCHECK(duringDevice.Unmasked && !duringDevice.Status && !duringDevice.Latched);
    for (n = 6; n < 10; ++n) KCHECK(sendFrame(c, n, (unsigned char)n) && awaitDone(c, n, 100));
    kern_quiesce();
    KCHECK(a->Interrupts == 12 && c->Receives == 12 && a->SendCalls == 8);

    /* Removal with a status raised and latched but not yet handled: the host
     * disconnects and halts without HandleInterrupt. */
    duringDevice.Unmasked = FALSE;
    duringDevice.Latched = DURING_RX;
    host->Release(1);
    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
    KCHECK(a->Halts == 1 && a->HaltMasks == 1 && a->Interrupts == 12 && !kern_irq_connected());
    irqDevice = NULL;
    noLeaks();
}

/* The interrupt line of the PCI scenarios below: bus vector, level 11,
 * translated to 0xb2 at irqLevel, shared, level-sensitive. */
static void pciLine(CM_RESOURCE_LIST *raw, CM_RESOURCE_LIST *translated, ULONG vector)
{
    PCM_PARTIAL_RESOURCE_DESCRIPTOR line;
    memset(raw, 0, sizeof(*raw));
    pciInterruptTest = irqShared = TRUE;
    irqMode = LevelSensitive;
    irqBusVector = vector;
    irqLevel = 10;
    raw->Count = 1;
    raw->List[0].InterfaceType = PCIBus;
    raw->List[0].PartialResourceList.Count = 1;
    line = &raw->List[0].PartialResourceList.PartialDescriptors[0];
    line->Type = CmResourceTypeInterrupt;
    line->u.Interrupt.Level = 11;
    line->u.Interrupt.Vector = irqBusVector;
    *translated = *raw;
    line = &translated->List[0].PartialResourceList.PartialDescriptors[0];
    line->u.Interrupt.Vector = 0xb2;
    line->u.Interrupt.Level = irqLevel;
    line->u.Interrupt.Affinity = 1;
    kern_irq_expect(0xb2, irqLevel, 1, TRUE, LevelSensitive);
}

/* pci-reset-in-address-read: the address read's time-out resets the miniport
 * while the adapter is still initializing, after InitializeHandler returned.
 * Its passive reset worker deregisters and registers the interrupt again, and
 * the device asserts the line inside the connect. That work must reach a
 * HandleInterrupt (the reconnect's own handoff) before the start completes:
 * here HandleInterrupt is what answers the held query. A registration outside
 * the reset once InitializeHandler has returned is refused. */
typedef struct { PDEVICE_OBJECT Fdo; CM_RESOURCE_LIST *Raw, *Translated; NTSTATUS Status; } PCI_STARTER;
static void pciStarter(void *x)
{
    PCI_STARTER *s = x;
    s->Status = kern_pci_start(s->Fdo, s->Raw, s->Translated);
}
static NST pendResetDropsQuery(MPA *a, PBOOLEAN addressing) { (void)addressing; a->RequestPending = 0; return WKN_PENDING; }
static void answerHeldAddress(MPA *a)
{
    if (a->RequestPending && a->RequestOid == OID_PERMANENT) KCHECK(mpCompleteRequest(a, WKN_SUCCESS));
}
static void initRegisterOnly(MPA *a, PVOID config)
{
    (void)config;
    KCHECK(registerPciInterrupt(a) == WKN_SUCCESS);
    a->RecognizeIrq = a->DeferIrq = TRUE;
}
static void sPciResetInAddressRead(void *x)
{
    CM_RESOURCE_LIST raw, translated;
    PCI_STARTER st;
    PDEVICE_OBJECT pdo;
    MPA *a;
    unsigned i, interrupts;
    int worker;
    (void)x;
    defaults();
    conf.HangSeconds = 1;
    conf.OnInitialize = initRegisterOnly;
    conf.OnRequest = holdAddress;
    conf.OnReset = pendReset;
    conf.OnInterrupt = answerHeldAddress;
    conf.OnHalt = haltPciInterrupt;
    pciLine(&raw, &translated, 21);
    loadMiniport();
    pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
    st.Fdo = pdo->AttachedDevice;
    st.Raw = &raw;
    st.Translated = &translated;
    st.Status = STATUS_PENDING;
    worker = kern_spawn(pciStarter, &st, "start");
    for (i = 0; i < 100 && !(adapterCount && adapters[0]->RequestPending); ++i) kern_sleep(1);
    KCHECK(adapterCount == 1 && adapters[0]->RequestPending);
    a = adapters[0];
    KCHECK(registerPciInterrupt(a) == WKN_FAILURE);     /* still connected */
    for (i = 0; i < 400 && !a->ResetPending; ++i) kern_sleep(10);
    KCHECK(a->Resets == 1 && a->ResetPending && !kern_done(worker));
    NdisMDeregisterInterrupt(&a->Irq);                  /* the passive reset worker */
    KCHECK(!kern_irq_connected());
    interrupts = a->Interrupts;
    kern_irq_fire_on_connect();                         /* asserted before connect returns */
    KCHECK(registerPciInterrupt(a) == WKN_SUCCESS);
    for (i = 0; i < 100 && a->Interrupts == interrupts; ++i) kern_sleep(1);
    /* HandleInterrupt answered the held query: the start may now finish. */
    KCHECK(a->Interrupts == interrupts + 1 && !a->RequestPending);
    completeResetNow(a);
    for (i = 0; i < 1000 && !kern_done(worker); ++i) kern_sleep(1);
    KCHECK(kern_done(worker) && st.Status == STATUS_SUCCESS);
    /* Ready: a registration outside a reset is refused; the line still works. */
    NdisMDeregisterInterrupt(&a->Irq);
    KCHECK(registerPciInterrupt(a) == WKN_FAILURE && !kern_irq_connected());
    KCHECK(NT_SUCCESS(kern_pnp(st.Fdo, IRP_MN_REMOVE_DEVICE)) && a->Halts == 1);
    noLeaks();

    /* Again, and this time the worker registers before the reset is given:
     * InitializeHandler has returned, so it is refused, as at READY. */
    conf.OnReset = pendResetDropsQuery;
    pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
    st.Fdo = pdo->AttachedDevice;
    st.Status = STATUS_PENDING;
    worker = kern_spawn(pciStarter, &st, "start");
    for (i = 0; i < 100 && !(adapterCount == 2 && adapters[1]->RequestPending); ++i) kern_sleep(1);
    a = adapters[1];
    KCHECK(a->RequestPending && !a->ResetPending);
    NdisMDeregisterInterrupt(&a->Irq);
    KCHECK(registerPciInterrupt(a) == WKN_FAILURE && !kern_irq_connected());
    for (i = 0; i < 400 && !a->ResetPending; ++i) kern_sleep(10);
    KCHECK(a->ResetPending);
    KCHECK(registerPciInterrupt(a) == WKN_SUCCESS && kern_irq_connected());
    completeResetNow(a);
    for (i = 0; i < 1000 && !kern_done(worker); ++i) kern_sleep(1);
    KCHECK(kern_done(worker) && st.Status == STATUS_UNSUCCESSFUL);   /* the held query was aborted */
    KCHECK(a->Halts == 1 && !kern_irq_connected());
    KCHECK(NT_SUCCESS(kern_pnp(st.Fdo, IRP_MN_REMOVE_DEVICE)));
    noLeaks();
}

/* pci-surprise-drain: a surprise removal of a 5.1 miniport whose send is
 * still in it. First the send's completion is already queued for
 * HandleInterrupt (its interrupt DPC held) when the removal begins: the
 * interrupt stays connected through the notification and the drain, so the
 * completion arrives and the send succeeds; then the disconnect, then the
 * halt. Then a device that is gone: nothing completes the send, and after
 * one hang period with no interrupt work the host retires it as aborted; the
 * record stays until the halt, where the miniport completes it late, which
 * is recognised. */
static void surpriseWorker(void *x)
{
    PDEVICE_OBJECT fdo = x;
    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_SURPRISE_REMOVAL)));
}
static void initSurpriseTraffic(MPA *a, PVOID config)
{
    (void)config;
    KCHECK(registerPciInterrupt(a) == WKN_SUCCESS);
    a->RecognizeIrq = a->DeferIrq = TRUE;
}
static void surpriseTrafficIrq(MPA *a)
{
    unsigned causes = pciInterruptCauses;
    pciInterruptCauses = 0;
    if (causes & PCI_TX_IRQ) KCHECK(mpCompleteSend(a, WKN_SUCCESS));
}
static void sPciSurpriseDrain(void *x)
{
    CM_RESOURCE_LIST raw, translated;
    PDEVICE_OBJECT pdo, fdo;
    CLIENT *c = &clients[0];
    WKN_ADAPTER *adapter;
    MPA *a;
    ULONG filter = 1;
    unsigned i, round;
    int worker;
    (void)x;
    defaults();
    conf.Ndis51 = 1;
    conf.Attributes = 0x80;              /* NDIS_ATTRIBUTE_SURPRISE_REMOVE_OK */
    conf.HangSeconds = 1;
    conf.SurpriseKeepsSends = 1;
    conf.OnSend = pciTrafficSend;
    conf.OnInitialize = initSurpriseTraffic;
    conf.OnInterrupt = surpriseTrafficIrq;
    conf.OnHalt = haltPciInterrupt;
    pciLine(&raw, &translated, 22);
    loadMiniport();
    for (round = 0; round < 2; ++round) {
        conf.HaltCompletesSends = round == 1;
        haltKeepsInterrupt = round == 1;     /* then the host disconnects after the halt */
        a = NULL;
        pdo = kern_make_pdo();
        KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
        fdo = pdo->AttachedDevice;
        KCHECK(kern_pci_start(fdo, &raw, &translated) == STATUS_SUCCESS);
        a = adapters[adapterCount - 1];
        adapter = a->Handle;
        KCHECK(claim(c, 1) == WKN_SUCCESS);
        KCHECK(request(c, 1, TRUE, OID_FILTER, &filter, sizeof(filter)) && awaitDone(c, 1, 100));
        KCHECK(sendFrame(c, 2, 0x22));
        kern_quiesce();
        KCHECK(a->PendingCount == 1 && !c->Done[(ULONG_PTR)cookie(c, 2)]);
        if (round == 0) {
            /* The completion latched and its DPC taken but not yet entered. */
            kern_hold_dpc(&adapter->Interrupt.Dpc);
            pciInterruptCauses = PCI_TX_IRQ;
            KCHECK(kern_irq_fire());
            for (i = 0; i < 100 && !kern_dpc_waiting(); ++i) kern_sleep(1);
            KCHECK(kern_dpc_waiting());
        }
        worker = kern_spawn(surpriseWorker, fdo, "surprise removal");
        for (i = 0; i < 200 && !(a->EventCount == 2 && !a->Inside); ++i) kern_sleep(1);
        if (round == 0) {
            /* Released once the notification has returned (a host that
             * disconnects first waits for this DPC before it notifies). */
            kern_hold_dpc(NULL);
            for (i = 0; i < 500 && !kern_done(worker); ++i) kern_sleep(1);
            KCHECK(kern_done(worker));       /* well inside one hang period */
            KCHECK(c->Status[(ULONG_PTR)cookie(c, 2)] == WKN_SUCCESS && a->Interrupts == 1);
        } else {
            kern_sleep(500);
            KCHECK(!kern_done(worker) && !c->Done[(ULONG_PTR)cookie(c, 2)]);
            for (i = 0; i < 3000 && !kern_done(worker); ++i) kern_sleep(1);
            KCHECK(kern_done(worker));
            KCHECK(c->Status[(ULONG_PTR)cookie(c, 2)] == WKN_REQUEST_ABORTED && !a->Interrupts);
            KCHECK(kern_logged("sends the miniport still holds are retired") == 1);
            KCHECK(kern_logged("not in the miniport") == 0);
        }
        KCHECK(a->EventCount == 2 && a->Events[1] == 2 && a->IrqAtSurprise);
        KCHECK(c->Withdrawn && a->Halts == 1 && a->HaltMasks == (round == 0) && !a->PendingCount && !kern_irq_connected());
        KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
        host->Release(1);
        noLeaks();
    }
}

/* pci-halt-after-handle: a HandleInterrupt that starts during a surprise
 * removal's drain (the device interrupts as the deserialized 5.1 miniport is
 * told) and is still running when the drain is done finishes before the halt
 * is called; the interrupt is still connected for the halt, which masks and
 * deregisters it. */
static void sPciHaltAfterHandle(void *x)
{
    CM_RESOURCE_LIST raw, translated;
    PDEVICE_OBJECT pdo, fdo;
    MPA *a;
    unsigned i;
    int worker;
    (void)x;
    defaults();
    conf.Ndis51 = 1;
    conf.Attributes = 0x80 | DESERIALIZE;   /* NDIS_ATTRIBUTE_SURPRISE_REMOVE_OK */
    conf.SurpriseFiresHeld = 1;
    conf.OnInitialize = initRegisterOnly;
    conf.OnHalt = haltPciInterrupt;
    pciLine(&raw, &translated, 26);
    loadMiniport();
    pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
    fdo = pdo->AttachedDevice;
    KCHECK(kern_pci_start(fdo, &raw, &translated) == STATUS_SUCCESS);
    a = adapters[0];
    worker = kern_spawn(surpriseWorker, fdo, "surprise removal");
    for (i = 0; i < 200 && !irqHandleHeld; ++i) kern_sleep(1);
    KCHECK(irqHandleHeld);
    kern_sleep(50);
    KCHECK(!kern_done(worker) && !a->Halts);
    irqHandleHeld = holdIrqHandle = FALSE;
    for (i = 0; i < 200 && !kern_done(worker); ++i) kern_sleep(1);
    KCHECK(kern_done(worker) && a->Halts == 1 && a->HaltMasks == 1 && a->Interrupts == 1 && !kern_irq_connected());
    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
    noLeaks();
}

/* pci-retire-interrupt, -callback, -isr: the interleavings of a surprise
 * removal's retirement. 2: as 0, but the device's ISR is still in the
 * miniport, its deferred work not yet published, when the loop takes the
 * retirement: the decision waits for the ISR and the send succeeds.
 * 0: the drain has posted the retirement while the loop is held (a miniport
 * timer stalls in it), and the device's completion interrupt comes before the
 * loop takes it: the interrupt work wins, the send succeeds, nothing is
 * retired. 1: the miniport completes the retired send from inside the abort
 * callback to its instance: the completion finds the record, which is freed
 * once the callback returns, and no completion goes unrecognised. */
static MPA *retireMiniport;
static void retireCompletesInCallback(CLIENT *c, ULONG_PTR k, unsigned long status)
{
    KIRQL old;
    (void)c;
    if (k != (ULONG_PTR)cookie(&clients[0], 2) || status != WKN_REQUEST_ABORTED) return;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    KCHECK(mpCompleteSend(retireMiniport, WKN_FAILURE));
    KeLowerIrql(old);
}
static void fireInterrupt(void *x) { (void)x; KCHECK(kern_irq_fire()); }

/* pci-deregister-twice: during a reset the worker deregisters (its close
 * held in the drain of a DPC) and registers again in the same storage; a
 * second deregistration of the first registration, waiting for that drain,
 * then finds the replacement and leaves it connected. */
static BOOLEAN hungOnce(MPA *a) { return a->Hangs == 2 && !a->Resets; }
static void deregisterThenRegister(void *x)
{
    MPA *a = x;
    NdisMDeregisterInterrupt(&a->Irq);
    KCHECK(registerPciInterrupt(a) == WKN_SUCCESS);   /* no wait between: the waiter is still asleep */
}
static void deregisterOnly(void *x) { NdisMDeregisterInterrupt(&((MPA *)x)->Irq); }
static void sPciDeregisterTwice(void *x)
{
    CM_RESOURCE_LIST raw, translated;
    PDEVICE_OBJECT pdo, fdo;
    WKN_ADAPTER *adapter;
    MPA *a;
    unsigned i, connects;
    int first, second;
    (void)x;
    defaults();
    conf.HangSeconds = 1;
    conf.OnHang = hungOnce;
    conf.OnReset = pendReset;
    conf.OnInitialize = initRegisterOnly;
    conf.OnHalt = haltPciInterrupt;
    pciLine(&raw, &translated, 28);
    loadMiniport();
    pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
    fdo = pdo->AttachedDevice;
    KCHECK(kern_pci_start(fdo, &raw, &translated) == STATUS_SUCCESS);
    a = adapters[0];
    adapter = a->Handle;
    for (i = 0; i < 400 && !a->ResetPending; ++i) kern_sleep(10);
    KCHECK(a->ResetPending);
    kern_hold_dpc(&adapter->Interrupt.Dpc);
    KCHECK(kern_irq_fire());
    for (i = 0; i < 100 && !kern_dpc_waiting(); ++i) kern_sleep(1);
    KCHECK(kern_dpc_waiting());
    connects = kern_irq_connects();
    first = kern_spawn(deregisterThenRegister, a, "reset worker");
    for (i = 0; i < 100 && kern_irq_connected(); ++i) kern_sleep(1);
    KCHECK(!kern_irq_connected() && !kern_done(first));   /* in the drain */
    second = kern_spawn(deregisterOnly, a, "second deregistration");
    kern_sleep(5);
    KCHECK(!kern_done(second));
    kern_hold_dpc(NULL);
    for (i = 0; i < 200 && !(kern_done(first) && kern_done(second)); ++i) kern_sleep(1);
    KCHECK(kern_done(first) && kern_done(second));
    KCHECK(kern_irq_connects() == connects + 1);
    KCHECK(kern_irq_connected() && a->Irq.InterruptObject);   /* the replacement survives */
    completeResetNow(a);
    kern_quiesce();
    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)) && a->Halts == 1 && a->HaltMasks == 1);
    noLeaks();
}
/* pci-retire-after-quiet: right after the retirement's synchronized step the
 * device's completion ISR starts and is held before it publishes its work.
 * The retirement was decided and the send moved inside that step, so the ISR
 * finds no send still held: it never runs beside a decision that missed it. */
static void isrAfterQuiet(void)
{
    isrHold = 1;
    kern_spawn(fireInterrupt, NULL, "device");
    while (!isrHeld) kern_stall(1);
}

/* pci-halt-frees-context: a halt that releases its context, the interrupt
 * storage in it included, and leaves the deregistration to the host. The
 * device interrupts before the host's disconnect (at its next acquisition of
 * the adapter's lock): the ISR does not enter the halted miniport, and the
 * host's disconnect writes nothing into the released storage. */
static WKN_ADAPTER *freedAdapter;
static int interruptAfterHaltRan;
static void interruptAfterHalt(void *x) { (void)x; KCHECK(!kern_irq_fire()); interruptAfterHaltRan = 1; }
static void haltFreesContext(MPA *a)
{
    KCHECK(kern_irq_connected() && a->Irq.InterruptObject);
    memset(&a->Irq, 0xa5, sizeof(a->Irq));          /* released, as far as the host may know */
    kern_interrupt_on_lock(&freedAdapter->Lock, interruptAfterHalt, NULL);
}
static void sPciHaltFreesContext(void *x)
{
    CM_RESOURCE_LIST raw, translated;
    PDEVICE_OBJECT pdo, fdo;
    MPA *a;
    unsigned k;
    (void)x;
    defaults();
    conf.OnInitialize = initRegisterOnly;
    conf.OnHalt = haltFreesContext;
    pciLine(&raw, &translated, 27);
    loadMiniport();
    pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
    fdo = pdo->AttachedDevice;
    KCHECK(kern_pci_start(fdo, &raw, &translated) == STATUS_SUCCESS);
    a = adapters[0];
    freedAdapter = a->Handle;
    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
    KCHECK(a->Halts == 1 && interruptAfterHaltRan && !kern_irq_connected() && kern_irq_disconnects() == 1);
    for (k = 0; k < sizeof(a->Irq); ++k) KCHECK(((PUCHAR)&a->Irq)[k] == 0xa5);
    noLeaks();
}
static void retireRound(unsigned round)
{
    CM_RESOURCE_LIST raw, translated;
    PDEVICE_OBJECT pdo, fdo;
    CLIENT *c = &clients[0];
    MPA *a;
    ULONG filter = 1;
    unsigned i;
    int worker;
    defaults();
    conf.Ndis51 = 1;
    conf.Attributes = 0x80;              /* NDIS_ATTRIBUTE_SURPRISE_REMOVE_OK */
    conf.HangSeconds = 1;
    conf.SurpriseKeepsSends = 1;
    conf.OnSend = pciTrafficSend;
    conf.OnInitialize = initSurpriseTraffic;
    conf.OnInterrupt = surpriseTrafficIrq;
    conf.OnHalt = haltPciInterrupt;
    conf.HaltCompletesSends = round >= 3;  /* its halt relinquishes the send it still holds */
    conf.SurpriseDeregisters = round == 4; /* pci-retire-deregistered */
    pciLine(&raw, &translated, 25);
    loadMiniport();
    {
        unsigned retired = kern_logged("sends the miniport still holds are retired");
        conf.Mac[5] = (unsigned char)(0x60 + round);
        pdo = kern_make_pdo();
        KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
        fdo = pdo->AttachedDevice;
        KCHECK(kern_pci_start(fdo, &raw, &translated) == STATUS_SUCCESS);
        a = retireMiniport = adapters[adapterCount - 1];
        KCHECK(claim(c, 1) == WKN_SUCCESS);
        KCHECK(request(c, 1, TRUE, OID_FILTER, &filter, sizeof(filter)) && awaitDone(c, 1, 100));
        KCHECK(sendFrame(c, 2, 0x22));
        kern_quiesce();
        KCHECK(a->PendingCount == 1);
        sendDoneHook = round == 1 ? retireCompletesInCallback : NULL;
        worker = kern_spawn(surpriseWorker, fdo, "surprise removal");
        for (i = 0; i < 200 && !(a->EventCount == 2 && !a->Inside); ++i) kern_sleep(1);
        KCHECK(a->EventCount == 2 && a->Events[1] == 2);
        if (round == 0 || round == 2 || round == 3) {
            NdisMInitializeTimer(&a->Timer, a->Handle, irqTestTimer, a);
            holdLoop = 1;
            loopHeld = 0;
            NdisMSetTimer(&a->Timer, 1);
            for (i = 0; i < 100 && !loopHeld; ++i) kern_sleep(1);
            KCHECK(loopHeld);
            for (i = 0; i < 3000 && kern_logged("sends the miniport still holds are retired") == retired; ++i) kern_sleep(1);
            KCHECK(kern_logged("sends the miniport still holds are retired") == retired + 1);
            pciInterruptCauses = PCI_TX_IRQ;
            if (round == 3) {
                isrWatch = a->Handle;
                isrSawHeldSend = 0;
                kern_irq_after_sync(isrAfterQuiet);
                holdLoop = 0;
                for (i = 0; i < 200 && !isrHeld; ++i) kern_sleep(1);
                KCHECK(isrHeld);
                kern_sleep(20);
                isrHold = 0;
            } else if (round == 0) {
                KCHECK(kern_irq_fire());
                kern_sleep(5);               /* its DPC queues the interrupt work behind the retirement */
                holdLoop = 0;
            } else {
                /* The ISR is in the miniport, its deferred work not yet
                 * published, when the loop takes the retirement. */
                isrHold = 1;
                kern_spawn(fireInterrupt, NULL, "device");
                for (i = 0; i < 100 && !isrHeld; ++i) kern_sleep(1);
                KCHECK(isrHeld);
                holdLoop = 0;
                kern_sleep(20);
                isrHold = 0;
            }
            for (i = 0; i < 3000 && !kern_done(worker); ++i) kern_sleep(1);
            KCHECK(kern_done(worker));
            if (round == 3) {
                KCHECK(!isrSawHeldSend);
                KCHECK(c->Status[(ULONG_PTR)cookie(c, 2)] == WKN_REQUEST_ABORTED);
            } else {
                KCHECK(c->Status[(ULONG_PTR)cookie(c, 2)] == WKN_SUCCESS && a->Interrupts == 1);
            }
        } else {
            for (i = 0; i < 3000 && !kern_done(worker); ++i) kern_sleep(1);
            KCHECK(kern_done(worker));
            KCHECK(c->Status[(ULONG_PTR)cookie(c, 2)] == WKN_REQUEST_ABORTED && !a->PendingCount);
        }
        KCHECK(kern_logged("not in the miniport") == 0);
        sendDoneHook = NULL;
        KCHECK(c->Withdrawn && a->Halts == 1 && !kern_irq_connected());
        KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
        host->Release(1);
        noLeaks();
    }
}
static void sPciRetireInterrupt(void *x) { (void)x; retireRound(0); }
static void sPciRetireCallback(void *x) { (void)x; retireRound(1); }
static void sPciRetireIsr(void *x) { (void)x; retireRound(2); }
static void sPciRetireAfterQuiet(void *x) { (void)x; retireRound(3); }
/* pci-retire-deregistered: the miniport deregistered its interrupt when told
 * of the removal and still holds a send: the closed connection does not hold
 * the retirement back; the send is told aborted and the halt runs. */
static void sPciRetireDeregistered(void *x) { (void)x; retireRound(4); }

#ifdef WKN_PCI_TRACE
/* The trace build's own cases (the build with WKN_PCI_TRACE runs the pci-
 * scenarios and these). */

/* pci-trace-record, -long, -commit: the ring keeps each record whole and only what its format
 * names. A record of five values comes back exactly as printf writes it; the
 * eleven-value connect line is printed at once and never replayed from the
 * ring; a dump that runs between a writer's taking of its slot and its
 * commit (an interrupt on the trace lock) prints no stale or partial record,
 * and every record printed is in order. */
static WKN_ADAPTER *traceAdapter;
static unsigned traceLines, traceBad;
static long traceLast;
static void traceHook(const char *line)
{
    const char *p = strstr(line, "ring seq ");
    long seq = 0, check = 0;
    if (!p) return;
    ++traceLines;
    if (sscanf(p, "ring seq %ld check %ld", &seq, &check) != 2 || check != seq * 7 + 1 || seq <= traceLast) ++traceBad;
    traceLast = seq;
}
/* pci-trace-stale: records written while another writer is held between
 * reserving its index and taking its slot, a whole rotation of them. */
static void traceRotate(void *x)
{
    long n;
    (void)x;
    for (n = 2001; n <= 2256; ++n) WkNdisPciRecord("wkndis pci %p: ring seq %ld check %ld\n", traceAdapter, n, n * 7 + 1);
}
static void traceDumpNow(void *x)
{
    (void)x;
    traceLast = 0;
    WkNdisPciDump(traceAdapter);
}
/* The rig of the three: a started PCI adapter with an interrupt, its
 * connect printed, then part (0: one record of five values and the ISR's
 * line; 1: the connect line not replayed; 2: the commit marker). */
static void traceRingPart(int part)
{
    CM_RESOURCE_LIST raw, translated;
    PDEVICE_OBJECT pdo, fdo;
    MPA *a;
    long n;
    defaults();
    conf.OnInitialize = initRegisterOnly;
    conf.OnHalt = haltPciInterrupt;
    pciLine(&raw, &translated, 23);
    loadMiniport();
    pdo = kern_make_pdo();
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
    fdo = pdo->AttachedDevice;
    KCHECK(kern_pci_start(fdo, &raw, &translated) == STATUS_SUCCESS);
    a = adapters[0];
    traceAdapter = a->Handle;
    KCHECK(kern_logged("interrupt connect raw=") == 1);
    if (part == 0) {
        KCHECK(kern_irq_fire());
        kern_quiesce();
        WkNdisPciRecord("wkndis pci %p: ring five %08lx %u %s %x\n", traceAdapter, 0x1234UL, 7U, "text", 0xabU);
        WkNdisPciDump(traceAdapter);
        KCHECK(kern_logged(": ring five 00001234 7 text ab\n") == 1);
        KCHECK(kern_logged(": ISR #1 recognized=1 queue=1 latched=0\n") == 1);
    } else if (part == 1) {
        WkNdisPciDump(traceAdapter);
        KCHECK(kern_logged("interrupt connect raw=") == 1);   /* printed once, not replayed */
    } else if (part == 4) {
        /* The same across the rollover of the index: the held writer's index
         * is the last but one before it, the newer record's in that slot is
         * 254 after it. */
        kern_log_hook(traceHook);
        traceAdapter->PciRingNext = (ULONG)0 - 302;
        for (n = 1; n <= 300; ++n) WkNdisPciRecord("wkndis pci %p: ring seq %ld check %ld\n", traceAdapter, n, n * 7 + 1);
        kern_interrupt_on_lock(&traceAdapter->PciTraceLock, traceRotate, NULL);
        WkNdisPciRecord("wkndis pci %p: ring seq %ld check %ld\n", traceAdapter, 1000L, 1000L * 7 + 1);
        traceLines = traceBad = 0;
        traceDumpNow(NULL);
        KCHECK(!traceBad && traceLast == 2256 && traceLines == 256);
        kern_log_hook(NULL);
    } else if (part == 3) {
        /* The held writer's index comes round again in the rotation; its
         * late record must not replace the newer one in that slot. */
        kern_log_hook(traceHook);
        for (n = 1; n <= 300; ++n) WkNdisPciRecord("wkndis pci %p: ring seq %ld check %ld\n", traceAdapter, n, n * 7 + 1);
        kern_interrupt_on_lock(&traceAdapter->PciTraceLock, traceRotate, NULL);
        WkNdisPciRecord("wkndis pci %p: ring seq %ld check %ld\n", traceAdapter, 1000L, 1000L * 7 + 1);
        traceLines = traceBad = 0;
        traceDumpNow(NULL);
        KCHECK(!traceBad && traceLast == 2256 && traceLines == 256);
        kern_log_hook(NULL);
    } else {
        /* Wrap the ring, then dump from inside the next record's write. */
        kern_log_hook(traceHook);
        for (n = 1; n <= 300; ++n) WkNdisPciRecord("wkndis pci %p: ring seq %ld check %ld\n", traceAdapter, n, n * 7 + 1);
        traceLines = traceBad = 0;
        kern_interrupt_on_lock(&traceAdapter->PciTraceLock, traceDumpNow, NULL);
        WkNdisPciRecord("wkndis pci %p: ring seq %ld check %ld\n", traceAdapter, 301L, 301L * 7 + 1);
        KCHECK(traceLines >= 200 && !traceBad);
        traceLines = 0;
        traceDumpNow(NULL);              /* after the commit: the newest is there, in order */
        KCHECK(traceLines >= 200 && !traceBad && traceLast == 301);
        kern_log_hook(NULL);
    }
    KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
    noLeaks();
}
static void sPciTraceRecord(void *x) { (void)x; traceRingPart(0); }
static void sPciTraceLong(void *x) { (void)x; traceRingPart(1); }
static void sPciTraceCommit(void *x) { (void)x; traceRingPart(2); }
static void sPciTraceStale(void *x) { (void)x; traceRingPart(3); }
static void sPciTraceRollover(void *x) { (void)x; traceRingPart(4); }

/* pci-trace-device: the hang dump reads device registers only of an RTL8139
 * whose first I/O BAR is assigned as at least its 256 register ports, and the
 * ring only inside the shared memory that holds the device's ring base and
 * the whole ring its receive configuration names. Never the vendor context. */
static ULONG traceRingBytes;
static PVOID traceRing, traceOther;
static PHYSICAL_ADDRESS traceRingPhysical, traceOtherPhysical;
static void initTraceDevice(MPA *a, PVOID config)
{
    (void)config;
    KCHECK(NdisMAllocateMapRegisters(a->Handle, 0, 1, 1, 2048) == WKN_SUCCESS);
    NdisMAllocateSharedMemory(a->Handle, traceRingBytes, FALSE, &traceRing, &traceRingPhysical);
    NdisMAllocateSharedMemory(a->Handle, 65536, FALSE, &traceOther, &traceOtherPhysical);
    KCHECK(traceRing && traceOther);
}
/* Case 7: a hosted configuration write, moving BAR 0, attempted just after
 * the dump read BAR 0. It must not land before the dump's register reads. */
static WKN_ADAPTER *raceAdapter;
static ULONG_PTR raceLastPort;
static int raceArmed;
static void raceWriter(void *x)
{
    ULONG bar = 0xe001;
    (void)x;
    KCHECK(NdisWritePciSlotInformation(raceAdapter, 4, 0x10, &bar, 4) == 4);
    raceLastPort = kern_last_pci_port();  /* the last port read before the write was let through */
}
static void raceOnBarRead(ULONG offset)
{
    if (offset != 0x10 || !raceArmed) return;
    raceArmed = 0;
    kern_spawn(raceWriter, NULL, "configuration writer");
    kern_sleep(10);
}
static void sPciTraceDevice(void *x)
{
    struct { CM_RESOURCE_LIST List; CM_PARTIAL_RESOURCE_DESCRIPTOR Extra[1]; } raw, translated;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR r0, t0;
    unsigned c;
    (void)x;
    defaults();
    conf.Attributes = 8;                 /* NDIS_ATTRIBUTE_BUS_MASTER */
    conf.OnInitialize = initTraceDevice;
    memset(&raw, 0, sizeof(raw));
    raw.List.Count = 1;
    raw.List.List[0].InterfaceType = PCIBus;
    raw.List.List[0].PartialResourceList.Count = 1;
    r0 = &raw.List.List[0].PartialResourceList.PartialDescriptors[0];
    r0->Type = CmResourceTypePort;
    r0->Flags = CM_RESOURCE_PORT_IO;
    r0->u.Port.Start = physical(0xc000);
    memcpy(&translated, &raw, sizeof(translated));
    t0 = &translated.List.List[0].PartialResourceList.PartialDescriptors[0];
    kern_dma_distinct_physical(1);
    loadMiniport();
    /* 0: an RTL8139, its ring of 8 KB + 16; 1: its RCR names a 64 KB ring;
     * 2: an e1000; 3: an RTL8139 whose BAR is 32 ports; 4: a 256-port range
     * assigned, but BAR 0 elsewhere; 5: I/O decode turned off after the
     * start; 6: BAR 0 moved by a configuration write after the start;
     * 7: as 0, with a write attempted between the BAR check and the reads. */
    for (c = 0; c < 8; ++c) {
        PDEVICE_OBJECT pdo = kern_make_pdo(), fdo;
        USHORT device = c == 2 ? 0x100e : 0x8139, vendor = c == 2 ? 0x8086 : 0x10ec, command = 0;
        ULONG bar0 = c == 4 ? 0xd001 : 0xc001;
        WKN_ADAPTER *adapter;
        ULONG_PTR lastPort;
        unsigned int *ring;
        unsigned k;
        KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
        fdo = pdo->AttachedDevice;
        kern_pci_location(pdo, 0, 4, 0);
        KCHECK(HalSetBusDataByOffset(PCIConfiguration, 0, 4, &vendor, 0, 2) == 2);
        KCHECK(HalSetBusDataByOffset(PCIConfiguration, 0, 4, &device, 2, 2) == 2);
        KCHECK(HalSetBusDataByOffset(PCIConfiguration, 0, 4, &command, 4, 2) == 2);
        KCHECK(HalSetBusDataByOffset(PCIConfiguration, 0, 4, &bar0, 0x10, 4) == 4);
        r0->u.Port.Length = t0->u.Port.Length = c == 3 ? 0x20 : 0x100;
        traceRingBytes = 8192 + 16 + 1536;
        KCHECK(kern_pci_start(fdo, &raw.List, &translated.List) == STATUS_SUCCESS);
        adapter = adapters[adapterCount - 1]->Handle;
        /* The decode on after the start, as a miniport may set it; off in 5. */
        command = c == 5 ? 0 : 1;
        KCHECK(HalSetBusDataByOffset(PCIConfiguration, 0, 4, &command, 4, 2) == 2);
        if (c == 6) {
            bar0 = 0xe001;
            KCHECK(HalSetBusDataByOffset(PCIConfiguration, 0, 4, &bar0, 0x10, 4) == 4);
        }
        ring = traceRing;
        for (k = 0; k < 4; ++k) {
            ring[(0x100 >> 2) + k] = 0x11111111U * (k + 1);
            ((unsigned int *)traceOther)[(0x100 >> 2) + k] = 0xdead0000U + k;
        }
        WRITE_PORT_ULONG((PULONG)0xc030, (ULONG)traceRingPhysical.QuadPart);
        WRITE_PORT_ULONG((PULONG)0xc044, c == 1 ? 3UL << 11 : 0);
        WRITE_PORT_USHORT((PUSHORT)0xc038, 0x100 - 16);
        WRITE_PORT_ULONG((PULONG)0xbff0, 0);   /* the last port touched: one the dump never reads */
        lastPort = kern_last_pci_port();
        if (c == 7) {
            raceAdapter = adapter;
            raceLastPort = 0;
            raceArmed = 1;
            kern_pci_read_hook(raceOnBarRead);
        }
        WkNdisPciDumpHardware(adapter);
        if (c == 7) {
            unsigned w;
            for (w = 0; w < 100 && !raceLastPort; ++w) kern_sleep(1);
            kern_pci_read_hook(NULL);
            KCHECK(!raceArmed && raceLastPort >= 0xc000 && raceLastPort < 0xc100);
        }
        if (c < 2 || c == 7) {
            KCHECK(kern_last_pci_port() != lastPort);
            KCHECK(kern_logged("device CR=") == (c == 7 ? 3U : c + 1));
        } else {
            KCHECK(kern_last_pci_port() == lastPort);   /* not one register read */
        }
        KCHECK(kern_logged("at CAPR+16 (0100) 11111111 22222222 33333333 44444444") == (c == 7 ? 2U : 1U));
        KCHECK(kern_logged("dead000") == 0);
        KCHECK(kern_logged("ctx +") == 0);
        KCHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_REMOVE_DEVICE)));
        noLeaks();
    }
    KCHECK(kern_logged("is not an RTL8139") == 1);
    KCHECK(kern_logged("BAR 0 is not an assigned, decoded RTL8139 register file") == 4);
    KCHECK(kern_logged("ring not read") == 1);
}
#endif

/* A stop and a start of the adapter's device, as WINWDM's backends send
 * them for a restart (question 265): the stop's query refused while an
 * instance holds the adapter, allowed once it is released; the stop halts
 * the miniport once; the start initializes it again, and the adapter is
 * claimed and sends again; the removal halts the new initialization once.
 * NdisSystemProcessorCount gives the system's processors. */
static void sStopRestart(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    MPA *first;
    (void)x;
    defaults();
    loadMiniport();
    if (NdisSystemProcessorCount() != 2) kern_fail("NdisSystemProcessorCount answered %u, not the 2 processors", NdisSystemProcessorCount());
    startAdapter(&r);
    first = r.A;
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    KCHECK(sendFrame(c, 1, 0x31) && awaitDone(c, 1, 1000));
    KCHECK(!NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_QUERY_STOP_DEVICE)));
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_CANCEL_STOP_DEVICE)));
    host->Release(1);
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_QUERY_STOP_DEVICE)));
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_STOP_DEVICE)));
    KCHECK(first->Halts == 1);
    if (!NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_START_DEVICE))) kern_fail("the start after a stop failed");
    KCHECK(adapterCount == 2);
    r.A = adapters[1];
    KCHECK(r.A->Halts == 0 && first->Halts == 1);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    KCHECK(sendFrame(c, 2, 0x32) && awaitDone(c, 2, 1000));
    KCHECK(r.A->SentCount == 1 && r.A->Sent[0][0] == 0x32);
    host->Release(1);
    removeAdapter(&r, 0);
    KCHECK(first->Halts == 1);
    noLeaks();
}

/* An instance that holds an adapter claims again: the same handle when no
 * number is asked or the adapter's own, nothing for another number. */
static void sClaimAgain(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    void *first, *h = NULL;
    (void)x;
    defaults();
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    first = c->Handle;
    KCHECK(host->Claim(1, 0, 0, 0, &c->C, &h) == WKN_SUCCESS && h == first);
    h = NULL;
    if (host->Claim(1, 1, 99, 0, &c->C, &h) != WKN_ADAPTER_NOT_FOUND || h) kern_fail("a held adapter given for another number");
    KCHECK(host->Claim(1, 0, 0, 0, &c->C, &h) == WKN_SUCCESS && h == first);
    host->Release(1);
    removeAdapter(&r, 0);
    noLeaks();
}

/* Operations belong to the instance that gave them:
 * after one instance is released, its send and request completing do not
 * reach the next instance, and its request buffer is not written. */
static void sOwner(void *x)
{
    RIG r;
    CLIENT *a = &clients[0], *b = &clients[1];
    static unsigned char buffer[8];
    unsigned i;
    (void)x;
    defaults();
    conf.OnSend = pendSend;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(a, 1) == WKN_SUCCESS);
    KCHECK(sendFrame(a, 1, 1));
    memset(buffer, 0, sizeof(buffer));
    KCHECK(request(a, 2, 0, OID_TEST_SLOW, buffer, sizeof(buffer)));
    kern_sleep(5);
    KCHECK(r.A->PendingCount == 1 && r.A->RequestPending == 1);
    host->Release(1);
    KCHECK(claim(b, 2) == WKN_SUCCESS);
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        mpCompleteRequest(r.A, WKN_SUCCESS);
        mpCompleteSend(r.A, WKN_SUCCESS);
        KeLowerIrql(old);
    }
    kern_sleep(20);
    for (i = 0; i < sizeof(buffer); ++i) if (buffer[i]) kern_fail("a released instance's request buffer written");
    KCHECK(sendFrame(b, 1, 2));
    kern_sleep(2);
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        while (mpCompleteSend(r.A, WKN_SUCCESS)) ;
        KeLowerIrql(old);
    }
    KCHECK(awaitDone(b, 1, 1000) && !a->Done[(ULONG_PTR)cookie(b, 1)]);
    host->Release(2);
    removeAdapter(&r, 0);
    noLeaks();
}

/* An adapter withdrawn while another of the same
 * address starts: Withdrawn of the old handle before Returned of the new,
 * and nothing of the old handle after Withdrawn. */
static void starterBody(void *x) { RIG *r = x; startAdapter(r); }
/* The new adapter's address read held in its miniport, and answered at a
 * point of the old adapter's withdrawal the seed chooses. */
static int addressHeld;
static NST pendSecondAddress(MPA *a, int set, ULONG oid, PVOID buffer, ULONG length, PULONG done)
{
    if (!set && oid == OID_PERMANENT && adapterCount >= 2 && a == adapters[1]) { addressHeld = 1; return WKN_PENDING; }
    if (!set && oid == OID_PERMANENT) { memcpy(buffer, a->Conf.Mac, 6); *done = 6; return WKN_SUCCESS; }
    if (!set && oid == OID_SPEED && length >= 4) { *(ULONG *)buffer = 100000; *done = 4; }
    return WKN_SUCCESS;
}
static void addressAnswer(void *x)
{
    unsigned k = kern_random(200), i;
    KIRQL old;
    (void)x;
    while (adapterCount < 2 || !adapters[1]->RequestPending) kern_sleep(1);
    for (i = 0; i < k; ++i) kern_point();
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    mpCompleteRequest(adapters[1], WKN_SUCCESS);
    KeLowerIrql(old);
}
static void sOrdering(void *x)
{
    RIG r1, r2;
    CLIENT *c = &clients[0];
    int a, b, d;
    unsigned i, w = 0, ret = 0;
    (void)x;
    defaults();
    conf.OnSend = pendSend;
    conf.OnRequest = pendSecondAddress;
    loadMiniport();
    startAdapter(&r1);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    for (i = 1; i <= 3; ++i) sendFrame(c, i, (unsigned char)i);
    kern_sleep(2);
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        while (mpCompleteSend(r1.A, WKN_SUCCESS)) ;
        KeLowerIrql(old);
    }
    b = kern_spawn(starterBody, &r2, "pnp-new");
    d = kern_spawn(addressAnswer, NULL, "device");
    while (!addressHeld) kern_sleep(1);
    a = kern_spawn(removerBody, &r1, "pnp-old");
    while (!kern_done(a) || !kern_done(b) || !kern_done(d)) kern_sleep(1);
    for (i = 0; i < 1000 && !c->Returned; ++i) kern_sleep(1);
    for (i = 0; i < eventCount; ++i) {
        if (events[i].Kind == EV_WITHDRAWN && !w) w = i + 1;
        if (events[i].Kind == EV_RETURNED && !ret) ret = i + 1;
    }
    if (!w || !ret || w > ret) kern_fail("Withdrawn (event %u) not before Returned (event %u)", w, ret);
    KCHECK(c->Returned == 1 && sendFrame(c, 10, 0x10));
    {
        KIRQL old;
        kern_sleep(2);
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        while (mpCompleteSend(r2.A, WKN_SUCCESS)) ;
        KeLowerIrql(old);
    }
    KCHECK(awaitDone(c, 10, 1000));
    host->Release(1);
    removeAdapter(&r2, 0);
    noLeaks();
}

/* Surprise removal then removal: one halt; a query to remove refused while
 * an instance holds the adapter and allowed once released; the hang check
 * leading to a reset. */
static NST pendThenSucceed(MPA *a, WKN_PACKET *p) { (void)p; return a->SendCalls == 1 ? WKN_RESOURCES : WKN_SUCCESS; }
static void sLifecycle(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    unsigned i;
    (void)x;
    defaults();
    conf.HangSeconds = 1;
    conf.OnHang = hungSometimes;
    conf.OnSend = pendThenSucceed;
    conf.SendPackets = sendPacketsVariant;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    KCHECK(!NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_QUERY_REMOVE_DEVICE)));
    /* A serialized send refused for resources waits for a completion or
     * resources; here the next send's completion restarts nothing, so
     * resources are reported. */
    KCHECK(sendFrame(c, 1, 1));
    kern_sleep(3);
    KCHECK(!c->Done[(ULONG_PTR)cookie(c, 1)]);
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        ((void (*)(PVOID))r.A->Block->SendResourcesHandler)(r.A->Handle);
        KeLowerIrql(old);
    }
    KCHECK(awaitDone(c, 1, 1000) && r.A->SendCalls == 2);
    for (i = 0; i < 5000 && r.A->Resets == 0; ++i) kern_sleep(1);
    KCHECK(r.A->Resets >= 1);
    host->Release(1);
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_QUERY_REMOVE_DEVICE)));
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_SURPRISE_REMOVAL)));
    KCHECK(r.A->Halts == 1 && kern_pdo_seen(r.Pdo, IRP_MN_SURPRISE_REMOVAL) == 1);
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_REMOVE_DEVICE)));
    KCHECK(r.A->Halts == 1);
    noLeaks();
}

/* The shape of rdc-usb-function-drivers' CDC-ECM test miniport, the host's
 * first client: serialized NDIS 5.0, its packet and request time-outs
 * ignored, every indication and send completion made from its own miniport
 * timer, which its bus side sets with NdisSetTimer at 0 ms; its halt cancels
 * that timer. */
static unsigned utFrames;
static void utTimer(PVOID s1, PVOID context, PVOID s2, PVOID s3)
{
    MPA *a = context;
    unsigned char h[14], la[50];
    (void)s1; (void)s2; (void)s3;
    enter(a, DISPATCH_LEVEL);
    ++a->TimerRuns;
    while (utFrames) {
        --utFrames;
        memset(h, 0xEE, sizeof(h));
        memset(la, (int)(0x80 + utFrames), sizeof(la));
        ((void (*)(PVOID, PVOID, PCHAR, PVOID, UINT, PVOID, UINT, UINT))a->Block->EthRxIndicateHandler)(
            a->Block->EthDB, NULL, (PCHAR)h, h, 14, la, 50, 50);
        ((void (*)(PVOID))a->Block->EthRxCompleteHandler)(a->Block->EthDB);
    }
    while (a->PendingCount) mpCompleteSend(a, WKN_SUCCESS);
    ((void (*)(PVOID, NST, PVOID, UINT))a->Block->StatusHandler)(a->Handle, WKN_MEDIA_CONNECT, NULL, 0);
    ((void (*)(PVOID))a->Block->StatusCompleteHandler)(a->Handle);
    leave(a);
}
static void utInit(MPA *a, PVOID config)
{
    (void)config;
    NdisMInitializeTimer(&a->Timer, a->Handle, (PVOID)utTimer, a);
}
static void utKick(MPA *a)
{
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    NdisSetTimer((WKN_NDIS_TIMER *)&a->Timer, 0);
    KeLowerIrql(old);
}
static void utBus(void *x)
{
    MPA *a = x;
    unsigned i;
    for (i = 0; i < 20 && !a->Stop; ++i) {
        if (i & 1) ++utFrames;
        utKick(a);
        kern_sleep(1);
    }
}
static void sUtnetShape(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    BOOLEAN cancelled;
    int bus;
    unsigned i;
    (void)x;
    defaults();
    conf.Attributes = 0x3;               /* packet and request time-outs ignored; serialized */
    conf.OnSend = pendSend;
    conf.OnInitialize = utInit;
    utFrames = 0;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    bus = kern_spawn(utBus, r.A, "bus");
    for (i = 1; i <= 8; ++i) { KCHECK(sendFrame(c, i, (unsigned char)i)); kern_sleep(1); }
    while (!kern_done(bus)) kern_sleep(1);
    kern_sleep(2);
    utKick(r.A);
    for (i = 1; i <= 8; ++i) KCHECK(awaitDone(c, i, 1000));
    for (i = 0; i < 1000 && c->Receives < 10; ++i) kern_sleep(1);
    KCHECK(c->Receives == 10 && c->Frames[0][14] >= 0x80 && c->Statuses >= 1);
    NdisMCancelTimer(&r.A->Timer, &cancelled);
    host->Release(1);
    removeAdapter(&r, 0);
    noLeaks();
}

/* Windows 95's nodes (question 266): none reported until the VMM loader
 * asks for them; then one child per ready adapter, WKNDIS\ADAPTER with
 * the permanent address as its instance, its relations' reference taken,
 * the adapter found by that address and claimed exactly by its number; a
 * stop and a start keep the same child; a child removed while still
 * reported is deleted with the adapter, one no longer reported at its own
 * removal; nothing left over. */
static int wideIs(ULONG_PTR info, const char *text, int list)
{
    const WCHAR *w = (const WCHAR *)info;
    size_t i, n = strlen(text);
    if (!w) return 0;
    for (i = 0; i < n; ++i) if (w[i] != (WCHAR)(unsigned char)text[i]) return 0;
    if (w[n]) return 0;
    if (list && w[n + 1]) return 0;
    ExFreePool((PVOID)info);
    return 1;
}

static PDEVICE_RELATIONS busRelations(PDEVICE_OBJECT fdo)
{
    ULONG_PTR info = 0;
    KCHECK(NT_SUCCESS(kern_irp_info(fdo, IRP_MJ_PNP, IRP_MN_QUERY_DEVICE_RELATIONS, BusRelations, &info)));
    return (PDEVICE_RELATIONS)info;
}

static PDEVICE_OBJECT onlyChild(PDEVICE_OBJECT fdo)
{
    PDEVICE_RELATIONS list = busRelations(fdo);
    PDEVICE_OBJECT child;
    KCHECK(list && list->Count == 1);
    child = list->Objects[0];
    KCHECK(kern_references(child) == 1);
    ObDereferenceObject(child);
    ExFreePool(list);
    return child;
}

static PDEVICE_OBJECT irqQueryPdo;
static void queryIrqs(void *pdo, unsigned *connected)
{
    KCHECK(pdo == irqQueryPdo && KeGetCurrentIrql() == PASSIVE_LEVEL);
    *connected = 1U << 10;
}

static void sWin95Nodes(void *x)
{
    RIG r, q;
    CLIENT *c = &clients[0];
    unsigned connected;
    PDEVICE_RELATIONS list;
    PDEVICE_OBJECT child;
    ULONG_PTR info = 0;
    unsigned number = 99;
    long devices;
    (void)x;
    defaults();
    loadMiniport();
    /* NT: no node asked for, none reported */
    startAdapter(&q);
    KCHECK(kern_pdo_invalidated(q.Pdo) == 0);
    KCHECK(busRelations(q.Fdo) == NULL);
    removeAdapter(&q, 0);
    WkNdisNodes();
    startAdapter(&r);
    KCHECK(kern_pdo_invalidated(r.Pdo) == 1);
    child = onlyChild(r.Fdo);
    KCHECK(child != r.Fdo && child != r.Pdo);
    KCHECK(NT_SUCCESS(kern_irp_info(child, IRP_MJ_PNP, IRP_MN_QUERY_ID, BusQueryDeviceID, &info)) && wideIs(info, "WKNDIS\\ADAPTER", 0));
    KCHECK(NT_SUCCESS(kern_irp_info(child, IRP_MJ_PNP, IRP_MN_QUERY_ID, BusQueryHardwareIDs, &info)) && wideIs(info, "WKNDIS\\ADAPTER", 1));
    KCHECK(NT_SUCCESS(kern_irp_info(child, IRP_MJ_PNP, IRP_MN_QUERY_ID, BusQueryInstanceID, &info)) && wideIs(info, "02004C4F4F50", 0));
    info = 0;
    KCHECK(kern_irp_info(child, IRP_MJ_PNP, IRP_MN_QUERY_ID, BusQueryCompatibleIDs, &info) == (NTSTATUS)0xC00000BB && !info);
    KCHECK(NT_SUCCESS(kern_irp_info(child, IRP_MJ_PNP, IRP_MN_QUERY_DEVICE_TEXT, DeviceTextDescription, &info)) && wideIs(info, "WINWDM network adapter", 0));
    KCHECK(NT_SUCCESS(kern_irp_info(child, IRP_MJ_PNP, IRP_MN_QUERY_DEVICE_RELATIONS, TargetDeviceRelation, &info)));
    list = (PDEVICE_RELATIONS)info;
    KCHECK(list && list->Count == 1 && list->Objects[0] == child && kern_references(child) == 1);
    ObDereferenceObject(child);
    ExFreePool(list);
    KCHECK(NT_SUCCESS(kern_pnp(child, IRP_MN_START_DEVICE)));
    KCHECK(NT_SUCCESS(kern_irp(child, IRP_MJ_POWER, IRP_MN_SET_POWER)));
    KCHECK(kern_irp(child, IRP_MJ_CREATE, 0) == STATUS_INVALID_DEVICE_REQUEST);
    KCHECK(kern_pdo_seen(r.Pdo, IRP_MN_START_DEVICE) == 1);   /* the child's IRPs reach no lower device */
    /* the translator's exact claim by the node's address */
    KCHECK(host->Size >= sizeof(WKN_HOST_INTERFACE) && host->Find);
    KCHECK(host->Find(conf.Mac, &number) == WKN_SUCCESS && number == 1);
    clientInit(c, 1);
    KCHECK(host->Claim(1, 1, number, 1, &c->C, &c->Handle) == WKN_SUCCESS && c->Handle);
    KCHECK(sendFrame(c, 1, 0x41) && awaitDone(c, 1, 1000));
    host->QueryIrqs(c->Handle, &connected);
    KCHECK(!connected);
    irqQueryPdo = r.Pdo;
    WkNdisSetIrqQuery(queryIrqs);
    host->QueryIrqs(c->Handle, &connected);
    KCHECK(connected == (1U << 10));
    /* a stop and a start: the same child */
    host->Release(1);
    host->QueryIrqs(c->Handle, &connected);
    KCHECK(!connected);
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_QUERY_STOP_DEVICE)));
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_STOP_DEVICE)));
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_START_DEVICE)));
    r.A = adapters[adapterCount - 1];
    KCHECK(onlyChild(r.Fdo) == child);
    /* removal as WINWDM.386 sends it: the child first, while still reported */
    devices = kern_outstanding(KM_DEVICE);
    KCHECK(NT_SUCCESS(kern_pnp(child, IRP_MN_REMOVE_DEVICE)));
    KCHECK(kern_outstanding(KM_DEVICE) == devices);
    removeAdapter(&r, 1);
    /* a second adapter: gone first, then its child removed */
    startAdapter(&q);
    child = onlyChild(q.Fdo);
    KCHECK(NT_SUCCESS(kern_pnp(q.Fdo, IRP_MN_SURPRISE_REMOVAL)));
    list = busRelations(q.Fdo);
    KCHECK(list && list->Count == 0);
    ExFreePool(list);
    devices = kern_outstanding(KM_DEVICE);
    KCHECK(NT_SUCCESS(kern_pnp(child, IRP_MN_REMOVE_DEVICE)));
    KCHECK(kern_outstanding(KM_DEVICE) < devices);
    KCHECK(NT_SUCCESS(kern_pnp(q.Fdo, IRP_MN_REMOVE_DEVICE)));
    KCHECK(q.A->Halts == 1);
    KCHECK(host->Find(conf.Mac, &number) == WKN_ADAPTER_NOT_FOUND);
    noLeaks();
}

/* The services of the usb-wdm-free and vendor Ethernet miniports beyond the
 * first measures': NdisGetCurrentSystemTime answers the system's time in
 * 100 nanosecond units, not zero, moving on by what a sleep gave up;
 * NdisGetSystemUpTime counts milliseconds by the tick; the interlocked
 * pair gives the new value; the list insert gives the former head; the
 * shutdown handler is accepted; NDIS events wait with and without a
 * time-out and are set by another processor; a work item runs its routine
 * once, with its context, on a processor of its own; the strings and
 * NdisQueryBufferSafe give what NdisQueryBuffer does. */
static T_NDIS_EVENT workDone;
static T_WORK_ITEM *workSeen;
static PVOID workContext;
static void workRoutine(T_WORK_ITEM *item, PVOID context)
{
    workSeen = item;
    workContext = context;
    NdisSetEvent(&workDone);
}

/* A routine that frees its item, as a miniport's does: the host must not
 * touch the item after the call (the test kernel makes freed memory
 * unreadable). */
static void workFreesItem(T_WORK_ITEM *item, PVOID context)
{
    workContext = context;
    NdisFreeMemory(item, sizeof(*item), 0);
    NdisSetEvent(&workDone);
}

static T_NDIS_EVENT lateEvent;
static void lateSetter(void *x)
{
    (void)x;
    kern_sleep(3);
    NdisSetEvent(&lateEvent);
}

static void sSystemTime(void *x)
{
    LARGE_INTEGER a, b;
    ULONG up0, up1;
    LONG v = 5;
    LIST_ENTRY head, one, two;
    WKN_SPIN_LOCK lock;
    T_NDIS_EVENT ev;
    T_WORK_ITEM item;
    UNICODE_STRING us, os;
    static const WCHAR text[] = { 'a', 'b', 'c', 0 };
    UCHAR bytes[8];
    PVOID pool, va = NULL;
    PMDL mdl;
    UINT len = 99;
    NST s;
    (void)x;
    defaults();
    loadMiniport();
    a.QuadPart = 0;
    NdisGetCurrentSystemTime(&a);
    KCHECK(a.QuadPart != 0);
    NdisGetSystemUpTime(&up0);
    NdisMSleep(50000);
    NdisGetCurrentSystemTime(&b);
    NdisGetSystemUpTime(&up1);
    KCHECK(b.QuadPart >= a.QuadPart + 50000 * 10);
    KCHECK(up1 - up0 >= 50 && up1 - up0 < 60);

    KCHECK(NdisInterlockedIncrement(&v) == 6 && v == 6);
    KCHECK(NdisInterlockedDecrement(&v) == 5 && v == 5);
    KCHECK(NdisInterlockedDecrement(&v) == 4 && NdisInterlockedDecrement(&v) == 3 && v == 3);

    NdisAllocateSpinLock(&lock);
    head.Flink = head.Blink = &head;
    KCHECK(NdisInterlockedInsertHeadList(&head, &one, &lock) == NULL);
    KCHECK(NdisInterlockedInsertHeadList(&head, &two, &lock) == &one);
    KCHECK(head.Flink == &two && two.Flink == &one && one.Flink == &head && head.Blink == &one);
    {
        /* from a device IRQL, an interrupt service routine's, where NdisAcquireSpinLock may not be */
        KIRQL old;
        LIST_ENTRY three;
        KeRaiseIrql(10, &old);
        KCHECK(NdisInterlockedInsertHeadList(&head, &three, &lock) == &two);
        KeLowerIrql(old);
        KCHECK(head.Flink == &three && three.Flink == &two);
    }
    KCHECK(kern_irql() == PASSIVE_LEVEL && kern_locks() == 0);
    NdisFreeSpinLock(&lock);

    NdisMRegisterAdapterShutdownHandler((PVOID)1, NULL, NULL);
    NdisMDeregisterAdapterShutdownHandler((PVOID)1);

    NdisInitializeEvent(&ev);
    KCHECK(!NdisWaitEvent(&ev, 5));
    NdisSetEvent(&ev);
    KCHECK(NdisWaitEvent(&ev, 5) && NdisWaitEvent(&ev, 0));
    NdisResetEvent(&ev);
    KCHECK(!NdisWaitEvent(&ev, 5));
    NdisInitializeEvent(&lateEvent);
    kern_spawn(lateSetter, NULL, "setter");
    KCHECK(NdisWaitEvent(&lateEvent, 0));

    NdisInitializeEvent(&workDone);
    item.Context = (PVOID)&item;
    item.Routine = workRoutine;
    KCHECK(NdisScheduleWorkItem(&item) == WKN_SUCCESS);
    KCHECK(NdisWaitEvent(&workDone, 1000));
    KCHECK(workSeen == &item && workContext == (PVOID)&item);

    NdisResetEvent(&workDone);
    {
        PVOID mem = NULL;
        PHYSICAL_ADDRESS hi;
        T_WORK_ITEM *heap;
        hi.QuadPart = -1;
        KCHECK(NdisAllocateMemory(&mem, sizeof(T_WORK_ITEM), 0, hi) == WKN_SUCCESS);
        heap = mem;
        heap->Context = (PVOID)text;
        heap->Routine = workFreesItem;
        KCHECK(NdisScheduleWorkItem(heap) == WKN_SUCCESS);
        KCHECK(NdisWaitEvent(&workDone, 1000));
        KCHECK(workContext == (PVOID)text);
    }

    NdisInitUnicodeString(&us, text);
    KCHECK(us.Length == 6 && us.MaximumLength == 8 && us.Buffer == text);
    NdisInitializeString(&os, (PUCHAR)"abc");
    KCHECK(os.Length == 6 && os.MaximumLength == 8 && os.Buffer[0] == 'a' && os.Buffer[2] == 'c' && os.Buffer[3] == 0);
    NdisFreeMemory(os.Buffer, os.MaximumLength, 0);
    NdisInitializeString(&os, (PUCHAR)"a\x80z");
    KCHECK(os.Length == 6 && os.Buffer[0] == 'a' && os.Buffer[1] == 0x20AC && os.Buffer[2] == 'z');
    NdisFreeMemory(os.Buffer, os.MaximumLength, 0);

    {
        unsigned legacy = kern_legacy_maps(), safe = kern_safe_maps();

        NdisAllocateBufferPool(&s, &pool, 1);
        NdisAllocateBuffer(&s, &mdl, pool, bytes, sizeof(bytes));
        KCHECK(s == WKN_SUCCESS);
        NdisQueryBufferSafe(mdl, &va, &len, 16);
        KCHECK(va == bytes && len == sizeof(bytes) && kern_safe_maps() == safe);
        mdl->MdlFlags = 0;
        va = NULL;
        NdisQueryBufferSafe(mdl, &va, &len, 16);
        KCHECK(va == bytes && len == sizeof(bytes) && kern_safe_maps() == ++safe);
        KCHECK(kern_map_priority() == 16 && kern_last_safe_mdl() == mdl && mdl->MdlFlags == 0);
        kern_fail_mapping(1);
        NdisQueryBufferSafe(mdl, &va, &len, 32);
        KCHECK(va == NULL && len == sizeof(bytes) && kern_safe_maps() == ++safe);
        KCHECK(kern_map_priority() == 32 && mdl->MdlFlags == 0);
        NdisQueryBufferSafe(mdl, NULL, &len, 64);
        KCHECK(len == sizeof(bytes) && kern_safe_maps() == safe && kern_legacy_maps() == legacy);
        kern_fail_mapping(0);
    }
    NdisFreeBuffer(mdl);
    NdisFreeBufferPool(pool);
    noLeaks();
}

/* ------------------------------------------------------------ the names of record 0030, section 3.4d */

/* A timer function that counts its runs and keeps the time of the last;
 * it runs as one of the miniport's handlers. stallOnce makes its next run
 * stall (inside set while it does), selfSets its next run set it again. */
typedef struct {
    MPA *A;
    WKN_MINIPORT_TIMER *Timer;
    volatile unsigned Runs;
    ULONGLONG Last;
    volatile int Inside, StallOnce, SelfSets, SelfCancels, Hold;
} TTIMER;

static void countTimer(PVOID s1, PVOID context, PVOID s2, PVOID s3)
{
    TTIMER *t = context;
    (void)s1; (void)s2; (void)s3;
    enter(t->A, DISPATCH_LEVEL);
    ++t->Runs;
    t->Last = kern_now();
    if (t->StallOnce) { t->StallOnce = 0; t->Inside = 1; kern_stall(10); t->Inside = 0; }
    if (t->Hold) { t->Inside = 1; while (t->Hold) kern_point(); t->Inside = 0; }
    if (t->SelfSets) { --t->SelfSets; NdisMSetTimer(t->Timer, 5); }
    if (t->SelfCancels) { BOOLEAN c; t->SelfCancels = 0; NdisMCancelTimer(t->Timer, &c); }
    leave(t->A);
}

/* The timer's DPC run by the test, at DISPATCH_LEVEL, as the kernel would
 * run it after an expiry. */
static void runTimerDpc(WKN_MINIPORT_TIMER *t)
{
    KIRQL old;
    PKDPC d = (PKDPC)&t->Dpc;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    d->DeferredRoutine(d, d->DeferredContext, NULL, NULL);
    KeLowerIrql(old);
}

#define MS 10000ULL                      /* the virtual clock's 100 ns units in a millisecond */

static void timerDpcBody(void *x) { runTimerDpc(x); }

static void timerOrders(RIG *r, WKN_MINIPORT_TIMER *mt, TTIMER *t, int bare)
{
    BOOLEAN c;
    ULONGLONG at;
    unsigned n;

    /* periodic: about every period, again after a set with another period */
    t->Runs = 0;
    NdisMSetPeriodicTimer(mt, 10);
    kern_sleep(105);
    KCHECK(t->Runs >= 9 && t->Runs <= 11);
    NdisMSetPeriodicTimer(mt, 30);
    t->Runs = 0;
    kern_sleep(95);
    KCHECK(t->Runs >= 2 && t->Runs <= 4);
    /* a set after a periodic one fires once */
    NdisMCancelTimer(mt, &c);
    kern_sleep(1);
    NdisMSetTimer(mt, 5);
    t->Runs = 0;
    kern_sleep(60);
    KCHECK(t->Runs == 1);
    /* the same without the cancel: the one-shot replaces the period */
    NdisMSetPeriodicTimer(mt, 10);
    kern_sleep(25);
    t->Runs = 0;
    NdisMSetTimer(mt, 5);
    kern_sleep(60);
    KCHECK(t->Runs >= 1 && t->Runs <= 2);   /* the one-shot, and at most a firing already queued */
    n = t->Runs;
    kern_sleep(60);
    KCHECK(t->Runs == n);
    /* a cancel of a periodic timer: none after */
    NdisMSetPeriodicTimer(mt, 10);
    kern_sleep(25);
    NdisMCancelTimer(mt, &c);
    KCHECK(c);
    kern_sleep(1);
    t->Runs = 0;
    kern_sleep(60);
    KCHECK(t->Runs == 0);
    /* the period's field holds at most 7FFFFFFFh */
    NdisMSetPeriodicTimer(mt, 0x80000001u);
    KCHECK(((ULONG_PTR)mt->NextTimer >> 1) == 0x7FFFFFFFu);
    KCHECK(((PKTIMER)&mt->Timer)->Due == kern_now() + 0x7FFFFFFFULL * MS);   /* the first deadline too */
    NdisMCancelTimer(mt, &c);
    KCHECK(c);

    /* The plain-name form accepts the miniport timer prefix as well.
     * Its FALSE result preserves this expiry but drops the period. */
    t->Runs = 0;
    NdisMSetPeriodicTimer(mt, 1000);
    kern_expire_timer((PKTIMER)&mt->Timer);
    NdisCancelTimer((WKN_NDIS_TIMER *)mt, &c);
    KCHECK(!c);
    runTimerDpc(mt);
    kern_sleep(20);
    KCHECK(t->Runs == 1 && mt->NextTimer == NULL);
    NdisMCancelTimer(mt, &c);
    KCHECK(!c);

    /* An expired one-shot still owes its callback when cancellation fails. */
    NdisMSetTimer(mt, 1000);
    kern_expire_timer((PKTIMER)&mt->Timer);
    NdisMCancelTimer(mt, &c);
    KCHECK(!c);                          /* expiry removed the kernel timer */
    t->Runs = 0;
    runTimerDpc(mt);
    kern_sleep(20);
    KCHECK(t->Runs == 1);

    /* an expiry, a newer set, then the stale DPC: nothing from it, the
     * newer deadline kept */
    NdisMSetTimer(mt, 1000);
    kern_expire_timer((PKTIMER)&mt->Timer);
    at = kern_now();
    NdisMSetTimer(mt, 50);
    t->Runs = 0;
    runTimerDpc(mt);
    kern_sleep(20);
    KCHECK(t->Runs == 0);
    kern_sleep(60);
    KCHECK(t->Runs == 1 && t->Last >= at + 50 * MS);

    /* an expiry, a newer set and its expiry before the stale DPC runs: one
     * firing, the newer DPC giving nothing; a second run of a DPC while a
     * one-shot timer is still signalled gives nothing either */
    NdisMSetTimer(mt, 1000);
    kern_expire_timer((PKTIMER)&mt->Timer);
    NdisMSetTimer(mt, 1000);
    kern_expire_timer((PKTIMER)&mt->Timer);
    t->Runs = 0;
    runTimerDpc(mt);
    runTimerDpc(mt);
    kern_sleep(20);
    KCHECK(t->Runs == 1);

    /* A periodic cancel while a callback is running never joins it.
     * If the timer has rearmed, TRUE also withdraws the queued firing.
     * If its DPC is still waiting to run the expiry, FALSE lets it run
     * once without rearming. */
    t->Runs = 0;
    if (!bare) {
        t->StallOnce = 1;
        NdisMSetPeriodicTimer(mt, 5);
        while (!t->Inside) kern_sleep(1);
        kern_sleep(6);                   /* past the next expiry, while the function stalls */
        KCHECK(t->Inside);
        NdisMCancelTimer(mt, &c);
        KCHECK(c);
        while (t->Inside) kern_sleep(1);
    } else {
        /* the virtual clock stands while a DPC waits for the mark, so the
         * expiries are the test's and the function holds by a flag */
        int d1, d2;
        unsigned i;
        t->Hold = 1;
        NdisMSetPeriodicTimer(mt, 1000);
        kern_expire_timer((PKTIMER)&mt->Timer);
        d1 = kern_spawn(timerDpcBody, mt, "dpc-first");
        while (!t->Inside) kern_point();          /* no sleep: the clock stands while a processor spins */
        kern_expire_timer((PKTIMER)&mt->Timer);   /* the next expiry, its DPC run while the first holds the mark */
        d2 = kern_spawn(timerDpcBody, mt, "dpc-second");
        for (i = 0; i < 2000; ++i) kern_point();
        NdisMCancelTimer(mt, &c);
        KCHECK(!c);
        t->Hold = 0;
        while (!kern_done(d1) || !kern_done(d2)) kern_sleep(1);
    }
    kern_sleep(40);
    KCHECK(t->Runs == (bare ? 2u : 1u));
    KCHECK(mt->NextTimer == NULL);

    /* a function that sets its own timer again, then cancels it */
    t->Runs = 0;
    t->SelfSets = 2;
    NdisMSetTimer(mt, 5);
    kern_sleep(40);
    KCHECK(t->Runs == 3);
    t->SelfCancels = 1;
    NdisMSetPeriodicTimer(mt, 5);
    kern_sleep(40);
    KCHECK(t->Runs == 4);
    (void)r;
}

static WKN_MINIPORT_TIMER periodicTimer, bareTimer;
static TTIMER periodicCount, bareCount;
static void sPeriodicTimer(void *x)
{
    RIG r;
    unsigned i, before;
    (void)x;
    defaults();
    loadMiniport();
    startAdapter(&r);
    periodicCount.A = r.A;
    periodicCount.Timer = &periodicTimer;
    NdisMInitializeTimer(&periodicTimer, r.A->Handle, (PVOID)countTimer, &periodicCount);
    timerOrders(&r, &periodicTimer, &periodicCount, 0);
    /* the same with a timer the host has no record for: the DPC runs it */
    for (i = 0; i < HOST_TIMERS_INLINE; ++i) NdisMInitializeTimer(&spareTimers[i], r.A->Handle, (PVOID)spareTimer, r.A);
    bareCount.A = r.A;
    bareCount.Timer = &bareTimer;
    kern_fail_pool_after(1);
    NdisMInitializeTimer(&bareTimer, r.A->Handle, (PVOID)countTimer, &bareCount);
    kern_fail_pool_after(0);
    KCHECK(kern_logged("no record for a miniport timer") >= 1);
    timerOrders(&r, &bareTimer, &bareCount, 1);
    /* none after the halt */
    NdisMSetPeriodicTimer(&periodicTimer, 5);
    NdisMSetPeriodicTimer(&bareTimer, 5);
    removeAdapter(&r, 0);
    before = periodicCount.Runs + bareCount.Runs;
    kern_sleep(50);
    KCHECK(periodicCount.Runs + bareCount.Runs == before);
}

/* Sets and cancels of a periodic timer from two processors, racing its
 * firings: still periodic after the last periodic set, nothing after the
 * last cancel but a firing already taken. */
static WKN_MINIPORT_TIMER raceTimer;
static TTIMER raceCount;
static void timerRacer(void *x)
{
    unsigned i;
    BOOLEAN c;
    for (i = 0; i < 40; ++i) {
        switch (kern_random(3)) {
        case 0: NdisMSetPeriodicTimer(&raceTimer, 1 + kern_random(4)); break;
        case 1: NdisMSetTimer(&raceTimer, kern_random(3)); break;
        default: NdisMCancelTimer(&raceTimer, &c); break;
        }
        kern_sleep(kern_random(3));
    }
    (void)x;
}
static void sPeriodicRace(void *x)
{
    RIG r;
    int t1, t2;
    BOOLEAN c;
    unsigned n;
    (void)x;
    defaults();
    loadMiniport();
    startAdapter(&r);
    raceCount.A = r.A;
    raceCount.Timer = &raceTimer;
    NdisMInitializeTimer(&raceTimer, r.A->Handle, (PVOID)countTimer, &raceCount);
    t1 = kern_spawn(timerRacer, NULL, "racer1");
    t2 = kern_spawn(timerRacer, NULL, "racer2");
    while (!kern_done(t1) || !kern_done(t2)) kern_sleep(1);
    NdisMSetPeriodicTimer(&raceTimer, 5);
    kern_sleep(2);
    n = raceCount.Runs;
    kern_sleep(52);
    KCHECK(raceCount.Runs >= n + 9);
    NdisMCancelTimer(&raceTimer, &c);
    kern_sleep(2);
    n = raceCount.Runs;
    kern_sleep(50);
    KCHECK(raceCount.Runs == n);
    removeAdapter(&r, 0);
    noLeaks();
}

/* Files: read whole at the open from the driver folder, in pieces; mapped
 * once at a time; the failures, and nothing left over. */
void NdisOpenFile(NST *s, PVOID *h, UINT *length, PUNICODE_STRING name, PHYSICAL_ADDRESS highest);
void NdisMapFile(NST *s, PVOID *buffer, PVOID h);
void NdisUnmapFile(PVOID h);
void NdisCloseFile(PVOID h);
#define T_FILE_NOT_FOUND 0xC001001BUL
#define T_ERROR_READING 0xC001001CUL
#define T_ALREADY_MAPPED 0xC001001DUL

static NST openFile(const WCHAR *name, PVOID *h, UINT *length, LONGLONG highest)
{
    UNICODE_STRING n;
    PHYSICAL_ADDRESS hi;
    NST s;
    RtlInitUnicodeString(&n, name);
    hi.QuadPart = highest;
    *h = (PVOID)1;
    *length = 99;
    NdisOpenFile(&s, h, length, &n, hi);
    KCHECK(kern_files_open() == 0);
    if (s != WKN_SUCCESS) KCHECK(*h == NULL && *length == 0);
    return s;
}

static void sFiles(void *x)
{
    static unsigned char data[5000];
    static const WCHAR fw[] = { 'f', 'w', '\\', 'a', '.', 'b', 'i', 'n', 0 };
    static const WCHAR empty[] = { 'e', '.', 'b', 'i', 'n', 0 };
    static const WCHAR missing[] = { 'n', 'o', '.', 'b', 'i', 'n', 0 };
    static const WCHAR bad[] = { 'b', 'a', 'd', 0 };
    static const WCHAR shortf[] = { 's', 'h', 'o', 'r', 't', 0 };
    PVOID h, b, b2;
    UINT n;
    NST s;
    unsigned i;
    (void)x;
    defaults();
    loadMiniport();
    for (i = 0; i < sizeof(data); ++i) data[i] = (unsigned char)(i * 7);
    kern_file_set("\\SystemRoot\\System32\\Drivers\\fw\\a.bin", data, sizeof(data), sizeof(data), 0);
    kern_file_set("\\SystemRoot\\System32\\Drivers\\e.bin", data, 0, 0, 0);
    kern_file_set("\\SystemRoot\\System32\\Drivers\\bad", data, 64, 64, 1);
    kern_file_set("\\SystemRoot\\System32\\Drivers\\short", data, 100, 200, 0);
    kern_file_set("fw\\a.bin", data, 1, 1, 0);    /* not where the host looks */
    kern_file_chunk(1000);

    KCHECK(openFile(fw, &h, &n, -1) == WKN_SUCCESS && h && n == sizeof(data));
    NdisMapFile(&s, &b, h);
    KCHECK(s == WKN_SUCCESS && b && !memcmp(b, data, sizeof(data)));
    NdisMapFile(&s, &b2, h);
    KCHECK(s == T_ALREADY_MAPPED && b2 == NULL);
    NdisUnmapFile(h);
    NdisMapFile(&s, &b2, h);
    KCHECK(s == WKN_SUCCESS && b2 == b);
    NdisUnmapFile(h);
    NdisCloseFile(h);

    KCHECK(openFile(empty, &h, &n, -1) == WKN_SUCCESS && h && n == 0);
    NdisMapFile(&s, &b, h);
    KCHECK(s == WKN_SUCCESS && b);
    NdisUnmapFile(h);
    NdisCloseFile(h);

    KCHECK(openFile(missing, &h, &n, -1) == T_FILE_NOT_FOUND);
    KCHECK(openFile(bad, &h, &n, -1) == T_ERROR_READING);
    KCHECK(openFile(shortf, &h, &n, -1) == T_ERROR_READING);
    KCHECK(openFile(fw, &h, &n, 0x1000) == WKN_RESOURCES);     /* the copy lies above the address given */
    kern_fail_pool_after(1);                                    /* the path */
    KCHECK(openFile(fw, &h, &n, -1) == WKN_RESOURCES);
    kern_fail_pool_after(2);                                    /* the copy */
    KCHECK(openFile(fw, &h, &n, -1) == WKN_RESOURCES);
    kern_fail_pool_after(0);
    kern_file_chunk(0);
    noLeaks();
}

/* A subkey opened, read, a subkey of it opened and read after its parent
 * is closed; one that is not there not made. */
void NdisOpenConfigurationKeyByName(NST *s, PVOID h, PUNICODE_STRING name, PVOID *subkey);
static void subkeyInit(MPA *a, PVOID config)
{
    NST s;
    PVOID h, sub, deep;
    UNICODE_STRING k;
    CPARAM *p;
    (void)a;
    NdisOpenConfiguration(&s, &h, config);
    KCHECK(s == WKN_SUCCESS);
    RtlInitUnicodeString(&k, L"Sub");
    NdisOpenConfigurationKeyByName(&s, h, &k, &sub);
    KCHECK(s == WKN_SUCCESS && sub);
    RtlInitUnicodeString(&k, L"Val");
    NdisReadConfiguration(&s, (PVOID *)&p, sub, &k, 0);
    KCHECK(s == WKN_SUCCESS && p->Data.Integer == 7);
    NdisReadConfiguration(&s, (PVOID *)&p, h, &k, 0);
    KCHECK(s != WKN_SUCCESS);            /* a value of the subkey is not the key's */
    RtlInitUnicodeString(&k, L"Deep");
    NdisOpenConfigurationKeyByName(&s, sub, &k, &deep);
    KCHECK(s == WKN_SUCCESS && deep);
    NdisCloseConfiguration(sub);
    RtlInitUnicodeString(&k, L"V2");
    NdisReadConfiguration(&s, (PVOID *)&p, deep, &k, 0);
    KCHECK(s == WKN_SUCCESS && p->Data.Integer == 9);
    NdisCloseConfiguration(deep);
    RtlInitUnicodeString(&k, L"Absent");
    sub = (PVOID)1;
    NdisOpenConfigurationKeyByName(&s, h, &k, &sub);
    KCHECK(s == WKN_FAILURE && sub == NULL);
    NdisCloseConfiguration(h);
}
static void sSubkey(void *x)
{
    RIG r;
    ULONG seven = 7, nine = 9;
    (void)x;
    defaults();
    conf.OnInitialize = subkeyInit;
    loadMiniport();
    r.Pdo = kern_make_pdo();
    kern_reg_subkey(r.Pdo, "Sub");
    kern_reg_subkey(r.Pdo, "Sub\\Deep");
    kern_reg_set(r.Pdo, "Sub\\Val", REG_DWORD, &seven, sizeof(ULONG));
    kern_reg_set(r.Pdo, "Sub\\Deep\\V2", REG_DWORD, &nine, sizeof(ULONG));
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, r.Pdo)));
    r.Fdo = r.Pdo->AttachedDevice;
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_START_DEVICE)));
    r.A = adapters[adapterCount - 1];
    removeAdapter(&r, 0);
    noLeaks();
}

/* A control device: its IRPs to the miniport's routines but Plug and Play
 * and power; an empty entry refused; its link; the failures; the anchor's
 * and the adapters' IRPs still theirs. */
NST NdisMRegisterDevice(PVOID wrapper, PUNICODE_STRING name, PUNICODE_STRING link, PDRIVER_DISPATCH *major,
    PDEVICE_OBJECT *device, PVOID *handle);
NST NdisMDeregisterDevice(PVOID handle);
static unsigned ctlCreates, ctlControls;
static NTSTATUS ctlDone(PIRP irp, NTSTATUS s) { irp->IoStatus.Status = s; IofCompleteRequest(irp, 0); return s; }
static NTSTATUS ctlCreate(PDEVICE_OBJECT d, PIRP irp) { (void)d; ++ctlCreates; return ctlDone(irp, STATUS_SUCCESS); }
static NTSTATUS ctlControl(PDEVICE_OBJECT d, PIRP irp) { (void)d; ++ctlControls; return ctlDone(irp, STATUS_SUCCESS); }
static NTSTATUS ctlNever(PDEVICE_OBJECT d, PIRP irp) { (void)d; (void)irp; kern_fail("a Plug and Play or power IRP given to a control device's table"); }

static NST regDevice(PVOID w, const WCHAR *name, const WCHAR *link, PDEVICE_OBJECT *d, PVOID *h)
{
    static PDRIVER_DISPATCH table[IRP_MJ_MAXIMUM_FUNCTION + 1];
    UNICODE_STRING n, l;
    memset(table, 0, sizeof(table));
    table[IRP_MJ_CREATE] = ctlCreate;
    table[IRP_MJ_DEVICE_CONTROL] = ctlControl;
    table[IRP_MJ_PNP] = ctlNever;
    table[IRP_MJ_POWER] = ctlNever;
    RtlInitUnicodeString(&n, name);
    RtlInitUnicodeString(&l, link);
    *d = (PDEVICE_OBJECT)1;
    *h = (PVOID)1;
    return NdisMRegisterDevice(w, &n, link ? &l : NULL, table, d, h);
}

static void sControlDevice(void *x)
{
    PVOID early, h;
    PDEVICE_OBJECT d;
    RIG r;
    NST s;
    (void)x;
    defaults();
    NdisInitializeWrapper(&early, kern_make_driver(), NULL, NULL);
    KCHECK(regDevice(early, L"\\Device\\Early", L"\\DosDevices\\Early", &d, &h) == WKN_NOT_SUPPORTED);
    KCHECK(!d && !h && !kern_named("\\Device\\Early") && !kern_link("\\DosDevices\\Early"));
    NdisTerminateWrapper(early, NULL);
    KCHECK(regDevice((PVOID)1, L"\\Device\\Early", NULL, &d, &h) == WKN_NOT_SUPPORTED && !d && !h);
    loadMiniport();

    KCHECK(regDevice(wrapper, L"\\Device\\Ctl0", L"\\DosDevices\\Ctl0", &d, &h) == WKN_SUCCESS);
    KCHECK(d == kern_named("\\Device\\Ctl0") && h == d && !(d->Flags & DO_DEVICE_INITIALIZING));
    KCHECK(kern_link("\\DosDevices\\Ctl0") && !strcmp(kern_link("\\DosDevices\\Ctl0"), "\\Device\\Ctl0"));
    KCHECK(kern_irp(d, IRP_MJ_CREATE, 0) == STATUS_SUCCESS && ctlCreates == 1);
    KCHECK(kern_irp(d, IRP_MJ_DEVICE_CONTROL, 0) == STATUS_SUCCESS && ctlControls == 1);
    KCHECK(kern_irp(d, IRP_MJ_CLOSE, 0) == STATUS_INVALID_DEVICE_REQUEST);
    KCHECK(kern_irp(d, IRP_MJ_PNP, IRP_MN_QUERY_CAPABILITIES) == (NTSTATUS)0xC00000BB);   /* completed as it came */
    KCHECK(kern_irp(d, IRP_MJ_POWER, IRP_MN_QUERY_POWER) == STATUS_SUCCESS);
    /* the anchor's and an adapter's IRPs stay theirs */
    KCHECK(kern_irp(kern_named("\\Device\\WkNdis"), IRP_MJ_CREATE, 0) == STATUS_SUCCESS && ctlCreates == 1);
    startAdapter(&r);
    removeAdapter(&r, 0);
    {
        UNICODE_STRING link;
        RtlInitUnicodeString(&link, L"\\DosDevices\\Ctl0");
        KCHECK(IoDeleteSymbolicLink(&link) == STATUS_SUCCESS);
        KCHECK(NdisMDeregisterDevice(h) == WKN_FAILURE && kern_named("\\Device\\Ctl0") == d);
        kern_link_set("\\DosDevices\\Ctl0", "\\Device\\Ctl0");
    }
    KCHECK(NdisMDeregisterDevice(h) == WKN_SUCCESS);
    KCHECK(!kern_named("\\Device\\Ctl0") && !kern_link("\\DosDevices\\Ctl0"));
    KCHECK(NdisMDeregisterDevice(NULL) == WKN_FAILURE);

    /* a device that cannot be made */
    kern_fail_device();
    s = regDevice(wrapper, L"\\Device\\Ctl1", L"\\DosDevices\\Ctl1", &d, &h);
    KCHECK(s != WKN_SUCCESS && d == NULL && h == NULL && !kern_link("\\DosDevices\\Ctl1"));
    /* a link already there: the device goes, the link stays as it was */
    kern_link_set("\\DosDevices\\Taken", "\\Device\\Other");
    s = regDevice(wrapper, L"\\Device\\Ctl2", L"\\DosDevices\\Taken", &d, &h);
    KCHECK(s != WKN_SUCCESS && d == NULL && h == NULL && !kern_named("\\Device\\Ctl2"));
    KCHECK(!strcmp(kern_link("\\DosDevices\\Taken"), "\\Device\\Other"));
    /* the same name twice; and no link at all */
    KCHECK(regDevice(wrapper, L"\\Device\\Ctl3", NULL, &d, &h) == WKN_SUCCESS);
    {
        PDEVICE_OBJECT d2;
        PVOID h2;
        KCHECK(regDevice(wrapper, L"\\Device\\Ctl3", NULL, &d2, &h2) != WKN_SUCCESS && d2 == NULL && h2 == NULL);
    }
    KCHECK(NdisMDeregisterDevice(h) == WKN_SUCCESS);
    noLeaks();
}

/* The rest: the buffer unchained at the back, the PCI slot, the interrupt
 * synchronization, the physical mapping, the unload handler and a removal
 * on the miniport's word. */
void NdisUnchainBufferAtBack(WKN_PACKET *p, PMDL *b);
ULONG NdisReadPciSlotInformation(PVOID h, ULONG slot, ULONG offset, PVOID buffer, ULONG length);
ULONG NdisWritePciSlotInformation(PVOID h, ULONG slot, ULONG offset, PVOID buffer, ULONG length);
BOOLEAN NdisMSynchronizeWithInterrupt(PVOID interrupt, PVOID function, PVOID context);
void NdisMCompleteBufferPhysicalMapping(PVOID h, PMDL b, ULONG reg);
void NdisMRegisterUnloadHandler(PVOID wrapper, PVOID handler);
NST NdisMRemoveMiniport(PVOID h);
static PVOID syncSeen;
static BOOLEAN syncFunction(PVOID context) { syncSeen = context; return TRUE; }
static void unloadNever(PDRIVER_OBJECT d) { (void)d; kern_fail("the unload handler was called"); }

static void sOtherNames(void *x)
{
    PVOID pool, bpool;
    WKN_PACKET *p;
    PMDL b[3], got;
    UCHAR bytes[3][8], cfg[4] = { 1, 2, 3, 4 };
    NST s;
    unsigned i;
    RIG r;
    (void)x;
    defaults();
    loadMiniport();
    NdisAllocatePacketPool(&s, &pool, 1, 8);
    NdisAllocatePacket(&s, &p, pool);
    NdisAllocateBufferPool(&s, &bpool, 3);
    for (i = 0; i < 3; ++i) NdisAllocateBuffer(&s, &b[i], bpool, bytes[i], sizeof(bytes[i]));
    got = (PMDL)1;
    NdisUnchainBufferAtBack(p, &got);
    KCHECK(got == NULL);                 /* an empty chain */
    b[0]->Next = b[1];
    b[1]->Next = b[2];
    b[2]->Next = NULL;
    p->Private.Head = b[0];
    p->Private.Tail = b[2];
    p->Private.ValidCounts = TRUE;
    NdisUnchainBufferAtBack(p, &got);
    KCHECK(got == b[2] && !got->Next && p->Private.Tail == b[1] && !b[1]->Next && p->Private.Head == b[0]);
    KCHECK(!p->Private.ValidCounts);
    NdisUnchainBufferAtBack(p, &got);
    KCHECK(got == b[1] && p->Private.Tail == b[0] && !b[0]->Next);
    NdisUnchainBufferAtBack(p, &got);
    KCHECK(got == b[0] && !p->Private.Head && !p->Private.Tail);
    for (i = 0; i < 3; ++i) NdisFreeBuffer(b[i]);
    NdisFreeBufferPool(bpool);
    NdisFreePacket(p);
    NdisFreePacketPool(pool);

    startAdapter(&r);
    KCHECK(NdisReadPciSlotInformation(r.A->Handle, 0, 0, cfg, sizeof(cfg)) == 0);
    KCHECK(NdisWritePciSlotInformation(r.A->Handle, 0, 0, cfg, sizeof(cfg)) == 0);
    KCHECK(!NdisMSynchronizeWithInterrupt(NULL, (PVOID)syncFunction, cfg) && !syncSeen);
    NdisMCompleteBufferPhysicalMapping(r.A->Handle, NULL, 0);
    NdisMRegisterUnloadHandler(wrapper, (PVOID)unloadNever);
    KCHECK(NdisMRemoveMiniport(r.A->Handle) == WKN_FAILURE && kern_logged("NdisMRemoveMiniport refused") == 1);
    removeAdapter(&r, 0);
    noLeaks();
}

/* NDIS 5.1 (record 0030, section 3.4e): NdisGetVersion answers 5.1; a 5.1
 * miniport is told the power profile after its initialization and before
 * the address read, and, its attributes saying it handles one, of a
 * surprise removal once, at PASSIVE_LEVEL, before the host waits for the
 * sends it holds (which only the event makes it fail), never beside its
 * send handler, which another processor is giving sends to, and before its
 * halt; its cancel and shutdown handlers are never called. */
static NST slowPendSend(MPA *a, WKN_PACKET *p)
{
    int k;
    (void)a; (void)p;
    for (k = 0; k < 10; ++k) kern_point();
    return WKN_PENDING;
}
static void sNdis51(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    int i, n = 0;
    (void)x;
    defaults();
    KCHECK(NdisGetVersion() == 0x00050001U);
    conf.Ndis51 = 1;
    conf.Attributes = 0x80;              /* NDIS_ATTRIBUTE_SURPRISE_REMOVE_OK */
    conf.OnSend = slowPendSend;
    loadMiniport();
    startAdapter(&r);
    KCHECK(r.A->EventCount == 1 && r.A->Events[0] == 5 && r.A->RequestsAtEvent[0] == 0);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    for (i = 1; i <= 8; ++i) n += sendFrame(c, (unsigned)i, (unsigned char)i);
    KCHECK(n == 8);
    for (i = 0; i < 1000 && !r.A->PendingCount; ++i) kern_sleep(1);
    KCHECK(r.A->PendingCount >= 1);
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_SURPRISE_REMOVAL)));
    KCHECK(r.A->EventCount == 2 && r.A->Events[1] == 2 && r.A->HaltsAtEvent[1] == 0 && r.A->Halts == 1);
    for (i = 1; i <= 8; ++i) KCHECK(c->Done[(ULONG_PTR)cookie(c, (unsigned)i)] == 1);
    KCHECK(c->Withdrawn);
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_REMOVE_DEVICE)));
    KCHECK(r.A->EventCount == 2 && r.A->Halts == 1);
    host->Release(1);
    noLeaks();
}

/* A 5.1 miniport whose attributes do not say it handles a surprise removal
 * is not told of one: halted alone, as NDIS 5.1 does. */
static void sNdis51NoSurprise(void *x)
{
    RIG r;
    (void)x;
    defaults();
    conf.Ndis51 = 1;
    loadMiniport();
    startAdapter(&r);
    removeAdapter(&r, 1);
    KCHECK(r.A->EventCount == 1 && r.A->Events[0] == 5);
    noLeaks();
}

/* NDIS 5.1 without a surprise: a stop and a start tell the profile again
 * and nothing of a removal; an orderly removal is a halt alone. A 5.0
 * miniport whose structure is 5.1's length, its 5.1 handlers set, is never
 * given one of them. */
static void sNdis51Orderly(void *x)
{
    RIG r;
    MPA *first;
    (void)x;
    defaults();
    conf.Ndis51 = (int)(ULONG_PTR)x == 0;
    conf.Junk51 = !conf.Ndis51;
    conf.Attributes = 0x80;              /* NDIS_ATTRIBUTE_SURPRISE_REMOVE_OK */
    loadMiniport();
    startAdapter(&r);
    first = r.A;
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_QUERY_STOP_DEVICE)));
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_STOP_DEVICE)));
    KCHECK(first->Halts == 1);
    if (!NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_START_DEVICE))) kern_fail("the start after a stop failed");
    r.A = adapters[1];
    removeAdapter(&r, 0);
    if (conf.Ndis51) {
        KCHECK(first->EventCount == 1 && first->Events[0] == 5);
        KCHECK(r.A->EventCount == 1 && r.A->Events[0] == 5);
    } else {
        KCHECK(first->EventCount == 0 && r.A->EventCount == 0);
        /* and its surprise removal gives it nothing either */
        startAdapter(&r);
        removeAdapter(&r, 1);
        KCHECK(r.A->EventCount == 0);
    }
    noLeaks();
}
static void sNdis51Orderly50(void *x) { (void)x; sNdis51Orderly((void *)1); }
static void sNdis51Orderly51(void *x) { (void)x; sNdis51Orderly((void *)0); }

/* Design record 0006, section 13: NdisMaxLevel, the maximum reported level, read
 * at DllInitialize from the key the host gives the library. It can only
 * lower the implemented 5.1 for both reporting and registration;
 * a value that is no NDIS level, is above what is implemented or is not a
 * REG_DWORD is ignored and logged, IgnoreLevels ignores it, and every call
 * starts from what is implemented. */
NTSTATUS NTAPI DllInitialize(PUNICODE_STRING path);
VOID NTAPI WkNdisSetBootLevels(ULONG cap, ULONG ignore);
unsigned WkNdisReported(void);
unsigned WkNdisAccepted(void);
static void sBootLevels(void *x)
{
    static const char hostPath[] = "System\\CurrentControlSet\\Services\\WinWdm";
    UNICODE_STRING path, inaccessible;
    ULONG stale = 0x500;
    (void)x;
    defaults();
    RtlInitUnicodeString(&path, L"System\\CurrentControlSet\\Services\\WinWdm");
    RtlInitUnicodeString(&inaccessible, L"System\\CurrentControlSet\\Services\\Unavailable");
    kern_host_key(hostPath);
    kern_host_set("NdisMaxLevel", REG_DWORD, &stale, sizeof(stale));

    WkNdisSetBootLevels(0x500, 0);
    KCHECK(DllInitialize(&inaccessible) == STATUS_SUCCESS);
    KCHECK(NdisGetVersion() == 0x00050000U && WkNdisAccepted() == 0x500);
    KCHECK(kern_logged("cannot open NdisMaxLevel key") == 0);
    WkNdisSetBootLevels(0, 0);
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS);
    KCHECK(NdisGetVersion() == 0x00050001U && WkNdisAccepted() == 0x501);
    WkNdisSetBootLevels(0x500, 1);
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS);
    KCHECK(NdisGetVersion() == 0x00050001U && WkNdisAccepted() == 0x501);
    KCHECK(kern_logged("ignored (IgnoreLevels)") == 1);
    /* Later starts without a handoff still take the ordinary registry path. */
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS && WkNdisAccepted() == 0x500);
    kern_host_key(NULL);
}

static void sMaxLevel(void *x)
{
    static const char hostPath[] = "\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WDMHOST";
    static const WCHAR hostPathW[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WDMHOST";
    static const WCHAR otherPathW[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Other";
    UNICODE_STRING path, other;
    ULONG v;
    CHARS c;
    PVOID w;
    (void)x;
    defaults();
    RtlInitUnicodeString(&path, hostPathW);
    RtlInitUnicodeString(&other, otherPathW);
    kern_host_key(hostPath);
    /* No value: what is implemented, and nothing said. */
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS && WkNdisReported() == WKN_NDIS_IMPLEMENTED && WKN_NDIS_IMPLEMENTED == 0x501 &&
          WkNdisAccepted() == WKN_NDIS_ACCEPTED);
    KCHECK(kern_logged("NdisMaxLevel") == 0);
    KCHECK(WkNdisAccepted() == 0x501 && NdisGetVersion() == 0x00050001U);
    /* Record 0043: a cap of 5.0 lowers both report and registration. */
    v = 0x500;
    kern_host_set("NdisMaxLevel", REG_DWORD, &v, sizeof(v));
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS && WkNdisReported() == 0x500 && WkNdisAccepted() == 0x500 &&
          NdisGetVersion() == 0x00050000U && kern_logged("maximum reported NDIS level 5.0") == 1);
    /* A cap of 5.1 leaves the implemented level unchanged. */
    v = 0x501;
    kern_host_set("NdisMaxLevel", REG_DWORD, &v, sizeof(v));
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS && WkNdisReported() == 0x501 && WkNdisAccepted() == 0x501 &&
          NdisGetVersion() == 0x00050001U && kern_logged("maximum reported NDIS level") == 1);
    {
        static const ULONG caps[] = { 0x614, 0x601, 0x600 };
        static const UINT versions[] = { 0x60014, 0x60001, 0x60000 };
        UNICODE_STRING keyword;
        CPARAM *parameter;
        PVOID config;
        NST status;
        unsigned i;
        RtlInitUnicodeString(&keyword, L"nDISvERSION");
        for (i = 0; i < sizeof(caps) / sizeof(caps[0]); ++i) {
            kern_host_set("NdisMaxLevel", REG_DWORD, &caps[i], sizeof(caps[i]));
            /* NDIS 5 miniports stay at 5.1; the layer is told the level
             * (record 0117, section 4). */
            KCHECK(DllInitialize(&path) == STATUS_SUCCESS && NdisGetVersion() == 0x00050001U &&
                WkNdisAccepted() == 0x501 && WkNdisRouteA2()->Version() == caps[i]);
            KCHECK(WkNdisRouteA2()->OpenDriverKey(&path, &config) == WKN_SUCCESS);
            NdisReadConfiguration(&status, (PVOID *)&parameter, config, &keyword, 1);
            KCHECK(status == WKN_SUCCESS && parameter && parameter->Type == 1 &&
                parameter->Data.Integer == versions[i]);
            NdisCloseConfiguration(config);
        }
        KCHECK(DllInitialize(NULL) == STATUS_SUCCESS && NdisGetVersion() == 0x50001 &&
            WkNdisRouteA2()->Version() == 0);
    }
    /* Not an NDIS level: ignored, logged (4.0 and 3.0 are no cap: nothing is below 5.0). */
    v = 0x400;
    kern_host_set("NdisMaxLevel", REG_DWORD, &v, sizeof(v));
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS && WkNdisReported() == 0x501 && kern_logged("is not a supported NDIS level") == 1);
    v = 0;
    kern_host_set("NdisMaxLevel", REG_DWORD, &v, sizeof(v));
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS && WkNdisReported() == 0x501 && kern_logged("is not a supported NDIS level") == 2);
    v = 0x110;                         /* a WDM level is not an NDIS one */
    kern_host_set("NdisMaxLevel", REG_DWORD, &v, sizeof(v));
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS && WkNdisReported() == 0x501 && kern_logged("is not a supported NDIS level") == 3);
    /* Another type: ignored, logged. */
    kern_host_set("NdisMaxLevel", REG_SZ, "5.0", 4);
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS && WkNdisReported() == 0x501 && kern_logged("not a REG_DWORD") == 1);
    /* IgnoreLevels = 1 ignores it with the host's other level settings, and says so. */
    v = 0x400;
    kern_host_set("NdisMaxLevel", REG_DWORD, &v, sizeof(v));
    v = 1;
    kern_host_set("IgnoreLevels", REG_DWORD, &v, sizeof(v));
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS && WkNdisReported() == 0x501 && kern_logged("ignored (IgnoreLevels)") == 1);
    KCHECK(kern_logged("is not a supported NDIS level") == 3);
    v = 0;                             /* IgnoreLevels not 1: not ignored */
    kern_host_set("IgnoreLevels", REG_DWORD, &v, sizeof(v));
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS && kern_logged("is not a supported NDIS level") == 4);
    /* A key that is not there, a path of nothing: what is implemented, no key left open. */
    KCHECK(DllInitialize(&other) == STATUS_SUCCESS && WkNdisReported() == 0x501);
    KCHECK(DllInitialize(NULL) == STATUS_SUCCESS && WkNdisReported() == 0x501);
    KCHECK(kern_logged("cannot open NdisMaxLevel key (c0000034)") == 1);
    /* A registration still takes what it took, under a cap setting that is no level. */
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS);
    driver = kern_make_driver();
    NdisInitializeWrapper(&w, driver, NULL, NULL);
    mpCharacteristics(&c);
    KCHECK(NdisMRegisterMiniport(w, &c, 0x60) == WKN_SUCCESS);
    /* Registration takes the reported 5.1 characteristics: with no
     * cap, and with a cap of 5.1; a cap of 5.0 refuses them as a bad version, and the same
     * miniport registered as 5.0 is taken; IgnoreLevels = 1 ignores the cap. */
    kern_host_key(hostPath);             /* the key again, with no setting in it */
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS && WkNdisAccepted() == 0x501);
    conf.Ndis51 = 1;
    driver = kern_make_driver();
    NdisInitializeWrapper(&w, driver, NULL, NULL);
    mpCharacteristics(&c);
    KCHECK(NdisMRegisterMiniport(w, &c, 0x7C) == WKN_SUCCESS);
    conf.Ndis51 = 0;
    v = 0; kern_host_set("IgnoreLevels", REG_DWORD, &v, sizeof(v));
    v = 0x501; kern_host_set("NdisMaxLevel", REG_DWORD, &v, sizeof(v));
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS && WkNdisAccepted() == 0x501);
    conf.Ndis51 = 1;
    driver = kern_make_driver();
    NdisInitializeWrapper(&w, driver, NULL, NULL);
    mpCharacteristics(&c);
    KCHECK(NdisMRegisterMiniport(w, &c, 0x7C) == WKN_SUCCESS);
    v = 0x500; kern_host_set("NdisMaxLevel", REG_DWORD, &v, sizeof(v));
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS && WkNdisAccepted() == 0x500);
    driver = kern_make_driver();
    NdisInitializeWrapper(&w, driver, NULL, NULL);
    mpCharacteristics(&c);
    KCHECK(NdisMRegisterMiniport(w, &c, 0x7C) == WKN_BAD_VERSION);
    conf.Ndis51 = 0;
    mpCharacteristics(&c);
    KCHECK(NdisMRegisterMiniport(w, &c, 0x60) == WKN_SUCCESS);
    v = 1; kern_host_set("IgnoreLevels", REG_DWORD, &v, sizeof(v));
    KCHECK(DllInitialize(&path) == STATUS_SUCCESS && WkNdisAccepted() == 0x501);
    conf.Ndis51 = 1;
    driver = kern_make_driver();
    NdisInitializeWrapper(&w, driver, NULL, NULL);
    mpCharacteristics(&c);
    KCHECK(NdisMRegisterMiniport(w, &c, 0x7C) == WKN_SUCCESS);
    kern_host_key(NULL);
    if (kern_outstanding(KM_KEY) != 0) kern_fail("%ld registry keys left open", kern_outstanding(KM_KEY));
}


/* Record 0043: looking up each new name also checks the runtime export
 * surface rather than keeping a second list of declarations in this test. */
PVOID NdisGetRoutineAddress(PUNICODE_STRING name);
static PVOID name51(const char *text)
{
    WCHAR buffer[96];
    UNICODE_STRING name;
    unsigned i;
    PVOID fn;
    for (i = 0; text[i]; ++i) { KCHECK(i < 95); buffer[i] = (WCHAR)(UCHAR)text[i]; }
    buffer[i] = 0; RtlInitUnicodeString(&name, buffer);
    fn = NdisGetRoutineAddress(&name); KCHECK(fn != NULL); return fn;
}
#define CALL51(ret, name, types, args) (((ret (*) types)name51(#name)) args)
static void s51Strings(void *x)
{
    ANSI_STRING a, b, out;
    UNICODE_STRING u, v, upper;
    WCHAR wide[16], up[16];
    char bytes[16];
    struct { ULONG Type, Digits; UCHAR Address[20]; } atm;
    NST status;
    (void)x; defaults(); loadMiniport();
    CALL51(void, NdisInitAnsiString, (PANSI_STRING, PCSZ), (&a, "a\x80z"));
    KCHECK(a.Length == 3 && a.MaximumLength == 4);
    u.Buffer = wide; u.Length = 0; u.MaximumLength = sizeof(wide);
    KCHECK(CALL51(NST, NdisAnsiStringToUnicodeString, (PUNICODE_STRING, PANSI_STRING), (&u, &a)) == 0);
    KCHECK(u.Length == 6 && wide[1] == 0x20AC);
    out.Buffer = bytes; out.Length = 0; out.MaximumLength = sizeof(bytes);
    KCHECK(CALL51(NST, NdisUnicodeStringToAnsiString, (PANSI_STRING, PUNICODE_STRING), (&out, &u)) == 0);
    KCHECK(out.Length == 3 && !memcmp(bytes, a.Buffer, 3));
    out.MaximumLength = 1;
    KCHECK(CALL51(NST, NdisUnicodeStringToAnsiString, (PANSI_STRING, PUNICODE_STRING), (&out, &u)) != 0);
    u.MaximumLength = 2;
    KCHECK(CALL51(NST, NdisAnsiStringToUnicodeString, (PUNICODE_STRING, PANSI_STRING), (&u, &a)) != 0);
    RtlInitUnicodeString(&u, L"abc"); RtlInitUnicodeString(&v, L"ABC");
    upper.Buffer = up; upper.MaximumLength = sizeof(up); upper.Length = 0;
    KCHECK(CALL51(NST, NdisUpcaseUnicodeString, (PUNICODE_STRING, PUNICODE_STRING), (&upper, &u)) == 0);
    KCHECK(upper.Length == 6 && up[0] == 'A' && up[2] == 'C');
    KCHECK(CALL51(LONG, NdisCompareUnicodeString, (PUNICODE_STRING, PUNICODE_STRING, BOOLEAN), (&u, &v, TRUE)) == 0);
    KCHECK(CALL51(LONG, NdisCompareUnicodeString, (PUNICODE_STRING, PUNICODE_STRING, BOOLEAN), (&u, &v, FALSE)) > 0);
    KCHECK(CALL51(BOOLEAN, NdisEqualString, (PUNICODE_STRING, PUNICODE_STRING, BOOLEAN), (&u, &v, TRUE)));
    KCHECK(!CALL51(BOOLEAN, NdisEqualString, (PUNICODE_STRING, PUNICODE_STRING, BOOLEAN), (&u, &v, FALSE)));
    RtlInitAnsiString(&a, "Abc"); RtlInitAnsiString(&b, "abc");
    KCHECK(CALL51(LONG, NdisCompareAnsiString, (PANSI_STRING, PANSI_STRING, BOOLEAN), (&a, &b, TRUE)) == 0);
    KCHECK(CALL51(LONG, NdisCompareAnsiString, (PANSI_STRING, PANSI_STRING, BOOLEAN), (&a, &b, FALSE)) < 0);
    b.Length = 2;
    KCHECK(CALL51(LONG, NdisCompareAnsiString, (PANSI_STRING, PANSI_STRING, BOOLEAN), (&a, &b, TRUE)) > 0);
    RtlInitUnicodeString(&u, L"+123.456");
    CALL51(void, NdisConvertStringToAtmAddress, (NST *, PUNICODE_STRING, PVOID), (&status, &u, &atm));
    KCHECK(status == WKN_SUCCESS && atm.Type == 1 && atm.Digits == 6 && !memcmp(atm.Address, "123456", 6));
    RtlInitUnicodeString(&u, L"00112233445566778899.AaBbCcDdEeFf00112233");
    CALL51(void, NdisConvertStringToAtmAddress, (NST *, PUNICODE_STRING, PVOID), (&status, &u, &atm));
    KCHECK(status == WKN_SUCCESS && atm.Type == 0 && atm.Digits == 20 && atm.Address[10] == 0xAA && atm.Address[19] == 0x33);
    RtlInitUnicodeString(&u, L"+1x");
    CALL51(void, NdisConvertStringToAtmAddress, (NST *, PUNICODE_STRING, PVOID), (&status, &u, &atm));
    KCHECK(status != WKN_SUCCESS); noLeaks();
}
static void s51Lists(void *x)
{
    LIST_ENTRY h, a, b;
    struct SINGLE51 { struct SINGLE51 *Next; } sh = { NULL }, sa, sb;
    WKN_SPIN_LOCK lock;
    KSPIN_LOCK largeLock;
    LARGE_INTEGER value, add, previous;
    ULONG n = 9;
    (void)x; defaults(); loadMiniport(); NdisAllocateSpinLock(&lock); KeInitializeSpinLock(&largeLock);
    h.Flink = h.Blink = &h;
    KCHECK(CALL51(PLIST_ENTRY, NdisInterlockedInsertTailList, (PLIST_ENTRY, PLIST_ENTRY, WKN_SPIN_LOCK *), (&h, &a, &lock)) == NULL);
    KCHECK(CALL51(PLIST_ENTRY, NdisInterlockedInsertTailList, (PLIST_ENTRY, PLIST_ENTRY, WKN_SPIN_LOCK *), (&h, &b, &lock)) == &a);
    KCHECK(h.Flink == &a && h.Blink == &b && a.Flink == &b && b.Blink == &a);
    KCHECK(CALL51(PLIST_ENTRY, NdisInterlockedRemoveHeadList, (PLIST_ENTRY, WKN_SPIN_LOCK *), (&h, &lock)) == &a);
    KCHECK(CALL51(PLIST_ENTRY, NdisInterlockedRemoveHeadList, (PLIST_ENTRY, WKN_SPIN_LOCK *), (&h, &lock)) == &b);
    KCHECK(CALL51(PLIST_ENTRY, NdisInterlockedRemoveHeadList, (PLIST_ENTRY, WKN_SPIN_LOCK *), (&h, &lock)) == NULL);
    KCHECK(CALL51(PVOID, NdisInterlockedPopEntryList, (PVOID, WKN_SPIN_LOCK *), (&sh, &lock)) == NULL);
    KCHECK(CALL51(PVOID, NdisInterlockedPushEntryList, (PVOID, PVOID, WKN_SPIN_LOCK *), (&sh, &sa, &lock)) == NULL);
    KCHECK(CALL51(PVOID, NdisInterlockedPushEntryList, (PVOID, PVOID, WKN_SPIN_LOCK *), (&sh, &sb, &lock)) == &sa);
    KCHECK(CALL51(PVOID, NdisInterlockedPopEntryList, (PVOID, WKN_SPIN_LOCK *), (&sh, &lock)) == &sb);
    KCHECK(CALL51(PVOID, NdisInterlockedPopEntryList, (PVOID, WKN_SPIN_LOCK *), (&sh, &lock)) == &sa);
    CALL51(void, NdisInterlockedAddUlong, (PULONG, ULONG, WKN_SPIN_LOCK *), (&n, 4, &lock)); KCHECK(n == 13);
    value.QuadPart = 0xFFFFFFFFLL; add.QuadPart = 3;
    previous = CALL51(LARGE_INTEGER, NdisInterlockedAddLargeInterger, (PLARGE_INTEGER, LARGE_INTEGER, PKSPIN_LOCK), (&value, add, &largeLock));
    KCHECK(previous.QuadPart == 0xFFFFFFFFLL && value.QuadPart == 0x100000002LL); noLeaks();
}
/* Interrupts use the same simulated processor, so interrupting a holder
 * without masking interrupts would try to acquire its own lock and fail. */
typedef struct SINGLE_INTERLOCK51 { struct SINGLE_INTERLOCK51 *Next; } SINGLE_INTERLOCK51;
typedef struct {
    WKN_SPIN_LOCK Lock;
    KSPIN_LOCK LargeLock;
    SINGLE_INTERLOCK51 Head, Nodes[2];
    PVOID Result[2];
    LARGE_INTEGER Value, Add, Previous[2];
    ULONG Number;
    unsigned Operation, Calls;
} INTERLOCK51;
static void interlocked51Call(void *arg)
{
    INTERLOCK51 *t = arg;
    unsigned n = t->Calls++;
    KCHECK(n < 2);
    switch (t->Operation) {
    case 0:
        t->Result[n] = CALL51(PVOID, NdisInterlockedPushEntryList, (PVOID, PVOID, WKN_SPIN_LOCK *), (&t->Head, &t->Nodes[n], &t->Lock));
        break;
    case 1:
        t->Result[n] = CALL51(PVOID, NdisInterlockedPopEntryList, (PVOID, WKN_SPIN_LOCK *), (&t->Head, &t->Lock));
        break;
    case 2:
        CALL51(void, NdisInterlockedAddUlong, (PULONG, ULONG, WKN_SPIN_LOCK *), (&t->Number, 4, &t->Lock));
        break;
    case 3:
        t->Previous[n] = CALL51(LARGE_INTEGER, NdisInterlockedAddLargeInterger, (PLARGE_INTEGER, LARGE_INTEGER, PKSPIN_LOCK), (&t->Value, t->Add, &t->LargeLock));
        break;
    }
}
static void interlocked51Isr(void *arg)
{
    KCHECK(kern_irql() == 10 && kern_locks() == 0 && kern_interrupts_enabled());
    interlocked51Call(arg);
}
static unsigned cancelCount;
static unsigned char cancelTags[8];
static int cancelComplete;

static PVOID cancelId(WKN_PACKET *p)
{
    return CALL51(PVOID, NdisGetPacketCancelId, (WKN_PACKET *), (p));
}

static void cancelCall(PVOID binding, PVOID id)
{
    CALL51(void, NdisCancelSendPackets, (PVOID, PVOID), (binding, id));
}

static void cancelMiniport(PVOID context, PVOID id)
{
    MPA *a = context;
    WKN_PACKET *p;
    unsigned i;
    ULONG length;
    enter(a, DISPATCH_LEVEL);
    for (i = 0; i < a->PendingCount && cancelId(a->Pending[i]) != id; ++i) ;
    KCHECK(id && i < a->PendingCount && cancelCount < sizeof(cancelTags));
    p = a->Pending[i];
    cancelTags[cancelCount++] = packetData(p, &length)[0];
    if (cancelComplete) {
        for (; i + 1 < a->PendingCount; ++i) a->Pending[i] = a->Pending[i + 1];
        --a->PendingCount;
        ((void (*)(PVOID, WKN_PACKET *, NST))a->Block->SendCompleteHandler)(a->Handle, p, WKN_REQUEST_ABORTED);
        kern_point();
    }
    leave(a);
}

static NST cancelPendingSend(MPA *a, WKN_PACKET *p)
{
    (void)a; (void)p;
    return WKN_PENDING;
}

static void queueBound(CLIENT *c, unsigned n, void *binding)
{
    unsigned char frame[60];
    WKN_PIECE piece = { frame, sizeof(frame) };
    memset(frame, n, sizeof(frame));
    KCHECK(host->SendBound(c->Handle, &piece, 1, cookie(c, n), binding) == WKN_PENDING);
}

static void awaitSends(MPA *a, unsigned n)
{
    unsigned i;
    for (i = 0; a->SendCalls < n && i < 100; ++i) kern_sleep(1);
    KCHECK(a->SendCalls == n);
    kern_quiesce();
}

static void s51CancelBinding(void *x)
{
    RIG r, other;
    CLIENT a, b, next;
    void *stale, *id;
    unsigned char openA, openB;
    unsigned w, withdrawn = 0, returned = 0;
    (void)x;
    defaults();
    conf.Ndis51 = 1;
    conf.Attributes = DESERIALIZE;
    conf.OnSend = cancelPendingSend;
    conf.OnCancel = cancelMiniport;
    cancelComplete = 1;
    loadMiniport();
    startAdapter(&r);
    startAdapter(&other);
    KCHECK(claim(&a, 1) == WKN_SUCCESS && claim(&b, 2) == WKN_SUCCESS);
    KCHECK(WKN_HAS_BOUND_SENDS(host));
    queueBound(&a, 1, &openA);
    queueBound(&a, 2, &openB);
    queueBound(&a, 3, &openA);
    awaitSends(r.A, 3);
    KCHECK(r.A->PendingCount == 3);
    id = cancelId(r.A->Pending[1]);
    KCHECK(id && id != cancelId(r.A->Pending[0]) && id != cancelId(r.A->Pending[2]));
    cancelCall(b.Handle, id);
    cancelCall(a.Handle, &openA);
    cancelCall(a.Handle, NULL);
    kern_quiesce();
    KCHECK(!cancelCount);
    host->CancelBinding(a.Handle, &openA);
    KCHECK(awaitDone(&a, 1, 100) && awaitDone(&a, 3, 100));
    KCHECK(a.Status[(ULONG_PTR)cookie(&a, 1)] == WKN_REQUEST_ABORTED &&
        a.Status[(ULONG_PTR)cookie(&a, 3)] == WKN_REQUEST_ABORTED);
    KCHECK(cancelCount == 2 && r.A->PendingCount == 1 && cancelId(r.A->Pending[0]) == id);
    cancelCall(a.Handle, id);
    KCHECK(awaitDone(&a, 2, 100) && a.Status[(ULONG_PTR)cookie(&a, 2)] == WKN_REQUEST_ABORTED);
    KCHECK(cancelCount == 3 && cancelTags[2] == 2);

    /* Release waits for notification, even if the miniport keeps the
     * copy. Its later completion cannot reach a new claim. */
    cancelComplete = 0;
    queueBound(&a, 4, &openA);
    awaitSends(r.A, 4);
    stale = a.Handle;
    id = cancelId(r.A->Pending[0]);
    KCHECK(host->ReleaseWithSendStatus(a.Id) == WKN_REQUEST_ABORTED);
    KCHECK(cancelCount == 4 && cancelTags[3] == 4 && r.A->PendingCount == 1);
    KCHECK(claim(&next, 1) == WKN_SUCCESS);
    cancelCall(stale, id);
    cancelCall(next.Handle, id);
    kern_quiesce();
    KCHECK(cancelCount == 4);
    KCHECK(mpCompleteSend(r.A, WKN_SUCCESS));
    kern_quiesce();
    KCHECK(!a.Done[(ULONG_PTR)cookie(&a, 4)] && !next.Done[(ULONG_PTR)cookie(&next, 4)]);
    /* An elevated release can queue the cancel, but cannot wait. */
    queueBound(&next, 5, &openA);
    awaitSends(r.A, 5);
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        KCHECK(host->ReleaseWithSendStatus(next.Id) == WKN_FAILURE);
        KeLowerIrql(old);
    }
    kern_quiesce();
    KCHECK(cancelCount == 5 && cancelTags[4] == 5);
    KCHECK(mpCompleteSend(r.A, WKN_SUCCESS));

    queueBound(&b, 6, &openB);
    awaitSends(other.A, 1);
    id = cancelId(other.A->Pending[0]);
    cancelCall(b.Handle, id);
    cancelCall(b.Handle, id);
    kern_quiesce();
    KCHECK(cancelCount == 6 && cancelTags[5] == 6);
    KCHECK(mpCompleteSend(other.A, WKN_SUCCESS));
    KCHECK(awaitDone(&b, 6, 100));
    cancelComplete = 1;
    queueBound(&b, 7, &openB);
    awaitSends(other.A, 2);
    removeAdapter(&other, 0);
    /* Both adapters have one address, and r is free (a and next released
     * it): Withdrawn, then r given back to b by address (question 208) by
     * the loop, so b's Returned may come before or after the removal
     * returns. Withdrawn alone is no reading: the Returned clears it. */
    for (w = 0; w < 1000 && !b.Returned; ++w) kern_sleep(1);
    for (w = 0; w < eventCount; ++w) {
        if (events[w].Client != b.Id) continue;
        if (events[w].Kind == EV_WITHDRAWN && !withdrawn) withdrawn = w + 1;
        if (events[w].Kind == EV_RETURNED && !returned) returned = w + 1;
    }
    if (!withdrawn || !returned || withdrawn > returned) kern_fail("b's Withdrawn (event %u) not before its Returned (event %u)", withdrawn, returned);
    KCHECK(cancelCount == 7 && cancelTags[6] == 7 && b.Returned == 1 && !b.Withdrawn);
    KCHECK(b.Done[(ULONG_PTR)cookie(&b, 7)] &&
        b.Status[(ULONG_PTR)cookie(&b, 7)] == WKN_REQUEST_ABORTED);
    host->Release(b.Id);
    removeAdapter(&r, 0);
    noLeaks();
}

static NST cancelReset(MPA *a, PBOOLEAN addressing)
{
    (void)a; (void)addressing;
    KCHECK(cancelCount == 1 && cancelTags[0] == 1);
    return WKN_PENDING;
}

static void s51CancelReset(void *x)
{
    RIG r;
    CLIENT c;
    unsigned i;
    (void)x;
    defaults();
    conf.Ndis51 = 1;
    conf.OnCancel = cancelMiniport;
    conf.OnSend = cancelPendingSend;
    conf.OnReset = cancelReset;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(&c, 1) == WKN_SUCCESS);
    KCHECK(sendFrame(&c, 1, 1));
    awaitSends(r.A, 1);
    KCHECK(host->Reset(c.Handle) == WKN_PENDING);
    for (i = 0; !r.A->ResetPending && i < 100; ++i) kern_sleep(1);
    KCHECK(r.A->ResetPending);
    KCHECK(sendFrame(&c, 2, 2));
    kern_quiesce();
    KCHECK(r.A->SendCalls == 1);
    KCHECK(!c.Done[(ULONG_PTR)cookie(&c, 1)]);
    KCHECK(mpCompleteReset(r.A, WKN_FAILURE));
    KCHECK(awaitDone(&c, 1, 100) && c.Status[(ULONG_PTR)cookie(&c, 1)] == WKN_REQUEST_ABORTED);
    awaitSends(r.A, 2);
    KCHECK(c.Resets == 1 && c.ResetStatus == WKN_FAILURE);
    KCHECK(mpCompleteSend(r.A, WKN_SUCCESS) && mpCompleteSend(r.A, WKN_SUCCESS));
    KCHECK(awaitDone(&c, 2, 100) && c.Status[(ULONG_PTR)cookie(&c, 2)] == WKN_SUCCESS);
    KCHECK(cancelCount == 1);
    host->Release(c.Id);
    removeAdapter(&r, 0);
    noLeaks();
}

static CLIENT *resourceClient;
static unsigned char resourceOpen;

static NST cancelOnResources(MPA *a, WKN_PACKET *p)
{
    ULONG length;
    unsigned tag = packetData(p, &length)[0];
    (void)a;
    if (tag == 1) host->CancelBinding(resourceClient->Handle, &resourceOpen);
    return tag == 1 || tag == 2 ? WKN_RESOURCES : WKN_SUCCESS;
}

static void s51CancelResources(void *x)
{
    RIG r;
    CLIENT c;
    unsigned char otherOpen;
    (void)x;
    defaults();
    conf.Ndis51 = 1;
    conf.Attributes = DESERIALIZE;
    conf.OnCancel = cancelMiniport;
    conf.OnSend = cancelOnResources;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(&c, 1) == WKN_SUCCESS);
    resourceClient = &c;
    queueBound(&c, 1, &resourceOpen);
    queueBound(&c, 2, &otherOpen);
    queueBound(&c, 3, &otherOpen);
    KCHECK(awaitDone(&c, 1, 100) && c.Status[(ULONG_PTR)cookie(&c, 1)] == WKN_REQUEST_ABORTED);
    KCHECK(awaitDone(&c, 2, 100) && c.Status[(ULONG_PTR)cookie(&c, 2)] == WKN_RESOURCES);
    KCHECK(awaitDone(&c, 3, 100) && c.Status[(ULONG_PTR)cookie(&c, 3)] == WKN_SUCCESS);
    KCHECK(!cancelCount && r.A->SendCalls == 3);
    host->Release(c.Id);
    removeAdapter(&r, 0);
    noLeaks();
}

static NST cancelUnsupportedSend(MPA *a, WKN_PACKET *p)
{
    ULONG length;
    unsigned tag = packetData(p, &length)[0];
    if (tag == 1) return cancelOnResources(a, p);
    if (tag == 3 && a->SendCalls == 3) return WKN_RESOURCES;
    return WKN_PENDING;
}

static void s51CancelQueued(void *x)
{
    RIG r;
    CLIENT c;
    unsigned char otherOpen;
    (void)x;
    defaults();
    conf.Ndis51 = 1;
    conf.OnCancel = cancelMiniport;
    conf.OnSend = cancelOnResources;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(&c, 1) == WKN_SUCCESS);
    resourceClient = &c;
    queueBound(&c, 1, &resourceOpen);
    KCHECK(awaitDone(&c, 1, 100) && c.Status[(ULONG_PTR)cookie(&c, 1)] == WKN_REQUEST_ABORTED);
    queueBound(&c, 2, &resourceOpen);
    queueBound(&c, 3, &otherOpen);
    queueBound(&c, 4, &resourceOpen);
    kern_quiesce();
    KCHECK(r.A->SendCalls == 1);
    host->CancelBinding(c.Handle, &resourceOpen);
    KCHECK(awaitDone(&c, 2, 100) && awaitDone(&c, 4, 100));
    KCHECK(c.Status[(ULONG_PTR)cookie(&c, 2)] == WKN_REQUEST_ABORTED &&
        c.Status[(ULONG_PTR)cookie(&c, 4)] == WKN_REQUEST_ABORTED);
    KCHECK(!cancelCount && r.A->SendCalls == 1);
    queueBound(&c, 5, &otherOpen);
    ((void (*)(PVOID))r.A->Block->SendResourcesHandler)(r.A->Handle);
    KCHECK(awaitDone(&c, 3, 100) && awaitDone(&c, 5, 100));
    KCHECK(r.A->SendCalls == 3 && r.A->Sent[1][0] == 3 && r.A->Sent[2][0] == 5);
    host->Release(c.Id);
    removeAdapter(&r, 0);
    noLeaks();
}

static void cancelUnsupported(int ndis51)
{
    RIG r;
    CLIENT c, next;
    defaults();
    conf.Ndis51 = ndis51;
    conf.Junk51 = !ndis51;
    conf.OnSend = cancelUnsupportedSend;
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(&c, 1) == WKN_SUCCESS);
    resourceClient = &c;
    queueBound(&c, 1, &resourceOpen);
    KCHECK(awaitDone(&c, 1, 100) && c.Status[(ULONG_PTR)cookie(&c, 1)] == WKN_REQUEST_ABORTED);
    resourcesBody(r.A);

    KCHECK(sendFrame(&c, 2, 2));
    awaitSends(r.A, 2);
    KCHECK(!cancelId(r.A->Pending[0]));
    KCHECK(host->Reset(c.Handle) == WKN_PENDING);
    KCHECK(awaitDone(&c, 2, 100) && c.Status[(ULONG_PTR)cookie(&c, 2)] == WKN_REQUEST_ABORTED);
    KCHECK(mpCompleteSend(r.A, WKN_SUCCESS));
    queueBound(&c, 3, &resourceOpen);
    awaitSends(r.A, 3);
    queueBound(&c, 4, &resourceOpen);
    host->CancelBinding(c.Handle, &resourceOpen);
    KCHECK(awaitDone(&c, 4, 100) && c.Status[(ULONG_PTR)cookie(&c, 4)] == WKN_REQUEST_ABORTED);
    queueBound(&c, 5, &resourceOpen);
    KCHECK(host->ReleaseWithSendStatus(c.Id) == WKN_FAILURE);
    KCHECK(claim(&next, 1) == WKN_SUCCESS);
    KCHECK(sendFrame(&next, 6, 6));
    resourcesBody(r.A);
    awaitSends(r.A, 4);
    KCHECK(r.A->Sent[3][0] == 6);
    KCHECK(mpCompleteSend(r.A, WKN_SUCCESS));
    KCHECK(awaitDone(&next, 6, 100));
    host->Release(next.Id);
    removeAdapter(&r, 0);
    noLeaks();
}

static void s51CancelNull(void *x) { (void)x; cancelUnsupported(1); }
static void s51CancelVersion(void *x) { (void)x; cancelUnsupported(0); }

static void s51Interlocked(void *x)
{
    INTERLOCK51 t;
    unsigned op, mode;
    (void)x; defaults(); loadMiniport();
    for (op = 0; op < 4; ++op) for (mode = 0; mode < 3; ++mode) {
        KIRQL old = 0;
        ULONG flags = 0;
        memset(&t, 0, sizeof(t)); t.Operation = op;
        NdisAllocateSpinLock(&t.Lock); KeInitializeSpinLock(&t.LargeLock);
        t.Lock.OldIrql = 17;
        t.Value.QuadPart = 0xFFFFFFFFLL; t.Add.QuadPart = 3;
        if (op == 1) { t.Head.Next = &t.Nodes[0]; t.Nodes[0].Next = &t.Nodes[1]; }
        if (mode == 0) KeRaiseIrql(10, &old);
        if (mode == 1) kern_interrupt_on_lock(op == 3 ? &t.LargeLock : (PKSPIN_LOCK)&t.Lock.SpinLock, interlocked51Isr, &t);
        if (mode == 2) flags = WknTestSaveFlags();
        interlocked51Call(&t);
        KCHECK(kern_irql() == (mode == 0 ? 10 : PASSIVE_LEVEL));
        KCHECK(kern_locks() == 0 && t.Lock.OldIrql == 17);
        KCHECK(kern_interrupts_enabled() == (mode != 2));
        KCHECK(t.Calls == (mode == 1 ? 2u : 1u));
        if (op == 0) {
            KCHECK(t.Result[0] == NULL);
            KCHECK(t.Head.Next == &t.Nodes[t.Calls - 1]);
            if (mode == 1) KCHECK(t.Result[1] == &t.Nodes[0] && t.Nodes[1].Next == &t.Nodes[0]);
        } else if (op == 1) {
            KCHECK(t.Result[0] == &t.Nodes[0]);
            if (mode == 1) KCHECK(t.Result[1] == &t.Nodes[1] && !t.Head.Next);
            else KCHECK(t.Head.Next == &t.Nodes[1]);
        } else if (op == 2) KCHECK(t.Number == 4 * t.Calls);
        else {
            KCHECK(t.Previous[0].QuadPart == 0xFFFFFFFFLL && t.Value.QuadPart == 0xFFFFFFFFLL + 3 * t.Calls);
            if (mode == 1) KCHECK(t.Previous[1].QuadPart == 0x100000002LL);
        }
        if (mode == 0) KeLowerIrql(old);
        if (mode == 2) WknTestRestoreFlags(flags);
    }
    noLeaks();
}
static UCHAR rw51[16 + 32 * 16];
static volatile unsigned readers51, writer51, sawReaders51;
static void reader51(void *x)
{
    struct { USHORT State; KIRQL Old; } a, b;
    unsigned i;
    (void)x;
    CALL51(void, NdisAcquireReadWriteLock, (PVOID, BOOLEAN, PVOID), (rw51, FALSE, &a));
    CALL51(void, NdisAcquireReadWriteLock, (PVOID, BOOLEAN, PVOID), (rw51, FALSE, &b));
    ++readers51;
    for (i = 0; i < 20; ++i) { KCHECK(!writer51); if (readers51 > 1) sawReaders51 = 1; kern_point(); }
    --readers51;
    CALL51(void, NdisReleaseReadWriteLock, (PVOID, PVOID), (rw51, &b));
    CALL51(void, NdisReleaseReadWriteLock, (PVOID, PVOID), (rw51, &a));
    KCHECK(kern_irql() == PASSIVE_LEVEL);
}
static void writerBody51(void *x)
{
    struct { USHORT State; KIRQL Old; } a;
    unsigned i;
    (void)x;
    CALL51(void, NdisAcquireReadWriteLock, (PVOID, BOOLEAN, PVOID), (rw51, TRUE, &a));
    writer51 = 1;
    for (i = 0; i < 20; ++i) { KCHECK(!readers51); kern_point(); }
    writer51 = 0;
    CALL51(void, NdisReleaseReadWriteLock, (PVOID, PVOID), (rw51, &a));
}
static void s51ReadWrite(void *x)
{
    struct { USHORT State; KIRQL Old; } state;
    int a, b, c;
    (void)x; defaults(); loadMiniport();
    CALL51(void, NdisInitializeReadWriteLock, (PVOID), (rw51));
    CALL51(void, NdisDprAcquireReadWriteLock, (PVOID, BOOLEAN, PVOID), (rw51, TRUE, &state));
    KCHECK(kern_irql() == DISPATCH_LEVEL);
    CALL51(void, NdisDprReleaseReadWriteLock, (PVOID, PVOID), (rw51, &state));
    KCHECK(kern_irql() == PASSIVE_LEVEL);
    a = kern_spawn(reader51, NULL, "reader-a"); b = kern_spawn(reader51, NULL, "reader-b");
    c = kern_spawn(writerBody51, NULL, "writer");
    while (!kern_done(a) || !kern_done(b) || !kern_done(c)) kern_sleep(1);
    KCHECK(!readers51 && !writer51); noLeaks();
}
static unsigned blockInit51;
static void initBlock51(PUCHAR b, SIZE_T bytes) { KCHECK(bytes == 32); memset(b, 0xA7, bytes); ++blockInit51; }
static void s51Blocks(void *x)
{
    PVOID pool; PUCHAR a, b, c;
    (void)x; defaults(); loadMiniport();
    KCHECK(CALL51(PVOID, NdisCreateBlockPool, (USHORT, USHORT, ULONG, PVOID), (1, 0, 0, NULL)) == NULL);
    KCHECK(CALL51(PVOID, NdisCreateBlockPool, (USHORT, USHORT, ULONG, PVOID), (32, 31, 0, NULL)) == NULL);
    pool = CALL51(PVOID, NdisCreateBlockPool, (USHORT, USHORT, ULONG, PVOID), (32, 3, 7, (PVOID)initBlock51)); KCHECK(pool);
    a = CALL51(PUCHAR, NdisAllocateFromBlockPool, (PVOID), (pool));
    b = CALL51(PUCHAR, NdisAllocateFromBlockPool, (PVOID), (pool));
    KCHECK(a && b && a != b && a[0] == 0xA7 && blockInit51 == 2);
    CALL51(void, NdisFreeToBlockPool, (PUCHAR), (a));
    KCHECK(CALL51(PUCHAR, NdisAllocateFromBlockPool, (PVOID), (pool)) == a && blockInit51 == 2);
    CALL51(void, NdisFreeToBlockPool, (PUCHAR), (a));
    CALL51(void, NdisDestroyBlockPool, (PVOID), (pool));
    /* b is still out at the destroy: given back after another pool is made,
     * it joins neither pool, even one at the freed pool's address. */
    pool = CALL51(PVOID, NdisCreateBlockPool, (USHORT, USHORT, ULONG, PVOID), (64, 0, 7, NULL)); KCHECK(pool);
    CALL51(void, NdisFreeToBlockPool, (PUCHAR), (b));
    /* Freed allocations stay protected in this kernel, so their addresses
     * are never reused. Give the old block the new owner's address to make
     * that reuse deterministic, retaining the old generation in its header. */
    a = CALL51(PUCHAR, NdisAllocateFromBlockPool, (PVOID), (pool)); KCHECK(a);
    KCHECK(Wk51BlockSerial(a) != Wk51BlockSerial(b));
    ((WK51_BLOCK_HEAD *)Wk51BlockAllocation(b))->Pool = Wk51BlockPool(a);
    CALL51(void, NdisFreeToBlockPool, (PUCHAR), (b));
    c = CALL51(PUCHAR, NdisAllocateFromBlockPool, (PVOID), (pool));
    KCHECK(c && c != b);
    CALL51(void, NdisFreeToBlockPool, (PUCHAR), (c));
    CALL51(void, NdisFreeToBlockPool, (PUCHAR), (a));
    a = CALL51(PUCHAR, NdisAllocateFromBlockPool, (PVOID), (pool));
    KCHECK(a && a != b);
    CALL51(void, NdisFreeToBlockPool, (PUCHAR), (a));
    CALL51(void, NdisDestroyBlockPool, (PVOID), (pool));
    ExFreePool(Wk51BlockAllocation(b));   /* the late block the host does not free */
    kern_fail_pool_after(1);
    KCHECK(CALL51(PVOID, NdisCreateBlockPool, (USHORT, USHORT, ULONG, PVOID), (32, 0, 0, NULL)) == NULL);
    noLeaks();
}
static void s51Packets(void *x)
{
    PVOID pool, id = (PVOID)0x12345;
    WKN_PACKET *p, *q;
    NST status; UINT i, reserved;
    UCHAR last = 0;
    (void)x; defaults(); loadMiniport();
    for (reserved = 0; reserved < 33; ++reserved) {
        PVOID *extension;
        NdisAllocatePacketPool(&status, &pool, 1, reserved); KCHECK(status == WKN_SUCCESS);
        CALL51(void, NdisSetPacketPoolProtocolId, (PVOID, UINT), (pool, 5));
        CALL51(void, NdisDprAllocatePacket, (NST *, WKN_PACKET **, PVOID), (&status, &p, pool)); KCHECK(status == WKN_SUCCESS);
        KCHECK((p->Private.Flags & 15) == 5);
        KCHECK(CALL51(UINT, NdisPacketSize, (UINT), (reserved)) == p->Private.NdisPacketOobOffset + sizeof(WKN_PACKET_OOB) + 10 * sizeof(PVOID));
        KCHECK(CALL51(PVOID, NdisGetPoolFromPacket, (WKN_PACKET *), (p)) == pool);
        KCHECK(CALL51(UINT, NdisPacketPoolUsage, (PVOID), (pool)) == 1);
        CALL51(void, NdisDprAllocatePacketNonInterlocked, (NST *, WKN_PACKET **, PVOID), (&status, &q, pool)); KCHECK(status == WKN_RESOURCES && !q);
        extension = (PVOID *)((PUCHAR)oobOf(p) + sizeof(WKN_PACKET_OOB));
        for (i = 0; i < 10; ++i) extension[i] = (PVOID)(ULONG_PTR)(i + 10);
        CALL51(void, NdisSetPacketCancelId, (WKN_PACKET *, PVOID), (p, id));
        KCHECK(extension[8] == id && CALL51(PVOID, NdisGetPacketCancelId, (WKN_PACKET *), (p)) == id);
        for (i = 0; i < 10; ++i) if (i != 8) KCHECK(extension[i] == (PVOID)(ULONG_PTR)(i + 10));
        CALL51(void, NdisCancelSendPackets, (PVOID, PVOID), ((PVOID)1, id));
        CALL51(void, NdisSetPacketStatus, (WKN_PACKET *, NST, PVOID, ULONG), (p, WKN_FAILURE, NULL, 12)); KCHECK(oobOf(p)->Status == (long)WKN_FAILURE);
        CALL51(void, NdisDprFreePacket, (WKN_PACKET *), (p));
        KCHECK(CALL51(UINT, NdisPacketPoolUsage, (PVOID), (pool)) == 0);
        CALL51(void, NdisDprAllocatePacketNonInterlocked, (NST *, WKN_PACKET **, PVOID), (&status, &q, pool)); KCHECK(status == WKN_SUCCESS);
        CALL51(void, NdisDprFreePacketNonInterlocked, (WKN_PACKET *), (q)); NdisFreePacketPool(pool);
    }
    for (i = 0; i < 520; ++i) {
        UCHAR next = CALL51(UCHAR, NdisGeneratePartialCancelId, (void), ());
        KCHECK(next && next == (UCHAR)(last == 255 ? 1 : last + 1)); last = next;
    }
    noLeaks();
}
/* NdisIMCopySendPerPacketInfo: the five send slots, nothing else. */
static void s51CopySendInfo(void *x)
{
    PVOID pool, *from, *to;
    WKN_PACKET *p, *q;
    NST status;
    UINT i;
    (void)x; defaults(); loadMiniport();
    NdisAllocatePacketPool(&status, &pool, 2, 4); KCHECK(status == WKN_SUCCESS);
    NdisAllocatePacket(&status, &p, pool); KCHECK(status == WKN_SUCCESS);
    NdisAllocatePacket(&status, &q, pool); KCHECK(status == WKN_SUCCESS);
    from = (PVOID *)((PUCHAR)oobOf(p) + sizeof(WKN_PACKET_OOB));
    to = (PVOID *)((PUCHAR)oobOf(q) + sizeof(WKN_PACKET_OOB));
    for (i = 0; i < 10; ++i) { from[i] = (PVOID)(ULONG_PTR)(i + 100); to[i] = (PVOID)(ULONG_PTR)(i + 200); }
    CALL51(void, NdisIMCopySendPerPacketInfo, (WKN_PACKET *, WKN_PACKET *), (q, p));
    for (i = 0; i < 10; ++i) {
        int copied = i <= 3 || i == 6;
        KCHECK(to[i] == (PVOID)(ULONG_PTR)(i + (copied ? 100 : 200)));
        KCHECK(from[i] == (PVOID)(ULONG_PTR)(i + 100));
    }
    CALL51(void, NdisIMCopySendPerPacketInfo, (WKN_PACKET *, WKN_PACKET *), (NULL, p));
    CALL51(void, NdisIMCopySendPerPacketInfo, (WKN_PACKET *, WKN_PACKET *), (q, NULL));
    NdisFreePacket(p); NdisFreePacket(q); NdisFreePacketPool(pool);
    noLeaks();
}
static void s51Buffers(void *x)
{
    WKN_PACKET source, dest;
    UCHAR bytes[13] = "abcdefghijkl", target[12] = { 0 };
    PMDL a, b, d, first, part;
    PVOID va; UINT len, total, done; NST status;
    (void)x; defaults(); loadMiniport();
    memset(&source, 0, sizeof(source)); memset(&dest, 0, sizeof(dest));
    CALL51(void, NdisGetFirstBufferFromPacket, (WKN_PACKET *, PMDL *, PVOID *, UINT *, UINT *), (&source, &first, &va, &len, &total));
    KCHECK(!first && !va && !len && !total);
    CALL51(void, NdisGetFirstBufferFromPacketSafe, (WKN_PACKET *, PMDL *, PVOID *, UINT *, UINT *, UINT), (&source, &first, &va, &len, &total, 0));
    KCHECK(!first && !va && !len && !total);
    NdisAllocateBuffer(&status, &a, NULL, bytes, 4); KCHECK(status == WKN_SUCCESS);
    NdisAllocateBuffer(&status, &b, NULL, bytes + 4, 8); KCHECK(status == WKN_SUCCESS);
    NdisAllocateBuffer(&status, &d, NULL, target, 12); KCHECK(status == WKN_SUCCESS);
    a->Next = b; source.Private.Head = a; source.Private.Tail = b; dest.Private.Head = dest.Private.Tail = d;
    KCHECK(CALL51(ULONG, NdisBufferLength, (PMDL), (b)) == 8);
    KCHECK(CALL51(PVOID, NdisBufferVirtualAddress, (PMDL), (b)) == bytes + 4);
    b->MappedSystemVa = target;
    KCHECK(CALL51(PVOID, NdisBufferVirtualAddress, (PMDL), (b)) == target);
    b->MappedSystemVa = bytes + 4;
    CALL51(void, NdisCopyBuffer, (NST *, PMDL *, PVOID, PVOID, UINT, UINT), (&status, &part, NULL, b, 2, 3));
    KCHECK(status == WKN_SUCCESS && part->ByteCount == 3 && MmGetMdlVirtualAddress(part) == bytes + 6); NdisFreeBuffer(part);
    CALL51(void, NdisGetFirstBufferFromPacket, (WKN_PACKET *, PMDL *, PVOID *, UINT *, UINT *), (&source, &first, &va, &len, &total));
    KCHECK(first == a && va == bytes && len == 4 && total == 12);
    CALL51(void, NdisGetFirstBufferFromPacketSafe, (WKN_PACKET *, PMDL *, PVOID *, UINT *, UINT *, UINT), (&source, &first, &va, &len, &total, 0));
    KCHECK(first == a && va == bytes && len == 4 && total == 12);
    a->MdlFlags = MDL_MAPPING_CAN_FAIL; b->MdlFlags = 0; kern_fail_mapping(1);
    {
        unsigned legacy = kern_legacy_maps(), safe = kern_safe_maps();
        CALL51(void, NdisGetFirstBufferFromPacketSafe, (WKN_PACKET *, PMDL *, PVOID *, UINT *, UINT *, UINT), (&source, &first, &va, &len, &total, 16));
        KCHECK(first == a && !va && len == 4 && total == 12);
        KCHECK(kern_legacy_maps() == legacy && kern_safe_maps() == safe + 1);
        KCHECK(kern_last_safe_mdl() == a && kern_map_priority() == 16);
        CALL51(void, NdisCopyFromPacketToPacketSafe, (WKN_PACKET *, UINT, UINT, WKN_PACKET *, UINT, UINT *, UINT), (&dest, 1, 1, &source, 4, &done, 32));
        KCHECK(!done && target[1] == 0 && kern_safe_maps() == safe + 2 && kern_last_safe_mdl() == a);
    }
    CALL51(void, NdisGetFirstBufferFromPacket, (WKN_PACKET *, PMDL *, PVOID *, UINT *, UINT *), (&source, &first, &va, &len, &total));
    KCHECK(first == a && !va && len == 4 && total == 12);
    a->MdlFlags = MDL_SOURCE_IS_NONPAGED_POOL;
    {
        unsigned legacy = kern_legacy_maps(), safe = kern_safe_maps();
        CALL51(void, NdisCopyFromPacketToPacketSafe, (WKN_PACKET *, UINT, UINT, WKN_PACKET *, UINT, UINT *, UINT), (&dest, 1, 10, &source, 1, &done, 32));
        KCHECK(done == 3 && !memcmp(target + 1, bytes + 1, 3) && target[4] == 0);
        KCHECK(kern_legacy_maps() == legacy && kern_safe_maps() == safe + 1);
        KCHECK(kern_last_safe_mdl() == b && kern_map_priority() == 32);
    }
    kern_fail_mapping(0);
    CALL51(void, NdisCopyFromPacketToPacket, (WKN_PACKET *, UINT, UINT, WKN_PACKET *, UINT, UINT *), (&dest, 2, 8, &source, 3, &done));
    KCHECK(done == 8 && !memcmp(target + 2, bytes + 3, 8));
    NdisFreeBuffer(a); NdisFreeBuffer(b); NdisFreeBuffer(d); noLeaks();
}


static void s51General(void *x)
{
    RIG r; UNICODE_STRING name, missing; WCHAR expected[] = L"WKNDIS adapter 0";
    ULONG idle, kernel, index, usage, pending = 99; BOOLEAN remaining = TRUE;
    unsigned i;
    (void)x; defaults(); conf.Ndis51 = 1; loadMiniport(); startAdapter(&r);
    CALL51(void, NdisCancelSendPackets, (PVOID, PVOID), (r.A->Handle, (PVOID)123));
    KCHECK(CALL51(ULONG, NdisGetSharedDataAlignment, (void), ()) == 64);
    CALL51(void, NdisGetCurrentProcessorCounts, (PULONG, PULONG, PULONG), (&idle, &kernel, &index)); KCHECK(idle == kernel && index == 0);
    CALL51(void, NdisGetCurrentProcessorCpuUsage, (PULONG), (&usage)); KCHECK(usage == 0);
    KCHECK(CALL51(NST, NdisMPromoteMiniport, (PVOID), (r.A->Handle)) == WKN_NOT_SUPPORTED);
    KCHECK(CALL51(NST, NdisMSetMiniportSecondary, (PVOID, PVOID), (r.A->Handle, NULL)) == WKN_NOT_SUPPORTED);
    KCHECK(CALL51(PVOID, NdisIMGetCurrentPacketStack, (PVOID, PBOOLEAN), (NULL, &remaining)) == NULL && !remaining);
    KCHECK(CALL51(NST, NdisIMNotifyPnPEvent, (PVOID, PVOID), (r.A->Handle, NULL)) == WKN_SUCCESS);
    KCHECK(CALL51(NST, NdisQueryPendingIOCount, (PVOID, PULONG), ((PVOID)1, &pending)) == WKN_FAILURE && pending == 0);
    CALL51(void, NdisRegisterTdiCallBack, (PVOID, PVOID), ((PVOID)mpShutdownNever, (PVOID)mpShutdownNever));
    CALL51(void, NdisDeregisterTdiCallBack, (void), ());
    KCHECK(CALL51(NST, NdisMQueryAdapterInstanceName, (PUNICODE_STRING, PVOID), (&name, r.A->Handle)) == WKN_SUCCESS);
    KCHECK(name.Length == sizeof(expected) - 2 && name.MaximumLength == sizeof(expected));
    for (i = 0; i < sizeof(expected) / sizeof(expected[0]); ++i) KCHECK(name.Buffer[i] == expected[i]);
    NdisFreeMemory(name.Buffer, name.MaximumLength, 0);
    kern_fail_pool_after(1);
    KCHECK(CALL51(NST, NdisMQueryAdapterInstanceName, (PUNICODE_STRING, PVOID), (&name, r.A->Handle)) == WKN_RESOURCES && !name.Buffer);
    KCHECK(CALL51(NST, NdisMQueryAdapterInstanceName, (PUNICODE_STRING, PVOID), (&name, (PVOID)1)) == WKN_FAILURE && !name.Buffer);
    RtlInitUnicodeString(&missing, L"NdisGetVersion"); KCHECK(NdisGetRoutineAddress(&missing) == (PVOID)NdisGetVersion);
    RtlInitUnicodeString(&missing, L"ndisGetVersion"); KCHECK(NdisGetRoutineAddress(&missing) == NULL);
    RtlInitUnicodeString(&missing, L"NdisMRegisterMiniportDriver"); KCHECK(NdisGetRoutineAddress(&missing) == NULL);
    RtlInitUnicodeString(&missing, L""); KCHECK(NdisGetRoutineAddress(&missing) == NULL);
    KCHECK(NdisGetVersion() == 0x00050001U);
    removeAdapter(&r, 0); noLeaks();
}
static unsigned complete51[3];
static PVOID completeHandle51, completePacket51;
static void query51(PVOID h, NST s) { KCHECK(h == completeHandle51 && s == WKN_FAILURE); ++complete51[0]; }
static void set51(PVOID h, NST s) { KCHECK(h == completeHandle51 && s == WKN_SUCCESS); ++complete51[1]; }
static void transfer51(PVOID h, WKN_PACKET *p, NST s, UINT n)
{ KCHECK(h == completeHandle51 && p == completePacket51 && s == WKN_SUCCESS && n == 17); ++complete51[2]; }
static void s51Completions(void *x)
{
    RIG r; PVOID q, s, t; WKN_PACKET packet;
    (void)x; defaults(); loadMiniport(); startAdapter(&r);
    completeHandle51 = r.A->Handle; completePacket51 = &packet;
    q = r.A->Block->QueryCompleteHandler; s = r.A->Block->SetCompleteHandler; t = r.A->Block->TDCompleteHandler;
    r.A->Block->QueryCompleteHandler = (PVOID)query51; r.A->Block->SetCompleteHandler = (PVOID)set51; r.A->Block->TDCompleteHandler = (PVOID)transfer51;
    CALL51(void, NdisMQueryInformationComplete, (PVOID, NST), (r.A->Handle, WKN_FAILURE));
    CALL51(void, NdisMSetInformationComplete, (PVOID, NST), (r.A->Handle, WKN_SUCCESS));
    CALL51(void, NdisMTransferDataComplete, (PVOID, WKN_PACKET *, NST, UINT), (r.A->Handle, &packet, WKN_SUCCESS, 17));
    KCHECK(complete51[0] == 1 && complete51[1] == 1 && complete51[2] == 1);
    r.A->Block->QueryCompleteHandler = q; r.A->Block->SetCompleteHandler = s; r.A->Block->TDCompleteHandler = t;
    removeAdapter(&r, 0); noLeaks();
}
static void indexInit51(MPA *a, PVOID config)
{
    NST status; PVOID root, sub, deep; UNICODE_STRING name, n; CPARAM *p;
    (void)a;
    NdisOpenConfiguration(&status, &root, config); KCHECK(status == WKN_SUCCESS);
    CALL51(void, NdisOpenConfigurationKeyByIndex, (NST *, PVOID, ULONG, PUNICODE_STRING, PVOID *), (&status, root, 0, &name, &sub));
    KCHECK(status == WKN_SUCCESS && name.Length == 6 && name.Buffer[0] == 'S' && name.Buffer[2] == 'b' && name.Buffer[3] == 0);
    RtlInitUnicodeString(&n, L"Val"); NdisReadConfiguration(&status, (PVOID *)&p, sub, &n, 0); KCHECK(status == WKN_SUCCESS && p->Data.Integer == 7);
    CALL51(void, NdisOpenConfigurationKeyByIndex, (NST *, PVOID, ULONG, PUNICODE_STRING, PVOID *), (&status, sub, 0, &name, &deep));
    KCHECK(status == WKN_SUCCESS && name.Length == 8 && name.Buffer[0] == 'D'); NdisCloseConfiguration(deep);
    CALL51(void, NdisOpenConfigurationKeyByIndex, (NST *, PVOID, ULONG, PUNICODE_STRING, PVOID *), (&status, root, 8, &name, &deep));
    KCHECK(status == WKN_FAILURE && !deep && !name.Buffer);
    NdisCloseConfiguration(sub); NdisCloseConfiguration(root);
}
static union {
    IO_ERROR_LOG_PACKET Header;
    UCHAR Bytes[ERROR_LOG_MAXIMUM_SIZE];
} errorPacket;
static PVOID errorObject;
static unsigned errorAllocations, errorWrites, errorSize;
static BOOLEAN failErrorAllocation;

static PVOID allocateErrorPacket(PVOID object, UCHAR size)
{
    ++errorAllocations;
    errorObject = object;
    errorSize = size;
    KCHECK(size >= sizeof(errorPacket.Header) && size <= sizeof(errorPacket.Bytes));
    memset(errorPacket.Bytes, 0xFF, size);
    return failErrorAllocation ? NULL : errorPacket.Bytes;
}

static void writeErrorPacket(PVOID packet)
{
    KCHECK(packet == errorPacket.Bytes);
    ++errorWrites;
}

static void sErrorLog(void *x)
{
    RIG r;
    ULONG header = FIELD_OFFSET(IO_ERROR_LOG_PACKET, DumpData);
    ULONG *dump = (ULONG *)(errorPacket.Bytes + header);
    const ULONG code = 0xC000138AUL;
    (void)x;
    defaults();
    loadMiniport();
    startAdapter(&r);

    /* The VMM supplies both names but has no persistent event log. */
    kern_error_log_provider(0, allocateErrorPacket, writeErrorPacket);
    KCHECK(DllInitialize(NULL) == STATUS_SUCCESS);
    NdisWriteErrorLogEntry(r.A->Handle, code, 1, 1UL);
    KCHECK(!errorAllocations && !errorWrites && kern_logged("miniport error log entry") == 1);

    kern_error_log_provider(1, NULL, writeErrorPacket);
    KCHECK(DllInitialize(NULL) == STATUS_SUCCESS);
    NdisWriteErrorLogEntry(r.A->Handle, code, 1, 1UL);
    kern_error_log_provider(1, allocateErrorPacket, NULL);
    KCHECK(DllInitialize(NULL) == STATUS_SUCCESS);
    NdisWriteErrorLogEntry(r.A->Handle, code, 1, 1UL);
    KCHECK(!errorAllocations && !errorWrites && kern_logged("miniport error log entry") == 3);

    kern_error_log_provider(1, allocateErrorPacket, writeErrorPacket);
    KCHECK(DllInitialize(NULL) == STATUS_SUCCESS);
    NdisWriteErrorLogEntry(r.A->Handle, code, 2, 0x12345678UL, 0xABCDEF00UL);
    KCHECK(errorAllocations == 1 && errorWrites == 1 && errorObject == r.Fdo);
    KCHECK(errorSize == header + 2 * sizeof(ULONG));
    KCHECK(errorPacket.Header.ErrorCode == (NTSTATUS)code &&
           errorPacket.Header.DumpDataSize == 2 * sizeof(ULONG) && !errorPacket.Header.NumberOfStrings);
    KCHECK(dump[0] == 0x12345678UL && dump[1] == 0xABCDEF00UL);
    NdisWriteErrorLogEntry(r.A->Handle, code, 0);
    KCHECK(errorAllocations == 2 && errorWrites == 2 && errorSize == sizeof(errorPacket.Header));
    KCHECK(!errorPacket.Header.DumpDataSize);

    NdisWriteErrorLogEntry(r.A->Handle, code, (ERROR_LOG_MAXIMUM_SIZE - header) / sizeof(ULONG) + 1);
    NdisWriteErrorLogEntry((PVOID)1, code, 0);
    KCHECK(errorAllocations == 2 && errorWrites == 2);
    failErrorAllocation = TRUE;
    NdisWriteErrorLogEntry(r.A->Handle, code, 0);
    KCHECK(errorAllocations == 3 && errorWrites == 2);
    removeAdapter(&r, 0);
    noLeaks();
}

static void s51ConfigLog(void *x)
{
    RIG r; ULONG seven = 7; PVOID log; UCHAR bytes[4] = { 0, 1, 2, 3 };
    (void)x; defaults(); conf.OnInitialize = indexInit51; loadMiniport();
    r.Pdo = kern_make_pdo(); kern_reg_subkey(r.Pdo, "Sub"); kern_reg_subkey(r.Pdo, "Sub\\Deep");
    kern_reg_set(r.Pdo, "Sub\\Val", REG_DWORD, &seven, sizeof(seven));
    KCHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, r.Pdo))); r.Fdo = r.Pdo->AttachedDevice;
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_START_DEVICE))); r.A = adapters[0];
    KCHECK(CALL51(NST, NdisMCreateLog, (PVOID, UINT, PVOID *), (r.A->Handle, 4, &log)) == WKN_SUCCESS && log);
    KCHECK(CALL51(NST, NdisMWriteLogData, (PVOID, PVOID, UINT), (log, bytes, 4)) == WKN_SUCCESS);
    KCHECK(CALL51(NST, NdisMWriteLogData, (PVOID, PVOID, UINT), (log, bytes, 5)) == 0x80000005UL);
    CALL51(void, NdisMFlushLog, (PVOID), (log)); KCHECK(kern_logged("miniport log") == 1);   /* 4 bytes, one line */
    KCHECK(CALL51(NST, NdisMWriteLogData, (PVOID, PVOID, UINT), (log, bytes, 1)) == WKN_SUCCESS);
    CALL51(void, NdisMCloseLog, (PVOID), (log)); KCHECK(kern_logged("miniport log") == 2);
    kern_fail_pool_after(1);
    KCHECK(CALL51(NST, NdisMCreateLog, (PVOID, UINT, PVOID *), (r.A->Handle, 4, &log)) == WKN_RESOURCES && !log);
    KCHECK(CALL51(NST, NdisWriteEventLogEntry, (PVOID, NST, ULONG, USHORT, PVOID, ULONG, PVOID), (r.A->Handle, 123, 2, 0, NULL, 4, bytes)) == WKN_SUCCESS);
    KCHECK(kern_logged("miniport event log entry") == 1);
    removeAdapter(&r, 0); noLeaks();
}


static void s51Hardware(void *x)
{
    NST status; UINT count, slot; PVOID out; UCHAR data8; USHORT data16; ULONG data32;
    PHYSICAL_ADDRESS physical; UCHAR bytes[32]; PMDL mdl;
    (void)x; defaults(); loadMiniport(); physical.QuadPart = 0;
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisCompleteDmaTransfer, (WKN_STATUS *s, PVOID h, PMDL b, ULONG o, ULONG n, BOOLEAN w), (&status, NULL, NULL, 0, 0, 0));
    KCHECK(status == WKN_RESOURCES);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisSetupDmaTransfer, (WKN_STATUS *s, PVOID h, PMDL b, ULONG o, ULONG n, BOOLEAN w), (&status, NULL, NULL, 0, 0, 0));
    KCHECK(status == WKN_RESOURCES);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    KCHECK(CALL51(ULONG, NdisImmediateReadPciSlotInformation, (PVOID h, ULONG slot, ULONG o, PVOID b, ULONG n), (NULL, 0, 0, bytes, 0)) == 0);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    KCHECK(CALL51(ULONG, NdisImmediateWritePciSlotInformation, (PVOID h, ULONG slot, ULONG o, PVOID b, ULONG n), (NULL, 0, 0, bytes, 0)) == 0);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisImmediateReadSharedMemory, (PVOID h, ULONG a, PUCHAR b, ULONG n), (NULL, 0, bytes, 0));
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisImmediateWriteSharedMemory, (PVOID h, ULONG a, PUCHAR b, ULONG n), (NULL, 0, bytes, 0));
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    KCHECK(CALL51(NST, NdisMAllocateSharedMemoryAsync, (PVOID h, ULONG n, BOOLEAN c, PVOID context), (NULL, 0, 0, NULL)) == WKN_RESOURCES);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisMDeregisterDmaChannel, (PVOID h), (NULL));
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    KCHECK(CALL51(NST, NdisMInitializeScatterGatherDma, (PVOID h, BOOLEAN wide, ULONG max), (NULL, 0, 0)) == WKN_NOT_SUPPORTED);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    KCHECK(CALL51(NST, NdisMPciAssignResources, (PVOID h, ULONG slot, PVOID *out), (NULL, 0, &out)) == WKN_FAILURE);
    KCHECK(out == NULL);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    KCHECK(CALL51(ULONG, NdisMReadDmaCounter, (PVOID h), (NULL)) == 0);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    KCHECK(CALL51(NST, NdisMRegisterDmaChannel, (PVOID *out, PVOID h, UINT channel, BOOLEAN wide, PVOID desc, ULONG max), (&out, NULL, 0, 0, bytes, 0)) == WKN_RESOURCES);
    KCHECK(out == NULL);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisMStartBufferPhysicalMapping, (PVOID h, PMDL b, ULONG reg, BOOLEAN w, PVOID array, PUINT count), (NULL, NULL, 0, 0, bytes, &count));
    KCHECK(count == 0);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisOverrideBusNumber, (PVOID config, PVOID h, ULONG number), (NULL, NULL, 0));
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    KCHECK(CALL51(NST, NdisQueryMapRegisterCount, (int bus, PUINT count), (0, &count)) == WKN_NOT_SUPPORTED);
    KCHECK(count == 0);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisReadEisaSlotInformation, (WKN_STATUS *s, PVOID h, PUINT slot, PVOID data), (&status, NULL, &slot, NULL));
    KCHECK(status == WKN_NOT_SUPPORTED && slot == 0);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisReadEisaSlotInformationEx, (WKN_STATUS *s, PVOID h, PUINT slot, PVOID *data, PUINT count), (&status, NULL, &slot, &out, &count));
    KCHECK(status == WKN_NOT_SUPPORTED && slot == 0 && out == NULL && count == 0);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisReadMcaPosInformation, (WKN_STATUS *s, PVOID h, PUINT channel, PVOID data), (&status, NULL, &slot, NULL));
    KCHECK(status == WKN_NOT_SUPPORTED && slot == 0);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    KCHECK(CALL51(ULONG, NdisReadPcmciaAttributeMemory, (PVOID h, ULONG o, PVOID b, ULONG n), (NULL, 0, bytes, 0)) == 0);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    KCHECK(CALL51(ULONG, NdisWritePcmciaAttributeMemory, (PVOID h, ULONG o, PVOID b, ULONG n), (NULL, 0, bytes, 0)) == 0);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisReadEisaSlotInformation, (NST *, PVOID, PUINT, PVOID), (&status, NULL, &slot, bytes));
    CALL51(void, NdisReadEisaSlotInformationEx, (NST *, PVOID, PUINT, PVOID *, PUINT), (&status, NULL, &slot, &out, &count));
    CALL51(void, NdisReadMcaPosInformation, (NST *, PVOID, PUINT, PVOID), (&status, NULL, &slot, bytes));
    CALL51(ULONG, NdisReadPcmciaAttributeMemory, (PVOID, ULONG, PVOID, ULONG), (NULL, 0, bytes, 1));
    CALL51(ULONG, NdisWritePcmciaAttributeMemory, (PVOID, ULONG, PVOID, ULONG), (NULL, 0, bytes, 1));
    KCHECK(kern_logged("NdisReadEisaSlotInformation not supported") == 1);
    KCHECK(kern_logged("NdisReadEisaSlotInformationEx not supported") == 1);
    KCHECK(kern_logged("NdisReadMcaPosInformation not supported") == 1);
    KCHECK(kern_logged("NdisReadPcmciaAttributeMemory not supported") == 1);
    KCHECK(kern_logged("NdisWritePcmciaAttributeMemory not supported") == 1);
    CALL51(void, NdisUpdateSharedMemory, (PVOID h, ULONG n, PVOID v, PHYSICAL_ADDRESS p), (NULL, 0, NULL, physical));
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisImmediateReadPortUchar, (PVOID h, ULONG port, UCHAR *data), (NULL, 0, &data8));
    KCHECK(data8 == 0);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisImmediateWritePortUchar, (PVOID h, ULONG port, UCHAR data), (NULL, 0, 0));
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisImmediateReadPortUshort, (PVOID h, ULONG port, USHORT *data), (NULL, 0, &data16));
    KCHECK(data16 == 0);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisImmediateWritePortUshort, (PVOID h, ULONG port, USHORT data), (NULL, 0, 0));
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisImmediateReadPortUlong, (PVOID h, ULONG port, ULONG *data), (NULL, 0, &data32));
    KCHECK(data32 == 0);
    status = 99; count = slot = 99; out = (PVOID)1; data8 = 99; data16 = 99; data32 = 99;
    CALL51(void, NdisImmediateWritePortUlong, (PVOID h, ULONG port, ULONG data), (NULL, 0, 0));
    NdisAllocateBuffer(&status, &mdl, NULL, bytes + 1, 15); KCHECK(status == WKN_SUCCESS);
    CALL51(void, NdisGetBufferPhysicalArraySize, (PMDL, UINT *), (mdl, &count));
    KCHECK(count == ADDRESS_AND_SIZE_TO_SPAN_PAGES(bytes + 1, 15));
    mdl->ByteCount = 0; CALL51(void, NdisGetBufferPhysicalArraySize, (PMDL, UINT *), (mdl, &count)); KCHECK(count == 1);
    KCHECK(CALL51(ULONG, NdisMGetDmaAlignment, (PVOID), (NULL)) == 1);
    NdisFreeBuffer(mdl); noLeaks();
}


/* Record 0043, section 3.1: the firing records the context it received,
 * and a second processor changes it while that first firing is inside. */
static WKN_NDIS_TIMER ordinary51;
static WKN_MINIPORT_TIMER miniTimer51;
static volatile unsigned timerOld51, timerNew51, timerSet51;
static int oldContext51, newContext51;
static int isMiniTimer51;
static void contextTimer51(PVOID s1, PVOID context, PVOID s2, PVOID s3)
{
    (void)s1; (void)s2; (void)s3;
    KCHECK(kern_irql() == DISPATCH_LEVEL && !kern_locks());
    if (context == &oldContext51) { ++timerOld51; kern_stall(10); }
    else { KCHECK(context == &newContext51); ++timerNew51; }
}
static void changeTimer51(void *x)
{
    WKN_NDIS_TIMER *t = x;
    while (!timerOld51) kern_sleep(1);
    CALL51(void, NdisSetTimerEx, (WKN_NDIS_TIMER *, UINT, PVOID), (t, 2, &newContext51));
    timerSet51 = 1;
}
static void timerScenario51(int miniport)
{
    RIG r; WKN_NDIS_TIMER *t; BOOLEAN cancelled; int setter; unsigned before;
    defaults(); loadMiniport(); startAdapter(&r); isMiniTimer51 = miniport;
    if (miniport) {
        NdisMInitializeTimer(&miniTimer51, r.A->Handle, (PVOID)contextTimer51, &oldContext51);
        t = (WKN_NDIS_TIMER *)&miniTimer51;
    } else { NdisInitializeTimer(&ordinary51, (PVOID)contextTimer51, &oldContext51); t = &ordinary51; }
    setter = kern_spawn(changeTimer51, t, "timer-context-setter");
    NdisSetTimer(t, 1);
    while (!kern_done(setter) || !timerNew51) kern_sleep(1);
    kern_quiesce();
    KCHECK(timerSet51 && timerOld51 == 1 && timerNew51 == 1);
    /* A miniport firing already in the adapter queue keeps its context.
     * An ordinary firing samples the kernel DPC's context at dispatch. */
    before = timerNew51;
    if (isMiniTimer51) {
        KIRQL old;
        WKN_ADAPTER *a = r.A->Handle;
        KeAcquireSpinLock(&a->Lock, &old); a->Running = TRUE; KeReleaseSpinLock(&a->Lock, old);
        CALL51(void, NdisSetTimerEx, (WKN_NDIS_TIMER *, UINT, PVOID), (t, 1, &oldContext51));
        kern_sleep(2);
        CALL51(void, NdisSetTimerEx, (WKN_NDIS_TIMER *, UINT, PVOID), (t, 30, &newContext51));
        KeAcquireSpinLock(&a->Lock, &old); a->Running = FALSE; KeReleaseSpinLock(&a->Lock, old);
        KeInsertQueueDpc(&a->LoopDpc, NULL, NULL);
        kern_sleep(2); KCHECK(timerNew51 == before && timerOld51 == 2);
    } else {
        PKDPC dpc = (PKDPC)&t->Dpc;
        KeInsertQueueDpc(dpc, NULL, NULL);
        CALL51(void, NdisSetTimerEx, (WKN_NDIS_TIMER *, UINT, PVOID), (t, 30, &newContext51));
        kern_quiesce(); KCHECK(timerNew51 == before + 1);
    }
    KCHECK(timerOld51 == (miniport ? 2u : 1u));
    NdisCancelTimer(t, &cancelled); KCHECK(cancelled); kern_sleep(40);
    KCHECK(timerNew51 == before + (miniport ? 0u : 1u));
    if (miniport) {
        KIRQL old;
        WKN_ADAPTER *a = r.A->Handle;
        KeAcquireSpinLock(&a->Lock, &old); a->Running = TRUE; KeReleaseSpinLock(&a->Lock, old);
        NdisMSetTimer(&miniTimer51, 1);
        kern_sleep(2);
        KCHECK(a->WorkHead && a->WorkHead->Kind == WKN_W_TIMER);
        NdisMCancelTimer(&miniTimer51, &cancelled);
        KCHECK(!cancelled && a->WorkHead && a->WorkHead->Kind == WKN_W_TIMER);
        KeAcquireSpinLock(&a->Lock, &old); a->Running = FALSE; KeReleaseSpinLock(&a->Lock, old);
        KeInsertQueueDpc(&a->LoopDpc, NULL, NULL);
        kern_sleep(2);
        KCHECK(timerNew51 == before + 1 && !a->WorkHead);

        KeAcquireSpinLock(&a->Lock, &old); a->Running = TRUE; KeReleaseSpinLock(&a->Lock, old);
        NdisSetPeriodicTimer(t, 30);
        kern_sleep(32);
        KCHECK(a->WorkHead && a->WorkHead->Kind == WKN_W_TIMER);
        /* The periodic expiry queued work and rearmed the kernel timer.
         * TRUE must now withdraw the queued work as well as the next arm. */
        NdisCancelTimer(t, &cancelled);
        KCHECK(cancelled && !a->WorkHead);
        KeAcquireSpinLock(&a->Lock, &old); a->Running = FALSE; KeReleaseSpinLock(&a->Lock, old);
        kern_sleep(40);
        KCHECK(timerNew51 == before + 1);
    }
    removeAdapter(&r, 0); noLeaks();
}
static void s51TimerOrdinary(void *x) { (void)x; timerScenario51(0); }
static void s51TimerMiniport(void *x) { (void)x; timerScenario51(1); }

/* Record 0043, section 3.2: inspect the real loop mark in the callback,
 * then let competing traffic and a duplicate power IRP run beside it. */
static unsigned shutdownCalls51, shutdownFallback51;
static volatile int shutdownInside51, shutdownDone51;
static ULONG shutdownAnswer51, shutdownBytes51, shutdownNeeded51;
static volatile int shutdownSendInside51, shutdownSendHold51;
static WKN_PACKET *shutdownPacket51;
static NST shutdownSend51(MPA *a, WKN_PACKET *packet)
{
    shutdownPacket51 = packet;
    KCHECK(!((WKN_ADAPTER *)a->Handle)->ShutdownTaken && !shutdownInside51);
    shutdownSendInside51 = 1;
    while (shutdownSendHold51) kern_point();
    shutdownSendInside51 = 0;
    return WKN_PENDING;
}
static void releaseShutdownSend51(void *x)
{
    MPA *mp = x;
    WKN_ADAPTER *a = mp->Handle;
    while (!a->Shutdown) kern_point();
    if (mp->Conf.Ndis51) {
        PVOID id = cancelId(shutdownPacket51);
        KCHECK(id);
        cancelCall(clients[0].Handle, id);
    }
    shutdownSendHold51 = 0;
}
static void shutdownBeforeRelease(void *x)
{
    RIG *r = x;
    KCHECK(NT_SUCCESS(kern_power(r->Fdo, PowerSystemShutdown)));
}

static void unblockReleaseSend(void *x)
{
    WKN_ADAPTER *a = x;
    while (a->Bound) kern_point();
    shutdownSendHold51 = 0;
}

static void shutdownBody51(MPA *a);

static void s51CancelShutdownRelease(void *x)
{
    RIG r;
    CLIENT c, next;
    WKN_ADAPTER *a;
    int shutdown;
    (void)x;
    defaults();
    conf.Ndis51 = 1;
    conf.OnCancel = mpCancelNever;
    conf.OnSend = shutdownSend51;
    conf.OnShutdown = shutdownBody51;
    loadMiniport();
    startAdapter(&r);
    a = r.A->Handle;
    KCHECK(claim(&c, 1) == WKN_SUCCESS);
    shutdownSendHold51 = 1;
    KCHECK(sendFrame(&c, 1, 1));
    while (!shutdownSendInside51) kern_point();
    shutdown = kern_spawn(shutdownBeforeRelease, &r, "shutdown");
    while (!a->Shutdown) kern_point();
    KCHECK(!a->ShutdownTaken);
    KCHECK(sendFrame(&c, 2, 2));
    kern_spawn(unblockReleaseSend, a, "unblock-send");
    KCHECK(host->ReleaseWithSendStatus(c.Id) == WKN_FAILURE);
    while (!kern_done(shutdown)) kern_sleep(1);
    KCHECK(a->ShutdownTaken && !a->Sends.Head && r.A->SendCalls == 1);
    KCHECK(claim(&next, 1) == WKN_SUCCESS);
    KCHECK(sendFrame(&next, 3, 3));
    KCHECK(host->ReleaseWithSendStatus(next.Id) == WKN_FAILURE);
    KCHECK(!a->Sends.Head && !a->Sends.Tail && !a->Sends.Queued);
    KCHECK(mpCompleteSend(r.A, WKN_SUCCESS));
    kern_quiesce();
    KCHECK(!c.Done[(ULONG_PTR)cookie(&c, 1)] && !c.Done[(ULONG_PTR)cookie(&c, 2)]);
    removeAdapter(&r, 0);
    noLeaks();
}

static void shutdownBody51(MPA *a)
{
    WKN_ADAPTER *hostAdapter = a->Handle;
    unsigned sends = a->SendCalls, requests = a->Requests, resets = a->Resets, hangs = a->Hangs;
    KCHECK(kern_irql() == PASSIVE_LEVEL && !kern_locks() && !a->Inside && !a->Halted);
    KCHECK(hostAdapter->Shutdown && hostAdapter->ShutdownTaken && !shutdownSendInside51);
    ++shutdownCalls51; shutdownInside51 = 1;
    kern_sleep(15);
    KCHECK(a->SendCalls == sends && a->Requests == requests && a->Resets == resets && a->Hangs == hangs);
    shutdownInside51 = 0; shutdownDone51 = 1;
}
static void shutdownFallbackBody51(PVOID context) { ++shutdownFallback51; shutdownBody51(context); }
static void shutdownNever51(PVOID context) { (void)context; kern_fail("registered fallback called in place of 5.1 handler"); }
static void shutdownTraffic51(void *x)
{
    RIG *r = x; CLIENT *c = &clients[0];
    while (!shutdownInside51) kern_sleep(1);
    KCHECK(sendFrame(c, 2, 2));
    KCHECK(host->Request(c->Handle, 0, OID_SPEED, &shutdownAnswer51, sizeof(shutdownAnswer51), &shutdownBytes51, &shutdownNeeded51, cookie(c, 3)) == WKN_PENDING);
    KCHECK(host->Reset(c->Handle) == WKN_PENDING);
    KCHECK(NT_SUCCESS(kern_power(r->Fdo, PowerSystemShutdown)));
    while (!shutdownDone51) kern_sleep(1);
    KCHECK(shutdownCalls51 == 1);
}
static void shutdownScenario51(int minor)
{
    RIG r; CLIENT *c = &clients[0]; int traffic, releaser, remover; unsigned sends, requests, resets, hangs;
    WKN_ADAPTER *adapter;
    defaults(); conf.Ndis51 = minor; conf.OnShutdown = shutdownBody51; conf.OnSend = shutdownSend51;
    conf.OnCancel = mpCancelNever;
    loadMiniport(); startAdapter(&r); KCHECK(claim(c, 1) == WKN_SUCCESS);
    NdisMRegisterAdapterShutdownHandler(r.A->Handle, r.A, minor ? (PVOID)shutdownNever51 : (PVOID)shutdownFallbackBody51);
    KCHECK(NT_SUCCESS(kern_power(r.Fdo, PowerSystemWorking)) && shutdownCalls51 == 0);
    shutdownSendHold51 = 1;
    KCHECK(sendFrame(c, 1, 1));
    releaser = kern_spawn(releaseShutdownSend51, r.A, "release-shutdown-send");
    while (!shutdownSendInside51) kern_point();
    traffic = kern_spawn(shutdownTraffic51, &r, "shutdown-traffic");
    KCHECK(NT_SUCCESS(kern_power(r.Fdo, PowerSystemShutdown)));
    while (!kern_done(traffic) || !kern_done(releaser)) kern_sleep(1);
    KCHECK(shutdownCalls51 == 1 && shutdownFallback51 == (unsigned)!minor);
    sends = r.A->SendCalls; requests = r.A->Requests; resets = r.A->Resets; hangs = r.A->Hangs;
    kern_sleep(2100);
    KCHECK(r.A->SendCalls == sends && r.A->Requests == requests && r.A->Resets == resets && r.A->Hangs == hangs);
    KCHECK(NT_SUCCESS(kern_power(r.Fdo, PowerSystemShutdown)) && shutdownCalls51 == 1);
    adapter = r.A->Handle;
    remover = kern_spawn(removerBody, &r, "shutdown-withdrawal");
    while (adapter->Phase != WKN_PHASE_WITHDRAWN) kern_sleep(1);
    { KIRQL old; KeRaiseIrql(DISPATCH_LEVEL, &old); while (mpCompleteSend(r.A, WKN_FAILURE)) ; KeLowerIrql(old); }
    while (!kern_done(remover)) kern_sleep(1);
    host->Release(1); noLeaks();
}
static void s51Shutdown50(void *x) { (void)x; shutdownScenario51(0); }
static void s51Shutdown51(void *x) { (void)x; shutdownScenario51(1); }
static void withdrawShutdown51(void *x)
{ RIG *r = x; KCHECK(NT_SUCCESS(kern_pnp(r->Fdo, IRP_MN_SURPRISE_REMOVAL))); }
static void s51ShutdownWithdrawn(void *x)
{
    RIG r; CLIENT *c = &clients[0]; int withdrawing;
    (void)x; defaults(); conf.Ndis51 = 1; conf.OnShutdown = shutdownBody51; conf.OnSend = slowPendSend;
    loadMiniport(); startAdapter(&r); KCHECK(claim(c, 1) == WKN_SUCCESS);
    KCHECK(sendFrame(c, 1, 1));
    while (!r.A->PendingCount) kern_sleep(1);
    withdrawing = kern_spawn(withdrawShutdown51, &r, "withdrawing");
    while (((WKN_ADAPTER *)r.A->Handle)->Admit) kern_sleep(1);
    KCHECK(NT_SUCCESS(kern_power(r.Fdo, PowerSystemShutdown)) && !shutdownCalls51);
    { KIRQL old; KeRaiseIrql(DISPATCH_LEVEL, &old); while (mpCompleteSend(r.A, WKN_FAILURE)) ; KeLowerIrql(old); }
    while (!kern_done(withdrawing)) kern_sleep(1);
    KCHECK(NT_SUCCESS(kern_power(r.Fdo, PowerSystemShutdown)) && !shutdownCalls51);
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_REMOVE_DEVICE))); host->Release(1); noLeaks();
}
static void s51ShutdownAdapters(void *x)
{
    RIG a, b;
    (void)x; defaults(); conf.Ndis51 = 1; conf.OnShutdown = shutdownBody51;
    loadMiniport(); startAdapter(&a); conf.Mac[5] ^= 1; startAdapter(&b);
    KCHECK(NT_SUCCESS(kern_power(a.Fdo, PowerSystemShutdown)) && shutdownCalls51 == 1);
    KCHECK(NT_SUCCESS(kern_power(b.Fdo, PowerSystemShutdown)) && shutdownCalls51 == 2);
    KCHECK(NT_SUCCESS(kern_power(a.Fdo, PowerSystemShutdown)) && shutdownCalls51 == 2);
    KCHECK(NT_SUCCESS(kern_power(b.Fdo, PowerSystemShutdown)) && shutdownCalls51 == 2);
    removeAdapter(&a, 0); removeAdapter(&b, 0); noLeaks();
}
static void s51ShutdownDeregistered(void *x)
{
    RIG r;
    (void)x; defaults(); loadMiniport(); startAdapter(&r);
    NdisMRegisterAdapterShutdownHandler(r.A->Handle, r.A, (PVOID)shutdownNever51);
    NdisMDeregisterAdapterShutdownHandler(r.A->Handle);
    KCHECK(NT_SUCCESS(kern_power(r.Fdo, PowerSystemShutdown)));
    KCHECK(((WKN_ADAPTER *)r.A->Handle)->ShutdownTaken && !shutdownCalls51);
    removeAdapter(&r, 0); noLeaks();
}

/* ------------------------------------------------------------ the runner */

typedef struct { const char *Name; void (*Body)(void *); unsigned Preempt, Seeds; } SCENARIO;
/* ------------------------------------------------------------ the supplicant's door (record 0036, section 3.3) */

/* The fake miniport as an 802.11 adapter: it answers the door's queries,
 * takes every set, and logs each key set and each frame given to it in one
 * order, so that the send fence shows. Its sends pend while wifiPend is set,
 * completed by the scenario. */
#define T_OID_CURRENT   0x01010102UL
#define T_OID_VENDOR    0x0001010DUL
#define T_OID_BSSID     0x0D010101UL
#define T_OID_SSID      0x0D010102UL
#define T_OID_ADD_KEY   0x0D01011DUL
#define T_OID_AUTH      0x0D010118UL
#define T_EAPOL         0x888E
static const unsigned char wifiAp[6] = { 0x00, 0x0C, 0x41, 0x11, 0x22, 0x33 };
static char wifiLog[256];                /* 'F' a frame given, 'K' a key set given */
static unsigned wifiLogged;
static int wifiPend, wifiPendSets, wifiNotWireless, wifiAddressBusy;
static ULONG wifiAuth;
static ULONG wifiPendProbe;

static void wifiNote(char c) { if (wifiLogged < sizeof(wifiLog) - 1) wifiLog[wifiLogged++] = c; }

static NST wifiSend(MPA *a, WKN_PACKET *p)
{
    (void)a; (void)p;
    wifiNote('F');
    return wifiPend ? WKN_PENDING : WKN_SUCCESS;
}

static NST wifiRequest(MPA *a, int set, ULONG oid, PVOID buffer, ULONG length, PULONG done)
{
    static const char name[] = "Test 802.11 adapter";
    if (!set) {
        if (oid == T_OID_CURRENT && wifiAddressBusy) {
            --wifiAddressBusy;
            return WKN_RESOURCES;
        }
        if (oid == OID_PERMANENT || oid == T_OID_CURRENT) {
            if (length < 6) return WKN_FAILURE;
            memcpy(buffer, a->Conf.Mac, 6);
            *done = 6;
        } else if (oid == T_OID_VENDOR) {
            ULONG n = length < sizeof(name) ? length : sizeof(name);
            memcpy(buffer, name, n);
            *done = n;
        } else if (oid == T_OID_BSSID) {
            if (wifiNotWireless) return WKN_NOT_SUPPORTED;
            if (length < 6) return WKN_FAILURE;
            memcpy(buffer, wifiAp, 6);
            *done = 6;
        } else if (oid == T_OID_AUTH) {
            if (length < 4) return WKN_FAILURE;
            memcpy(buffer, &wifiAuth, 4);
            *done = 4;
        } else {
            return WKN_NOT_SUPPORTED;
        }
        return wifiPendProbe == oid ? WKN_PENDING : WKN_SUCCESS;
    }
    if (oid == T_OID_ADD_KEY) wifiNote('K');
    if (oid == T_OID_AUTH && length >= 4) memcpy(&wifiAuth, buffer, 4);
    *done = length;
    return wifiPendSets && oid == T_OID_ADD_KEY ? WKN_PENDING : WKN_SUCCESS;
}

static void wifiDefaults(void)
{
    defaults();
    conf.OnSend = wifiSend;
    conf.OnRequest = wifiRequest;
    wifiLogged = 0;
    memset(wifiLog, 0, sizeof(wifiLog));
    wifiPend = wifiPendSets = wifiNotWireless = wifiAddressBusy = 0;
    wifiAuth = 0;
    wifiPendProbe = 0;
}

static PDEVICE_OBJECT doorDevice;

/* A control, answered at once or waited for: its reply's Result. */
static ULONG dctl(PFILE_OBJECT f, ULONG code, const void *in, ULONG inLength, void *out, ULONG outLength)
{
    ULONG_PTR info = 0;
    NTSTATUS s = kern_ioctl(doorDevice, f, code, in, inLength, out, outLength, &info);
    if (!NT_SUCCESS(s)) kern_fail("control %08lx failed %08x", (unsigned long)code, (unsigned)s);
    KCHECK(info >= sizeof(WKN_WPA_REPLY));
    return ((WKN_WPA_REPLY *)out)->Result;
}

static PFILE_OBJECT dopen(void)
{
    PFILE_OBJECT f = kern_file();
    KCHECK(kern_open(doorDevice, f, UserMode) == STATUS_SUCCESS);
    return f;
}

static void dclose(PFILE_OBJECT f)
{
    KCHECK(kern_cleanup(doorDevice, f) == STATUS_SUCCESS);
    KCHECK(kern_close(doorDevice, f) == STATUS_SUCCESS);
    KCHECK(f->FsContext == NULL);
    free(f);
}

/* A session on adapter 0: the control handle in *control, the event handle
 * in *events; its token. */
static ULONG dsession(PFILE_OBJECT *control, PFILE_OBJECT *events)
{
    WKN_WPA_OPEN_REQUEST o;
    WKN_WPA_OPEN_REPLY r;
    WKN_WPA_ATTACH_REQUEST at;
    WKN_WPA_REPLY ar;
    *control = dopen();
    *events = dopen();
    o.Adapter = 0;
    KCHECK(dctl(*control, WKN_WPA_OPEN, &o, sizeof(o), &r, sizeof(r)) == WKN_WPA_OK);
    KCHECK(r.Token != 0 && !memcmp(r.Current, conf.Mac, 6) && !memcmp(r.Permanent, conf.Mac, 6));
    at.Token = r.Token;
    KCHECK(dctl(*events, WKN_WPA_ATTACH, &at, sizeof(at), &ar, sizeof(ar)) == WKN_WPA_OK && ar.Epoch == 1);
    return r.Token;
}

typedef struct { WKN_WPA_OID_REQUEST H; unsigned char Data[64]; } DOID;
typedef struct { WKN_WPA_OID_REPLY H; unsigned char Data[64]; } DOIDR;
typedef struct { WKN_WPA_SEND_REQUEST H; unsigned char Frame[64]; } DSEND;
typedef struct { WKN_WPA_EVENT H; unsigned char Data[WKN_WPA_MAX_FRAME]; } DEVENT;

static ULONG dquery(PFILE_OBJECT f, ULONG epoch, ULONG oid, ULONG length, DOIDR *r)
{
    DOID q;
    memset(&q, 0, sizeof(q));
    q.H.Epoch = epoch;
    q.H.Oid = oid;
    q.H.Length = length;
    return dctl(f, WKN_WPA_QUERY, &q, sizeof(q.H), r, sizeof(r->H) + length);
}

static PIRP dsetStart(PFILE_OBJECT f, ULONG epoch, ULONG oid, unsigned char tag)
{
    DOID q;
    memset(&q, tag, sizeof(q));
    q.H.Epoch = epoch;
    q.H.Oid = oid;
    q.H.Length = 32;
    q.H.Reserved = 0;
    return kern_ioctl_start(doorDevice, f, WKN_WPA_SET, &q, sizeof(q.H) + 32, sizeof(WKN_WPA_OID_REPLY));
}

static ULONG dsetEnd(PIRP irp, WKN_WPA_OID_REPLY *r)
{
    ULONG_PTR info;
    KCHECK(kern_ioctl_end(irp, r, sizeof(*r), &info) == STATUS_SUCCESS && info >= sizeof(WKN_WPA_REPLY));
    return r->Reply.Result;
}

/* An EAPOL frame from the adapter's address; its sequence in *sequence. */
static ULONG dsend(PFILE_OBJECT f, ULONG epoch, unsigned char tag, ULONG *sequence)
{
    DSEND q;
    WKN_WPA_SEND_REPLY r;
    ULONG result;
    memset(&q, tag, sizeof(q));
    q.H.Epoch = epoch;
    q.H.Length = 60;
    memcpy(q.Frame, wifiAp, 6);
    memcpy(q.Frame + 6, conf.Mac, 6);
    q.Frame[12] = 0x88;
    q.Frame[13] = 0x8E;
    result = dctl(f, WKN_WPA_SEND, &q, sizeof(q.H) + 60, &r, sizeof(r));
    if (sequence) *sequence = r.Sequence;
    return result;
}

static ULONG dwait(PFILE_OBJECT events, DEVENT *e)
{
    return dctl(events, WKN_WPA_WAIT, NULL, 0, e, sizeof(*e));
}

/* Waits for the next event that is not "none", up to tries waits. */
static ULONG dnext(PFILE_OBJECT events, DEVENT *e, unsigned tries)
{
    ULONG r = WKN_WPA_NONE;
    while (tries-- && (r = dwait(events, e)) == WKN_WPA_NONE) ;
    return r;
}

/* The miniport indicates a frame of this type and a status. */
static void wifiIndicate(MPA *a, unsigned type, unsigned char tag)
{
    unsigned char f[60];
    KIRQL old;
    memset(f, tag, sizeof(f));
    memcpy(f, conf.Mac, 6);
    memcpy(f + 6, wifiAp, 6);
    f[12] = (unsigned char)(type >> 8);
    f[13] = (unsigned char)type;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    ((void (*)(PVOID, PVOID, PCHAR, PVOID, UINT, PVOID, UINT, UINT))a->Block->EthRxIndicateHandler)(
        a->Block->EthDB, NULL, (PCHAR)f, f, 14, f + 14, 46, 46);
    KeLowerIrql(old);
}

static void wifiStatus(MPA *a, NST status, PVOID buffer, UINT length)
{
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    ((void (*)(PVOID, NST, PVOID, UINT))a->Block->StatusHandler)(a->Handle, status, buffer, length);
    ((void (*)(PVOID))a->Block->StatusCompleteHandler)(a->Handle);
    KeLowerIrql(old);
}

static void wifiCompleteSend(MPA *a, NST status)
{
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    KCHECK(mpCompleteSend(a, status));
    KeLowerIrql(old);
}

static void sDoorProbeTimeout(void *arg)
{
    RIG r;
    PFILE_OBJECT f;
    struct { WKN_WPA_LIST_REPLY H; WKN_WPA_ADAPTER A; } list;
    ULONGLONG start;
    unsigned requests;
    KIRQL old;
    (void)arg;
    wifiDefaults();
    loadMiniport();
    doorDevice = kern_named("\\Device\\WkNdisWpa");
    startAdapter(&r);
    f = dopen();
    wifiPendProbe = T_OID_BSSID;
    start = kern_now();
    KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK);
    KCHECK(kern_now() - start == 5000ULL * 10000);
    KCHECK(list.H.Count == 1 && list.A.Wireless == WKN_WPA_UNKNOWN);
    KCHECK(r.A->RequestPending == 1 && r.A->RequestOid == T_OID_BSSID);

    /* A retry while the old probe is pending must return without queuing
     * another request or waiting for another deadline. */
    start = kern_now();
    requests = r.A->Requests;
    KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK);
    KCHECK(kern_now() == start && r.A->Requests == requests);

    wifiPendProbe = 0;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    KCHECK(mpCompleteRequest(r.A, WKN_SUCCESS));
    KeLowerIrql(old);
    kern_sleep(1);  /* let the host loop retire the completion */
    KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK);
    KCHECK(list.H.Count == 1 && list.A.Wireless == WKN_WPA_YES);
    KCHECK(r.A->Requests == requests + 1);
    dclose(f);
    removeAdapter(&r, 0);
    noLeaks();
}

static void completeWifiProbe(MPA *a)
{
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    KCHECK(mpCompleteRequest(a, WKN_SUCCESS));
    KeLowerIrql(old);
}

static void completeAtDeadline(void *arg)
{
    MPA *a = arg;
    kern_sleep(WKN_WPA_VXD_TIMEOUT_MS);
    KCHECK(a->RequestPending == 1 && a->RequestOid == T_OID_CURRENT);
    wifiPendProbe = 0;
    completeWifiProbe(a);
}

static void sDoorProbeRetry(void *arg)
{
    RIG r;
    PFILE_OBJECT f;
    struct { WKN_WPA_LIST_REPLY H; WKN_WPA_ADAPTER A; } list;
    WKN_WPA_OPEN_REQUEST o = {0};
    WKN_WPA_OPEN_REPLY opened;
    ULONGLONG start;
    unsigned requests;
    ULONG result;
    int completion;
    (void)arg;
    wifiDefaults();
    loadMiniport();
    doorDevice = kern_named("\\Device\\WkNdisWpa");
    startAdapter(&r);
    f = dopen();

    wifiPendProbe = T_OID_VENDOR;
    KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK);
    KCHECK(list.H.Count == 1 && !list.A.Description[0] && r.A->RequestOid == T_OID_VENDOR);
    requests = r.A->Requests;
    KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK);
    KCHECK(r.A->Requests == requests && !list.A.Description[0]);
    completeWifiProbe(r.A);
    kern_sleep(1);

    wifiPendProbe = T_OID_CURRENT;
    start = kern_now();
    KCHECK(dctl(f, WKN_WPA_OPEN, &o, sizeof(o), &opened, sizeof(opened)) == WKN_WPA_NDIS);
    KCHECK(kern_now() - start == 10000ULL * WKN_WPA_VXD_TIMEOUT_MS);
    KCHECK(r.A->RequestPending == 1 && r.A->RequestOid == T_OID_CURRENT);
    completeWifiProbe(r.A);
    kern_sleep(1);

    /* Deliver the current-address completion on the waiter's deadline.
     * Either owner may win that boundary. A fresh OPEN must succeed
     * after retirement even when the timed waiter won. */
    completion = kern_spawn(completeAtDeadline, r.A, "current-address deadline");
    result = dctl(f, WKN_WPA_OPEN, &o, sizeof(o), &opened, sizeof(opened));
    KCHECK(result == WKN_WPA_OK || result == WKN_WPA_NDIS);
    while (!kern_done(completion)) kern_sleep(1);
    if (result != WKN_WPA_OK) {
        kern_sleep(1);
        KCHECK(dctl(f, WKN_WPA_OPEN, &o, sizeof(o), &opened, sizeof(opened)) == WKN_WPA_OK);
    }
    KCHECK(opened.Token && !memcmp(opened.Current, conf.Mac, 6));
    KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK);
    KCHECK(list.H.Count == 1 && !strcmp(list.A.Description, "Test 802.11 adapter"));
    dclose(f);
    removeAdapter(&r, 0);
    noLeaks();
}

static void sDoorSetupOid(void *arg)
{
    RIG r;
    PFILE_OBJECT control, events;
    WKN_WPA_OID_REQUEST q = {1, T_OID_AUTH, 4, WKN_WPA_OID_SETUP};
    DOIDR reply;
    ULONGLONG start;
    (void)arg;
    wifiDefaults();
    loadMiniport();
    doorDevice = kern_named("\\Device\\WkNdisWpa");
    startAdapter(&r);
    dsession(&control, &events);
    KCHECK(dctl(control, WKN_WPA_QUERY, &q, sizeof(q), &reply, sizeof(reply)) == WKN_WPA_NDIS);
    KCHECK(reply.H.Reply.NdisStatus == WKN_SUCCESS && reply.H.Done == 4);

    wifiPendProbe = T_OID_AUTH;
    start = kern_now();
    KCHECK(dctl(control, WKN_WPA_QUERY, &q, sizeof(q), &reply, sizeof(reply)) == WKN_WPA_TIMED_OUT);
    KCHECK(kern_now() - start == 10000ULL * WKN_WPA_SETUP_OID_MS);
    KCHECK(r.A->RequestPending == 1 && r.A->RequestOid == T_OID_AUTH);
    dclose(events);
    dclose(control);
    completeWifiProbe(r.A);
    kern_sleep(1);
    removeAdapter(&r, 0);
    noLeaks();
}

/* The door's device and link; List; a session; the controls passed and
 * refused before the miniport; a frame sent and received beside the
 * translator, which still gets every frame; a status; the handles closed;
 * nothing left over. */
static void sDoorBasic(void *x)
{
    RIG r;
    CLIENT *c = &clients[0];
    PFILE_OBJECT f, control, events;
    struct { WKN_WPA_LIST_REPLY H; WKN_WPA_ADAPTER A[2]; } list;
    WKN_WPA_OPEN_REQUEST o;
    WKN_WPA_OPEN_REPLY orp;
    DOIDR qr;
    DEVENT e;
    ULONG seq, requests;
    unsigned i;
    (void)x;
    wifiDefaults();
    loadMiniport();
    doorDevice = kern_named("\\Device\\WkNdisWpa");
    KCHECK(doorDevice != NULL);
    KCHECK(kern_link("\\DosDevices\\WKNWPA") && !strcmp(kern_link("\\DosDevices\\WKNWPA"), "\\Device\\WkNdisWpa"));
    /* No adapter yet. */
    f = dopen();
    KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK && list.H.Total == 0 && list.H.Count == 0);
    o.Adapter = 0;
    KCHECK(dctl(f, WKN_WPA_OPEN, &o, sizeof(o), &orp, sizeof(orp)) == WKN_WPA_NO_ADAPTER);
    dclose(f);
    startAdapter(&r);
    KCHECK(claim(c, 1) == WKN_SUCCESS);
    f = dopen();
    KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK);
    KCHECK(list.H.Level == WKN_WPA_LEVEL && list.H.Total == 1 && list.H.Count == 1);
    KCHECK(list.A[0].Number == 0 && list.A[0].Wireless == WKN_WPA_YES && list.A[0].Flags == 0);
    KCHECK(!memcmp(list.A[0].Permanent, conf.Mac, 6) && !memcmp(list.A[0].Current, conf.Mac, 6));
    KCHECK(!strcmp(list.A[0].Description, "Test 802.11 adapter"));
    /* A list that holds no record still says how many. */
    KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list.H)) == WKN_WPA_OK && list.H.Total == 1 && list.H.Count == 0);
    /* A control of a session on a handle with none. */
    KCHECK(dquery(f, 1, T_OID_BSSID, 6, &qr) == WKN_WPA_NO_SESSION);
    dclose(f);
    dsession(&control, &events);
    /* The adapter has a session: a second is refused. */
    f = dopen();
    KCHECK(dctl(f, WKN_WPA_OPEN, &o, sizeof(o), &orp, sizeof(orp)) == WKN_WPA_IN_USE);
    KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK && list.A[0].Flags == WKN_WPA_ADAPTER_SESSION);
    {
        WKN_WPA_ATTACH_REQUEST at;
        WKN_WPA_REPLY ar;
        at.Token = 12345;
        KCHECK(dctl(f, WKN_WPA_ATTACH, &at, sizeof(at), &ar, sizeof(ar)) == WKN_WPA_NO_SESSION);
    }
    dclose(f);
    /* Passed and refused. */
    KCHECK(dquery(control, 1, T_OID_BSSID, 6, &qr) == WKN_WPA_NDIS && qr.H.Reply.NdisStatus == WKN_SUCCESS);
    KCHECK(qr.H.Done == 6 && !memcmp(qr.Data, wifiAp, 6) && qr.H.Reply.Epoch == 1);
    requests = r.A->Requests;
    KCHECK(dquery(control, 1, T_OID_ADD_KEY, 32, &qr) == WKN_WPA_REFUSED);     /* no key read back */
    KCHECK(dquery(control, 1, OID_MULTICAST, 12, &qr) == WKN_WPA_REFUSED);
    KCHECK(dquery(control, 1, OID_FILTER, 4, &qr) == WKN_WPA_REFUSED);
    KCHECK(dquery(control, 2, T_OID_BSSID, 6, &qr) == WKN_WPA_EPOCH_ENDED);    /* not the session's epoch */
    KCHECK(dquery(events, 1, T_OID_BSSID, 6, &qr) == WKN_WPA_WRONG_HANDLE);
    KCHECK(r.A->Requests == requests);
    {
        WKN_WPA_OID_REPLY sr;
        KCHECK(dsetEnd(dsetStart(control, 1, OID_MULTICAST, 1), &sr) == WKN_WPA_REFUSED);
        KCHECK(dsetEnd(dsetStart(control, 1, T_OID_AUTH, 0), &sr) == WKN_WPA_NDIS && sr.Reply.NdisStatus == WKN_SUCCESS);
        KCHECK(dquery(control, 1, T_OID_AUTH, 4, &qr) == WKN_WPA_NDIS && qr.H.Done == 4 && !memcmp(qr.Data, "\0\0\0\0", 4));
    }
    KCHECK(r.A->SetsOf[1] == 0 && r.A->SetsOf[0] == 0);
    /* A frame out, and its checks. */
    KCHECK(dsend(control, 1, 0x31, &seq) == WKN_WPA_OK && seq == 1);
    KCHECK(dsend(control, 1, 0x32, &seq) == WKN_WPA_OK && seq == 2);
    {
        DSEND q;
        WKN_WPA_SEND_REPLY sr;
        memset(&q, 0, sizeof(q));
        q.H.Epoch = 1;
        q.H.Length = 60;
        memcpy(q.Frame + 6, conf.Mac, 6);
        q.Frame[12] = 0x08;               /* not EAPOL */
        KCHECK(dctl(control, WKN_WPA_SEND, &q, sizeof(q.H) + 60, &sr, sizeof(sr)) == WKN_WPA_REFUSED);
        q.Frame[12] = 0x88; q.Frame[13] = 0x8E; q.Frame[11] ^= 1;   /* another source */
        KCHECK(dctl(control, WKN_WPA_SEND, &q, sizeof(q.H) + 60, &sr, sizeof(sr)) == WKN_WPA_REFUSED);
        q.Frame[11] ^= 1;
        q.H.Length = 200;                 /* longer than the input */
        KCHECK(dctl(control, WKN_WPA_SEND, &q, sizeof(q.H) + 60, &sr, sizeof(sr)) == WKN_WPA_BAD_REQUEST);
    }
    for (i = 0; i < 1000 && r.A->SentCount < 2; ++i) kern_sleep(1);
    KCHECK(r.A->SentCount == 2 && r.A->Sent[0][14] == 0x31 && r.A->Sent[1][14] == 0x32);
    /* Frames in: EAPOL to the session and the translator, another type to the translator alone. */
    wifiIndicate(r.A, 0x0800, 0x41);
    wifiIndicate(r.A, T_EAPOL, 0x42);
    KCHECK(dnext(events, &e, 3) == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_FRAME && e.H.Length == 60 && e.Data[14] == 0x42);
    for (i = 0; i < 1000 && c->Receives < 2; ++i) kern_sleep(1);
    KCHECK(c->Receives == 2);
    /* A status: the media's state latched; a media-specific one queued. */
    wifiStatus(r.A, WKN_MEDIA_CONNECT, NULL, 0);
    KCHECK(dnext(events, &e, 3) == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_STATE);
    KCHECK(e.H.State == (WKN_WPA_STATE_CONNECTED | WKN_WPA_STATE_MEDIA_CHANGED));
    {
        unsigned char b[8] = { 0, 0, 0, 0, 6, 0, 0, 0 };
        wifiStatus(r.A, 0x40010012UL, b, sizeof(b));
        KCHECK(dnext(events, &e, 3) == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_STATUS && e.H.Status == 0x40010012UL);
        KCHECK(e.H.Length == 8 && e.Data[4] == 6 && !e.H.Truncated);
    }
    for (i = 0; i < 1000 && c->Statuses < 2; ++i) kern_sleep(1);   /* the translator's come by the loop */
    KCHECK(c->Statuses == 2);
    /* A Wait on the control handle is refused; nothing more queued. */
    KCHECK(dwait(control, &e) == WKN_WPA_WRONG_HANDLE);
    KCHECK(dwait(events, &e) == WKN_WPA_NONE);
    /* A control buffer too short for its structure fails the call itself. */
    {
        ULONG_PTR info;
        unsigned char small[8];
        KCHECK(kern_ioctl(doorDevice, control, WKN_WPA_SEND, small, sizeof(small), small, sizeof(small), &info) != STATUS_SUCCESS);
        KCHECK(kern_ioctl(doorDevice, control, 0x83392480UL, NULL, 0, small, sizeof(small), &info) != STATUS_SUCCESS);
    }
    dclose(events);
    dclose(control);
    /* The adapter free again for a session. */
    dsession(&control, &events);
    dclose(control);
    KCHECK(dwait(events, &e) == WKN_WPA_ENDED);
    dclose(events);
    host->Release(1);
    removeAdapter(&r, 0);
    noLeaks();
}

/* The send fence (questions 389 and 491): a key set held behind message 4
 * until its send completes, given after it; a failed message 4 spoiling the
 * epoch's key sets; a new epoch failing what was held and joining again. */
static void sDoorFence(void *x)
{
    RIG r;
    PFILE_OBJECT control, events;
    WKN_WPA_OID_REPLY sr;
    DOIDR qr;
    PIRP key, held;
    ULONG seq;
    unsigned i;
    (void)x;
    wifiDefaults();
    loadMiniport();
    doorDevice = kern_named("\\Device\\WkNdisWpa");
    startAdapter(&r);
    dsession(&control, &events);
    wifiPend = 1;
    /* Message 4 out and pending in the miniport; the key set waits for it. */
    KCHECK(dsend(control, 1, 0x04, &seq) == WKN_WPA_OK && seq == 1);
    for (i = 0; i < 1000 && r.A->PendingCount < 1; ++i) kern_sleep(1);
    KCHECK(r.A->PendingCount == 1);
    key = dsetStart(control, 1, T_OID_ADD_KEY, 0x77);
    /* A query is held behind it too, in order; frames still go. */
    for (i = 0; i < 50; ++i) kern_sleep(1);
    KCHECK(!kern_ioctl_done(key) && strchr(wifiLog, 'K') == NULL);
    KCHECK(dsend(control, 1, 0x05, &seq) == WKN_WPA_OK && seq == 2);
    for (i = 0; i < 1000 && r.A->PendingCount < 2; ++i) kern_sleep(1);
    KCHECK(r.A->PendingCount == 2 && !kern_ioctl_done(key));
    wifiCompleteSend(r.A, WKN_SUCCESS);   /* message 4 done: the key goes */
    KCHECK(dsetEnd(key, &sr) == WKN_WPA_NDIS && sr.Reply.NdisStatus == WKN_SUCCESS);
    KCHECK(!strcmp(wifiLog, "FFK"));
    wifiCompleteSend(r.A, WKN_SUCCESS);
    /* A failed frame spoils the epoch: the key set behind it is refused and
     * never reaches the miniport, nor does a later one; queries still go. */
    KCHECK(dsend(control, 1, 0x06, &seq) == WKN_WPA_OK && seq == 3);
    for (i = 0; i < 1000 && r.A->PendingCount < 1; ++i) kern_sleep(1);
    key = dsetStart(control, 1, T_OID_ADD_KEY, 0x78);
    for (i = 0; i < 20; ++i) kern_sleep(1);
    KCHECK(!kern_ioctl_done(key));
    wifiCompleteSend(r.A, WKN_FAILURE);
    KCHECK(dsetEnd(key, &sr) == WKN_WPA_EARLIER_FAILED);
    KCHECK(dsetEnd(dsetStart(control, 1, T_OID_ADD_KEY, 0x79), &sr) == WKN_WPA_EARLIER_FAILED);
    KCHECK(dquery(control, 1, T_OID_BSSID, 6, &qr) == WKN_WPA_NDIS);
    KCHECK(!strcmp(wifiLog, "FFKF"));
    /* A held set when the epoch ends answers "epoch ended"; the new epoch's
     * frames and sets go. */
    {
        WKN_WPA_REPLY er;
        KCHECK(dctl(control, WKN_WPA_EPOCH, NULL, 0, &er, sizeof(er)) == WKN_WPA_OK && er.Epoch == 2);
        KCHECK(dsend(control, 2, 0x07, &seq) == WKN_WPA_OK && seq == 1);
        for (i = 0; i < 1000 && r.A->PendingCount < 1; ++i) kern_sleep(1);
        held = dsetStart(control, 2, T_OID_ADD_KEY, 0x7A);
        for (i = 0; i < 20; ++i) kern_sleep(1);
        KCHECK(!kern_ioctl_done(held));
        KCHECK(dctl(control, WKN_WPA_EPOCH, NULL, 0, &er, sizeof(er)) == WKN_WPA_OK && er.Epoch == 3);
        KCHECK(dsetEnd(held, &sr) == WKN_WPA_EPOCH_ENDED);
        /* The old epoch's frame fails late: the new epoch is not spoiled. */
        wifiCompleteSend(r.A, WKN_FAILURE);
        KCHECK(dsetEnd(dsetStart(control, 3, T_OID_ADD_KEY, 0x7B), &sr) == WKN_WPA_NDIS && sr.Reply.Epoch == 3);
        KCHECK(dsend(control, 2, 0x08, &seq) == WKN_WPA_EPOCH_ENDED);
    }
    KCHECK(!strcmp(wifiLog, "FFKFFK"));
    /* The session ends with a key set held: answered "ended"; the frame in
     * the miniport completes into the host's own record. */
    KCHECK(dsend(control, 3, 0x09, &seq) == WKN_WPA_OK);
    for (i = 0; i < 1000 && r.A->PendingCount < 1; ++i) kern_sleep(1);
    held = dsetStart(control, 3, T_OID_ADD_KEY, 0x7C);
    for (i = 0; i < 20; ++i) kern_sleep(1);
    KCHECK(kern_cleanup(doorDevice, control) == STATUS_SUCCESS);
    KCHECK(dsetEnd(held, &sr) == WKN_WPA_ENDED);
    wifiCompleteSend(r.A, WKN_SUCCESS);
    KCHECK(kern_close(doorDevice, control) == STATUS_SUCCESS);
    free(control);
    dclose(events);
    wifiPend = 0;
    removeAdapter(&r, 0);
    noLeaks();
}

/* A key set pending in the miniport when the session ends: its answer comes
 * later and is written to no one but its own IRP, "ended". */
static void sDoorLateSet(void *x)
{
    RIG r;
    PFILE_OBJECT control, events;
    WKN_WPA_OID_REPLY sr;
    PIRP key;
    unsigned i;
    (void)x;
    wifiDefaults();
    loadMiniport();
    doorDevice = kern_named("\\Device\\WkNdisWpa");
    startAdapter(&r);
    dsession(&control, &events);
    wifiPendSets = 1;
    key = dsetStart(control, 1, T_OID_ADD_KEY, 0x55);
    for (i = 0; i < 1000 && !r.A->RequestPending; ++i) kern_sleep(1);
    KCHECK(r.A->RequestPending == 2 && !kern_ioctl_done(key));
    KCHECK(kern_cleanup(doorDevice, control) == STATUS_SUCCESS);
    KCHECK(!kern_ioctl_done(key));
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        KCHECK(mpCompleteRequest(r.A, WKN_SUCCESS));
        KeLowerIrql(old);
    }
    KCHECK(dsetEnd(key, &sr) == WKN_WPA_ENDED);
    KCHECK(kern_close(doorDevice, control) == STATUS_SUCCESS);
    free(control);
    dclose(events);
    /* A key set pending in the miniport when the epoch ends: its answer is
     * marked as of an ended epoch, and the new epoch's set goes after it. */
    dsession(&control, &events);
    key = dsetStart(control, 1, T_OID_ADD_KEY, 0x56);
    for (i = 0; i < 1000 && !r.A->RequestPending; ++i) kern_sleep(1);
    KCHECK(r.A->RequestPending == 2);
    {
        WKN_WPA_REPLY er;
        PIRP next;
        KCHECK(dctl(control, WKN_WPA_EPOCH, NULL, 0, &er, sizeof(er)) == WKN_WPA_OK && er.Epoch == 2);
        next = dsetStart(control, 2, T_OID_AUTH, 0);
        for (i = 0; i < 20; ++i) kern_sleep(1);
        KCHECK(!kern_ioctl_done(next));
        {
            KIRQL old;
            KeRaiseIrql(DISPATCH_LEVEL, &old);
            KCHECK(mpCompleteRequest(r.A, WKN_SUCCESS));
            KeLowerIrql(old);
        }
        KCHECK(dsetEnd(key, &sr) == WKN_WPA_EPOCH_ENDED && sr.Reply.NdisStatus == WKN_SUCCESS);
        KCHECK(dsetEnd(next, &sr) == WKN_WPA_NDIS && sr.Reply.Epoch == 2);
    }
    dclose(events);
    dclose(control);
    removeAdapter(&r, 0);
    noLeaks();
}

/* Waits: "none" after its second with nothing, completed by a frame that
 * comes while it waits, cancelled, ended by the control handle's cleanup and
 * by its own handle's; one at a time. */
static void sDoorWait(void *x)
{
    RIG r;
    PFILE_OBJECT control, events;
    DEVENT e;
    ULONG_PTR info;
    PIRP w, w2;
    ULONGLONG t0;
    (void)x;
    wifiDefaults();
    loadMiniport();
    doorDevice = kern_named("\\Device\\WkNdisWpa");
    startAdapter(&r);
    dsession(&control, &events);
    t0 = kern_now();
    KCHECK(dwait(events, &e) == WKN_WPA_NONE);
    KCHECK(kern_now() - t0 >= 900);
    /* A frame while it waits. */
    w = kern_ioctl_start(doorDevice, events, WKN_WPA_WAIT, NULL, 0, sizeof(e));
    kern_sleep(10);
    KCHECK(!kern_ioctl_done(w));
    /* A second Wait meanwhile answers "none" at once. */
    w2 = kern_ioctl_start(doorDevice, events, WKN_WPA_WAIT, NULL, 0, sizeof(e));
    KCHECK(kern_ioctl_end(w2, &e, sizeof(e), &info) == STATUS_SUCCESS && e.H.Reply.Result == WKN_WPA_NONE);
    wifiIndicate(r.A, T_EAPOL, 0x61);
    KCHECK(kern_ioctl_end(w, &e, sizeof(e), &info) == STATUS_SUCCESS);
    KCHECK(e.H.Reply.Result == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_FRAME && info == sizeof(e.H) + 60);
    /* Cancelled. */
    w = kern_ioctl_start(doorDevice, events, WKN_WPA_WAIT, NULL, 0, sizeof(e));
    kern_sleep(10);
    kern_cancel(w);
    KCHECK(kern_ioctl_end(w, &e, sizeof(e), &info) == STATUS_CANCELLED);
    /* An output too short for an event and a frame fails the call. */
    KCHECK(kern_ioctl(doorDevice, events, WKN_WPA_WAIT, NULL, 0, &e, sizeof(e.H), &info) != STATUS_SUCCESS);
    /* Ended by the control handle's cleanup. */
    w = kern_ioctl_start(doorDevice, events, WKN_WPA_WAIT, NULL, 0, sizeof(e));
    kern_sleep(10);
    KCHECK(!kern_ioctl_done(w));
    KCHECK(kern_cleanup(doorDevice, control) == STATUS_SUCCESS);
    KCHECK(kern_ioctl_end(w, &e, sizeof(e), &info) == STATUS_SUCCESS && e.H.Reply.Result == WKN_WPA_ENDED);
    KCHECK(kern_close(doorDevice, control) == STATUS_SUCCESS);
    free(control);
    dclose(events);
    /* Ended by its own handle's cleanup. */
    dsession(&control, &events);
    w = kern_ioctl_start(doorDevice, events, WKN_WPA_WAIT, NULL, 0, sizeof(e));
    kern_sleep(10);
    KCHECK(kern_cleanup(doorDevice, events) == STATUS_SUCCESS);
    KCHECK(kern_ioctl_end(w, &e, sizeof(e), &info) == STATUS_SUCCESS && e.H.Reply.Result == WKN_WPA_ENDED);
    KCHECK(kern_close(doorDevice, events) == STATUS_SUCCESS);
    free(events);
    dclose(control);
    removeAdapter(&r, 0);
    noLeaks();
}

/* Waits and frames racing: many frames indicated while the event thread
 * waits, every one told, in order, or counted lost. */
static void doorIndicator(void *x)
{
    MPA *a = x;
    unsigned i;
    for (i = 0; i < 40; ++i) { wifiIndicate(a, T_EAPOL, (unsigned char)i); kern_sleep(kern_random(3)); }
}

static void sDoorRace(void *x)
{
    RIG r;
    PFILE_OBJECT control, events;
    DEVENT e;
    int t;
    unsigned seen = 0, lost = 0, last = 0, tries = 0;
    (void)x;
    wifiDefaults();
    loadMiniport();
    doorDevice = kern_named("\\Device\\WkNdisWpa");
    startAdapter(&r);
    dsession(&control, &events);
    t = kern_spawn(doorIndicator, r.A, "indicator");
    while ((seen + lost < 40) && tries++ < 400) {
        ULONG res = dwait(events, &e);
        if (res == WKN_WPA_NONE) continue;
        KCHECK(res == WKN_WPA_OK);
        if (e.H.Kind == WKN_WPA_EVENT_STATE) { lost += e.H.LostFrames; continue; }
        KCHECK(e.H.Kind == WKN_WPA_EVENT_FRAME);
        KCHECK(!seen || e.Data[14] > last);
        last = e.Data[14];
        ++seen;
    }
    KCHECK(seen + lost == 40);
    while (!kern_done(t)) kern_sleep(1);
    dclose(events);
    dclose(control);
    removeAdapter(&r, 0);
    noLeaks();
}

/* Question 388: a user-mode caller without SeTcbPrivilege is refused; a
 * kernel-mode one is not asked. */
static void sDoorPrivilege(void *x)
{
    PFILE_OBJECT f = kern_file();
    (void)x;
    wifiDefaults();
    loadMiniport();
    doorDevice = kern_named("\\Device\\WkNdisWpa");
    kern_set_privilege(0);
    KCHECK(kern_open(doorDevice, f, UserMode) == (NTSTATUS)0xC0000061L && f->FsContext == NULL);
    KCHECK(kern_open(doorDevice, f, KernelMode) == STATUS_SUCCESS && f->FsContext != NULL);
    dclose(f);
    kern_set_privilege(1);
    noLeaks();
}

/* The adapter withdrawn under the session and given back by its address:
 * the session told both, its controls answering "withdrawn" between; a frame
 * and a key set out at the withdrawal settled; then a new epoch on the
 * adapter that came back. A second adapter of another address is not given
 * to it. */
static void doorFailer(void *x)
{
    MPA *a = x;
    kern_sleep(5);
    while (a->PendingCount) wifiCompleteSend(a, WKN_FAILURE);
}

static void sDoorReturn(void *x)
{
    RIG r, r2, r3;
    PFILE_OBJECT control, events;
    DEVENT e;
    DOIDR qr;
    WKN_WPA_OID_REPLY sr;
    PIRP key;
    ULONG seq;
    unsigned i;
    int t, surprise = (int)kern_random(2);
    (void)x;
    wifiDefaults();
    loadMiniport();
    doorDevice = kern_named("\\Device\\WkNdisWpa");
    startAdapter(&r);
    dsession(&control, &events);
    wifiPend = 1;
    KCHECK(dsend(control, 1, 0x04, &seq) == WKN_WPA_OK);
    for (i = 0; i < 1000 && r.A->PendingCount < 1; ++i) kern_sleep(1);
    key = dsetStart(control, 1, T_OID_ADD_KEY, 0x33);
    for (i = 0; i < 20; ++i) kern_sleep(1);
    KCHECK(!kern_ioctl_done(key));
    /* The miniport fails the frame it holds once the removal has begun, as
     * one whose lower edge is gone does; the removal waits for it. */
    t = kern_spawn(doorFailer, r.A, "failer");
    KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, surprise ? IRP_MN_SURPRISE_REMOVAL : IRP_MN_REMOVE_DEVICE)));
    while (!kern_done(t)) kern_sleep(1);
    wifiPend = 0;
    KCHECK(dsetEnd(key, &sr) == WKN_WPA_EARLIER_FAILED || sr.Reply.Result == WKN_WPA_WITHDRAWN);
    KCHECK(dnext(events, &e, 3) == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_STATE);
    KCHECK((e.H.State & WKN_WPA_STATE_WITHDRAWN) && (e.H.State & WKN_WPA_STATE_ASSOC_LOST));
    KCHECK(dquery(control, 1, T_OID_BSSID, 6, &qr) == WKN_WPA_WITHDRAWN);
    KCHECK(dsend(control, 1, 0x05, &seq) == WKN_WPA_WITHDRAWN);
    if (surprise) KCHECK(NT_SUCCESS(kern_pnp(r.Fdo, IRP_MN_REMOVE_DEVICE)));
    KCHECK(r.A->Halts == 1);
    /* Another address: not the session's. */
    conf.Mac[5] ^= 0x01;
    startAdapter(&r2);
    KCHECK(dwait(events, &e) == WKN_WPA_NONE);
    KCHECK(dquery(control, 1, T_OID_BSSID, 6, &qr) == WKN_WPA_WITHDRAWN);
    /* The same address back. */
    conf.Mac[5] ^= 0x01;
    startAdapter(&r3);
    KCHECK(dnext(events, &e, 3) == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_STATE);
    KCHECK((e.H.State & WKN_WPA_STATE_RETURNED) && !(e.H.State & WKN_WPA_STATE_WITHDRAWN));
    {
        WKN_WPA_REPLY er;
        KCHECK(dctl(control, WKN_WPA_EPOCH, NULL, 0, &er, sizeof(er)) == WKN_WPA_OK && er.Epoch == 2);
    }
    KCHECK(dquery(control, 2, T_OID_BSSID, 6, &qr) == WKN_WPA_NDIS && qr.H.Reply.NdisStatus == WKN_SUCCESS);
    KCHECK(dsend(control, 2, 0x06, &seq) == WKN_WPA_OK && seq == 1);
    KCHECK(dsetEnd(dsetStart(control, 2, T_OID_ADD_KEY, 0x34), &sr) == WKN_WPA_NDIS);
    for (i = 0; i < 1000 && r3.A->SentCount < 1; ++i) kern_sleep(1);
    KCHECK(r3.A->SentCount == 1 && r3.A->Sent[0][14] == 0x06);
    dclose(events);
    dclose(control);
    removeAdapter(&r2, 0);
    removeAdapter(&r3, 0);
    noLeaks();
}

/* A reset under the session: its start and end told, latched across two
 * waits; a frame the reset abandons spoils its epoch. */
static NST hangOnce(MPA *a, PBOOLEAN addressing) { (void)a; *addressing = FALSE; return WKN_SUCCESS; }
static int doorHang;
static BOOLEAN hangWhenAsked(MPA *a) { (void)a; if (doorHang) { doorHang = 0; return TRUE; } return FALSE; }

static void sDoorReset(void *x)
{
    RIG r;
    PFILE_OBJECT control, events;
    DEVENT e;
    WKN_WPA_OID_REPLY sr;
    PIRP key;
    ULONG seq;
    unsigned i;
    (void)x;
    wifiDefaults();
    conf.OnReset = hangOnce;
    conf.OnHang = hangWhenAsked;
    loadMiniport();
    doorDevice = kern_named("\\Device\\WkNdisWpa");
    startAdapter(&r);
    dsession(&control, &events);
    wifiPend = 1;
    KCHECK(dsend(control, 1, 0x04, &seq) == WKN_WPA_OK);
    for (i = 0; i < 1000 && r.A->PendingCount < 1; ++i) kern_sleep(1);
    key = dsetStart(control, 1, T_OID_ADD_KEY, 0x21);
    for (i = 0; i < 20; ++i) kern_sleep(1);
    KCHECK(!kern_ioctl_done(key));
    doorHang = 1;
    for (i = 0; i < 10000 && !r.A->Resets; ++i) kern_sleep(1);
    KCHECK(r.A->Resets == 1);
    /* The reset settled the frame as aborted: the key set is refused. */
    KCHECK(dsetEnd(key, &sr) == WKN_WPA_EARLIER_FAILED);
    KCHECK(dnext(events, &e, 3) == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_STATE);
    {
        ULONG st = e.H.State;
        /* Both ends may come in one state or in two. */
        if (!(st & WKN_WPA_STATE_RESET_ENDED)) {
            KCHECK(dnext(events, &e, 3) == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_STATE);
            st |= e.H.State;
        }
        KCHECK((st & WKN_WPA_STATE_RESET_BEGUN) && (st & WKN_WPA_STATE_RESET_ENDED) && (st & WKN_WPA_STATE_ASSOC_LOST));
    }
    wifiCompleteSend(r.A, WKN_SUCCESS);   /* the miniport's late completion of the abandoned frame */
    wifiPend = 0;
    {
        WKN_WPA_REPLY er;
        KCHECK(dctl(control, WKN_WPA_EPOCH, NULL, 0, &er, sizeof(er)) == WKN_WPA_OK && er.Epoch == 2);
    }
    KCHECK(dsetEnd(dsetStart(control, 2, T_OID_ADD_KEY, 0x22), &sr) == WKN_WPA_NDIS);
    dclose(events);
    dclose(control);
    removeAdapter(&r, 0);
    noLeaks();
}

/* An adapter that answers no 802.11 OID is listed as no 802.11 adapter. */
static void sDoorNotWireless(void *x)
{
    RIG r;
    PFILE_OBJECT f;
    struct { WKN_WPA_LIST_REPLY H; WKN_WPA_ADAPTER A[1]; } list;
    (void)x;
    wifiDefaults();
    wifiNotWireless = 1;
    loadMiniport();
    doorDevice = kern_named("\\Device\\WkNdisWpa");
    startAdapter(&r);
    f = dopen();
    KCHECK(dctl(f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list)) == WKN_WPA_OK && list.H.Count == 1);
    KCHECK(list.A[0].Wireless == WKN_WPA_NO);
    dclose(f);
    removeAdapter(&r, 0);
    noLeaks();
}

/* Recovery and loss: the current address not answered at first, an Open
 * then failing and the next one asking again and taking it; an EAPOL frame
 * the host has no pool for, counted lost and the association taken as lost;
 * a status the host has no pool for given to the session all the same, and a
 * connect then a disconnect without pool ending disconnected; and a
 * key set queued in the host behind another when the epoch ends, failed at
 * once, not when the miniport reaches it (question 491). */
static void sDoorRecover(void *x)
{
    RIG r;
    PFILE_OBJECT control, events;
    WKN_WPA_OPEN_REQUEST o;
    WKN_WPA_OPEN_REPLY orp;
    WKN_WPA_ATTACH_REQUEST at;
    WKN_WPA_REPLY ar;
    WKN_WPA_OID_REPLY sr;
    DEVENT e;
    PIRP key, queued;
    unsigned i;
    (void)x;
    wifiDefaults();
    loadMiniport();
    doorDevice = kern_named("\\Device\\WkNdisWpa");
    startAdapter(&r);
    wifiAddressBusy = 1;
    control = dopen();
    o.Adapter = 0;
    KCHECK(dctl(control, WKN_WPA_OPEN, &o, sizeof(o), &orp, sizeof(orp)) == WKN_WPA_NDIS);
    KCHECK(dctl(control, WKN_WPA_OPEN, &o, sizeof(o), &orp, sizeof(orp)) == WKN_WPA_OK);
    KCHECK(!memcmp(orp.Current, conf.Mac, 6));
    events = dopen();
    at.Token = orp.Token;
    KCHECK(dctl(events, WKN_WPA_ATTACH, &at, sizeof(at), &ar, sizeof(ar)) == WKN_WPA_OK);
    /* A frame with no pool. */
    kern_fail_pool_after(1);
    wifiIndicate(r.A, T_EAPOL, 0x71);
    KCHECK(dnext(events, &e, 3) == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_STATE);
    KCHECK((e.H.State & WKN_WPA_STATE_ASSOC_LOST) && e.H.LostFrames == 1);
    /* A status with no pool. */
    {
        unsigned char b[4] = { 9, 0, 0, 0 };
        kern_fail_pool_after(1);
        wifiStatus(r.A, 0x40010012UL, b, sizeof(b));
        KCHECK(dnext(events, &e, 3) == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_STATUS && e.Data[0] == 9);
    }
    /* A connect queued for the translators, then a disconnect the host has no
     * pool for: the session ends disconnected, in the order indicated. */
    wifiStatus(r.A, WKN_MEDIA_CONNECT, NULL, 0);
    kern_fail_pool_after(1);
    wifiStatus(r.A, WKN_MEDIA_DISCONNECT, NULL, 0);
    for (i = 0; i < 50; ++i) kern_sleep(1);
    KCHECK(dnext(events, &e, 3) == WKN_WPA_OK && e.H.Kind == WKN_WPA_EVENT_STATE);
    KCHECK((e.H.State & WKN_WPA_STATE_MEDIA_CHANGED) && !(e.H.State & WKN_WPA_STATE_CONNECTED));
    /* A set queued in the host when the epoch ends. */
    wifiPendSets = 1;
    key = dsetStart(control, 1, T_OID_ADD_KEY, 0x41);
    for (i = 0; i < 1000 && !r.A->RequestPending; ++i) kern_sleep(1);
    KCHECK(r.A->RequestPending == 2);
    queued = dsetStart(control, 1, T_OID_AUTH, 0);
    for (i = 0; i < 20; ++i) kern_sleep(1);
    KCHECK(!kern_ioctl_done(queued));
    KCHECK(dctl(control, WKN_WPA_EPOCH, NULL, 0, &ar, sizeof(ar)) == WKN_WPA_OK && ar.Epoch == 2);
    KCHECK(kern_ioctl_done(queued) && dsetEnd(queued, &sr) == WKN_WPA_EPOCH_ENDED);
    KCHECK(r.A->RequestPending == 2 && !kern_ioctl_done(key));
    {
        KIRQL old;
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        KCHECK(mpCompleteRequest(r.A, WKN_SUCCESS));
        KeLowerIrql(old);
    }
    KCHECK(dsetEnd(key, &sr) == WKN_WPA_EPOCH_ENDED);
    wifiPendSets = 0;
    KCHECK(dsetEnd(dsetStart(control, 2, T_OID_AUTH, 0), &sr) == WKN_WPA_NDIS);
    dclose(events);
    dclose(control);
    removeAdapter(&r, 0);
    noLeaks();
}

static WK_DIAG_TABLE hostedDiag;
static int malformedBss;
VOID NTAPI WkNdisBindDiag(WK_DIAG_PUBLISH);

static VOID NTAPI publishHostedDiag(ULONG operation, WK_DIAG_TICKET *ticket,
    const WK_DIAG_ROW *row, ULONG refreshTick)
{
    WkDiagPublish(&hostedDiag, operation, ticket, row, refreshTick);
}

static NST hostedBss(MPA *a, int set, ULONG oid, PVOID buffer, ULONG length, PULONG done)
{
    UCHAR *bss = buffer;
    if (!set && oid == OID_PERMANENT && length >= 6) {
        memcpy(buffer, a->Conf.Mac, 6);
        *done = 6;
    } else if (!set && oid == WKN_OID_802_11_BSSID_LIST && length >= 108) {
        memset(bss, 0, 108);
        bss[0] = 1;
        bss[4] = malformedBss ? 103 : 104;
        *done = 108;
    }
    return WKN_SUCCESS;
}

static void hostedDiagScenario(void *unused)
{
    RIG r;
    CLIENT *client = &clients[0];
    UCHAR bss[108];
    WK_DIAG_REPLY reply;
    WK_DIAG_REQUEST snapshot = {sizeof(snapshot), WK_DIAG_VERSION};
    (void)unused;

    defaults();
    conf.OnRequest = hostedBss;
    WkNdisBindDiag(publishHostedDiag);
    loadMiniport();
    startAdapter(&r);
    KCHECK(claim(client, 1) == WKN_SUCCESS);

    malformedBss = 1;
    KCHECK(request(client, 1, 0, WKN_OID_802_11_BSSID_LIST, bss, sizeof(bss)));
    KCHECK(awaitDone(client, 1, 1000));
    KCHECK(WkDiagFill(&hostedDiag, 0, 0, &snapshot, sizeof(snapshot), &reply, sizeof(reply)) == WK_DIAG_OK);
    KCHECK(reply.Count == 1 && !(reply.Rows[0].Valid & WK_DIAG_BSS_COUNT));

    malformedBss = 0;
    KCHECK(request(client, 2, 0, WKN_OID_802_11_BSSID_LIST, bss, sizeof(bss)));
    KCHECK(awaitDone(client, 2, 1000));
    KCHECK(WkDiagFill(&hostedDiag, 0, 0, &snapshot, sizeof(snapshot), &reply, sizeof(reply)) == WK_DIAG_OK);
    KCHECK(reply.Count == 1 && (reply.Rows[0].Valid & WK_DIAG_BSS_COUNT) && reply.Rows[0].BssCount == 1);

    host->Release(1);
    removeAdapter(&r, 0);
    KCHECK(!hostedDiag.Entries[0].Generation && !hostedDiag.Omitted);
    noLeaks();
}

static void s51CopySendCompleteInfo(void *x)
{
    PVOID pool, *from, *to;
    WKN_PACKET *p, *q;
    NST status;
    UINT i;
    (void)x;
    NdisAllocatePacketPool(&status, &pool, 2, 4); KCHECK(status == WKN_SUCCESS);
    NdisAllocatePacket(&status, &p, pool); KCHECK(status == WKN_SUCCESS);
    NdisAllocatePacket(&status, &q, pool); KCHECK(status == WKN_SUCCESS);
    from = (PVOID *)((PUCHAR)oobOf(p) + sizeof(WKN_PACKET_OOB));
    to = (PVOID *)((PUCHAR)oobOf(q) + sizeof(WKN_PACKET_OOB));
    for (i = 0; i < 10; ++i) {
        from[i] = (PVOID)(ULONG_PTR)(i + 100);
        to[i] = (PVOID)(ULONG_PTR)(i + 200);
    }
    CALL51(void, NdisIMCopySendCompletePerPacketInfo, (WKN_PACKET *, WKN_PACKET *), (q, p));
    for (i = 0; i < 10; ++i) {
        KCHECK(to[i] == (PVOID)(ULONG_PTR)(i + (i == 2 ? 100 : 200)));
        KCHECK(from[i] == (PVOID)(ULONG_PTR)(i + 100));
    }
    NdisFreePacket(p); NdisFreePacket(q); NdisFreePacketPool(pool);
    noLeaks();
}

/* No filter can exist here, so null filter and buffer pointers are safe. */
struct _ARC_FILTER;
struct _X_FILTER;

static void s51ArcReceive(void *x)
{
    (void)x;
    CALL51(void, ArcFilterDprIndicateReceive, (struct _ARC_FILTER *, PUCHAR, PUCHAR, UINT),
        (NULL, NULL, NULL, 8));
    noLeaks();
}

static void s51ArcComplete(void *x)
{
    (void)x;
    CALL51(void, ArcFilterDprIndicateReceiveComplete, (struct _ARC_FILTER *), (NULL));
    noLeaks();
}

static void s51FddiReceive(void *x)
{
    (void)x;
    CALL51(void, FddiFilterDprIndicateReceive,
        (struct _X_FILTER *, PVOID, PCHAR, UINT, PVOID, UINT, PVOID, UINT, UINT),
        (NULL, NULL, NULL, 6, NULL, 13, NULL, 8, 16));
    noLeaks();
}

static void s51FddiComplete(void *x)
{
    (void)x;
    CALL51(void, FddiFilterDprIndicateReceiveComplete, (struct _X_FILTER *), (NULL));
    noLeaks();
}

static void s51TrReceive(void *x)
{
    (void)x;
    CALL51(void, TrFilterDprIndicateReceive,
        (struct _X_FILTER *, PVOID, PVOID, UINT, PVOID, UINT, UINT),
        (NULL, NULL, NULL, 14, NULL, 8, 16));
    noLeaks();
}

static void s51TrComplete(void *x)
{
    (void)x;
    CALL51(void, TrFilterDprIndicateReceiveComplete, (struct _X_FILTER *), (NULL));
    noLeaks();
}

static const SCENARIO scenarios[] = {
    { "hosted-diagnostic-bss", hostedDiagScenario, 35, 0 },
    { "ndis51-strings", s51Strings, 35, 0 },
    { "ndis51-lists", s51Lists, 35, 0 },
    { "ndis51-read-write-lock", s51ReadWrite, 35, 0 },
    { "ndis51-block-pools", s51Blocks, 35, 0 },
    { "ndis51-packets", s51Packets, 35, 0 },
    { "ndis51-copy-send-info", s51CopySendInfo, 35, 0 },
    { "ndis51-cancel-binding", s51CancelBinding, 35, 0 },
    { "ndis51-cancel-reset", s51CancelReset, 35, 0 },
    { "ndis51-cancel-queued", s51CancelQueued, 35, 0 },
    { "ndis51-cancel-resources", s51CancelResources, 35, 0 },
    { "ndis51-cancel-shutdown-release", s51CancelShutdownRelease, 35, 0 },
    { "ndis51-cancel-null", s51CancelNull, 35, 0 },
    { "ndis51-cancel-version", s51CancelVersion, 35, 0 },
    { "ndis51-buffers", s51Buffers, 35, 0 },
    { "ndis51-general", s51General, 35, 0 },
    { "ndis51-completions", s51Completions, 35, 0 },
    { "ndis51-config-log", s51ConfigLog, 35, 0 },
    { "miniport-error-log", sErrorLog, 0, 1 },
    { "ndis51-hardware", s51Hardware, 35, 0 },
    { "ndis51-timer-ordinary", s51TimerOrdinary, 35, 0 },
    { "ndis51-timer-miniport", s51TimerMiniport, 35, 0 },
    { "ndis51-shutdown-adapters", s51ShutdownAdapters, 35, 0 },
    { "ndis51-shutdown-50", s51Shutdown50, 35, 0 },
    { "ndis51-shutdown-51", s51Shutdown51, 35, 0 },
    { "ndis51-shutdown-withdrawn", s51ShutdownWithdrawn, 35, 0 },
    { "ndis51-shutdown-deregistered", s51ShutdownDeregistered, 35, 0 },

    { "basic", sBasic, 20, 4 },
    { "registration", sRegistration, 0, 1 },
    { "send-completion-race", sSendRace, 35, 0 },
    { "deserialized-resources", sDeserializedResources, 20, 4 },
    { "serialized-handlers", sSerialized, 30, 0 },
    { "removal-race", sRemovalRace, 35, 0 },
    { "transfers", sTransfers, 35, 0 },
    { "indications-deserialized", sIndicationsDeserialized, 35, 0 },
    { "indications-serialized", sIndicationsSerialized, 35, 0 },
    { "reclaim", sReclaim, 20, 4 },
    { "timers", sTimers, 0, 1 },
    { "packets-memory", sPacketsMemory, 0, 1 },
    { "configuration", sConfiguration, 0, 1 },
    { "NetCfgInstanceId supplied", sNetCfgSupply, 0, 1 },
    { "anchor", sAnchor, 0, 1 },
    { "stale-handle", sStaleHandle, 35, 0 },
    { "resources-after-withdrawal", sResourcesWithdrawn, 35, 0 },
    { "resources-wakeup", sResourcesWakeup, 50, 0 },
    { "reset-reservation", sResetReservation, 35, 0 },
    { "reset-suspends", sResetSuspends, 20, 4 },
    { "addressing-reset", sAddressingReset, 20, 4 },
    { "addressing-failures", sAddressingFailures, 20, 4 },
    { "time-outs", sTimeouts, 20, 4 },
    { "timer-no-record", sTimerNoRecord, 30, 0 },
    { "owner", sOwner, 20, 4 },
    { "ordering", sOrdering, 60, 400 },
    { "lifecycle", sLifecycle, 20, 4 },
    { "send-packets-race", sSendRacePackets, 35, 0 },
    { "send-packets-deserialized-resources", sDeserializedResourcesPackets, 20, 4 },
    { "send-packets-lifecycle", sLifecyclePackets, 20, 4 },
    { "returned-alone", sReturnedAlone, 35, 0 },
    { "returned-then-withdrawn", sReturnedThenWithdrawn, 35, 0 },
    { "address-read", sAddressRead, 20, 4 },
    { "claim-again", sClaimAgain, 0, 1 },
    { "stop-restart", sStopRestart, 20, 4 },
    { "pci-hardware", sPciHardware, 35, 0 },
    { "pci-dma", sPciDma, 35, 0 },
    { "isa-dma", sIsaDma, 35, 0 },
    { "pci-interrupt", sPciInterrupt, 35, 0 },
    { "pci-interrupt-reset", sPciInterruptReset, 35, 0 },
    { "pci-interrupt-during", sPciInterruptDuring, 35, 0 },
    { "pci-reset-in-address-read", sPciResetInAddressRead, 35, 0 },
    { "pci-surprise-drain", sPciSurpriseDrain, 35, 0 },
    { "pci-retire-interrupt", sPciRetireInterrupt, 35, 0 },
    { "pci-retire-callback", sPciRetireCallback, 35, 0 },
    { "pci-retire-isr", sPciRetireIsr, 35, 0 },
    { "pci-retire-after-quiet", sPciRetireAfterQuiet, 35, 0 },
    { "pci-retire-deregistered", sPciRetireDeregistered, 35, 0 },
    { "pci-deregister-twice", sPciDeregisterTwice, 35, 0 },
    { "pci-halt-frees-context", sPciHaltFreesContext, 35, 0 },
    { "pci-halt-after-handle", sPciHaltAfterHandle, 35, 0 },
#ifdef WKN_PCI_TRACE
    { "pci-trace-record", sPciTraceRecord, 35, 0 },
    { "pci-trace-long", sPciTraceLong, 35, 0 },
    { "pci-trace-commit", sPciTraceCommit, 35, 0 },
    { "pci-trace-stale", sPciTraceStale, 35, 0 },
    { "pci-trace-rollover", sPciTraceRollover, 35, 0 },
    { "pci-trace-device", sPciTraceDevice, 35, 0 },
#endif
    { "rdcutnet-shape", sUtnetShape, 30, 0 },
    { "win95-nodes", sWin95Nodes, 20, 4 },
    { "system-time", sSystemTime, 0, 1 },
    { "periodic-timer", sPeriodicTimer, 20, 4 },
    { "periodic-race", sPeriodicRace, 35, 0 },
    { "files", sFiles, 0, 1 },
    { "config-subkey", sSubkey, 0, 1 },
    { "ndis6-keyword", sNdis6Keyword, 0, 1 },
    { "control-device", sControlDevice, 0, 1 },
    { "other-names", sOtherNames, 0, 1 },
    { "ndis51-interlocked", s51Interlocked, 50, 0 },
    { "ndis51", sNdis51, 35, 0 },
    { "ndis51-no-surprise", sNdis51NoSurprise, 20, 4 },
    { "ndis51-orderly", sNdis51Orderly51, 20, 4 },
    { "ndis50-long-characteristics", sNdis51Orderly50, 20, 4 },
    { "max-level", sMaxLevel, 0, 1 },
    { "boot-levels", sBootLevels, 0, 1 },
    { "door-basic", sDoorBasic, 20, 4 },
    { "door-probe-timeout", sDoorProbeTimeout, 20, 2 },
    { "door-probe-retry", sDoorProbeRetry, 20, 2 },
    { "door-setup-oid", sDoorSetupOid, 20, 2 },
    { "door-fence", sDoorFence, 35, 0 },
    { "door-late-set", sDoorLateSet, 20, 4 },
    { "door-wait", sDoorWait, 20, 4 },
    { "door-race", sDoorRace, 35, 0 },
    { "door-privilege", sDoorPrivilege, 0, 1 },
    { "door-return", sDoorReturn, 35, 0 },
    { "door-reset", sDoorReset, 20, 4 },
    { "door-not-wireless", sDoorNotWireless, 0, 1 },
    { "door-recover", sDoorRecover, 0, 1 },
    { "ndis51-copy-send-complete-info", s51CopySendCompleteInfo, 0, 1 },
    { "ndis51-arc-receive", s51ArcReceive, 0, 1 },
    { "ndis51-arc-complete", s51ArcComplete, 0, 1 },
    { "ndis51-fddi-receive", s51FddiReceive, 0, 1 },
    { "ndis51-fddi-complete", s51FddiComplete, 0, 1 },
    { "ndis51-tr-receive", s51TrReceive, 0, 1 },
    { "ndis51-tr-complete", s51TrComplete, 0, 1 },
};

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path);

static int check386Startup(unsigned processors)
{
    int status;
    pid_t child = fork();

    if (child < 0) return 0;
    if (child == 0) {
        NTSTATUS expected = processors == 1 ? STATUS_SUCCESS : STATUS_NOT_SUPPORTED;
        LONG value = 15;
        UCHAR first, second;

        kern_interlock_cpu(0, processors);
        if (DriverEntry(NULL, NULL) != expected || DriverEntry(NULL, NULL) != expected ||
            kern_interlock_probes() != 1) _exit(1);
        if (processors != 1) {
            _exit(kern_logged("host: interlocked operation on a multiprocessor 386 not supported") != 1 ||
                  kern_interlock_saves() != 0);
        }

        if (NdisInterlockedIncrement(&value) != 16 || value != 16 ||
            NdisInterlockedDecrement(&value) != 15 || value != 15) _exit(1);
        first = CALL51(UCHAR, NdisGeneratePartialCancelId, (void), ());
        second = CALL51(UCHAR, NdisGeneratePartialCancelId, (void), ());
        _exit(first != 1 || second != 2 || kern_interlock_saves() != 4 ||
              kern_interlock_restores() != 4);
    }
    return waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

int main(int argc, char **argv)
{
    unsigned seeds = argc > 1 ? (unsigned)atoi(argv[1]) : 24;
    const char *only = argc > 2 ? argv[2] : NULL;
    unsigned i, total = 0, failedScenarios = 0;
    if (!check386Startup(1) || !check386Startup(2)) {
        fputs("wkndis_test: Intel386 startup or interlocked operations failed\n", stderr);
        return 1;
    }
    if (DriverEntry(NULL, NULL) != STATUS_SUCCESS) return 1;
#ifdef WKN_PCI_TRACE
    if (!only) only = "pci-*";           /* the trace build: its PCI scenarios */
#endif
    for (i = 0; i < sizeof(scenarios) / sizeof(scenarios[0]); ++i) {
        const SCENARIO *s = &scenarios[i];
        unsigned n = s->Seeds ? s->Seeds : seeds, seed, failed = 0, first = 0;
        size_t prefix = only ? strlen(only) : 0;
        /* A name, or a prefix ending in '*'. */
        if (only && (prefix && only[prefix - 1] == '*' ? strncmp(only, s->Name, prefix - 1) : strcmp(only, s->Name))) continue;
        for (seed = 1; seed <= n; ++seed) {
            pid_t pid;
            int status = 0;
            fflush(stdout);
            pid = fork();
            if (pid == 0) {
                alarm(60);
                kern_start(seed, s->Preempt, 2);
                kern_spawn(s->Body, NULL, s->Name);
                kern_run();
                _exit(0);
            }
            waitpid(pid, &status, 0);
            ++total;
            if (!WIFEXITED(status) || WEXITSTATUS(status)) {
                if (!failed++) first = seed;
                if (WIFSIGNALED(status)) fprintf(stderr, "  %s seed %u: signal %d (a fault or the time limit)\n", s->Name, seed, WTERMSIG(status));
            }
        }
        if (failed) { ++failedScenarios; printf("FAIL %s: %u of %u seeds (first %u)\n", s->Name, failed, n, first); }
        else printf("ok   %s: %u seeds\n", s->Name, n);
    }
    printf("%s: wkndis_test: %u scenario runs, %u scenarios failing\n", failedScenarios ? "FAIL" : "PASS", total, failedScenarios);
    return failedScenarios ? 1 : 0;
}
