/* WKNWPAP.SYS, the supplicant's door on Windows 2000 (design record 0036,
 * sections 3.2 and 3.3, "On Windows 98, ME and 2000, a protocol"; question
 * 480): an NDIS 5.0 protocol driver of the system's NDIS, bound to each 802.3
 * adapter that answers an 802.11 OID, with the controls of the host's door.
 * The device, the sessions and their rules are wkndwpa.c's and wknwpa.c's,
 * built here with WKN_DOOR_PROTOCOL; this file gives them the binding in
 * place of the host's adapter: WkNdisDoorRequest and WkNdisDoorSend over
 * NdisRequest and NdisSend, and the binding's frames, statuses, arrival and
 * unbinding told to the door.
 *
 * The door calls WkNdisDoorRequest and WkNdisDoorSend with its own lock
 * held, and a deserialized miniport may complete a send inside NdisSend, its
 * completion then taking that lock: so they only queue the operation, and a
 * DPC of the binding gives the queue to NDIS with no lock of the door's or
 * the binding's held, a request at a time, as the host's loop does.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ndis.h>
#include <stddef.h>
#include "wknwpa.h"
#include "ndispure.h"
#include "wkndwpa.h"

#define TAG 0x50504E57UL                 /* "WNPP" */
#define LOOKAHEAD 512U                   /* preferred lookahead for EAPOL */
#define MAX_BINDINGS ((int)WKN_WPA_MAX_ADAPTERS)

enum { P_REQUEST, P_SEND, P_BIND };

/* One operation of a binding: the door's (a request or a frame), or the
 * binding's own request while it binds. Its NDIS_REQUEST and packet are its
 * own, so that a completion finds it by them. */
typedef struct _POP {
    struct _POP *Next;
    int Kind;
    ULONG Generation;
    PVOID Cookie;                        /* the door's */
    NDIS_REQUEST Request;
    PNDIS_PACKET Packet;
    PNDIS_BUFFER Buffer;
    NDIS_STATUS Status;
    KEVENT Done;                         /* a bind-time request's */
    ULONG Length;
    /* The native miniport can read ADD_KEY's 64-bit KeyRSC in place. */
#if defined(_WIN64)
    __declspec(align(8))
#elif defined(WKN_WPA_HOST_LLP64)
    _Alignas(8)
#endif
    UCHAR Data[1];
} POP;

#if defined(_WIN64) || defined(WKN_WPA_HOST_LLP64)
typedef char PopDataAligned[offsetof(POP, Data) % 8 == 0 ? 1 : -1];
typedef char PacketReserveAligned[offsetof(NDIS_PACKET, ProtocolReserved) % sizeof(POP *) == 0 ? 1 : -1];
#endif

typedef struct _BINDING {
    BOOLEAN Used;
    NDIS_HANDLE Handle;
    KSPIN_LOCK Lock;
    BOOLEAN Live;                        /* the door may give it operations */
    BOOLEAN DpcQueued, Running;
    LONG Outstanding;                    /* operations queued or with NDIS */
    POP *Head, *Tail;
    POP *RequestOut;
    ULONG Admission;                     /* WKN_WPA_LIVE, _IN_RESET or _RESET_DEAD, kept across sessions */
    KDPC Dpc;
    KEVENT OpenDone, CloseDone;
    NDIS_STATUS OpenStatus, CloseStatus;
    UCHAR Permanent[6];
} BINDING;

static NDIS_HANDLE protocol;
static NDIS_HANDLE packetPool, bufferPool;
static BINDING bindings[MAX_BINDINGS];
static KSPIN_LOCK tableLock;
static ULONG nextNumber;

static void zero(PVOID p, ULONG n) { PUCHAR b = p; while (n--) *b++ = 0; }
static void copy(PVOID d, const VOID *s, ULONG n) { PUCHAR a = d; const UCHAR *b = s; while (n--) *a++ = *b++; }

