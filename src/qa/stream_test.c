/* Host test of the stream class's core (kernel/stream_core.c; design record
 * 0033, sections 3.3 to 3.7 and 8): the class's own source over a test
 * platform that holds the lock as a count, runs timers and deferred routines
 * when the test says, and a test minidriver whose routines do what each case
 * asks and record what the class did.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wks_types.h"
#include "../kernel/stream_core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks, failures;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define STATUS_SUCCESS 0
#define STATUS_CANCELLED ((NTSTATUS)0xC0000120L)
#define STATUS_DEVICE_NOT_READY ((NTSTATUS)0xC00000A3L)
#define STATUS_PENDING ((NTSTATUS)0x00000103L)

/* ------------------------------------------------------------- the test platform */

static int lockDepth, lockTakes;
static int threadId = 1;            /* who runs: changed to play another thread */
static VOID tLock(PVOID c, PUCHAR old) { (void)c; CHECK(lockDepth == 0); ++lockDepth; ++lockTakes; *old = 7; }
static VOID tUnlock(PVOID c, UCHAR old) { (void)c; CHECK(old == 7); CHECK(lockDepth == 1); --lockDepth; }
static PVOID tOwner(VOID) { return (PVOID)(ULONG_PTR)threadId; }

#define MAX_PEND 16
typedef struct { WKS_CB *Cb; ULONG Us, Gen; int Armed; } TIMER;
static TIMER timers[MAX_PEND];
static WKS_CB *defers[MAX_PEND];
static int deferPassive[MAX_PEND];
static int nDefers;
static int pauses;

static TIMER *timerOf(WKS_CB *cb)
{
    int i;
    for (i = 0; i < MAX_PEND; ++i) if (timers[i].Cb == cb) return &timers[i];
    for (i = 0; i < MAX_PEND; ++i) if (!timers[i].Cb) { timers[i].Cb = cb; return &timers[i]; }
    abort();
}
static VOID tSetTimer(PVOID c, WKS_CB *cb, ULONG us, ULONG gen)
{
    TIMER *t = timerOf(cb);
    (void)c;
    CHECK(lockDepth == 1);
    CHECK(!t->Armed);
    t->Armed = 1; t->Us = us; t->Gen = gen;
}
static BOOLEAN tCancelTimer(PVOID c, WKS_CB *cb)
{
    TIMER *t = timerOf(cb);
    (void)c;
    if (!t->Armed) return FALSE;
    t->Armed = 0;
    return TRUE;
}
static VOID tDefer(PVOID c, WKS_CB *cb, BOOLEAN passive)
{
    (void)c;
    if (nDefers >= MAX_PEND) abort();
    defers[nDefers] = cb;
    deferPassive[nDefers++] = passive;
}
/* Runs the first deferred routine, as a DPC or work item would. */
static int runDefer(void)
{
    WKS_CB *cb;
    if (!nDefers) return 0;
    cb = defers[0];
    memmove(defers, defers + 1, sizeof(defers[0]) * (MAX_PEND - 1));
    memmove(deferPassive, deferPassive + 1, sizeof(deferPassive[0]) * (MAX_PEND - 1));
    --nDefers;
    WksPriorityRun(cb);
    return 1;
}
static int fireTimer(WKS_CB *cb)
{
    TIMER *t = timerOf(cb);
    if (!t->Armed) return 0;
    t->Armed = 0;
    WksTimerFire(cb, t->Gen);
    return 1;
}
static VOID tPause(PVOID c) { (void)c; ++pauses; if (!runDefer()) { int i; for (i = 0; i < MAX_PEND; ++i) if (timers[i].Cb && timers[i].Armed) { fireTimer(timers[i].Cb); break; } } }
static int logs;
static VOID tLog(PVOID c, const char *t) { (void)c; (void)t; ++logs; }
static int raised, refs;
static VOID tRaise(PUCHAR old) { *old = (UCHAR)raised; raised = 1; }
static VOID tLower(UCHAR old) { raised = old; }
static VOID tRef(PVOID c) { (void)c; ++refs; }
static VOID tUnref(PVOID c) { (void)c; CHECK(refs > 0); --refs; }

