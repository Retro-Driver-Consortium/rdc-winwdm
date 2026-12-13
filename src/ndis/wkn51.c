/* Native NDIS supplements and the Windows 2000 loader stub.
 * Design record 0044, sections 3.2 to 3.5.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <limits.h>
#include "wkn51.h"
#include "../include/wkvercap.h"
#include "wknpacketsafe.h"
#if !defined(WK51_9X) && !defined(WK51_ROUTE_9X) && (!defined(WK51_TEST) || defined(WK51_NT_DIAG_TEST))
#define WK51_NT_DIAG
#include "../include/wk_diag_nt.h"
static PVOID tableAddress(const WKPB_ENTRY *, unsigned long, const char *);
#endif
#if defined(WK51_ROUTE_9X) && (!defined(WK51_TEST) || defined(WK51_DIAG_TEST))
#define WK51_ROUTE_DIAG
#endif
#if defined(WK51_9X) || defined(WK51_ROUTE_DIAG)
#include "../include/wk_diag_table.h"
#endif
#if defined(WK51_NT_DIAG) || defined(WK51_ROUTE_DIAG)
#define WK51_ADAPTER_DIAG
#endif
#ifndef WK51_9X
#include "wkn51fmt.h"
#include "wkn51kern.h"
#endif
#if defined(WK51_USBD) && !defined(WK51_WDF) && !defined(WK51_ROUTE_9X) && defined(WK51_TRACE_USB)
#define WK51_USB_DIAGNOSTIC
#ifndef WK51_TEST
#include <usbdi.h>
#include <usbioctl.h>
#endif
#endif

#if defined(WK51_9X) || defined(WK51_ROUTE_9X)
#include "../kernel/wkw120vxd.h"
#endif
#if defined(WK51_9X) || defined(WK51_ROUTE_DIAG)
typedef char WK51_DIAG_REGISTER_MATCH[WK_DIAG_REGISTER == 0 ? 1 : -1];
typedef char WK51_DIAG_UPDATE_MATCH[
    WK51_DIAG_UPDATE - WK51_DIAG_REGISTER == WK_DIAG_UPDATE ? 1 : -1];
typedef char WK51_DIAG_WITHDRAW_MATCH[
    WK51_DIAG_WITHDRAW - WK51_DIAG_REGISTER == WK_DIAG_WITHDRAW ? 1 : -1];
#endif
#if defined(WK51_ROUTE_9X) && !defined(WK51_TEST)
#include "../kernel/wkcc.h"
#endif
#ifdef WK51_ROUTE_9X
#include "../include/wkn51path.h"
#define WKN_LOW_API WK51_API
#include "wknchunk.h"
#ifdef WK51_MDL_TRANSLATION
#include "wkn51mdl.h"
#endif
#endif
#ifdef WK51_9X
#define WK51_LIBRARY
#else
#define WK51_LIBRARY static
#endif

#if defined(WK51_9X) || defined(WK51_ROUTE_9X)
/* XP DDK ndis.h. The 98-family TAPI call ID encodes the context itself. */
struct _NDIS_REQUEST;

WK51_LIBRARY int WK51_API WkN51TapiContext(UNICODE_STRING callId, PVOID *context)
{
    const WCHAR *buffer = callId.Buffer;
    unsigned count = callId.Length / sizeof(WCHAR);
    unsigned index = 0, value = 0;
    int negative = 0;

    if (!context || callId.Length > callId.MaximumLength || (callId.Length && !buffer))
        return (int)WK51_FAILURE;
    while (index < count && buffer[index] <= 0x20) ++index;
    if (index < count && (buffer[index] == '-' || buffer[index] == '+'))
        negative = buffer[index++] == '-';
    /* Explicit base 16 stops at the x in 0x, as it does at any nonhex. */
    while (index < count) {
        unsigned digit = buffer[index++];
        if (digit >= '0' && digit <= '9') digit -= '0';
        else if (digit >= 'A' && digit <= 'F') digit -= 'A' - 10;
        else if (digit >= 'a' && digit <= 'f') digit -= 'a' - 10;
        else break;
        value = (value << 4) | digit;
    }
    *context = (PVOID)(ULONG_PTR)(negative ? 0u - value : value);
    return WK51_OK;
}

WK51_LIBRARY int WK51_API WkN51MCmRequest(PVOID af, PVOID vc, PVOID party,
    struct _NDIS_REQUEST *request)
{
    /* A synchronous failure never transfers ownership of the request. */
    (void)af; (void)vc; (void)party; (void)request;
    return (int)WK51_FAILURE;
}

WK51_LIBRARY int WK51_API WkN51CancelInitialize(PVOID driver, PUNICODE_STRING name)
{
    /* Me reports success. Failure would make a passthru-style unbind wait
     * for an initialization the 9x configuration path normally never delivers. */
    (void)driver; (void)name;
    return WK51_OK;
}

WK51_LIBRARY int WK51_API WkN51QueryBindName(PUNICODE_STRING name, PVOID binding)
{
    (void)name; (void)binding;
    return (int)WK51_FAILURE;
}
#endif

static KSPIN_LOCK lock;
#ifndef WK51_9X
static VOID copy(PVOID d, const VOID *s, unsigned long n)
{ PUCHAR q = d; const UCHAR *p = s; while (n--) *q++ = *p++; }
#endif
static int equal(const char *a, const char *b, int fold)
{
    unsigned x, y;
    do {
        x = (unsigned char)*a++; y = (unsigned char)*b++;
        if (fold) { if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; }
        if (x != y) return 0;
    } while (x);
    return 1;
}
static VOID packetStatus(WKN_PACKET *p, ULONG status)
{ ((WKN_PACKET_OOB *)((PUCHAR)p + p->Private.NdisPacketOobOffset))->Status = (LONG)status; }

#define WK51_TAG 0x31356b57UL
#ifndef WK51_9X
/* One service loads one miniport image. All its adapters share the
 * registered characteristics, but never an adapter's lifetime or state. */
static WK51_CHARS chars;
static PDRIVER_DISPATCH systemPnp, initialPnp;
static VOID (*systemUnload)(PDRIVER_OBJECT);
static PUCHAR image;
static BOOLEAN reportVersion;
/* NDIS_CONFIGURATION_PARAMETER in WDK 7.1 ndis.h. */
typedef struct {
    ULONG Type;
    union {
        ULONG Integer;
        UNICODE_STRING String;
#ifdef WK51_ROUTE_9X
        struct { USHORT Length; PUCHAR Buffer; } Binary;
#endif
    } Data;
} WK51_CONFIG_PARAMETER;
/* Initialized before the vendor image can read the reserved keyword. */
static WK51_CONFIG_PARAMETER sharedVersion[2];
/* The answer itself, kept apart from the records a caller is given, so that
 * a caller writing through its parameter changes no later answer. */
static ULONG sharedAnswer;
static unsigned powerProfile;
static PVOID nativeAddress(PVOID, const char *, const char *, unsigned);
static BOOLEAN profileQueued;
static WORK_QUEUE_ITEM profileWork;
static KEVENT profileIdle;
#if defined(WK51_ROUTE_9X) && !defined(WK51_TEST)
static WK51_POWER_LISTENER powerListener;
#elif !defined(WK51_TEST)
static PVOID powerRegistration;
#endif
#ifdef WK51_ROUTE_9X
/* The companion lease. Once DriverEntry opens it, the companion stays
 * loaded for the driver's whole lifetime: its native imports stay bound
 * and the original image bytes stay resident beside the bound image. It is
 * closed only at unload or when the load fails. */
static PVOID nativeLease;
typedef VOID (WK51_API *WK51_INIT_STRING)(PUNICODE_STRING, PUCHAR);
static WK51_INIT_STRING nativeInitializeString;
#ifdef WK51_MDL_TRANSLATION
static WK51_COPY_SEND_INFO nativeCopySendInfo;
#endif

static VOID closeNativeLease(VOID)
{
    nativeInitializeString = NULL;
#ifdef WK51_MDL_TRANSLATION
    nativeCopySendInfo = NULL;
#endif
    WkN51NativeProbe(WK51_NATIVE_CLOSE, nativeLease, NULL);
    nativeLease = NULL;
}
/* The miniport's NdisMRegisterUnloadHandler routine. 98 Second Edition's
 * NDIS.VXD exports no such name, so the routed stub keeps the routine and
 * calls it at the driver's unload, after the system's unload has halted
 * the adapters, as Windows XP's NDIS calls it (Windows 2000 DDK ndis.h,
 * 10368; design record 0044, section 3.2.1). */
static VOID (*miniportUnload)(PDRIVER_OBJECT);
static void routeStatus(const char *step, ULONG value);

static VOID traceSend(ULONG *traces, const char *step, ULONG status)
{
    KIRQL old;
    BOOLEAN trace = FALSE;
    KeAcquireSpinLock(&lock, &old);
    if (*traces < 24) {
        ++*traces;
        trace = TRUE;
    }
    KeReleaseSpinLock(&lock, old);
    if (trace) routeStatus(step, status);
}
#endif

#ifdef WK51_MDL_TRANSLATION
typedef VOID (WK51_API *WK51_SEND_COMPLETE)(PVOID, WKN_PACKET *, ULONG);
typedef VOID (WK51_API *WK51_PACKET_INDICATE)(PVOID, WKN_PACKET **, unsigned);
typedef VOID (WK51_API *WK51_TD_COMPLETE)(PVOID, WKN_PACKET *, ULONG, unsigned);
typedef VOID (WK51_API *WK51_RESET_COMPLETE)(PVOID, ULONG, BOOLEAN);
typedef VOID (WK51_API *WK51_TIMER_FUNCTION)(PVOID, PVOID, PVOID, PVOID);
typedef struct {
    unsigned TdComplete, SendInitial, SendDeserialized;
    unsigned IndicateInitial, IndicateEthernet, IndicateAlternate[2];
} WK51_NDIS_PROFILE;
typedef struct WK51_MDL_TIMER {
    struct WK51_MDL_TIMER *Next;
    WKN_MINIPORT_TIMER *Timer;
    WK51_TIMER_FUNCTION Function;
    PVOID Context;
} WK51_MDL_TIMER;
typedef VOID (WK51_API *WK51_PACKET_ALLOC)(PULONG, WKN_PACKET **, PVOID);
typedef VOID (WK51_API *WK51_PACKET_FREE)(WKN_PACKET *);
enum { RX_IDLE, RX_INDICATING, RX_INLINE, RX_LOANED, RX_RETURNING, RX_QUEUED };
enum { PACKET_NORMAL, PACKET_DPR, PACKET_NONINTERLOCKED, PACKET_VARIANTS };
typedef struct WK51_RECEIVE {
    struct WK51_RECEIVE *Next, *ReturnNext;
    struct WK51_ADAPTER *Adapter;
    WKN_PACKET *Packet;
    PVOID ReturnContext;
    WK51_MDL_POOL *Pool;
    PMDL Head, Tail;
    WK51_MDL_VIEW Twins;
    unsigned State;
    BOOLEAN Resources, RequestedFree;
} WK51_RECEIVE;
typedef VOID (WK51_API *WK51_PACKET_POOL_ALLOC)(PULONG, PVOID *, unsigned, unsigned);
typedef VOID (WK51_API *WK51_PACKET_POOL_ALLOC_EX)(PULONG, PVOID *, unsigned, unsigned, unsigned);
typedef VOID (WK51_API *WK51_BUFFER_POOL_ALLOC)(PULONG, PVOID *, unsigned);
static WK51_PACKET_POOL_ALLOC nativeAllocatePacketPool;
static WK51_PACKET_POOL_ALLOC_EX nativeAllocatePacketPoolEx;
static WK51_BUFFER_POOL_ALLOC nativeAllocateBufferPool;
static WK51_RECEIVE *receivePackets;
static WK51_PACKET_ALLOC nativePacketAlloc[PACKET_VARIANTS];
static WK51_PACKET_FREE nativePacketFree[PACKET_VARIANTS];
static WK51_MDL_REGISTRY mdlRegistry;
static BOOLEAN translateMdls;
#endif
typedef struct WK51_ADAPTER {
    struct WK51_ADAPTER *Next;
    PVOID Handle, Context;
    PDEVICE_OBJECT Device;
    ULONG Attributes;
    unsigned State, Calls, Refs;
    BOOLEAN Shutdown, Orderly, MediaAsk;
    unsigned Profile;
    KEVENT Idle;
#ifdef WK51_ADAPTER_DIAG
    WK_DIAG_TICKET DiagTicket;
    WK_DIAG_ROW DiagRow;
    ULONG DiagRefresh, DiagOid, DiagGeneration, DiagMediaAssociation;
    BOOLEAN DiagWireless, DiagPending, DiagSet;
    PVOID DiagBuffer, DiagQueryComplete, DiagSetComplete, DiagStatus;
    unsigned DiagLength, *DiagDone;
#endif
#ifdef WK51_MDL_TRANSLATION
    WK51_SEND_COMPLETE NativeSendComplete;
    WK51_PACKET_INDICATE NativeIndicate;
    WK51_TD_COMPLETE NativeTdComplete;
    WK51_RESET_COMPLETE NativeResetComplete;
    const WK51_NDIS_PROFILE *NdisProfile;
    ULONG_PTR NdisCode;
    WK51_MDL_TIMER *Timers;
    struct WK51_TRANSFER *Transfers;
    WK51_RECEIVE *ReturnHead, *ReturnTail;
    KDPC ReturnDpc;
    BOOLEAN ReturnDpcQueued, Resetting, ResetDraining, SlotsLost;
    BOOLEAN SgInitializing;
    WK51_MDL_SG_POOL *Sg;
#endif
#ifdef WK51_ROUTE_9X
    /* Shared memory blocks below 1 MB held back from the miniport while its
     * Initialize runs (see allocateShared). */
    WKN_LOW_HOLD LowHold;
    /* The same for the blocks the stub takes from NTKERN itself. */
    WKN_LOW_HOLD OwnHold;
    BOOLEAN MemoryReserveUser;
#endif
} WK51_ADAPTER;
static WK51_ADAPTER *adapters;
/* XP DDK ndis.h locates the packet extensions immediately after OOB.
 * Slot 8 is reserved to native NDIS 5.0. Only a WKN51 descriptor has
 * this layer's cancel ID. The two clients see distinct descriptors. */
typedef struct {
    WKN_PACKET Packet;
    WKN_PACKET_OOB Oob;
    PVOID Extension[9];
} WK51_SHADOW;
typedef char WK51_extension_follows_oob[
    (FIELD_OFFSET(WK51_SHADOW, Extension) == FIELD_OFFSET(WK51_SHADOW, Oob) + sizeof(WKN_PACKET_OOB)) ? 1 : -1];
typedef struct WK51_SEND {
    struct WK51_SEND *Next;
    PVOID Binding, Adapter, CancelId;
    WKN_PACKET *Native;
    WK51_SHADOW Protocol, Miniport;
    unsigned State, Refs;
    ULONG CompletionStatus;
    BOOLEAN Cancelled, Released, Deserialized, NativeOwned, RemovalHold;
#ifdef WK51_MDL_TRANSLATION
    WK51_MDL_VIEW View;
    WK51_MDL_SG_SEND *Sg;
    struct WK51_SEND *RetireNext;
    BOOLEAN MdlHold, Ordinary, ViewActive;
#endif
} WK51_SEND;
#ifdef WK51_MDL_TRANSLATION
typedef struct WK51_TRANSFER {
    struct WK51_TRANSFER *Next;
    WK51_SHADOW Miniport;
    WK51_MDL_VIEW View;
    WKN_PACKET *Native;
    ULONG Status;
    unsigned State, Limit, Done;
} WK51_TRANSFER;
#endif
static WK51_SEND *routedSends;
enum { PREPARED, QUEUED, DISPATCHING, MINIPORT_PENDING, COMPLETED, FINISHING };
enum { INITIALIZING, LIVE, REMOVING, HALTING, QUIESCED };

static VOID zero(PVOID p, unsigned long n)
{ PUCHAR q = p; while (n--) *q++ = 0; }
static WK51_ADAPTER *find(PVOID key, int byHandle)
{
    WK51_ADAPTER *a;
    for (a = adapters; a; a = a->Next)
        if ((byHandle == 2 ? (PVOID)a : byHandle ? a->Handle : a->Context) == key) return a;
    return NULL;
}
#ifdef WK51_ROUTE_9X
#define WK51_RESERVE_BYTES 0x2000U
#define WK51_RESERVE_BLOCKS 8U
/* 98 SE's native tagged allocator can refuse a request of a few pages while
 * the vendor's initialization events run. NETw4k32 11.1.1.22 stores two
 * 0x219c-byte objects then (slots 7 and 8 of its connection store); when
 * the slot-8 copy (0x21a0 bytes) is refused, every later join request of
 * the adapter fails before RXON. A few larger blocks answer such requests
 * after a native refusal; the 0x2000 blocks keep their exact-size rule. */
#define WK51_LARGE_BYTES 0x4000U
#define WK51_LARGE_BLOCKS 2U
#define WK51_RESERVE_SLOTS (WK51_RESERVE_BLOCKS + WK51_LARGE_BLOCKS)

static struct {
    PVOID Address;
    BOOLEAN InUse;
    BOOLEAN Retired;
} memoryReserve[WK51_RESERVE_SLOTS];

/* The host suite sets this to zero for cases that count native blocks. */
#ifdef WK51_TEST
static unsigned reserveLargeCount = WK51_LARGE_BLOCKS;
#else
#define reserveLargeCount WK51_LARGE_BLOCKS
#endif

static unsigned reserveBlockBytes(unsigned i)
{
    return i < WK51_RESERVE_BLOCKS ? WK51_RESERVE_BYTES : WK51_LARGE_BYTES;
}
static unsigned reserveUsers;
static KEVENT reserveGate;
static struct {
    ULONG Prefill, Checkouts, Returns, HighWater;
    ULONG NativeFail2000, NativeFailLarge, Dispatch, Retired;
    ULONG LargePrefill, LargeCheckouts, LargeReturns;
} reserveStats;

static VOID reportMemoryReserve(const char *phase);

/* 98 SE and Me are uniprocessor hosts. Mask interrupts while touching
 * the slots so a higher-IRQL checkout can neither interrupt an update
 * nor try to acquire a DISPATCH_LEVEL spin lock. */
static ULONG lockMemoryReserve(KIRQL *old)
{
#ifdef WK51_TEST
    KeAcquireSpinLock(&lock, old);
    return 0;
#else
    *old = KeGetCurrentIrql();
    if (*old <= DISPATCH_LEVEL) KeAcquireSpinLock(&lock, old);
    return WkCcSaveDisable();
#endif
}

static VOID unlockMemoryReserve(KIRQL old, ULONG flags)
{
#ifdef WK51_TEST
    (void)flags;
    KeReleaseSpinLock(&lock, old);
#else
    WkCcRestore(flags);
    if (old <= DISPATCH_LEVEL) KeReleaseSpinLock(&lock, old);
#endif
}

/* The NDIS imports have no adapter handle. Keep one capped reserve per
 * loaded image until its last adapter finishes rundown. The gate serializes
 * PASSIVE_LEVEL refill and drain while lock protects the DISPATCH path. */
static VOID openMemoryReserve(WK51_ADAPTER *a)
{
    unsigned i;
    PVOID address;
    KIRQL old;
    ULONG irqFlags;

    KeWaitForSingleObject(&reserveGate, Executive, KernelMode, FALSE, NULL);
    if (!a->MemoryReserveUser) {
        ++reserveUsers;
        a->MemoryReserveUser = TRUE;
    }
    for (i = 0; i < WK51_RESERVE_BLOCKS + reserveLargeCount; ++i) {
        irqFlags = lockMemoryReserve(&old);
        address = memoryReserve[i].Address;
        unlockMemoryReserve(old, irqFlags);
        if (address) continue;
        /* The gate keeps an empty slot available until it is published. */
        if (NdisAllocateMemoryWithTag(&address, reserveBlockBytes(i), WK51_TAG) != WK51_OK || !address) {
            if (i < WK51_RESERVE_BLOCKS) break;
            continue;
        }
        irqFlags = lockMemoryReserve(&old);
        memoryReserve[i].Address = address;
        if (i < WK51_RESERVE_BLOCKS) ++reserveStats.Prefill;
        else ++reserveStats.LargePrefill;
        unlockMemoryReserve(old, irqFlags);
    }
    KeSetEvent(&reserveGate, 0, FALSE);
}

static VOID closeMemoryReserve(WK51_ADAPTER *a)
{
    PVOID blocks[WK51_RESERVE_SLOTS];
    unsigned i;
    KIRQL old;
    ULONG irqFlags;

    KeWaitForSingleObject(&reserveGate, Executive, KernelMode, FALSE, NULL);
    if (!a) reserveUsers = 0;
    else if (a->MemoryReserveUser) {
        a->MemoryReserveUser = FALSE;
        if (reserveUsers) --reserveUsers;
    }
    irqFlags = lockMemoryReserve(&old);
    for (i = 0; i < WK51_RESERVE_SLOTS; ++i) {
        blocks[i] = NULL;
        if (memoryReserve[i].InUse) {
            if (!reserveUsers && !memoryReserve[i].Retired) {
                ++reserveStats.Retired;
                memoryReserve[i].Retired = TRUE;
            }
        } else if (!reserveUsers || memoryReserve[i].Retired) {
            blocks[i] = memoryReserve[i].Address;
            zero(&memoryReserve[i], sizeof(memoryReserve[i]));
        }
    }
    unlockMemoryReserve(old, irqFlags);
    for (i = 0; i < WK51_RESERVE_SLOTS; ++i)
        if (blocks[i]) NdisFreeMemory(blocks[i], reserveBlockBytes(i), 0);
    KeSetEvent(&reserveGate, 0, FALSE);
}

static ULONG finishMemoryRequest(PVOID *address, unsigned bytes, ULONG status,
    KIRQL irql, int triedNative, int canUseReserve)
{
    unsigned i;
    KIRQL old;
    ULONG irqFlags, inUse;
    BOOLEAN nativeFailed = triedNative && status != WK51_OK;
    BOOLEAN take = canUseReserve && bytes == WK51_RESERVE_BYTES && status != WK51_OK;
    /* Only after a native refusal: a request above 0x2000 is never refused
     * by WKN51R itself at DISPATCH_LEVEL when native NDIS would serve it. */
    BOOLEAN large = canUseReserve && nativeFailed && bytes > WK51_RESERVE_BYTES &&
        bytes <= WK51_LARGE_BYTES;

    if (status != WK51_OK) *address = NULL;
    if (!take && !large && irql != DISPATCH_LEVEL && !(nativeFailed && bytes >= 0x1000U))
        return status;
    irqFlags = lockMemoryReserve(&old);
    if (irql == DISPATCH_LEVEL) ++reserveStats.Dispatch;
    if (nativeFailed && bytes >= 0x1000U) ++reserveStats.NativeFailLarge;
    if (nativeFailed && bytes == WK51_RESERVE_BYTES) ++reserveStats.NativeFail2000;
    if (take) {
        for (i = 0; i < WK51_RESERVE_BLOCKS; ++i) {
            if (!memoryReserve[i].Address || memoryReserve[i].InUse ||
                memoryReserve[i].Retired) continue;
            memoryReserve[i].InUse = TRUE;
            ++reserveStats.Checkouts;
            inUse = reserveStats.Checkouts - reserveStats.Returns;
            if (inUse > reserveStats.HighWater) reserveStats.HighWater = inUse;
            *address = memoryReserve[i].Address;
            status = WK51_OK;
            break;
        }
    }
    if (large) {
        for (i = WK51_RESERVE_BLOCKS; i < WK51_RESERVE_SLOTS; ++i) {
            if (!memoryReserve[i].Address || memoryReserve[i].InUse || memoryReserve[i].Retired) continue;
            memoryReserve[i].InUse = TRUE;
            ++reserveStats.LargeCheckouts;
            *address = memoryReserve[i].Address;
            status = WK51_OK;
            break;
        }
    }
    unlockMemoryReserve(old, irqFlags);
    return status;
}

/* WDK 7.1 ndis.h caps native calls at DISPATCH_LEVEL. Me's native
 * tagged allocator can fail there even while Initialize is polling Rx. */
static ULONG WK51_API routeAllocateMemoryWithTag(PVOID *address, unsigned bytes, ULONG tag)
{
    KIRQL irql = KeGetCurrentIrql();
    ULONG status = WK51_RESOURCES;

    if (irql <= DISPATCH_LEVEL) status = NdisAllocateMemoryWithTag(address, bytes, tag);
    return finishMemoryRequest(address, bytes, status, irql, irql <= DISPATCH_LEVEL, TRUE);
}

static ULONG WK51_API routeAllocateMemory(PVOID *address, unsigned bytes, unsigned flags,
    PHYSICAL_ADDRESS highest)
{
    KIRQL irql = KeGetCurrentIrql();
    ULONG status = WK51_RESOURCES;

    int tryNative = irql == PASSIVE_LEVEL || (!flags && irql <= DISPATCH_LEVEL);

    if (tryNative) status = NdisAllocateMemory(address, bytes, flags, highest);
    /* A tagged block carries no physical address or cache guarantee. */
    return finishMemoryRequest(address, bytes, status, irql, tryNative,
        !flags && highest.QuadPart == -1);
}

static VOID WK51_API routeFreeMemory(PVOID address, unsigned bytes, unsigned flags)
{
    unsigned i;
    KIRQL old;
    ULONG irqFlags;
    BOOLEAN nativeAllowed;

    if (!address) return;
    nativeAllowed = KeGetCurrentIrql() <= DISPATCH_LEVEL;
    irqFlags = lockMemoryReserve(&old);
    for (i = 0; i < WK51_RESERVE_SLOTS; ++i) {
        if (memoryReserve[i].Address != address) continue;
        if (memoryReserve[i].InUse) {
            if (i < WK51_RESERVE_BLOCKS) ++reserveStats.Returns;
            else ++reserveStats.LargeReturns;
        }
        if (memoryReserve[i].Retired && memoryReserve[i].InUse && nativeAllowed) {
            zero(&memoryReserve[i], sizeof(memoryReserve[i]));
            bytes = reserveBlockBytes(i);
            flags = 0;
        } else {
            /* Above DISPATCH_LEVEL, leave retired storage for the next close. */
            memoryReserve[i].InUse = FALSE;
            nativeAllowed = FALSE;
        }
        break;
    }
    unlockMemoryReserve(old, irqFlags);
    if (nativeAllowed) NdisFreeMemory(address, bytes, flags);
}

/* Conventional memory and NdisMAllocateSharedMemory on 98 SE and Me
 * (record 0129, "Shared memory below 1 MB during Initialize"; the rules are
 * in wknlowhold.h). The hold opens before the miniport's Initialize and
 * closes as soon as it returns, on every path. On Windows Me the vendor
 * Intel 4965 driver's receive buffers otherwise took every free page below
 * 1 MB, _Allocate_Temp_V86_Data_Area then failed for ESDI_506.PDR, and its
 * failure path returned through an unbalanced stack (a blue screen).
 * NdisMAllocateSharedMemoryAsync is left native: it is the miniport's
 * running-time path, and its completion could not be retried without
 * delaying it. */
static WKN_LOW_FREE sharedFreeProvider(VOID)
{
#if defined(WK51_TEST) || !defined(WK51_MDL_TRANSLATION)
    return (WKN_LOW_FREE)nativeAddress(NULL, "ndis.sys", "NdisMFreeSharedMemory", 0);
#else
    return &NdisMFreeSharedMemory;
#endif
}

/* NDIS.VXD's own shared memory comes from a heap of locked low memory
 * (record 0119: HeapAllocateEx, HEAPCONTIG and HEAPLOCKEDLOW) that keeps its
 * pages when a block is freed: holding its blocks frees no page for the VMM
 * (guest reading i51-me-open-r6: the 43 held blocks stayed mapped). So the
 * stub serves NdisMAllocateSharedMemory itself from NTKERN's
 * MmAllocateContiguousMemory (below 4 GB; its pages
 * MmFreeContiguousMemory gives back to the VMM), with the physical address
 * MmGetPhysicalAddress gives, held the same way while Initialize runs. The
 * names are looked up in the running system's ntoskrnl.exe (NTKERN on 98 SE
 * and Me), not through WKW120's MmAllocateContiguousMemorySpecifyCache,
 * which Me's WKW120 refuses. Where they are missing, or NTKERN refuses the
 * block, the native NDIS allocation serves, through its own hold. The
 * stub's blocks are listed, and NdisMFreeSharedMemory gives back a listed
 * block itself; any other address goes to the native free.
 *
 * NTKERN's MmAllocateContiguousMemory on 98 SE and Me is _HeapAllocateEx
 * with a 64 KB alignment: every block, however small, starts on its own
 * 64 KB boundary (guest reading i51j-me-open-r9b: the 4965's receive
 * buffers and per-entry command buffers, some 3,600 small blocks,
 * sat 64 KB apart from 0FA00000h downward; NTKERN then
 * refused, NDIS's heap and blocks below 1 MB served, and the vendor's
 * Initialize failed). So a request of at most WKN_CHUNK_SLICE_MAX bytes is
 * carved, page-aligned, from a 64 KB chunk the stub takes from NTKERN (one
 * aligned slot, its pages physically contiguous); the chunk goes back to
 * NTKERN when its last slice is freed. Larger requests keep a block of
 * their own. The hold applies to the chunks. */