static POP *newPop(int kind, ULONG length)
{
    POP *p = ExAllocatePoolWithTag(NonPagedPool, FIELD_OFFSET(POP, Data) + length + 4, TAG);
    if (p) {
        zero(p, FIELD_OFFSET(POP, Data) + length + 4);
        p->Kind = kind;
        p->Length = length;
    }
    return p;
}

/* An operation's end, no lock held: the door told, the record freed. */
static void finish(BINDING *b, POP *p, NDIS_STATUS status)
{
    KIRQL old;
    if (p->Kind == P_REQUEST) {
        ULONG done = p->Request.RequestType == NdisRequestSetInformation ?
            p->Request.DATA.SET_INFORMATION.BytesRead : p->Request.DATA.QUERY_INFORMATION.BytesWritten;
        ULONG needed = p->Request.RequestType == NdisRequestSetInformation ?
            p->Request.DATA.SET_INFORMATION.BytesNeeded : p->Request.DATA.QUERY_INFORMATION.BytesNeeded;
        WkNdisDoorRequestDone(p->Cookie, p->Generation, status, p->Data, done, needed);
    } else if (p->Kind == P_SEND) {
        if (p->Packet) NdisFreePacket(p->Packet);
        if (p->Buffer) NdisFreeBuffer(p->Buffer);
        WkNdisDoorSendDone(p->Cookie, p->Generation, status);
    } else {
        p->Status = status;
        KeSetEvent(&p->Done, 0, FALSE);  /* the binder frees it */
        return;
    }
    ExFreePool(p);
    KeAcquireSpinLock(&b->Lock, &old);
    --b->Outstanding;
    KeReleaseSpinLock(&b->Lock, old);
}

/* Gives the queue to NDIS: every frame at once, in order, a request only
 * when none is out. No lock is held across a call into NDIS. */
static VOID NTAPI issue(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    BINDING *b = context;
    (void)dpc; (void)a1; (void)a2;
    KeAcquireSpinLockAtDpcLevel(&b->Lock);
    b->DpcQueued = FALSE;
    if (b->Running) { KeReleaseSpinLockFromDpcLevel(&b->Lock); return; }
    b->Running = TRUE;
    for (;;) {
        POP **q, *p = NULL;
        NDIS_STATUS st;
        for (q = &b->Head; *q; q = &(*q)->Next)
            if ((*q)->Kind == P_SEND || !b->RequestOut) { p = *q; break; }
        if (!p) break;
        *q = p->Next;
        if (b->Tail == p) {
            POP *t = b->Head;
            while (t && t->Next) t = t->Next;
            b->Tail = t;
        }
        p->Next = NULL;
        if (p->Kind != P_SEND) b->RequestOut = p;
        KeReleaseSpinLockFromDpcLevel(&b->Lock);
        /* A door's operation of an epoch or session that ended while it was
         * queued is settled, not given (question 491): an old handshake
         * frame never goes out in a later association. */
        if (p->Kind != P_BIND && !WkNdisDoorCurrent(p->Cookie, p->Generation)) {
            if (p->Kind == P_REQUEST) {
                KeAcquireSpinLockAtDpcLevel(&b->Lock);
                if (b->RequestOut == p) b->RequestOut = NULL;
                KeReleaseSpinLockFromDpcLevel(&b->Lock);
            }
            finish(b, p, NDIS_STATUS_REQUEST_ABORTED);
            KeAcquireSpinLockAtDpcLevel(&b->Lock);
            continue;
        }
        if (p->Kind == P_SEND) {
            NdisSend(&st, b->Handle, p->Packet);
            if (st != NDIS_STATUS_PENDING) finish(b, p, st);
        } else {
            NdisRequest(&st, b->Handle, &p->Request);
            if (st != NDIS_STATUS_PENDING) {
                KeAcquireSpinLockAtDpcLevel(&b->Lock);
                if (b->RequestOut == p) b->RequestOut = NULL;
                KeReleaseSpinLockFromDpcLevel(&b->Lock);
                finish(b, p, st);
            }
        }
        KeAcquireSpinLockAtDpcLevel(&b->Lock);
    }
    b->Running = FALSE;
    KeReleaseSpinLockFromDpcLevel(&b->Lock);
}