static const WKS_PLAT plat = { tLock, tUnlock, tOwner, tSetTimer, tCancelTimer, tDefer, tPause, tLog, tRaise, tLower, tRef, tUnref };

/* ------------------------------------------------------------- the test minidriver */

/* What the minidriver does with the next SRB its receive routine gets. */
#define DO_HOLD      0      /* keeps it, asks for nothing */
#define DO_COMPLETE  1      /* completes it and asks for the next, by two notifications */
#define DO_ONECALL   2      /* StreamClassCompleteRequestAndMarkQueueReady */
#define DO_READY     3      /* keeps it, asks for the next */
static int action = DO_HOLD;
static WKS_DEVICE dev;
static WKS_INIT_DATA init;
static WKS_SRB *got[32];
static int nGot, inRoutineDepth, sawLockInRoutine, cancels, timeouts;
static WKS_SRB *cancelled[8], *timedOut[8];

static VOID devNotifyComplete(WKS_SRB *s)
{
    if (s->StreamObject) {
        WKS_STREAM *st = WksStreamFromObject(s->StreamObject);
        WksStreamNotify(st, WKS_StreamRequestComplete, s);
    } else WksDeviceNotify(&dev, WKS_DeviceRequestComplete, s);
}
static VOID readyFor(WKS_SRB *s)
{
    if (!s->StreamObject) WksDeviceNotify(&dev, WKS_ReadyForNextDeviceRequest, NULL);
    else if (s->Flags & WKS_SRB_HW_FLAGS_DATA_TRANSFER)
        WksStreamNotify(WksStreamFromObject(s->StreamObject), WKS_ReadyForNextStreamDataRequest, NULL);
    else WksStreamNotify(WksStreamFromObject(s->StreamObject), WKS_ReadyForNextStreamControlRequest, NULL);
}
static int doneDuringRoutine;
static VOID WKS_STREAMAPI receive(WKS_SRB *s)
{
    ++inRoutineDepth;
    sawLockInRoutine = lockDepth;
    got[nGot++] = s;
    switch (action) {
    case DO_COMPLETE: s->Status = STATUS_SUCCESS; devNotifyComplete(s); readyFor(s); break;
    case DO_ONECALL: s->Status = STATUS_SUCCESS; WksCompleteAndReady(s); break;
    case DO_READY: readyFor(s); break;
    default: break;
    }
    --inRoutineDepth;
}
static int cancelLock, cancelRaised, timeoutLock, cancelCompletes;
static VOID WKS_STREAMAPI cancel(WKS_SRB *s)
{
    cancelled[cancels++] = s; cancelLock = lockDepth; cancelRaised = raised;
    if (cancelCompletes) { s->Status = STATUS_CANCELLED; WksCompleteAndReady(s); }
}
/* timeoutCompletes: the handler gives the SRB back from within, as a minidriver's other thread may while it runs,
 * and timeoutStream is then read for its count of requests before the handler returns. */
static int timeoutCompletes;
static WKS_STREAM *timeoutStream;
static ULONG requestsInTimeout;
static VOID WKS_STREAMAPI timeout(WKS_SRB *s)
{
    timedOut[timeouts++] = s; timeoutLock = lockDepth;
    if (timeoutCompletes) {
        s->Status = STATUS_SUCCESS;
        WksCompleteAndReady(s);
        requestsInTimeout = WksStreamRequests(timeoutStream);
    }
}

/* The requests the test sends. */
typedef struct { WKS_REQ Req; int Done; NTSTATUS Status; int LockAtDone; int RoutineAtDone; } TREQ;
static int doneOrder[64], nDone;
static VOID onDone(WKS_REQ *r)
{
    TREQ *t = (TREQ *)r;
    ++t->Done;
    t->Status = r->Srb.Status;
    t->LockAtDone = lockDepth;
    t->RoutineAtDone = inRoutineDepth;
    if (inRoutineDepth) ++doneDuringRoutine;
    doneOrder[nDone++] = (int)(ULONG_PTR)r->Context;
}

