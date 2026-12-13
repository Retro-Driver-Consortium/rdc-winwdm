/* WKNWPA.VXD, the supplicant's door on Windows 98 first edition, SE and ME
 * (design record 0036, sections 3.2 and 3.3; questions 480 and 492): an
 * NDIS 3.1 protocol VxD of the Windows 98 DDK's packet sample's form, bound
 * to each 802.3 adapter that answers an 802.11 OID, with the controls of
 * include/wknwpaif.h through W32_DEVICEIOCONTROL on \\.\WKNWPA.VXD. The
 * session's rules are wknwpa.c's; this file holds the bindings, the sessions,
 * the handles and the operations, and carries the controls under the VxD
 * transport: each control synchronous, its input copied into the VxD's own
 * buffer and its output copied back before it returns, so that no program
 * address is kept; a pending NdisRequest or NdisSend blocks the caller on a
 * semaphore for at most WKN_WPA_VXD_TIMEOUT_MS (a set for at most
 * WKN_WPA_VXD_SET_TIMEOUT_MS, beyond the NDIS 6 face's held SSID set), then
 * answers "timed out", its record kept until NDIS completes it and then
 * freed, its answer never copied anywhere; a Wait blocks for at most
 * WKN_WPA_WAIT_MS; DIOC_CLOSEHANDLE of the control handle ends the session
 * and wakes every thread blocked on it with "ended".
 *
 * Contexts and the lock. The one lock is interrupts off (WkvLock), on one
 * processor. NDIS is never called with it held: a deserialized miniport may
 * complete inside the call, and the completion takes it. The contexts NDIS
 * calls a protocol's handlers in are not documented for these systems, so a
 * completion, receive, status or unbind handler only updates the records
 * under the lock and schedules the door's global event (the bind handler
 * also opens the adapter, with no lock held) (Schedule_Global_Event, an asynchronous service); the
 * semaphores are signalled, the held requests given, the binding's own steps
 * run and the records freed by drain(), from that event or from a control's
 * own thread, never from a handler. A blocked caller's WAITER is on its own
 * stack: whoever wakes it does so once (Signalled), through the wake list,
 * and the caller reads its own WAITER after the wake, touching its operation
 * only when that is settled and so its own again (Done).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>                      /* offsetof: a header only, no run time */
#include "wknwpav.h"
#include "ndispure.h"

#ifdef WKNWPA_TRACE
#include <stdarg.h>

void WKV_CDECL WkvTraceWrite(const char *line);

/* Each # in a literal takes an unsigned long and prints eight hex digits. */
static void traceLine(const char *format, ...)
{
    static const char digits[] = "0123456789abcdef";
    const char *prefix = "WKNWPAT: ";
    char line[128], *out = line;
    va_list args;
    while (*prefix) *out++ = *prefix++;
    va_start(args, format);
    while (*format && out < line + sizeof(line) - 2) {
        if (*format == '#') {
            unsigned long value = va_arg(args, unsigned long);
            int bit;
            if (out > line + sizeof(line) - 10) break;
            for (bit = 28; bit >= 0; bit -= 4) *out++ = digits[(value >> bit) & 15];
        } else {
            *out++ = *format;
        }
        ++format;
    }
    va_end(args);
    *out++ = '\n';
    *out = 0;
    WkvTraceWrite(line);
}
#define TRACE(args) traceLine args
#else
#define TRACE(args) ((void)0)
#endif

#define BINDINGS ((int)WKN_WPA_MAX_ADAPTERS)
#define SESSIONS ((int)WKN_WPA_MAX_ADAPTERS)
#define HANDLES (2 * SESSIONS + 8)
#define LOOKAHEAD 512UL                  /* preferred lookahead for EAPOL */
#define POOL 64                          /* packet and buffer descriptors */
#define OWN_DATA 128                     /* the largest answer the binding asks for itself */
#define OID_GEN_MAXIMUM_LOOKAHEAD 0x00010105UL
#define OID_GEN_CURRENT_PACKET_FILTER 0x0001010EUL
#define OID_GEN_CURRENT_LOOKAHEAD 0x0001010FUL
#define NDIS_PACKET_TYPE_DIRECTED 0x00000001UL
#define NDIS_MEDIUM_802_3 0UL
/* The largest buffers a control copies in and out. */
#define MAX_IN (sizeof(WKN_WPA_OID_REQUEST) + WKN_WPA_MAX_OID_DATA)
#define MAX_OUT (sizeof(WKN_WPA_OID_REPLY) + WKN_WPA_MAX_OID_DATA)

static void zero(void *p, unsigned long n) { unsigned char *b = p; while (n--) *b++ = 0; }
static void copy(void *d, const void *s, unsigned long n)
{
    unsigned char *a = d;
    const unsigned char *b = s;
    while (n--) *a++ = *b++;
}
static int same6(const unsigned char *a, const unsigned char *b)
{
    unsigned i;
    for (i = 0; i < 6; ++i) if (a[i] != b[i]) return 0;
    return 1;
}

/* ------------------------------------------------------------ records */

/* A caller blocked in a control, on its own stack. */
typedef struct _WAITER {
    struct _WAITER *Next;                /* in the wake list */
    unsigned long Semaphore;
    unsigned long TimeOut;               /* its handle, 0 once run or none */
    int Signalled;                       /* its one signal is due or given */
    int Fired, TimedOut;
    int Done;                            /* its operation settled, the caller's again */
    int Ended;                           /* its session ended: its operation is not its own */
} WAITER;

/* One operation: a query or a set of a session (held in it, waiting to be
 * given, or with NDIS), a send, a request of the binding's own while it
 * binds, or a probe a control asks again later. */
enum { OP_QUERY, OP_SET, OP_SEND, OP_OWN, OP_PROBE };
typedef struct _OP {
    WKN_WPA_REQ Req;                     /* first: a held request is its operation */
    struct _OP *Next;                    /* in its binding's list of those with NDIS */
    struct _OP *Work;                    /* in the give or the free list */
    int Kind;
    int Binding;                         /* the binding it was given on, -1 before */
    unsigned long Generation;            /* its session's, 0 for the binding's own */
    unsigned long Epoch, Sequence;
    WAITER *Waiter;                      /* 0 once detached: then whoever settles it frees it */
    int Abandoned;                       /* its caller timed out before it was given */
    unsigned long Result, Status, Done, Needed;
    WKV_REQUEST Request;
    void *Packet, *Buffer;
    unsigned long Oid, Length;
    unsigned char Data[1];               /* Length bytes */
} OP;

/* A binding's states. */
enum { B_FREE, B_OPENING, B_OPENED, B_SETUP, B_LIVE, B_CLOSING };
/* The binding's own steps while it binds (section 3.3, "List"): its
 * permanent address, whether it is an 802.11 adapter, its current address
 * and name, the maximum lookahead, then its lookahead and filter sets. */
enum { S_PERMANENT, S_BSSID, S_SSID, S_CURRENT, S_DESCRIPTION,
       S_MAXLOOK, S_LOOKAHEAD, S_FILTER, S_DONE, S_FAIL };
/* What a live binding asks again (section 3.3, "List": unknown is asked
 * again later), from drain, with no caller waiting on it. */
enum { P_NONE, P_CURRENT, P_BSSID, P_SSID };

typedef struct {
    int State;
    WKV_HANDLE Handle, BindContext, UnbindContext;
    WKV_STATUS OpenStatus, Failure;
    int Work;                            /* drain has a step of it to run */
    int Step;
    unsigned long Lookahead;
#ifdef WKNWPA_TRACE
    int TraceStep;
#endif
    int Bound;                           /* NdisCompleteBindAdapter told success */
    int CloseIssued, CloseDone;
    int Calls;                           /* threads inside an NDIS call on it */
    OP *Out;                             /* its operations with NDIS */
    unsigned long Number;
    unsigned char Permanent[6], Current[6];
    int CurrentKnown;
    unsigned long Wireless;
    char Description[WKN_WPA_DESCRIPTION];
    int Session;                         /* index + 1, 0 when none */
    int InReset, ResetDead;              /* a failed reset: closed until a new binding */
    int Probe, ProbeOut;                 /* the step asked again (P_), and whether it is with NDIS */
    unsigned long ProbeFirst;            /* the BSSID's answer while the SSID is asked again */
} BINDING;

