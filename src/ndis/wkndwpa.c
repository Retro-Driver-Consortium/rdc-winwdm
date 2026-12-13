/* The supplicant's door in WKNDIS.SYS (design record 0036, section 3.3):
 * \Device\WkNdisWpa, its link WKNWPA, the controls of include/wknwpaif.h
 * over the host's adapters. The session's rules are wknwpa.c's; this file
 * holds the sessions, their handles and their operations, and turns the
 * controls into the host's requests and sends (wkndis.c's WkNdisDoorRequest
 * and WkNdisDoorSend) and the host's completions, frames and statuses into
 * the session's answers and events.
 *
 * Locks: the door's lock guards the adapters it knows, the sessions and their
 * operations; it is taken before the host's lock (WkNdisDoorRequest and
 * WkNdisDoorSend are called with it held) and never while the cancel spin
 * lock is wanted: a Wait's cancel routine takes the door's lock after the
 * cancel spin lock is released, and whoever takes a Wait out of its session
 * owns its completion. No IRP is completed with the door's lock held.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "wknwpa.h"
#include "ndispure.h"
#include "wkndwpa.h"

#define TAG 0x41504E57UL                 /* "WNPA" */
#define DOORS ((int)WKN_WPA_MAX_ADAPTERS)
#define SESSIONS ((int)WKN_WPA_MAX_ADAPTERS)
#ifndef SE_TCB_PRIVILEGE
#define SE_TCB_PRIVILEGE 7L              /* as the Windows 2000 DDK's ntddk.h has it */
#endif
#define STATUS_PRIVILEGE_NOT_HELD_ ((NTSTATUS)0xC0000061L)
#define STATUS_INVALID_PARAMETER_ ((NTSTATUS)0xC000000DL)
#define STATUS_CANCELLED_ ((NTSTATUS)0xC0000120L)

#ifndef WKN_DOOR_PROTOCOL
/* NdisMRegisterDevice's body, for a device that is the host's own and on no
 * route's list (wkndis.c; question 976). */
ULONG WkNdisHostDevice(PVOID wrapper, PUNICODE_STRING name, PUNICODE_STRING link,
    PDRIVER_DISPATCH *major, PDEVICE_OBJECT *device, PVOID *handle);
#endif

static void zero(PVOID p, ULONG n) { PUCHAR b = p; while (n--) *b++ = 0; }
static void copy(PVOID d, const VOID *s, ULONG n) { PUCHAR a = d; const UCHAR *b = s; while (n--) *a++ = *b++; }
static BOOLEAN same6(const UCHAR *a, const UCHAR *b)
{
    unsigned i;
    for (i = 0; i < 6; ++i) if (a[i] != b[i]) return FALSE;
    return TRUE;
}

/* An adapter of the host the door was told is ready. */
typedef struct {
    struct _WKN_ADAPTER *Adapter;        /* NULL: the record is free */
    ULONG Number;
    ULONG Serial;                        /* moves at each ready, so a probe of an earlier one is not kept */
    UCHAR Permanent[6], Current[6];
    BOOLEAN Probed, CurrentKnown;
    ULONG Wireless;
    char Description[WKN_WPA_DESCRIPTION];
    char Name[WKN_WPA_NAME];             /* the binding's interface GUID, "" when none */
    int Session;                         /* index + 1, 0 when none */
    struct _OP *Probe;                   /* at most one queued or in flight */
} DOOR;

typedef struct {
    BOOLEAN Used;
    ULONG Generation;
    int Door;                            /* index in doors, -1 while its adapter is withdrawn */
    UCHAR Permanent[6];
    PFILE_OBJECT Control, Events;
    PIRP Wait;
    ULONG WaitSerial;                    /* moves with each Wait, kept in its IRP's DriverContext[0] */
    LONGLONG WaitDue;                    /* the interrupt time its second ends (now100ns) */
    KTIMER Timer;
    KDPC Dpc;
    WKN_WPA_SESSION *Pure;
    BOOLEAN Holding;                     /* asked HOLDING: each return holds its writes */
    BOOLEAN Held;                        /* a returned binding not yet RESUMEd */
    ULONG OpenSerial;                    /* the binding's serial at OPEN */
} SESSION;

/* A handle's record (FsContext): fresh, a session's control handle, or its
 * event handle. */
enum { H_FRESH, H_CONTROL, H_EVENTS };
typedef struct {
    int Kind;
    int Session;
    ULONG Generation;
} HANDLE_RECORD;

/* One operation: a query or a set of a session (held in it or given to the
 * host), a send, or the door's own query of an adapter (a probe). */
enum { OP_QUERY, OP_SET, OP_SEND, OP_PROBE };
typedef struct _OP {
    WKN_WPA_REQ Req;                     /* first: a held request is its operation */
    struct _OP *Next;                    /* in a list to finish once the lock is let go */
    int Kind;
    ULONG Generation;                    /* its session's, 0 for a probe */
    ULONG Serial;                        /* a set's: the binding it was admitted on */
    ULONG Epoch, Sequence;
    PIRP Irp;                            /* a query's or a set's, completed when it ends */
    ULONG Oid, Length;
    ULONG Result, Status, Done, Needed;
    KEVENT ProbeEvent;
    LONG ProbeOwners;           /* waiter and completion */
    int ProbeDoor;
    BOOLEAN Bounded, Expired;
    UCHAR Data[1];                       /* Length bytes */
} OP;

static KSPIN_LOCK doorLock;              /* zero: unlocked, as wkndis.h has it for the host's */
static DOOR doors[DOORS];
static SESSION sessions[SESSIONS];
static ULONG nextGeneration;
static ULONG nextSerial;
static BOOLEAN made, timersReady;
#ifdef WKN_DOOR_PROTOCOL
static PDEVICE_OBJECT doorDevice;
static UNICODE_STRING doorLink;
#endif

/* The time since the system started, in 100 ns units: the tick count by its
 * increment, which no one sets back, unlike the system time. */
static LONGLONG now100ns(void)
{
    LARGE_INTEGER ticks;
    KeQueryTickCount(&ticks);
    return ticks.QuadPart * (LONGLONG)KeQueryTimeIncrement();
}

static SESSION *sessionOfLocked(ULONG generation)
{
    unsigned i;
    if (!generation) return NULL;
    for (i = 0; i < SESSIONS; ++i)
        if (sessions[i].Used && sessions[i].Generation == generation) return &sessions[i];
    return NULL;
}

static int doorOfLocked(struct _WKN_ADAPTER *a)
{
    int i;
    for (i = 0; i < DOORS; ++i) if (doors[i].Adapter == a) return i;
    return -1;
}

static OP *newOp(int kind, ULONG length)
{
    OP *op = ExAllocatePoolWithTag(NonPagedPool, FIELD_OFFSET(OP, Data) + length + 4, TAG);
    if (op) {
        zero(op, FIELD_OFFSET(OP, Data) + length + 4);
        op->Kind = kind;
        op->Length = length;
    }
    return op;
}

/* ------------------------------------------------------------ replies */

static ULONG outLength(PIRP irp)
{
    return IoGetCurrentIrpStackLocation(irp)->Parameters.DeviceIoControl.OutputBufferLength;
}

static ULONG inLength(PIRP irp)
{
    return IoGetCurrentIrpStackLocation(irp)->Parameters.DeviceIoControl.InputBufferLength;
}

/* Writes the reply's head; the call itself succeeds. */
static const char *controlName(ULONG code)
{
    switch (code) {
    case WKN_WPA_LIST: return "LIST";
    case WKN_WPA_OPEN: return "OPEN";
    case WKN_WPA_ATTACH: return "ATTACH";
    case WKN_WPA_QUERY: return "QUERY";
    case WKN_WPA_SET: return "SET";
    case WKN_WPA_WAIT: return "WAIT";
    case WKN_WPA_SEND: return "SEND";
    case WKN_WPA_EPOCH: return "EPOCH";
    case WKN_WPA_BINDING: return "BINDING";
    case WKN_WPA_HOLDING: return "HOLDING";
    case WKN_WPA_RESUME: return "RESUME";
    default: return "unknown";
    }
}

