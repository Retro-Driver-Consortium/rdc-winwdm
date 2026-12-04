/* Native NDIS supplements and the Windows 2000 loader stub.
 * Design record 0044, sections 3.2 to 3.5.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <limits.h>
#include "wkn51.h"

#if defined(WK51_9X) || defined(WK51_ROUTE_9X)
#include "../kernel/wkw120vxd.h"
#endif
#if defined(WK51_ROUTE_9X) && !defined(WK51_TEST)
#include "../kernel/wkcc.h"
#endif
#ifdef WK51_ROUTE_9X
#include "../include/wkn51path.h"
#endif
#ifdef WK51_9X
#define WK51_LIBRARY
#else
#define WK51_LIBRARY static
#endif

static KSPIN_LOCK lock;
static VOID copy(PVOID d, const VOID *s, unsigned long n)
{ PUCHAR q = d; const UCHAR *p = s; while (n--) *q++ = *p++; }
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

#ifndef WK51_9X
#define WK51_TAG 0x31356b57UL
/* One service loads one miniport image. All its adapters share the
 * registered characteristics, but never an adapter's lifetime or state. */
static WK51_CHARS chars;
static PDRIVER_DISPATCH systemPnp, initialPnp;
static VOID (*systemUnload)(PDRIVER_OBJECT);
static PUCHAR image;
static PVOID miniportDpc;
static BOOLEAN reportVersion;
static unsigned powerProfile;
static BOOLEAN profileQueued;
static WORK_QUEUE_ITEM profileWork;
static KEVENT profileIdle;
#if defined(WK51_ROUTE_9X) && !defined(WK51_TEST)
static WK51_POWER_LISTENER powerListener;
#elif !defined(WK51_TEST)
static PVOID powerRegistration;
#endif
#ifdef WK51_ROUTE_9X
static PVOID nativeLease;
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

typedef struct WK51_ADAPTER {
    struct WK51_ADAPTER *Next;
    PVOID Handle, Context;
    PDEVICE_OBJECT Device;
    ULONG Attributes;
    unsigned State, Calls, Refs;
    BOOLEAN Shutdown, Orderly;
    unsigned Profile;
    KEVENT Idle;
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
} WK51_SEND;
static WK51_SEND *routedSends;
enum { PREPARED, QUEUED, DISPATCHING, MINIPORT_PENDING, COMPLETED };
enum { INITIALIZING, LIVE, REMOVING, HALTING };

static VOID zero(PVOID p, unsigned long n)
{ PUCHAR q = p; while (n--) *q++ = 0; }
static WK51_ADAPTER *find(PVOID key, int byHandle)
{
    WK51_ADAPTER *a;
    for (a = adapters; a; a = a->Next)
        if ((byHandle == 2 ? (PVOID)a : byHandle ? a->Handle : a->Context) == key) return a;
    return NULL;
}
/* A reference protects even a refused send while its completion uses the
 * handle. Calls count only actual entries into the miniport. */