typedef struct {
    int Used;
    unsigned long Generation;
    int Binding;                         /* -1 while its adapter is withdrawn */
    unsigned char Permanent[6];
    int Events;                          /* an event handle is attached */
    WAITER *Wait;                        /* the event handle's blocked Wait */
    WKN_WPA_SESSION *Pure;
} SESSION;

/* A handle's record, made by Open or Attach; a handle with none is fresh. */
enum { H_CONTROL = 1, H_EVENTS };
typedef struct {
    int Kind;                            /* 0: the record is free */
    unsigned long Device, Process;       /* DIOCParams' hDevice and tagProcess */
    int Session;
    unsigned long Generation;
} HANDLE_RECORD;

static BINDING bindings[BINDINGS];
static SESSION sessions[SESSIONS];
static HANDLE_RECORD handles[HANDLES];
static WKV_HANDLE protocol, packetPool, bufferPool;
static unsigned long nextGeneration, nextNumber;
static WAITER *wakeHead;
static OP *giveHead, *giveTail, *freeHead;
static int eventPending, draining, started, startResult;
static unsigned char rxFrame[WKN_WPA_MAX_FRAME];   /* under the lock */

/* ------------------------------------------------------------ the work lists, the lock held */

static void kickLocked(void)
{
    if (!eventPending) {
        eventPending = 1;
        WkvScheduleEvent();
    }
}

static void wakeLocked(WAITER *w)
{
    if (w->Signalled) return;
    w->Signalled = 1;
    w->Next = wakeHead;
    wakeHead = w;
    kickLocked();
}

/* An operation's answer is known: its caller woken to take it, or, with no
 * caller, the record freed by drain. */
static void finishLocked(OP *op, unsigned long result)
{
    op->Result = result;
    if (op->Waiter) {
        op->Waiter->Done = 1;
        wakeLocked(op->Waiter);
    } else {
        op->Work = freeHead;
        freeHead = op;
        kickLocked();
    }
}

static void giveLaterLocked(OP *op)
{
    op->Work = 0;
    if (giveTail) giveTail->Work = op; else giveHead = op;
    giveTail = op;
    kickLocked();
}

static SESSION *sessionOfLocked(unsigned long generation)
{
    int i;
    if (!generation) return 0;
    for (i = 0; i < SESSIONS; ++i)
        if (sessions[i].Used && sessions[i].Generation == generation) return &sessions[i];
    return 0;
}

/* The held requests whose turn has come: to be given, or answered. */
static void releaseHeldLocked(SESSION *s)
{
    WKN_WPA_REQ *r;
    unsigned long result;
    while ((r = WkWpaNextHeld(s->Pure, &result)) != 0) {
        OP *op = (OP *)r;
        if (result == WKN_WPA_OK) giveLaterLocked(op);
        else finishLocked(op, result);
    }
}

/* The session's requests waiting in the give list, not yet given to NDIS,
 * answered with result at once (question 491), each settled as given. */
static void purgeLocked(SESSION *s, unsigned long result)
{
    OP **at = &giveHead, *op;
    giveTail = 0;
    while ((op = *at) != 0) {
        if (op->Generation == s->Generation) {
            *at = op->Work;
            WkWpaRequestSettled(s->Pure, &op->Req);
            finishLocked(op, result);
        } else {
            giveTail = op;
            at = &op->Work;
        }
    }
}

static void wakeWaitLocked(SESSION *s)
{
    if (s->Wait && WkWpaEventReady(s->Pure)) wakeLocked(s->Wait);
}

static void outAddLocked(BINDING *b, OP *op)
{
    op->Next = b->Out;
    b->Out = op;
}

/* Takes op out of b's list of operations with NDIS; 0 when it is not there. */
static int outTakeLocked(BINDING *b, OP *op)
{
    OP **at;
    for (at = &b->Out; *at; at = &(*at)->Next)
        if (*at == op) {
            *at = op->Next;
            op->Next = 0;
            return 1;
        }
    return 0;
}

static void ownDoneLocked(BINDING *b, OP *op);

/* A request's end with NDIS's status, its record out of the binding's list. */
static void requestSettledLocked(OP *op, WKV_STATUS status)
{
    SESSION *s;
    op->Status = status;
    op->Done = op->Request.BytesDone;
    op->Needed = op->Request.BytesNeeded;
    if (op->Kind == OP_OWN) {
        ownDoneLocked(&bindings[op->Binding], op);
        finishLocked(op, WKN_WPA_NDIS);
        return;
    }
    if (op->Kind == OP_PROBE) {
        BINDING *b = &bindings[op->Binding];
        unsigned long done = op->Done < op->Length ? op->Done : op->Length, w;
        b->ProbeOut = 0;
        if (b->State == B_LIVE && b->Probe == P_CURRENT) {
            if (status == WKN_SUCCESS && done == 6) {
                copy(b->Current, op->Data, 6);
                b->CurrentKnown = 1;
            }
            b->Probe = b->Wireless == WKN_WPA_UNKNOWN ? P_BSSID : P_NONE;
        } else if (b->State == B_LIVE && b->Probe == P_BSSID) {
            w = WkWpaWireless(WKN_OID_802_11_BSSID, status, op->Done);
            if (w == WKN_WPA_YES) {
                b->Wireless = w;
                b->Probe = P_NONE;
            } else {
                b->ProbeFirst = w;
                b->Probe = P_SSID;
            }
        } else if (b->State == B_LIVE && b->Probe == P_SSID) {
            w = WkWpaWireless(WKN_OID_802_11_SSID, status, op->Done);
            if (w == WKN_WPA_NO && b->ProbeFirst != WKN_WPA_NO) w = WKN_WPA_UNKNOWN;
            b->Wireless = w;
            b->Probe = P_NONE;
        } else {
            b->Probe = P_NONE;
        }
        if (b->Probe != P_NONE) b->Work = 1;
        finishLocked(op, WKN_WPA_NDIS);
        return;
    }
    s = sessionOfLocked(op->Generation);
    if (!s) {
        finishLocked(op, WKN_WPA_ENDED);
        return;
    }
    {
        int current = WkWpaRequestCurrent(s->Pure, &op->Req);
        WkWpaRequestSettled(s->Pure, &op->Req);
        finishLocked(op, current ? WKN_WPA_NDIS : WKN_WPA_EPOCH_ENDED);
    }
    releaseHeldLocked(s);
}

/* A send's end with NDIS's status (its handler's return or its completion). */
static void sendSettledLocked(OP *op, WKV_STATUS status)
{
    SESSION *s = sessionOfLocked(op->Generation);
    op->Status = status;
    if (s) {
        WkWpaSendSettled(s->Pure, op->Epoch, op->Sequence, status == WKN_SUCCESS);
        releaseHeldLocked(s);
        finishLocked(op, status == WKN_SUCCESS ? WKN_WPA_OK : WKN_WPA_NDIS);
    } else {
        finishLocked(op, WKN_WPA_ENDED);
    }
}

/* ------------------------------------------------------------ operations */

static OP *newOp(int kind, unsigned long length)
{
    OP *op = WkvHeapAllocate((unsigned long)offsetof(OP, Data) + length + 4, WKV_HEAPZEROINIT);
    if (op) {
        op->Kind = kind;
        op->Binding = -1;
        op->Length = length;
    }
    return op;
}

/* A packet goes back reinitialised, its chain emptied, as the DDK's packet
 * sample frees its own (vxd/WRITE.C, PacketSendComplete); the buffer is
 * freed on its own. */
static void freeOp(OP *op)
{
    if (op->Packet) {
        NdisReinitializePacket(op->Packet);
        NdisFreePacket(op->Packet);
    }
    if (op->Buffer) NdisFreeBuffer(op->Buffer);
    WkvHeapFree(op, 0);
}