static VOID reset(BOOLEAN sync)
{
    memset(timers, 0, sizeof(timers));
    nDefers = 0; nGot = 0; cancels = timeouts = 0; nDone = 0; doneDuringRoutine = 0; logs = 0;
    CHECK(refs == 0); refs = 0; raised = 0; cancelCompletes = 0;
    lockDepth = 0; threadId = 1; action = DO_HOLD;
    memset(&init, 0, sizeof(init));
    init.HwInitializationDataSize = sizeof(init);
    init.HwReceivePacket = receive;
    init.HwCancelPacket = cancel;
    init.HwRequestTimeoutHandler = timeout;
    init.TurnOffSynchronization = (BOOLEAN)!sync;
    WksDeviceInit(&dev, &plat, NULL, &init, &dev);
}
static VOID sendDev(TREQ *t, ULONG command, int id)
{
    memset(t, 0, sizeof(*t));
    WksReqInit(&t->Req, &dev, NULL, WKS_Q_DEVICE, command, onDone, (PVOID)(ULONG_PTR)id);
    WksSubmit(&t->Req);
}
static VOID sendStream(TREQ *t, WKS_STREAM *s, UCHAR q, ULONG command, int id)
{
    memset(t, 0, sizeof(*t));
    WksReqInit(&t->Req, &dev, s, q, command, onDone, (PVOID)(ULONG_PTR)id);
    WksSubmit(&t->Req);
}
static VOID openStream(WKS_STREAM *s)
{
    memset(s, 0, sizeof(*s));
    s->Object.ReceiveDataPacket = receive;
    s->Object.ReceiveControlPacket = receive;
    WksStreamInit(&dev, s);
}

/* ------------------------------------------------------------- cases */

static void deviceQueueSync(void)
{
    TREQ a, b, c;
    reset(TRUE);
    sendDev(&a, WKS_SRB_INITIALIZE_DEVICE, 1);
    CHECK(nGot == 1 && got[0] == &a.Req.Srb);
    CHECK(sawLockInRoutine == 1);
    CHECK(a.Req.Srb.TimeoutCounter == WKS_TIMEOUT_SECONDS && a.Req.Srb.TimeoutOriginal == WKS_TIMEOUT_SECONDS);
    CHECK(a.Req.Srb.Flags == 0 && a.Req.Srb.HwDeviceExtension == &dev);
    sendDev(&b, WKS_SRB_GET_STREAM_INFO, 2);
    CHECK(nGot == 1);                       /* not before a ready */
    /* Completion alone does not open the queue. */
    a.Req.Srb.Status = 5;
    WksDeviceNotify(&dev, WKS_DeviceRequestComplete, &a.Req.Srb);
    CHECK(a.Done == 1 && a.Status == 5 && a.LockAtDone == 0);
    CHECK(nGot == 1);
    /* The ready from outside a call (another thread) gives the next. */
    threadId = 2;
    WksDeviceNotify(&dev, WKS_ReadyForNextDeviceRequest, NULL);
    threadId = 1;
    CHECK(nGot == 2 && got[1] == &b.Req.Srb);
    /* A completion of what is not held is ignored. */
    WksDeviceNotify(&dev, WKS_DeviceRequestComplete, &a.Req.Srb);
    CHECK(a.Done == 1 && logs == 1);
    /* Completion and ready inside the routine: acted on once it returns,
     * the completion first, outside the lock, then the next SRB. */
    action = DO_COMPLETE;
    WksDeviceNotify(&dev, WKS_ReadyForNextDeviceRequest, NULL);   /* b still held */
    sendDev(&c, WKS_SRB_INITIALIZATION_COMPLETE, 3);
    CHECK(nGot == 3 && c.Done == 1 && c.RoutineAtDone == 0 && c.LockAtDone == 0);
    CHECK(doneDuringRoutine == 0);
    CHECK(lockDepth == 0);
    b.Req.Srb.Status = STATUS_SUCCESS;
    WksDeviceNotify(&dev, WKS_DeviceRequestComplete, &b.Req.Srb);
    CHECK(b.Done == 1);
}