typedef PVOID (WK51_API *WK51_CONTIGUOUS_ALLOCATE)(ULONG, PHYSICAL_ADDRESS);
typedef VOID (WK51_API *WK51_CONTIGUOUS_FREE)(PVOID);
typedef PHYSICAL_ADDRESS (WK51_API *WK51_PHYSICAL_OF)(PVOID);
typedef struct WK51_OWN_SHARED {
    struct WK51_OWN_SHARED *Next;
    PVOID Address;
    ULONG Bytes;
    WKN_CHUNK *Chunk;                   /* NULL: a block of its own */
    ULONG Pages;                        /* the slice's bits in Chunk->Used */
} WK51_OWN_SHARED;
static WK51_OWN_SHARED *ownShared;
static WKN_CHUNK_POOL ownPool;

static VOID WK51_API ownAllocate(PVOID unused, ULONG bytes, BOOLEAN cached, PVOID *address,
                                 PHYSICAL_ADDRESS *physical)
{
    WK51_CONTIGUOUS_ALLOCATE allocate = (WK51_CONTIGUOUS_ALLOCATE)nativeAddress(NULL, "ntoskrnl.exe",
        "MmAllocateContiguousMemory", 0);
    WK51_PHYSICAL_OF physicalOf = (WK51_PHYSICAL_OF)nativeAddress(NULL, "ntoskrnl.exe",
        "MmGetPhysicalAddress", 0);
    PHYSICAL_ADDRESS highest;
    (void)unused;
    (void)cached;
    *address = NULL;
    zero(physical, sizeof(*physical));
    if (!allocate || !physicalOf || !bytes) return;
    zero(&highest, sizeof(highest));
#ifdef WK51_TEST
    highest.QuadPart = 0xffffffffLL;
#else
    highest.LowPart = 0xffffffffUL;
#endif
    *address = allocate(bytes, highest);
    if (*address) *physical = physicalOf(*address);
}

static VOID WK51_API ownFree(PVOID unused, ULONG bytes, BOOLEAN cached, PVOID address,
                             PHYSICAL_ADDRESS physical)
{
    WK51_CONTIGUOUS_FREE release = (WK51_CONTIGUOUS_FREE)nativeAddress(NULL, "ntoskrnl.exe",
        "MmFreeContiguousMemory", 0);
    (void)unused;
    (void)bytes;
    (void)cached;
    (void)physical;
    if (release && address) release(address);
}

static VOID WK51_API allocateShared(PVOID handle, ULONG length, BOOLEAN cached,
                                    PVOID *virtualAddress, PHYSICAL_ADDRESS *physicalAddress)
{
#if defined(WK51_TEST) || !defined(WK51_MDL_TRANSLATION)
    WKN_LOW_ALLOCATE lower = (WKN_LOW_ALLOCATE)nativeAddress(NULL, "ndis.sys",
        "NdisMAllocateSharedMemory", 0);
#else
    /* The companion omits the overridden shared-memory imports. */
    WKN_LOW_ALLOCATE lower = &NdisMAllocateSharedMemory;
#endif
    WKN_LOW_FREE release = sharedFreeProvider();
    WK51_OWN_SHARED *node = NULL;
    WK51_ADAPTER *a;
    KIRQL old;
    BOOLEAN own = (BOOLEAN)(nativeAddress(NULL, "ntoskrnl.exe", "MmAllocateContiguousMemory", 0) &&
        nativeAddress(NULL, "ntoskrnl.exe", "MmFreeContiguousMemory", 0) &&
        nativeAddress(NULL, "ntoskrnl.exe", "MmGetPhysicalAddress", 0));

    /* The adapter outlives its Initialize; only then are its holds used. */
    KeAcquireSpinLock(&lock, &old);
    a = find(handle, 1);
    if (a && a->State != INITIALIZING) a = NULL;
    KeReleaseSpinLock(&lock, old);
    *virtualAddress = NULL;
    if (own) node = ExAllocatePoolWithTag(NonPagedPool, sizeof(*node), WK51_TAG);
    if (node) {
        zero(node, sizeof(*node));
        if (length && length <= WKN_CHUNK_SLICE_MAX)
            WknChunkSlice(&ownPool, &lock, a ? &a->OwnHold : NULL, ownAllocate, ownFree, WK51_TAG,
                          length, cached, &node->Chunk, &node->Pages, virtualAddress, physicalAddress);
        else
            WknLowAllocate(a ? &a->OwnHold : NULL, ownAllocate, ownFree, NULL, length, cached,
                           virtualAddress, physicalAddress);
        if (*virtualAddress) {
            node->Address = *virtualAddress;
            node->Bytes = length;
            KeAcquireSpinLock(&lock, &old);
            node->Next = ownShared;
            ownShared = node;
            KeReleaseSpinLock(&lock, old);
            return;
        }
        ExFreePool(node);
    }
    WknLowAllocate(a ? &a->LowHold : NULL, lower, release, handle, length, cached,
                   virtualAddress, physicalAddress);
}

static VOID releaseShared(WKN_LOW_FREE release, PVOID handle, ULONG length, BOOLEAN cached,
                          PVOID address, PHYSICAL_ADDRESS physical)
{
    WK51_OWN_SHARED **link, *found = NULL;
    WKN_CHUNK *empty = NULL;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    for (link = &ownShared; *link; link = &(*link)->Next)
        if ((*link)->Address == address) {
            found = *link;
            *link = found->Next;
            break;
        }
    if (found && found->Chunk) empty = WknChunkRelease(&ownPool, found->Chunk, found->Pages);
    KeReleaseSpinLock(&lock, old);
    if (found) {
        if (!found->Chunk) ownFree(NULL, found->Bytes, cached, address, physical);
        if (empty) WknChunkFree(empty, ownFree, cached);
        ExFreePool(found);
        return;
    }
    if (release) release(handle, length, cached, address, physical);
}

static VOID WK51_API freeShared(PVOID handle, ULONG length, BOOLEAN cached, PVOID address,
                                PHYSICAL_ADDRESS physical)
{
    releaseShared(sharedFreeProvider(), handle, length, cached, address, physical);
}

#ifdef WK51_MDL_TRANSLATION
VOID Wk51MdlAllocateShared(PVOID adapter, ULONG length, PVOID *va, PHYSICAL_ADDRESS *pa)
{
    allocateShared(adapter, length, TRUE, va, pa);
}

VOID Wk51MdlFreeShared(PVOID adapter, ULONG length, PVOID va, PHYSICAL_ADDRESS pa)
{
    releaseShared(&NdisMFreeSharedMemory, adapter, length, TRUE, va, pa);
}
#endif

/* Called once Initialize has returned, whatever it returned. */
static VOID releaseLowBlocks(WK51_ADAPTER *a)
{
    WKN_LOW_REPORT report, own;
    WKN_LOW_FREE release = sharedFreeProvider();
    BOOLEAN shared = WknLowClose(&a->LowHold, release, a->Handle, &report);
    BOOLEAN contiguous = WknLowClose(&a->OwnHold, ownFree, NULL, &own);
    if (shared && (report.Calls || report.Held)) {
        routeStatus("shared blocks below 1 MB held back", report.Held);
        routeStatus("shared blocks below 1 MB given", report.Given);
        if (report.HighSeen) routeStatus("first shared block at or above 1 MB", report.FirstHigh);
    }
    if (contiguous && (own.Calls || own.Held)) {
        routeStatus("contiguous blocks below 1 MB held back", own.Held);
        routeStatus("contiguous blocks below 1 MB given", own.Given);
        if (own.HighSeen) routeStatus("first contiguous block at or above 1 MB", own.FirstHigh);
    }
}
#endif
#ifdef WK51_MDL_TRANSLATION
static VOID reconcileMdlSlots(WK51_ADAPTER *a);
#endif
static BOOLEAN admitsCalls(WK51_ADAPTER *a)
{
#ifdef WK51_MDL_TRANSLATION
    if (a->Resetting || a->SlotsLost) return FALSE;
#endif
    return (BOOLEAN)(a->State == LIVE || a->State == INITIALIZING);
}

static VOID holdAdapter(WK51_ADAPTER *a, int admitted)
{
    ++a->Refs;
    if (admitted) ++a->Calls;
    KeClearEvent(&a->Idle);
}

/* A reference protects even a refused send while its completion uses the
 * handle. Calls count only actual entries into the miniport. */
static WK51_ADAPTER *take(PVOID key, int byHandle, int always, int *admitted)
{
    WK51_ADAPTER *a;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    a = find(key, byHandle); *admitted = 0;
    if (a && a->State != QUIESCED) {
#ifdef WK51_MDL_TRANSLATION
        if (!byHandle && a->State != INITIALIZING) reconcileMdlSlots(a);
#endif
        *admitted = always || admitsCalls(a);
        holdAdapter(a, *admitted);
    } else a = NULL;
    KeReleaseSpinLock(&lock, old);
    return a;
}
static VOID drop(WK51_ADAPTER *a, int admitted)
{
    KIRQL old;
#ifdef WK51_MDL_TRANSLATION
    BOOLEAN queue = FALSE;
#endif
    KeAcquireSpinLock(&lock, &old);
    if (admitted) --a->Calls;
    --a->Refs;
#ifdef WK51_MDL_TRANSLATION
    if (!a->Calls && a->ReturnHead && !a->ReturnDpcQueued) {
        a->ReturnDpcQueued = queue = TRUE;
        ++a->Refs;
    }
#endif
    KeSetEvent(&a->Idle, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&lock, old);
#ifdef WK51_MDL_TRANSLATION
    if (queue) KeInsertQueueDpc(&a->ReturnDpc, NULL, NULL);
#endif
}
/* Clear and test under the same lock as drop: no wakeup can be lost.
 * Surprise removal waits only for calls; halt also waits for references. */
static VOID waitIdle(WK51_ADAPTER *a, int callsOnly)
{
    KIRQL old;
    for (;;) {
        KeAcquireSpinLock(&lock, &old);
        if (!a->Calls && (callsOnly || !a->Refs)) { KeReleaseSpinLock(&lock, old); return; }
        KeClearEvent(&a->Idle);
        KeReleaseSpinLock(&lock, old);
        KeWaitForSingleObject(&a->Idle, Executive, KernelMode, FALSE, NULL);
    }
}
/* Windows 2000 DDK ExRegisterCallback, PO_CB_AC_STATUS. Run the
 * miniport event at PASSIVE_LEVEL even when the producer runs higher. */
static VOID deliverProfiles(PVOID ignored)
{
    WK51_ADAPTER *a;
    KIRQL old;
    unsigned profile;
    (void)ignored;
    for (;;) {
        KeAcquireSpinLock(&lock, &old);
        profile = powerProfile;
        for (a = adapters; a; a = a->Next)
            if (a->State == LIVE && a->Profile != profile) break;
        if (!a) {
            profileQueued = FALSE;
            KeSetEvent(&profileIdle, IO_NO_INCREMENT, FALSE);
            KeReleaseSpinLock(&lock, old);
            return;
        }
        a->Profile = profile;
#ifdef WK51_MDL_TRANSLATION
        reconcileMdlSlots(a);
        if (a->SlotsLost) {
            KeReleaseSpinLock(&lock, old);
            continue;
        }
#endif
        holdAdapter(a, 1);
        KeReleaseSpinLock(&lock, old);
        chars.PnPEventNotifyHandler(a->Context, WK51_PROFILE, &profile, sizeof(profile));
        drop(a, 1);
    }
}
static VOID powerChanged(PVOID context, PVOID type, PVOID onAc)
{
    KIRQL old;
    BOOLEAN queue = FALSE;
    (void)context;
    if (type != (PVOID)PO_CB_AC_STATUS) return;
    KeAcquireSpinLock(&lock, &old);
    powerProfile = onAc ? 1 : 0;
    if (!profileQueued && chars.PnPEventNotifyHandler) {
        profileQueued = queue = TRUE;
        KeClearEvent(&profileIdle);
    }
    KeReleaseSpinLock(&lock, old);
    if (queue) ExQueueWorkItem(&profileWork, DelayedWorkQueue);
}
#if defined(WK51_ROUTE_9X) && !defined(WK51_TEST)
static VOID WKW120_STDCALL profileFromVxd(unsigned ac)
{
    powerChanged(NULL, (PVOID)PO_CB_AC_STATUS, ac ? (PVOID)1 : NULL);
}
static VOID registerPower(VOID)
{
    powerListener.Notify = profileFromVxd;
    WkN51NativeProbe(WK51_POWER_ADD, &powerListener, NULL);
}
static VOID unregisterPower(VOID)
{
    WkN51NativeProbe(WK51_POWER_REMOVE, &powerListener, NULL);
    KeWaitForSingleObject(&profileIdle, Executive, KernelMode, FALSE, NULL);
}
#elif !defined(WK51_TEST)
static VOID registerPower(VOID)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    PCALLBACK_OBJECT object;
    RtlInitUnicodeString(&name, L"\\Callback\\PowerState");
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NT_SUCCESS(ExCreateCallback(&object, &oa, FALSE, FALSE))) {
        powerRegistration = ExRegisterCallback(object, powerChanged, NULL);
        ObDereferenceObject(object);
    }
}
static VOID unregisterPower(VOID)
{
    if (!powerRegistration) return;
    ExUnregisterCallback(powerRegistration);
    powerRegistration = NULL;
    KeWaitForSingleObject(&profileIdle, Executive, KernelMode, FALSE, NULL);
}
#endif
#ifdef WK51_MDL_TRANSLATION
static VOID initializeMdlTimer(WKN_MINIPORT_TIMER *, PVOID, PVOID, PVOID);
static VOID WK51_API mdlTimer(PVOID, PVOID, PVOID, PVOID);
static WK51_MDL_TIMER *findMdlTimer(WKN_MINIPORT_TIMER *, WK51_ADAPTER **);
#endif
#include "wkn51timer.h"

#ifdef WK51_ADAPTER_DIAG
typedef VOID (WK51_API *WK51_DIAG_COMPLETE)(PVOID, ULONG);
typedef VOID (WK51_API *WK51_DIAG_STATUS)(PVOID, ULONG, PVOID, unsigned);

static ULONG diagNow(void)
{
    /* Same InterruptTime source and milliseconds as WKN6's
     * NdisGetSystemUpTimeEx. NTDDK KeQueryInterruptTime allows any IRQL. */
    return (ULONG)WkDiagMilliseconds(KeQueryInterruptTime());
}
#endif

#ifdef WK51_NT_DIAG
typedef ULONG (WK51_API *WK51_DIAG_REGISTER_DEVICE)(PVOID, PUNICODE_STRING,
    PUNICODE_STRING, PDRIVER_DISPATCH *, PDEVICE_OBJECT *, PVOID *);
typedef ULONG (WK51_API *WK51_DIAG_DEREGISTER_DEVICE)(PVOID);
#ifndef WK51_TEST
/* Windows 2000 IFS kit ntifs.h; the 2000 DDK ntddk.h lacks them. Every
 * Windows 2000 ntoskrnl.exe exports both (scripts/imports/systems). */
NTKERNELAPI VOID SeLockSubjectContext(PSECURITY_SUBJECT_CONTEXT SubjectContext);
NTKERNELAPI VOID SeUnlockSubjectContext(PSECURITY_SUBJECT_CONTEXT SubjectContext);
#endif

static KSPIN_LOCK diagLock;
static KMUTEX diagMutex;
static KEVENT diagDrained;
static PDEVICE_OBJECT diagDevice;
static PVOID diagHandle, diagWrapper;
static WK51_DIAG_DEREGISTER_DEVICE diagDeregister;
static UNICODE_STRING diagName, diagLink;
static WCHAR diagNameText[WK_DIAG_NAME_CHARS], diagLinkText[WK_DIAG_NAME_CHARS];
static WK_DIAG_TABLE *diagTable;
static unsigned diagUsers, diagActive;
static BOOLEAN diagClosing;

typedef char Wk51DiagCodeHolds[(IOCTL_WK51_NDIS_SNAPSHOT ==
    CTL_CODE(FILE_DEVICE_NETWORK, 0x901, METHOD_BUFFERED, FILE_READ_ACCESS)) ? 1 : -1];

/* D:P(A;;GR;;;SY)(A;;GR;;;BA) using FILE_GENERIC_READ mapping.
 * WDK 7.1 ntifs.h SECURITY_DESCRIPTOR_RELATIVE, ACL, ACCESS_ALLOWED_ACE
 * and SID. The Windows 2000 DDK SeAccessCheck consumes the self-relative
 * descriptor and the create request's subject context. */
static const struct {
    UCHAR Revision, Reserved;
    USHORT Control;
    ULONG Owner, Group, Sacl, Dacl;
    ACL Acl;
    struct {
        UCHAR Type, Flags;
        USHORT Size;
        ACCESS_MASK Mask;
        UCHAR Sid[12];
    } SystemAce;
    struct {
        UCHAR Type, Flags;
        USHORT Size;
        ACCESS_MASK Mask;
        UCHAR Sid[16];
    } AdminAce;
    UCHAR OwnerSid[12], GroupSid[16];
} diagSecurity = {
    1, 0, 0x9004, 72, 84, 0, 20,
    {2, 0, 52, 2, 0},
    {0, 0, 20, FILE_GENERIC_READ, {1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0}},
    {0, 0, 24, FILE_GENERIC_READ, {1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 32, 2, 0, 0}},
    {1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0},
    {1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 32, 2, 0, 0}
};
C_ASSERT(sizeof(diagSecurity) == 100);

static PVOID diagNdis(const char *name)
{
    return tableAddress(Wk51SystemNdis, Wk51SystemNdisCount, name);
}

/* DispatchCleanup and DispatchClose need no private state, including
 * after the last halt. Windows 2000 DDK ntddk.h and IoCompleteRequest. */
static NTSTATUS NTAPI diagClose(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    irp->IoStatus.Information = 0;
    irp->IoStatus.Status = STATUS_SUCCESS;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

/* Windows 2000 DDK DispatchCreate, DispatchDeviceControl,
 * NdisMRegisterDevice and the documented IRP, IO_STACK_LOCATION,
 * IO_SECURITY_CONTEXT and ACCESS_STATE declarations. Both paths require
 * PASSIVE_LEVEL and complete once after releasing the table lock. */
static NTSTATUS NTAPI diagDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION sp = IoGetCurrentIrpStackLocation(irp);
    PFILE_OBJECT file = sp->FileObject;
    ULONG bytes = 0;
    NTSTATUS status = STATUS_DELETE_PENDING;
    KIRQL irql;
    BOOLEAN create = sp->MajorFunction == IRP_MJ_CREATE;
    BOOLEAN admit = FALSE;
    BOOLEAN directRead = FALSE;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
        status = STATUS_INVALID_DEVICE_STATE;
    } else {
        if (create && irp->RequestorMode == UserMode) directRead = WkDiagDirectRead(sp);
        KeAcquireSpinLock(&diagLock, &irql);
        if (device == diagDevice && !diagClosing) {
            status = STATUS_ACCESS_DENIED;
            if (irp->RequestorMode == UserMode && file) {
                if (create) admit = directRead;
                else if (sp->Parameters.DeviceIoControl.IoControlCode != IOCTL_WK51_NDIS_SNAPSHOT)
                    status = STATUS_INVALID_DEVICE_REQUEST;
                else admit = file->FsContext == device;
            }
            if (admit && !diagActive++) KeClearEvent(&diagDrained);
        }
        KeReleaseSpinLock(&diagLock, irql);
    }
    if (admit && create) {
        PIO_SECURITY_CONTEXT sc = sp->Parameters.Create.SecurityContext;
        PGENERIC_MAPPING mapping = IoGetFileObjectGenericMapping();
        ACCESS_MASK desired = sc->DesiredAccess, granted = 0;

        BOOLEAN allowed = FALSE;

        RtlMapGenericMask(&desired, mapping);
        if (sc->AccessState) {
            /* 2000 DDK: lock the subject context around SeAccessCheck. */
            SeLockSubjectContext(&sc->AccessState->SubjectSecurityContext);
            allowed = SeAccessCheck((PSECURITY_DESCRIPTOR)&diagSecurity,
                &sc->AccessState->SubjectSecurityContext, TRUE, desired, 0, NULL,
                mapping, UserMode, &granted, &status);
            SeUnlockSubjectContext(&sc->AccessState->SubjectSecurityContext);
        }
        if (allowed && (granted & FILE_READ_DATA)) {
            file->FsContext = device;
            bytes = FILE_OPENED;
            status = STATUS_SUCCESS;
        } else status = STATUS_ACCESS_DENIED;
    } else if (admit) {
        PVOID buffer = irp->AssociatedIrp.SystemBuffer;
        int fill;
        KeAcquireSpinLock(&diagLock, &irql);
        fill = WkDiagFill(diagTable, 0, diagNow(), buffer,
            sp->Parameters.DeviceIoControl.InputBufferLength, buffer,
            sp->Parameters.DeviceIoControl.OutputBufferLength);
        KeReleaseSpinLock(&diagLock, irql);
        status = WkDiagNtStatus(fill);
        if (fill == WK_DIAG_OK) bytes = sizeof(WK_DIAG_REPLY);
    }

    irp->IoStatus.Information = bytes;
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    if (admit) {
        KeAcquireSpinLock(&diagLock, &irql);
        if (!--diagActive) KeSetEvent(&diagDrained, IO_NO_INCREMENT, FALSE);
        KeReleaseSpinLock(&diagLock, irql);
    }
    return status;
}

static PDRIVER_DISPATCH diagFunctions[IRP_MJ_MAXIMUM_FUNCTION + 1];

/* PASSIVE_LEVEL, Windows 2000 DDK MiniportInitialize/MiniportHalt and
 * NdisMRegisterDevice/NdisMDeregisterDevice. Serialize name ownership
 * through the last halt. Pending initializes count as owners until they
 * either succeed or roll back. */
static void diagTake(void)
{
    WK_DIAG_TABLE *table;
    WK51_DIAG_REGISTER_DEVICE registerDevice;
    WK51_DIAG_DEREGISTER_DEVICE deregisterDevice;
    WK51_ADAPTER *a;
    ULONG i, status;
    KIRQL old, irql;
    PDEVICE_OBJECT device;
    PVOID handle;

    KeWaitForSingleObject(&diagMutex, Executive, KernelMode, FALSE, NULL);
    ++diagUsers;
    if (diagDevice || !diagWrapper) goto done;
    registerDevice = (WK51_DIAG_REGISTER_DEVICE)diagNdis("NdisMRegisterDevice");
    deregisterDevice = (WK51_DIAG_DEREGISTER_DEVICE)diagNdis("NdisMDeregisterDevice");
    if (!registerDevice || !deregisterDevice) goto done;
    table = ExAllocatePoolWithTag(NonPagedPool, sizeof(*table), WK51_TAG);
    if (!table) goto done;
    zero(table, sizeof(*table));
    for (i = 0; i < WK_DIAG_ROWS; ++i) {
        WkDiagNtName(&diagName, diagNameText, L"\\Device\\", L"WKN51DIAG", i);
        WkDiagNtName(&diagLink, diagLinkText, L"\\DosDevices\\", L"WKN51DIAG", i);
        status = registerDevice(diagWrapper, &diagName, &diagLink, diagFunctions, &device, &handle);
        if (status == (ULONG)STATUS_OBJECT_NAME_COLLISION) continue;
        if (status == WK51_OK) {
            KeAcquireSpinLock(&lock, &old);
            for (a = adapters; a; a = a->Next)
                WkDiagPublish(table, WK_DIAG_REGISTER, &a->DiagTicket, &a->DiagRow, a->DiagRefresh);
            KeAcquireSpinLock(&diagLock, &irql);
            diagDeregister = deregisterDevice;
            diagHandle = handle;
            diagDevice = device;
            diagTable = table;
            diagClosing = FALSE;
            KeReleaseSpinLock(&diagLock, irql);
            KeReleaseSpinLock(&lock, old);
            goto done;
        }
        break;
    }
    ExFreePool(table);
done:
    KeReleaseMutex(&diagMutex, FALSE);
}

static void diagDrop(void)
{
    WK_DIAG_TABLE *table;
    KIRQL irql;

    KeWaitForSingleObject(&diagMutex, Executive, KernelMode, FALSE, NULL);
    if (!--diagUsers && diagDevice) {
        KeAcquireSpinLock(&diagLock, &irql);
        diagClosing = TRUE;
        KeReleaseSpinLock(&diagLock, irql);
        KeWaitForSingleObject(&diagDrained, Executive, KernelMode, FALSE, NULL);
        diagDeregister(diagHandle);
        KeAcquireSpinLock(&diagLock, &irql);
        table = diagTable;
        diagTable = NULL;
        diagDevice = NULL;
        diagHandle = NULL;
        KeReleaseSpinLock(&diagLock, irql);
        ExFreePool(table);
    }
    KeReleaseMutex(&diagMutex, FALSE);
}

#endif

#ifdef WK51_ADAPTER_DIAG
/* Producer lock held. Resident code and scalars follow the Windows 2000
 * DDK ndis.h <= DISPATCH_LEVEL OID and status completion contracts.
 * On 9x the native-probe publication only enters the VMM table lock. */
static void diagPublish(WK51_ADAPTER *a, ULONG operation)
{
#ifdef WK51_ROUTE_9X
    WK_DIAG_PUBLICATION publication;
    zero(&publication, sizeof(publication));
    publication.Ticket = &a->DiagTicket;
    publication.Row = &a->DiagRow;
    publication.RefreshTick = a->DiagRefresh;
    WkN51NativeProbe(WK51_DIAG_REGISTER + operation, &publication, NULL);
#else
    KIRQL old;
    KeAcquireSpinLock(&diagLock, &old);
    if (diagTable && !diagClosing)
        WkDiagPublish(diagTable, operation, &a->DiagTicket, &a->DiagRow, a->DiagRefresh);
    KeReleaseSpinLock(&diagLock, old);
#endif
}

static void diagLife(WK51_ADAPTER *a, ULONG life, ULONG operation)
{
    a->DiagRow.Lifecycle = life;
    diagPublish(a, operation);
}

#ifdef WK51_ROUTE_9X
/* Native 98 SE and Me NDIS function exports; the registration arrays
 * in docs/testing/ndis-51-catalogs.md identify both sets of exports. */
VOID WK51_API NdisMQueryInformationComplete(PVOID, ULONG);
VOID WK51_API NdisMSetInformationComplete(PVOID, ULONG);
VOID WK51_API NdisMIndicateStatus(PVOID, ULONG, PVOID, unsigned);
#endif

/* One outstanding query/set per miniport (DDK MiniportQueryInformation
 * and NdisMQueryInformationComplete). NDIS owns the nonpaged information
 * buffer and byte counts until synchronous return or completion. Sample
 * them before forwarding completion to NDIS. An inline completion can
 * win before the entry returns, so that path checks its generation. */
static void diagOidDone(WK51_ADAPTER *a, ULONG status)
{
    unsigned count;
    if (!a->DiagPending || status == WK51_PENDING) return;
    a->DiagPending = FALSE;
    if (status != WK51_OK) ++a->DiagRow.OidFailed;
    else if (!a->DiagSet && a->DiagDone && (count = *a->DiagDone) <= a->DiagLength) {
        ULONG sample;
        if (a->DiagOid == 0x0d010217UL && WkDiagLegacyBss(a->DiagBuffer, count, &sample)) {
            a->DiagWireless = TRUE;
            a->DiagRow.BssCount = sample;
            a->DiagRow.Valid |= WK_DIAG_BSS_COUNT | WK_DIAG_BSS_AGE;
            a->DiagRefresh = diagNow();
        } else if ((a->DiagOid == 0x0d010101UL && count == 6) ||
                   (a->DiagOid == 0x0d010102UL && count == 36)) {
            a->DiagWireless = TRUE;
        }
        if (a->DiagWireless && a->DiagMediaAssociation) {
            a->DiagRow.Association = a->DiagMediaAssociation;
            a->DiagRow.Valid |= WK_DIAG_ASSOCIATION;
        }
    }
    a->DiagBuffer = NULL;
    a->DiagDone = NULL;
    diagPublish(a, WK_DIAG_UPDATE);
}

/* The Me DDK inc/win_me/ndis.h and Windows 2000 DDK ndis.h expose these
 * slots in the NdisMQuery/SetInformationComplete and NdisMIndicateStatus
 * macros. In the 98 SE and Me NDIS.VXD images identified in record 0129,
 * object 4 initializes Status, QueryComplete and SetComplete at block
 * offsets 17Ch, 188h and 18Ch (SE: BE52h/BE79h/BE86h,
 * Me: BC43h/BC6Ah/BC77h). Chain the saved callbacks so the function and
 * macro forms observe the same operation. */
static void diagComplete(PVOID handle, ULONG status, BOOLEAN set)
{
    WK51_ADAPTER *a;
    WK51_DIAG_COMPLETE lower = NULL;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    a = find(handle, 1);
    if (a) {
        lower = (WK51_DIAG_COMPLETE)(set ? a->DiagSetComplete : a->DiagQueryComplete);
        if (a->DiagSet == set) diagOidDone(a, status);
        holdAdapter(a, 0);
    }
    KeReleaseSpinLock(&lock, old);
    if (!lower) {
#ifdef WK51_ROUTE_9X
        lower = set ? NdisMSetInformationComplete : NdisMQueryInformationComplete;
#else
        lower = (WK51_DIAG_COMPLETE)diagNdis(set ? "NdisMSetInformationComplete" : "NdisMQueryInformationComplete");
#endif
    }
    if (lower) lower(handle, status);
    if (a) drop(a, 0);
}