static void fillRequest(OP *op, int set, unsigned long oid)
{
    op->Request.RequestType = set ? WKV_REQUEST_SET : WKV_REQUEST_QUERY;
    op->Request.Oid = oid;
    op->Request.InformationBuffer = op->Data;
    op->Request.InformationBufferLength = op->Length;
}

/* Gives a request to NDIS on binding index; no lock held. */
static void issueRequest(int index, OP *op)
{
    BINDING *b = &bindings[index];
    WKV_STATUS st;
    unsigned long flags;
    NdisRequest(&st, b->Handle, &op->Request);
    flags = WkvLock();
    --b->Calls;
    if (st != WKN_PENDING && outTakeLocked(b, op)) requestSettledLocked(op, st);
    if (b->State == B_CLOSING) { b->Work = 1; kickLocked(); }
    WkvUnlock(flags);
}

/* A session's request from the give list, no lock held: given, or answered
 * when its session, its epoch or its adapter has gone meanwhile. */
static void giveSessionRequest(OP *op)
{
    unsigned long flags = WkvLock(), admit = WKN_WPA_OK;
    SESSION *s = sessionOfLocked(op->Generation);
    int index = -1;
    if (!s) {
        finishLocked(op, WKN_WPA_ENDED);
    } else if (!WkWpaRequestCurrent(s->Pure, &op->Req)) {
        WkWpaRequestSettled(s->Pure, &op->Req);
        finishLocked(op, WKN_WPA_EPOCH_ENDED);
        releaseHeldLocked(s);
    } else if (op->Abandoned || (op->Waiter && op->Waiter->TimedOut)) {
        /* Its caller's time ran out while it was held: NDIS never saw it, so
         * it is not given behind the caller's back, and the caller, resumed
         * or not, is answered "timed out". */
        WkWpaRequestSettled(s->Pure, &op->Req);
        finishLocked(op, WKN_WPA_TIMED_OUT);
        releaseHeldLocked(s);
    } else if ((admit = WkWpaAdmit(s->Pure)) != WKN_WPA_OK ||
               s->Binding < 0 || bindings[s->Binding].State != B_LIVE) {
        /* A reset or a withdrawal since it was held. */
        WkWpaRequestSettled(s->Pure, &op->Req);
        finishLocked(op, admit != WKN_WPA_OK ? admit : WKN_WPA_WITHDRAWN);
        releaseHeldLocked(s);
    } else {
        index = s->Binding;
        op->Binding = index;
        ++bindings[index].Calls;
        outAddLocked(&bindings[index], op);
    }
    WkvUnlock(flags);
    if (index >= 0) issueRequest(index, op);
}

/* ------------------------------------------------------------ the binding's own steps */

/* The answer to the binding's own request of b->Step, the lock held. */
static void ownDoneLocked(BINDING *b, OP *op)
{
    int ok = op->Status == WKN_SUCCESS;
    unsigned long done = op->Done < op->Length ? op->Done : op->Length, w;
    TRACE(("step slot=# step=# oid=# status=# bytes=#", (unsigned long)op->Binding,
           (unsigned long)b->Step, op->Request.Oid, op->Status, op->Done));
#ifdef WKNWPA_TRACE
    b->TraceStep = b->Step;
#endif
    switch (b->Step) {
    case S_PERMANENT:
        if (ok && done == 6) {
            copy(b->Permanent, op->Data, 6);
            b->Step = S_BSSID;
        } else {
            b->Failure = WKN_FAILURE;
            b->Step = S_FAIL;
        }
        break;
    case S_BSSID:
    case S_SSID:
        /* The SSID asked whenever the BSSID did not show an 802.11 adapter;
         * refused only when both answer that it is none. */
        w = WkWpaWireless(b->Step == S_BSSID ? WKN_OID_802_11_BSSID : WKN_OID_802_11_SSID, op->Status, op->Done);
        if (b->Step == S_BSSID && w != WKN_WPA_YES) {
            b->Wireless = w;
            b->Step = S_SSID;
        } else if (b->Step == S_SSID && w == WKN_WPA_NO && b->Wireless == WKN_WPA_NO) {
            b->Failure = WKN_NOT_SUPPORTED;     /* no 802.11 adapter: not this protocol's */
            b->Step = S_FAIL;
        } else {
            if (w == WKN_WPA_NO) w = WKN_WPA_UNKNOWN;   /* the BSSID's answer was not "no" */
            b->Wireless = w;
            b->Step = S_CURRENT;
        }
        break;
    case S_CURRENT:
        if (ok && done == 6) {
            copy(b->Current, op->Data, 6);
            b->CurrentKnown = 1;
        }
        b->Step = S_DESCRIPTION;
        break;
    case S_DESCRIPTION:
        if (ok) copy(b->Description, op->Data, done < WKN_WPA_DESCRIPTION - 1 ? done : WKN_WPA_DESCRIPTION - 1);
        b->Step = S_MAXLOOK;
        break;
    case S_MAXLOOK:
        /* NDIS can reject an oversized set before it reaches the miniport.
         * If the maximum is unavailable, try the preferred value. */
        b->Lookahead = LOOKAHEAD;
        if (ok && op->Done == 4) {
            w = 0;
            copy(&w, op->Data, 4);
            if (w && w < LOOKAHEAD) b->Lookahead = w;
        }
        b->Step = S_LOOKAHEAD;
        break;
    case S_LOOKAHEAD:
    case S_FILTER:
        /* A frame not whole in the look-ahead is not kept, so a binding whose
         * look-ahead or filter is refused is not this protocol's. */
        if (ok) b->Step = b->Step == S_LOOKAHEAD ? S_FILTER : S_DONE;
        else {
            b->Failure = op->Status;
            b->Step = S_FAIL;
        }
        break;
    }
    b->Work = 1;
}