static void completeAndReadyEachQueue(void)
{
    TREQ d1, d2, c1, c2, x1, x2;
    WKS_STREAM s;
    reset(TRUE);
    openStream(&s);
    action = DO_ONECALL;
    sendDev(&d1, WKS_SRB_OPEN_STREAM, 1);
    sendDev(&d2, WKS_SRB_CLOSE_STREAM, 2);
    CHECK(d1.Done == 1 && d2.Done == 1 && nGot == 2);
    sendStream(&c1, &s, WKS_Q_CONTROL, WKS_SRB_SET_STREAM_STATE, 3);
    sendStream(&c2, &s, WKS_Q_CONTROL, WKS_SRB_GET_STREAM_STATE, 4);
    CHECK(c1.Done == 1 && c2.Done == 1);
    CHECK(c1.Req.Srb.Flags == WKS_SRB_HW_FLAGS_STREAM_REQUEST);
    sendStream(&x1, &s, WKS_Q_DATA, WKS_SRB_READ_DATA, 5);
    sendStream(&x2, &s, WKS_Q_DATA, WKS_SRB_READ_DATA, 6);
    CHECK(x1.Done == 1 && x2.Done == 1 && nGot == 6);
    CHECK(x1.Req.Srb.Flags == (WKS_SRB_HW_FLAGS_STREAM_REQUEST | WKS_SRB_HW_FLAGS_DATA_TRANSFER));
    CHECK(doneDuringRoutine == 0);
    CHECK(WksStreamRequests(&s) == 0);
    /* The queues are each their own: a held data SRB does not stop control. */
    action = DO_HOLD;
    sendStream(&x1, &s, WKS_Q_DATA, WKS_SRB_READ_DATA, 7);
    sendStream(&x2, &s, WKS_Q_DATA, WKS_SRB_READ_DATA, 8);
    action = DO_ONECALL;
    sendStream(&c1, &s, WKS_Q_CONTROL, WKS_SRB_SET_STREAM_STATE, 9);
    CHECK(c1.Done == 1 && x1.Done == 0 && x2.Done == 0);
    CHECK(WksStreamRequests(&s) == 2);
    /* A ready for data from the stream gives x2. */
    WksStreamNotify(&s, WKS_ReadyForNextStreamDataRequest, NULL);
    CHECK(x2.Done == 1);                    /* given and answered in one call */
    WksStreamNotify(&s, WKS_StreamRequestComplete, &x1.Req.Srb);
    CHECK(x1.Done == 1);
    WksStreamRemove(&s);
}

static void syncOff(void)
{
    TREQ a, b;
    WKS_STREAM s;
    reset(FALSE);
    openStream(&s);
    sendDev(&a, WKS_SRB_INITIALIZE_DEVICE, 1);
    sendDev(&b, WKS_SRB_GET_STREAM_INFO, 2);
    CHECK(nGot == 2);                       /* at once, no ready needed */
    CHECK(sawLockInRoutine == 0);
    WksDeviceNotify(&dev, WKS_DeviceRequestComplete, &b.Req.Srb);
    CHECK(b.Done == 1 && a.Done == 0);
    action = DO_COMPLETE;
    sendStream(&b, &s, WKS_Q_DATA, WKS_SRB_READ_DATA, 3);
    CHECK(b.Done == 1);
    WksDeviceNotify(&dev, WKS_DeviceRequestComplete, &a.Req.Srb);
    CHECK(a.Done == 1);
}