static void wakeLocked(BINDING *b)
{
    if (!b->DpcQueued && !b->Running) {
        b->DpcQueued = TRUE;
        KeInsertQueueDpc(&b->Dpc, NULL, NULL);
    }
}

/* Queues an operation; FALSE when the binding takes no more. */
static BOOLEAN queue(BINDING *b, POP *p, BOOLEAN door)
{
    KIRQL old;
    BOOLEAN taken = FALSE;
    KeAcquireSpinLock(&b->Lock, &old);
    if (b->Live || !door) {
        if (b->Tail) b->Tail->Next = p; else b->Head = p;
        b->Tail = p;
        ++b->Outstanding;
        wakeLocked(b);
        taken = TRUE;
    }
    KeReleaseSpinLock(&b->Lock, old);
    return taken;
}

/* ------------------------------------------------------------ the door's calls (wkndwpa.h) */

ULONG WkNdisDoorRequest(struct _WKN_ADAPTER *a, ULONG generation, BOOLEAN set, ULONG oid, const VOID *data,
    ULONG length, PVOID cookie)
{
    BINDING *b = (BINDING *)a;
    POP *p = newPop(P_REQUEST, length);
    if (!p) return (ULONG)NDIS_STATUS_RESOURCES;
    p->Generation = generation;
    p->Cookie = cookie;
    if (set) {
        copy(p->Data, data, length);
        p->Request.RequestType = NdisRequestSetInformation;
        p->Request.DATA.SET_INFORMATION.Oid = oid;
        p->Request.DATA.SET_INFORMATION.InformationBuffer = p->Data;
        p->Request.DATA.SET_INFORMATION.InformationBufferLength = length;
    } else {
        p->Request.RequestType = NdisRequestQueryInformation;
        p->Request.DATA.QUERY_INFORMATION.Oid = oid;
        p->Request.DATA.QUERY_INFORMATION.InformationBuffer = p->Data;
        p->Request.DATA.QUERY_INFORMATION.InformationBufferLength = length;
    }
    if (!queue(b, p, TRUE)) { ExFreePool(p); return (ULONG)NDIS_STATUS_ADAPTER_REMOVED; }
    return (ULONG)NDIS_STATUS_PENDING;
}

ULONG WkNdisDoorSend(struct _WKN_ADAPTER *a, ULONG generation, const UCHAR *frame, ULONG length, PVOID cookie)
{
    BINDING *b = (BINDING *)a;
    NDIS_STATUS st;
    POP *p;
    if (!length || length > WKN_WPA_MAX_FRAME) return (ULONG)NDIS_STATUS_FAILURE;
    p = newPop(P_SEND, length);
    if (!p) return (ULONG)NDIS_STATUS_RESOURCES;
    p->Generation = generation;
    p->Cookie = cookie;
    copy(p->Data, frame, length);
    NdisAllocatePacket(&st, &p->Packet, packetPool);
    if (st == NDIS_STATUS_SUCCESS) NdisAllocateBuffer(&st, &p->Buffer, bufferPool, p->Data, length);
    if (st != NDIS_STATUS_SUCCESS) {
        if (p->Packet) NdisFreePacket(p->Packet);
        ExFreePool(p);
        return (ULONG)NDIS_STATUS_RESOURCES;
    }
    NdisChainBufferAtFront(p->Packet, p->Buffer);
    /* Not looped back to this protocol's own receive (record 0036, SPLIT). */
    NdisSetPacketFlags(p->Packet, NDIS_FLAGS_DONT_LOOPBACK);
    *(POP **)p->Packet->ProtocolReserved = p;
    if (!queue(b, p, TRUE)) {
        NdisFreePacket(p->Packet);
        NdisFreeBuffer(p->Buffer);
        ExFreePool(p);
        return (ULONG)NDIS_STATUS_ADAPTER_REMOVED;
    }
    return (ULONG)NDIS_STATUS_PENDING;
}