static void setReply(PIRP irp, ULONG result, ULONG ndis, ULONG epoch, ULONG information)
{
    WKN_WPA_REPLY *r = irp->AssociatedIrp.SystemBuffer;
    r->Result = result;
    r->NdisStatus = ndis;
    r->Epoch = epoch;
    r->Reserved = 0;
    irp->IoStatus.Information = information;
    irp->IoStatus.Status = STATUS_SUCCESS;
    DbgPrint("wknwpa: %s return NTSTATUS 00000000 Result %08lx NDIS %08lx\n",
        controlName(IoGetCurrentIrpStackLocation(irp)->Parameters.DeviceIoControl.IoControlCode),
        (unsigned long)result, (unsigned long)ndis);
}

static NTSTATUS completeIrp(PIRP irp, NTSTATUS status)
{
    irp->IoStatus.Status = status;
    if (!NT_SUCCESS(status)) irp->IoStatus.Information = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS answer(PIRP irp, ULONG result, ULONG epoch)
{
    setReply(irp, result, 0, epoch, sizeof(WKN_WPA_REPLY));
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static void releaseProbe(OP *op)
{
    KIRQL old;
    BOOLEAN freeNow;
    KeAcquireSpinLock(&doorLock, &old);
    freeNow = --op->ProbeOwners == 0;
    KeReleaseSpinLock(&doorLock, old);
    if (freeNow) ExFreePool(op);
}

static void completeOid(PIRP irp, OP *op)
{
    ULONG copied = 0;
    WKN_WPA_OID_REPLY *r = irp->AssociatedIrp.SystemBuffer;
    if (op->Kind == OP_QUERY && op->Result == WKN_WPA_NDIS) {
        copied = op->Done < op->Length ? op->Done : op->Length;
        copy(r + 1, op->Data, copied);
    }
    setReply(irp, op->Result, op->Status, op->Epoch, sizeof(*r) + copied);
    r->Done = op->Done;
    r->Needed = op->Needed;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
}

/* A bounded OID has a waiter and a completion owner, like a probe.
 * Only the waiter owns its IRP, even when the miniport stalls. */
static void finishOps(OP *list)
{
    while (list) {
        OP *op = list;
        list = op->Next;
        if (op->Bounded) {
            KeSetEvent(&op->ProbeEvent, 0, FALSE);
            releaseProbe(op);
        } else {
            if (op->Irp) completeOid(op->Irp, op);
            ExFreePool(op);
        }
    }
}

static void push(OP **list, OP *op, ULONG result)
{
    op->Result = result;
    op->Next = *list;
    *list = op;
}

/* Gives a request of the session to the host; the door's lock held. */
static void giveLocked(SESSION *s, OP *op, OP **finish)
{
    ULONG st;
    if (op->Expired || s->Door < 0) {
        WkWpaRequestSettled(s->Pure, &op->Req);
        push(finish, op, op->Expired ? WKN_WPA_TIMED_OUT : WKN_WPA_WITHDRAWN);
        return;
    }
    /* A set held in the session's queue reaches only the binding it was
     * admitted on, and none while the session is held (section 3.11). */
    if (op->Kind == OP_SET && (s->Held || op->Serial != doors[s->Door].Serial)) {
        WkWpaRequestSettled(s->Pure, &op->Req);
        push(finish, op, WKN_WPA_WITHDRAWN);
        return;
    }
    st = WkNdisDoorRequest(doors[s->Door].Adapter, s->Generation, (BOOLEAN)(op->Kind == OP_SET), op->Oid, op->Data,
        op->Length, op);
    if (st != WKN_PENDING) {
        WkWpaRequestSettled(s->Pure, &op->Req);
        op->Status = st;
        push(finish, op, WKN_WPA_NDIS);
    }
}

/* The held requests whose turn has come: given or failed. */
static void releaseHeldLocked(SESSION *s, OP **finish)
{
    WKN_WPA_REQ *r;
    ULONG result;
    while ((r = WkWpaNextHeld(s->Pure, &result)) != NULL) {
        OP *op = (OP *)r;
        if (result == WKN_WPA_OK) giveLocked(s, op, finish);
        else push(finish, op, result);
    }
}

/* The session's requests the host holds queued, taken back and answered
 * with result; the door's lock held. */
static void purgeLocked(SESSION *s, OP **finish, ULONG result)
{
    PVOID cookies[16];
    ULONG n, i;
    if (s->Door < 0) return;
    do {
        n = WkNdisDoorPurge(doors[s->Door].Adapter, s->Generation, cookies, 16);
        for (i = 0; i < n; ++i) {
            OP *op = cookies[i];
            WkWpaRequestSettled(s->Pure, &op->Req);
            push(finish, op, result);
        }
    } while (n == 16);
}

/* ------------------------------------------------------------ waits */

/* The session's Wait, taken out of it when an event is ready, the session
 * ended or force says so; its owner then completes it (completeWait). */
static PIRP takeWaitLocked(SESSION *s, BOOLEAN force)
{
    PIRP irp = s->Wait;
    if (!irp) return NULL;
    if (!force && s->Pure && !WkWpaEventReady(s->Pure)) return NULL;
    s->Wait = NULL;
    KeCancelTimer(&s->Timer);
    if (s->Pure) WkWpaTakeEvent(s->Pure, irp->AssociatedIrp.SystemBuffer, (unsigned char *)irp->AssociatedIrp.SystemBuffer + sizeof(WKN_WPA_EVENT));
    else {
        WKN_WPA_EVENT *e = irp->AssociatedIrp.SystemBuffer;
        zero(e, sizeof(*e));
        e->Reply.Result = WKN_WPA_ENDED;
    }
    return irp;
}

/* A Wait taken out of its session: its cancel routine cleared, so that the
 * I/O manager does not call it, and the IRP completed. A cancel routine
 * already called finds the Wait no longer its session's and leaves it. */
static void completeWait(PIRP irp)
{
    KIRQL irql;
    WKN_WPA_EVENT *e;
    if (!irp) return;
    IoAcquireCancelSpinLock(&irql);
    irp->CancelRoutine = NULL;
    IoReleaseCancelSpinLock(irql);
    e = irp->AssociatedIrp.SystemBuffer;
    irp->IoStatus.Status = STATUS_SUCCESS;
    irp->IoStatus.Information = sizeof(*e) + (e->Reply.Result == WKN_WPA_OK ? e->Length : 0);
    IoCompleteRequest(irp, IO_NO_INCREMENT);
}

static VOID NTAPI cancelWait(PDEVICE_OBJECT device, PIRP irp)
{
    HANDLE_RECORD *h = IoGetCurrentIrpStackLocation(irp)->FileObject->FsContext;
    int index = h ? h->Session : -1;
    ULONG serial = (ULONG)(ULONG_PTR)irp->Tail.Overlay.DriverContext[0];
    KIRQL old;
    BOOLEAN mine = FALSE;
    (void)device;
    /* Read before the cancel spin lock goes: after it, the IRP may be
     * another's to complete, and is only compared, never read; its serial
     * tells it from a later Wait that may have the same address. */
    IoReleaseCancelSpinLock(irp->CancelIrql);
    KeAcquireSpinLock(&doorLock, &old);
    if (index >= 0 && index < SESSIONS && sessions[index].Wait == irp && sessions[index].WaitSerial == serial) {
        sessions[index].Wait = NULL;
        KeCancelTimer(&sessions[index].Timer);
        mine = TRUE;
    }
    KeReleaseSpinLock(&doorLock, old);
    if (mine) completeIrp(irp, STATUS_CANCELLED_);
}

/* A Wait's time (WKN_WPA_WAIT_MS): answered "none". */
static VOID NTAPI waitTimeout(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    SESSION *s = context;
    PIRP irp = NULL;
    LARGE_INTEGER now;
    (void)dpc; (void)a1; (void)a2;
    now.QuadPart = now100ns();
    KeAcquireSpinLockAtDpcLevel(&doorLock);
    /* A firing whose DPC was already queued when its Wait ended may come for
     * a later Wait of the slot: that one is answered only once its own
     * second is over, the timer set again for what is left of it. */
    if (s->Wait && now.QuadPart >= s->WaitDue) {
        irp = takeWaitLocked(s, TRUE);
    } else if (s->Wait) {
        LARGE_INTEGER due;
        due.QuadPart = now.QuadPart - s->WaitDue;   /* negative: relative */
        KeSetTimer(&s->Timer, due, &s->Dpc);
    }
    KeReleaseSpinLockFromDpcLevel(&doorLock);
    completeWait(irp);
}

/* ------------------------------------------------------------ probes */

/* One query of the door's own, waited for at PASSIVE_LEVEL: the status, the
 * answer in out (capacity bytes), the bytes written in *done. */
static ULONG probe(int door, ULONG serial, ULONG oid, PVOID out, ULONG capacity, ULONG *done)
{
    OP *op = newOp(OP_PROBE, capacity);
    KIRQL old;
    ULONG st;
    LARGE_INTEGER timeout;
    NTSTATUS waited;
    *done = 0;
    if (!op) return WKN_RESOURCES;
    KeInitializeEvent(&op->ProbeEvent, NotificationEvent, FALSE);
    op->ProbeOwners = 2;
    op->ProbeDoor = door;
    op->Oid = oid;
    KeAcquireSpinLock(&doorLock, &old);
    if (!doors[door].Adapter || doors[door].Serial != serial)
        st = WKN_ADAPTER_REMOVED;
    else if (doors[door].Probe)
        st = WKN_REQUEST_ABORTED;
    else {
        doors[door].Probe = op;
        st = WkNdisDoorRequest(doors[door].Adapter, 0, FALSE, oid, NULL, capacity, op);
        if (st != WKN_PENDING) doors[door].Probe = NULL;
    }
    KeReleaseSpinLock(&doorLock, old);
    DbgPrint("wknwpa: probe %08lx submit %08lx\n", (unsigned long)oid, (unsigned long)st);
    if (st == WKN_PENDING) {
        /* The host can still complete after this caller leaves. Its owner
         * keeps the event and answer alive, and prevents a queue of retries. */
        timeout.QuadPart = -(LONGLONG)WKN_WPA_VXD_TIMEOUT_MS * 10000;
        waited = KeWaitForSingleObject(&op->ProbeEvent, Executive, KernelMode, FALSE, &timeout);
        if (waited == STATUS_SUCCESS) {
            st = op->Status;
            *done = op->Done < capacity ? op->Done : capacity;
            copy(out, op->Data, *done);
        } else {
            DbgPrint("wknwpa: probe %08lx wait NTSTATUS %08lx\n", (unsigned long)oid, (unsigned long)(ULONG)waited);
            st = WKN_REQUEST_ABORTED;
        }
        releaseProbe(op);
    } else {
        ExFreePool(op);
    }
    return st;
}

/* What the door tells of an adapter: its name, its current address and
 * whether it is an 802.11 one, asked once per ready (the last again while
 * unknown), at PASSIVE_LEVEL. With want not 0, only while the slot still
 * holds the binding of that serial: every probe is submitted, and every
 * answer kept, for that serial alone (probe checks it under the lock). */
static void probeDoorAt(int door, ULONG want)
{
    KIRQL old;
    ULONG serial, st, done, wireless = WKN_WPA_UNKNOWN;
    BOOLEAN probed, known, currentKnown;
    char description[WKN_WPA_DESCRIPTION];
    UCHAR current[6], answer[36];
    KeAcquireSpinLock(&doorLock, &old);
    serial = doors[door].Serial;
    if (want && (!doors[door].Adapter || serial != want)) {
        KeReleaseSpinLock(&doorLock, old);
        return;
    }
    probed = doors[door].Probed;
    currentKnown = doors[door].CurrentKnown;
    known = doors[door].Adapter && doors[door].Wireless != WKN_WPA_UNKNOWN;
    KeReleaseSpinLock(&doorLock, old);
    if (!probed) {
        zero(description, sizeof(description));
        st = probe(door, serial, WKN_OID_GEN_VENDOR_DESCRIPTION, description, sizeof(description) - 1, &done);
        if (st != WKN_SUCCESS) zero(description, sizeof(description));
        description[sizeof(description) - 1] = 0;
        KeAcquireSpinLock(&doorLock, &old);
        if (doors[door].Adapter && doors[door].Serial == serial && !doors[door].Probed &&
            (st == WKN_SUCCESS || st == WKN_NOT_SUPPORTED || st == WKN_INVALID_OID)) {
            copy(doors[door].Description, description, sizeof(description));
            doors[door].Probed = TRUE;
        }
        KeReleaseSpinLock(&doorLock, old);
    }
    /* The current address, asked again on each probe until it is answered:
     * a session cannot be opened without it. */
    if (!currentKnown) {
        st = probe(door, serial, WKN_OID_802_3_CURRENT_ADDRESS, current, 6, &done);
        KeAcquireSpinLock(&doorLock, &old);
        if (doors[door].Adapter && doors[door].Serial == serial && st == WKN_SUCCESS && done == 6) {
            copy(doors[door].Current, current, 6);
            doors[door].CurrentKnown = TRUE;
        }
        KeReleaseSpinLock(&doorLock, old);
    }
    if (known) return;
    st = probe(door, serial, WKN_OID_802_11_BSSID, answer, 6, &done);
    wireless = WkWpaWireless(WKN_OID_802_11_BSSID, st, done);
    if (wireless == WKN_WPA_UNKNOWN) {
        st = probe(door, serial, WKN_OID_802_11_SSID, answer, 36, &done);
        wireless = WkWpaWireless(WKN_OID_802_11_SSID, st, done);
    }
    KeAcquireSpinLock(&doorLock, &old);
    if (doors[door].Adapter && doors[door].Serial == serial &&
        doors[door].Wireless == WKN_WPA_UNKNOWN && wireless != WKN_WPA_UNKNOWN)
        doors[door].Wireless = wireless;
    KeReleaseSpinLock(&doorLock, old);
}

static void probeDoor(int door)
{
    probeDoorAt(door, 0);
}

/* The adapter's own admission taken by a session that starts or comes back
 * on it: a protocol binding's reset begun, or failed, before the session knew
 * of it holds for the session (WkNdisDoorAdmission); the door's lock held. */
static void takeAdmissionLocked(SESSION *s, int door)
{
    switch (WkNdisDoorAdmission(doors[door].Adapter)) {
    case WKN_WPA_IN_RESET:
        WkWpaResetBegun(s->Pure);
        break;
    case WKN_WPA_RESET_DEAD:
        WkWpaResetBegun(s->Pure);
        WkWpaResetEnded(s->Pure, 0);
        break;
    }
}

/* ------------------------------------------------------------ the host's calls */

void WkNdisDoorReady(struct _WKN_ADAPTER *a, unsigned number, const UCHAR permanent[6])
{
    WkNdisDoorReadyNamed(a, number, permanent, NULL);
}

void WkNdisDoorReadyNamed(struct _WKN_ADAPTER *a, unsigned number, const UCHAR permanent[6], const char *name)
{
    KIRQL old;
    int i, door = -1;
    PIRP wait = NULL;
    KeAcquireSpinLock(&doorLock, &old);
    /* Serials are never given twice: once the last is given, no binding is
     * published again until the driver is loaded anew (section 3.11). */
    if (nextSerial != 0xFFFFFFFFUL)
        for (i = 0; i < DOORS && door < 0; ++i) if (!doors[i].Adapter) door = i;
    if (door >= 0) {
        DOOR *d = &doors[door];
        zero(d, sizeof(*d));
        d->Adapter = a;
        d->Number = number;
        d->Serial = ++nextSerial;   /* never 0: the last serial is not passed (below) */
        copy(d->Permanent, permanent, 6);
        /* Told before any List can show the adapter, so BINDING never answers
         * for a binding whose name is still to come. */
        if (name) {
            copy(d->Name, name, WKN_WPA_NAME - 1);
            d->Name[WKN_WPA_NAME - 1] = 0;
        }
        /* A session whose adapter was withdrawn is given this one when its
         * permanent address is the same (section 3.3, "The session"). */
        for (i = 0; i < SESSIONS; ++i) {
            SESSION *s = &sessions[i];
            if (s->Used && s->Door < 0 && same6(s->Permanent, permanent)) {
                s->Door = door;
                d->Session = i + 1;
                /* a held session writes nothing to the binding it is given
                 * back until the client has resumed it (section 3.11) */
                if (s->Holding) s->Held = TRUE;
                WkWpaReturned(s->Pure, 0);
                takeAdmissionLocked(s, door);   /* a reset begun or failed on the new binding before it was told */
                wait = takeWaitLocked(s, FALSE);
                break;
            }
        }
    }
    KeReleaseSpinLock(&doorLock, old);
    completeWait(wait);
    if (door >= 0 && doors[door].Session) probeDoor(door);   /* its current address for the session's sends */
}

void WkNdisDoorWithdrawn(struct _WKN_ADAPTER *a)
{
    KIRQL old;
    int door;
    PIRP wait = NULL;
    KeAcquireSpinLock(&doorLock, &old);
    door = doorOfLocked(a);
    if (door >= 0) {
        if (doors[door].Session) {
            SESSION *s = &sessions[doors[door].Session - 1];
            s->Door = -1;
            WkWpaWithdrawn(s->Pure);
            wait = takeWaitLocked(s, FALSE);
        }
        zero(&doors[door], sizeof(doors[door]));
    }
    KeReleaseSpinLock(&doorLock, old);
    completeWait(wait);
}

static SESSION *sessionOfAdapterLocked(struct _WKN_ADAPTER *a)
{
    int door = doorOfLocked(a);
    if (door < 0 || !doors[door].Session) return NULL;
    return &sessions[doors[door].Session - 1];
}

void WkNdisDoorReceive(struct _WKN_ADAPTER *a, const UCHAR *frame, ULONG length)
{
    KIRQL old;
    SESSION *s;
    PIRP wait = NULL;
    if (!WkWpaIsEapol(frame, length)) return;
    KeAcquireSpinLock(&doorLock, &old);
    if ((s = sessionOfAdapterLocked(a)) != NULL) {
        WkWpaFrame(s->Pure, frame, length);
        wait = takeWaitLocked(s, FALSE);
    }
    KeReleaseSpinLock(&doorLock, old);
    completeWait(wait);
}

void WkNdisDoorStatus(struct _WKN_ADAPTER *a, ULONG status, const VOID *buffer, ULONG length)
{
    KIRQL old;
    SESSION *s;
    PIRP wait = NULL;
    KeAcquireSpinLock(&doorLock, &old);
    if ((s = sessionOfAdapterLocked(a)) != NULL) {
        WkWpaStatus(s->Pure, status, buffer, length);
        wait = takeWaitLocked(s, FALSE);
    }
    KeReleaseSpinLock(&doorLock, old);
    completeWait(wait);
}

void WkNdisDoorSendDone(PVOID cookie, ULONG generation, ULONG status)
{
    OP *op = cookie, *finish = NULL;
    SESSION *s;
    KIRQL old;
    KeAcquireSpinLock(&doorLock, &old);
    if ((s = sessionOfLocked(generation)) != NULL) {
        WkWpaSendSettled(s->Pure, op->Epoch, op->Sequence, status == WKN_SUCCESS);
        releaseHeldLocked(s, &finish);
    }
    KeReleaseSpinLock(&doorLock, old);
    ExFreePool(op);
    finishOps(finish);
}

void WkNdisDoorRequestDone(PVOID cookie, ULONG generation, ULONG status, const VOID *data, ULONG done, ULONG needed)
{
    OP *op = cookie, *finish = NULL;
    SESSION *s;
    KIRQL old;
    ULONG n = done < op->Length ? done : op->Length;
    op->Status = status;
    op->Done = done;
    op->Needed = needed;
    if (op->Kind != OP_SET && data && n) copy(op->Data, data, n);
    if (op->Kind == OP_PROBE) {
        DbgPrint("wknwpa: probe %08lx completed NDIS %08lx bytes %lu\n",
            (unsigned long)op->Oid, (unsigned long)status, (unsigned long)done);
        KeAcquireSpinLock(&doorLock, &old);
        if (doors[op->ProbeDoor].Probe == op) doors[op->ProbeDoor].Probe = NULL;
        KeReleaseSpinLock(&doorLock, old);
        KeSetEvent(&op->ProbeEvent, 0, FALSE);
        releaseProbe(op);
        return;
    }
    KeAcquireSpinLock(&doorLock, &old);
    if ((s = sessionOfLocked(generation)) != NULL) {
        BOOLEAN current = WkWpaRequestCurrent(s->Pure, &op->Req) ? TRUE : FALSE;
        WkWpaRequestSettled(s->Pure, &op->Req);
        push(&finish, op, current ? WKN_WPA_NDIS : WKN_WPA_EPOCH_ENDED);
        releaseHeldLocked(s, &finish);
    } else {
        push(&finish, op, WKN_WPA_ENDED);
    }
    KeReleaseSpinLock(&doorLock, old);
    finishOps(finish);
}

BOOLEAN WkNdisDoorCurrent(PVOID cookie, ULONG generation)
{
    OP *op = cookie;
    SESSION *s;
    KIRQL old;
    BOOLEAN current = TRUE;
    if (op->Kind == OP_PROBE) return TRUE;
    KeAcquireSpinLock(&doorLock, &old);
    s = sessionOfLocked(generation);
    if (!s || op->Expired) current = FALSE;
    else if (op->Kind == OP_SEND) current = WkWpaSendCurrent(s->Pure, op->Epoch) ? TRUE : FALSE;
    else current = WkWpaRequestCurrent(s->Pure, &op->Req) ? TRUE : FALSE;
    KeReleaseSpinLock(&doorLock, old);
    return current;
}

/* ------------------------------------------------------------ the controls */

static HANDLE_RECORD *handleOf(PIRP irp)
{
    PFILE_OBJECT f = IoGetCurrentIrpStackLocation(irp)->FileObject;
    return f ? f->FsContext : NULL;
}

/* The session of a handle of this kind, the door's lock held. */
static SESSION *sessionOfHandleLocked(HANDLE_RECORD *h, int kind)
{
    SESSION *s;
    if (!h || h->Kind != kind) return NULL;
    s = sessionOfLocked(h->Generation);
    return s && s - sessions == h->Session ? s : NULL;
}

static NTSTATUS doList(PIRP irp)
{
    WKN_WPA_LIST_REPLY *r = irp->AssociatedIrp.SystemBuffer;
    WKN_WPA_ADAPTER *out = (WKN_WPA_ADAPTER *)(r + 1);
    ULONG room = (outLength(irp) - sizeof(*r)) / sizeof(*out), total = 0, count = 0, number;
    KIRQL old;
    int i, pick;
    for (i = 0; i < DOORS; ++i) {
        BOOLEAN ask;
        KeAcquireSpinLock(&doorLock, &old);
        ask = doors[i].Adapter && (!doors[i].Probed || !doors[i].CurrentKnown || doors[i].Wireless == WKN_WPA_UNKNOWN);
        KeReleaseSpinLock(&doorLock, old);
        if (ask) probeDoor(i);
    }
    KeAcquireSpinLock(&doorLock, &old);
    /* In the order of their numbers. */
    for (number = 0;; number = doors[pick].Number + 1) {
        pick = -1;
        for (i = 0; i < DOORS; ++i)
            if (doors[i].Adapter && doors[i].Number >= number && (pick < 0 || doors[i].Number < doors[pick].Number))
                pick = i;
        if (pick < 0) break;
        ++total;
        if (count < room) {
            WKN_WPA_ADAPTER *e = &out[count++];
            zero(e, sizeof(*e));
            e->Number = doors[pick].Number;
            e->Wireless = doors[pick].Wireless;
            e->Flags = doors[pick].Session ? WKN_WPA_ADAPTER_SESSION : 0;
            copy(e->Permanent, doors[pick].Permanent, 6);
            copy(e->Current, doors[pick].Current, 6);
            copy(e->Description, doors[pick].Description, sizeof(e->Description));
        }
    }
    KeReleaseSpinLock(&doorLock, old);
    setReply(irp, WKN_WPA_OK, 0, 0, sizeof(*r) + count * sizeof(*out));
    r->Level = WKN_WPA_LEVEL;
    r->Total = total;
    r->Count = count;
    r->Reserved = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

/* BINDING: the interface GUID of one listed adapter's binding (section 3.11). */
static NTSTATUS doBinding(PIRP irp)
{
    WKN_WPA_BINDING_REPLY *r = irp->AssociatedIrp.SystemBuffer;
    ULONG number = ((WKN_WPA_BINDING_REQUEST *)irp->AssociatedIrp.SystemBuffer)->Adapter;
    char name[WKN_WPA_NAME];
    KIRQL old;
    ULONG result = WKN_WPA_NO_ADAPTER;
    int i;
    zero(name, sizeof(name));
    KeAcquireSpinLock(&doorLock, &old);
    for (i = 0; i < DOORS; ++i)
        if (doors[i].Adapter && doors[i].Number == number) {
            result = doors[i].Name[0] ? WKN_WPA_OK : WKN_WPA_REFUSED;
            copy(name, doors[i].Name, sizeof(name));
            break;
        }
    KeReleaseSpinLock(&doorLock, old);
    if (result != WKN_WPA_OK) {
        setReply(irp, result, 0, 0, sizeof(WKN_WPA_REPLY));
    } else {
        setReply(irp, WKN_WPA_OK, 0, 0, sizeof(*r));
        copy(r->Name, name, sizeof(r->Name));
    }
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static NTSTATUS doOpen(PIRP irp, HANDLE_RECORD *h)
{
    WKN_WPA_OPEN_REQUEST q = *(WKN_WPA_OPEN_REQUEST *)irp->AssociatedIrp.SystemBuffer;
    WKN_WPA_OPEN_REPLY *r = irp->AssociatedIrp.SystemBuffer;
    WKN_WPA_SESSION *pure;
    KIRQL old;
    int i, door = -1, slot = -1;
    ULONG result = WKN_WPA_OK;
    if (h->Kind != H_FRESH) return answer(irp, WKN_WPA_WRONG_HANDLE, 0);
    KeAcquireSpinLock(&doorLock, &old);
    for (i = 0; i < DOORS; ++i) if (doors[i].Adapter && doors[i].Number == q.Adapter) door = i;
    KeReleaseSpinLock(&doorLock, old);
    if (door < 0) return answer(irp, WKN_WPA_NO_ADAPTER, 0);
    probeDoor(door);
    pure = ExAllocatePoolWithTag(NonPagedPool, sizeof(*pure), TAG);
    if (!pure) return answer(irp, WKN_WPA_RESOURCES, 0);
    KeAcquireSpinLock(&doorLock, &old);
    if (!doors[door].Adapter || doors[door].Number != q.Adapter) result = WKN_WPA_NO_ADAPTER;
    else if (doors[door].Session) result = WKN_WPA_IN_USE;
    else if (!doors[door].CurrentKnown) result = WKN_WPA_NDIS;
    else {
        for (i = 0; i < SESSIONS; ++i) if (!sessions[i].Used) { slot = i; break; }
        if (slot < 0) result = WKN_WPA_RESOURCES;
    }
    if (result == WKN_WPA_OK) {
        SESSION *s = &sessions[slot];
        s->Used = TRUE;
        s->Holding = FALSE;
        s->Held = FALSE;
        if (!++nextGeneration) ++nextGeneration;          /* 0 is a probe's */
        s->Generation = nextGeneration;
        s->Door = door;
        s->OpenSerial = doors[door].Serial;
        copy(s->Permanent, doors[door].Permanent, 6);
        s->Control = IoGetCurrentIrpStackLocation(irp)->FileObject;
        s->Events = NULL;
        s->Wait = NULL;
        s->Pure = pure;
        pure = NULL;
        WkWpaSessionBegin(s->Pure, s->Generation, 0);
        takeAdmissionLocked(s, door);
        doors[door].Session = slot + 1;
        h->Kind = H_CONTROL;
        h->Session = slot;
        h->Generation = s->Generation;
        r->Token = s->Generation;
        copy(r->Current, doors[door].Current, 6);
        copy(r->Permanent, doors[door].Permanent, 6);
    }
    KeReleaseSpinLock(&doorLock, old);
    if (pure) ExFreePool(pure);
    if (result != WKN_WPA_OK) return answer(irp, result, 0);
    setReply(irp, WKN_WPA_OK, 0, 1, sizeof(*r));
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static NTSTATUS doAttach(PIRP irp, HANDLE_RECORD *h)
{
    ULONG token = ((WKN_WPA_ATTACH_REQUEST *)irp->AssociatedIrp.SystemBuffer)->Token;
    SESSION *s;
    KIRQL old;
    ULONG result = WKN_WPA_OK, epoch = 0;
    if (h->Kind != H_FRESH) return answer(irp, WKN_WPA_WRONG_HANDLE, 0);
    KeAcquireSpinLock(&doorLock, &old);
    s = sessionOfLocked(token);
    if (!s || s->Events) result = WKN_WPA_NO_SESSION;
    else {
        s->Events = IoGetCurrentIrpStackLocation(irp)->FileObject;
        h->Kind = H_EVENTS;
        h->Session = (int)(s - sessions);
        h->Generation = s->Generation;
        epoch = s->Pure->Epoch;
    }
    KeReleaseSpinLock(&doorLock, old);
    return answer(irp, result, epoch);
}

static NTSTATUS waitOid(PIRP irp, OP *op, ULONG epoch)
{
    LARGE_INTEGER timeout;
    KIRQL old;
    NTSTATUS waited;

    timeout.QuadPart = -(LONGLONG)WKN_WPA_SETUP_OID_MS * 10000;
    waited = KeWaitForSingleObject(&op->ProbeEvent, Executive, KernelMode, FALSE, &timeout);
    if (waited == STATUS_SUCCESS) {
        completeOid(irp, op);
        releaseProbe(op);
        return STATUS_SUCCESS;
    }
    KeAcquireSpinLock(&doorLock, &old);
    op->Expired = TRUE;
    KeReleaseSpinLock(&doorLock, old);
    releaseProbe(op);
    return answer(irp, WKN_WPA_TIMED_OUT, epoch);
}

static NTSTATUS doRequest(PIRP irp, HANDLE_RECORD *h, BOOLEAN set)
{
    WKN_WPA_OID_REQUEST q = *(WKN_WPA_OID_REQUEST *)irp->AssociatedIrp.SystemBuffer;
    OP *op, *finish = NULL;
    SESSION *s;
    KIRQL old;
    ULONG result, epoch = 0;
    BOOLEAN bounded = q.Reserved == WKN_WPA_OID_SETUP;
    if (!WkWpaOidAllowed(q.Oid, set)) return answer(irp, WKN_WPA_REFUSED, 0);
    if (q.Length > WKN_WPA_MAX_OID_DATA ||
        (set && inLength(irp) - sizeof(q) < q.Length) ||
        (!set && outLength(irp) - sizeof(WKN_WPA_OID_REPLY) < q.Length))
        return answer(irp, WKN_WPA_BAD_REQUEST, 0);
    op = newOp(set ? OP_SET : OP_QUERY, q.Length);
    if (!op) return answer(irp, WKN_WPA_RESOURCES, 0);
    op->Oid = q.Oid;
    if (bounded) {
        op->Bounded = TRUE;
        op->ProbeOwners = 2;
        KeInitializeEvent(&op->ProbeEvent, NotificationEvent, FALSE);
    }
    op->Epoch = q.Epoch;
    if (set) copy(op->Data, (PUCHAR)irp->AssociatedIrp.SystemBuffer + sizeof(q), q.Length);
    KeAcquireSpinLock(&doorLock, &old);
    s = sessionOfHandleLocked(h, H_CONTROL);
    if (!s) result = h->Kind == H_EVENTS ? WKN_WPA_WRONG_HANDLE : WKN_WPA_NO_SESSION;
    else {
        epoch = s->Pure->Epoch;
        result = WkWpaAdmit(s->Pure);
        if (result == WKN_WPA_OK && set && (s->Held || s->Door < 0)) result = WKN_WPA_WITHDRAWN;
        if (result == WKN_WPA_OK) {
            op->Generation = s->Generation;
            op->Serial = s->Door >= 0 ? doors[s->Door].Serial : 0;
            if (!bounded) {
                op->Irp = irp;
                IoMarkIrpPending(irp);       /* before the host may complete it */
            }
            result = WkWpaRequestPut(s->Pure, &op->Req, q.Epoch, set);
            if (result == WKN_WPA_OK) giveLocked(s, op, &finish);
            if (result == WKN_WPA_OK || result == WKN_WPA_HELD) result = WKN_WPA_HELD;
            else push(&finish, op, result);
        }
    }
    KeReleaseSpinLock(&doorLock, old);
    if (bounded && (result == WKN_WPA_HELD || finish)) {
        finishOps(finish);
        return waitOid(irp, op, epoch);
    }
    if (result == WKN_WPA_HELD) {
        finishOps(finish);
        return STATUS_PENDING;
    }
    if (op->Irp) {                       /* marked pending: answered through the operation */
        finishOps(finish);
        return STATUS_PENDING;
    }
    ExFreePool(op);
    return answer(irp, result, epoch);
}

static NTSTATUS doSend(PIRP irp, HANDLE_RECORD *h)
{
    WKN_WPA_SEND_REQUEST q = *(WKN_WPA_SEND_REQUEST *)irp->AssociatedIrp.SystemBuffer;
    WKN_WPA_SEND_REPLY *r = irp->AssociatedIrp.SystemBuffer;
    const UCHAR *frame = (const UCHAR *)irp->AssociatedIrp.SystemBuffer + sizeof(q);
    OP *op, *finish = NULL;
    SESSION *s;
    KIRQL old;
    ULONG result, epoch = 0, st = 0, sequence = 0;
    if (q.Length > WKN_WPA_MAX_FRAME || inLength(irp) - sizeof(q) < q.Length) return answer(irp, WKN_WPA_BAD_REQUEST, 0);
    op = newOp(OP_SEND, 0);
    if (!op) return answer(irp, WKN_WPA_RESOURCES, 0);
    KeAcquireSpinLock(&doorLock, &old);
    s = sessionOfHandleLocked(h, H_CONTROL);
    if (!s) result = h->Kind == H_EVENTS ? WKN_WPA_WRONG_HANDLE : WKN_WPA_NO_SESSION;
    else {
        epoch = s->Pure->Epoch;
        result = WkWpaAdmit(s->Pure);
        if (result == WKN_WPA_OK && (s->Door < 0 || !doors[s->Door].CurrentKnown || s->Held)) result = WKN_WPA_WITHDRAWN;
        if (result == WKN_WPA_OK) result = WkWpaCheckSend(frame, q.Length, doors[s->Door].Current);
        if (result == WKN_WPA_OK) result = WkWpaSendPut(s->Pure, q.Epoch, &sequence);
        if (result == WKN_WPA_OK) {
            op->Generation = s->Generation;
            op->Epoch = q.Epoch;
            op->Sequence = sequence;
            st = WkNdisDoorSend(doors[s->Door].Adapter, s->Generation, frame, q.Length, op);
            if (st != WKN_PENDING) {
                WkWpaSendSettled(s->Pure, q.Epoch, sequence, st == WKN_SUCCESS);
                releaseHeldLocked(s, &finish);
                if (st != WKN_SUCCESS) result = WKN_WPA_NDIS;
            } else {
                op = NULL;               /* the host's until WkNdisDoorSendDone */
            }
        }
    }
    KeReleaseSpinLock(&doorLock, old);
    if (op) ExFreePool(op);
    finishOps(finish);
    if (result != WKN_WPA_OK && result != WKN_WPA_NDIS) return answer(irp, result, epoch);
    setReply(irp, result, result == WKN_WPA_NDIS ? st : 0, epoch, sizeof(*r));
    r->Sequence = sequence;
    r->Reserved = 0;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

/* HOLDING and RESUME (section 3.11). */
static NTSTATUS doHolding(PIRP irp, HANDLE_RECORD *h)
{
    WKN_WPA_HOLDING_REPLY *r = irp->AssociatedIrp.SystemBuffer;
    WKN_WPA_HOLDING_REPLY out;
    SESSION *s;
    KIRQL old;
    ULONG result, epoch, serial;
    int pass, door;
    for (pass = 0;; ++pass) {
        result = WKN_WPA_OK;
        epoch = 0;
        door = -1;
        serial = 0;
        zero(&out, sizeof(out));
        KeAcquireSpinLock(&doorLock, &old);
        s = sessionOfHandleLocked(h, H_CONTROL);
        if (!s) result = h->Kind == H_EVENTS ? WKN_WPA_WRONG_HANDLE : WKN_WPA_NO_SESSION;
        else {
            epoch = s->Pure->Epoch;
            /* given back another binding before it first asked: held, as a
             * return after it asked would have held it */
            if (!pass) {
                if (!s->Holding && s->Door >= 0 && doors[s->Door].Serial != s->OpenSerial) s->Held = TRUE;
                s->Holding = TRUE;
            }
            if (s->Door < 0) result = WKN_WPA_WITHDRAWN;
            /* the address it would send from not known yet: the binding stays
             * held, the address is asked once more, and the client asks again */
            else if (!doors[s->Door].CurrentKnown) {
                result = WKN_WPA_PROBING;
                door = s->Door;
                serial = doors[door].Serial;
            } else {
                DOOR *d = &doors[s->Door];
                out.Adapter = d->Number;
                out.Generation = d->Serial;
                out.Flags = s->Held ? WKN_WPA_HOLDING_HELD : 0;
                copy(out.Current, d->Current, 6);
                copy(out.Name, d->Name, sizeof(out.Name));
            }
        }
        KeReleaseSpinLock(&doorLock, old);
        if (result != WKN_WPA_PROBING || pass) break;
        /* One bounded probe of the binding's current address, outside the
         * lock (PASSIVE_LEVEL); probeDoorAt submits it, and keeps its answer,
         * only while the binding still has that serial; the session is read
         * again either way. */
        probeDoorAt(door, serial);
    }
    if (result != WKN_WPA_OK) return answer(irp, result, epoch);
    copy(r, &out, sizeof(out));
    setReply(irp, WKN_WPA_OK, 0, epoch, sizeof(*r));
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static NTSTATUS doResume(PIRP irp, HANDLE_RECORD *h)
{
    ULONG generation = ((WKN_WPA_RESUME_REQUEST *)irp->AssociatedIrp.SystemBuffer)->Generation;
    SESSION *s;
    KIRQL old;
    ULONG result = WKN_WPA_OK, epoch = 0;
    KeAcquireSpinLock(&doorLock, &old);
    s = sessionOfHandleLocked(h, H_CONTROL);
    if (!s) result = h->Kind == H_EVENTS ? WKN_WPA_WRONG_HANDLE : WKN_WPA_NO_SESSION;
    else {
        epoch = s->Pure->Epoch;
        /* only the binding the client asked about, still the session's */
        if (s->Door < 0 || !generation || doors[s->Door].Serial != generation) result = WKN_WPA_WITHDRAWN;
        else if (!doors[s->Door].CurrentKnown) result = WKN_WPA_PROBING;
        else s->Held = FALSE;
    }
    KeReleaseSpinLock(&doorLock, old);
    return answer(irp, result, epoch);
}

static NTSTATUS doEpoch(PIRP irp, HANDLE_RECORD *h)
{
    OP *finish = NULL;
    WKN_WPA_REQ *failed = NULL;
    SESSION *s;
    KIRQL old;
    ULONG result = WKN_WPA_OK, epoch = 0;
    KeAcquireSpinLock(&doorLock, &old);
    s = sessionOfHandleLocked(h, H_CONTROL);
    if (!s) result = h->Kind == H_EVENTS ? WKN_WPA_WRONG_HANDLE : WKN_WPA_NO_SESSION;
    else epoch = WkWpaNewEpoch(s->Pure, &failed);
    while (failed) {
        OP *op = (OP *)failed;
        failed = failed->Next;
        push(&finish, op, WKN_WPA_EPOCH_ENDED);
    }
    /* In the same hold: the old epoch's requests queued in the host and not
     * yet given fail now too (question 491), each settled as given. */
    if (s) purgeLocked(s, &finish, WKN_WPA_EPOCH_ENDED);
    KeReleaseSpinLock(&doorLock, old);
    finishOps(finish);
    return answer(irp, result, epoch);
}

static NTSTATUS doWait(PIRP irp, HANDLE_RECORD *h)
{
    SESSION *s;
    KIRQL old, irql;
    PIRP now = NULL;
    ULONG result = WKN_WPA_OK;
    if (outLength(irp) < WKN_WPA_EVENT_MAX) return completeIrp(irp, STATUS_INVALID_PARAMETER_);
    IoAcquireCancelSpinLock(&irql);
    if (irp->Cancel) {
        IoReleaseCancelSpinLock(irql);
        return completeIrp(irp, STATUS_CANCELLED_);
    }
    KeAcquireSpinLock(&doorLock, &old);
    s = sessionOfHandleLocked(h, H_EVENTS);
    if (!s) result = h->Kind == H_CONTROL ? WKN_WPA_WRONG_HANDLE : WKN_WPA_ENDED;
    else if (s->Wait) result = WKN_WPA_NONE;             /* one Wait at a time */
    else {
        LARGE_INTEGER due;
        s->Wait = irp;
        ++s->WaitSerial;
        irp->Tail.Overlay.DriverContext[0] = (PVOID)(ULONG_PTR)s->WaitSerial;
        IoMarkIrpPending(irp);
        irp->CancelRoutine = cancelWait;
        now = takeWaitLocked(s, FALSE);
        if (!now) {
            s->WaitDue = now100ns() + (LONGLONG)WKN_WPA_WAIT_MS * 10000;
            due.QuadPart = -(LONGLONG)WKN_WPA_WAIT_MS * 10000;
            KeSetTimer(&s->Timer, due, &s->Dpc);
        }
    }
    KeReleaseSpinLock(&doorLock, old);
    IoReleaseCancelSpinLock(irql);
    if (result != WKN_WPA_OK) {
        WKN_WPA_EVENT *e = irp->AssociatedIrp.SystemBuffer;
        zero(e, sizeof(*e));
        setReply(irp, result, 0, 0, sizeof(*e));
        IoCompleteRequest(irp, IO_NO_INCREMENT);
        return STATUS_SUCCESS;
    }
    completeWait(now);
    return STATUS_PENDING;
}

/* The control handle's cleanup ends its session: what it holds is answered
 * "ended", its Wait too; what the host holds is answered when it ends. */
static void endSession(HANDLE_RECORD *h)
{
    OP *finish = NULL;
    WKN_WPA_REQ *held;
    WKN_WPA_SESSION *pure = NULL;
    SESSION *s;
    KIRQL old;
    PIRP wait = NULL;
    KeAcquireSpinLock(&doorLock, &old);
    s = sessionOfHandleLocked(h, H_CONTROL);
    if (s) {
        held = WkWpaSessionEnd(s->Pure);
        while (held) {
            OP *op = (OP *)held;
            held = held->Next;
            push(&finish, op, WKN_WPA_ENDED);
        }
        purgeLocked(s, &finish, WKN_WPA_ENDED);
        wait = takeWaitLocked(s, TRUE);   /* the session ended: Result "ended" */
        if (s->Door >= 0) doors[s->Door].Session = 0;
        pure = s->Pure;
        s->Pure = NULL;
        s->Used = FALSE;                  /* its Generation is kept: no late completion matches a later one */
        s->Control = s->Events = NULL;
    }
    KeReleaseSpinLock(&doorLock, old);
    completeWait(wait);
    finishOps(finish);
    if (pure) ExFreePool(pure);
}

static void endEvents(HANDLE_RECORD *h)
{
    SESSION *s;
    KIRQL old;
    PIRP wait = NULL;
    KeAcquireSpinLock(&doorLock, &old);
    s = sessionOfHandleLocked(h, H_EVENTS);
    if (s) {
        wait = s->Wait ? s->Wait : NULL;
        if (wait) {
            s->Wait = NULL;
            KeCancelTimer(&s->Timer);
            zero(wait->AssociatedIrp.SystemBuffer, sizeof(WKN_WPA_EVENT));
            ((WKN_WPA_EVENT *)wait->AssociatedIrp.SystemBuffer)->Reply.Result = WKN_WPA_ENDED;
        }
        s->Events = NULL;
    }
    KeReleaseSpinLock(&doorLock, old);
    completeWait(wait);
}

/* The smallest input and output of each control. */
static BOOLEAN sized(PIRP irp, ULONG code)
{
    ULONG in = inLength(irp), out = outLength(irp);
    switch (code) {
    case WKN_WPA_LIST: return out >= sizeof(WKN_WPA_LIST_REPLY);
    case WKN_WPA_OPEN: return in >= sizeof(WKN_WPA_OPEN_REQUEST) && out >= sizeof(WKN_WPA_OPEN_REPLY);
    case WKN_WPA_ATTACH: return in >= sizeof(WKN_WPA_ATTACH_REQUEST) && out >= sizeof(WKN_WPA_REPLY);
    case WKN_WPA_QUERY:
    case WKN_WPA_SET: return in >= sizeof(WKN_WPA_OID_REQUEST) && out >= sizeof(WKN_WPA_OID_REPLY);
    case WKN_WPA_SEND: return in >= sizeof(WKN_WPA_SEND_REQUEST) && out >= sizeof(WKN_WPA_SEND_REPLY);
    case WKN_WPA_WAIT: return out >= sizeof(WKN_WPA_EVENT);
    case WKN_WPA_EPOCH: return out >= sizeof(WKN_WPA_REPLY);
    case WKN_WPA_BINDING: return in >= sizeof(WKN_WPA_BINDING_REQUEST) && out >= sizeof(WKN_WPA_BINDING_REPLY);
    case WKN_WPA_HOLDING: return out >= sizeof(WKN_WPA_HOLDING_REPLY);
    case WKN_WPA_RESUME: return in >= sizeof(WKN_WPA_RESUME_REQUEST) && out >= sizeof(WKN_WPA_REPLY);
    default: return FALSE;
    }
}

static NTSTATUS NTAPI doorCreate(PDEVICE_OBJECT device, PIRP irp)
{
    PFILE_OBJECT f = IoGetCurrentIrpStackLocation(irp)->FileObject;
    HANDLE_RECORD *h;
    LUID tcb;
    BOOLEAN allowed;
    NTSTATUS status;
    (void)device;
    /* Question 388: on the NT family only a caller with SeTcbPrivilege
     * (LocalSystem, the service's account) reaches the radio; WINWDM.386's
     * routine answers yes on Windows 95. */
    tcb.LowPart = SE_TCB_PRIVILEGE;
    tcb.HighPart = 0;
    allowed = irp->RequestorMode != UserMode || SeSinglePrivilegeCheck(tcb, UserMode);
    if (!allowed) status = STATUS_PRIVILEGE_NOT_HELD_;
    else if (!f) status = STATUS_INVALID_PARAMETER_;
    else {
        h = ExAllocatePoolWithTag(NonPagedPool, sizeof(*h), TAG);
        if (!h) status = STATUS_INSUFFICIENT_RESOURCES;
        else {
            h->Kind = H_FRESH;
            h->Session = -1;
            h->Generation = 0;
            f->FsContext = h;
            irp->IoStatus.Information = 0;
            status = STATUS_SUCCESS;
        }
    }
    DbgPrint("wknwpa: create mode %u SeTcbPrivilege allowed %u NTSTATUS %08lx\n",
        (unsigned)irp->RequestorMode, (unsigned)allowed, (unsigned long)(ULONG)status);
    return completeIrp(irp, status);
}

static NTSTATUS NTAPI doorCleanup(PDEVICE_OBJECT device, PIRP irp)
{
    HANDLE_RECORD *h = handleOf(irp);
    (void)device;
    if (h && h->Kind == H_CONTROL) endSession(h);
    else if (h && h->Kind == H_EVENTS) endEvents(h);
    irp->IoStatus.Information = 0;
    return completeIrp(irp, STATUS_SUCCESS);
}

static NTSTATUS NTAPI doorClose(PDEVICE_OBJECT device, PIRP irp)
{
    PFILE_OBJECT f = IoGetCurrentIrpStackLocation(irp)->FileObject;
    (void)device;
    if (f && f->FsContext) {
        ExFreePool(f->FsContext);
        f->FsContext = NULL;
    }
    irp->IoStatus.Information = 0;
    return completeIrp(irp, STATUS_SUCCESS);
}

static NTSTATUS NTAPI doorControl(PDEVICE_OBJECT device, PIRP irp)
{
    ULONG code = IoGetCurrentIrpStackLocation(irp)->Parameters.DeviceIoControl.IoControlCode;
    HANDLE_RECORD *h = handleOf(irp);
    (void)device;
    DbgPrint("wknwpa: %s entry handle kind %d\n", controlName(code), h ? h->Kind : -1);
    if (!h || !irp->AssociatedIrp.SystemBuffer || !sized(irp, code)) {
        DbgPrint("wknwpa: %s return NTSTATUS %08lx\n", controlName(code), (unsigned long)(ULONG)STATUS_INVALID_PARAMETER_);
        return completeIrp(irp, STATUS_INVALID_PARAMETER_);
    }
    switch (code) {
    case WKN_WPA_LIST: return doList(irp);
    case WKN_WPA_OPEN: return doOpen(irp, h);
    case WKN_WPA_ATTACH: return doAttach(irp, h);
    case WKN_WPA_QUERY: return doRequest(irp, h, FALSE);
    case WKN_WPA_SET: return doRequest(irp, h, TRUE);
    case WKN_WPA_SEND: return doSend(irp, h);
    case WKN_WPA_WAIT: return doWait(irp, h);
    case WKN_WPA_BINDING: return doBinding(irp);
    case WKN_WPA_HOLDING: return doHolding(irp, h);
    case WKN_WPA_RESUME: return doResume(irp, h);
    default: return doEpoch(irp, h);
    }
}

#ifdef WKN_DOOR_TEST
/* The host test's way to the last serials. */
void WkNdisDoorTestSerial(ULONG next)
{
    nextSerial = next;
}
#endif

#ifdef WKN_DOOR_PROTOCOL
/* WKNWPAP.SYS (wknwpap.c): the device is the protocol driver's own,
 * \Device\WkNdisWpa with the link WKNWPA, made by the system's
 * IoCreateDevice and IoCreateSymbolicLink, its driver object's dispatch
 * routines the door's. */
BOOLEAN WkNdisDoorMake(PVOID driverObject)
{
    PDRIVER_OBJECT driver = driverObject;
    UNICODE_STRING name;
    PDEVICE_OBJECT device;
    unsigned i;
    if (made) return TRUE;
    if (!timersReady) {
        timersReady = TRUE;
        for (i = 0; i < SESSIONS; ++i) {
            KeInitializeTimer(&sessions[i].Timer);
            KeInitializeDpc(&sessions[i].Dpc, waitTimeout, &sessions[i]);
        }
    }
    driver->MajorFunction[IRP_MJ_CREATE] = doorCreate;
    driver->MajorFunction[IRP_MJ_CLEANUP] = doorCleanup;
    driver->MajorFunction[IRP_MJ_CLOSE] = doorClose;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = doorControl;
    RtlInitUnicodeString(&name, L"\\Device\\WkNdisWpa");
    RtlInitUnicodeString(&doorLink, L"\\DosDevices\\WKNWPA");
    if (!NT_SUCCESS(IoCreateDevice(driver, 0, &name, FILE_DEVICE_NETWORK, 0, FALSE, &device))) {
        DbgPrint("wknwpap: the supplicant's door not made\n");
        return FALSE;
    }
    if (!NT_SUCCESS(IoCreateSymbolicLink(&doorLink, &name))) {
        DbgPrint("wknwpap: the door's link not made\n");
        IoDeleteDevice(device);
        return FALSE;
    }
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    doorDevice = device;
    made = TRUE;
    return TRUE;
}

void WkNdisDoorUnmake(void)
{
    if (!made) return;
    IoDeleteSymbolicLink(&doorLink);
    IoDeleteDevice(doorDevice);
    doorDevice = NULL;
    made = FALSE;
}
#else
BOOLEAN WkNdisDoorMake(PVOID wrapper)
{
    static PDRIVER_DISPATCH major[IRP_MJ_MAXIMUM_FUNCTION + 1];
    UNICODE_STRING name, link;
    PDEVICE_OBJECT device;
    PVOID handle;
    unsigned i;
    ULONG status;
    if (made) return TRUE;
    if (!timersReady) {
        timersReady = TRUE;
        for (i = 0; i < SESSIONS; ++i) {
            KeInitializeTimer(&sessions[i].Timer);
            KeInitializeDpc(&sessions[i].Dpc, waitTimeout, &sessions[i]);
        }
    }
    major[IRP_MJ_CREATE] = doorCreate;
    major[IRP_MJ_CLEANUP] = doorCleanup;
    major[IRP_MJ_CLOSE] = doorClose;
    major[IRP_MJ_DEVICE_CONTROL] = doorControl;
    RtlInitUnicodeString(&name, L"\\Device\\WkNdisWpa");
    RtlInitUnicodeString(&link, L"\\DosDevices\\WKNWPA");
    /* Not made, the door is asked again at the next miniport's registration
     * or route A adapter; the host serves its translators either way. */
    status = WkNdisHostDevice(wrapper, &name, &link, major, &device, &handle);
    if (status != WKN_SUCCESS) {
        DbgPrint("wkndis: the supplicant's door not made (%08lx)\n", (unsigned long)status);
        return FALSE;
    }
    DbgPrint("wkndis: WKNWPA device and link ready\n");
    made = TRUE;
    return TRUE;
}
#endif

void WkNdisDoorLost(struct _WKN_ADAPTER *a, BOOLEAN frame)
{
    KIRQL old;
    SESSION *s;
    PIRP wait = NULL;
    KeAcquireSpinLock(&doorLock, &old);
    if ((s = sessionOfAdapterLocked(a)) != NULL) {
        WkWpaLost(s->Pure, frame);
        wait = takeWaitLocked(s, FALSE);
    }
    KeReleaseSpinLock(&doorLock, old);
    completeWait(wait);
}