static VOID WK51_API diagQueryComplete(PVOID handle, ULONG status)
{ diagComplete(handle, status, FALSE); }

static VOID WK51_API diagSetComplete(PVOID handle, ULONG status)
{ diagComplete(handle, status, TRUE); }

static VOID WK51_API diagIndicate(PVOID handle, ULONG status, PVOID buffer, unsigned bytes)
{
    WK51_ADAPTER *a;
    WK51_DIAG_STATUS lower = NULL;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    a = find(handle, 1);
    if (a) {
        lower = (WK51_DIAG_STATUS)a->DiagStatus;
        holdAdapter(a, 0);
        if (status == 0x4001000bUL || status == 0x4001000cUL) {
            a->DiagMediaAssociation = status == 0x4001000bUL ? WK_DIAG_CONNECTED : WK_DIAG_DISCONNECTED;
            if (a->DiagWireless) {
                a->DiagRow.Association = a->DiagMediaAssociation;
                a->DiagRow.Valid |= WK_DIAG_ASSOCIATION;
                diagPublish(a, WK_DIAG_UPDATE);
            }
        }
    }
    KeReleaseSpinLock(&lock, old);
    if (!lower) {
#ifdef WK51_ROUTE_9X
        lower = NdisMIndicateStatus;
#else
        lower = (WK51_DIAG_STATUS)diagNdis("NdisMIndicateStatus");
#endif
    }
    if (lower) lower(handle, status, buffer, bytes);
    if (a) drop(a, 0);
}

static void diagSlots(WK51_ADAPTER *a, BOOLEAN install)
{
    WKN_MINIPORT_BLOCK *block = a->Handle;
    if (install) {
        if (block->QueryCompleteHandler && block->QueryCompleteHandler != (PVOID)diagQueryComplete) {
            a->DiagQueryComplete = block->QueryCompleteHandler;
            block->QueryCompleteHandler = (PVOID)diagQueryComplete;
        }
        if (block->SetCompleteHandler && block->SetCompleteHandler != (PVOID)diagSetComplete) {
            a->DiagSetComplete = block->SetCompleteHandler;
            block->SetCompleteHandler = (PVOID)diagSetComplete;
        }
        if (block->StatusHandler && block->StatusHandler != (PVOID)diagIndicate) {
            a->DiagStatus = block->StatusHandler;
            block->StatusHandler = (PVOID)diagIndicate;
        }
    } else {
        if (block->QueryCompleteHandler == (PVOID)diagQueryComplete)
            block->QueryCompleteHandler = a->DiagQueryComplete;
        if (block->SetCompleteHandler == (PVOID)diagSetComplete)
            block->SetCompleteHandler = a->DiagSetComplete;
        if (block->StatusHandler == (PVOID)diagIndicate)
            block->StatusHandler = a->DiagStatus;
    }
}

#ifdef WK51_ROUTE_DIAG
/* MiniportInitialize can indicate status after setting its attributes.
 * Recheck slots after the native wrapper has updated the block. */
static void diagRefreshSlots(PVOID handle)
{
    WK51_ADAPTER *a;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    a = find(handle, 1);
    if (a && a->State == INITIALIZING) diagSlots(a, TRUE);
    KeReleaseSpinLock(&lock, old);
}
#endif
#endif

/* PASSIVE_LEVEL, Windows 2000 DDK MiniportInitialize and MiniportHalt.
 * Close callback lookup and drain references under the same lock. */
static VOID discard(WK51_ADAPTER *a)
{
    WK51_ADAPTER **p;
    KIRQL old;
    for (;;) {
        waitIdle(a, 0);
        KeAcquireSpinLock(&lock, &old);
        if (!a->Refs) break;
        KeReleaseSpinLock(&lock, old);
    }
    for (p = &adapters; *p != a; p = &(*p)->Next) { }
    *p = a->Next;
#ifdef WK51_ADAPTER_DIAG
    diagOidDone(a, WK51_ABORTED);
    diagPublish(a, WK_DIAG_WITHDRAW);
    diagSlots(a, FALSE);
#endif
    KeReleaseSpinLock(&lock, old);
    freeTimers(a);
#ifdef WK51_ROUTE_9X
    closeMemoryReserve(a);
#endif
#ifdef WK51_NT_DIAG
    diagDrop();
#endif
    ExFreePool(a);
}
/* NDIS leaves the native descriptor and its buffers with the sender
 * on synchronous return or in ProtocolSendComplete. The sender pairs
 * prepare/release around that ownership interval, including retries. */
static WKN_PACKET *WK51_API prepareSend(PVOID binding, WKN_PACKET *native)
{
    WK51_SEND *s, *p;
    KIRQL old;
    if (!binding || !native) return NULL;
    s = ExAllocatePoolWithTag(NonPagedPool, sizeof(*s), WK51_TAG);
    if (!s) return NULL;
    zero(s, sizeof(*s)); s->Native = native; s->Binding = binding; s->Refs = 1;
    s->Protocol.Packet.Private = native->Private;
    s->Protocol.Packet.Private.NdisPacketOobOffset = FIELD_OFFSET(WK51_SHADOW, Oob);
    s->Miniport.Packet.Private.NdisPacketOobOffset = FIELD_OFFSET(WK51_SHADOW, Oob);
    KeAcquireSpinLock(&lock, &old);
    for (p = routedSends; p && p->Native != native; p = p->Next) { }
    if (!p) { s->Next = routedSends; routedSends = s; }
    KeReleaseSpinLock(&lock, old);
    if (!p) return &s->Protocol.Packet;
    ExFreePool(s);
    return NULL;
}
static VOID putSend(WK51_SEND *s)
{
    WK51_SEND **link;
    KIRQL old;
    unsigned refs;
    KeAcquireSpinLock(&lock, &old);
    refs = --s->Refs;
    if (!refs) {
        for (link = &routedSends; *link != s; link = &(*link)->Next) { }
        *link = s->Next;
    }
    KeReleaseSpinLock(&lock, old);
    if (!refs) ExFreePool(s);
}
static VOID WK51_API releaseSendPacket(WKN_PACKET *packet)
{
    WK51_SEND *s;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    for (s = routedSends; s && &s->Protocol.Packet != packet; s = s->Next) { }
    if (s && !s->Released) {
        s->Released = TRUE;
#ifdef WK51_MDL_TRANSLATION
        if (s->MdlHold && s->State == COMPLETED && !s->NativeOwned) s->Native = NULL;
#endif
    } else s = NULL;
    KeReleaseSpinLock(&lock, old);
    if (s) putSend(s);
}
/* Transfer the ownership reference under the lock; the caller drops it
 * outside the lock after its final use of the shadow. */
static BOOLEAN endOwnership(WK51_SEND *s)
{
    BOOLEAN owned = s->NativeOwned;
    s->NativeOwned = FALSE;
    return owned;
}
/* After surprise notification, native NDIS owns any remaining completion.
 * Keep the miniport shadow recognizable until Halt returns so a late
 * completion cannot be mistaken for an ordinary native packet. */
#ifdef WK51_MDL_TRANSLATION
static VOID clearMdlCounts(WKN_PACKET *packet)
{
    packet->Private.Count = packet->Private.TotalLength = packet->Private.PhysicalCount = 0;
    packet->Private.ValidCounts = FALSE;
}

static VOID finishMdlSend(WK51_SEND *s, WKN_PACKET *native)
{
    WKN_PACKET_OOB *oob;
    if (!s->ViewActive) return;
    if (s->Sg) {
        s->Miniport.Extension[WK51_SG_PACKET_INFO] = NULL;
        Wk51MdlReleaseSg(s->Sg);
        s->Sg = NULL;
    }
    s->Miniport.Packet.Private.Head = s->Miniport.Packet.Private.Tail = NULL;
    clearMdlCounts(&s->Miniport.Packet);
    if (native) {
        /* NDIS owns the OOB extent. No native extension slots are used. */
        oob = (WKN_PACKET_OOB *)((PUCHAR)native + native->Private.NdisPacketOobOffset);
        oob->TimeToSendLow = s->Miniport.Oob.TimeToSendLow;
        oob->TimeToSendHigh = s->Miniport.Oob.TimeToSendHigh;
    }
    Wk51MdlDetachView(&mdlRegistry, &s->View);
    s->ViewActive = FALSE;
}
#endif

static VOID retireSends(PVOID handle, BOOLEAN surprise)
{
    WK51_SEND **link, *s, *freeList = NULL;
#ifdef WK51_MDL_TRANSLATION
    WK51_SEND *retiredMdls = NULL;
#endif
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    for (link = &routedSends; (s = *link) != NULL; ) {
        if (!handle || s->Adapter == handle) {
#ifdef WK51_MDL_TRANSLATION
            if (s->MdlHold) {
                if (surprise) {
                    /* The native retirement owns the final status. The
                     * vendor still owns this view until it completes or halts. */
                    if (endOwnership(s)) --s->Refs;
                    s->Native = NULL;
                    link = &s->Next;
                    continue;
                }
                s->MdlHold = FALSE;
                s->RetireNext = retiredMdls;
                retiredMdls = s;
            }
#endif
            if (surprise && !s->RemovalHold) {
                s->RemovalHold = TRUE;
                ++s->Refs;
            }
            s->State = COMPLETED;
            s->Native = NULL;
            if (!surprise) s->Adapter = NULL;
            if (endOwnership(s)) --s->Refs;
            if (!surprise && s->RemovalHold) {
                s->RemovalHold = FALSE;
                --s->Refs;
            }
            if (!handle && !s->Released) {
                s->Released = TRUE;
#ifdef WK51_MDL_TRANSLATION
                if (!s->Ordinary)
#endif
                    --s->Refs;
            }
            if (!s->Refs) {
                *link = s->Next;
                s->Next = freeList;
                freeList = s;
                continue;
            }
        }
        link = &s->Next;
    }
    KeReleaseSpinLock(&lock, old);
#ifdef WK51_MDL_TRANSLATION
    while ((s = retiredMdls) != NULL) {
        retiredMdls = s->RetireNext;
        finishMdlSend(s, NULL);
        putSend(s);
    }
#endif
    while ((s = freeList) != NULL) {
        freeList = s->Next;
        ExFreePool(s);
    }
}
static VOID WK51_API routeSend(PULONG status, PVOID binding, WKN_PACKET *packet)
{
    WK51_SEND *s;
    WKN_PACKET *native = packet;
    KIRQL old;
#ifdef WK51_ROUTE_9X
    static unsigned traces;
    BOOLEAN trace = FALSE;
#endif
    KeAcquireSpinLock(&lock, &old);
    for (s = routedSends; s && &s->Protocol.Packet != packet; s = s->Next) { }
    if (s && !s->Released && !s->NativeOwned && s->Binding == binding &&
        (s->State == PREPARED || s->State == QUEUED)) {
        s->Cancelled = FALSE;
        s->CancelId = s->Protocol.Extension[8];
        s->State = QUEUED;
        s->NativeOwned = TRUE;
        s->Refs += 2; /* native ownership and this call */
        native = s->Native;
#ifdef WK51_ROUTE_9X
        /* Reserve a line under the lock. Port I/O runs after native send. */
        if (traces < 24) {
            ++traces;
            trace = TRUE;
        }
#endif
    } else if (s) {
        KeReleaseSpinLock(&lock, old);
        *status = WK51_FAILURE;
        return;
    }
    KeReleaseSpinLock(&lock, old);
    NdisSend(status, binding, native);
    if (s) {
        BOOLEAN put = FALSE;
#ifdef WK51_ROUTE_9X
        if (trace) routeStatus("prepared native send", *status);
#endif
        if (*status != WK51_PENDING) {
            KeAcquireSpinLock(&lock, &old);
            if (s->State == QUEUED) {
                if (*status != WK51_RESOURCES) s->State = COMPLETED;
                put = endOwnership(s);
            }
            KeReleaseSpinLock(&lock, old);
        }
        if (put) putSend(s);
        putSend(s);
    }
}
#ifdef WK51_MDL_TRANSLATION
static WK51_SEND *newMdlSend(WK51_ADAPTER *a, WKN_PACKET *native)
{
    WK51_SEND *s, *allocated = NULL;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    for (s = routedSends; s; s = s->Next)
        if (s->Ordinary && s->Adapter == a->Handle && s->State == COMPLETED && s->Refs == 1) break;
    if (!s) {
        KeReleaseSpinLock(&lock, old);
        allocated = ExAllocatePoolWithTag(NonPagedPool, sizeof(*allocated), WK51_TAG);
        if (!allocated) return NULL;
        zero(allocated, sizeof(*allocated));
        KeAcquireSpinLock(&lock, &old);
        s = allocated;
        s->Next = routedSends;
        routedSends = s;
        s->Ordinary = s->MdlHold = TRUE;
        s->Adapter = a->Handle;
    }
    /* The retired object is reusable after the dispatch and completion calls
     * leave. NDIS provides no generation in a reused packet pointer. */
    s->Native = native;
    s->NativeOwned = TRUE;
    s->Refs = 3;
    s->State = DISPATCHING;
    s->Deserialized = (BOOLEAN)((a->Attributes & WK51_DESERIALIZE) != 0);
    KeReleaseSpinLock(&lock, old);
    return s;
}

static VOID prepareMdlSend(WK51_ADAPTER *a, WK51_SEND *s, WKN_PACKET *native, ULONG *status)
{
    KIRQL old;
    zero(&s->Miniport, sizeof(s->Miniport));
    s->Miniport.Packet.Private = native->Private;
    s->Miniport.Packet.Private.Head = s->Miniport.Packet.Private.Tail = NULL;
    clearMdlCounts(&s->Miniport.Packet);
    s->Miniport.Packet.Private.NdisPacketOobOffset = FIELD_OFFSET(WK51_SHADOW, Oob);
    s->Miniport.Oob = *(WKN_PACKET_OOB *)((PUCHAR)native + native->Private.NdisPacketOobOffset);
    s->Miniport.Extension[8] = s->CancelId ? s : NULL;
    Wk51MdlCopySendInfo(&s->Miniport.Packet, native, NULL);
    if (Wk51MdlBuildView(&mdlRegistry, native->Private.Head, native->Private.Tail, &s->View)) {
        s->Miniport.Packet.Private.Head = s->View.Head;
        s->Miniport.Packet.Private.Tail = s->View.Tail;
        s->ViewActive = TRUE;
        if (!a->Sg) return;
        s->Miniport.Extension[WK51_SG_PACKET_INFO] = Wk51MdlMapSg(&mdlRegistry, &s->View, a->Sg, &s->Sg);
        if (s->Sg) return;
    }
    KeAcquireSpinLock(&lock, &old);
    *status = s->Cancelled ? WK51_ABORTED : WK51_RESOURCES;
    KeReleaseSpinLock(&lock, old);
}
#endif

static WK51_SEND *beginSend(WK51_ADAPTER *a, WKN_PACKET *native, ULONG *status)
{
    WK51_SEND *s;
    KIRQL old;
    BOOLEAN put = FALSE;
    KeAcquireSpinLock(&lock, &old);
    for (s = routedSends; s && s->Native != native; s = s->Next) { }
    if (s && s->State != QUEUED) *status = WK51_FAILURE;
    else if (s) {
        if (s->Cancelled) {
            s->State = COMPLETED;
            *status = WK51_ABORTED;
            put = endOwnership(s);
        } else {
            s->Adapter = a->Handle;
            s->Deserialized = (BOOLEAN)((a->Attributes & WK51_DESERIALIZE) != 0);
            s->State = DISPATCHING; ++s->Refs;
#ifdef WK51_MDL_TRANSLATION
            if (a->NativeSendComplete) {
                if (!s->MdlHold) { s->MdlHold = TRUE; ++s->Refs; }
                KeReleaseSpinLock(&lock, old);
                prepareMdlSend(a, s, native, status);
                return s;
            }
#endif
            s->Miniport.Packet.Private = native->Private;
            s->Miniport.Packet.Private.NdisPacketOobOffset = FIELD_OFFSET(WK51_SHADOW, Oob);
            s->Miniport.Oob = *(WKN_PACKET_OOB *)((PUCHAR)native + native->Private.NdisPacketOobOffset);
            s->Miniport.Extension[8] = s->CancelId ? s : NULL;
            KeReleaseSpinLock(&lock, old);
            return s;
        }
    }
    KeReleaseSpinLock(&lock, old);
    if (put) putSend(s);
#ifdef WK51_MDL_TRANSLATION
    if (!s && a->NativeSendComplete) {
        s = newMdlSend(a, native);
        if (s) prepareMdlSend(a, s, native, status);
        else *status = WK51_RESOURCES;
        return s;
    }
#endif
    return NULL;
}

static VOID nativeSendComplete(WK51_ADAPTER *a, PVOID handle, WKN_PACKET *packet, ULONG status)
{
#ifdef WK51_MDL_TRANSLATION
    if (a && a->NativeSendComplete) {
        a->NativeSendComplete(handle, packet, status);
        return;
    }
#else
    (void)a;
#endif
    NdisMSendComplete(handle, packet, status);
}

static VOID WK51_API routeSendComplete(PVOID handle, WKN_PACKET *packet, ULONG status);
static ULONG endSend(WK51_ADAPTER *a, WK51_SEND *s, ULONG status, BOOLEAN batch)
{
    KIRQL old;
    BOOLEAN put;
    KeAcquireSpinLock(&lock, &old);
    if (s->State == DISPATCHING && status == WK51_PENDING && s->Cancelled && chars.CancelSendPacketsHandler) {
        /* Leave the send in progress during this callback. A serialized
         * native send can return its completion in-band in this case. */
        KeReleaseSpinLock(&lock, old);
        chars.CancelSendPacketsHandler(a->Context, s);
        KeAcquireSpinLock(&lock, &old);
    }
#ifdef WK51_MDL_TRANSLATION
    if (s->MdlHold && s->State == DISPATCHING && s->Deserialized && status != WK51_PENDING) {
        KeReleaseSpinLock(&lock, old);
        routeSendComplete(a->Handle, &s->Miniport.Packet, status);
        putSend(s);
        return WK51_PENDING;
    }
    if (s->MdlHold && !s->Deserialized &&
        (s->State == COMPLETED || (s->State == DISPATCHING && status != WK51_PENDING))) {
        WKN_PACKET *native = s->Native;
        if (s->State == COMPLETED) status = s->CompletionStatus;
        s->State = FINISHING;
        KeReleaseSpinLock(&lock, old);
        finishMdlSend(s, native);
        KeAcquireSpinLock(&lock, &old);
        s->State = status == WK51_RESOURCES && !s->Ordinary ? QUEUED : COMPLETED;
        if (s->State == COMPLETED && (s->Ordinary || s->Released)) s->Native = NULL;
        put = s->State == COMPLETED && endOwnership(s);
        if (batch) packetStatus(native, status);
        KeReleaseSpinLock(&lock, old);
        if (put) putSend(s);
        putSend(s);
        return status;
    }
#endif
    if (s->State == COMPLETED) status = s->Deserialized ? WK51_PENDING : s->CompletionStatus;
    else if (status == WK51_PENDING) s->State = MINIPORT_PENDING;
    else if (status == WK51_RESOURCES) s->State = QUEUED;
    else s->State = COMPLETED;
    put = s->State == COMPLETED && endOwnership(s);
    if (batch && !s->Deserialized) packetStatus(s->Native, status);
    KeReleaseSpinLock(&lock, old);
    if (put) putSend(s);
    putSend(s);
    return status;
}
static VOID WK51_API routeSendComplete(PVOID handle, WKN_PACKET *packet, ULONG status)
{
    WK51_SEND *s;
    WK51_ADAPTER *a = NULL;
    BOOLEAN put = FALSE;
    KIRQL old;
#ifdef WK51_MDL_TRANSLATION
    BOOLEAN translated = FALSE;
#endif
    KeAcquireSpinLock(&lock, &old);
#ifdef WK51_MDL_TRANSLATION
    a = find(handle, 1);
    if (translateMdls && (!a || a->State == QUIESCED)) {
        KeReleaseSpinLock(&lock, old);
        return;
    }
#endif
    for (s = routedSends; s && &s->Miniport.Packet != packet; s = s->Next) { }
    if (s) {
        if (s->Adapter != handle || (s->State != DISPATCHING && s->State != MINIPORT_PENDING)) {
            KeReleaseSpinLock(&lock, old);
            return;
        }
        s->CompletionStatus = status;
        if (s->State == DISPATCHING && !s->Deserialized) {
            s->State = COMPLETED;
            KeReleaseSpinLock(&lock, old);
            return;
        }
        put = endOwnership(s);
        s->State = COMPLETED;
        packet = s->Native;
#ifdef WK51_MDL_TRANSLATION
        translated = s->MdlHold;
        if (s->Ordinary || (translated && s->Released)) s->Native = NULL;
#endif
    }
#ifdef WK51_MDL_TRANSLATION
    if (a && a->NativeSendComplete) {
        /* A completion can reenter the protocol and release either packet. */
        ++a->Refs;
        ++a->Calls;
        KeClearEvent(&a->Idle);
    } else a = NULL;
#endif
    KeReleaseSpinLock(&lock, old);
#ifdef WK51_MDL_TRANSLATION
    if (translated) finishMdlSend(s, packet);
    if (translateMdls && (!a || !translated || !packet)) {
        if (put) putSend(s);
        if (a) drop(a, 1);
        return;
    }
#endif
#ifdef WK51_ROUTE_9X
    {
        static ULONG traces;
        traceSend(&traces, "send complete", status);
    }
#endif
    nativeSendComplete(a, handle, packet, status);
    if (put) putSend(s);
#ifdef WK51_MDL_TRANSLATION
    if (a) drop(a, 1);
#endif
}
#ifdef WK51_MDL_TRANSLATION
static WKN_PACKET_OOB *packetOob(WKN_PACKET *packet)
{
    return (WKN_PACKET_OOB *)((PUCHAR)packet + packet->Private.NdisPacketOobOffset);
}

static WK51_RECEIVE **receiveLink(WKN_PACKET *packet)
{
    WK51_RECEIVE **link;
    for (link = &receivePackets; *link && (*link)->Packet != packet; link = &(*link)->Next) { }
    return link;
}

static WK51_MDL_POOL *newMdlPool(PULONG status, PVOID *out)
{
    *status = WK51_RESOURCES;
    *out = NULL;
    return Wk51MdlNewPool();
}

static VOID finishPoolAllocation(WK51_MDL_POOL *pool, PULONG status, PVOID *out,
                                 WK51_FREE_POOL freePool)
{
    if (*status != WK51_OK || !*out) {
        if (*out) freePool(*out);
        if (*status == WK51_OK) *status = WK51_RESOURCES;
        *out = NULL;
    }
    Wk51MdlPublishPool(&mdlRegistry, pool, *out, freePool);
}

static VOID WK51_API mdlAllocatePacketPool(PULONG status, PVOID *out, unsigned count, unsigned reserve)
{
    WK51_MDL_POOL *pool = newMdlPool(status, out);
    if (!pool) return;
    nativeAllocatePacketPool(status, out, count, reserve);
    finishPoolAllocation(pool, status, out, NdisFreePacketPool);
}

static VOID WK51_API mdlAllocatePacketPoolEx(PULONG status, PVOID *out, unsigned count,
                                            unsigned overflow, unsigned reserve)
{
    WK51_MDL_POOL *pool = newMdlPool(status, out);
    if (!pool) return;
    nativeAllocatePacketPoolEx(status, out, count, overflow, reserve);
    finishPoolAllocation(pool, status, out, NdisFreePacketPool);
}

static VOID WK51_API mdlFreePacketPool(PVOID pool)
{
    Wk51MdlFreePool(&mdlRegistry, pool, NdisFreePacketPool);
}

static VOID WK51_API mdlAllocateBufferPool(PULONG status, PVOID *out, unsigned count)
{
    WK51_MDL_POOL *pool = newMdlPool(status, out);
    if (!pool) return;
    nativeAllocateBufferPool(status, out, count);
    finishPoolAllocation(pool, status, out, mdlRegistry.Ops.FreeBufferPool);
}

static VOID WK51_API mdlFreeBufferPool(PVOID pool)
{
    Wk51MdlFreePool(&mdlRegistry, pool, mdlRegistry.Ops.FreeBufferPool);
}

static VOID mdlAllocatePacket(PULONG status, WKN_PACKET **out, PVOID pool, unsigned variant)
{
    WK51_RECEIVE *r;
    KIRQL old;

    *out = NULL;
    *status = WK51_RESOURCES;
    r = ExAllocatePoolWithTag(NonPagedPool, sizeof(*r), WK51_TAG);
    if (!r) return;
    zero(r, sizeof(*r));
    if (!Wk51MdlHoldPool(&mdlRegistry, pool, NdisFreePacketPool, &r->Pool)) {
        ExFreePool(r);
        return;
    }
    nativePacketAlloc[variant](status, out, pool);
    if (*status != WK51_OK || !*out) {
        if (*out) nativePacketFree[variant](*out);
        *out = NULL;
        if (*status == WK51_OK) *status = WK51_RESOURCES;
        Wk51MdlPutPool(&mdlRegistry, r->Pool);
        ExFreePool(r);
        return;
    }
    r->Packet = *out;
    KeAcquireSpinLock(&lock, &old);
    r->Next = receivePackets;
    receivePackets = r;
    KeReleaseSpinLock(&lock, old);
}

static VOID mdlFreePacket(WKN_PACKET *packet, unsigned variant)
{
    WK51_RECEIVE **link, *r;
    WK51_PACKET_FREE freePacket = nativePacketFree[variant];
    KIRQL old;

    KeAcquireSpinLock(&lock, &old);
    link = receiveLink(packet);
    r = *link;
    if (r && r->State != RX_IDLE) {
        /* A loan belongs to NDIS until its return. Remember a premature
         * free without letting the descriptor go back to its pool. */
        r->RequestedFree = TRUE;
        KeReleaseSpinLock(&lock, old);
        return;
    }
    if (r) *link = r->Next;
    KeReleaseSpinLock(&lock, old);
    freePacket(packet);
    if (r) {
        Wk51MdlPutPool(&mdlRegistry, r->Pool);
        ExFreePool(r);
    }
}

#define PACKET_WRAPPERS(suffix, variant) \
static VOID WK51_API mdlAllocatePacket##suffix(PULONG s, WKN_PACKET **p, PVOID pool) \
{ mdlAllocatePacket(s, p, pool, variant); } \
static VOID WK51_API mdlFreePacket##suffix(WKN_PACKET *p) \
{ mdlFreePacket(p, variant); }
PACKET_WRAPPERS(Normal, PACKET_NORMAL)
PACKET_WRAPPERS(Dpr, PACKET_DPR)
PACKET_WRAPPERS(NonInterlocked, PACKET_NONINTERLOCKED)
#undef PACKET_WRAPPERS

static VOID queueReceiveReturn(WK51_ADAPTER *a, WK51_RECEIVE *r)
{
    r->State = RX_QUEUED;
    r->ReturnNext = NULL;
    if (a->ReturnTail) a->ReturnTail->ReturnNext = r;
    else a->ReturnHead = r;
    a->ReturnTail = r;
}

static VOID finishReceive(WK51_ADAPTER *a, WK51_RECEIVE *r, BOOLEAN notify)
{
    WKN_PACKET *packet = r->Packet;
    BOOLEAN freePacket;
    KIRQL old;

    packet->Private.Head = r->Head;
    packet->Private.Tail = r->Tail;
    clearMdlCounts(packet);
    if (r->Resources) packetStatus(packet, WK51_RESOURCES);
    Wk51MdlFinishReceive(&mdlRegistry, &r->Twins);
    KeAcquireSpinLock(&lock, &old);
    freePacket = r->RequestedFree;
    r->Adapter = NULL;
    r->State = RX_IDLE;
    if (freePacket) *receiveLink(packet) = r->Next;
    KeReleaseSpinLock(&lock, old);
    if (freePacket) {
        /* A deferred free cannot rely on the caller's Dpr lock or IRQL. */
        packet->Private.Head = packet->Private.Tail = NULL;
        NdisFreePacket(packet);
        Wk51MdlPutPool(&mdlRegistry, r->Pool);
        ExFreePool(r);
    } else if (notify) chars.ReturnPacketHandler(a->Context, packet);
}

static VOID WK51_API drainReceiveReturns(PKDPC dpc, PVOID context, PVOID arg1, PVOID arg2)
{
    WK51_ADAPTER *a = context;
    WK51_RECEIVE *r;
    BOOLEAN notify;
    KIRQL old;
    (void)dpc; (void)arg1; (void)arg2;

    KeAcquireSpinLock(&lock, &old);
    while (!a->Calls && (r = a->ReturnHead) != NULL) {
        if (!(a->ReturnHead = r->ReturnNext)) a->ReturnTail = NULL;
        r->State = RX_RETURNING;
        notify = (BOOLEAN)(a->State != QUIESCED);
        ++a->Calls;
        KeReleaseSpinLock(&lock, old);
        finishReceive(a, r, notify);
        KeAcquireSpinLock(&lock, &old);
        --a->Calls;
    }
    a->ReturnDpcQueued = FALSE;
    --a->Refs;
    KeSetEvent(&a->Idle, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&lock, old);
}