/* The binding's next step, from drain, no lock held. */
static void bindStep(int index)
{
    BINDING *b = &bindings[index];
    unsigned long flags = WkvLock(), value;
    WKV_HANDLE context;
    WKV_STATUS st;
    OP *op;
    int i, step;
    if (b->State == B_OPENED) {
        if (b->OpenStatus != WKN_SUCCESS) {
            context = b->BindContext;
            st = b->OpenStatus;
            b->State = B_FREE;
            WkvUnlock(flags);
            TRACE(("complete-bind slot=# status=#", (unsigned long)index, st));
            NdisCompleteBindAdapter(context, st, 0);
            return;
        }
        b->State = B_SETUP;
        b->Step = S_PERMANENT;
    }
    if (b->State == B_SETUP && b->Step == S_FAIL) {
        TRACE(("S_FAIL slot=# step=# status=#", (unsigned long)index, (unsigned long)b->TraceStep, b->Failure));
        b->State = B_CLOSING;
    } else if (b->State == B_SETUP && b->Step == S_DONE) {
        b->State = B_LIVE;
        b->Number = nextNumber++;
        TRACE(("B_LIVE slot=# adapter=#", (unsigned long)index, b->Number));
        /* A session whose adapter was withdrawn is given this one when its
         * permanent address is the same (section 3.3, "The session"). */
        for (i = 0; i < SESSIONS; ++i) {
            SESSION *s = &sessions[i];
            if (s->Used && s->Binding < 0 && same6(s->Permanent, b->Permanent)) {
                s->Binding = index;
                b->Session = i + 1;
                WkWpaReturned(s->Pure, 0);
                /* The new binding's reset admission holds for it, as for a
                 * session opened on it. */
                if (b->InReset || b->ResetDead) WkWpaResetBegun(s->Pure);
                if (b->ResetDead) WkWpaResetEnded(s->Pure, 0);
                wakeWaitLocked(s);
                break;
            }
        }
        b->Bound = 1;
        context = b->BindContext;
        WkvUnlock(flags);
        TRACE(("complete-bind slot=# status=#", (unsigned long)index, (unsigned long)WKN_SUCCESS));
        NdisCompleteBindAdapter(context, WKN_SUCCESS, 0);
        return;
    } else if (b->State == B_SETUP) {
        step = b->Step;
        WkvUnlock(flags);
        op = newOp(OP_OWN, OWN_DATA);
        flags = WkvLock();
        if (!op) {
#ifdef WKNWPA_TRACE
            b->TraceStep = step;
#endif
            b->Failure = WKN_RESOURCES;
            b->Step = S_FAIL;
            b->Work = 1;
            kickLocked();
            WkvUnlock(flags);
            return;
        }
        op->Binding = index;
        switch (step) {
        case S_PERMANENT: op->Length = 6; fillRequest(op, 0, WKN_OID_802_3_PERMANENT_ADDRESS); break;
        case S_BSSID: op->Length = 6; fillRequest(op, 0, WKN_OID_802_11_BSSID); break;
        case S_SSID: op->Length = 36; fillRequest(op, 0, WKN_OID_802_11_SSID); break;
        case S_CURRENT: op->Length = 6; fillRequest(op, 0, WKN_OID_802_3_CURRENT_ADDRESS); break;
        case S_DESCRIPTION: op->Length = WKN_WPA_DESCRIPTION - 1; fillRequest(op, 0, WKN_OID_GEN_VENDOR_DESCRIPTION); break;
        case S_MAXLOOK: op->Length = 4; fillRequest(op, 0, OID_GEN_MAXIMUM_LOOKAHEAD); break;
        case S_LOOKAHEAD:
            op->Length = 4;
            copy(op->Data, &b->Lookahead, 4);
            fillRequest(op, 1, OID_GEN_CURRENT_LOOKAHEAD);
            break;
        default:
            value = NDIS_PACKET_TYPE_DIRECTED;
            op->Length = 4;
            copy(op->Data, &value, 4);
            fillRequest(op, 1, OID_GEN_CURRENT_PACKET_FILTER);
            break;
        }
        ++b->Calls;
        outAddLocked(b, op);
        WkvUnlock(flags);
        issueRequest(index, op);
        return;
    }
    if (b->State == B_LIVE && b->Probe != P_NONE && !b->ProbeOut) {
        unsigned long oid = b->Probe == P_CURRENT ? WKN_OID_802_3_CURRENT_ADDRESS :
                            b->Probe == P_BSSID ? WKN_OID_802_11_BSSID : WKN_OID_802_11_SSID;
        unsigned long length = b->Probe == P_SSID ? 36 : 6;
        b->ProbeOut = 1;
        WkvUnlock(flags);
        op = newOp(OP_PROBE, length);
        flags = WkvLock();
        if (!op || b->State != B_LIVE) {
            b->ProbeOut = 0;
            b->Probe = P_NONE;                /* asked again by the next List or Open */
            WkvUnlock(flags);
            if (op) WkvHeapFree(op, 0);
            return;
        }
        op->Binding = index;
        fillRequest(op, 0, oid);
        ++b->Calls;
        outAddLocked(b, op);
        WkvUnlock(flags);
        issueRequest(index, op);
        return;
    }
    /* Closing: once nothing of it is with NDIS or inside a call. */
    if (b->State == B_CLOSING && !b->CloseIssued && !b->Out && !b->Calls) {
        b->CloseIssued = 1;
        WkvUnlock(flags);
        NdisCloseAdapter(&st, b->Handle);
        flags = WkvLock();
        if (st != WKN_PENDING) b->CloseDone = 1;
    }
    if (b->State == B_CLOSING && b->CloseDone) {
        int bound = b->Bound;
        WKV_HANDLE unbind = b->UnbindContext;  /* read before the slot may be taken again */
        context = bound ? unbind : b->BindContext;
        st = b->Failure;
        b->State = B_FREE;
        WkvUnlock(flags);
        if (bound) {
            NdisCompleteUnbindAdapter(context, WKN_SUCCESS);
        } else {
            TRACE(("complete-bind slot=# status=#", (unsigned long)index, st));
            NdisCompleteBindAdapter(context, st, 0);
            if (unbind) NdisCompleteUnbindAdapter(unbind, WKN_SUCCESS);
        }
        return;
    }
    WkvUnlock(flags);
}

/* ------------------------------------------------------------ drain */

/* The work the handlers left: semaphores signalled, requests given, bindings'
 * steps run, records freed. One drain at a time; a drain that finds another
 * running leaves the work to it, which loops until none is left. */
static void drain(void)
{
    unsigned long flags = WkvLock();
    if (draining) {
        WkvUnlock(flags);
        return;
    }
    draining = 1;
    for (;;) {
        int i;
        if (wakeHead) {
            WAITER *w = wakeHead;
            unsigned long semaphore = w->Semaphore;
            wakeHead = w->Next;
            WkvUnlock(flags);
            WkvSignalSemaphore(semaphore);  /* w may be gone after this */
            flags = WkvLock();
            continue;
        }
        if (giveHead) {
            OP *op = giveHead;
            giveHead = op->Work;
            if (!giveHead) giveTail = 0;
            op->Work = 0;
            WkvUnlock(flags);
            giveSessionRequest(op);
            flags = WkvLock();
            continue;
        }
        if (freeHead) {
            OP *op = freeHead;
            freeHead = op->Work;
            WkvUnlock(flags);
            freeOp(op);
            flags = WkvLock();
            continue;
        }
        for (i = 0; i < BINDINGS; ++i)
            if (bindings[i].Work) break;
        if (i < BINDINGS) {
            bindings[i].Work = 0;
            WkvUnlock(flags);
            bindStep(i);
            flags = WkvLock();
            continue;
        }
        break;
    }
    draining = 0;
    WkvUnlock(flags);
}

void WKV_API WkvOnEvent(void)
{
    unsigned long flags = WkvLock();
    eventPending = 0;
    WkvUnlock(flags);
    drain();
}

void WKV_API WkvOnTimeOut(void *reference)
{
    WAITER *w = reference;
    unsigned long flags = WkvLock();
    w->Fired = 1;
    w->TimeOut = 0;
    w->TimedOut = 1;
    wakeLocked(w);                           /* the global event signals it */
    WkvUnlock(flags);
}

/* ------------------------------------------------------------ waiting */

/* Blocks the caller until w is woken: by its operation's end, its session's
 * end or its time limit. The caller registered w under the lock (and woke it
 * there when its answer was already known). */
static void block(WAITER *w, unsigned long milliseconds)
{
    unsigned long handle = WkvSetTimeOut(milliseconds, w), flags = WkvLock();
    if (!handle) {
        w->TimedOut = 1;                     /* no time-out: answered at once */
        wakeLocked(w);
    } else if (!w->Fired) {
        w->TimeOut = handle;
    }
    WkvUnlock(flags);
    drain();
    WkvWaitSemaphore(w->Semaphore);
    flags = WkvLock();
    /* With interrupts off no time-out callback runs, so the handle is one
     * not yet processed (VMM's Cancel_Time_Out). */
    if (w->TimeOut) WkvCancelTimeOut(w->TimeOut);
    w->TimeOut = 0;
    WkvUnlock(flags);
}

static int newWaiter(WAITER *w)
{
    zero(w, sizeof(*w));
    w->Semaphore = WkvCreateSemaphore();
    return w->Semaphore != 0;
}

/* ------------------------------------------------------------ the protocol's handlers */

static void WKV_API openComplete(WKV_HANDLE context, WKV_STATUS status, WKV_STATUS error)
{
    BINDING *b = context;
    unsigned long flags = WkvLock();
    (void)error;
    TRACE(("open-complete slot=# status=#", (unsigned long)(b - bindings), status));
    if (b->State == B_OPENING) {
        b->OpenStatus = status;
        b->State = B_OPENED;
        b->Work = 1;
        kickLocked();
    }
    WkvUnlock(flags);
}

static void WKV_API closeComplete(WKV_HANDLE context, WKV_STATUS status)
{
    BINDING *b = context;
    unsigned long flags = WkvLock();
    (void)status;
    b->CloseDone = 1;
    b->Work = 1;
    kickLocked();
    WkvUnlock(flags);
}