/* ------------------------------------------------------------ the protocol's handlers */

static VOID NTAPI openComplete(NDIS_HANDLE context, NDIS_STATUS status, NDIS_STATUS error)
{
    BINDING *b = context;
    (void)error;
    b->OpenStatus = status;
    KeSetEvent(&b->OpenDone, 0, FALSE);
}

static VOID NTAPI closeComplete(NDIS_HANDLE context, NDIS_STATUS status)
{
    BINDING *b = context;
    b->CloseStatus = status;
    KeSetEvent(&b->CloseDone, 0, FALSE);
}

static VOID NTAPI sendComplete(NDIS_HANDLE context, PNDIS_PACKET packet, NDIS_STATUS status)
{
    finish(context, *(POP **)packet->ProtocolReserved, status);
}

static VOID NTAPI transferComplete(NDIS_HANDLE context, PNDIS_PACKET packet, NDIS_STATUS status, UINT bytes)
{
    (void)context; (void)packet; (void)status; (void)bytes;   /* it asks for no transfer */
}

static VOID NTAPI resetComplete(NDIS_HANDLE context, NDIS_STATUS status)
{
    (void)context; (void)status;          /* it asks for no reset */
}

static VOID NTAPI requestComplete(NDIS_HANDLE context, PNDIS_REQUEST request, NDIS_STATUS status)
{
    BINDING *b = context;
    POP *p = CONTAINING_RECORD(request, POP, Request);
    KIRQL old;
    KeAcquireSpinLock(&b->Lock, &old);
    if (b->RequestOut == p) b->RequestOut = NULL;
    wakeLocked(b);
    KeReleaseSpinLock(&b->Lock, old);
    finish(b, p, status);
}

/* A frame: an EAPOL one, whole in the look-ahead, goes to the door; every
 * other is not this protocol's. */
static NDIS_STATUS NTAPI receive(NDIS_HANDLE context, NDIS_HANDLE receiveContext, PVOID header, UINT headerSize,
    PVOID lookahead, UINT lookaheadSize, UINT packetSize)
{
    UCHAR frame[WKN_WPA_MAX_FRAME];
    const UCHAR *h = header;
    (void)receiveContext;
    if (headerSize != 14 || h[12] != 0x88 || h[13] != 0x8E) return NDIS_STATUS_NOT_ACCEPTED;
    if (lookaheadSize < packetSize || 14 + packetSize > sizeof(frame)) return NDIS_STATUS_NOT_ACCEPTED;
    copy(frame, header, 14);
    copy(frame + 14, lookahead, packetSize);
    WkNdisDoorReceive((struct _WKN_ADAPTER *)context, frame, 14 + packetSize);
    return NDIS_STATUS_SUCCESS;
}

static VOID NTAPI receiveComplete(NDIS_HANDLE context) { (void)context; }

static VOID NTAPI status(NDIS_HANDLE context, NDIS_STATUS code, PVOID buffer, UINT size)
{
    BINDING *b = context;
    KIRQL old;
    /* The binding's own admission, for a session opened later: a reset's
     * start closes it, a good end reopens it, a failed end keeps it closed
     * until an unbinding and a new binding (record 0036, "The protocol's
     * contract"). */
    if (code == NDIS_STATUS_RESET_START || code == NDIS_STATUS_RESET_END) {
        KeAcquireSpinLock(&b->Lock, &old);
        if (code == NDIS_STATUS_RESET_START && b->Admission == WKN_WPA_LIVE) b->Admission = WKN_WPA_IN_RESET;
        else if (code == NDIS_STATUS_RESET_END && b->Admission == WKN_WPA_IN_RESET)
            b->Admission = buffer && size >= 4 && *(NDIS_STATUS *)buffer != NDIS_STATUS_SUCCESS ?
                WKN_WPA_RESET_DEAD : WKN_WPA_LIVE;
        KeReleaseSpinLock(&b->Lock, old);
    }
    WkNdisDoorStatus((struct _WKN_ADAPTER *)context, code, buffer, size);
}