static int timerRuns, timerLock, timerRearm;
static void syncOffTimer(void);
static int prioLock[8], prioRuns;
static VOID WKS_STREAMAPI prioHigh(PVOID c);
static WKS_CB *rearmCb;
static VOID WKS_STREAMAPI timerRoutine(PVOID c)
{
    (void)c;
    ++timerRuns;
    timerLock = lockDepth;
    if (timerRearm) { --timerRearm; WksScheduleTimer(rearmCb, 10000, timerRoutine, NULL); }
}
static void timersCase(void)
{
    WKS_CB *cb;
    WKS_STREAM s;
    TIMER *t;
    reset(TRUE);
    cb = WksCbFor(&dev, NULL);
    CHECK(cb == &dev.Cb);
    timerRuns = 0;
    WksScheduleTimer(cb, 10000, timerRoutine, NULL);
    t = timerOf(cb);
    CHECK(t->Armed && t->Us == 10000);
    /* Replaced: one run only. */
    WksScheduleTimer(cb, 20000, timerRoutine, NULL);
    CHECK(t->Armed && t->Us == 20000);
    CHECK(fireTimer(cb) && timerRuns == 1 && timerLock == 1);
    CHECK(cb->Outstanding == 0);
    /* A stale fire (generation of a replaced timer) runs nothing. */
    WksScheduleTimer(cb, 10000, timerRoutine, NULL);
    { ULONG old = t->Gen; t->Armed = 0; ++cb->Outstanding; WksTimerFire(cb, old - 1); }
    CHECK(timerRuns == 1);
    /* Cancelled by zero. */
    t->Armed = 1;
    WksScheduleTimer(cb, 0, timerRoutine, NULL);
    CHECK(!t->Armed && !fireTimer(cb) && timerRuns == 1);
    CHECK(cb->Outstanding == 0);            /* the stale fire returned, the cancelled timer taken off */
    /* A timer routine that sets itself again. */
    rearmCb = cb; timerRearm = 2;
    WksScheduleTimer(cb, 10000, timerRoutine, NULL);
    CHECK(fireTimer(cb) && fireTimer(cb) && fireTimer(cb) && !fireTimer(cb));
    CHECK(timerRuns == 4 && cb->Outstanding == 0);
    /* A stream's own timer. */
    openStream(&s);
    CHECK(WksCbFor(&dev, &s.Object) == &s.Cb);
    CHECK(WksCbFor(&dev, (WKS_STREAM_OBJECT *)&dev) == NULL);
    WksScheduleTimer(&s.Cb, 5, timerRoutine, NULL);
    CHECK(fireTimer(&s.Cb) && timerRuns == 5);
    /* Drain: a pending timer cancelled, nothing left. */
    WksScheduleTimer(&s.Cb, 5, timerRoutine, NULL);
    WksDrain(&s.Cb);
    CHECK(!timerOf(&s.Cb)->Armed && s.Cb.Outstanding == 0 && timerRuns == 5);
    WksStreamRemove(&s);
}

static WKS_CB *prioCb;
static VOID WKS_STREAMAPI prioHigh(PVOID c) { (void)c; prioLock[prioRuns++] = lockDepth; }
static VOID WKS_STREAMAPI prioLow(PVOID c)
{
    (void)c;
    prioLock[prioRuns++] = lockDepth;
    /* Back to the class's synchronization from a Low routine. */
    WksCallAtPriority(prioCb, WKS_PRIORITY_LOW_TO_HIGH, prioHigh, NULL);
}
static void priorities(void)
{
    WKS_CB *cb;
    reset(TRUE);
    cb = prioCb = &dev.Cb;
    prioRuns = 0;
    WksCallAtPriority(cb, WKS_PRIORITY_HIGH, prioHigh, NULL);
    CHECK(nDefers == 1 && !deferPassive[0]);
    /* A second request queues behind the first (record 0033, section 11). */
    WksCallAtPriority(cb, WKS_PRIORITY_DISPATCH, prioHigh, NULL);
    CHECK(nDefers == 1 && logs == 0);
    CHECK(runDefer() && prioRuns == 1 && prioLock[0] == 1);
    CHECK(nDefers == 1 && !deferPassive[0]);
    CHECK(runDefer() && prioRuns == 2 && prioLock[1] == 0);
    CHECK(nDefers == 0);
    WksCallAtPriority(cb, WKS_PRIORITY_LOW, prioLow, NULL);
    CHECK(nDefers == 1 && deferPassive[0]);
    CHECK(runDefer() && prioRuns == 3 && prioLock[2] == 0);
    CHECK(nDefers == 1 && !deferPassive[0]);    /* LowToHigh asked from inside Low */
    CHECK(runDefer() && prioRuns == 4 && prioLock[3] == 1);
    CHECK(cb->Outstanding == 0);
    /* Drain waits for a deferred call still to come; its slot emptied. */
    WksCallAtPriority(cb, WKS_PRIORITY_HIGH, prioHigh, NULL);
    pauses = 0;
    WksDrain(cb);
    CHECK(pauses == 1 && prioRuns == 4 && cb->Outstanding == 0);
}