static void WKV_API sendComplete(WKV_HANDLE context, void *packet, WKV_STATUS status)
{
    BINDING *b = context;
    OP *op;
    unsigned long flags = WkvLock();
    for (op = b->Out; op; op = op->Next)
        if (op->Kind == OP_SEND && op->Packet == packet) break;
    if (op) {
        outTakeLocked(b, op);
        sendSettledLocked(op, status);
        if (b->State == B_CLOSING) { b->Work = 1; kickLocked(); }
    }
    WkvUnlock(flags);
}

static void WKV_API requestComplete(WKV_HANDLE context, WKV_REQUEST *request, WKV_STATUS status)
{
    BINDING *b = context;
    OP *op = (OP *)((unsigned char *)request - offsetof(OP, Request));
    unsigned long flags = WkvLock();
    if (outTakeLocked(b, op)) {
        requestSettledLocked(op, status);
        if (b->State == B_CLOSING) { b->Work = 1; kickLocked(); }
    }
    WkvUnlock(flags);
}

/* It asks for no transfer and no reset. */
static void WKV_API transferComplete(WKV_HANDLE context, void *packet, WKV_STATUS status, unsigned bytes)
{
    (void)context; (void)packet; (void)status; (void)bytes;
}

static void WKV_API resetComplete(WKV_HANDLE context, WKV_STATUS status)
{
    (void)context; (void)status;
}

/* A frame: an EAPOL one, whole in the look-ahead, to the session; every
 * other is not this protocol's. */
static WKV_STATUS WKV_API receive(WKV_HANDLE context, WKV_HANDLE receiveContext, void *header, unsigned headerSize,
    void *lookahead, unsigned lookaheadSize, unsigned packetSize)
{
    BINDING *b = context;
    const unsigned char *h = header;
    unsigned long flags;
    (void)receiveContext;
    if (headerSize != 14 || h[12] != 0x88 || h[13] != 0x8E) return WKV_NOT_ACCEPTED;
    flags = WkvLock();
    if (b->State == B_LIVE && b->Session) {
        SESSION *s = &sessions[b->Session - 1];
        if (lookaheadSize < packetSize || 14 + (unsigned long)packetSize > WKN_WPA_MAX_FRAME) {
            WkWpaLost(s->Pure, 1);           /* an EAPOL frame the door cannot keep */
        } else {
            copy(rxFrame, header, 14);
            copy(rxFrame + 14, lookahead, packetSize);
            WkWpaFrame(s->Pure, rxFrame, 14 + (unsigned long)packetSize);
        }
        wakeWaitLocked(s);
    }
    WkvUnlock(flags);
    return WKN_SUCCESS;
}

static void WKV_API receiveComplete(WKV_HANDLE context) { (void)context; }

/* A status: a reset's start closes the binding's admission, its end reopens
 * it, a failed one (its 4-byte status a failure) leaving it closed until a
 * new binding (section 3.3, "The protocol's contract"); every status to the
 * session. */
static void WKV_API status(WKV_HANDLE context, WKV_STATUS code, void *buffer, unsigned size)
{
    BINDING *b = context;
    unsigned long flags = WkvLock();
    if (code == WKN_RESET_START) {
        b->InReset = 1;
    } else if (code == WKN_RESET_END) {
        unsigned long result = 0;
        if (buffer && size >= 4) copy(&result, buffer, 4);
        b->InReset = 0;
        if (result != WKN_SUCCESS) b->ResetDead = 1;
    }
    if (b->State == B_LIVE && b->Session) {
        SESSION *s = &sessions[b->Session - 1];
        WkWpaStatus(s->Pure, code, buffer, size);
        wakeWaitLocked(s);
    }
    WkvUnlock(flags);
}

static void WKV_API statusComplete(WKV_HANDLE context) { (void)context; }

/* A binding: opened on 802.3, then its own steps run from drain, and
 * NdisCompleteBindAdapter told at their end. */
static void WKV_API bindAdapter(WKV_STATUS *result, WKV_HANDLE bindContext, WKV_STRING *name, void *s1, void *s2)
{
    unsigned long medium = NDIS_MEDIUM_802_3, flags;
    WKV_STATUS st, error;
    unsigned selected;
    BINDING *b = 0;
    int i;
    (void)s1; (void)s2;
    flags = WkvLock();
    for (i = 0; i < BINDINGS; ++i)
        if (bindings[i].State == B_FREE) { b = &bindings[i]; break; }
    if (b) {
        zero(b, sizeof(*b));
        b->State = B_OPENING;
        b->BindContext = bindContext;
    }
    WkvUnlock(flags);
    TRACE(("bind slot=#", (unsigned long)i));
    if (!b) {
        *result = WKN_RESOURCES;
        return;
    }
    NdisOpenAdapter(&st, &error, &b->Handle, &selected, &medium, 1, protocol, b, name, 0, 0);
    TRACE(("open slot=# status=#", (unsigned long)i, st));
    flags = WkvLock();
    if (st != WKN_PENDING) {
        if (st != WKN_SUCCESS) {
            b->State = B_FREE;
            WkvUnlock(flags);
            *result = st;
            return;
        }
        b->OpenStatus = st;
        b->State = B_OPENED;
        b->Work = 1;
        kickLocked();
    }
    WkvUnlock(flags);
    *result = WKN_PENDING;                   /* NdisCompleteBindAdapter follows */
}

/* The unbinding: the adapter's withdrawal for its session; the binding
 * closed by drain once nothing of it is with NDIS, then
 * NdisCompleteUnbindAdapter told. */
static void WKV_API unbindAdapter(WKV_STATUS *result, WKV_HANDLE context, WKV_HANDLE unbindContext)
{
    BINDING *b = context;
    unsigned long flags = WkvLock();
    TRACE(("unbind slot=#", (unsigned long)(b - bindings)));
    b->UnbindContext = unbindContext;
    /* NDIS unbinds a binding whose bind it completed; should one come
     * earlier, its bind is completed as failed, then the unbind. */
    if (!b->Bound && !b->Failure) b->Failure = WKN_FAILURE;
    if (b->Session) {
        SESSION *s = &sessions[b->Session - 1];
        s->Binding = -1;
        WkWpaWithdrawn(s->Pure);
        wakeWaitLocked(s);
        b->Session = 0;
    }
    b->State = B_CLOSING;
    b->Work = 1;
    kickLocked();
    WkvUnlock(flags);
    *result = WKN_PENDING;
}

static void WKV_API unloadProtocol(void) {}

/* ------------------------------------------------------------ the controls */

static HANDLE_RECORD *handleOfLocked(const WKV_DIOC *p)
{
    int i;
    for (i = 0; i < HANDLES; ++i)
        if (handles[i].Kind && handles[i].Device == p->Device && handles[i].Process == p->Process) return &handles[i];
    return 0;
}

static HANDLE_RECORD *freeHandleLocked(void)
{
    int i;
    for (i = 0; i < HANDLES; ++i) if (!handles[i].Kind) return &handles[i];
    return 0;
}

/* The session of a handle of this kind, the lock held. */
static SESSION *sessionOfHandleLocked(const HANDLE_RECORD *h, int kind)
{
    SESSION *s;
    if (!h || h->Kind != kind) return 0;
    s = sessionOfLocked(h->Generation);
    return s && s - sessions == h->Session ? s : 0;
}

/* What a control on the wrong kind of handle, or on a fresh one, answers. */
static unsigned long noSession(const HANDLE_RECORD *h, int kind)
{
    if (h && h->Kind && h->Kind != kind) return WKN_WPA_WRONG_HANDLE;
    return kind == H_EVENTS ? WKN_WPA_ENDED : WKN_WPA_NO_SESSION;
}

static unsigned long reply(void *out, unsigned long result, unsigned long ndis, unsigned long epoch,
    unsigned long length)
{
    WKN_WPA_REPLY *r = out;
    r->Result = result;
    r->NdisStatus = ndis;
    r->Epoch = epoch;
    r->Reserved = 0;
    return length;
}

/* What a live binding could not tell while it bound, its current address
 * and whether it is an 802.11 adapter, asked again: started here, given by
 * drain, its answer taken by requestSettledLocked; this call does not wait. */