static VOID NTAPI statusComplete(NDIS_HANDLE context) { (void)context; }

/* A request of the binding's own while it binds, at PASSIVE_LEVEL. */
static NDIS_STATUS ownRequest(BINDING *b, BOOLEAN set, ULONG oid, PVOID buffer, ULONG length, ULONG *done)
{
    POP *p = newPop(P_BIND, length);
    NDIS_STATUS st;
    *done = 0;
    if (!p) return NDIS_STATUS_RESOURCES;
    KeInitializeEvent(&p->Done, NotificationEvent, FALSE);
    if (set) {
        copy(p->Data, buffer, length);
        p->Request.RequestType = NdisRequestSetInformation;
        p->Request.DATA.SET_INFORMATION.Oid = oid;
        p->Request.DATA.SET_INFORMATION.InformationBuffer = p->Data;
        p->Request.DATA.SET_INFORMATION.InformationBufferLength = length;
    } else {
        p->Request.RequestType = NdisRequestQueryInformation;
        p->Request.DATA.QUERY_INFORMATION.Oid = oid;
        p->Request.DATA.QUERY_INFORMATION.InformationBuffer = p->Data;
        p->Request.DATA.QUERY_INFORMATION.InformationBufferLength = length;
    }
    queue(b, p, FALSE);
    KeWaitForSingleObject(&p->Done, Executive, KernelMode, FALSE, NULL);
    st = p->Status;
    if (!set) {
        *done = p->Request.DATA.QUERY_INFORMATION.BytesWritten;
        if (*done > length) *done = length;
        copy(buffer, p->Data, *done);
    }
    ExFreePool(p);
    {
        KIRQL old;
        KeAcquireSpinLock(&b->Lock, &old);
        --b->Outstanding;
        KeReleaseSpinLock(&b->Lock, old);
    }
    return st;
}

static BOOLEAN settled(BINDING *b)
{
    KIRQL old;
    BOOLEAN s;
    KeAcquireSpinLock(&b->Lock, &old);
    s = b->Outstanding == 0 && !b->Running && !b->DpcQueued;
    KeReleaseSpinLock(&b->Lock, old);
    return s;
}

static void sleepMs(ULONG ms)
{
    LARGE_INTEGER t;
    t.QuadPart = -(LONGLONG)ms * 10000;
    KeDelayExecutionThread(KernelMode, FALSE, &t);
}

static void closeBinding(BINDING *b)
{
    NDIS_STATUS st;
    KIRQL old;
    while (!settled(b)) sleepMs(1);
    KeInitializeEvent(&b->CloseDone, NotificationEvent, FALSE);
    NdisCloseAdapter(&st, b->Handle);
    if (st == NDIS_STATUS_PENDING) KeWaitForSingleObject(&b->CloseDone, Executive, KernelMode, FALSE, NULL);
    KeAcquireSpinLock(&tableLock, &old);
    b->Used = FALSE;
    KeReleaseSpinLock(&tableLock, old);
}

/* A binding (PASSIVE_LEVEL): opened on 802.3, its permanent address read,
 * kept only when it answers an 802.11 OID (WkWpaWireless not "no"), its
 * filter set to directed frames and its look-ahead to at most LOOKAHEAD, then told
 * to the door. */