static WK51_ADAPTER *take(PVOID key, int byHandle, int always, int *admitted)
{
    WK51_ADAPTER *a;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    a = find(key, byHandle); *admitted = 0;
    if (a) {
        ++a->Refs;
        if (always || a->State == LIVE || a->State == INITIALIZING) {
            ++a->Calls; *admitted = 1;
        }
        KeClearEvent(&a->Idle);
    } else a = NULL;
    KeReleaseSpinLock(&lock, old);
    return a;
}
static VOID drop(WK51_ADAPTER *a, int admitted)
{
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    if (admitted) --a->Calls;
    --a->Refs;
    KeSetEvent(&a->Idle, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&lock, old);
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
        ++a->Refs;
        ++a->Calls;
        KeClearEvent(&a->Idle);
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
static VOID discard(WK51_ADAPTER *a)
{
    WK51_ADAPTER **p;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    for (p = &adapters; *p != a; p = &(*p)->Next) { }
    *p = a->Next;
    KeReleaseSpinLock(&lock, old);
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
    if (s && !s->Released) s->Released = TRUE;
    else s = NULL;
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
static VOID retireSends(PVOID handle, BOOLEAN surprise)
{
    WK51_SEND **link, *s, *freeList = NULL;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
    for (link = &routedSends; (s = *link) != NULL; ) {
        if (!handle || s->Adapter == handle) {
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
    return NULL;
}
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
    BOOLEAN put = FALSE;
    KIRQL old;
    KeAcquireSpinLock(&lock, &old);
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
    }
    KeReleaseSpinLock(&lock, old);
#ifdef WK51_ROUTE_9X
    {
        static ULONG traces;
        traceSend(&traces, "send complete", status);
    }
#endif
    NdisMSendComplete(handle, packet, status);
    if (put) putSend(s);
}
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
    if (a) { a->Context = c; a->Attributes = flags; }
    KeReleaseSpinLock(&lock, old);
}
VOID WK51_API Wk51Attributes(PVOID h, PVOID c, unsigned seconds, ULONG flags, int type)
{
    noteAttributes(h, c, flags);
    NdisMSetAttributesEx(h, c, seconds, flags, type);
}
VOID WK51_API Wk51AttributesLegacy(PVOID h, PVOID c, BOOLEAN busMaster, int type)
{
    noteAttributes(h, c, busMaster ? 0x08UL : 0);
    NdisMSetAttributes(h, c, busMaster, type);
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
    a = ExAllocatePoolWithTag(NonPagedPool, sizeof(*a), WK51_TAG);
    if (!a) return WK51_RESOURCES;
    zero(a, sizeof(*a)); a->Handle = h; a->Calls = a->Refs = 1;
    KeInitializeEvent(&a->Idle, NotificationEvent, TRUE);
    NdisMGetDeviceProperty(h, NULL, &a->Device, NULL, NULL, NULL);
    KeAcquireSpinLock(&lock, &old); a->Next = adapters; adapters = a;
    KeReleaseSpinLock(&lock, old);
    status = chars.InitializeHandler(error, selected, media, count, h, config);
    if (status != WK51_OK) {
        KeAcquireSpinLock(&lock, &old); a->State = HALTING; KeReleaseSpinLock(&lock, old);
        drop(a, 1); waitIdle(a, 0);
        if (a->Shutdown) NdisMDeregisterAdapterShutdownHandler(h);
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
    if (a->State == INITIALIZING) a->State = LIVE;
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
    if (a) a->State = HALTING;
    KeReleaseSpinLock(&lock, old);
    if (a) waitIdle(a, 0);
#ifdef WK51_ROUTE_9X
    if (notify) tellSurprise(a);
#endif
    chars.HaltHandler(c);
    if (!a) return;
    retireSends(a->Handle, FALSE);
    if (a->Shutdown) NdisMDeregisterAdapterShutdownHandler(a->Handle);
    discard(a);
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
                a = p; a->State = REMOVING; ++a->Refs; break;
            }
        KeReleaseSpinLock(&lock, old);
        if (a) {
            waitIdle(a, 1);
            if (a->Attributes & WK51_SURPRISE_OK) tellSurprise(a);
            retireSends(a->Handle, TRUE);
            drop(a, 0);
        }
    }
    return systemPnp(device, irp);
}
static VOID unload(PDRIVER_OBJECT d)
{
#ifndef WK51_TEST
    unregisterPower();
#endif
    if (systemUnload) systemUnload(d);
    retireSends(NULL, FALSE);
#ifdef WK51_ROUTE_9X
    WkN51NativeProbe(WK51_NATIVE_CLOSE, nativeLease, NULL);
    nativeLease = NULL;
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
    KeInitializeSpinLock(&lock); systemPnp = NULL; systemUnload = NULL; image = NULL; miniportDpc = NULL;
    reportVersion = FALSE;
    powerProfile = 1;
    profileQueued = FALSE;
    KeInitializeEvent(&profileIdle, NotificationEvent, TRUE);
    ExInitializeWorkItem(&profileWork, deliverProfiles, NULL);
}