static void syncOffTimer(void)
{
    reset(FALSE);
    timerRuns = 0; timerRearm = 0;
    WksScheduleTimer(&dev.Cb, 100, timerRoutine, NULL);
    CHECK(fireTimer(&dev.Cb) && timerRuns == 1 && timerLock == 0);
    prioRuns = 0;
    WksCallAtPriority(&dev.Cb, WKS_PRIORITY_HIGH, prioHigh, NULL);
    CHECK(runDefer() && prioRuns == 1 && prioLock[0] == 1);
    CHECK(refs == 0);
}

static void timeoutsCase(void)
{
    TREQ a, b;
    int i;
    reset(TRUE);
    action = DO_READY;
    sendDev(&a, WKS_SRB_INITIALIZE_DEVICE, 1);
    sendDev(&b, WKS_SRB_GET_STREAM_INFO, 2);
    b.Req.Srb.TimeoutCounter = 0;           /* the minidriver queued it */
    for (i = 0; i < WKS_TIMEOUT_SECONDS - 1; ++i) WksTick(&dev);
    CHECK(timeouts == 0 && a.Req.Srb.TimeoutCounter == 1);
    WksTick(&dev);
    CHECK(timeouts == 1 && timedOut[0] == &a.Req.Srb);
    WksTick(&dev); WksTick(&dev);
    CHECK(timeouts == 1);                   /* once, and never b */
    CHECK(a.Done == 0);                     /* the class completes nothing itself */
    WksCompleteAndReady(&a.Req.Srb);
    WksCompleteAndReady(&b.Req.Srb);
    CHECK(a.Done == 1 && b.Done == 1);
}

static void cancels_(void)
{
    TREQ a, b;
    reset(TRUE);
    sendDev(&a, WKS_SRB_INITIALIZE_DEVICE, 1);
    sendDev(&b, WKS_SRB_GET_STREAM_INFO, 2);
    WksCancel(&b.Req);                      /* queued: the minidriver never sees it */
    CHECK(b.Done == 1 && b.Status == STATUS_CANCELLED && nGot == 1);
    WksCancel(&a.Req);                      /* held: HwCancelPacket, once */
    WksCancel(&a.Req);
    CHECK(cancels == 1 && cancelled[0] == &a.Req.Srb && a.Done == 0 && cancelLock == 1);
    WksCompleteAndReady(&a.Req.Srb);
    CHECK(a.Done == 1);
    /* Cancelled before it was sent: answered at its submission, never seen. */
    memset(&b, 0, sizeof(b));
    WksReqInit(&b.Req, &dev, NULL, WKS_Q_DEVICE, WKS_SRB_GET_STREAM_INFO, onDone, (PVOID)(ULONG_PTR)3);
    WksCancel(&b.Req);
    CHECK(b.Done == 0);
    WksSubmit(&b.Req);
    CHECK(b.Done == 1 && b.Status == STATUS_CANCELLED && nGot == 1);
}