static void reprobe(void)
{
    unsigned long flags = WkvLock();
    int i;
    for (i = 0; i < BINDINGS; ++i) {
        BINDING *b = &bindings[i];
        if (b->State != B_LIVE || b->Probe != P_NONE || b->InReset || b->ResetDead) continue;
        if (!b->CurrentKnown) b->Probe = P_CURRENT;
        else if (b->Wireless == WKN_WPA_UNKNOWN) b->Probe = P_BSSID;
        if (b->Probe != P_NONE) {
            b->Work = 1;
            kickLocked();
        }
    }
    WkvUnlock(flags);
}

static unsigned long doList(const WKV_DIOC *p, void *out, unsigned long room)
{
    WKN_WPA_LIST_REPLY *r = out;
    WKN_WPA_ADAPTER *e = (WKN_WPA_ADAPTER *)(r + 1);
    unsigned long fit = (room - sizeof(*r)) / sizeof(*e), total = 0, count = 0, number, flags;
    int i, pick;
    (void)p;
    reprobe();
    flags = WkvLock();
    /* In the order of their numbers. */
    for (number = 0;; number = bindings[pick].Number + 1) {
        pick = -1;
        for (i = 0; i < BINDINGS; ++i)
            if (bindings[i].State == B_LIVE && bindings[i].Number >= number &&
                (pick < 0 || bindings[i].Number < bindings[pick].Number))
                pick = i;
        if (pick < 0) break;
        ++total;
        if (count < fit) {
            WKN_WPA_ADAPTER *a = &e[count++];
            zero(a, sizeof(*a));
            a->Number = bindings[pick].Number;
            a->Wireless = bindings[pick].Wireless;
            a->Flags = bindings[pick].Session ? WKN_WPA_ADAPTER_SESSION : 0;
            copy(a->Permanent, bindings[pick].Permanent, 6);
            copy(a->Current, bindings[pick].Current, 6);
            copy(a->Description, bindings[pick].Description, WKN_WPA_DESCRIPTION);
        }
    }
    WkvUnlock(flags);
    r->Level = WKN_WPA_LEVEL;
    r->Total = total;
    r->Count = count;
    r->Reserved = 0;
    TRACE(("list result=# count=# total=#", (unsigned long)WKN_WPA_OK,
           (unsigned long)count, (unsigned long)total));
    return reply(out, WKN_WPA_OK, 0, 0, sizeof(*r) + count * sizeof(*e));
}

static unsigned long doOpen(const WKV_DIOC *p, const void *in, void *out)
{
    unsigned long adapter = ((const WKN_WPA_OPEN_REQUEST *)in)->Adapter, result = WKN_WPA_OK, flags;
    WKN_WPA_OPEN_REPLY *r = out;
    WKN_WPA_SESSION *pure;
    HANDLE_RECORD *h;
    int i, index = -1, slot = -1;
    reprobe();
    pure = WkvHeapAllocate(sizeof(*pure), WKV_HEAPZEROINIT);
    flags = WkvLock();
    if (handleOfLocked(p)) result = WKN_WPA_WRONG_HANDLE;
    else {
        for (i = 0; i < BINDINGS; ++i)
            if (bindings[i].State == B_LIVE && bindings[i].Number == adapter) index = i;
        if (index < 0) result = WKN_WPA_NO_ADAPTER;
        else if (bindings[index].Session) result = WKN_WPA_IN_USE;
        else if (bindings[index].InReset || bindings[index].ResetDead) result = WKN_WPA_RESETTING;
        else if (!bindings[index].CurrentKnown) result = WKN_WPA_NDIS;
        else if (!pure) result = WKN_WPA_RESOURCES;
        else {
            for (i = 0; i < SESSIONS; ++i) if (!sessions[i].Used) { slot = i; break; }
            h = freeHandleLocked();
            if (slot < 0 || !h) result = WKN_WPA_RESOURCES;
        }
    }
    if (result == WKN_WPA_OK) {
        SESSION *s = &sessions[slot];
        BINDING *b = &bindings[index];
        s->Used = 1;
        if (!++nextGeneration) ++nextGeneration;   /* 0 is the binding's own */
        s->Generation = nextGeneration;
        s->Binding = index;
        copy(s->Permanent, b->Permanent, 6);
        s->Events = 0;
        s->Wait = 0;
        s->Pure = pure;
        pure = 0;
        WkWpaSessionBegin(s->Pure, s->Generation, 0);
        b->Session = slot + 1;
        h->Kind = H_CONTROL;
        h->Device = p->Device;
        h->Process = p->Process;
        h->Session = slot;
        h->Generation = s->Generation;
        r->Token = s->Generation;
        copy(r->Current, b->Current, 6);
        copy(r->Permanent, b->Permanent, 6);
    }
    WkvUnlock(flags);
    if (pure) WkvHeapFree(pure, 0);
    if (result != WKN_WPA_OK) return reply(out, result, 0, 0, sizeof(WKN_WPA_REPLY));
    return reply(out, WKN_WPA_OK, 0, 1, sizeof(*r));
}

static unsigned long doAttach(const WKV_DIOC *p, const void *in, void *out)
{
    unsigned long token = ((const WKN_WPA_ATTACH_REQUEST *)in)->Token, result = WKN_WPA_OK, epoch = 0, flags;
    SESSION *s;
    HANDLE_RECORD *h;
    flags = WkvLock();
    if (handleOfLocked(p)) result = WKN_WPA_WRONG_HANDLE;
    else if ((s = sessionOfLocked(token)) == 0 || s->Events) result = WKN_WPA_NO_SESSION;
    else if ((h = freeHandleLocked()) == 0) result = WKN_WPA_RESOURCES;
    else {
        s->Events = 1;
        h->Kind = H_EVENTS;
        h->Device = p->Device;
        h->Process = p->Process;
        h->Session = (int)(s - sessions);
        h->Generation = s->Generation;
        epoch = s->Pure->Epoch;
    }
    WkvUnlock(flags);
    return reply(out, result, 0, epoch, sizeof(WKN_WPA_REPLY));
}

/* Takes the caller's answer after block(): from its operation when that
 * settled (then freed here), else "ended" or "timed out", the operation then
 * left to whoever settles it. */
static unsigned long settledOf(WAITER *w, OP *op, int *mine)
{
    unsigned long flags = WkvLock(), result;
    *mine = 0;
    if (w->Ended) result = WKN_WPA_ENDED;
    else if (w->Done) {
        result = op->Result;
        *mine = 1;
    } else {
        op->Waiter = 0;                     /* detached: kept until NDIS completes it */
        op->Abandoned = 1;                  /* and, if still held, never given */
        result = WKN_WPA_TIMED_OUT;
    }
    WkvUnlock(flags);
    return result;
}