static VOID WK51_API routePacketIndicate(PVOID handle, WKN_PACKET **packets, unsigned count)
{
    int active;
    WK51_ADAPTER *a = take(handle, 1, 1, &active);
    unsigned i;
    BOOLEAN deserialized;
    KIRQL old;

    if (!a) return;
    if (!a->NativeIndicate) { drop(a, active); return; }
    deserialized = (BOOLEAN)((a->Attributes & WK51_DESERIALIZE) != 0);
    for (i = 0; i < count; ++i) {
        WKN_PACKET *packet = packets[i];
        WK51_RECEIVE *r;
        WK51_PACKET_INDICATE indicate;
        BOOLEAN published, finish = FALSE;
        if (!packet) continue;
        KeAcquireSpinLock(&lock, &old);
        r = *receiveLink(packet);
        if (!r || r->State != RX_IDLE) {
            KeReleaseSpinLock(&lock, old);
            continue;
        }
        reconcileMdlSlots(a);
        indicate = admitsCalls(a) ? a->NativeIndicate : NULL;
        r->Adapter = a;
        r->ReturnContext = a->Context;
        r->State = RX_INDICATING;
        r->Head = packet->Private.Head;
        r->Tail = packet->Private.Tail;
        r->Resources = (BOOLEAN)((ULONG)packetOob(packet)->Status == WK51_RESOURCES);
        KeReleaseSpinLock(&lock, old);

        published = (BOOLEAN)(indicate && (r->Resources || chars.ReturnPacketHandler) &&
            Wk51MdlPrepareReceive(&mdlRegistry, r->Head, r->Tail, &r->Twins));
        if (published) {
            WKN_PACKET *indicated = packet;
            packet->Private.Head = r->Twins.Head;
            packet->Private.Tail = r->Twins.Tail;
            clearMdlCounts(packet);
            indicate(handle, &indicated, 1);
            {
                static ULONG traces;
                traceSend(&traces, "receive packet indicated", (ULONG)packetOob(packet)->Status);
            }
        }
        KeAcquireSpinLock(&lock, &old);
        if (!r->Resources && chars.ReturnPacketHandler &&
            (r->State == RX_INLINE || (!published && deserialized))) {
            queueReceiveReturn(a, r);
        } else if (published && !r->Resources &&
                   (deserialized || (ULONG)packetOob(packet)->Status == WK51_PENDING)) {
            r->State = RX_LOANED;
        } else {
            r->State = RX_RETURNING;
            finish = TRUE;
        }
        KeReleaseSpinLock(&lock, old);
        if (finish) {
            if (!published && !r->Resources) packetStatus(packet, WK51_OK);
            finishReceive(a, r, FALSE);
        }
    }
    drop(a, active);
}

static VOID returnReceive(WK51_ADAPTER *a, PVOID context, WKN_PACKET *packet)
{
    WK51_RECEIVE *r;
    BOOLEAN finish = FALSE, notify = FALSE;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    r = *receiveLink(packet);
    if (r && !r->Resources &&
        (r->Adapter && r->Adapter->State != QUIESCED ? r->Adapter == a : r->ReturnContext == context)) {
        if (r->State == RX_INDICATING) r->State = RX_INLINE;
        else if (r->State == RX_LOANED) {
            r->State = RX_RETURNING;
            finish = TRUE;
            notify = (BOOLEAN)(a && r->Adapter == a && a->State != QUIESCED);
        }
    }
    KeReleaseSpinLock(&lock, old);
    if (finish) finishReceive(a, r, notify);
}

static VOID finishTransfer(WK51_TRANSFER *t)
{
    t->Miniport.Packet.Private.Head = t->Miniport.Packet.Private.Tail = NULL;
    clearMdlCounts(&t->Miniport.Packet);
    Wk51MdlDetachView(&mdlRegistry, &t->View);
}

static ULONG transferResult(WK51_TRANSFER *t, ULONG status, unsigned *done)
{
    if (*done <= t->Limit && status != WK51_PENDING) return status;
    *done = 0;
    return WK51_FAILURE;
}

static VOID WK51_API routeTdComplete(PVOID handle, WKN_PACKET *packet, ULONG status, unsigned done)
{
    int active;
    WK51_ADAPTER *a = take(handle, 1, 1, &active);
    WK51_TRANSFER *t;
    WKN_PACKET *native = NULL;
    BOOLEAN claimed = FALSE;
    KIRQL old;

    if (!a) return;
    KeAcquireSpinLock(&lock, &old);
    for (t = a->Transfers; t && &t->Miniport.Packet != packet; t = t->Next) { }
    if (t && t->State == DISPATCHING) {
        t->Status = status;
        t->Done = done;
        t->State = FINISHING; /* Dispatch still owns the descriptor. */
    } else if (t && t->State == MINIPORT_PENDING) {
        t->State = FINISHING;
        native = t->Native;
        t->Native = NULL;
        claimed = TRUE;
    }
    KeReleaseSpinLock(&lock, old);
    if (claimed) {
        status = transferResult(t, status, &done);
        finishTransfer(t);
        if (native) a->NativeTdComplete(handle, native, status, done);
        KeAcquireSpinLock(&lock, &old);
        t->State = COMPLETED;
        KeReleaseSpinLock(&lock, old);
    }
    drop(a, active);
}

static ULONG transferMdl(WK51_ADAPTER *a, WKN_PACKET *packet, unsigned *done,
                         PVOID receive, unsigned offset, unsigned n)
{
    WK51_TRANSFER *t;
    ULONG status = WK51_RESOURCES;
    unsigned moved = 0;
    KIRQL old;

    KeAcquireSpinLock(&lock, &old);
    for (t = a->Transfers; t && t->State != COMPLETED; t = t->Next) { }
    if (t) t->State = PREPARED;
    KeReleaseSpinLock(&lock, old);
    if (!t) {
        t = ExAllocatePoolWithTag(NonPagedPool, sizeof(*t), WK51_TAG);
        if (!t) return status;
        zero(t, sizeof(*t));
        t->State = PREPARED;
        KeAcquireSpinLock(&lock, &old);
        t->Next = a->Transfers;
        a->Transfers = t;
        KeReleaseSpinLock(&lock, old);
    }
    if (Wk51MdlBuildView(&mdlRegistry, packet->Private.Head, packet->Private.Tail, &t->View)) {
        zero(&t->Miniport, sizeof(t->Miniport));
        t->Miniport.Packet.Private = packet->Private;
        t->Miniport.Packet.Private.NdisPacketOobOffset = FIELD_OFFSET(WK51_SHADOW, Oob);
        t->Miniport.Packet.Private.Head = t->View.Head;
        t->Miniport.Packet.Private.Tail = t->View.Tail;
        t->Miniport.Oob = *packetOob(packet);
        clearMdlCounts(&t->Miniport.Packet);
        t->Limit = n < t->View.Length ? n : t->View.Length;
        KeAcquireSpinLock(&lock, &old);
        t->Native = packet;
        t->State = DISPATCHING;
        KeReleaseSpinLock(&lock, old);

        status = chars.TransferDataHandler(&t->Miniport.Packet, &moved, a->Context, receive, offset, n);
        KeAcquireSpinLock(&lock, &old);
        if (t->State == FINISHING) {
            status = t->Status;
            moved = t->Done;
        } else if (status == WK51_PENDING) {
            t->State = MINIPORT_PENDING;
            KeReleaseSpinLock(&lock, old);
            return status;
        }
        t->Native = NULL;
        t->State = FINISHING;
        KeReleaseSpinLock(&lock, old);
        status = transferResult(t, status, &moved);
        finishTransfer(t);
        *done = moved;
    }
    KeAcquireSpinLock(&lock, &old);
    t->State = COMPLETED;
    KeReleaseSpinLock(&lock, old);
    return status;
}

static VOID revokeTransfers(WK51_ADAPTER *a)
{
    WK51_TRANSFER *t;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    for (t = a->Transfers; t; t = t->Next) t->Native = NULL;
    KeReleaseSpinLock(&lock, old);
}

/* XP DDK MiniportReset: after reset the miniport cannot complete old sends.
 * Native NDIS retires serialized sends; a deserialized send needs completion
 * through its saved native handler. Keep admission closed during both. */
static VOID resetSgSends(WK51_ADAPTER *a)
{
    WK51_SEND *s, *pending = NULL;
    KIRQL old;

    KeAcquireSpinLock(&lock, &old);
    for (s = routedSends; s; s = s->Next) {
        if (s->Adapter != a->Handle || s->State != MINIPORT_PENDING || !s->Sg) continue;
        s->State = FINISHING;
        s->RetireNext = pending;
        pending = s;
    }
    KeReleaseSpinLock(&lock, old);

    while ((s = pending) != NULL) {
        WKN_PACKET *native;
        BOOLEAN put;
        pending = s->RetireNext;
        finishMdlSend(s, NULL);
        KeAcquireSpinLock(&lock, &old);
        native = s->Native;
        if (s->Ordinary || s->Released) s->Native = NULL;
        put = endOwnership(s);
        s->State = COMPLETED;
        KeReleaseSpinLock(&lock, old);
        if (native && s->Deserialized) nativeSendComplete(a, a->Handle, native, WK51_ABORTED);
        if (put) putSend(s);
    }
}

static BOOLEAN mdlSlotsIntact(WK51_ADAPTER *a);
static BOOLEAN endMdlReset(WK51_ADAPTER *a, ULONG *status)
{
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    if (!a->Resetting || a->ResetDraining) {
        KeReleaseSpinLock(&lock, old);
        return FALSE;
    }
    if (a->Sg) {
        a->ResetDraining = TRUE;
        KeReleaseSpinLock(&lock, old);
        resetSgSends(a);
        KeAcquireSpinLock(&lock, &old);
        a->ResetDraining = FALSE;
    }
    a->Resetting = FALSE;
    reconcileMdlSlots(a);
    if (a->SlotsLost) *status = WK51_FAILURE;
    KeReleaseSpinLock(&lock, old);
    return TRUE;
}

static VOID WK51_API routeResetComplete(PVOID handle, ULONG status, BOOLEAN addressing)
{
    int active;
    WK51_ADAPTER *a = take(handle, 1, 1, &active);

    if (!a) return;
    if (endMdlReset(a, &status) && a->NativeResetComplete)
        a->NativeResetComplete(handle, status, addressing);
    drop(a, active);
}

static BOOLEAN mdlSlotsIntact(WK51_ADAPTER *a)
{
    WKN_MINIPORT_BLOCK *block = a->Handle;
    return (BOOLEAN)(block->SendCompleteHandler == (PVOID)routeSendComplete &&
        block->PacketIndicateHandler == (PVOID)routePacketIndicate &&
        block->TDCompleteHandler == (PVOID)routeTdComplete &&
        block->ResetCompleteHandler == (a->NativeResetComplete ? (PVOID)routeResetComplete : NULL));
}

static const WK51_NDIS_PROFILE ndisProfiles[] = {
    {0x44d0, 0x57b0, 0x5870, 0x1280, 0x78b0, {0, 0}},
    {0x57c0, 0x1ea0, 0x1f40, 0x11f0, 0x6b80, {0x7b50, 0x75c0}}
};

static VOID identifyNdisProfile(WK51_ADAPTER *a)
{
    ULONG_PTR td = (ULONG_PTR)a->NativeTdComplete;
    ULONG_PTR send = (ULONG_PTR)a->NativeSendComplete;
    ULONG_PTR indicate = (ULONG_PTR)a->NativeIndicate;
    unsigned i;

    /* These three targets are in one relocated LE object. Record 0129
     * identifies the providers without relying on the OS version. */
    for (i = 0; i < sizeof(ndisProfiles) / sizeof(ndisProfiles[0]); ++i) {
        const WK51_NDIS_PROFILE *p = &ndisProfiles[i];
        ULONG_PTR code = td - p->TdComplete;

        if (td <= p->TdComplete || indicate < code || send < code) continue;
        if ((indicate - code == p->IndicateInitial || indicate - code == p->IndicateEthernet) &&
            (send - code == p->SendInitial || send - code == p->SendDeserialized)) {
            a->NdisProfile = p;
            a->NdisCode = code;
            return;
        }
    }
}

static BOOLEAN isNdisIndicateTarget(const WK51_NDIS_PROFILE *p, ULONG_PTR offset)
{
    return (BOOLEAN)(offset == p->IndicateInitial || offset == p->IndicateEthernet ||
        (offset && (offset == p->IndicateAlternate[0] || offset == p->IndicateAlternate[1])));
}

static BOOLEAN isNdisSendTarget(const WK51_ADAPTER *a, ULONG_PTR target)
{
    const WK51_NDIS_PROFILE *p = a->NdisProfile;
    ULONG_PTR offset = target - a->NdisCode;
    return (BOOLEAN)(target && (target == (ULONG_PTR)a->NativeSendComplete ||
        (p && target >= a->NdisCode && (offset == p->SendInitial || offset == p->SendDeserialized))));
}

/* The adapter lock serializes replacement, target updates and admission. */
static VOID reconcileMdlSlots(WK51_ADAPTER *a)
{
    WKN_MINIPORT_BLOCK *block = a->Handle;
    const WK51_NDIS_PROFILE *p = a->NdisProfile;
    ULONG_PTR code = a->NdisCode, target;

    if (!a->NativeSendComplete) return;
    target = (ULONG_PTR)block->PacketIndicateHandler;
    if (target == (ULONG_PTR)a->NativeIndicate ||
        (p && target >= code && isNdisIndicateTarget(p, target - code))) {
        a->NativeIndicate = (WK51_PACKET_INDICATE)target;
        block->PacketIndicateHandler = (PVOID)routePacketIndicate;
    }
    target = (ULONG_PTR)block->SendCompleteHandler;
    if (isNdisSendTarget(a, target)) {
        a->NativeSendComplete = (WK51_SEND_COMPLETE)target;
        block->SendCompleteHandler = (PVOID)routeSendComplete;
    }
    if (block->TDCompleteHandler == (PVOID)a->NativeTdComplete)
        block->TDCompleteHandler = (PVOID)routeTdComplete;
    if (block->ResetCompleteHandler == (PVOID)a->NativeResetComplete && a->NativeResetComplete)
        block->ResetCompleteHandler = (PVOID)routeResetComplete;
    if (!mdlSlotsIntact(a)) a->SlotsLost = TRUE;
}

static WK51_MDL_TIMER *findMdlTimer(WKN_MINIPORT_TIMER *timer, WK51_ADAPTER **adapter)
{
    WK51_ADAPTER *a;
    WK51_MDL_TIMER *entry;

    for (a = adapters; a; a = a->Next)
        for (entry = a->Timers; entry; entry = entry->Next)
            if (entry->Timer == timer) {
                if (adapter) *adapter = a;
                return entry;
            }
    return NULL;
}

static VOID WK51_API mdlTimer(PVOID arg0, PVOID timer, PVOID arg2, PVOID arg3)
{
    WK51_ADAPTER *a;
    WK51_MDL_TIMER *entry;
    WK51_TIMER_FUNCTION function = NULL;
    PVOID context = NULL;
    KIRQL old;

    KeAcquireSpinLock(&lock, &old);
    entry = findMdlTimer(timer, &a);
    if (entry && (a->State == LIVE || a->State == INITIALIZING)) {
        reconcileMdlSlots(a);
        /* The vendor may complete a pending reset or packet from a timer.
         * The packet dispatchers enforce their own admission rules. */
        if (entry->Function && !a->SlotsLost) {
            holdAdapter(a, 1);
            function = entry->Function;
            context = entry->Context;
        }
    }
    KeReleaseSpinLock(&lock, old);
    if (function) {
        function(arg0, context, arg2, arg3);
        drop(a, 1);
    }
}

static VOID initializeMdlTimer(WKN_MINIPORT_TIMER *timer, PVOID handle, PVOID function, PVOID context)
{
    WK51_ADAPTER *a;
    WK51_MDL_TIMER *entry, *allocated = NULL;
    KIRQL old;

    KeAcquireSpinLock(&lock, &old);
    a = find(handle, 1);
    if (!a || a->State == QUIESCED || !a->NdisProfile) {
        KeReleaseSpinLock(&lock, old);
        NdisMInitializeTimer(timer, handle, function, context);
        return;
    }
    holdAdapter(a, 0);
    entry = findMdlTimer(timer, NULL);
    if (!entry) {
        KeReleaseSpinLock(&lock, old);
        allocated = ExAllocatePoolWithTag(NonPagedPool, sizeof(*entry), WK51_TAG);
        KeAcquireSpinLock(&lock, &old);
        entry = findMdlTimer(timer, NULL);
        if (!entry && allocated) {
            entry = allocated;
            allocated = NULL;
            entry->Timer = timer;
            entry->Next = a->Timers;
            a->Timers = entry;
        }
    }
    if (entry) {
        entry->Function = (WK51_TIMER_FUNCTION)function;
        entry->Context = context;
    } else a->SlotsLost = TRUE;
    KeReleaseSpinLock(&lock, old);
    if (allocated) ExFreePool(allocated);
    NdisMInitializeTimer(timer, handle, (PVOID)mdlTimer, timer);
    drop(a, 0);
}

static VOID releaseTransfers(WK51_ADAPTER *a)
{
    WK51_TRANSFER *t;
    while ((t = a->Transfers) != NULL) {
        a->Transfers = t->Next;
        finishTransfer(t);
        ExFreePool(t);
    }
}

static VOID closeMdlAdapter(WK51_ADAPTER *a)
{
    WKN_MINIPORT_BLOCK *block = a->Handle;
    WK51_RECEIVE *r;
    WK51_MDL_TIMER *timer, *next;
    BOOLEAN lateLoan = FALSE;
    KIRQL old;

    KeAcquireSpinLock(&lock, &old);
    a->State = QUIESCED;
    for (r = receivePackets; r; r = r->Next) {
        if (r->Adapter == a && r->State == RX_LOANED) {
            /* Native NDIS still owns the packet. A later ReturnPacket can
             * restore it without calling back into the halted miniport. */
            r->Adapter = NULL;
            lateLoan = TRUE;
        }
    }
    KeReleaseSpinLock(&lock, old);
    waitIdle(a, 0);
    if (lateLoan) DbgPrint("WKN51R: receive loan outlived miniport halt\n");
    KeAcquireSpinLock(&lock, &old);
    if (block->SendCompleteHandler == (PVOID)routeSendComplete)
        block->SendCompleteHandler = (PVOID)a->NativeSendComplete;
    if (block->PacketIndicateHandler == (PVOID)routePacketIndicate)
        block->PacketIndicateHandler = (PVOID)a->NativeIndicate;
    if (block->TDCompleteHandler == (PVOID)routeTdComplete)
        block->TDCompleteHandler = (PVOID)a->NativeTdComplete;
    if (a->NativeResetComplete && block->ResetCompleteHandler == (PVOID)routeResetComplete)
        block->ResetCompleteHandler = (PVOID)a->NativeResetComplete;
    timer = a->Timers;
    a->Timers = NULL;
    KeReleaseSpinLock(&lock, old);
    while (timer) {
        next = timer->Next;
        ExFreePool(timer);
        timer = next;
    }
    releaseTransfers(a);
}

static VOID releaseReceivePackets(VOID)
{
    WK51_RECEIVE *r;
    /* System unload is the final native callback fence. The miniport
     * normally frees its allocations in Halt or its unload callback. */
    while ((r = receivePackets) != NULL) {
        receivePackets = r->Next;
        r->Packet->Private.Head = r->Packet->Private.Tail = NULL;
        Wk51MdlFinishReceive(&mdlRegistry, &r->Twins);
        NdisFreePacket(r->Packet);
        Wk51MdlPutPool(&mdlRegistry, r->Pool);
        ExFreePool(r);
    }
}
#endif
static VOID WK51_API shutdown51(PVOID context)
{
    /* NDIS can call this at HIGH_LEVEL. Halt deregisters before discard. */
    WK51_ADAPTER *a = context;
    if (chars.AdapterShutdownHandler) chars.AdapterShutdownHandler(a->Context);
}
static VOID noteAttributes(PVOID h, PVOID c, ULONG flags)
{
    WK51_ADAPTER *a; KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    a = find(h, 1);
    if (a) {
        a->Context = c;
        a->Attributes = flags;
#ifdef WK51_MDL_TRANSLATION
        if (a->State == INITIALIZING && a->NativeSendComplete && !mdlSlotsIntact(a))
            a->SlotsLost = TRUE;
#endif
    }
    KeReleaseSpinLock(&lock, old);
}

#ifdef WK51_MDL_TRANSLATION
static VOID refreshAttributeSlots(PVOID h)
{
    WKN_MINIPORT_BLOCK *block = h;
    WK51_ADAPTER *a;
    PVOID complete;
    KIRQL old;

    KeAcquireSpinLock(&lock, &old);
    a = find(h, 1);
    if (a && a->State == INITIALIZING && a->NativeSendComplete && !a->SlotsLost) {
        /* NDIS.VXD can install its deserialized completion at +0xec
         * during either attributes call. Only accept the replacement
         * across that call with the wrappers intact at entry. */
        complete = block->SendCompleteHandler;
        if (complete != (PVOID)routeSendComplete) {
            if (isNdisSendTarget(a, (ULONG_PTR)complete)) {
                a->NativeSendComplete = (WK51_SEND_COMPLETE)complete;
                block->SendCompleteHandler = (PVOID)routeSendComplete;
            } else a->SlotsLost = TRUE;
        }
        if (!mdlSlotsIntact(a)) a->SlotsLost = TRUE;
    }
    KeReleaseSpinLock(&lock, old);
}
#endif