/* With synchronization off: the minidriver's routines with the lock released. */
static int cancelInside;
static WKS_REQ *cancelTarget;
static VOID WKS_STREAMAPI receiveThenCancel(WKS_SRB *s)
{
    got[nGot++] = s;
    sawLockInRoutine = lockDepth;
    /* A cancel while the request routine runs: given to HwCancelPacket only
     * once the routine has returned. */
    if (cancelInside) { WksCancel(cancelTarget); CHECK(cancels == 0); }
    if (action == DO_COMPLETE) { s->Status = STATUS_SUCCESS; WksDeviceNotify(&dev, WKS_DeviceRequestComplete, s); }
}
static void syncOffCallbacks(void)
{
    TREQ a, b;
    reset(FALSE);
    init.HwReceivePacket = receiveThenCancel;
    /* Completed inside its own routine: handed back after the routine returns. */
    action = DO_COMPLETE;
    memset(&a, 0, sizeof(a));
    WksReqInit(&a.Req, &dev, NULL, WKS_Q_DEVICE, WKS_SRB_INITIALIZE_DEVICE, onDone, (PVOID)(ULONG_PTR)1);
    WksSubmit(&a.Req);
    CHECK(a.Done == 1 && a.RoutineAtDone == 0 && a.LockAtDone == 0 && sawLockInRoutine == 0);
    /* Cancelled during its routine: HwCancelPacket after it, with no lock, raised. */
    action = DO_HOLD;
    cancelInside = 1;
    memset(&b, 0, sizeof(b));
    WksReqInit(&b.Req, &dev, NULL, WKS_Q_DEVICE, WKS_SRB_GET_STREAM_INFO, onDone, (PVOID)(ULONG_PTR)2);
    cancelTarget = &b.Req;
    WksSubmit(&b.Req);
    cancelInside = 0;
    CHECK(cancels == 1 && cancelled[0] == &b.Req.Srb && cancelLock == 0 && cancelRaised == 1 && raised == 0);
    CHECK(b.Done == 0);
    /* A cancel routine that completes the SRB itself. */
    cancelCompletes = 1;
    WksCancelHeld(&dev, NULL);              /* b has been asked already: nothing */
    CHECK(cancels == 1);
    WksCompleteAndReady(&b.Req.Srb);
    CHECK(b.Done == 1);
    memset(&b, 0, sizeof(b));
    WksReqInit(&b.Req, &dev, NULL, WKS_Q_DEVICE, WKS_SRB_GET_STREAM_INFO, onDone, (PVOID)(ULONG_PTR)3);
    WksSubmit(&b.Req);
    WksCancel(&b.Req);
    CHECK(cancels == 2 && b.Done == 1 && b.Status == STATUS_CANCELLED && b.LockAtDone == 0);
    /* Time-out and timer routines with no lock. */
    memset(&b, 0, sizeof(b));
    WksReqInit(&b.Req, &dev, NULL, WKS_Q_DEVICE, WKS_SRB_GET_STREAM_INFO, onDone, (PVOID)(ULONG_PTR)4);
    WksSubmit(&b.Req);
    { int i; for (i = 0; i < WKS_TIMEOUT_SECONDS; ++i) WksTick(&dev); }
    CHECK(timeouts == 1 && timeoutLock == 0);
    WksCompleteAndReady(&b.Req.Srb);
    CHECK(b.Done == 1);
    CHECK(refs == 0);
}

/* With synchronization off, a stream's SRB given back while its time-out handler runs: it stays counted as the
 * stream's until the handler has returned, so that a close waiting for the stream's requests does not go on, and free
 * what the handler may still use, under it. */