static VOID NTAPI bindAdapter(PNDIS_STATUS result, NDIS_HANDLE bindContext, PNDIS_STRING name, PVOID s1, PVOID s2)
{
    NDIS_MEDIUM medium = NdisMedium802_3;
    NDIS_STATUS st, error;
    UINT selected;
    BINDING *b = NULL;
    KIRQL old;
    ULONG done, number;
    UINT value, maximum;               /* four-byte OID payloads */
    UCHAR answer[36];
    char guid[WKN_WPA_NAME];
    int i;
    (void)bindContext; (void)s1; (void)s2;
    KeAcquireSpinLock(&tableLock, &old);
    for (i = 0; i < MAX_BINDINGS; ++i) if (!bindings[i].Used) { b = &bindings[i]; break; }
    if (b) {
        zero(b, sizeof(*b));
        b->Used = TRUE;
    }
    KeReleaseSpinLock(&tableLock, old);
    if (!b) { *result = NDIS_STATUS_RESOURCES; return; }
    KeInitializeDpc(&b->Dpc, issue, b);
    KeInitializeEvent(&b->OpenDone, NotificationEvent, FALSE);
    NdisOpenAdapter(&st, &error, &b->Handle, &selected, &medium, 1, protocol, b, name, 0, NULL);
    if (st == NDIS_STATUS_PENDING) {
        KeWaitForSingleObject(&b->OpenDone, Executive, KernelMode, FALSE, NULL);
        st = b->OpenStatus;
    }
    if (st != NDIS_STATUS_SUCCESS) {
        KeAcquireSpinLock(&tableLock, &old);
        b->Used = FALSE;
        KeReleaseSpinLock(&tableLock, old);
        *result = st;
        return;
    }
    st = ownRequest(b, FALSE, WKN_OID_802_3_PERMANENT_ADDRESS, b->Permanent, 6, &done);
    if (st == NDIS_STATUS_SUCCESS && done == 6) {
        st = ownRequest(b, FALSE, WKN_OID_802_11_BSSID, answer, 6, &done);
        if (WkWpaWireless(WKN_OID_802_11_BSSID, st, done) == WKN_WPA_NO &&
            WkWpaWireless(WKN_OID_802_11_SSID, ownRequest(b, FALSE, WKN_OID_802_11_SSID, answer, 36, &done), done) == WKN_WPA_NO)
            st = NDIS_STATUS_NOT_SUPPORTED;      /* no 802.11 adapter: not this protocol's */
        else
            st = NDIS_STATUS_SUCCESS;
    } else {
        st = NDIS_STATUS_FAILURE;
    }
    if (st == NDIS_STATUS_SUCCESS) {
        /* Native NDIS can reject an oversized lookahead before the
         * request reaches MiniportSetInformation. The maximum query is
         * advisory: on failure, a short reply or zero, ask for LOOKAHEAD
         * and let the set determine whether the bind can proceed. */
        value = LOOKAHEAD;
        st = ownRequest(b, FALSE, 0x00010105UL, &maximum, sizeof(maximum), &done);
        if (st == NDIS_STATUS_SUCCESS && done == sizeof(maximum) && maximum && maximum < value)
            value = maximum;
        st = ownRequest(b, TRUE, 0x0001010FUL, &value, sizeof(value), &done);
        if (st == NDIS_STATUS_SUCCESS) {
            value = 0x00000001UL;                                  /* NDIS_PACKET_TYPE_DIRECTED */
            st = ownRequest(b, TRUE, 0x0001010EUL, &value, sizeof(value), &done); /* OID_GEN_CURRENT_PACKET_FILTER */
        }
    }
    if (st != NDIS_STATUS_SUCCESS) {
        closeBinding(b);
        *result = st;
        return;
    }
    KeAcquireSpinLock(&b->Lock, &old);
    b->Live = TRUE;
    KeReleaseSpinLock(&b->Lock, old);
    KeAcquireSpinLock(&tableLock, &old);
    number = nextNumber++;
    KeReleaseSpinLock(&tableLock, old);
    /* The system names the adapter "\Device\{GUID}": that GUID is the
     * interface Wireless Zero Configuration knows it by (section 3.11). */
    WkWpaBindingGuid(name ? (const unsigned short *)name->Buffer : NULL,
        name ? name->Length / sizeof(WCHAR) : 0, guid);
    WkNdisDoorReadyNamed((struct _WKN_ADAPTER *)b, (unsigned)number, b->Permanent, guid[0] ? guid : NULL);
    *result = NDIS_STATUS_SUCCESS;
}

/* The unbinding (PASSIVE_LEVEL): the door gives it nothing more, what it
 * gave is settled by NDIS's completions, then the binding is closed. */