VOID WK51_API Wk51Attributes(PVOID h, PVOID c, unsigned seconds, ULONG flags, int type)
{
    noteAttributes(h, c, flags);
    NdisMSetAttributesEx(h, c, seconds, flags, type);
#ifdef WK51_ROUTE_DIAG
    diagRefreshSlots(h);
#endif
#ifdef WK51_MDL_TRANSLATION
    refreshAttributeSlots(h);
#endif
}
VOID WK51_API Wk51AttributesLegacy(PVOID h, PVOID c, BOOLEAN busMaster, int type)
{
    noteAttributes(h, c, busMaster ? 0x08UL : 0);
    NdisMSetAttributes(h, c, busMaster, type);
#ifdef WK51_ROUTE_DIAG
    diagRefreshSlots(h);
#endif
#ifdef WK51_MDL_TRANSLATION
    refreshAttributeSlots(h);
#endif
}
VOID WK51_API Wk51RegisterShutdown(PVOID h, PVOID c, PVOID f)
{
    WK51_ADAPTER *a; KIRQL old;
    KeAcquireSpinLock(&lock, &old); a = find(h, 1);
    if (a) a->Shutdown = TRUE;
    KeReleaseSpinLock(&lock, old);
    NdisMRegisterAdapterShutdownHandler(h, c, f);
}
VOID WK51_API Wk51DeregisterShutdown(PVOID h)
{
    WK51_ADAPTER *a; KIRQL old;
    KeAcquireSpinLock(&lock, &old); a = find(h, 1);
    if (a) a->Shutdown = FALSE;
    KeReleaseSpinLock(&lock, old);
    NdisMDeregisterAdapterShutdownHandler(h);
}
static ULONG WK51_API initialize(PULONG error, unsigned *selected, unsigned *media, unsigned count, PVOID h, PVOID config)
{
    WK51_ADAPTER *a;
    ULONG status;
    unsigned profile;
    KIRQL old;
#ifdef WK51_MDL_TRANSLATION
    BOOLEAN haltOnFailure = FALSE;
#endif
    a = ExAllocatePoolWithTag(NonPagedPool, sizeof(*a), WK51_TAG);
    if (!a) return WK51_RESOURCES;
    zero(a, sizeof(*a)); a->Handle = h; a->Calls = a->Refs = 1;
    KeInitializeEvent(&a->Idle, NotificationEvent, TRUE);
    NdisMGetDeviceProperty(h, NULL, &a->Device, NULL, NULL, NULL);
#ifdef WK51_NT_DIAG
    diagTake();
#endif
    KeAcquireSpinLock(&lock, &old); a->Next = adapters; adapters = a;
#ifdef WK51_ADAPTER_DIAG
#ifdef WK51_ROUTE_9X
    a->DiagRow.Route = WK_DIAG_ROUTE_B;
#else
    a->DiagRow.Route = WK_DIAG_ROUTE_2000;
#endif
    a->DiagRow.Provider = WK_DIAG_WKN51;
    a->DiagRow.Valid = WK_DIAG_OIDS;
    diagSlots(a, TRUE);
    diagLife(a, WK_DIAG_STARTING, WK_DIAG_REGISTER);
#endif
    KeReleaseSpinLock(&lock, old);
#ifdef WK51_MDL_TRANSLATION
    if (translateMdls) {
        WKN_MINIPORT_BLOCK *block = h;
        a->NativeSendComplete = (WK51_SEND_COMPLETE)block->SendCompleteHandler;
        a->NativeIndicate = (WK51_PACKET_INDICATE)block->PacketIndicateHandler;
        a->NativeTdComplete = (WK51_TD_COMPLETE)block->TDCompleteHandler;
        a->NativeResetComplete = (WK51_RESET_COMPLETE)block->ResetCompleteHandler;
        if (!a->NativeSendComplete || a->NativeSendComplete == routeSendComplete ||
            !a->NativeIndicate || a->NativeIndicate == routePacketIndicate ||
            !a->NativeTdComplete || a->NativeTdComplete == routeTdComplete ||
            a->NativeResetComplete == routeResetComplete) {
            a->NativeSendComplete = NULL;
            a->NativeIndicate = NULL;
            a->NativeTdComplete = NULL;
            status = WK51_FAILURE;
            goto failed;
        }
        KeInitializeDpc(&a->ReturnDpc, drainReceiveReturns, a);
        identifyNdisProfile(a);
        block->SendCompleteHandler = (PVOID)routeSendComplete;
        block->PacketIndicateHandler = (PVOID)routePacketIndicate;
        block->TDCompleteHandler = (PVOID)routeTdComplete;
        if (a->NativeResetComplete) block->ResetCompleteHandler = (PVOID)routeResetComplete;
    }
#endif
#ifdef WK51_ROUTE_9X
    WknLowOpen(&a->LowHold);
    WknLowOpen(&a->OwnHold);
    openMemoryReserve(a);
#endif
    status = chars.InitializeHandler(error, selected, media, count, h, config);
#ifdef WK51_ROUTE_9X
    releaseLowBlocks(a);
#endif
#ifdef WK51_MDL_TRANSLATION
    if (status == WK51_OK && a->NativeSendComplete && (a->SlotsLost || !mdlSlotsIntact(a))) {
        KeAcquireSpinLock(&lock, &old); a->SlotsLost = TRUE; KeReleaseSpinLock(&lock, old);
        haltOnFailure = TRUE;
        status = WK51_FAILURE;
    }
failed:
#endif
    if (status != WK51_OK) {
        KeAcquireSpinLock(&lock, &old);
        a->State = HALTING;
#ifdef WK51_ADAPTER_DIAG
        diagLife(a, WK_DIAG_FAILED, WK_DIAG_UPDATE);
#endif
#ifdef WK51_MDL_TRANSLATION
        /* A failed Initialize may already have freed the vendor context.
         * Only a successful Initialize requires a Halt and vendor returns. */
        if (a->NativeSendComplete && !haltOnFailure) a->State = QUIESCED;
#endif
        KeReleaseSpinLock(&lock, old);
        drop(a, 1); waitIdle(a, 0); stopTimers(a);
#ifdef WK51_MDL_TRANSLATION
        if (haltOnFailure) chars.HaltHandler(a->Context);
#endif
        if (a->Shutdown) NdisMDeregisterAdapterShutdownHandler(h);
#ifdef WK51_MDL_TRANSLATION
        if (a->NativeSendComplete) {
            closeMdlAdapter(a);
            Wk51MdlDrainDma(&mdlRegistry, h);
            retireSends(h, FALSE);
            if (a->Sg) Wk51MdlDestroySg(a->Sg);
        }
#endif
        discard(a); return status;
    }
    /* Keep an owner reference through the initial event, so a concurrent
     * halt cannot reclaim the entry or the miniport context under it. */
    if (!a->Shutdown && chars.AdapterShutdownHandler) {
        NdisMRegisterAdapterShutdownHandler(h, a, (PVOID)shutdown51);
        KeAcquireSpinLock(&lock, &old); a->Shutdown = TRUE; KeReleaseSpinLock(&lock, old);
    }
    for (;;) {
        KeAcquireSpinLock(&lock, &old);
        profile = a->Profile = powerProfile;
        KeReleaseSpinLock(&lock, old);
        if (chars.PnPEventNotifyHandler)
            chars.PnPEventNotifyHandler(a->Context, WK51_PROFILE, &profile, sizeof(profile));
        KeAcquireSpinLock(&lock, &old);
        if (profile == powerProfile || !chars.PnPEventNotifyHandler) break;
        KeReleaseSpinLock(&lock, old);
    }
    if (a->State == INITIALIZING) {
        a->State = LIVE;
#ifdef WK51_ADAPTER_DIAG
        diagSlots(a, TRUE);
        diagLife(a, WK_DIAG_RUNNING, WK_DIAG_UPDATE);
#endif
    }
    a->MediaAsk = TRUE;
    KeReleaseSpinLock(&lock, old);
    drop(a, 1);
    return status;
}
static VOID tellSurprise(WK51_ADAPTER *a)
{
    if (chars.PnPEventNotifyHandler) chars.PnPEventNotifyHandler(a->Context, WK51_SURPRISE, NULL, 0);
}
static VOID WK51_API halt(PVOID c)
{
    WK51_ADAPTER *a; KIRQL old;
#ifdef WK51_ROUTE_9X
    BOOLEAN notify;
#endif
    KeAcquireSpinLock(&lock, &old); a = find(c, 0);
#ifdef WK51_ROUTE_9X
    /* NDIS.VXD owns the halt callback even on paths without PnP IRPs. */
    notify = a && a->State == LIVE && !a->Orderly && (a->Attributes & WK51_SURPRISE_OK);
#endif
    if (a) {
        a->State = HALTING;
#ifdef WK51_ADAPTER_DIAG
        diagLife(a, WK_DIAG_STOPPING, WK_DIAG_UPDATE);
#endif
    }
    KeReleaseSpinLock(&lock, old);
    if (a) { waitIdle(a, 0); stopTimers(a); }
#ifdef WK51_ROUTE_9X
    if (notify) tellSurprise(a);
#endif
    chars.HaltHandler(c);
    if (!a) {
#ifdef WK51_ROUTE_9X
        reportMemoryReserve("halt");
#endif
        return;
    }
#ifdef WK51_MDL_TRANSLATION
    if (a->NativeSendComplete) {
        closeMdlAdapter(a);
        Wk51MdlDrainDma(&mdlRegistry, a->Handle);
    }
#endif
    retireSends(a->Handle, FALSE);
#ifdef WK51_MDL_TRANSLATION
    if (a->Sg) Wk51MdlDestroySg(a->Sg);
#endif
    if (a->Shutdown) NdisMDeregisterAdapterShutdownHandler(a->Handle);
#ifdef WK51_ADAPTER_DIAG
    KeAcquireSpinLock(&lock, &old);
    diagLife(a, WK_DIAG_STOPPED, WK_DIAG_UPDATE);
    KeReleaseSpinLock(&lock, old);
#endif
    discard(a);
#ifdef WK51_ROUTE_9X
    reportMemoryReserve("halt");
#endif
}
static NTSTATUS pnp(PDEVICE_OBJECT device, PIRP irp)
{
    WK51_ADAPTER *a = NULL, *p;
    KIRQL old;
    UCHAR minor = IoGetCurrentIrpStackLocation(irp)->MinorFunction;
#ifdef WK51_ROUTE_9X
    if (minor == IRP_MN_QUERY_REMOVE_DEVICE || minor == IRP_MN_CANCEL_REMOVE_DEVICE ||
        minor == IRP_MN_STOP_DEVICE) {
        KeAcquireSpinLock(&lock, &old);
        for (p = adapters; p; p = p->Next)
            if (p->Device == device) p->Orderly = minor != IRP_MN_CANCEL_REMOVE_DEVICE;
        KeReleaseSpinLock(&lock, old);
    }
    if (minor == IRP_MN_REMOVE_DEVICE || minor == IRP_MN_SURPRISE_REMOVAL) {
#else
    if (minor == IRP_MN_SURPRISE_REMOVAL) {
#endif
        KeAcquireSpinLock(&lock, &old);
        for (p = adapters; p; p = p->Next)
            if (p->Device == device && p->State == LIVE
#ifdef WK51_ROUTE_9X
                && (minor == IRP_MN_SURPRISE_REMOVAL || !p->Orderly)
#endif
                ) {
                a = p; a->State = REMOVING; ++a->Refs;
#ifdef WK51_ADAPTER_DIAG
                diagLife(a, WK_DIAG_STOPPING, WK_DIAG_UPDATE);
#endif
                break;
            }
        KeReleaseSpinLock(&lock, old);
        if (a) {
            waitIdle(a, 1);
            if (a->Attributes & WK51_SURPRISE_OK) tellSurprise(a);
            retireSends(a->Handle, TRUE);
#ifdef WK51_MDL_TRANSLATION
            revokeTransfers(a);
            if (a->NativeSendComplete) waitIdle(a, 1);
#endif
            drop(a, 0);
        }
    }
    return systemPnp(device, irp);
}
static VOID unload(PDRIVER_OBJECT d)
{
#ifdef WK51_ROUTE_9X
    /* The routine is taken before any unload code of the driver runs: a
     * registration made while the driver unloads names code about to go. */
    VOID (*handler)(PDRIVER_OBJECT) = miniportUnload;
    miniportUnload = NULL;
#endif
#ifndef WK51_TEST
    unregisterPower();
#endif
    if (systemUnload) systemUnload(d);
#ifdef WK51_ROUTE_9X
    /* A miniport that put the same routine in DriverUnload replaced NDIS's
     * unload, which would have called the registered one; on XP the I/O
     * manager then calls it once, so it is not called again. */
    if (handler && handler != systemUnload) handler(d);
    miniportUnload = NULL;
#endif
    retireSends(NULL, FALSE);
#ifdef WK51_MDL_TRANSLATION
    if (translateMdls) {
        releaseReceivePackets();
        Wk51MdlRundown(&mdlRegistry);
        translateMdls = FALSE;
    }
#endif
#ifdef WK51_ROUTE_9X
    closeMemoryReserve(NULL);
    reportMemoryReserve("unload");
    closeNativeLease();
#endif
    if (image) { ExFreePool(image); image = NULL; }
}
VOID Wk51WrapDriver(PDRIVER_OBJECT d)
{
    if (!systemPnp && d->MajorFunction[IRP_MJ_PNP] && d->MajorFunction[IRP_MJ_PNP] != pnp &&
        d->MajorFunction[IRP_MJ_PNP] != initialPnp) {
        systemPnp = d->MajorFunction[IRP_MJ_PNP]; d->MajorFunction[IRP_MJ_PNP] = pnp;
    }
    if (d->DriverUnload && d->DriverUnload != unload) { systemUnload = d->DriverUnload; d->DriverUnload = unload; }
}
VOID Wk51Start(PDRIVER_OBJECT d)
{
    initialPnp = d->MajorFunction[IRP_MJ_PNP]; zero(&chars, sizeof(chars)); adapters = NULL;
    KeInitializeSpinLock(&lock); systemPnp = NULL; systemUnload = NULL; image = NULL; timers = NULL;
    Wk51KernelInitialize();
    zero(nativeMiniportDpc, sizeof(nativeMiniportDpc));
#ifdef WK51_NT_DIAG
    KeInitializeSpinLock(&diagLock);
    KeInitializeMutex(&diagMutex, 0);
    KeInitializeEvent(&diagDrained, NotificationEvent, TRUE);
    diagFunctions[IRP_MJ_CREATE] = diagDispatch;
    diagFunctions[IRP_MJ_CLEANUP] = diagClose;
    diagFunctions[IRP_MJ_CLOSE] = diagClose;
    diagFunctions[IRP_MJ_DEVICE_CONTROL] = diagDispatch;
#endif
    reportVersion = FALSE;
#ifdef WK51_MDL_TRANSLATION
    translateMdls = FALSE;
#endif
#ifdef WK51_ROUTE_9X
    miniportUnload = NULL;
    zero(memoryReserve, sizeof(memoryReserve));
    reserveUsers = 0;
    zero(&reserveStats, sizeof(reserveStats));
    KeInitializeEvent(&reserveGate, SynchronizationEvent, TRUE);
#endif
    zero(sharedVersion, sizeof(sharedVersion));
    sharedAnswer = 0;
    powerProfile = 1;
    profileQueued = FALSE;
    KeInitializeEvent(&profileIdle, NotificationEvent, TRUE);
    ExInitializeWorkItem(&profileWork, deliverProfiles, NULL);
}

/* DIRQL callbacks are bounded by the miniport's interrupt deregistration. */
static VOID WK51_API disable(PVOID c) { chars.DisableInterruptHandler(c); }
static VOID WK51_API enable(PVOID c) { chars.EnableInterruptHandler(c); }
static VOID WK51_API interrupt(PVOID c)
{
    int ok;
    WK51_ADAPTER *a = take(c, 0, 1, &ok);
    if (!a) return;
#ifdef WK51_MDL_TRANSLATION
    if (!a->SlotsLost)
#endif
        chars.HandleInterruptHandler(c);
    drop(a, ok);
}
static BOOLEAN WK51_API hang(PVOID c)
{ int ok; BOOLEAN r = FALSE; WK51_ADAPTER *a = take(c, 0, 0, &ok); if (a) { if (ok) r = chars.CheckForHangHandler(c); drop(a, ok); } return r; }
static VOID WK51_API isr(PBOOLEAN recognized, PBOOLEAN queue, PVOID c)
{ chars.ISRHandler(recognized, queue, c); }
static ULONG WK51_API reset(PBOOLEAN addressing, PVOID c)
{
    int ok;
    ULONG r = WK51_FAILURE;
    WK51_ADAPTER *a = take(c, 0, 0, &ok);
    if (!a) return r;
    if (ok) {
#ifdef WK51_MDL_TRANSLATION
        if (a->NativeSendComplete) {
            KIRQL old;
            KeAcquireSpinLock(&lock, &old);
            reconcileMdlSlots(a);
            if (!a->SlotsLost) a->Resetting = TRUE;
            KeReleaseSpinLock(&lock, old);
            if (!a->SlotsLost) r = chars.ResetHandler(addressing, c);
            KeAcquireSpinLock(&lock, &old);
            reconcileMdlSlots(a);
            if (r == WK51_PENDING && (!a->NativeResetComplete || a->SlotsLost)) {
                a->Resetting = FALSE;
                r = WK51_FAILURE;
            } else if (a->SlotsLost) r = WK51_FAILURE;
            KeReleaseSpinLock(&lock, old);
            if (r != WK51_PENDING) endMdlReset(a, &r);
        } else
#endif
            r = chars.ResetHandler(addressing, c);
    }
    drop(a, ok);
    return r;
}
static ULONG WK51_API reconfigure(PULONG error, PVOID c, PVOID config)
{ int ok; ULONG r = WK51_FAILURE; WK51_ADAPTER *a = take(c, 0, 0, &ok); if (a) { if (ok) r = chars.ReconfigureHandler(error, c, config); drop(a, ok); } return r; }
static ULONG request(PVOID c, ULONG oid, PVOID b, unsigned n, unsigned *done, unsigned *needed,
    BOOLEAN set)
{
    int ok;
    ULONG status = WK51_FAILURE;
    WK51_ADAPTER *a = take(c, 0, 0, &ok);
#ifdef WK51_ADAPTER_DIAG
    KIRQL old;
    ULONG generation;
#endif
    if (!a) return status;
    if (ok) {
#ifdef WK51_ADAPTER_DIAG
        KeAcquireSpinLock(&lock, &old);
        generation = ++a->DiagGeneration;
        a->DiagPending = TRUE;
        a->DiagSet = set;
        a->DiagOid = oid;
        a->DiagBuffer = b;
        a->DiagLength = n;
        a->DiagDone = done;
        ++a->DiagRow.OidSubmitted;
        diagPublish(a, WK_DIAG_UPDATE);
        KeReleaseSpinLock(&lock, old);
#endif
        status = (set ? chars.SetInformationHandler : chars.QueryInformationHandler)(
            c, oid, b, n, done, needed);
#ifdef WK51_ADAPTER_DIAG
        KeAcquireSpinLock(&lock, &old);
        if (a->DiagGeneration == generation) diagOidDone(a, status);
        KeReleaseSpinLock(&lock, old);
#endif
    }
    drop(a, ok);
    return status;
}

static ULONG WK51_API query(PVOID c, ULONG oid, PVOID b, unsigned n, unsigned *done, unsigned *needed)
{ return request(c, oid, b, n, done, needed, FALSE); }

static ULONG WK51_API set(PVOID c, ULONG oid, PVOID b, unsigned n, unsigned *done, unsigned *needed)
{ return request(c, oid, b, n, done, needed, TRUE); }
#ifdef WK51_MDL_TRANSLATION
#define WK51_OID_MEDIA_CONNECT_STATUS 0x00010114UL
/* 98 Second Edition and Me TCP/IP has no media sense: it sends as soon as
 * it is bound. Windows 2000 and XP hold their sends back while the miniport
 * answers OID_GEN_MEDIA_CONNECT_STATUS with disconnected, which NDIS asks
 * after MiniportInitialize, and an NT-form miniport may count on that:
 * Realtek's Rtenic 5.780 leaves its ISR without reading the NIC while its
 * media state is disconnected, so the interrupt of a send made then is never
 * serviced. A translated adapter is asked before a send until it first
 * answers otherwise, and a send is refused while it answers disconnected. */
static BOOLEAN mediaDown(WK51_ADAPTER *a, PVOID c)
{
    ULONG state = 0;
    unsigned done = 0, needed = 0;
    BOOLEAN ask;
    KIRQL old;

    KeAcquireSpinLock(&lock, &old);
    ask = (BOOLEAN)(a->NativeSendComplete && a->MediaAsk);
    KeReleaseSpinLock(&lock, old);
    if (!ask) return FALSE;
    if (chars.QueryInformationHandler(c, WK51_OID_MEDIA_CONNECT_STATUS, &state, sizeof(state), &done, &needed) == WK51_OK &&
        state == 1)
        return TRUE;
    KeAcquireSpinLock(&lock, &old); a->MediaAsk = FALSE; KeReleaseSpinLock(&lock, old);
    return FALSE;
}
#else
#define mediaDown(a, c) FALSE
#endif
#ifdef WK51_MDL_TRANSLATION
/* Raise only SG sends. Both supported 9x hosts run on one processor, so
 * MiniportReset at DISPATCH_LEVEL cannot interrupt mapping or dispatch. */
static BOOLEAN admitSgSend(WK51_ADAPTER *a)
{
    BOOLEAN admitted;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    admitted = admitsCalls(a);
    KeReleaseSpinLock(&lock, old);
    return admitted;
}

/* Serialized sends can free their bounce slot on return. Give it back before
 * mapping the next packet so a synchronous batch cannot stall on its own
 * resource indication with no pending send to restart native NDIS. */
static VOID sendSgSerialized(WK51_ADAPTER *a, WKN_PACKET **packets, unsigned n)
{
    unsigned i;
    for (i = 0; i < n; ++i) {
        ULONG status = WK51_OK;
        WK51_SEND *s = beginSend(a, packets[i], &status);
        if (s) {
            if (status == WK51_OK) {
                WKN_PACKET *shadow = &s->Miniport.Packet;
                chars.SendPacketsHandler(a->Context, &shadow, 1);
                status = (ULONG)s->Miniport.Oob.Status;
            }
            status = endSend(a, s, status, TRUE);
        } else packetStatus(packets[i], status);
        if (status == WK51_RESOURCES) {
            while (++i < n) packetStatus(packets[i], WK51_RESOURCES);
            break;
        }
    }
}
#endif

static ULONG WK51_API send(PVOID c, WKN_PACKET *packet, unsigned flags)
{
    int ok; ULONG r = WK51_FAILURE; WK51_ADAPTER *a = take(c, 0, 0, &ok);
    BOOLEAN live = (BOOLEAN)ok;
#ifdef WK51_MDL_TRANSLATION
    BOOLEAN sg = (BOOLEAN)(a && a->Sg);
    KIRQL irql = PASSIVE_LEVEL;
    if (sg) {
        KeRaiseIrql(DISPATCH_LEVEL, &irql);
        live = (BOOLEAN)(live && admitSgSend(a));
    }
#endif
    if (a) {
        if (live && !mediaDown(a, c)) {
            WK51_SEND *s;
            BOOLEAN refused;
            r = WK51_OK;
            s = beginSend(a, packet, &r);
            refused = !s && (r == WK51_FAILURE || r == WK51_RESOURCES);
            if (s) {
                if (r == WK51_OK) r = chars.SendHandler(c, &s->Miniport.Packet, flags);
                r = endSend(a, s, r, FALSE);
            } else if (r == WK51_OK) r = chars.SendHandler(c, packet, flags);
            if ((r == WK51_ABORTED || refused) && (a->Attributes & WK51_DESERIALIZE)) {
                nativeSendComplete(a, a->Handle, packet, r);
                r = WK51_PENDING;
            }
        }
        else if (a->Attributes & WK51_DESERIALIZE) {
            nativeSendComplete(a, a->Handle, packet, WK51_FAILURE);
            r = WK51_PENDING;
        }
        drop(a, ok);
    }
#ifdef WK51_MDL_TRANSLATION
    if (sg) KeLowerIrql(irql);
#endif
#ifdef WK51_ROUTE_9X
    {
        static ULONG traces;
        traceSend(&traces, "miniport send return", r);
    }
#endif
    /* Without an adapter entry there is no NDIS handle for a completion. */
    return r;
}
static VOID WK51_API sends(PVOID c, WKN_PACKET **packets, unsigned n)
{
    int ok;
    unsigned i, count = 0;
    WK51_ADAPTER *a = take(c, 0, 0, &ok);
    BOOLEAN deserialized = (BOOLEAN)(a && (a->Attributes & WK51_DESERIALIZE));
    BOOLEAN live = (BOOLEAN)(a && ok);
    WK51_SEND **entries = NULL;
#ifdef WK51_MDL_TRANSLATION
    BOOLEAN sg = (BOOLEAN)(a && a->Sg);
    KIRQL irql = PASSIVE_LEVEL;
    if (sg) {
        KeRaiseIrql(DISPATCH_LEVEL, &irql);
        live = (BOOLEAN)(live && admitSgSend(a));
    }
#endif
    if (live && !mediaDown(a, c)) {
        WK51_SEND *s;
        KIRQL old;
        BOOLEAN routed = FALSE;
#ifdef WK51_MDL_TRANSLATION
        if (sg && !deserialized) {
            sendSgSerialized(a, packets, n);
            drop(a, ok);
            KeLowerIrql(irql);
            return;
        }
        routed = (BOOLEAN)(a->NativeSendComplete != NULL);
#endif
        KeAcquireSpinLock(&lock, &old);
        for (s = routedSends; s && !routed; s = s->Next)
            for (i = 0; i < n; ++i)
                if (packets[i] == s->Native) { routed = TRUE; break; }
        KeReleaseSpinLock(&lock, old);
        if (!routed) {
            chars.SendPacketsHandler(c, packets, n);
            drop(a, ok);
            return;
        }
        if (n <= ((unsigned)-1) / (sizeof(*entries) + sizeof(*packets)))
            entries = ExAllocatePoolWithTag(NonPagedPool, n * (sizeof(*entries) + sizeof(*packets)), WK51_TAG);
    } else live = FALSE;
    if (entries) {
        WKN_PACKET **translated = (WKN_PACKET **)(entries + n);
        for (i = 0; i < n; ++i) {
            ULONG status = WK51_OK;
            WK51_SEND *s = beginSend(a, packets[i], &status);
            if (status != WK51_OK) {
                if (s) endSend(a, s, status, TRUE);
                else if (deserialized) nativeSendComplete(a, a->Handle, packets[i], status);
                else packetStatus(packets[i], status);
                continue;
            }
            entries[count] = s;
            translated[count++] = s ? &s->Miniport.Packet : packets[i];
        }
        if (count) chars.SendPacketsHandler(c, translated, count);
        for (i = 0; i < count; ++i)
            if (entries[i])
                endSend(a, entries[i], deserialized ? WK51_PENDING : (ULONG)entries[i]->Miniport.Oob.Status, TRUE);
        ExFreePool(entries);
    } else for (i = 0; i < n; ++i) {
        ULONG status = live ? WK51_RESOURCES : WK51_FAILURE;
        WK51_SEND *s = NULL;
        BOOLEAN put = FALSE;
        if (live || deserialized) {
            KIRQL old;
            KeAcquireSpinLock(&lock, &old);
            for (s = routedSends; s && s->Native != packets[i]; s = s->Next) { }
            if (s && s->State == QUEUED) {
                if (status == WK51_RESOURCES && s->Cancelled) status = WK51_ABORTED;
                if (status != WK51_RESOURCES) s->State = COMPLETED;
                /* Keep the reference through a callback that can resubmit
                 * or release the shadow as soon as ownership ends. */
                if (deserialized || status == WK51_ABORTED) put = endOwnership(s);
            }
            KeReleaseSpinLock(&lock, old);
        }
        if (deserialized) nativeSendComplete(a, a->Handle, packets[i], status);
        else packetStatus(packets[i], status);
        if (put) putSend(s);
    }
    if (a) drop(a, ok);
#ifdef WK51_MDL_TRANSLATION
    if (sg) KeLowerIrql(irql);
#endif
}

static VOID WK51_API returns(PVOID c, WKN_PACKET *packet)
{
    int ok;
    WK51_ADAPTER *a = take(c, 0, 1, &ok);
#ifdef WK51_MDL_TRANSLATION
    if (translateMdls) returnReceive(a, c, packet);
    else
#endif
        if (a) chars.ReturnPacketHandler(c, packet);
    if (a) drop(a, ok);
}
static ULONG WK51_API transfer(WKN_PACKET *packet, unsigned *done, PVOID c, PVOID receive, unsigned offset, unsigned n)
{
    int ok;
    ULONG r = WK51_FAILURE;
    WK51_ADAPTER *a = take(c, 0, 0, &ok);
#ifdef WK51_MDL_TRANSLATION
    if (translateMdls) *done = 0;
#endif
    if (!a) return r;
#ifdef WK51_MDL_TRANSLATION
    if (a->NativeTdComplete) {
        if (ok) r = transferMdl(a, packet, done, receive, offset, n);
    } else
#endif
        r = chars.TransferDataHandler(packet, done, c, receive, offset, n);
    drop(a, ok);
    return r;
}
static VOID WK51_API allocated(PVOID c, PVOID va, PHYSICAL_ADDRESS *pa, ULONG n, PVOID context)
{
    int ok;
    WK51_ADAPTER *a = take(c, 0, 1, &ok);
    if (!a) return;
    chars.AllocateCompleteHandler(c, va, pa, n, context);
    drop(a, ok);
}
ULONG WK51_API Wk51Register(PVOID wrapper, WK51_CHARS *supplied, unsigned length)
{
    WK51_CHARS translated, saved;
    ULONG status;
    unsigned need;
    if (!supplied || length < 2) return WK51_BAD_CHARS;
    if (supplied->MajorNdisVersion != 5 || supplied->MinorNdisVersion > 1) return WK51_BAD_VERSION;
    need = supplied->MinorNdisVersion ? sizeof(*supplied) : (unsigned)WK51_CHARS50;
    if (length < need) return WK51_BAD_CHARS;
    if (supplied->CoCreateVcHandler || supplied->CoDeleteVcHandler || supplied->CoActivateVcHandler ||
        supplied->CoDeactivateVcHandler || supplied->CoSendPacketsHandler || supplied->CoRequestHandler) {
        DbgPrint("WKN51: connection-oriented miniport refused\n"); return WK51_BAD_CHARS;
    }
    if (!supplied->InitializeHandler || !supplied->HaltHandler || !supplied->ResetHandler ||
        !supplied->QueryInformationHandler || !supplied->SetInformationHandler ||
        (!supplied->SendHandler && !supplied->SendPacketsHandler)) return WK51_BAD_CHARS;
    saved = chars; zero(&chars, sizeof(chars)); copy(&chars, supplied, need);
    translated = chars; translated.MinorNdisVersion = 0;
#define WRAP(field, fn) if (chars.field) translated.field = fn
    WRAP(CheckForHangHandler, hang); WRAP(DisableInterruptHandler, disable);
    WRAP(EnableInterruptHandler, enable); WRAP(HandleInterruptHandler, interrupt);
    WRAP(ISRHandler, isr); WRAP(QueryInformationHandler, query); WRAP(ReconfigureHandler, reconfigure);
    WRAP(ResetHandler, reset); WRAP(SendHandler, send); WRAP(SetInformationHandler, set);
    WRAP(TransferDataHandler, transfer); WRAP(ReturnPacketHandler, returns);
    WRAP(SendPacketsHandler, sends); WRAP(AllocateCompleteHandler, allocated);
#undef WRAP
    translated.InitializeHandler = initialize; translated.HaltHandler = halt;
    status = NdisMRegisterMiniport(wrapper, &translated, (unsigned)WK51_CHARS50);
    if (status != WK51_OK) chars = saved;
#ifdef WK51_NT_DIAG
    else diagWrapper = wrapper;
#endif
    return status;
}
#endif /* !WK51_9X */

/* The supplement uses the system's packet and buffer layout only where
 * the DDK exposes it to miniports. */
typedef struct WK51_POOL {
    WK51_BLOCK_POOL Pure;
    WKN_SPIN_LOCK Lock;
    struct WK51_POOL *Next;
} WK51_POOL;
static WK51_POOL *pools;
static ULONG serial;
static ULONG cancelCounter;
VOID WK51_API NdisAllocateSpinLock(WKN_SPIN_LOCK *);
VOID WK51_API NdisFreeSpinLock(WKN_SPIN_LOCK *);
VOID WK51_API NdisAcquireSpinLock(WKN_SPIN_LOCK *);
VOID WK51_API NdisReleaseSpinLock(WKN_SPIN_LOCK *);
WK51_LIBRARY PVOID WK51_API createPool(USHORT size, USHORT offset, ULONG tag, PVOID init)
{
    WK51_POOL *p; KIRQL old;
    if (!Wk51PoolValid(size, offset)) return NULL;
    if (NdisAllocateMemoryWithTag((PVOID *)&p, sizeof(*p), tag) != WK51_OK) return NULL;
    NdisAllocateSpinLock(&p->Lock);
    KeAcquireSpinLock(&lock, &old);
    Wk51PoolInit(&p->Pure, size, offset, tag, init, ++serial); p->Next = pools; pools = p;
    KeReleaseSpinLock(&lock, old); return p;
}
WK51_LIBRARY PUCHAR WK51_API allocateBlock(PVOID handle)
{
    WK51_POOL *p = handle;
    PUCHAR b; PVOID allocation;
    if (!p) return NULL;
    NdisAcquireSpinLock(&p->Lock); b = Wk51PoolTake(&p->Pure); NdisReleaseSpinLock(&p->Lock);
    if (b) return b;
    if (NdisAllocateMemoryWithTag(&allocation, (unsigned)Wk51BlockBytes(&p->Pure), p->Pure.Tag) != WK51_OK) return NULL;
    NdisAcquireSpinLock(&p->Lock); b = Wk51PoolAdopt(&p->Pure, allocation); NdisReleaseSpinLock(&p->Lock);
    if (p->Pure.Init) ((VOID (WK51_API *)(PUCHAR, ULONG))p->Pure.Init)(b, p->Pure.BlockSize);
    return b;
}
WK51_LIBRARY VOID WK51_API freeBlock(PUCHAR b)
{
    WK51_POOL *p, *owner; KIRQL old;
    if (!b) return;
    owner = (WK51_POOL *)Wk51BlockPool(b);
    KeAcquireSpinLock(&lock, &old);
    for (p = pools; p && p != owner; p = p->Next) { }
    if (p && p->Pure.Serial == Wk51BlockSerial(b)) {
        NdisAcquireSpinLock(&p->Lock); Wk51PoolPut(&p->Pure, b); NdisReleaseSpinLock(&p->Lock);
    }
    KeReleaseSpinLock(&lock, old);
}
WK51_LIBRARY VOID WK51_API destroyPool(PVOID handle)
{
    WK51_POOL *p = handle, **at; PUCHAR b; KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    for (at = &pools; *at && *at != p; at = &(*at)->Next) { }
    if (!*at) { KeReleaseSpinLock(&lock, old); return; }
    *at = p->Next; KeReleaseSpinLock(&lock, old);
    while ((b = Wk51PoolDrain(&p->Pure)) != NULL) NdisFreeMemory(Wk51BlockAllocation(b), (unsigned)Wk51BlockBytes(&p->Pure), 0);
    NdisFreeSpinLock(&p->Lock); NdisFreeMemory(p, sizeof(*p), 0);
}
WK51_LIBRARY UCHAR WK51_API partialId(VOID)
{
    KIRQL old;
    ULONG id;
    KeAcquireSpinLock(&lock, &old);
    id = cancelCounter++;
    KeReleaseSpinLock(&lock, old);
    return Wk51PartialCancelId(id);
}
#ifdef WK51_9X
WK51_LIBRARY VOID WK51_API setCancel(WKN_PACKET *p, PVOID id) { (void)p; (void)id; }
WK51_LIBRARY PVOID WK51_API getCancel(WKN_PACKET *p) { (void)p; return NULL; }
WK51_LIBRARY VOID WK51_API cancelSend(PVOID h, PVOID id) { (void)h; (void)id; }
#else
static PVOID *cancelSlot(WKN_PACKET *packet)
{
    WK51_SEND *s;
    for (s = routedSends; s; s = s->Next) {
        if (&s->Protocol.Packet == packet) return &s->Protocol.Extension[8];
        if (&s->Miniport.Packet == packet) return &s->Miniport.Extension[8];
    }
    return NULL;
}
static VOID WK51_API setCancel(WKN_PACKET *p, PVOID id)
{
    PVOID *slot;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    slot = cancelSlot(p);
    if (slot) *slot = id;
    KeReleaseSpinLock(&lock, old);
}
static PVOID WK51_API getCancel(WKN_PACKET *p)
{
    PVOID *slot, id;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    slot = cancelSlot(p); id = slot ? *slot : NULL;
    KeReleaseSpinLock(&lock, old);
    return id;
}
static VOID WK51_API cancelSend(PVOID binding, PVOID id)
{
    WK51_SEND *s;
    WK51_ADAPTER *a;
    KIRQL old;
    if (!id) return;
    for (;;) {
        a = NULL;
        KeAcquireSpinLock(&lock, &old);
        for (s = routedSends; s; s = s->Next) {
            if (!s->NativeOwned || s->Binding != binding || s->CancelId != id || s->Cancelled || s->State == COMPLETED) continue;
            s->Cancelled = TRUE;
            if (s->State != MINIPORT_PENDING || !chars.CancelSendPacketsHandler) continue;
            a = find(s->Adapter, 1);
            if (!a || a->State != LIVE) { a = NULL; continue; }
            ++s->Refs; ++a->Refs; ++a->Calls;
            KeClearEvent(&a->Idle);
            break;
        }
        KeReleaseSpinLock(&lock, old);
        if (!a) return;
        chars.CancelSendPacketsHandler(a->Context, s);
        drop(a, 1);
        putSend(s);
    }
}
#endif
WK51_LIBRARY ULONG WK51_API pending(PVOID h, PULONG count) { (void)h; *count = 0; return WK51_FAILURE; }
WK51_LIBRARY PVOID WK51_API packetStack(WKN_PACKET *p, PBOOLEAN remaining) { (void)p; *remaining = FALSE; return NULL; }
WK51_LIBRARY ULONG WK51_API notify(PVOID h, PVOID event) { (void)h; (void)event; return WK51_OK; }
WK51_LIBRARY VOID WK51_API setStatus(WKN_PACKET *p, ULONG s, PVOID h, ULONG code) { (void)h; (void)code; packetStatus(p, s); }
WK51_LIBRARY unsigned WK51_API packetSize(unsigned reserve)
{
    WKN_PACKET *packets[3];
    ULONG_PTR address[3], swap, stride;
    PVOID pool;
    ULONG status;
    unsigned count = 0, result = 0, i, j;
    unsigned base = FIELD_OFFSET(WKN_PACKET, ProtocolReserved);
    USHORT oob;
    /* The pool writes an unsigned 16-bit OOB offset into each packet. */
    if (reserve > 0xffffU - base - (sizeof(PVOID) - 1)) return 0;
    NdisAllocatePacketPoolEx(&status, &pool, 3, 0, reserve);
    if (status != WK51_OK) return 0;
    for (; count < 3; ++count) {
        NdisAllocatePacket(&status, &packets[count], pool);
        if (status != WK51_OK) goto done;
        address[count] = (ULONG_PTR)packets[count];
    }
    oob = packets[0]->Private.NdisPacketOobOffset;
    if (oob < base + reserve || oob != packets[1]->Private.NdisPacketOobOffset ||
        oob != packets[2]->Private.NdisPacketOobOffset) goto done;
    /* Free-list order varies. The native allocator rounds each descriptor
     * before placing the next one in the preallocated block. */
    for (i = 0; i < 2; ++i) for (j = i + 1; j < 3; ++j) {
        if (address[j] >= address[i]) continue;
        swap = address[j]; address[j] = address[i]; address[i] = swap;
    }
    stride = address[1] - address[0];
    if (stride == address[2] - address[1] && stride >= oob + sizeof(WKN_PACKET_OOB) &&
        stride <= 0xffffffffUL) result = (unsigned)stride;
done:
    while (count) NdisFreePacket(packets[--count]);
    NdisFreePacketPool(pool);
    return result;
}
/* The Me and XP DDK ndis.h headers place Pool at byte 16 on x86.
 * A packet descriptor keeps its allocator's handle even with no buffers. */
WK51_LIBRARY PVOID WK51_API packetPool(WKN_PACKET *p) { return p->Private.Pool; }
WK51_LIBRARY ULONG WK51_API alignment(VOID) { return 64; }
/* The Me and Windows 2000 DDKs define the predecessor NdisGetCacheFillSize
 * as HalGetDmaAlignmentRequirement, which is 1 on these x86 hosts. */
WK51_LIBRARY ULONG WK51_API dmaAlignment(PVOID adapter)
{
    (void)adapter;
    return HalGetDmaAlignmentRequirement();
}
WK51_LIBRARY ULONG WK51_API version(VOID)
{
#ifndef WK51_9X
    if (sharedAnswer) return sharedAnswer;
    if (reportVersion) return 0x00050001;
#endif
    return 0x00050000;
}
static unsigned bufferLength(PMDL buffer)
{
#if defined(WK51_9X) || defined(WK51_ROUTE_9X)
    unsigned offset, length;
#ifdef WK51_MDL_TRANSLATION
    if (translateMdls) {
        Wk51MdlQueryOffset(&mdlRegistry, buffer, &offset, &length);
        return length;
    }
#endif
    /* A native NDIS_BUFFER need not have the NT MDL layout. */
    NdisQueryBufferOffset(buffer, &offset, &length);
    return length;
#else
    return MmGetMdlByteCount(buffer);
#endif
}

static VOID WK51_API queryBuffer(PMDL buffer, PVOID *address, unsigned *length, unsigned priority)
{
#ifdef WK51_ROUTE_9X
    WKN_SAFE_QUERY safe;
#ifdef WK51_MDL_TRANSLATION
    if (translateMdls) {
        if (Wk51MdlQuery(&mdlRegistry, buffer, address, length)) return;
        if (mdlRegistry.Ops.QuerySafe) mdlRegistry.Ops.QuerySafe(buffer, address, length, priority);
        else mdlRegistry.Ops.QueryBuffer(buffer, address, length);
        return;
    }
#endif
    safe = (WKN_SAFE_QUERY)WkN51NativeProbe(WK51_NATIVE_SAFE_QUERY, NULL, NULL);

    /* Native 98 has no NdisQueryBufferSafe, but its NdisQueryBuffer only
     * reads the buffer's existing virtual address: nothing is mapped, so
     * nothing can fail, which is the result XP's safe query gives for a
     * buffer that maps. */
    if (safe) safe(buffer, address, length, priority);
    else NdisQueryBuffer(buffer, address, length);
#elif defined(WK51_9X) && !defined(WK51_QUERY_SAFE)
    (void)priority;
    NdisQueryBuffer(buffer, address, length);
#else
    NdisQueryBufferSafe(buffer, address, length, priority);
#endif
    if (!*address) *length = bufferLength(buffer);
}

WK51_LIBRARY VOID WK51_API firstBuffer(WKN_PACKET *p, PMDL *first, PVOID *va, unsigned *length, unsigned *total, unsigned priority)
{
    PMDL b;
    *first = p->Private.Head; *va = NULL; *length = *total = 0;
    if (!*first) return;
    queryBuffer(*first, va, length, priority);
    *total = *length;
    for (b = Wk51NextBuffer(*first); b; b = Wk51NextBuffer(b))
        *total += bufferLength(b);
}
WK51_LIBRARY VOID WK51_API copyPackets(WKN_PACKET *d, unsigned doff, unsigned bytes, WKN_PACKET *s, unsigned soff, unsigned *done, unsigned priority)
{
    WkNdisCopyPacketSafe(d->Private.Head, doff, bytes, s->Private.Head, soff, done,
                        priority, queryBuffer, Wk51NextBuffer);
}
#ifdef WK51_MDL_TRANSLATION
static VOID WK51_API mdlAllocateBuffer(PULONG status, PMDL *out, PVOID pool, PVOID address, unsigned length)
{ Wk51MdlAllocateBuffer(&mdlRegistry, status, out, pool, address, length); }

static VOID WK51_API mdlFreeBuffer(PMDL mdl)
{ Wk51MdlFreeBuffer(&mdlRegistry, mdl); }

static VOID WK51_API mdlIoFree(PMDL mdl)
{ Wk51MdlIoFree(&mdlRegistry, mdl); }

static ULONG WK51_API mdlInitializeScatterGather(PVOID adapter, BOOLEAN wide, ULONG maximum)
{
    WK51_ADAPTER *a;
    WK51_MDL_SG_POOL *pool = NULL;
    const ULONG unsupported = 0xc00000bbUL; /* NDIS_STATUS_NOT_SUPPORTED */
    ULONG status = unsupported;
    KIRQL old;

    if (wide || !maximum || maximum > WK51_SG_MAXIMUM || KeGetCurrentIrql() != PASSIVE_LEVEL)
        return status;
    KeAcquireSpinLock(&lock, &old);
    a = find(adapter, 1);
    /* NDIS_ATTRIBUTE_BUS_MASTER, Windows 2000 DDK ndis.h. */
    if (!a || a->State != INITIALIZING || !(a->Attributes & 0x08UL) ||
        !a->NativeSendComplete || a->SlotsLost || a->SgInitializing || a->Sg) {
        KeReleaseSpinLock(&lock, old);
        return status;
    }
    a->SgInitializing = TRUE;
    holdAdapter(a, 1);
    KeReleaseSpinLock(&lock, old);

    status = Wk51MdlCreateSg(adapter, maximum, &pool);
    KeAcquireSpinLock(&lock, &old);
    a->Sg = pool;
    a->SgInitializing = FALSE;
    KeReleaseSpinLock(&lock, old);
    drop(a, 1);
    return status;
}

static VOID WK51_API mdlStartDma(PVOID adapter, PMDL mdl, ULONG index, BOOLEAN write, PVOID array, unsigned *count)
{ Wk51MdlStartDma(&mdlRegistry, adapter, mdl, index, write, array, count); }

static VOID WK51_API mdlCompleteDma(PVOID adapter, PMDL mdl, ULONG index)
{ Wk51MdlCompleteDma(&mdlRegistry, adapter, mdl, index); }

static VOID WK51_API mdlFreeMapRegisters(PVOID adapter)
{
    Wk51MdlDrainDma(&mdlRegistry, adapter);
    mdlRegistry.Ops.FreeMapRegisters(adapter);
}

static VOID WK51_API mdlAdjustLength(PMDL mdl, unsigned length)
{ Wk51MdlAdjustLength(&mdlRegistry, mdl, length); }

static VOID WK51_API mdlQueryOffset(PMDL mdl, unsigned *offset, unsigned *length)
{ Wk51MdlQueryOffset(&mdlRegistry, mdl, offset, length); }

static VOID WK51_API mdlQueryBuffer(PMDL mdl, PVOID *address, unsigned *length)
{
    PVOID va;
    unsigned n;
    if (Wk51MdlQuery(&mdlRegistry, mdl, address, length)) return;
    mdlRegistry.Ops.QueryBuffer(mdl, &va, &n);
    if (address) *address = va;
    if (length) *length = n;
}

static VOID WK51_API mdlQuerySafe(PMDL mdl, PVOID *address, unsigned *length, unsigned priority)
{
    PVOID va;
    unsigned n;
    if (Wk51MdlQuery(&mdlRegistry, mdl, address, length)) return;
    queryBuffer(mdl, &va, &n, priority);
    if (address) *address = va;
    if (length) *length = n;
}

static unsigned WK51_API mdlBufferLength(PMDL mdl)
{ return bufferLength(mdl); }

static PVOID WK51_API mdlBufferAddress(PMDL mdl)
{ PVOID va; mdlQueryBuffer(mdl, &va, NULL); return va; }

static PVOID WK51_API mdlBufferAddressSafe(PMDL mdl, unsigned priority)
{ PVOID va; mdlQuerySafe(mdl, &va, NULL, priority); return va; }

static PVOID WK51_API mdlMap(PMDL mdl, KPROCESSOR_MODE mode)
{ return Wk51MdlMap(&mdlRegistry, mdl, mode); }

static PVOID WK51_API mdlMapSpecifyCache(PMDL mdl, KPROCESSOR_MODE mode, int cache, PVOID base, ULONG bugCheck, ULONG priority)
{ return Wk51MdlMapSpecifyCache(&mdlRegistry, mdl, mode, cache, base, bugCheck, priority); }

static VOID WK51_API mdlUnmap(PVOID address, PMDL mdl)
{ Wk51MdlUnmap(&mdlRegistry, address, mdl); }

static VOID WK51_API mdlFirstBuffer(WKN_PACKET *p, PMDL *first, PVOID *va, unsigned *length, unsigned *total)
{ firstBuffer(p, first, va, length, total, 0); }

static VOID WK51_API mdlCopyPackets(WKN_PACKET *d, unsigned doff, unsigned bytes,
                                  WKN_PACKET *s, unsigned soff, unsigned *done)
{ copyPackets(d, doff, bytes, s, soff, done, 0); }

static VOID WK51_API mdlUnchainFront(WKN_PACKET *packet, PMDL *out)
{
    *out = packet->Private.Head;
    if (!*out) return;
    packet->Private.Head = Wk51NextBuffer(*out);
    if (!packet->Private.Head) packet->Private.Tail = NULL;
    Wk51SetNextBuffer(*out, NULL);
    clearMdlCounts(packet);
}

static VOID WK51_API mdlUnchainBack(WKN_PACKET *packet, PMDL *out)
{
    PMDL previous = NULL, current = packet->Private.Head;
    unsigned count = 0;
    *out = NULL;
    if (!current) return;
    while (current && current != packet->Private.Tail) {
        if (++count > WK51_MDL_MAX_CHAIN) return;
        previous = current;
        current = Wk51NextBuffer(current);
    }
    if (!current || Wk51NextBuffer(current)) return;
    if (previous) Wk51SetNextBuffer(previous, NULL);
    else packet->Private.Head = NULL;
    packet->Private.Tail = previous;
    clearMdlCounts(packet);
    *out = current;
}
#endif

#ifdef WK51_9X
static const WKW120_REGISTERED *published;
static unsigned long publishedCount;
typedef PVOID (__cdecl *WK51_NATIVE_LOOKUP)(unsigned, PVOID, const char *);
static WK51_NATIVE_LOOKUP nativeLookup;
static WK_DIAG_PUBLISH nativeDiagPublish;
static WK51_POWER_LISTENER *powerListeners;
static unsigned currentAc = 1;

typedef struct WK51_UNLOAD {
    struct WK51_UNLOAD *Next;
    PVOID Wrapper;
    PDRIVER_UNLOAD Handler;
} WK51_UNLOAD;

static WK51_UNLOAD *unloadHandlers;

/* With lock held, return the matching link or the list's insertion point. */
static WK51_UNLOAD **unloadLink(PVOID wrapper)
{
    WK51_UNLOAD **link;
    for (link = &unloadHandlers; *link && (*link)->Wrapper != wrapper;
         link = &(*link)->Next) { }
    return link;
}

/* NDIS_HANDLE is opaque. The 98 NDIS path has no observed driver-wide
 * unload hook. Keep the registration outside the native wrapper so neither
 * wrapper termination nor a failed DriverEntry can clear it (record 0044). */
VOID WK51_API registerUnload(PVOID wrapper, PDRIVER_UNLOAD handler)
{
    WK51_UNLOAD **link, *record = NULL;
    KIRQL old;

    if (!wrapper) return;
    if (handler && NdisAllocateMemoryWithTag((PVOID *)&record, sizeof(*record),
        0x75356b57UL) != WK51_OK) record = NULL;

    KeAcquireSpinLock(&lock, &old);
    link = unloadLink(wrapper);
    if (*link && handler) {
        (*link)->Handler = handler;
    } else if (*link) {
        record = *link;
        *link = record->Next;
    } else if (record) {
        record->Wrapper = wrapper;
        record->Handler = handler;
        record->Next = NULL;
        *link = record;
        record = NULL;
    }
    KeReleaseSpinLock(&lock, old);
    if (record) NdisFreeMemory(record, sizeof(*record), 0);
}

#ifdef WK51_TEST
PDRIVER_UNLOAD WkN51TestUnloadHandler(PVOID wrapper)
{
    WK51_UNLOAD *record = *unloadLink(wrapper);
    return record ? record->Handler : NULL;
}
#endif

VOID WK51_API WkN51PowerSource(unsigned ac)
{
    WK51_POWER_LISTENER *listener;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    if (ac != currentAc) {
        currentAc = ac;
        for (listener = powerListeners; listener; listener = listener->Next)
            listener->Notify(ac);
    }
    KeReleaseSpinLock(&lock, old);
}

VOID WK51_API WkN51SetNativeLookup(WK51_NATIVE_LOOKUP lookup)
{
    nativeLookup = lookup;
}

/* WKN51.VXD binds its own resident callback before NDIS sees any of the
 * supplement exports. Both images stay resident after publication, even
 * if a routed WKN6R or WKN51R instance unloads. */
#ifndef WK51_TEST
static ULONG NTAPI nativeDiagNow(void)
{
    /* Windows 2000 DDK ntddk.h KeQueryInterruptTime, callable at any IRQL.
     * NTKERN on all three systems supplies the same source WKN6R uses. */
    return (ULONG)WkDiagMilliseconds(KeQueryInterruptTime());
}

WK_DIAG_CLOCK WK51_API WkN51BindDiag(WK_DIAG_PUBLISH publish)
{
    nativeDiagPublish = publish;
    return &nativeDiagNow;
}
#endif

/* Publication is a synchronous, resident <= DISPATCH_LEVEL call (DDK
 * ndis.h). The producer lock can be held. This branch takes only the
 * WKN51.VXD table's interrupt mask, before any VXDLDR or power path. */
PVOID WK51_API resolveNative(unsigned operation, PVOID lease, const char *name)
{
    WK51_POWER_LISTENER *listener = lease, **link;
    KIRQL old;
    if (operation >= WK51_DIAG_REGISTER && operation <= WK51_DIAG_WITHDRAW) {
        const WK_DIAG_PUBLICATION *publication = lease;
        if (nativeDiagPublish && publication)
            nativeDiagPublish(operation - WK51_DIAG_REGISTER, publication->Ticket,
                publication->Row, publication->RefreshTick);
        return NULL;
    }
    if (operation == WK51_NATIVE_SAFE_QUERY) {
#ifdef WK51_QUERY_SAFE
        return (PVOID)NdisQueryBufferSafe;
#else
        return NULL;
#endif
    }
    if (operation != WK51_POWER_ADD && operation != WK51_POWER_REMOVE)
        return nativeLookup ? nativeLookup(operation, lease, name) : NULL;
    if (!listener) return NULL;
    KeAcquireSpinLock(&lock, &old);
    for (link = &powerListeners; *link && *link != listener; link = &(*link)->Next) { }
    if (operation == WK51_POWER_ADD && !*link) {
        listener->Next = NULL;
        *link = listener;
        listener->Notify(currentAc);
    } else if (operation == WK51_POWER_REMOVE && *link) {
        *link = listener->Next;
    }
    KeReleaseSpinLock(&lock, old);
    return NULL;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)driver;
    (void)path;
    return STATUS_SUCCESS;
}