static void syncOffTimeoutCount(void)
{
    TREQ x;
    WKS_STREAM s;
    int i;
    reset(FALSE);
    openStream(&s);
    sendStream(&x, &s, WKS_Q_DATA, WKS_SRB_READ_DATA, 1);
    CHECK(nGot == 1 && WksStreamRequests(&s) == 1);
    timeoutCompletes = 1; timeoutStream = &s; requestsInTimeout = 99;
    for (i = 0; i < WKS_TIMEOUT_SECONDS; ++i) WksTick(&dev);
    timeoutCompletes = 0;
    CHECK(timeouts == 1 && timeoutLock == 0);
    CHECK(requestsInTimeout == 1);          /* given back, but its handler still running */
    CHECK(x.Done == 1 && x.RoutineAtDone == 0 && WksStreamRequests(&s) == 0);
    CHECK(refs == 0);
    WksStreamRemove(&s);
}

static void uninitAndReset(void)
{
    TREQ a, b;
    WKS_STREAM s;
    TREQ x1, x2, x3;
    reset(TRUE);
    /* M1's form: SRB_UNINITIALIZE_DEVICE completed, the queue not made ready. */
    sendDev(&a, WKS_SRB_UNINITIALIZE_DEVICE, 1);
    WksDeviceNotify(&dev, WKS_DeviceRequestComplete, &a.Req.Srb);
    CHECK(a.Done == 1);
    sendDev(&b, WKS_SRB_INITIALIZE_DEVICE, 2);
    CHECK(nGot == 1);                       /* not given: the queue is closed */
    WksResetDeviceQueue(&dev);              /* failed: nothing may wait over a reset */
    CHECK(b.Done == 1 && b.Status == STATUS_DEVICE_NOT_READY);
    sendDev(&b, WKS_SRB_INITIALIZE_DEVICE, 3);
    CHECK(nGot == 2);
    WksCompleteAndReady(&b.Req.Srb);
    /* Queued and held SRBs of a stream at its cleanup. */
    openStream(&s);
    sendStream(&x1, &s, WKS_Q_DATA, WKS_SRB_READ_DATA, 4);
    sendStream(&x2, &s, WKS_Q_DATA, WKS_SRB_READ_DATA, 5);
    sendStream(&x3, &s, WKS_Q_DATA, WKS_SRB_READ_DATA, 6);
    CHECK(WksStreamRequests(&s) == 3);
    WksFailQueued(&dev, &s, STATUS_CANCELLED);
    CHECK(x2.Done == 1 && x3.Done == 1 && x1.Done == 0 && x2.Status == STATUS_CANCELLED);
    WksCancelHeld(&dev, &s);
    WksCancelHeld(&dev, &s);
    CHECK(cancels == 1 && cancelled[0] == &x1.Req.Srb);
    CHECK(WksStreamRequests(&s) == 1);
    WksStreamNotify(&s, WKS_StreamRequestComplete, &x1.Req.Srb);
    CHECK(x1.Done == 1 && WksStreamRequests(&s) == 0);
    /* A completion on the wrong stream is refused. */
    WksStreamRemove(&s);
}

static void lookups(void)
{
    TREQ a;
    WKS_SRB fake;
    reset(TRUE);
    memset(&fake, 0, sizeof(fake));
    CHECK(WksReqFromSrb(&fake) == NULL && WksReqFromSrb(NULL) == NULL);
    CHECK(WksStreamFromObject(NULL) == NULL);
    sendDev(&a, WKS_SRB_INITIALIZE_DEVICE, 1);
    CHECK(WksReqFromSrb(&a.Req.Srb) == &a.Req);
    WksCompleteAndReady(&a.Req.Srb);
    CHECK(WksReqFromSrb(&a.Req.Srb) == NULL);  /* answered: no longer the class's */
    WksCompleteAndReady(&fake);                /* ignored */
    CHECK(a.Done == 1);
}

int main(void)
{
    deviceQueueSync();
    completeAndReadyEachQueue();
    syncOff();
    timersCase();
    priorities();
    timeoutsCase();
    cancels_();
    syncOffCallbacks();
    syncOffTimer();
    syncOffTimeoutCount();
    uninitAndReset();
    lookups();
    CHECK(lockDepth == 0 && refs == 0);
    printf("stream_test: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