static unsigned long doRequest(const WKV_DIOC *p, const void *in, unsigned long inSize, void *out, unsigned long room,
    int set)
{
    const WKN_WPA_OID_REQUEST *q = in;
    WKN_WPA_OID_REPLY *r = out;
    HANDLE_RECORD *h;
    SESSION *s;
    WAITER w;
    OP *op;
    unsigned long result, epoch = 0, flags, copied = 0;
    int mine, index = -1;
    if (!WkWpaOidAllowed(q->Oid, set)) return reply(out, WKN_WPA_REFUSED, 0, 0, sizeof(WKN_WPA_REPLY));
    if (q->Length > WKN_WPA_MAX_OID_DATA || (set && inSize - sizeof(*q) < q->Length) ||
        (!set && room - sizeof(*r) < q->Length))
        return reply(out, WKN_WPA_BAD_REQUEST, 0, 0, sizeof(WKN_WPA_REPLY));
    op = newOp(set ? OP_SET : OP_QUERY, q->Length);
    if (!op) return reply(out, WKN_WPA_RESOURCES, 0, 0, sizeof(WKN_WPA_REPLY));
    if (!newWaiter(&w)) {
        WkvHeapFree(op, 0);
        return reply(out, WKN_WPA_RESOURCES, 0, 0, sizeof(WKN_WPA_REPLY));
    }
    op->Oid = q->Oid;
    op->Epoch = q->Epoch;
    if (set) copy(op->Data, q + 1, q->Length);
    fillRequest(op, set, q->Oid);
    flags = WkvLock();
    h = handleOfLocked(p);
    s = sessionOfHandleLocked(h, H_CONTROL);
    if (!s) result = noSession(h, H_CONTROL);
    else {
        epoch = s->Pure->Epoch;
        result = WkWpaAdmit(s->Pure);
        if (result == WKN_WPA_OK && (s->Binding < 0 || bindings[s->Binding].State != B_LIVE))
            result = WKN_WPA_WITHDRAWN;
        if (result == WKN_WPA_OK) {
            op->Generation = s->Generation;
            op->Waiter = &w;
            result = WkWpaRequestPut(s->Pure, &op->Req, q->Epoch, set);
            if (result == WKN_WPA_OK) {
                index = s->Binding;
                op->Binding = index;
                ++bindings[index].Calls;
                outAddLocked(&bindings[index], op);
                result = WKN_WPA_HELD;
            } else if (result != WKN_WPA_HELD) {
                op->Waiter = 0;
            }
        }
    }
    WkvUnlock(flags);
    if (result != WKN_WPA_HELD) {
        WkvDestroySemaphore(w.Semaphore);
        WkvHeapFree(op, 0);
        return reply(out, result, 0, epoch, sizeof(WKN_WPA_REPLY));
    }
    if (index >= 0) issueRequest(index, op);
    block(&w, set ? WKN_WPA_VXD_SET_TIMEOUT_MS : WKN_WPA_VXD_TIMEOUT_MS);
    WkvDestroySemaphore(w.Semaphore);
    result = settledOf(&w, op, &mine);
    if (!mine) return reply(out, result, 0, epoch, sizeof(WKN_WPA_REPLY));
    if (!set && result == WKN_WPA_NDIS) {
        copied = op->Done < op->Length ? op->Done : op->Length;
        copy(r + 1, op->Data, copied);
    }
    reply(out, result, op->Status, op->Epoch, 0);
    r->Done = op->Done;
    r->Needed = op->Needed;
    freeOp(op);
    return sizeof(*r) + copied;
}

static unsigned long doSend(const WKV_DIOC *p, const void *in, unsigned long inSize, void *out)
{
    const WKN_WPA_SEND_REQUEST *q = in;
    const unsigned char *frame = (const unsigned char *)(q + 1);
    WKN_WPA_SEND_REPLY *r = out;
    HANDLE_RECORD *h;
    SESSION *s;
    WAITER w;
    OP *op;
    WKV_STATUS st;
    unsigned long result, epoch = 0, sequence = 0, flags;
    int mine, index = -1;
    if (q->Length > WKN_WPA_MAX_FRAME || inSize - sizeof(*q) < q->Length)
        return reply(out, WKN_WPA_BAD_REQUEST, 0, 0, sizeof(WKN_WPA_REPLY));
    op = newOp(OP_SEND, q->Length);
    if (!op) return reply(out, WKN_WPA_RESOURCES, 0, 0, sizeof(WKN_WPA_REPLY));
    copy(op->Data, frame, q->Length);
    NdisAllocatePacket(&st, &op->Packet, packetPool);
    if (st != WKN_SUCCESS) op->Packet = 0;
    else NdisReinitializePacket(op->Packet);     /* no chain of an earlier use */
    if (st == WKN_SUCCESS) NdisAllocateBuffer(&st, &op->Buffer, bufferPool, op->Data, (unsigned)q->Length);
    if (st != WKN_SUCCESS || !newWaiter(&w)) {
        if (st != WKN_SUCCESS) op->Buffer = 0;
        freeOp(op);
        return reply(out, WKN_WPA_RESOURCES, 0, 0, sizeof(WKN_WPA_REPLY));
    }
    NdisChainBufferAtFront(op->Packet, op->Buffer);
    /* Not looped back to this protocol's own receive (wknwpav.h). */
    *(unsigned long *)((unsigned char *)op->Packet + WKV_PACKET_FLAGS_OFFSET) |= WKV_FLAGS_DONT_LOOPBACK;
    flags = WkvLock();
    h = handleOfLocked(p);
    s = sessionOfHandleLocked(h, H_CONTROL);
    if (!s) result = noSession(h, H_CONTROL);
    else {
        epoch = s->Pure->Epoch;
        result = WkWpaAdmit(s->Pure);
        if (result == WKN_WPA_OK && (s->Binding < 0 || bindings[s->Binding].State != B_LIVE ||
                                     !bindings[s->Binding].CurrentKnown))
            result = WKN_WPA_WITHDRAWN;
        if (result == WKN_WPA_OK) result = WkWpaCheckSend(frame, q->Length, bindings[s->Binding].Current);
        if (result == WKN_WPA_OK) result = WkWpaSendPut(s->Pure, q->Epoch, &sequence);
        if (result == WKN_WPA_OK) {
            index = s->Binding;
            op->Generation = s->Generation;
            op->Epoch = q->Epoch;
            op->Sequence = sequence;
            op->Binding = index;
            op->Waiter = &w;
            ++bindings[index].Calls;
            outAddLocked(&bindings[index], op);
        }
    }
    WkvUnlock(flags);
    if (index < 0) {
        WkvDestroySemaphore(w.Semaphore);
        freeOp(op);
        return reply(out, result, 0, epoch, sizeof(WKN_WPA_REPLY));
    }
    NdisSend(&st, bindings[index].Handle, op->Packet);
    flags = WkvLock();
    --bindings[index].Calls;
    if (st != WKN_PENDING && outTakeLocked(&bindings[index], op)) sendSettledLocked(op, st);
    if (bindings[index].State == B_CLOSING) { bindings[index].Work = 1; kickLocked(); }
    WkvUnlock(flags);
    block(&w, WKN_WPA_VXD_TIMEOUT_MS);
    WkvDestroySemaphore(w.Semaphore);
    result = settledOf(&w, op, &mine);
    st = mine ? op->Status : 0;
    if (mine) freeOp(op);
    reply(out, result, result == WKN_WPA_NDIS ? st : 0, epoch, 0);
    r->Sequence = sequence;
    r->Reserved = 0;
    return sizeof(*r);
}

static unsigned long doEpoch(const WKV_DIOC *p, void *out)
{
    WKN_WPA_REQ *failed = 0;
    HANDLE_RECORD *h;
    SESSION *s;
    unsigned long result = WKN_WPA_OK, epoch = 0, flags = WkvLock();
    h = handleOfLocked(p);
    s = sessionOfHandleLocked(h, H_CONTROL);
    if (!s) result = noSession(h, H_CONTROL);
    else epoch = WkWpaNewEpoch(s->Pure, &failed);
    while (failed) {
        OP *op = (OP *)failed;
        failed = failed->Next;
        finishLocked(op, WKN_WPA_EPOCH_ENDED);
    }
    /* In the same hold: the old epoch's requests waiting to be given fail
     * now too (question 491). */
    if (s) purgeLocked(s, WKN_WPA_EPOCH_ENDED);
    WkvUnlock(flags);
    drain();
    return reply(out, result, 0, epoch, sizeof(WKN_WPA_REPLY));
}