long WK51_API WkN51Initialize(void)
{
    KeInitializeSpinLock(&lock);
    return 0;
}

void WK51_API WkW120SetRegistered(const WKW120_REGISTERED *names, unsigned long count)
{
    published = names;
    publishedCount = count;
}
#else
#ifdef WK51_ROUTE_9X
static PVOID routeSupplement(PVOID, const char *, const char *, unsigned);
#endif
#ifdef WK51_MDL_TRANSLATION
static PVOID mdlAddress(PVOID, const char *, const char *, unsigned);
#endif
static PVOID tableAddress(const WKPB_ENTRY *table, unsigned long count, const char *name)
{ unsigned long i; for (i = 0; i < count; ++i) if (equal(table[i].Name, name, 0)) return table[i].Address; return NULL; }
#endif

WK51_LIBRARY PVOID WK51_API routineAddress(PUNICODE_STRING name)
{
    char ascii[128]; unsigned i, n;
    if (!name || !name->Buffer) return NULL;
    n = name->Length / sizeof(WCHAR);
    if (n >= sizeof(ascii) || name->Length % sizeof(WCHAR)) return NULL;
    for (i = 0; i < n; ++i) { if (name->Buffer[i] > 127 || !name->Buffer[i]) return NULL; ascii[i] = (char)name->Buffer[i]; }
    ascii[n] = 0;
#ifdef WK51_9X
    for (i = 0; i < publishedCount; ++i)
        if (equal(published[i].Module, "ndis.sys", 1) &&
            equal(published[i].Name, ascii, 0)) return published[i].Address;
    return NULL;
#else
    {
        PVOID p;
#ifdef WK51_MDL_TRANSLATION
        if (translateMdls) return mdlAddress(NULL, "ndis.sys", ascii, 0);
#endif
        p = tableAddress(Wk51Overrides, Wk51OverrideCount, ascii);
#ifdef WK51_ROUTE_9X
        if (!p) p = nativeAddress(NULL, "ndis.sys", ascii, 0);
        if (!p) p = routeSupplement(NULL, "ndis.sys", ascii, 0);
#else
        if (!p) p = tableAddress(Wk51SystemNdis, Wk51SystemNdisCount, ascii);
        if (!p) p = tableAddress(Wk51Supplement, Wk51SupplementCount, ascii);
#endif
        return p;
    }
#endif
}

#if defined(WK51_9X) || defined(WK51_ROUTE_9X)
/* The 18 Fddi* names (record 0044, section 3.3.4): Me's NDIS.VXD has no
 * FDDI filter library, 98's have one. The detectors (installer/wkn51list.py)
 * and the routed lookup's order keep a native library wherever it exists;
 * these answer on Me. Prototypes: the DDK's ffilter.h. */
#include "ndisfddi.h"
static void *fddiAllocate(unsigned long bytes)
{
    PVOID p = NULL;
    if (NdisAllocateMemoryWithTag(&p, (unsigned)bytes, WK51_TAG) != WK51_OK) return NULL;
    return p;
}
static void fddiRelease(void *block, unsigned long bytes) { NdisFreeMemory(block, (unsigned)bytes, 0); }
static const WKFD_OPS fddiOps = { fddiAllocate, fddiRelease };
WK51_LIBRARY BOOLEAN WK51_API fddiCreate(unsigned maxLong, unsigned maxShort, PVOID addressChange,
    PVOID filterChange, PVOID closeAction, PUCHAR adapterLong, PUCHAR adapterShort, PVOID lock, PVOID *filter)
{
    return WkFdCreate(&fddiOps, maxLong, maxShort, (WKFD_ADDRESS_CHANGE)addressChange,
        (WKFD_FILTER_CHANGE)filterChange, (WKFD_DEFERRED_CLOSE)closeAction, adapterLong, adapterShort,
        lock, (WKFD_FILTER **)filter);
}
WK51_LIBRARY VOID WK51_API fddiDelete(PVOID filter) { WkFdDelete(&fddiOps, filter); }
WK51_LIBRARY BOOLEAN WK51_API fddiNoteOpen(PVOID filter, PVOID macBinding, PVOID ndisBinding, PVOID *handle)
{
    return WkFdNoteOpen(&fddiOps, filter, macBinding, ndisBinding, (WKFD_BINDING **)handle);
}
WK51_LIBRARY ULONG WK51_API fddiDeleteOpen(PVOID filter, PVOID handle, PVOID request)
{
    return WkFdDeleteOpen(&fddiOps, filter, handle, request);
}
WK51_LIBRARY ULONG WK51_API fddiChangeLong(PVOID filter, PVOID handle, PVOID request, unsigned count,
    PUCHAR addresses, BOOLEAN set)
{
    return WkFdChange(&fddiOps, filter, handle, request, count, addresses, set, WKFD_LONG);
}
WK51_LIBRARY ULONG WK51_API fddiChangeShort(PVOID filter, PVOID handle, PVOID request, unsigned count,
    PUCHAR addresses, BOOLEAN set)
{
    return WkFdChange(&fddiOps, filter, handle, request, count, addresses, set, WKFD_SHORT);
}
WK51_LIBRARY BOOLEAN WK51_API fddiLoopBack(PVOID filter, PUCHAR address, unsigned length)
{
    return WkFdLoopBack(filter, address, length);
}
WK51_LIBRARY ULONG WK51_API fddiAdjust(PVOID filter, PVOID handle, PVOID request, unsigned classes, BOOLEAN set)
{
    return WkFdAdjust(filter, handle, request, classes, set);
}
WK51_LIBRARY unsigned WK51_API fddiOpenLong(PVOID filter, PVOID handle)
{
    (void)filter;
    return WkFdOpenCount(handle, WKFD_LONG);
}
WK51_LIBRARY unsigned WK51_API fddiOpenShort(PVOID filter, PVOID handle)
{
    (void)filter;
    return WkFdOpenCount(handle, WKFD_SHORT);
}
WK51_LIBRARY VOID WK51_API fddiGlobalLong(ULONG *status, PVOID filter, unsigned bytes, unsigned *count, PUCHAR out)
{
    WkFdQueryGlobal(status, filter, bytes, count, out, WKFD_LONG);
}
WK51_LIBRARY VOID WK51_API fddiGlobalShort(ULONG *status, PVOID filter, unsigned bytes, unsigned *count, PUCHAR out)
{
    WkFdQueryGlobal(status, filter, bytes, count, out, WKFD_SHORT);
}
WK51_LIBRARY VOID WK51_API fddiQueryLong(ULONG *status, PVOID filter, PVOID handle, unsigned bytes,
    unsigned *count, PUCHAR out)
{
    (void)filter;
    WkFdQueryOpen(status, handle, bytes, count, out, WKFD_LONG);
}
WK51_LIBRARY VOID WK51_API fddiQueryShort(ULONG *status, PVOID filter, PVOID handle, unsigned bytes,
    unsigned *count, PUCHAR out)
{
    (void)filter;
    WkFdQueryOpen(status, handle, bytes, count, out, WKFD_SHORT);
}
/* The Dpr forms are the same calls (record 0044, section 3.3.4). */
WK51_LIBRARY VOID WK51_API fddiIndicate(PVOID filter, PVOID macReceiveContext, PUCHAR address,
    unsigned addressLength, PVOID header, unsigned headerSize, PVOID lookahead, unsigned lookaheadSize,
    unsigned packetSize)
{
    WkFdIndicate(&fddiOps, filter, macReceiveContext, address, addressLength, header, headerSize,
        lookahead, lookaheadSize, packetSize);
}
WK51_LIBRARY VOID WK51_API fddiComplete(PVOID filter) { WkFdIndicateComplete(&fddiOps, filter); }
#endif

#ifndef WK51_9X
/* No driver path sets a shared level since record 0117 question 907; kept for the host tests of the answer path. */
static void setSharedVersion(ULONG value)
{
    unsigned level = WkVerCapNdis6Level(value);
    ULONG answer = level ? WkVerCapNdisApi(level) : 0;
    sharedVersion[0].Type = 0;
    sharedVersion[1].Type = 1;
    sharedVersion[0].Data.Integer = sharedVersion[1].Data.Integer = answer;
    sharedAnswer = answer;
}

typedef VOID (WK51_API *WK51_READ_CONFIG)(ULONG *, PVOID *, PVOID, PUNICODE_STRING, ULONG);

#ifdef WK51_ROUTE_9X
#define WK51_PARAMETER_BINARY 4

typedef struct _WK51_CONFIG_VALUE {
    struct _WK51_CONFIG_VALUE *Next;
    PVOID Handle;
    WK51_CONFIG_PARAMETER Parameter;
} WK51_CONFIG_VALUE;

static WK51_CONFIG_VALUE *configValues;

static int readBinaryInteger(WK51_READ_CONFIG lower, ULONG *status, PVOID *parameter,
    PVOID handle, PUNICODE_STRING key, ULONG type)
{
    ULONG probeStatus = WK51_FAILURE;
    PVOID answer = NULL;
    const WK51_CONFIG_PARAMETER *binary;
    const UCHAR *bytes;
    WK51_CONFIG_VALUE *value;
    KIRQL old;

    /* NDIS.VXD can return the binary length as an integer (record 0119). */
    lower(&probeStatus, &answer, handle, key, WK51_PARAMETER_BINARY);
    binary = answer;
    if (probeStatus || !binary || binary->Type != WK51_PARAMETER_BINARY ||
        binary->Data.Binary.Length != 4 || !binary->Data.Binary.Buffer) return 0;

    /* Retagging the native parameter would leave NDIS.VXD with an integer
     * tag on the union that owns its binary buffer. Keep both intact for
     * native cleanup and own the converted answer until this handle closes. */
    value = ExAllocatePoolWithTag(NonPagedPool, sizeof(*value), WK51_TAG);
    if (!value) {
        *status = WK51_RESOURCES;
        return 1;
    }
    bytes = binary->Data.Binary.Buffer;
    value->Handle = handle;
    value->Parameter.Type = type;
    value->Parameter.Data.Integer = (ULONG)bytes[0] | ((ULONG)bytes[1] << 8) |
        ((ULONG)bytes[2] << 16) | ((ULONG)bytes[3] << 24);
    KeAcquireSpinLock(&lock, &old);
    value->Next = configValues;
    configValues = value;
    KeReleaseSpinLock(&lock, old);
    *parameter = &value->Parameter;
    *status = WK51_OK;
    return 1;
}

static VOID WK51_API closeConfiguration(PVOID handle)
{
    typedef VOID (WK51_API *CLOSE)(PVOID);
    CLOSE lower = (CLOSE)nativeAddress(NULL, "ndis.sys", "NdisCloseConfiguration", 0);
    WK51_CONFIG_VALUE **link, *value, *closed = NULL;
    KIRQL old;

    /* Callers serialize close against reads on this handle. Unlink before
     * native close can release the handle for reuse. */
    KeAcquireSpinLock(&lock, &old);
    link = &configValues;
    while ((value = *link) != NULL) {
        if (value->Handle == handle) {
            *link = value->Next;
            value->Next = closed;
            closed = value;
        } else link = &value->Next;
    }
    KeReleaseSpinLock(&lock, old);
    while ((value = closed) != NULL) {
        closed = value->Next;
        ExFreePool(value);
    }
    if (lower) lower(handle);
}
#endif

