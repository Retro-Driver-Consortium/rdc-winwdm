/* The stream class's core (design record 0033, sections 3.4, 3.5 and 3.7):
 * the three queues of a device and its streams, the class's synchronization,
 * the notifications that hand SRBs back and open a queue again, cancels,
 * time-outs, timers and priority routines. Plain C over the platform calls
 * of WKS_PLAT, so that the build host's test (qa/stream_test.c) runs the
 * same code; the WDM side (stream.c) gives the platform from the kernel's
 * spin locks, DPCs, timers and work items, and the requests' completion.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_STREAM_CORE_H
#define WINWDM_STREAM_CORE_H

#include "stream_abi.h"

typedef struct WKS_LINK { struct WKS_LINK *Next, *Prev; } WKS_LINK;

struct WKS_DEVICE;
struct WKS_STREAM;
struct WKS_REQ;

typedef struct WKS_PRIORITY_CALL {
    WKS_LINK Link;
    WKS_CONTEXT_ROUTINE Routine;
    PVOID Context;
    ULONG Priority;
} WKS_PRIORITY_CALL;

/* The holder of a timer and a priority queue: the device and each stream. */
typedef struct WKS_CB {
    struct WKS_DEVICE *Device;
    WKS_CONTEXT_ROUTINE TimerRoutine;
    PVOID TimerContext;
    ULONG TimerGeneration;
    BOOLEAN TimerSet;
    WKS_LINK Priorities;
    WKS_PRIORITY_CALL InlinePriority[2];
    BOOLEAN PriorityScheduled;
    BOOLEAN PriorityDraining;
    LONG Running;                   /* routines of this holder running now */
    LONG Outstanding;               /* platform timers and deferred calls not yet returned */
    PVOID PlatTimer;                /* the platform's timer and deferred call for this holder */
    PVOID PlatDefer;
} WKS_CB;

typedef struct WKS_QUEUE {
    WKS_LINK Waiting;
    BOOLEAN Ready;
} WKS_QUEUE;

#define WKS_Q_DEVICE  0
#define WKS_Q_CONTROL 1
#define WKS_Q_DATA    2

#define WKS_ST_NEW    0
#define WKS_ST_QUEUED 1
#define WKS_ST_HELD   2
#define WKS_ST_DONE   3

#define WKS_REQ_MAGIC    0x51525357UL   /* "WSRQ" */
#define WKS_STREAM_MAGIC 0x54535357UL   /* "WSST" */
#define WKS_DEVICE_MAGIC 0x56445357UL   /* "WSDV" */

/* The time-out every SRB is given (record 0033, question 326), in seconds. */
#define WKS_TIMEOUT_SECONDS 15

typedef VOID (*WKS_DONE)(struct WKS_REQ *req);

typedef struct WKS_REQ {
    WKS_SRB Srb;                    /* first: the minidriver's pointer is the record's */
    ULONG Magic;
    WKS_LINK Link;                  /* in its queue, the held list or the done list */
    struct WKS_DEVICE *Device;
    struct WKS_STREAM *Stream;
    UCHAR Queue;
    UCHAR State;
    BOOLEAN CancelAsked;
    BOOLEAN TimedOut;
    BOOLEAN CancelPending;          /* cancelled before it was sent */
    BOOLEAN CancelDeferred;         /* cancelled while its routine was being called, synchronization off */
    BOOLEAN DonePending;            /* given back while Busy: completed when Busy ends */
    UCHAR Busy;                     /* calls of the minidriver with this SRB in progress, the lock released */
    ULONG TickGeneration;
    WKS_DONE Done;                  /* called once, outside the class's lock */
    PVOID Context;
} WKS_REQ;

typedef struct WKS_STREAM {
    WKS_STREAM_OBJECT Object;       /* first: the minidriver's pointer is the record's */
    ULONG Magic;
    struct WKS_DEVICE *Device;
    WKS_QUEUE Control, Data;
    WKS_CB Cb;
    WKS_LINK Link;
    ULONG Requests;                 /* SRBs of the stream queued or held */
    PVOID Context;                  /* the WDM side's */
} WKS_STREAM;

typedef struct WKS_PLAT {
    /* The device's spin lock; Lock gives back what Unlock needs. */
    VOID (*Lock)(PVOID context, PUCHAR old);
    VOID (*Unlock)(PVOID context, UCHAR old);
    /* Who is running: the kernel's current thread, the same for every
     * routine a processor runs at DISPATCH_LEVEL while the lock is held. */
    PVOID (*Owner)(VOID);
    /* Sets the holder's timer; when it fires the platform calls
     * WksTimerFire(cb, generation) at DISPATCH_LEVEL. */
    VOID (*SetTimer)(PVOID context, WKS_CB *cb, ULONG microseconds, ULONG generation);
    /* TRUE when the timer was taken off before it fired: WksTimerFire will not come. */
    BOOLEAN (*CancelTimer)(PVOID context, WKS_CB *cb);
    /* Calls WksPriorityRun(cb) once: at PASSIVE_LEVEL when passive, else at DISPATCH_LEVEL. */
    VOID (*Defer)(PVOID context, WKS_CB *cb, BOOLEAN passive);
    /* Waits a little at PASSIVE_LEVEL, for a routine running elsewhere to end. */
    VOID (*Pause)(PVOID context);
    VOID (*Log)(PVOID context, const char *text);
    /* To DISPATCH_LEVEL and back, around a routine called with the lock
     * released (synchronization off). */
    VOID (*Raise)(PUCHAR old);
    VOID (*Lower)(UCHAR old);
    /* A reference to the device the platform context belongs to, held by
     * the core from before it takes the lock to after it lets it go, so that
     * a completion that leads to the device's removal cannot free it under
     * the core (record 0033, section 3.2). */
    VOID (*Ref)(PVOID context);
    VOID (*Unref)(PVOID context);
} WKS_PLAT;