static unsigned long doWait(const WKV_DIOC *p, void *out)
{
    WKN_WPA_EVENT *e = out;
    HANDLE_RECORD *h;
    SESSION *s;
    WAITER w;
    unsigned long result = WKN_WPA_OK, flags;
    if (!newWaiter(&w)) {
        zero(e, sizeof(*e));
        return reply(out, WKN_WPA_RESOURCES, 0, 0, sizeof(*e));
    }
    flags = WkvLock();
    h = handleOfLocked(p);
    s = sessionOfHandleLocked(h, H_EVENTS);
    if (!s) result = noSession(h, H_EVENTS);
    else if (s->Wait) result = WKN_WPA_NONE;   /* one Wait at a time */
    else {
        s->Wait = &w;
        if (WkWpaEventReady(s->Pure)) wakeLocked(&w);
    }
    WkvUnlock(flags);
    if (result != WKN_WPA_OK) {
        WkvDestroySemaphore(w.Semaphore);
        zero(e, sizeof(*e));
        return reply(out, result, 0, 0, sizeof(*e));
    }
    block(&w, WKN_WPA_WAIT_MS);
    WkvDestroySemaphore(w.Semaphore);
    flags = WkvLock();
    if (w.Ended) {
        zero(e, sizeof(*e));
        reply(out, WKN_WPA_ENDED, 0, 0, 0);
    } else {
        /* Not ended, so the session is still this handle's. */
        s->Wait = 0;
        WkWpaTakeEvent(s->Pure, e, (unsigned char *)(e + 1));
    }
    WkvUnlock(flags);
    return sizeof(*e) + (e->Reply.Result == WKN_WPA_OK ? e->Length : 0);
}

/* DIOC_CLOSEHANDLE. The control handle's ends its session: its held and
 * waiting requests answered "ended", every caller blocked on it woken with
 * "ended", what is with NDIS left to settle into the door's records. */
static void doClose(const WKV_DIOC *p)
{
    WKN_WPA_SESSION *pure = 0;
    HANDLE_RECORD *h;
    SESSION *s;
    unsigned long flags = WkvLock();
    int i;
    h = handleOfLocked(p);
    if (h && h->Kind == H_CONTROL && (s = sessionOfHandleLocked(h, H_CONTROL)) != 0) {
        WKN_WPA_REQ *held;
        purgeLocked(s, WKN_WPA_ENDED);
        held = WkWpaSessionEnd(s->Pure);
        while (held) {
            OP *op = (OP *)held;
            held = held->Next;
            finishLocked(op, WKN_WPA_ENDED);
        }
        for (i = 0; i < BINDINGS; ++i) {
            OP *op;
            for (op = bindings[i].Out; op; op = op->Next)
                if (op->Generation == s->Generation && op->Waiter) {
                    op->Waiter->Ended = 1;
                    wakeLocked(op->Waiter);
                    op->Waiter = 0;
                }
        }
        if (s->Wait) {
            s->Wait->Ended = 1;
            wakeLocked(s->Wait);
            s->Wait = 0;
        }
        if (s->Binding >= 0) bindings[s->Binding].Session = 0;
        pure = s->Pure;
        s->Pure = 0;
        s->Used = 0;                         /* its Generation is kept: no late completion matches a later one */
    } else if (h && h->Kind == H_EVENTS && (s = sessionOfHandleLocked(h, H_EVENTS)) != 0) {
        if (s->Wait) {
            s->Wait->Ended = 1;
            wakeLocked(s->Wait);
            s->Wait = 0;
        }
        s->Events = 0;
    }
    if (h) zero(h, sizeof(*h));
    WkvUnlock(flags);
    drain();
    if (pure) WkvHeapFree(pure, 0);
}

/* The smallest input and output of each control; 0 for a code that is none. */
static int sized(unsigned long code, unsigned long in, unsigned long out)
{
    switch (code) {
    case WKN_WPA_LIST: return out >= sizeof(WKN_WPA_LIST_REPLY);
    case WKN_WPA_OPEN: return in >= sizeof(WKN_WPA_OPEN_REQUEST) && out >= sizeof(WKN_WPA_OPEN_REPLY);
    case WKN_WPA_ATTACH: return in >= sizeof(WKN_WPA_ATTACH_REQUEST) && out >= sizeof(WKN_WPA_REPLY);
    case WKN_WPA_QUERY:
    case WKN_WPA_SET: return in >= sizeof(WKN_WPA_OID_REQUEST) && out >= sizeof(WKN_WPA_OID_REPLY);
    case WKN_WPA_SEND: return in >= sizeof(WKN_WPA_SEND_REQUEST) && out >= sizeof(WKN_WPA_SEND_REPLY);
    case WKN_WPA_WAIT: return out >= WKN_WPA_EVENT_MAX;
    case WKN_WPA_EPOCH: return out >= sizeof(WKN_WPA_REPLY);
    default: return 0;
    }
}

unsigned long WKV_API WkvIoControl(WKV_DIOC *p)
{
    unsigned long code = p->IoControlCode, inSize, outSize, done;
    unsigned char *in, *out;
    if (code == WKV_DIOC_OPEN) return 0;     /* a fresh handle: its record comes with Open or Attach */
    if (code == WKV_DIOC_CLOSEHANDLE) {
        doClose(p);
        return 0;
    }
    if (!p->OutBuffer || (p->InSize && !p->InBuffer) || !sized(code, p->InSize, p->OutSize))
        return WKV_ERROR_INVALID_PARAMETER;
    /* The program's buffers copied into the VxD's own and back (question
     * 492), each no larger than the control's largest. */
    inSize = p->InSize < MAX_IN ? p->InSize : MAX_IN;
    outSize = p->OutSize < MAX_OUT ? p->OutSize : MAX_OUT;
    in = WkvHeapAllocate(inSize + 4, WKV_HEAPZEROINIT);
    out = WkvHeapAllocate(outSize + 4, WKV_HEAPZEROINIT);
    if (!in || !out) {
        if (in) WkvHeapFree(in, 0);
        if (out) WkvHeapFree(out, 0);
        return WKV_ERROR_NOT_ENOUGH_MEMORY;
    }
    copy(in, (const void *)p->InBuffer, inSize);
    switch (code) {
    case WKN_WPA_LIST: done = doList(p, out, outSize); break;
    case WKN_WPA_OPEN: done = doOpen(p, in, out); break;
    case WKN_WPA_ATTACH: done = doAttach(p, in, out); break;
    case WKN_WPA_QUERY: done = doRequest(p, in, inSize, out, outSize, 0); break;
    case WKN_WPA_SET: done = doRequest(p, in, inSize, out, outSize, 1); break;
    case WKN_WPA_SEND: done = doSend(p, in, inSize, out); break;
    case WKN_WPA_WAIT: done = doWait(p, out); break;
    default: done = doEpoch(p, out); break;
    }
    if (done > outSize) done = outSize;
    copy((void *)p->OutBuffer, out, done);
    if (p->BytesReturned) *(unsigned long *)p->BytesReturned = done;
    WkvHeapFree(in, 0);
    WkvHeapFree(out, 0);
    return 0;
}

/* ------------------------------------------------------------ the start */

int WKV_API WkvInit(void)
{
    WKV_PROTOCOL c;
    WKV_STATUS st;
    static char name[] = "WKNWPA";       /* the DDB's name, as NDIS binds by it */
    if (started) return startResult;
    started = 1;
    NdisAllocatePacketPool(&st, &packetPool, POOL, 16);
    if (st != WKN_SUCCESS) return 0;
    NdisAllocateBufferPool(&st, &bufferPool, POOL);
    if (st != WKN_SUCCESS) {
        NdisFreePacketPool(packetPool);
        return 0;
    }
    zero(&c, sizeof(c));
    c.MajorNdisVersion = 3;
    c.MinorNdisVersion = 10;
    c.OpenAdapterComplete = openComplete;
    c.CloseAdapterComplete = closeComplete;
    c.SendComplete = sendComplete;
    c.TransferDataComplete = transferComplete;
    c.ResetComplete = resetComplete;
    c.RequestComplete = requestComplete;
    c.Receive = receive;
    c.ReceiveComplete = receiveComplete;
    c.Status = status;
    c.StatusComplete = statusComplete;
    c.BindAdapter = bindAdapter;
    c.UnbindAdapter = unbindAdapter;
    c.UnloadProtocol = unloadProtocol;
    c.Name.Length = 6;
    c.Name.MaximumLength = 7;
    c.Name.Buffer = name;
    NdisRegisterProtocol(&st, &protocol, &c, sizeof(c));
    TRACE(("register status=#", st));
    if (st != WKN_SUCCESS) {
        NdisFreeBufferPool(bufferPool);
        NdisFreePacketPool(packetPool);
        return 0;
    }
    startResult = 1;
    return startResult;
}