static VOID WK51_API readConfiguration(ULONG *status, PVOID *parameter,
    PVOID handle, PUNICODE_STRING key, ULONG type)
{
    static const char keyword[] = "ndisversion";
    WK51_READ_CONFIG lower;
#ifdef WK51_ROUTE_9X
    lower = (WK51_READ_CONFIG)nativeAddress(NULL, "ndis.sys", "NdisReadConfiguration", 0);
#else
    lower = (WK51_READ_CONFIG)tableAddress(Wk51SystemNdis, Wk51SystemNdisCount, "NdisReadConfiguration");
#endif
    if (
#ifndef WK51_ROUTE_9X
        sharedAnswer &&
#endif
        handle && type <= 1 && key && key->Buffer &&
        key->Length == (sizeof(keyword) - 1) * sizeof(WCHAR)) {
        unsigned i;
        for (i = 0; i < sizeof(keyword) - 1; ++i) {
            WCHAR c = key->Buffer[i];
            if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
            if (c != (WCHAR)keyword[i]) break;
        }
        if (i == sizeof(keyword) - 1) {
            /* NDIS answers its reserved keyword NdisVersion with a parameter
             * of its own, the configuration's until it is closed; the
             * supplement's answer is written into it, so that each read gets
             * a record no other caller holds. Only where NDIS gives none does
             * the shared record serve, written again at each read. */
            WK51_CONFIG_PARAMETER *record = &sharedVersion[type];
            PVOID own = NULL;
            ULONG ownStatus = WK51_FAILURE;
#ifdef WK51_ROUTE_9X
            if (!sharedAnswer) goto nativeRead;
#endif
            if (lower) lower(&ownStatus, &own, handle, key, type);
            if (!ownStatus && own) record = own;
            record->Type = type;
            record->Data.Integer = sharedAnswer;
            *parameter = record;
            *status = 0;
            return;
        }
    }
#ifdef WK51_ROUTE_9X
    if (lower && handle && type <= 1 && key && key->Buffer &&
        readBinaryInteger(lower, status, parameter, handle, key, type)) return;
nativeRead:
    if (lower) {
        PVOID answer = NULL;
        lower(status, &answer, handle, key, type);
        if (*status == WK51_OK) *parameter = answer;
        return;
    }
#else
    if (lower) {
        lower(status, parameter, handle, key, type);
        return;
    }
#endif
    *status = WK51_FAILURE;               /* *parameter left as it was, as Windows */
}

#ifdef WK51_ROUTE_9X
/* Kept for the stub's unload; one image per stub, so one routine. */
static VOID WK51_API registerUnload(PVOID wrapper, VOID (*handler)(PDRIVER_OBJECT))
{
    (void)wrapper;
    miniportUnload = handler;
}
#endif

#if defined(WK51_USBD) || defined(WK51_ROUTE_9X)
/* Record 0044, section 3.4.1: the USBD of
 * Windows 2000, 98 Second Edition and Me refuses a transfer longer than its
 * pipe's MaximumTransferSize, which USBD_CreateConfigurationRequestEx and
 * USBD_CreateConfigurationRequest leave at one page; Windows XP does not
 * read the member (Windows 2000 and XP DDKs, usbdi.h and usbdlib.h). A
 * request these two build therefore has each bulk pipe's size raised to
 * WK51_PIPE_TRANSFER where it is lower, before the miniport sees it.
 * The RTL8153 XP miniport's observed large requests were bulk IN.
 * Control, interrupt and isochronous pipes keep the constructor's caps. */
typedef struct {
    const UCHAR *Descriptor;
    WK51_USB_INTERFACE *Interface;
} WK51_USB_LIST;

/* usbdi.h: the lengths and pipe counts must describe the same layout. */
#define WK51_USB_SELECT_HEADER FIELD_OFFSET(WK51_USB_SELECT, Interface)
#define WK51_USB_INTERFACE_HEADER FIELD_OFFSET(WK51_USB_INTERFACE, Pipes)
static int usbSelectLayout(const WK51_USB_SELECT *urb)
{
    ULONG at = WK51_USB_SELECT_HEADER, end = urb->Length;
    if (end < at || urb->Function != WK51_USB_SELECT_CONFIGURATION) return 0;
    while (at < end) {
        const WK51_USB_INTERFACE *face = (const WK51_USB_INTERFACE *)((const UCHAR *)urb + at);
        ULONG bytes;
        if (end - at < WK51_USB_INTERFACE_HEADER ||
            face->Length < WK51_USB_INTERFACE_HEADER || face->Length > end - at)
            return 0;
        bytes = face->Length - WK51_USB_INTERFACE_HEADER;
        if (bytes % sizeof(WK51_USB_PIPE) || face->NumberOfPipes != bytes / sizeof(WK51_USB_PIPE))
            return 0;
        at += face->Length;
    }
    return 1;
}

/* USB 2.0, 9.6.3 to 9.6.6: USBD opens an interface's pipes in endpoint
 * descriptor order. The request's pipe type and address are outputs. */
static int usbPipeCaps(WK51_USB_INTERFACE *face, const UCHAR *config,
                       const UCHAR *expected, int writeCaps)
{
    ULONG total = config[2] | (ULONG)config[3] << 8;
    ULONG at = config[0], pipe = 0;
    int found = 0, inside = 0;
    while (at < total) {
        const UCHAR *d = config + at;
        if (total - at < 2 || d[0] < 2 || d[0] > total - at) return 0;
        if (d[1] == 4) {
            if (d[0] < 9) return 0;
            inside = d[2] == face->InterfaceNumber && d[3] == face->AlternateSetting;
            if (inside) {
                if (found || (expected && d != expected) || d[4] != face->NumberOfPipes)
                    return 0;
                found = 1;
            }
        } else if (d[1] == 5) {
            if (d[0] < 7) return 0;
            if (inside) {
                if (pipe >= face->NumberOfPipes) return 0;
                if (writeCaps) {
                    unsigned type = d[3] & 3;
                    ULONG *cap = &face->Pipes[pipe].MaximumTransferSize;
#ifdef WK51_USB_DIAGNOSTIC
                    ULONG original = *cap;
#endif
                    if (type == WK51_USB_BULK && *cap < WK51_PIPE_TRANSFER)
                        *cap = WK51_PIPE_TRANSFER;
#ifdef WK51_USB_DIAGNOSTIC
                    DbgPrint("WKN51U USB config if=%u alt=%u pipe=%u ep=%02x type=%u default=%lu cap=%lu\n",
                        (unsigned)face->InterfaceNumber, (unsigned)face->AlternateSetting,
                        (unsigned)pipe, (unsigned)d[2], type, original, *cap);
#endif
                }
                ++pipe;
            }
        }
        at += d[0];
    }
    return found && pipe == face->NumberOfPipes;
}

static VOID widenPipes(WK51_USB_SELECT *urb, const UCHAR *config, const WK51_USB_LIST *list)
{
    ULONG at, index;
    int pass;
    if (!urb || !config || !usbSelectLayout(urb) ||
        config[0] < 9 || config[1] != 2 || config[0] > (config[2] | (ULONG)config[3] << 8))
        return;
    /* Validate every interface and the Ex constructor's associations before
     * writing any cap. A bad later interface must leave the whole URB alone. */
    for (pass = 0; pass < 2; ++pass) {
        for (at = WK51_USB_SELECT_HEADER, index = 0; at < urb->Length; ++index) {
            WK51_USB_INTERFACE *face = (WK51_USB_INTERFACE *)((PUCHAR)urb + at);
            if (list && (!list[index].Descriptor || list[index].Interface != face)) return;
            if (!usbPipeCaps(face, config, list ? list[index].Descriptor : NULL, pass)) return;
            at += face->Length;
        }
        if (list && list[index].Descriptor) return;
    }
}

VOID Wk51WidenPipes(WK51_USB_SELECT *urb, const VOID *config)
{
    widenPipes(urb, config, NULL);
}
typedef WK51_USB_SELECT *(WK51_API *WK51_USB_CREATE)(PVOID, PVOID);
/* Each name calls the system's export of the same name. */
static WK51_USB_SELECT *createRequest(const char *name, PVOID descriptor, PVOID second, int extended)
{
    WK51_USB_CREATE lower;
    WK51_USB_SELECT *urb;
#ifdef WK51_ROUTE_9X
    lower = (WK51_USB_CREATE)nativeAddress(NULL, "usbd.sys", name, 0);
#else
    lower = (WK51_USB_CREATE)tableAddress(Wk51SystemUsbd, Wk51SystemUsbdCount, name);
#endif
    /* Not found: no request, as the system's answers when it has no memory. */
    urb = lower ? lower(descriptor, second) : NULL;
    if (urb && urb->Length >= WK51_USB_SELECT_HEADER && urb->ConfigurationDescriptor == descriptor) {
        if (extended) {
            if (second) widenPipes(urb, descriptor, (const WK51_USB_LIST *)second);
        } else Wk51WidenPipes(urb, descriptor);
    }
    return urb;
}
static WK51_USB_SELECT * WK51_API usbRequestEx(PVOID descriptor, PVOID list)
{ return createRequest("USBD_CreateConfigurationRequestEx", descriptor, list, 1); }
static WK51_USB_SELECT * WK51_API usbRequestExDecorated(PVOID descriptor, PVOID list)
{ return createRequest("_USBD_CreateConfigurationRequestEx@8", descriptor, list, 1); }
static WK51_USB_SELECT * WK51_API usbRequest(PVOID descriptor, PVOID size)
{ return createRequest("USBD_CreateConfigurationRequest", descriptor, size, 0); }
#endif

#ifdef WK51_ROUTE_9X
static VOID WK51_API initializeString(PUNICODE_STRING destination, PUCHAR source)
{
    const unsigned maxChars = 0xfffeU / sizeof(WCHAR) - 1;
    PVOID buffer = NULL;
    PWSTR wide;
    unsigned count, i;
    if (!destination) return;
    destination->Buffer = NULL;
    destination->Length = destination->MaximumLength = 0;
    if (!source) return;
    for (count = 0; count < maxChars && source[count]; ++count) { }
    if (source[count]) return;
    if (nativeInitializeString) {
        nativeInitializeString(destination, source);
        return;
    }
    if (NdisAllocateMemoryWithTag(&buffer, (count + 1) * sizeof(WCHAR), WK51_TAG) != WK51_OK || !buffer)
        return;
    wide = buffer;
    for (i = 0; i < count; ++i) wide[i] = (WCHAR)source[i];
    wide[count] = 0;
    destination->Buffer = wide;
    destination->Length = (USHORT)(count * sizeof(WCHAR));
    destination->MaximumLength = (USHORT)((count + 1) * sizeof(WCHAR));
}

#ifdef WK51_MDL_TRANSLATION
static VOID WK51_API copySendInfo(WKN_PACKET *destination, WKN_PACKET *source)
{
    Wk51MdlCopySendInfo(destination, source, nativeCopySendInfo);
}
#endif
#endif

#ifdef WK51_ROUTE_9X
/* NdisQueryBufferSafe for a routed image on 98 Second Edition, whose
 * NDIS.VXD lacks it; Me binds its own through the companion. The address
 * argument is optional (XP DDK ndis.h); queryBuffer takes the system's
 * safe query where there is one, else the plain query, which maps nothing
 * and so cannot fail. */
static VOID WK51_API querySafe(PMDL buffer, PVOID *address, unsigned *length, unsigned priority)
{
    PVOID va;
    unsigned n;
    queryBuffer(buffer, &va, &n, priority);
    if (address) *address = va;
    if (length) *length = n;
}

/* NdisGetCurrentProcessorCounts for 98 Second Edition, as WKNDIS.SYS
 * answers it on 95 and NT (record 0043, section 3.1): no 98 export
 * measures idle time, so idle and kernel-and-user time are one running
 * count, the system's up time in milliseconds, and the processor is 0. */
static VOID WK51_API processorCounts(PULONG idle, PULONG kernelAndUser, PULONG index)
{
    ULONG now = 0;
    NdisGetSystemUpTime(&now);
    if (idle) *idle = now;
    if (kernelAndUser) *kernelAndUser = now;
    if (index) *index = 0;
}

/* The Net instance's DriverDesc, read when the stub loads the image, for
 * NdisMQueryAdapterInstanceName. One routed stub serves the instances of
 * one vendor image; a value that does not fit is left out. */
#define WK51_DESCRIPTION_CHARS 128
static WCHAR adapterDescription[WK51_DESCRIPTION_CHARS];

static VOID readDescription(HANDLE key, PKEY_VALUE_PARTIAL_INFORMATION value, ULONG capacity)
{
    ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data), returned = 0, i, n;
    UNICODE_STRING name;
    const WCHAR *text;
    adapterDescription[0] = 0;
    RtlInitUnicodeString(&name, L"DriverDesc");
    if (!NT_SUCCESS(ZwQueryValueKey(key, &name, KeyValuePartialInformation, value, capacity, &returned)) ||
        returned > capacity || returned < header || value->Type != REG_SZ ||
        (value->DataLength & 1) || value->DataLength > returned - header) return;
    text = (const WCHAR *)value->Data;
    n = value->DataLength / sizeof(WCHAR);
    for (i = 0; i < n && text[i]; ++i) {
        if (i + 1 == WK51_DESCRIPTION_CHARS) { adapterDescription[0] = 0; return; }
        adapterDescription[i] = text[i];
    }
    adapterDescription[i] = 0;
}

/* NdisMQueryAdapterInstanceName for 98 Second Edition (Me and 2000 bind
 * their own): the Net instance's DriverDesc, the name XP gives the
 * adapter, with " #2" and on for each later adapter of the image, as XP
 * numbers instances of one description; "WKN51 adapter" where the instance
 * has none. The buffer comes from NdisAllocateMemoryWithTag (through the
 * stub's own route, whose NdisFreeMemory the caller frees it with). */
static ULONG WK51_API instanceName(PUNICODE_STRING name, PVOID handle)
{
    static const char fallback[] = "WKN51 adapter";
    WCHAR text[WK51_DESCRIPTION_CHARS + 12], digits[10];
    WK51_ADAPTER *a;
    unsigned number = 0, n = 0, count = 0;
    PWSTR buffer = NULL;
    KIRQL old;
    if (!name) return WK51_FAILURE;
    name->Buffer = NULL;
    name->Length = name->MaximumLength = 0;
    KeAcquireSpinLock(&lock, &old);
    a = find(handle, 1);
    /* adapters holds the newest first: the ones after it came before. */
    if (a) for (a = a->Next; a; a = a->Next) ++number;
    else number = (unsigned)-1;
    KeReleaseSpinLock(&lock, old);
    if (number == (unsigned)-1) return WK51_FAILURE;
    if (adapterDescription[0]) {
        while (adapterDescription[n]) { text[n] = adapterDescription[n]; ++n; }
    } else {
        while (fallback[n]) { text[n] = (WCHAR)fallback[n]; ++n; }
    }
    if (number) {
        ++number;
        text[n++] = ' '; text[n++] = '#';
        do { digits[count++] = (WCHAR)('0' + number % 10); number /= 10; } while (number);
        while (count) text[n++] = digits[--count];
    }
    text[n] = 0;
    if (routeAllocateMemoryWithTag((PVOID *)&buffer, (n + 1) * sizeof(WCHAR), WK51_TAG) != WK51_OK || !buffer)
        return WK51_RESOURCES;
    copy(buffer, text, (n + 1) * sizeof(WCHAR));
    name->Buffer = buffer;
    name->Length = (USHORT)(n * sizeof(WCHAR));
    name->MaximumLength = (USHORT)((n + 1) * sizeof(WCHAR));
    return WK51_OK;
}
#endif

#define E(n, f) { n, (PVOID)f }
#if defined(WK51_USBD) || defined(WK51_ROUTE_9X)
/* usbd.sys names only: no part of NdisGetRoutineAddress's answer. The
 * decorated name is the second export of the same function, which 98
 * Second Edition's usbd.sys has alone. */
const WKPB_ENTRY Wk51UsbOverrides[] = {
    E("USBD_CreateConfigurationRequestEx", usbRequestEx),
    E("_USBD_CreateConfigurationRequestEx@8", usbRequestExDecorated),
    E("USBD_CreateConfigurationRequest", usbRequest)
};
const unsigned long Wk51UsbOverrideCount = sizeof(Wk51UsbOverrides) / sizeof(Wk51UsbOverrides[0]);
#endif
const WKPB_ENTRY Wk51Overrides[] = {
    E("NdisMRegisterMiniport", Wk51Register), E("NdisMSetAttributes", Wk51AttributesLegacy), E("NdisMSetAttributesEx", Wk51Attributes),
    E("NdisMRegisterAdapterShutdownHandler", Wk51RegisterShutdown),
    E("NdisMDeregisterAdapterShutdownHandler", Wk51DeregisterShutdown),
    E("NdisMInitializeTimer", Wk51InitializeTimer),
    E("NdisSetTimer", setTimer), E("NdisMSetTimer", setTimer),
    E("NdisMSetPeriodicTimer", setPeriodicTimer),
    E("NdisCancelTimer", cancelTimer), E("NdisMCancelTimer", cancelMiniportTimer),
    E("NdisGetVersion", version),
    /* native */ E("NdisReadConfiguration", readConfiguration),
    E("NdisGetRoutineAddress", routineAddress),
    E("NdisSend", routeSend), E("NdisMSendComplete", routeSendComplete)
#ifdef WK51_ADAPTER_DIAG
    , E("NdisMQueryInformationComplete", diagQueryComplete)
    , E("NdisMSetInformationComplete", diagSetComplete)
    , E("NdisMIndicateStatus", diagIndicate)
#endif
#ifdef WK51_ROUTE_9X
    , /* native */ E("NdisCloseConfiguration", closeConfiguration)
    , E("NdisMRegisterUnloadHandler", registerUnload)
    , E("NdisAllocateMemoryWithTag", routeAllocateMemoryWithTag)
    , E("NdisAllocateMemory", routeAllocateMemory)
    , E("NdisFreeMemory", routeFreeMemory)
    , E("NdisMAllocateSharedMemory", allocateShared),
    E("NdisMFreeSharedMemory", freeShared),
    /* me */ E("NdisInitializeString", initializeString)
#ifdef WK51_MDL_TRANSLATION
    , /* me */ E("NdisIMCopySendPerPacketInfo", copySendInfo)
#endif
#endif
};
const unsigned long Wk51OverrideCount = sizeof(Wk51Overrides) / sizeof(Wk51Overrides[0]);
const WKPB_ENTRY Wk51Supplement[] = {
    E("NdisCreateBlockPool", createPool), E("NdisDestroyBlockPool", destroyPool),
    E("NdisAllocateFromBlockPool", allocateBlock), E("NdisFreeToBlockPool", freeBlock),
    E("NdisGeneratePartialCancelId", partialId), E("NdisSetPacketCancelId", setCancel),
    E("NdisGetPacketCancelId", getCancel), E("NdisCancelSendPackets", cancelSend),
    E("NdisQueryPendingIOCount", pending), E("NdisIMGetCurrentPacketStack", packetStack),
    E("NdisIMNotifyPnPEvent", notify), E("NdisSetPacketStatus", setStatus),
    E("NdisPacketSize", packetSize),
    E("NdisGetFirstBufferFromPacketSafe", firstBuffer), E("NdisCopyFromPacketToPacketSafe", copyPackets),
    E("NdisGetPoolFromPacket", packetPool),
    E("NdisSetTimerEx", Wk51SetTimerEx),
    E("NdisGetSharedDataAlignment", alignment), E("NdisMGetDmaAlignment", dmaAlignment),
    E("WkN51PrepareSend", prepareSend), E("WkN51ReleaseSend", releaseSendPacket)
#ifdef WK51_ROUTE_9X
    /* 98 SE lacks these; Me's own are bound through its companion. */
    , /* me */ E("NdisQueryBufferSafe", querySafe)
    , /* me */ E("NdisGetCurrentProcessorCounts", processorCounts)
    , /* me */ E("NdisMQueryAdapterInstanceName", instanceName)
    /* Me lacks these; 98 SE's own are found first (record 0044, 3.3.4). */
    , /* se */ E("FddiChangeFilterLongAddresses", fddiChangeLong)
    , /* se */ E("FddiChangeFilterShortAddresses", fddiChangeShort)
    , /* se */ E("FddiCreateFilter", fddiCreate)
    , /* se */ E("FddiDeleteFilter", fddiDelete)
    , /* se */ E("FddiDeleteFilterOpenAdapter", fddiDeleteOpen)
    , /* se */ E("FddiFilterAdjust", fddiAdjust)
    , /* se */ E("FddiFilterDprIndicateReceive", fddiIndicate)
    , /* se */ E("FddiFilterDprIndicateReceiveComplete", fddiComplete)
    , /* se */ E("FddiFilterIndicateReceive", fddiIndicate)
    , /* se */ E("FddiFilterIndicateReceiveComplete", fddiComplete)
    , /* se */ E("FddiNoteFilterOpenAdapter", fddiNoteOpen)
    , /* se */ E("FddiNumberOfOpenFilterLongAddresses", fddiOpenLong)
    , /* se */ E("FddiNumberOfOpenFilterShortAddresses", fddiOpenShort)
    , /* se */ E("FddiQueryGlobalFilterLongAddresses", fddiGlobalLong)
    , /* se */ E("FddiQueryGlobalFilterShortAddresses", fddiGlobalShort)
    , /* se */ E("FddiQueryOpenFilterLongAddresses", fddiQueryLong)
    , /* se */ E("FddiQueryOpenFilterShortAddresses", fddiQueryShort)
    , /* se */ E("FddiShouldAddressLoopBack", fddiLoopBack)
#endif
};
const unsigned long Wk51SupplementCount = sizeof(Wk51Supplement) / sizeof(Wk51Supplement[0]);
#ifdef WK51_ROUTE_9X
static const WKPB_ENTRY Wk51SeSupplement[] = {
    /* me */ E("NdisClGetProtocolVcContextFromTapiCallId", WkN51TapiContext),
    /* me */ E("NdisMCmRequest", WkN51MCmRequest),
    /* me */ E("NdisIMCancelInitializeDeviceInstance", WkN51CancelInitialize),
    /* me */ E("NdisQueryBindInstanceName", WkN51QueryBindName)
};

static PVOID routeSupplement(PVOID context, const char *module, const char *name,
    unsigned ordinal)
{
    PVOID address;
    (void)context; (void)ordinal;
    if (!name || !equal(module, "ndis.sys", 1)) return NULL;
    address = tableAddress(Wk51Supplement, Wk51SupplementCount, name);
    if (address) return address;
    address = tableAddress(Wk51SeSupplement,
        sizeof(Wk51SeSupplement) / sizeof(Wk51SeSupplement[0]), name);
    /* The lease establishes a live companion. The VxD's native gates
     * distinguish an absent SE name from an omitted Me companion cell. */
    if (!address || !nativeLease ||
        !WkN51NativeProbe(WK51_SE_NDIS_ABSENT, NULL, name)) return NULL;
    return address;
}
#endif

/* Kernel names 98 Second Edition, Me and 2000 lack. The companion
 * generator (installer/wkn51probe.py) reads the K entries: a routed
 * image's import of one is answered here, never through the companion. */
#define K(n, f) { n, (PVOID)f }
const WKPB_ENTRY Wk51Kernel[] = {
    K("_vsnwprintf", Wk51Vsnwprintf),
    /* wkn51kern.c: 98 SE, Me and 2000 lack the S-list pair; 98 SE and Me
     * the others. */
    K("ExFreePoolWithTag", Wk51ExFreePoolWithTag),
    K("InterlockedPopEntrySList", Wk51InterlockedPopEntrySList),
    K("InterlockedPushEntrySList", Wk51InterlockedPushEntrySList),
    K("IoReuseIrp", Wk51IoReuseIrp),
    /* All three systems lack the plain XP cancel-safe queue routines. */
    K("IoCsqInitialize", Wk51IoCsqInitialize),
    K("IoCsqInsertIrp", Wk51IoCsqInsertIrp),
    K("IoCsqRemoveIrp", Wk51IoCsqRemoveIrp),
    K("IoCsqRemoveNextIrp", Wk51IoCsqRemoveNextIrp),
    K("ZwQuerySystemInformation", Wk51QuerySystemInformation),
    /* Record 0119's routed-image forms, which WKN6R.SYS gives too. */
    K("IoWMIOpenBlock", Wk51WmiOpenBlock),
    K("IoWMIQueryAllData", Wk51WmiQueryAllData),
    K("KeRegisterBugCheckReasonCallback", Wk51RegisterBugCheckReason),
    K("KeDeregisterBugCheckReasonCallback", Wk51DeregisterBugCheckReason),
    K("WmiQueryTraceInformation", Wk51WmiQueryTraceInformation),
    K("WmiTraceMessage", Wk51WmiTraceMessage),
#ifdef WK51_ROUTE_9X
#define R(n, f) K(n, f)
    R("KeBugCheck", Wk51KeBugCheck),
    R("RtlCharToInteger", Wk51RtlCharToInteger),
    R("ZwOpenFile", Wk51ZwOpenFile),
#undef R
#endif
    K("_aulldvrm", Wk51Aulldvrm),
    K("_chkstk", Wk51Chkstk)
};
const unsigned long Wk51KernelCount = sizeof(Wk51Kernel) / sizeof(Wk51Kernel[0]);


#ifdef WK51_ROUTE_9X
#define H(n, f) K(n, f)
static const WKPB_ENTRY halFallbacks[] = {
    H("KeLowerIrql", Wk51KeLowerIrql),
    H("KeRaiseIrqlToDpcLevel", Wk51KeRaiseIrqlToDpcLevel)
};
#undef H
#define WK51_HAL_COUNT (sizeof(halFallbacks) / sizeof(halFallbacks[0]))
#endif
#undef K

#ifdef WK51_USB_DIAGNOSTIC
typedef NTSTATUS (FASTCALL *WK51_CALL_DRIVER)(PDEVICE_OBJECT, PIRP);
static WK51_CALL_DRIVER usbLowerCall;
static ULONG usbTraceIn, usbTraceOut;
#define WK51_USB_TRACE_LIMIT 32

static VOID traceUsbSelection(PURB urb)
{
    unsigned offset;

    if (!usbSelectLayout((const WK51_USB_SELECT *)urb)) return;
    for (offset = WK51_USB_SELECT_HEADER; offset < urb->UrbHeader.Length;) {
        PUSBD_INTERFACE_INFORMATION info = (PVOID)((PUCHAR)urb + offset);
        unsigned i;

        for (i = 0; i < info->NumberOfPipes; ++i)
            DbgPrint("WKN51U USB select if=%u alt=%u pipe=%u cap=%lu\n",
                (unsigned)info->InterfaceNumber, (unsigned)info->AlternateSetting,
                i, info->Pipes[i].MaximumTransferSize);
        offset += info->Length;
    }
}

static NTSTATUS FASTCALL traceUsbCall(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(irp);
    PURB urb;
    NTSTATUS status;
    ULONG n = 0, in = 0;

    if (stack->MajorFunction == IRP_MJ_INTERNAL_DEVICE_CONTROL &&
        stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_INTERNAL_USB_SUBMIT_URB) {
        urb = stack->Parameters.Others.Argument1;
        if (urb && urb->UrbHeader.Length >= sizeof(urb->UrbHeader) &&
            urb->UrbHeader.Function == URB_FUNCTION_SELECT_CONFIGURATION)
            traceUsbSelection(urb);
        if (urb && urb->UrbHeader.Length >= sizeof(urb->UrbBulkOrInterruptTransfer) &&
            urb->UrbHeader.Function == URB_FUNCTION_BULK_OR_INTERRUPT_TRANSFER) {
            ULONG *count;
            KIRQL old;
            in = urb->UrbBulkOrInterruptTransfer.TransferFlags & USBD_TRANSFER_DIRECTION_IN;
            count = in ? &usbTraceIn : &usbTraceOut;
            KeAcquireSpinLock(&lock, &old);
            if (*count < WK51_USB_TRACE_LIMIT) n = ++*count;
            KeReleaseSpinLock(&lock, old);
            if (n)
                DbgPrint("WKN51U USB dir=%lu n=%lu irp=%p dev=%p pipe=%p flags=%08lx len=%lu mdl=%p va=%p\n",
                    in, n, irp, device, urb->UrbBulkOrInterruptTransfer.PipeHandle,
                    urb->UrbBulkOrInterruptTransfer.TransferFlags,
                    urb->UrbBulkOrInterruptTransfer.TransferBufferLength,
                    urb->UrbBulkOrInterruptTransfer.TransferBufferMDL,
                    urb->UrbBulkOrInterruptTransfer.TransferBuffer);
        }
    }
    status = usbLowerCall(device, irp);
    /* Inline completion can free the request before dispatch returns. */
    if (n)
        DbgPrint("WKN51U USB dir=%lu n=%lu dispatch=%08lx\n", in, n, (ULONG)(unsigned)status);
    return status;
}
#endif