/* DIRQL callbacks are bounded by the miniport's interrupt deregistration. */
static VOID WK51_API disable(PVOID c) { chars.DisableInterruptHandler(c); }
static VOID WK51_API enable(PVOID c) { chars.EnableInterruptHandler(c); }
static VOID WK51_API interrupt(PVOID c)
{ int ok; WK51_ADAPTER *a = take(c, 0, 1, &ok); if (a) { chars.HandleInterruptHandler(c); drop(a, ok); } }
static BOOLEAN WK51_API hang(PVOID c)
{ int ok; BOOLEAN r = FALSE; WK51_ADAPTER *a = take(c, 0, 0, &ok); if (a) { if (ok) r = chars.CheckForHangHandler(c); drop(a, ok); } return r; }
static VOID WK51_API isr(PBOOLEAN recognized, PBOOLEAN queue, PVOID c)
{ chars.ISRHandler(recognized, queue, c); }
static ULONG WK51_API reset(PBOOLEAN addressing, PVOID c)
{ int ok; ULONG r = WK51_FAILURE; WK51_ADAPTER *a = take(c, 0, 0, &ok); if (a) { if (ok) r = chars.ResetHandler(addressing, c); drop(a, ok); } return r; }
static ULONG WK51_API reconfigure(PULONG error, PVOID c, PVOID config)
{ int ok; ULONG r = WK51_FAILURE; WK51_ADAPTER *a = take(c, 0, 0, &ok); if (a) { if (ok) r = chars.ReconfigureHandler(error, c, config); drop(a, ok); } return r; }
#define REQUEST(name, field) \
static ULONG WK51_API name(PVOID c, ULONG oid, PVOID b, unsigned n, unsigned *done, unsigned *needed) { \
    int ok; ULONG r = WK51_FAILURE; WK51_ADAPTER *a = take(c, 0, 0, &ok); \
    if (a) { if (ok) r = chars.field(c, oid, b, n, done, needed); drop(a, ok); } return r; }