static VOID NTAPI unbindAdapter(PNDIS_STATUS result, NDIS_HANDLE context, NDIS_HANDLE unbindContext)
{
    BINDING *b = context;
    KIRQL old;
    (void)unbindContext;
    WkNdisDoorWithdrawn((struct _WKN_ADAPTER *)b);
    KeAcquireSpinLock(&b->Lock, &old);
    b->Live = FALSE;
    KeReleaseSpinLock(&b->Lock, old);
    closeBinding(b);
    *result = NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS NTAPI pnpEvent(NDIS_HANDLE context, PNET_PNP_EVENT event)
{
    (void)context; (void)event;
    return NDIS_STATUS_SUCCESS;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    NDIS_PROTOCOL_CHARACTERISTICS c;
    NDIS_STATUS st;
    (void)path;
    NdisAllocatePacketPool(&st, &packetPool, 64, 4 * sizeof(PVOID));
    if (st != NDIS_STATUS_SUCCESS) return STATUS_INSUFFICIENT_RESOURCES;
    NdisAllocateBufferPool(&st, &bufferPool, 64);
    if (st != NDIS_STATUS_SUCCESS) { NdisFreePacketPool(packetPool); return STATUS_INSUFFICIENT_RESOURCES; }
    zero(&c, sizeof(c));
    c.MajorNdisVersion = 5;
    c.MinorNdisVersion = 0;
    c.OpenAdapterCompleteHandler = openComplete;
    c.CloseAdapterCompleteHandler = closeComplete;
    c.SendCompleteHandler = sendComplete;
    c.TransferDataCompleteHandler = transferComplete;
    c.ResetCompleteHandler = resetComplete;
    c.RequestCompleteHandler = requestComplete;
    c.ReceiveHandler = receive;
    c.ReceiveCompleteHandler = receiveComplete;
    c.StatusHandler = status;
    c.StatusCompleteHandler = statusComplete;
    c.BindAdapterHandler = bindAdapter;
    c.UnbindAdapterHandler = unbindAdapter;
    c.PnPEventHandler = pnpEvent;
    RtlInitUnicodeString(&c.Name, L"WKNWPAP");
    /* The door's device first, so that a binding finds it. */
    if (!WkNdisDoorMake(driver)) {
        NdisFreeBufferPool(bufferPool);
        NdisFreePacketPool(packetPool);
        return STATUS_UNSUCCESSFUL;
    }
    NdisRegisterProtocol(&st, &protocol, &c, sizeof(c));
    if (st != NDIS_STATUS_SUCCESS) {
        WkNdisDoorUnmake();
        NdisFreeBufferPool(bufferPool);
        NdisFreePacketPool(packetPool);
        return STATUS_UNSUCCESSFUL;
    }
    return STATUS_SUCCESS;
}

ULONG WkNdisDoorPurge(struct _WKN_ADAPTER *a, ULONG generation, PVOID *cookies, ULONG max)
{
    BINDING *b = (BINDING *)a;
    POP **q, *p, *taken = NULL;
    ULONG n = 0;
    KIRQL old;
    KeAcquireSpinLock(&b->Lock, &old);
    b->Tail = NULL;
    for (q = &b->Head; *q; ) {
        p = *q;
        if (n < max && p->Kind == P_REQUEST && p->Generation == generation) {
            *q = p->Next;
            p->Next = taken;
            taken = p;
            cookies[n++] = p->Cookie;
            --b->Outstanding;
        } else {
            b->Tail = p;
            q = &p->Next;
        }
    }
    KeReleaseSpinLock(&b->Lock, old);
    while (taken) {
        p = taken->Next;
        ExFreePool(taken);
        taken = p;
    }
    return n;
}

ULONG WkNdisDoorAdmission(struct _WKN_ADAPTER *a)
{
    BINDING *b = (BINDING *)a;
    KIRQL old;
    ULONG admission;
    KeAcquireSpinLock(&b->Lock, &old);
    admission = b->Admission;
    KeReleaseSpinLock(&b->Lock, old);
    return admission;
}