static PVOID nativeAddress(PVOID context, const char *module, const char *name, unsigned ordinal)
{
#ifdef WK51_ROUTE_9X
    char symbol[256], digits[5];
    unsigned i = 0, n = 0;
    (void)context;
    if (!nativeLease) return NULL;
    /* NDIS ordinal lookups would bypass the name-based routing rules. */
    if (equal(module, "ndis.sys", 1) && !name) return NULL;
    while (*module && i < sizeof(symbol) - 8) {
        char c = *module++;
        symbol[i++] = c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c;
    }
    if (*module) return NULL;
    symbol[i++] = '!';
    if (name) {
        while (*name && i < sizeof(symbol) - 1) symbol[i++] = *name++;
        if (*name) return NULL;
    } else {
        if (ordinal > 0xffff) return NULL;
        symbol[i++] = '#';
        do {
            digits[n++] = (char)('0' + ordinal % 10);
            ordinal /= 10;
        } while (ordinal);
        while (n) symbol[i++] = digits[--n];
    }
    symbol[i] = 0;
    return WkN51NativeProbe(WK51_NATIVE_FIND, nativeLease, symbol);
#else
    WCHAR wide[128]; UNICODE_STRING u; unsigned i;
    (void)context; (void)ordinal;
    if (!name || (!equal(module, "ntoskrnl.exe", 1) && !equal(module, "hal.dll", 1))) return NULL;
    for (i = 0; name[i]; ++i) { if (i == 127) return NULL; wide[i] = (WCHAR)(unsigned char)name[i]; }
    wide[i] = 0; u.Buffer = wide; u.Length = (USHORT)(i * sizeof(WCHAR)); u.MaximumLength = u.Length + sizeof(WCHAR);
#ifdef WK51_USB_DIAGNOSTIC
    if (equal(module, "ntoskrnl.exe", 1) && equal(name, "IofCallDriver", 0)) {
        usbLowerCall = (WK51_CALL_DRIVER)MmGetSystemRoutineAddress(&u);
        return usbLowerCall ? (PVOID)traceUsbCall : NULL;
    }
#endif
    return MmGetSystemRoutineAddress(&u);
#endif
}
#ifdef WK51_ROUTE_9X
/* The routed stub has no table of the system's usbd.sys: a name stands in
 * front only where the running system has it, so that an import the system
 * lacks still fails the bind. */
static PVOID usbOverride(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    PVOID own;
    (void)context; (void)ordinal;
    if (!name || !equal(module, "usbd.sys", 1)) return NULL;
    own = tableAddress(Wk51UsbOverrides, Wk51UsbOverrideCount, name);
    return own && nativeAddress(NULL, "usbd.sys", name, 0) ? own : NULL;
}
#endif
#ifdef WK51_MDL_TRANSLATION
static PVOID mdlAddress(PVOID context, const char *module, const char *name, unsigned ordinal)
{
#define M(name, address) E(name, address)
    static const WKPB_ENTRY buffers[] = {
        M("NdisAllocateBuffer", mdlAllocateBuffer), M("NdisFreeBuffer", mdlFreeBuffer),
        M("NdisAllocateBufferPool", mdlAllocateBufferPool), M("NdisFreeBufferPool", mdlFreeBufferPool),
        M("NdisAllocatePacketPool", mdlAllocatePacketPool), M("NdisAllocatePacketPoolEx", mdlAllocatePacketPoolEx),
        M("NdisFreePacketPool", mdlFreePacketPool),
        M("NdisAllocatePacket", mdlAllocatePacketNormal),
        M("NdisFreePacket", mdlFreePacketNormal),
        M("NdisDprAllocatePacket", mdlAllocatePacketDpr),
        M("NdisDprFreePacket", mdlFreePacketDpr),
        M("NdisDprAllocatePacketNonInterlocked", mdlAllocatePacketNonInterlocked),
        M("NdisDprFreePacketNonInterlocked", mdlFreePacketNonInterlocked),
        M("NdisMIndicateReceivePacket", routePacketIndicate),
        M("NdisMTransferDataComplete", routeTdComplete),
        M("NdisMResetComplete", routeResetComplete),
        M("NdisMInitializeScatterGatherDma", mdlInitializeScatterGather),
        M("NdisMStartBufferPhysicalMapping", mdlStartDma),
        M("NdisMCompleteBufferPhysicalMapping", mdlCompleteDma),
        M("NdisMFreeMapRegisters", mdlFreeMapRegisters),
        M("NdisAdjustBufferLength", mdlAdjustLength), M("NdisQueryBuffer", mdlQueryBuffer),
        M("NdisQueryBufferSafe", mdlQuerySafe), M("NdisQueryBufferOffset", mdlQueryOffset),
        M("NdisBufferLength", mdlBufferLength), M("NdisBufferVirtualAddress", mdlBufferAddress),
        M("NdisBufferVirtualAddressSafe", mdlBufferAddressSafe),
        M("NdisGetFirstBufferFromPacket", mdlFirstBuffer),
        M("NdisCopyFromPacketToPacket", mdlCopyPackets),
        M("NdisGetFirstBufferFromPacketSafe", firstBuffer),
        M("NdisCopyFromPacketToPacketSafe", copyPackets),
        M("NdisUnchainBufferAtFront", mdlUnchainFront), M("NdisUnchainBufferAtBack", mdlUnchainBack)
    };
    static const WKPB_ENTRY maps[] = {
        M("IoFreeMdl", mdlIoFree), M("MmMapLockedPages", mdlMap),
        M("MmMapLockedPagesSpecifyCache", mdlMapSpecifyCache),
        M("MmUnmapLockedPages", mdlUnmap)
    };
#undef M
    static const char *const unsupported[] = {
        "NdisRegisterProtocol", "NdisRegisterProtocolDriver", "NdisOpenAdapter",
        "NdisSend", "NdisSendPackets", "NdisTransferData", "NdisReturnPackets",
        "NdisGetReceivedPacket", "NdisCoSendPackets", "NdisMCoSendComplete",
        "NdisMCoIndicateReceivePacket", "NdisMWanSendComplete",
        "NdisCopyBuffer", "NdisGetBufferPhysicalArraySize",
        "NdisSetupDmaTransfer", "NdisCompleteDmaTransfer"
    };
    PVOID address;
    unsigned i;
    if (equal(module, "ndis.sys", 1)) {
        if (!name) return NULL;
        for (i = 0; i < sizeof(unsupported) / sizeof(*unsupported); ++i)
            if (equal(name, unsupported[i], 0)) return NULL;
        address = tableAddress(buffers, sizeof(buffers) / sizeof(*buffers), name);
        if (!address) address = tableAddress(Wk51Overrides, Wk51OverrideCount, name);
        if (address) return address;
    } else if (name && equal(module, "ntoskrnl.exe", 1)) {
        if (equal(name, "MmMapLockedPagesSpecifyCache", 0) && !mdlRegistry.Ops.MapSpecifyCache)
            return NULL;
        address = tableAddress(maps, sizeof(maps) / sizeof(*maps), name);
        if (address) return address;
    }
    address = usbOverride(context, module, name, ordinal);
    if (!address) address = nativeAddress(context, module, name, ordinal);
    if (!address) address = routeSupplement(context, module, name, ordinal);
    if (!address && name && equal(module, "ntoskrnl.exe", 1))
        address = tableAddress(Wk51Kernel, Wk51KernelCount, name);
    if (!address && name && equal(module, "hal.dll", 1))
        address = tableAddress(halFallbacks, WK51_HAL_COUNT, name);
    return address;
}

#ifndef WK51_TEST
/* 98 SE and Me catalog rows common to both NTKERN and NDIS providers.
 * These are the stub's own IAT targets, never the vendor's bound IAT. */
static VOID bindMdlProviders(WK51_MDL_OPS *ops)
{
    ops->AllocateBuffer = NdisAllocateBuffer;
    ops->FreeBuffer = NdisFreeBuffer;
    ops->FreeBufferPool = NdisFreeBufferPool;
    ops->AdjustLength = NdisAdjustBufferLength;
    ops->QueryBuffer = NdisQueryBuffer;
    ops->QueryOffset = NdisQueryBufferOffset;
    ops->AllocateMdl = IoAllocateMdl;
    ops->BuildMdl = MmBuildMdlForNonPagedPool;
    ops->FreeMdl = IoFreeMdl;
    ops->Map = MmMapLockedPages;
    ops->Unmap = MmUnmapLockedPages;
    ops->StartDma = NdisMStartBufferPhysicalMapping;
    ops->CompleteDma = NdisMCompleteBufferPhysicalMapping;
    ops->AllocateBufferPool = NdisAllocateBufferPool;
    ops->FreeMapRegisters = NdisMFreeMapRegisters;
    nativeAllocateBufferPool = NdisAllocateBufferPool;
    nativeAllocatePacketPool = NdisAllocatePacketPool;
    nativeAllocatePacketPoolEx = NdisAllocatePacketPoolEx;
    nativePacketAlloc[PACKET_NORMAL] = NdisAllocatePacket;
    nativePacketAlloc[PACKET_DPR] = NdisDprAllocatePacket;
    nativePacketAlloc[PACKET_NONINTERLOCKED] = NdisDprAllocatePacketNonInterlocked;
    nativePacketFree[PACKET_NORMAL] = NdisFreePacket;
    nativePacketFree[PACKET_DPR] = NdisDprFreePacket;
    nativePacketFree[PACKET_NONINTERLOCKED] = NdisDprFreePacketNonInterlocked;
}
#else
static VOID bindMdlProviders(WK51_MDL_OPS *ops);
#endif

static int needsCacheMap(void *context, const char *module, const char *name)
{
    BOOLEAN *needed = context;
    if (name && equal(module, "ntoskrnl.exe", 1) &&
        equal(name, "MmMapLockedPagesSpecifyCache", 0)) *needed = TRUE;
    return 1;
}

static BOOLEAN selectMdlMode(const UCHAR *file, ULONG size)
{
    enum WK51_MDL_FORM form = Wk51MdlClassify(file, size);
    WK51_MDL_OPS ops;
    BOOLEAN cacheMap = FALSE, complete = FALSE;
    unsigned i;

    if (form == WK51_MDL_NT && WK51_ENABLE_MDL) {
        zero(&ops, sizeof(ops));
        bindMdlProviders(&ops);
        ops.QuerySafe = (WKN_SAFE_QUERY)WkN51NativeProbe(WK51_NATIVE_SAFE_QUERY, NULL, NULL);
        ops.MapSpecifyCache = (WK51_MAP_CACHE)nativeAddress(NULL, "ntoskrnl.exe",
            "MmMapLockedPagesSpecifyCache", 0);
        complete = (BOOLEAN)(WkPbVisitImports(file, size, needsCacheMap, &cacheMap) == WKPB_OK &&
            (!cacheMap || ops.MapSpecifyCache) &&
            nativeAllocateBufferPool && nativeAllocatePacketPool && nativeAllocatePacketPoolEx);
        for (i = 0; complete && i < PACKET_VARIANTS; ++i)
            complete = (BOOLEAN)(nativePacketAlloc[i] && nativePacketFree[i]);
        if (complete) complete = Wk51MdlInit(&mdlRegistry, &ops);
    }
    translateMdls = complete;
    return (BOOLEAN)!Wk51MdlRefuse(form, WK51_ENABLE_MDL, complete);
}
#endif

unsigned Wk51Resolvers(WKPB_RESOLVER *resolvers)
{
    unsigned count = 0;
    zero(resolvers, WK51_RESOLVER_CAP * sizeof(*resolvers));
#ifdef WK51_MDL_TRANSLATION
    if (translateMdls) {
        resolvers[0].Callback = mdlAddress;
        return 1;
    }
#endif
    resolvers[count].Module = "ndis.sys"; resolvers[count].Table = Wk51Overrides; resolvers[count++].Count = Wk51OverrideCount;
#ifdef WK51_ROUTE_9X
    resolvers[count++].Callback = usbOverride;
#else
    resolvers[count].Module = "ndis.sys"; resolvers[count].Table = Wk51SystemNdis; resolvers[count++].Count = Wk51SystemNdisCount;
#ifdef WK51_USBD
    resolvers[count].Module = "usbd.sys"; resolvers[count].Table = Wk51UsbOverrides; resolvers[count++].Count = Wk51UsbOverrideCount;
    resolvers[count].Module = "usbd.sys"; resolvers[count].Table = Wk51SystemUsbd; resolvers[count++].Count = Wk51SystemUsbdCount;
#endif
#ifdef WK51_WDF
    resolvers[count].Module = "wdfldr.sys"; resolvers[count].Table = Wk51SystemWdf; resolvers[count++].Count = Wk51SystemWdfCount;
#endif
#endif
    resolvers[count++].Callback = nativeAddress;
#ifdef WK51_ROUTE_9X
    resolvers[count++].Callback = routeSupplement;
#else
    resolvers[count].Module = "ndis.sys"; resolvers[count].Table = Wk51Supplement; resolvers[count++].Count = Wk51SupplementCount;
#endif
    /* After the system's lookup: a kernel that exports the name keeps it. */
    resolvers[count].Module = "ntoskrnl.exe"; resolvers[count].Table = Wk51Kernel; resolvers[count++].Count = Wk51KernelCount;
#ifdef WK51_ROUTE_9X
    resolvers[count].Module = "hal.dll"; resolvers[count].Table = halFallbacks; resolvers[count++].Count = WK51_HAL_COUNT;
#endif
    return count;
}
static int validEntry(ULONG rva, ULONG bytes) { return rva != 0 && rva < bytes; }
#ifdef WK51_ROUTE_9X
#include "wkn9xroute.h"
#endif

/* Return whether an explicit 0 or 1 was read, so 0 can override the kit. */
static BOOLEAN queryReportVersion(HANDLE key, const WCHAR *valueName, BOOLEAN *enabled)
{
    unsigned setting;
    ULONG buffer[(FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(setting) + sizeof(ULONG) - 1) / sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION value = (PKEY_VALUE_PARTIAL_INFORMATION)buffer;
    UNICODE_STRING name;
    ULONG returned;
    NTSTATUS status;
    RtlInitUnicodeString(&name, valueName);
    status = ZwQueryValueKey(key, &name, KeyValuePartialInformation, buffer, sizeof(buffer), &returned);
    if (!NT_SUCCESS(status) || returned > sizeof(buffer) ||
        returned < FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(setting) ||
        value->Type != REG_DWORD || value->DataLength != sizeof(setting))
        return FALSE;
    copy(&setting, value->Data, sizeof(setting));
    if (setting > 1) return FALSE;
    *enabled = (BOOLEAN)setting;
    return TRUE;
}

static BOOLEAN readReportVersion(HANDLE parameters)
{
    static const WCHAR key[] = L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\WdmKit";
    HANDLE kit;
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING name;
    NTSTATUS status = STATUS_OBJECT_NAME_NOT_FOUND;
    BOOLEAN enabled = FALSE;
    BOOLEAN valid = FALSE;
    if (queryReportVersion(parameters, L"WkNdis51ReportVersion", &enabled))
        return enabled;
#ifdef WK51_ROUTE_9X
    {
        unsigned i;
        for (i = 0; i < sizeof(registryKeyStarts) / sizeof(*registryKeyStarts); ++i) {
            RtlInitUnicodeString(&name, key + registryKeyStarts[i]);
            InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
            status = ZwOpenKey(&kit, KEY_READ, &oa);
            if (!tryOtherPath(status)) break;
        }
    }
#else
    RtlInitUnicodeString(&name, key);
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwOpenKey(&kit, KEY_READ, &oa);
#endif
    if (NT_SUCCESS(status)) {
        valid = queryReportVersion(kit, L"Ndis51ReportVersion", &enabled);
        ZwClose(kit);
    }
#ifndef WK51_ROUTE_9X
    DbgPrint("WKN51: machine report open NTSTATUS=0x%08lx valid=%u value=%u\n",
        (ULONG)status, (unsigned)valid, (unsigned)enabled);
#endif
    return valid && enabled;
}

#ifdef WK51_ROUTE_9X
/* NTKERN's DbgPrint is not captured by the guest's debug console. */
static void routeText(const char *text)
{
    while (*text) WkCcOutByte(0xe9, (UCHAR)*text++);
}

static void routeHex(ULONG value)
{
    static const char digits[] = "0123456789abcdef";
    int bit;
    for (bit = 28; bit >= 0; bit -= 4)
        WkCcOutByte(0xe9, digits[(value >> bit) & 15]);
}

static VOID reportMemoryReserve(const char *phase)
{
    ULONG prefill, checkouts, returns, highWater, fail2000, failLarge, dispatch, retired;
    ULONG largePrefill, largeCheckouts, largeReturns;
    KIRQL old;
    ULONG irqFlags = lockMemoryReserve(&old);

    prefill = reserveStats.Prefill;
    checkouts = reserveStats.Checkouts;
    returns = reserveStats.Returns;
    highWater = reserveStats.HighWater;
    fail2000 = reserveStats.NativeFail2000;
    failLarge = reserveStats.NativeFailLarge;
    dispatch = reserveStats.Dispatch;
    retired = reserveStats.Retired;
    largePrefill = reserveStats.LargePrefill;
    largeCheckouts = reserveStats.LargeCheckouts;
    largeReturns = reserveStats.LargeReturns;
    unlockMemoryReserve(old, irqFlags);

    routeText("WKN51R: reserve ");
    routeText(phase);
    routeText(" prefill="); routeHex(prefill);
    routeText(" checkouts="); routeHex(checkouts);
    routeText(" returns="); routeHex(returns);
    routeText(" high-water="); routeHex(highWater);
    routeText(" native-fail-2000="); routeHex(fail2000);
    routeText(" native-fail-ge-1000="); routeHex(failLarge);
    routeText(" dispatch="); routeHex(dispatch);
    routeText(" retired="); routeHex(retired);
    routeText("\n");
    routeText("WKN51R: reserve-large ");
    routeText(phase);
    routeText(" prefill="); routeHex(largePrefill);
    routeText(" checkouts="); routeHex(largeCheckouts);
    routeText(" returns="); routeHex(largeReturns);
    routeText("\n");
}

static void routeNote(const char *step)
{
    routeText("WKN51R: ");
    routeText(step);
    routeText("\n");
}

static void routeResult(const char *step, ULONG status, ULONG value)
{
    routeText("WKN51R: ");
    routeText(step);
    routeText(" ");
    routeHex(status);
    routeText(" ");
    routeHex(value);
    routeText("\n");
}
#endif

#if !defined(WK51_TEST) || defined(WK51_ROUTE_9X)
#ifdef WK51_ROUTE_9X
static void routeStatus(const char *step, ULONG value)
{
    routeText("WKN51R: ");
    routeText(step);
    routeText(" ");
    routeHex(value);
    routeText("\n");
}

static void routeName(const char *step, const UNICODE_STRING *name)
{
    unsigned i, count;
    routeText("WKN51R: ");
    routeText(step);
    routeText(" ");
    if (name && name->Buffer) {
        count = name->Length / sizeof(WCHAR);
        if (count > 300) count = 300;
        for (i = 0; i < count; ++i) {
            WCHAR c = name->Buffer[i];
            WkCcOutByte(0xe9, (UCHAR)(c >= 32 && c <= 126 ? c : '?'));
        }
    } else {
        routeText("(null)");
    }
    routeText("\n");
}

#endif
/* WkNdis51Image must be a plain filename (no path separators, drive or
 * dot-only component) on both routes, so adoption cannot redirect this
 * privileged load. On NT it names the original image in System32\Drivers,
 * which is opened and read. On 9x it only selects the companion's file name
 * in SYSTEM (or the WkNdis51Companion alias); no file is read: the image
 * bytes are the validated extent inside the loaded companion module. */
static NTSTATUS readImage(PUNICODE_STRING path, PUCHAR *file, PULONG size)
{
    HANDLE service = NULL, parameters = NULL;
    OBJECT_ATTRIBUTES oa; UNICODE_STRING name;
    NTSTATUS status;
    ULONG value[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 512 + sizeof(ULONG) - 1) / sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION v = (PKEY_VALUE_PARTIAL_INFORMATION)value;
    ULONG returned, i, n;
#ifdef WK51_ROUTE_9X
    WCHAR key[80];
    char companion[264];
    UNICODE_STRING canonical;
    if (!netInstance(path, key)) {
        routeStatus("Net key rejected", STATUS_DRIVER_UNABLE_TO_LOAD);
        return STATUS_DRIVER_UNABLE_TO_LOAD;
    }
    RtlInitUnicodeString(&canonical, key);
    routeName("Net key matched", &canonical);
    for (i = 0; i < sizeof(registryKeyStarts) / sizeof(*registryKeyStarts); ++i) {
        RtlInitUnicodeString(&canonical, key + registryKeyStarts[i]);
        InitializeObjectAttributes(&oa, &canonical, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
        status = ZwOpenKey(&service, KEY_READ, &oa);
        routeStatus("Net key open", status);
        if (!tryOtherPath(status)) break;
    }
#else
    HANDLE handle = NULL;
    IO_STATUS_BLOCK io;
    WCHAR filename[300];
    FILE_STANDARD_INFORMATION info;
    static const WCHAR prefix[] = L"\\SystemRoot\\System32\\Drivers\\";
    if (!path || !path->Buffer || !path->Length) return STATUS_DRIVER_UNABLE_TO_LOAD;
    InitializeObjectAttributes(&oa, path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwOpenKey(&service, KEY_READ, &oa);
#endif
    if (!NT_SUCCESS(status)) goto done;
#ifdef WK51_ROUTE_9X
    parameters = service;
    service = NULL;
#else
    RtlInitUnicodeString(&name, L"Parameters");
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, service, NULL);
    status = ZwOpenKey(&parameters, KEY_READ, &oa);
    if (!NT_SUCCESS(status)) goto done;
#endif
    reportVersion = readReportVersion(parameters);
#ifdef WK51_ROUTE_9X
    readDescription(parameters, v, sizeof(value));
#endif
    RtlInitUnicodeString(&name, L"WkNdis51Image");
    status = ZwQueryValueKey(parameters, &name, KeyValuePartialInformation, value, sizeof(value), &returned);
#ifdef WK51_ROUTE_9X
    routeStatus("image value query", status);
#endif
    if (!NT_SUCCESS(status)) goto done;
    status = STATUS_DRIVER_UNABLE_TO_LOAD;
    if (returned > sizeof(value) || returned < FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) || v->Type != REG_SZ ||
        v->DataLength < 4 || v->DataLength > 512 || (v->DataLength & 1) ||
        v->DataLength > returned - FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data)) goto done;
    n = v->DataLength / sizeof(WCHAR);
    if (((PWSTR)v->Data)[n - 1] != 0) goto done;
    for (i = 0; i < n - 1; ++i) {
        WCHAR c = ((PWSTR)v->Data)[i];
        if (!c || c == '\\' || c == '/' || c == ':' || c == '.') {
            /* A dot belongs in a filename extension, but never as a path
             * component. Separators have already been excluded. */
            if (c != '.' || i == 0 || ((PWSTR)v->Data)[i - 1] == '.') goto done;
        }
    }
#ifdef WK51_ROUTE_9X
    RtlInitUnicodeString(&name, (PWSTR)v->Data);
    routeName("image file", &name);
    {
        NTSTATUS aliasStatus;
        for (i = 0; i < n - 1; ++i) {
            WCHAR c = ((PWSTR)v->Data)[i];
            if (c > 127) { status = STATUS_DRIVER_UNABLE_TO_LOAD; goto done; }
            companion[i] = (char)c;
        }
        copy(companion + i, ".W51.SYS", sizeof(".W51.SYS"));
        RtlInitUnicodeString(&name, L"WkNdis51Companion");
        aliasStatus = ZwQueryValueKey(parameters, &name, KeyValuePartialInformation,
            value, sizeof(value), &returned);
        routeStatus("companion alias query", aliasStatus);
        if (!selectCompanionAlias(aliasStatus, v, returned, sizeof(value), companion)) {
            status = STATUS_DRIVER_UNABLE_TO_LOAD;
            goto done;
        }
        routeNote("image file call");
        routeNote("companion open call");
        nativeLease = WkN51NativeProbe(WK51_NATIVE_OPEN, NULL, companion);
        routeStatus("companion bind", nativeLease ? STATUS_SUCCESS : status);
        /* The E9 markers "image file open", "image size" and "image read"
         * keep the texts of the former file read because the guest rig
         * matches them. No file is opened or read on this route: they now
         * mark the companion lease, the validated extent's byte count and
         * the extent being handed to the binder, and the last two come only
         * after companionImage has validated the extent. */
        routeStatus("image file open", nativeLease ? STATUS_SUCCESS : status);
        if (!nativeLease) goto done;
        if (!companionImage(nativeLease, file, size)) {
            routeStatus("companion extent refused", status);
            goto done;
        }
        status = STATUS_SUCCESS;
        routeResult("image size", status, *size);
        routeNote("image read call");
        routeStatus("image read", status);
    }
#else
    i = sizeof(prefix) / sizeof(WCHAR) - 1;
    copy(filename, prefix, i * sizeof(WCHAR)); copy(filename + i, v->Data, v->DataLength);
    RtlInitUnicodeString(&name, filename);
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwCreateFile(&handle, GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
    if (!NT_SUCCESS(status)) goto done;
    status = ZwQueryInformationFile(handle, &io, &info, sizeof(info), FileStandardInformation);
    if (!NT_SUCCESS(status)) goto done;
    status = STATUS_DRIVER_UNABLE_TO_LOAD;
    if (info.EndOfFile.HighPart || !info.EndOfFile.LowPart) goto done;
    *size = info.EndOfFile.LowPart;
    *file = ExAllocatePoolWithTag(NonPagedPool, *size, WK51_TAG);
    if (!*file) { status = STATUS_INSUFFICIENT_RESOURCES; goto done; }
    status = ZwReadFile(handle, NULL, NULL, NULL, &io, *file, *size, NULL, NULL);
    if (NT_SUCCESS(status) && io.Information != *size) status = STATUS_DRIVER_UNABLE_TO_LOAD;
#endif
done:
#ifdef WK51_ROUTE_9X
    routeStatus("image read return", status);
#endif
    if (!NT_SUCCESS(status)) DbgPrint("WKN51: file/registry failure NTSTATUS=0x%08lx\n", status);
#ifndef WK51_ROUTE_9X
    if (handle) ZwClose(handle);
#endif
    if (parameters) ZwClose(parameters);
    if (service) ZwClose(service);
    return status;
}
NTSTATUS DriverEntry(PDRIVER_OBJECT d, PUNICODE_STRING path)
{
    PUCHAR file = NULL; ULONG size = 0, bytes; NTSTATUS status;
    WKPB_RESULT result;
    WKPB_RESOLVER resolvers[WK51_RESOLVER_CAP]; unsigned count = 0;
#ifdef WK51_ROUTE_9X
    routeName("DriverEntry registry path", path);
#endif
    Wk51Start(d);
    status = readImage(path, &file, &size);
    zero(&result, sizeof(result));
    if (!NT_SUCCESS(status)) goto failed;
    bytes = WkPbImageSize(file, size);
    if (!bytes) goto failed;
#ifdef WK51_ROUTE_9X
    /* Optional Me cells stay bound until the companion lease closes. */
    nativeInitializeString = (WK51_INIT_STRING)nativeAddress(NULL, "ndis.sys", "NdisInitializeString", 0);
#ifdef WK51_MDL_TRANSLATION
    nativeCopySendInfo = (WK51_COPY_SEND_INFO)nativeAddress(NULL, "ndis.sys", "NdisIMCopySendPerPacketInfo", 0);
#endif
#endif
#ifdef WK51_MDL_TRANSLATION
    if (!selectMdlMode(file, size)) {
        routeStatus("buffer ABI refused", STATUS_DRIVER_UNABLE_TO_LOAD);
        goto failed;
    }
#endif
    image = ExAllocatePoolWithTag(NonPagedPool, bytes, WK51_TAG);
    if (!image) goto failed;
    count = Wk51Resolvers(resolvers);
    if (WkPbBind(file, size, image, bytes, (ULONG)(ULONG_PTR)image, resolvers, count, &result) != WKPB_OK) goto failed;
    if (!validEntry(result.EntryRva, bytes)) goto failed;
#ifndef WK51_ROUTE_9X
    ExFreePool(file); file = NULL;
#endif
    initialPnp = d->MajorFunction[IRP_MJ_PNP];
#ifdef WK51_ROUTE_9X
    routeStatus("image entry call RVA", result.EntryRva);
#endif
#ifdef WK51_TEST
    status = Wk51TestImageEntry(image + result.EntryRva, d, path);
#else
    status = ((NTSTATUS (WK51_API *)(PDRIVER_OBJECT, PUNICODE_STRING))(image + result.EntryRva))(d, path);
#endif
#ifdef WK51_ROUTE_9X
    routeStatus("image entry return", status);
#endif
    if (!NT_SUCCESS(status)) {
#ifdef WK51_MDL_TRANSLATION
        if (translateMdls && !adapters) {
            releaseReceivePackets();
            Wk51MdlRundown(&mdlRegistry);
            translateMdls = FALSE;
        }
#endif
#ifdef WK51_ROUTE_9X
        miniportUnload = NULL;
        closeMemoryReserve(NULL);
        closeNativeLease();
#endif
        ExFreePool(image); image = NULL; return status;
    }
    Wk51WrapDriver(d);
#ifndef WK51_TEST
    registerPower();
#endif
    return status;
failed:
#ifdef WK51_ROUTE_9X
    routeStatus("load refused, binder status", result.Status);
    if (result.Status == WKPB_UNRESOLVED) {
        routeText("WKN51R: unresolved ");
        routeText(result.Module);
        routeText("!");
        routeText(result.Name);
        routeText("\n");
        if (!result.Name[0]) routeStatus("unresolved ordinal", result.Ordinal);
    }
#endif
    DbgPrint("WKN51: load refused module=%s name=%s ordinal=%u status=%d\n", result.Module, result.Name, result.Ordinal, result.Status);
#ifdef WK51_ROUTE_9X
    closeNativeLease();
#else
    if (file) ExFreePool(file);
#endif
    if (image) { ExFreePool(image); image = NULL; }
#ifdef WK51_MDL_TRANSLATION
    translateMdls = FALSE;
#endif
    return STATUS_DRIVER_UNABLE_TO_LOAD;
}
#endif
#endif /* !WK51_9X */