REQUEST(query, QueryInformationHandler)
REQUEST(set, SetInformationHandler)
static ULONG WK51_API send(PVOID c, WKN_PACKET *packet, unsigned flags)
{
    int ok; ULONG r = WK51_FAILURE; WK51_ADAPTER *a = take(c, 0, 0, &ok);
    if (a) {
        if (ok) {
            WK51_SEND *s;
            BOOLEAN refused;
            r = WK51_OK;
            s = beginSend(a, packet, &r);
            refused = !s && r == WK51_FAILURE;
            if (s) r = endSend(a, s, chars.SendHandler(c, &s->Miniport.Packet, flags), FALSE);
            else if (r == WK51_OK) r = chars.SendHandler(c, packet, flags);
            if ((r == WK51_ABORTED || refused) && (a->Attributes & WK51_DESERIALIZE)) {
                NdisMSendComplete(a->Handle, packet, r);
                r = WK51_PENDING;
            }
        }
        else if (a->Attributes & WK51_DESERIALIZE) { NdisMSendComplete(a->Handle, packet, WK51_FAILURE); r = WK51_PENDING; }
        drop(a, ok);
    }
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
    WK51_SEND **entries = NULL;
    if (a && ok) {
        WK51_SEND *s;
        KIRQL old;
        BOOLEAN routed = FALSE;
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
    }
    if (entries) {
        WKN_PACKET **translated = (WKN_PACKET **)(entries + n);
        for (i = 0; i < n; ++i) {
            ULONG status = WK51_OK;
            WK51_SEND *s = beginSend(a, packets[i], &status);
            if (status != WK51_OK) {
                if (deserialized) NdisMSendComplete(a->Handle, packets[i], status);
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
        ULONG status = a && ok ? WK51_RESOURCES : WK51_FAILURE;
        WK51_SEND *s = NULL;
        BOOLEAN put = FALSE;
        if ((a && ok) || deserialized) {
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
        if (deserialized) NdisMSendComplete(a->Handle, packets[i], status);
        else packetStatus(packets[i], status);
        if (put) putSend(s);
    }
    if (a) drop(a, ok);
}

static VOID WK51_API returns(PVOID c, WKN_PACKET *packet)
{ int ok; WK51_ADAPTER *a = take(c, 0, 1, &ok); if (a) { chars.ReturnPacketHandler(c, packet); drop(a, ok); } }
static ULONG WK51_API transfer(WKN_PACKET *packet, unsigned *done, PVOID c, PVOID receive, unsigned offset, unsigned n)
{ int ok; ULONG r = WK51_FAILURE; WK51_ADAPTER *a = take(c, 0, 1, &ok); if (a) { r = chars.TransferDataHandler(packet, done, c, receive, offset, n); drop(a, ok); } return r; }
static VOID WK51_API allocated(PVOID c, PVOID va, PHYSICAL_ADDRESS *pa, ULONG n, PVOID context)
{ int ok; WK51_ADAPTER *a = take(c, 0, 1, &ok); if (a) { if (ok) chars.AllocateCompleteHandler(c, va, pa, n, context); drop(a, ok); } }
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
    return status;
}
VOID WK51_API Wk51InitializeTimer(WKN_MINIPORT_TIMER *t, PVOID h, PVOID f, PVOID c)
{
    KIRQL old;
    NdisMInitializeTimer(t, h, f, c);
    KeAcquireSpinLock(&lock, &old); miniportDpc = t->Dpc.DeferredRoutine; KeReleaseSpinLock(&lock, old);
}
VOID WK51_API Wk51SetTimerEx(WKN_NDIS_TIMER *t, unsigned ms, PVOID c)
{
    PVOID routine; KIRQL old;
    KeAcquireSpinLock(&lock, &old); routine = miniportDpc; KeReleaseSpinLock(&lock, old);
    if (routine && t->Dpc.DeferredRoutine == routine) {
        WKN_MINIPORT_TIMER *m = (WKN_MINIPORT_TIMER *)t;
        m->MiniportTimerContext = c;
    } else t->Dpc.DeferredContext = c;
    /* NdisMSetTimer is a macro over NdisSetTimer in the Me and XP DDKs.
     * Second Edition exports only NdisSetTimer. */
    NdisSetTimer(t, ms);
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
#if !defined(WK51_9X) && !defined(WK51_ROUTE_9X)
static PVOID WK51_API packetPool(WKN_PACKET *p) { return p->Private.Pool; }
#endif
WK51_LIBRARY ULONG WK51_API alignment(VOID) { return 64; }
/* The Me and Windows 2000 DDKs define the predecessor NdisGetCacheFillSize
 * as HalGetDmaAlignmentRequirement, which is 1 on these x86 hosts. */
WK51_LIBRARY ULONG WK51_API dmaAlignment(PVOID adapter)
{
    (void)adapter;
    return HalGetDmaAlignmentRequirement();
}
#ifndef WK51_9X
static BOOLEAN reportEnabled(ULONG available, ULONG type, ULONG length, ULONG value)
{
    return (BOOLEAN)(available >= 4 && type == REG_DWORD && length == 4 && value == 1);
}

#endif
WK51_LIBRARY ULONG WK51_API version(VOID)
{
#ifndef WK51_9X
    if (reportVersion) return 0x00050001;
#endif
    return 0x00050000;
}
static unsigned bufferLength(PMDL buffer)
{
#if defined(WK51_9X) || defined(WK51_ROUTE_9X)
    PVOID unused;
    unsigned length;

    /* NdisQueryBuffer writes both outputs on 9x (98 DDK NDIS.H). */
    NdisQueryBuffer(buffer, &unused, &length);
    return length;
#else
    /* The 2000 DDK NDIS.H size-only query reads the MDL without mapping. */
    return MmGetMdlByteCount(buffer);
#endif
}

static VOID queryBuffer(PMDL buffer, PVOID *address, unsigned *length, unsigned priority)
{
#if (defined(WK51_9X) || defined(WK51_ROUTE_9X)) && !defined(WK51_QUERY_SAFE)
    (void)priority;
    NdisQueryBuffer(buffer, address, length);
#else
    NdisQueryBufferSafe(buffer, address, length, priority);
    if (!*address) *length = bufferLength(buffer);
#endif
}

WK51_LIBRARY VOID WK51_API firstBuffer(WKN_PACKET *p, PMDL *first, PVOID *va, unsigned *length, unsigned *total, unsigned priority)
{
    PMDL b;
    *first = p->Private.Head; *va = NULL; *length = *total = 0;
    if (!*first) return;
    queryBuffer(*first, va, length, priority);
    *total = *length;
    for (b = Wk51NextBuffer(*first); b; b = Wk51NextBuffer(b)) {
        unsigned span = bufferLength(b);
        if (span > UINT_MAX - *total) {
            *total = UINT_MAX;
            break;
        }
        *total += span;
    }
}
WK51_LIBRARY VOID WK51_API copyPackets(WKN_PACKET *d, unsigned doff, unsigned bytes, WKN_PACKET *s, unsigned soff, unsigned *done, unsigned priority)
{
    PMDL dm = d->Private.Head, sm = s->Private.Head;

    *done = 0;
    while (dm && sm && bytes) {
        PVOID dv, sv;
        unsigned dl, sl, n;

        queryBuffer(dm, &dv, &dl, priority);
        if (doff >= dl) {
            doff -= dl;
            dm = Wk51NextBuffer(dm);
            continue;
        }
        queryBuffer(sm, &sv, &sl, priority);
        if (soff >= sl) {
            soff -= sl;
            sm = Wk51NextBuffer(sm);
            continue;
        }
        if (!dv || !sv) break;
        n = dl - doff;
        if (n > sl - soff) n = sl - soff;
        if (n > bytes) n = bytes;
        copy((PUCHAR)dv + doff, (PUCHAR)sv + soff, n);
        *done += n; bytes -= n; doff += n; soff += n;
        if (doff == dl) { dm = Wk51NextBuffer(dm); doff = 0; }
        if (soff == sl) { sm = Wk51NextBuffer(sm); soff = 0; }
    }
}
#ifdef WK51_9X
static const WKW120_REGISTERED *published;
static unsigned long publishedCount;
typedef PVOID (__cdecl *WK51_NATIVE_LOOKUP)(unsigned, PVOID, const char *);
static WK51_NATIVE_LOOKUP nativeLookup;
static WK51_POWER_LISTENER *powerListeners;
static unsigned currentAc = 1;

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

PVOID WK51_API resolveNative(unsigned operation, PVOID lease, const char *name)
{
    WK51_POWER_LISTENER *listener = lease, **link;
    KIRQL old;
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
static PVOID nativeAddress(PVOID, const char *, const char *, unsigned);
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
        if (equal(published[i].Name, ascii, 0)) return published[i].Address;
    return NULL;
#else
    {
        PVOID p = tableAddress(Wk51Overrides, Wk51OverrideCount, ascii);
        if (!p) p = tableAddress(Wk51Supplement, Wk51SupplementCount, ascii);
#ifdef WK51_ROUTE_9X
        if (!p) p = nativeAddress(NULL, "ndis.sys", ascii, 0);
#else
        if (!p) p = tableAddress(Wk51SystemNdis, Wk51SystemNdisCount, ascii);
#endif
        return p;
    }
#endif
}

#ifndef WK51_9X
#define E(n, f) { n, (PVOID)f }
const WKPB_ENTRY Wk51Overrides[] = {
    E("NdisMRegisterMiniport", Wk51Register), E("NdisMSetAttributes", Wk51AttributesLegacy), E("NdisMSetAttributesEx", Wk51Attributes),
    E("NdisMRegisterAdapterShutdownHandler", Wk51RegisterShutdown),
    E("NdisMDeregisterAdapterShutdownHandler", Wk51DeregisterShutdown),
    E("NdisMInitializeTimer", Wk51InitializeTimer), E("NdisGetVersion", version),
    E("NdisGetRoutineAddress", routineAddress),
    E("NdisSend", routeSend), E("NdisMSendComplete", routeSendComplete)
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
#ifndef WK51_ROUTE_9X
    E("NdisGetPoolFromPacket", packetPool),
#endif
    E("NdisSetTimerEx", Wk51SetTimerEx),
    E("NdisGetSharedDataAlignment", alignment), E("NdisMGetDmaAlignment", dmaAlignment),
    E("WkN51PrepareSend", prepareSend), E("WkN51ReleaseSend", releaseSendPacket)
};
const unsigned long Wk51SupplementCount = sizeof(Wk51Supplement) / sizeof(Wk51Supplement[0]);

static PVOID nativeAddress(PVOID context, const char *module, const char *name, unsigned ordinal)
{
#ifdef WK51_ROUTE_9X
    char symbol[256], digits[5];
    unsigned i = 0, n = 0;
    (void)context;
    if (!nativeLease) return NULL;
    /* NDIS ordinal lookups would bypass the name-based routing rules. */
    if (equal(module, "ndis.sys", 1) &&
        (!name || equal(name, "NdisGetPoolFromPacket", 0))) return NULL;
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
    return MmGetSystemRoutineAddress(&u);
#endif
}
unsigned Wk51Resolvers(WKPB_RESOLVER *resolvers)
{
    unsigned count = 0;
    zero(resolvers, WK51_RESOLVER_CAP * sizeof(*resolvers));
    resolvers[count].Module = "ndis.sys"; resolvers[count].Table = Wk51Overrides; resolvers[count++].Count = Wk51OverrideCount;
#ifndef WK51_ROUTE_9X
    resolvers[count].Module = "ndis.sys"; resolvers[count].Table = Wk51SystemNdis; resolvers[count++].Count = Wk51SystemNdisCount;
#ifdef WK51_USBD
    resolvers[count].Module = "usbd.sys"; resolvers[count].Table = Wk51SystemUsbd; resolvers[count++].Count = Wk51SystemUsbdCount;
#endif
#ifdef WK51_WDF
    resolvers[count].Module = "wdfldr.sys"; resolvers[count].Table = Wk51SystemWdf; resolvers[count++].Count = Wk51SystemWdfCount;
#endif
#endif
    resolvers[count++].Callback = nativeAddress;
    resolvers[count].Module = "ndis.sys"; resolvers[count].Table = Wk51Supplement; resolvers[count++].Count = Wk51SupplementCount;
    return count;
}
static int validEntry(ULONG rva, ULONG bytes) { return rva != 0 && rva < bytes; }
#ifdef WK51_ROUTE_9X
static int dosSystemPath(PWSTR out, unsigned capacity, const char *dir, const WCHAR *leaf, unsigned n)
{
    static const char dos[] = "\\DosDevices\\", system[] = "SYSTEM\\";
    unsigned i = 0, j;
    if (!dir || !*dir || capacity <= sizeof(dos) + sizeof(system) ||
        n >= capacity - sizeof(dos) - sizeof(system)) return 0;
    for (j = 0; dos[j]; ++j) out[i++] = (WCHAR)dos[j];
    while (*dir && i + n + sizeof(system) < capacity)
        out[i++] = (WCHAR)(unsigned char)*dir++;
    if (*dir) return 0;
    if (out[i - 1] != '\\') out[i++] = '\\';
    for (j = 0; system[j]; ++j) out[i++] = (WCHAR)system[j];
    copy(out + i, leaf, n * sizeof(WCHAR));
    return 1;
}
static int netInstance(PUNICODE_STRING path, PWSTR canonical)
{
    static const char netClass[] = "\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Class\\Net\\";
    unsigned i, j, start, chars, root = sizeof(netClass) - 1;
    if (!path || !path->Buffer || path->Length % sizeof(WCHAR)) return 0;
    chars = path->Length / sizeof(WCHAR);
    if (chars > root + 4 || chars < root + 4 - 18) return 0;
    start = root + 4 - chars;
    if (start != 0 && start != 1 && start != 17 && start != 18) return 0;
    for (i = 0; i < root - start; ++i) {
        WCHAR a = path->Buffer[i], b = netClass[start + i];
        if (a >= L'A' && a <= L'Z') a += L'a' - L'A';
        if (b >= L'A' && b <= L'Z') b += L'a' - L'A';
        if (a != b) return 0;
    }
    for (; i < chars; ++i)
        if (path->Buffer[i] < L'0' || path->Buffer[i] > L'9') return 0;
    for (j = 0; j < root; ++j) canonical[j] = netClass[j];
    for (; j < root + 4; ++j) canonical[j] = path->Buffer[j - start];
    canonical[j] = 0;
    return 1;
}

static int companionAlias(const WCHAR *value, unsigned n, char *name)
{
    unsigned i;
    char leaf[13];
    if (n < 6 || n > sizeof(leaf) || value[n - 1]) return 0;
    for (i = 0; i < n - 1; ++i) {
        if (value[i] > 127) return 0;
        leaf[i] = (char)value[i];
    }
    if (!WkN51DosCompanion(leaf, n - 1)) return 0;
    leaf[n - 1] = 0;
    copy(name, leaf, n);
    return 1;
}

static int selectCompanionAlias(NTSTATUS status, const KEY_VALUE_PARTIAL_INFORMATION *value,
                                ULONG returned, ULONG capacity, char *name)
{
    ULONG header = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) return 1;
    return NT_SUCCESS(status) && returned <= capacity && returned >= header &&
        value->Type == REG_SZ && !(value->DataLength % sizeof(WCHAR)) &&
        value->DataLength <= returned - header &&
        companionAlias((const WCHAR *)value->Data, value->DataLength / sizeof(WCHAR), name);
}
#endif
#ifndef WK51_TEST
#ifdef WK51_ROUTE_9X
/* NTKERN's DbgPrint is not captured by the guest's debug console. */
static void routeText(const char *text)
{
    while (*text) WkCcOutByte(0xe9, (UCHAR)*text++);
}

static void routeStatus(const char *step, ULONG value)
{
    static const char digits[] = "0123456789abcdef";
    int bit;
    routeText("WKN51R: ");
    routeText(step);
    routeText(" ");
    for (bit = 28; bit >= 0; bit -= 4)
        WkCcOutByte(0xe9, digits[(value >> bit) & 15]);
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

static BOOLEAN tryOtherPath(NTSTATUS status)
{
    return (BOOLEAN)(status == STATUS_OBJECT_NAME_NOT_FOUND || status == STATUS_OBJECT_PATH_NOT_FOUND ||
        status == STATUS_OBJECT_PATH_SYNTAX_BAD || status == STATUS_INVALID_PARAMETER);
}
#endif
/* Only a filename is accepted: adoption cannot redirect this privileged
 * load outside the documented system drivers folder. */
static NTSTATUS readImage(PUNICODE_STRING path, PUCHAR *file, PULONG size)
{
    HANDLE service = NULL, parameters = NULL, handle = NULL;
    OBJECT_ATTRIBUTES oa; IO_STATUS_BLOCK io; UNICODE_STRING name;
    NTSTATUS status;
    ULONG value[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + 512 + sizeof(ULONG) - 1) / sizeof(ULONG)];
    PKEY_VALUE_PARTIAL_INFORMATION v = (PKEY_VALUE_PARTIAL_INFORMATION)value;
    ULONG returned, i, n;
    WCHAR filename[300];
    FILE_STANDARD_INFORMATION info;
#ifdef WK51_ROUTE_9X
    static const WCHAR prefix[] = L"\\SystemRoot\\System\\";
    static const unsigned keyStarts[] = { 0, 17, 18 }; /* machine, \System, System */
    WCHAR key[80];
    char companion[264];
    UNICODE_STRING canonical;
    if (!netInstance(path, key)) {
        routeStatus("Net key rejected", STATUS_DRIVER_UNABLE_TO_LOAD);
        return STATUS_DRIVER_UNABLE_TO_LOAD;
    }
    RtlInitUnicodeString(&canonical, key);
    routeName("Net key matched", &canonical);
    for (i = 0; i < sizeof(keyStarts) / sizeof(*keyStarts); ++i) {
        RtlInitUnicodeString(&canonical, key + keyStarts[i]);
        InitializeObjectAttributes(&oa, &canonical, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
        status = ZwOpenKey(&service, KEY_READ, &oa);
        routeStatus("Net key open", status);
        if (!tryOtherPath(status)) break;
    }
#else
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
    RtlInitUnicodeString(&name, L"WkNdis51ReportVersion");
    status = ZwQueryValueKey(parameters, &name, KeyValuePartialInformation, value, sizeof(value), &returned);
    if (NT_SUCCESS(status) && returned <= sizeof(value) &&
        returned >= FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG)) {
        reportVersion = reportEnabled(returned - FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data),
            v->Type, v->DataLength, *(PULONG)v->Data);
    }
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
    i = sizeof(prefix) / sizeof(WCHAR) - 1;
    copy(filename, prefix, i * sizeof(WCHAR)); copy(filename + i, v->Data, v->DataLength);
    RtlInitUnicodeString(&name, filename);
#ifdef WK51_ROUTE_9X
    routeName("image file", &name);
#endif
    InitializeObjectAttributes(&oa, &name, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwCreateFile(&handle, GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL,
        FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
#ifdef WK51_ROUTE_9X
    routeStatus("image file open", status);
    if (tryOtherPath(status)) {
        const char *dir = WkN51NativeProbe(WK51_NATIVE_DIRECTORY, NULL, NULL);
        if (!dosSystemPath(filename, sizeof(filename) / sizeof(*filename), dir, (PWSTR)v->Data, n))
            goto done;
        RtlInitUnicodeString(&name, filename);
        routeName("DOS image file", &name);
        status = ZwCreateFile(&handle, GENERIC_READ | SYNCHRONIZE, &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL,
            FILE_SHARE_READ, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE, NULL, 0);
        routeStatus("DOS image file open", status);
    }
#endif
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
#ifdef WK51_ROUTE_9X
    if (NT_SUCCESS(status)) {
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
        nativeLease = WkN51NativeProbe(WK51_NATIVE_OPEN, NULL, companion);
        if (!nativeLease) status = STATUS_DRIVER_UNABLE_TO_LOAD;
        routeStatus("companion bind", status);
    }
#endif
done:
#ifdef WK51_ROUTE_9X
    routeStatus("image read return", status);
#endif
    if (!NT_SUCCESS(status)) DbgPrint("WKN51: file/registry failure NTSTATUS=0x%08lx\n", status);
    if (handle) ZwClose(handle);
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
    image = ExAllocatePoolWithTag(NonPagedPool, bytes, WK51_TAG);
    if (!image) goto failed;
    count = Wk51Resolvers(resolvers);
    if (WkPbBind(file, size, image, bytes, (ULONG)image, resolvers, count, &result) != WKPB_OK) goto failed;
    if (!validEntry(result.EntryRva, bytes)) goto failed;
    ExFreePool(file); file = NULL;
    initialPnp = d->MajorFunction[IRP_MJ_PNP];
#ifdef WK51_ROUTE_9X
    routeStatus("image entry call RVA", result.EntryRva);
#endif
    status = ((NTSTATUS (WK51_API *)(PDRIVER_OBJECT, PUNICODE_STRING))(image + result.EntryRva))(d, path);
#ifdef WK51_ROUTE_9X
    routeStatus("image entry return", status);
#endif
    if (!NT_SUCCESS(status)) {
#ifdef WK51_ROUTE_9X
        WkN51NativeProbe(WK51_NATIVE_CLOSE, nativeLease, NULL);
        nativeLease = NULL;
#endif
        ExFreePool(image); image = NULL; return status;
    }
    Wk51WrapDriver(d);
    registerPower();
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
    if (file) ExFreePool(file);
#ifdef WK51_ROUTE_9X
    WkN51NativeProbe(WK51_NATIVE_CLOSE, nativeLease, NULL);
    nativeLease = NULL;
#endif
    if (image) { ExFreePool(image); image = NULL; }
    return STATUS_DRIVER_UNABLE_TO_LOAD;
}
#endif
#endif /* !WK51_9X */