typedef struct WKS_DEVICE {
    ULONG Magic;
    const WKS_PLAT *Plat;
    PVOID PlatContext;
    const WKS_INIT_DATA *Init;
    BOOLEAN Sync;
    VOID (*Invoke)(struct WKS_DEVICE *, WKS_CONTEXT_ROUTINE, PVOID);
    VOID (*InvokePriority)(struct WKS_DEVICE *, WKS_CONTEXT_ROUTINE, PVOID);
    PVOID (*AllocatePriority)(ULONG size);
    VOID (*FreePriority)(PVOID call);
    VOID (*BeforeInitialize)(struct WKS_DEVICE *);
    PVOID HwDeviceExtension;
    WKS_QUEUE Queue;
    WKS_LINK Held;                  /* every SRB the minidriver holds */
    WKS_LINK Done;                  /* answered, to complete outside the lock */
    WKS_LINK Streams;
    WKS_CB Cb;
    BOOLEAN InCall;
    PVOID CallOwner;
    ULONG TickGeneration;
    ULONG LoggedEvents;             /* one line per kind of ignored notification */
} WKS_DEVICE;

VOID WksRunSerialized(WKS_DEVICE *dev, WKS_CONTEXT_ROUTINE routine, PVOID context);
VOID WksDeviceInit(WKS_DEVICE *dev, const WKS_PLAT *plat, PVOID platContext, const WKS_INIT_DATA *init, PVOID hwDeviceExtension);
VOID WksStreamInit(WKS_DEVICE *dev, WKS_STREAM *stream);
VOID WksStreamRemove(WKS_STREAM *stream);
VOID WksReqInit(WKS_REQ *req, WKS_DEVICE *dev, WKS_STREAM *stream, UCHAR queue, ULONG command, WKS_DONE done, PVOID context);

/* Sends the SRB of a request to its queue (or at once without the class's
 * synchronization); its Done is called when the minidriver gives it back. */
VOID WksSubmit(WKS_REQ *req);

/* The minidriver's notifications. */
VOID WksDeviceNotify(WKS_DEVICE *dev, ULONG type, WKS_SRB *srb);
VOID WksStreamNotify(WKS_STREAM *stream, ULONG type, WKS_SRB *srb);
VOID WksCompleteAndReady(WKS_SRB *srb);

/* Lookups of what the minidriver hands back; NULL when it is not the class's. */
WKS_REQ *WksReqFromSrb(WKS_SRB *srb);
WKS_STREAM *WksStreamFromObject(WKS_STREAM_OBJECT *object);

/* Timers and priority routines: cb is the device's (stream NULL) or the stream's. */
WKS_CB *WksCbFor(WKS_DEVICE *dev, WKS_STREAM_OBJECT *object);
VOID WksScheduleTimer(WKS_CB *cb, ULONG microseconds, WKS_CONTEXT_ROUTINE routine, PVOID context);
VOID WksCallAtPriority(WKS_CB *cb, ULONG priority, WKS_CONTEXT_ROUTINE routine, PVOID context);
VOID WksTimerFire(WKS_CB *cb, ULONG generation);
VOID WksPriorityRun(WKS_CB *cb);
/* The holder's timer cancelled and its priority queue emptied, then a wait (Pause) for
 * every routine of it running and every platform call of it to return. */
VOID WksDrain(WKS_CB *cb);

/* A cancel of a request: taken off its queue if it is there, else
 * HwCancelPacket once if the minidriver holds it. */
VOID WksCancel(WKS_REQ *req);
/* Every SRB queued for the stream (NULL: the device and every stream)
 * completed with status; nothing held is touched. */
VOID WksFailQueued(WKS_DEVICE *dev, WKS_STREAM *stream, NTSTATUS status);
/* HwCancelPacket for each SRB of the stream the minidriver holds. */
VOID WksCancelHeld(WKS_DEVICE *dev, WKS_STREAM *stream);
/* The SRBs of a stream queued or held, read under the lock. */
ULONG WksStreamRequests(WKS_STREAM *stream);
/* The device queue made ready with nothing in it (record 0033, section 3.3). */
VOID WksResetDeviceQueue(WKS_DEVICE *dev);
/* The one-second pass of the time-outs. */
VOID WksTick(WKS_DEVICE *dev);

#endif
