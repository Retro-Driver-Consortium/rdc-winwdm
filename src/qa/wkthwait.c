/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */

/* WKTHWAIT.SYS, a test-only guest probe of design record 0137: how a system
 * thread is joined. It runs, in DriverEntry and at PASSIVE_LEVEL, the join a
 * network driver of other origin uses to stop its worker (create the thread,
 * reference its handle with a NULL type, close the handle, signal the
 * worker's stop event, wait on the thread object, dereference it) and the
 * neighbouring forms, and prints every step to debug port 0E9h.
 *
 * The legs run least risky first, each after a BEGIN line, so that the last
 * BEGIN line of a log names the leg a fault belongs to:
 *
 *   dump   the addresses the nine names of the record resolved to (the
 *          image's own import slots) and the first bytes of each target;
 *          nothing is called
 *   base   create, reference, close, stop by event, dereference; no wait on
 *          the thread object
 *   object (a) the join above: wait on the thread object, first with a
 *          timeout, then with none as the driver of other origin does
 *   timeout (d) wait with a timeout on a thread that has not exited
 *   exited (e) wait on a thread that has already exited
 *   multi  (c) KeWaitForMultipleObjects on the thread object and an event
 *   handle (b) the three-argument ZwWaitForSingleObject on the thread handle
 *
 * What guards a leg: every wait that can be given a timeout has one; a wait
 * with no timeout is made only after the same wait with a timeout returned
 * STATUS_SUCCESS, except in the isolated object-no-timeout build. A
 * worker's own event, not the thread object, tells the
 * probe that the worker is past its last use of this image's data; the
 * handle wait is not called where its target is the five-argument wait or
 * returns with a stack other than three arguments' (it is printed as
 * SKIP), and the stack pointer is restored around it where it is called. No
 * structured exception handling is used: a frame handler is one more import
 * and has no reading on the Windows 98 family, so a fault inside a system
 * routine ends the run there and the BEGIN line attributes it.
 *
 * WK_THWAIT_LEGS (a bit per leg, in the order above from bit 0) leaves legs
 * out at compile time, for a reading that isolates one. Bit 7 is the second
 * half of object, the wait with no timeout: with bit 2 it runs only after
 * the wait with a timeout returned STATUS_SUCCESS, without bit 2 it runs on
 * its own, and with bit 7 clear it is not built.
 * WK_THWAIT_NO_ZW
 * builds the image without the ZwWaitForSingleObject import (WKTHWAIN.SYS),
 * for a system whose loader has no such name. WK_THWAIT_FORCE_ZW calls the
 * handle wait whatever its target looks like.
 *
 * DriverEntry returns STATUS_UNSUCCESSFUL, so that nothing stays behind,
 * except where a worker was not seen to end: then it returns STATUS_SUCCESS
 * and the image stays, since that worker may still run in it. */

#include <ntddk.h>
#include "wkcc.h"

#define WK_IMPORT(name) extern PVOID _imp__##name;
#include "wkthwait_imports.h"
#undef WK_IMPORT
#define CALL(name, type) ((type)_imp__##name)

#ifndef WK_THWAIT_LEGS
#define WK_THWAIT_LEGS 0xff
#endif
#define LEG_DUMP 0x01
#define LEG_BASE 0x02
#define LEG_OBJECT 0x04
#define LEG_TIMEOUT 0x08
#define LEG_EXITED 0x10
#define LEG_MULTI 0x20
#define LEG_HANDLE 0x40
#define LEG_OBJECT_NO_TIMEOUT 0x80

/* Windows 2000 DDK ntddk.h PROBE_THREAD_ACCESS, accepted by NTKERN. */
#define PROBE_THREAD_ACCESS 0x001f03ffUL

/* The access the driver of other origin asks PsCreateSystemThread for. */
#define VENDOR_THREAD_ACCESS 0x001fffffUL

typedef NTSTATUS (NTAPI *CREATE_THREAD)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID,
                                        PKSTART_ROUTINE, PVOID);
typedef NTSTATUS (NTAPI *TERMINATE_THREAD)(NTSTATUS);
typedef NTSTATUS (NTAPI *REFERENCE_HANDLE)(HANDLE, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE, PVOID *,
                                           POBJECT_HANDLE_INFORMATION);
typedef VOID (FASTCALL *DEREFERENCE)(PVOID);
typedef NTSTATUS (NTAPI *CLOSE)(HANDLE);
typedef NTSTATUS (NTAPI *WAIT_ONE)(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
typedef NTSTATUS (NTAPI *WAIT_MANY)(ULONG, PVOID *, WAIT_TYPE, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN,
                                    PLARGE_INTEGER, PKWAIT_BLOCK);
typedef VOID (NTAPI *INIT_EVENT)(PKEVENT, EVENT_TYPE, BOOLEAN);
typedef LONG (NTAPI *SET_EVENT)(PKEVENT, KPRIORITY, BOOLEAN);
typedef NTSTATUS (NTAPI *DELAY)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
typedef PVOID (NTAPI *CURRENT_THREAD)(VOID);

/* A worker and what it shares with the probe. The records are static: a
 * worker that outlives its leg still finds its own. */
typedef struct {
    KEVENT Stop;     /* set by the probe: the worker is to end */
    KEVENT Ready;    /* set by the worker once it runs */
    KEVENT Done;     /* set by the worker as its last use of this record */
    PVOID Self;      /* the worker's KeGetCurrentThread */
    BOOLEAN Returns; /* return from the routine instead of terminating */
    HANDLE Handle;
    PVOID Object;
} WORKER;

/* Three base workers, two object workers and one per remaining wait leg. */
static WORKER workers[9];
static ULONG nextWorker;
static ULONG failures;
static ULONG stranded;

static VOID line(const char *text)
{
    const char *p;
    for (p = text; *p; ++p) WkCcOutByte(0xe9, (UCHAR)*p);
    WkCcOutByte(0xe9, '\n');
}

static char *append(char *out, const char *text)
{
    while (*text) *out++ = *text++;
    *out = 0;
    return out;
}

static char *hex(char *out, ULONG value)
{
    static const char digits[] = "0123456789ABCDEF";
    int shift;
    for (shift = 28; shift >= 0; shift -= 4) *out++ = digits[(value >> shift) & 15];
    *out = 0;
    return out;
}

/* "WKTHWAIT <leg> <key>=<value>". */
static VOID note(const char *leg, const char *key, ULONG value)
{
    char text[112];
    hex(append(append(append(append(append(text, "WKTHWAIT "), leg), " "), key), "="), value);
    line(text);
}

static VOID begin(const char *leg)
{
    char text[64];
    append(append(append(text, "WKTHWAIT "), leg), " BEGIN");
    line(text);
}

/* The leg's end line: PASS or FAIL with the status that decided it. */
static VOID end(const char *leg, BOOLEAN ok, NTSTATUS status)
{
    char text[96];
    hex(append(append(append(append(text, "WKTHWAIT "), leg), ok ? " PASS" : " FAIL"), " status="), (ULONG)status);
    if (!ok) ++failures;
    line(text);
}

static VOID skip(const char *leg, const char *why)
{
    char text[112];
    append(append(append(append(text, "WKTHWAIT "), leg), " SKIP "), why);
    line(text);
}

/* A relative time; no 64-bit multiply (the image has no helper library). */
static PLARGE_INTEGER ms(PLARGE_INTEGER time, ULONG milliseconds)
{
    ULONG ticks = milliseconds * 10000; /* at most 10 s here: fits */

    time->LowPart = 0 - ticks;
    time->HighPart = ticks ? -1 : 0;
    return time;
}

static NTSTATUS waitEvent(PKEVENT event, ULONG milliseconds)
{
    LARGE_INTEGER time;
    return CALL(KeWaitForSingleObject, WAIT_ONE)(event, Executive, KernelMode, FALSE, ms(&time, milliseconds));
}

static VOID settle(ULONG milliseconds)
{
    LARGE_INTEGER time;
    (void)CALL(KeDelayExecutionThread, DELAY)(KernelMode, FALSE, ms(&time, milliseconds));
}

/* The worker: sleeps in a loop until its stop event is set, then ends. */
static VOID NTAPI workerRoutine(PVOID context)
{
    WORKER *w = (WORKER *)context;
    BOOLEAN returns = w->Returns;

    w->Self = CALL(KeGetCurrentThread, CURRENT_THREAD)();
    (void)CALL(KeSetEvent, SET_EVENT)(&w->Ready, 0, FALSE);
    while (waitEvent(&w->Stop, 50) != STATUS_SUCCESS) { }
    (void)CALL(KeSetEvent, SET_EVENT)(&w->Done, 0, FALSE);
    if (returns) return;
    (void)CALL(PsTerminateSystemThread, TERMINATE_THREAD)(STATUS_SUCCESS);
}

/* Create a worker and wait until it runs. NULL with the leg's lines printed
 * where the system refuses the thread or the worker never starts. */
static WORKER *start(const char *leg, ULONG access, BOOLEAN returns, NTSTATUS *status)
{
    WORKER *w;

    if (nextWorker >= sizeof(workers) / sizeof(workers[0])) {
        *status = STATUS_INSUFFICIENT_RESOURCES;
        return NULL;
    }
    w = &workers[nextWorker++];
    CALL(KeInitializeEvent, INIT_EVENT)(&w->Stop, NotificationEvent, FALSE);
    CALL(KeInitializeEvent, INIT_EVENT)(&w->Ready, NotificationEvent, FALSE);
    CALL(KeInitializeEvent, INIT_EVENT)(&w->Done, NotificationEvent, FALSE);
    w->Self = NULL;
    w->Returns = returns;
    w->Handle = NULL;
    w->Object = NULL;
    note(leg, "create_access", access);
    *status = CALL(PsCreateSystemThread, CREATE_THREAD)(&w->Handle, access, NULL, NULL, NULL, workerRoutine, w);
    note(leg, "create_status", (ULONG)*status);
    if (!NT_SUCCESS(*status)) return NULL;
    note(leg, "handle", (ULONG)(ULONG_PTR)w->Handle);
    *status = waitEvent(&w->Ready, 5000);
    note(leg, "ready_status", (ULONG)*status);
    if (*status != STATUS_SUCCESS) {
        /* A thread that may still start: the image has to stay for it. */
        ++stranded;
        (void)CALL(KeSetEvent, SET_EVENT)(&w->Stop, 0, FALSE);
        return NULL;
    }
    note(leg, "worker_thread", (ULONG)(ULONG_PTR)w->Self);
    return w;
}

/* ObReferenceObjectByHandle with a NULL type, as the driver of other origin
 * calls it, then the handle closed. */
static NTSTATUS reference(const char *leg, WORKER *w, ULONG access, BOOLEAN close)
{
    NTSTATUS status, closed;

    status = CALL(ObReferenceObjectByHandle, REFERENCE_HANDLE)(w->Handle, access, NULL, KernelMode, &w->Object, NULL);
    note(leg, "reference_status", (ULONG)status);
    if (!NT_SUCCESS(status)) {
        w->Object = NULL;
        return status;
    }
    note(leg, "object", (ULONG)(ULONG_PTR)w->Object);
    note(leg, "object_is_worker_thread", w->Object == w->Self);
    if (close) {
        closed = CALL(ZwClose, CLOSE)(w->Handle);
        note(leg, "close_status", (ULONG)closed);
        w->Handle = NULL;
        if (!NT_SUCCESS(closed)) return closed;
    }
    return status;
}

/* Tell the worker to end and wait, on its own event, until it is past its
 * record; then give it time to leave this image. */
static NTSTATUS stop(const char *leg, WORKER *w)
{
    NTSTATUS status;

    (void)CALL(KeSetEvent, SET_EVENT)(&w->Stop, 0, FALSE);
    status = waitEvent(&w->Done, 10000);
    note(leg, "done_status", (ULONG)status);
    if (status != STATUS_SUCCESS) ++stranded;
    else settle(500);
    return status;
}

static VOID release(const char *leg, WORKER *w)
{
    if (w->Handle) {
        note(leg, "close_status", (ULONG)CALL(ZwClose, CLOSE)(w->Handle));
        w->Handle = NULL;
    }
    if (w->Object) {
        CALL(ObfDereferenceObject, DEREFERENCE)(w->Object);
        w->Object = NULL;
        note(leg, "dereferenced", 1);
    }
}

static NTSTATUS waitObject(const char *leg, const char *key, PVOID object, PLARGE_INTEGER timeout)
{
    NTSTATUS status;
    char text[80];

    append(append(append(append(text, "WKTHWAIT "), leg), " calling "), key);
    line(text);
    status = CALL(KeWaitForSingleObject, WAIT_ONE)(object, Executive, KernelMode, FALSE, timeout);
    note(leg, key, (ULONG)status);
    return status;
}

/* The first 0C2h nn 00h (ret nn) in a routine's first bytes, within its
 * page; 0xffffffff where there is none. A hint only: the bytes are not
 * decoded as instructions. */
static ULONG returnBytes(const UCHAR *code)
{
    ULONG i;

    if ((ULONG_PTR)code < 0x80000000UL) return 0xffffffffUL;
    for (i = 0; i < 96 && (((ULONG_PTR)(code + i + 2)) & ~(ULONG_PTR)0xfff) == ((ULONG_PTR)code & ~(ULONG_PTR)0xfff); ++i)
        if (code[i] == 0xc2 && code[i + 2] == 0 && !(code[i + 1] & 3)) return code[i + 1];
    return 0xffffffffUL;
}

#if WK_THWAIT_LEGS & LEG_DUMP
static VOID dumpOne(const char *name, PVOID target)
{
    char text[128];
    char *out;
    const UCHAR *code = (const UCHAR *)target;

    out = hex(append(append(append(text, "WKTHWAIT dump "), name), "="), (ULONG)(ULONG_PTR)target);
    if ((ULONG_PTR)code >= 0x80000000UL && ((ULONG_PTR)code & 0xfff) <= 0xff8) {
        out = hex(append(out, " bytes="), ((ULONG)code[0] << 24) | ((ULONG)code[1] << 16) | ((ULONG)code[2] << 8) | code[3]);
        out = hex(out, ((ULONG)code[4] << 24) | ((ULONG)code[5] << 16) | ((ULONG)code[6] << 8) | code[7]);
    }
    hex(append(out, " ret="), returnBytes(code));
    line(text);
}

/* (f) The resolved addresses: what this image's import slots hold after the
 * system's loader, and any supplement's tables, bound them. */
static VOID legDump(VOID)
{
    begin("dump");
#define WK_IMPORT(name) dumpOne(#name, _imp__##name);
#include "wkthwait_imports.h"
#undef WK_IMPORT
#ifndef WK_THWAIT_NO_ZW
    note("dump", "zw_wait_is_ke_wait", _imp__ZwWaitForSingleObject == _imp__KeWaitForSingleObject);
#endif
    note("dump", "ke_single_is_ke_multiple", _imp__KeWaitForSingleObject == _imp__KeWaitForMultipleObjects);
    note("dump", "obf_reference_is_obf_dereference", _imp__ObfReferenceObject == _imp__ObfDereferenceObject);
    end("dump", TRUE, STATUS_SUCCESS);
}
#endif

#if WK_THWAIT_LEGS & LEG_BASE
/* The thread made, referenced, closed, stopped and dereferenced, with no wait
 * on the thread object: what every later leg stands on. Both create accesses
 * and both ways a worker ends. */
static VOID legBase(VOID)
{
    static const struct { ULONG Access; BOOLEAN Returns; const char *Leg; } plan[] = {
        { PROBE_THREAD_ACCESS, FALSE, "base" }, { VENDOR_THREAD_ACCESS, FALSE, "base-vendor-access" },
        { PROBE_THREAD_ACCESS, TRUE, "base-returns" } };
    ULONG at;

    for (at = 0; at < sizeof(plan) / sizeof(plan[0]); ++at) {
        NTSTATUS status, stopped;
        WORKER *w;

        begin(plan[at].Leg);
        w = start(plan[at].Leg, plan[at].Access, plan[at].Returns, &status);
        if (!w) {
            end(plan[at].Leg, FALSE, status);
            continue;
        }
        status = reference(plan[at].Leg, w, PROBE_THREAD_ACCESS, TRUE);
        stopped = stop(plan[at].Leg, w);
        release(plan[at].Leg, w);
        end(plan[at].Leg, (BOOLEAN)(NT_SUCCESS(status) && stopped == STATUS_SUCCESS), NT_SUCCESS(status) ? stopped : status);
    }
}
#endif

#if WK_THWAIT_LEGS & (LEG_OBJECT | LEG_OBJECT_NO_TIMEOUT)
/* (a) The join by object: the stop event set and the thread object waited on
 * at once, while the worker may still run. First with a timeout; then, on a
 * fresh worker and only where the first returned STATUS_SUCCESS, with none.
 * The isolated no-timeout build omits the first worker and its wait; a build
 * without bit 7 omits the second. */
static VOID legObject(VOID)
{
#if WK_THWAIT_LEGS & LEG_OBJECT
    LARGE_INTEGER time;
#endif
    NTSTATUS status, joined, stopped;
    WORKER *w;

#if WK_THWAIT_LEGS & LEG_OBJECT
    begin("object");
    w = start("object", PROBE_THREAD_ACCESS, FALSE, &status);
    if (!w) {
        end("object", FALSE, status);
        return;
    }
    status = reference("object", w, PROBE_THREAD_ACCESS, TRUE);
    if (!NT_SUCCESS(status) || !w->Object) {
        (void)stop("object", w);
        release("object", w);
        end("object", FALSE, status);
        return;
    }
    (void)CALL(KeSetEvent, SET_EVENT)(&w->Stop, 0, FALSE);
    joined = waitObject("object", "wait_status", w->Object, ms(&time, 10000));
    stopped = stop("object", w);
    release("object", w);
    end("object", (BOOLEAN)(joined == STATUS_SUCCESS && stopped == STATUS_SUCCESS), joined);
#if WK_THWAIT_LEGS & LEG_OBJECT_NO_TIMEOUT
    if (joined != STATUS_SUCCESS || stopped != STATUS_SUCCESS) {
        skip("object-no-timeout", "the wait with a timeout did not return STATUS_SUCCESS");
        return;
    }
#endif
#endif

#if WK_THWAIT_LEGS & LEG_OBJECT_NO_TIMEOUT

    begin("object-no-timeout");
    w = start("object-no-timeout", PROBE_THREAD_ACCESS, FALSE, &status);
    if (!w) {
        end("object-no-timeout", FALSE, status);
        return;
    }
    status = reference("object-no-timeout", w, PROBE_THREAD_ACCESS, TRUE);
    if (!NT_SUCCESS(status) || !w->Object) {
        (void)stop("object-no-timeout", w);
        release("object-no-timeout", w);
        end("object-no-timeout", FALSE, status);
        return;
    }
    (void)CALL(KeSetEvent, SET_EVENT)(&w->Stop, 0, FALSE);
    joined = waitObject("object-no-timeout", "wait_status", w->Object, NULL);
    stopped = stop("object-no-timeout", w);
    release("object-no-timeout", w);
    end("object-no-timeout", (BOOLEAN)(joined == STATUS_SUCCESS && stopped == STATUS_SUCCESS), joined);
#endif
}
#endif

#if WK_THWAIT_LEGS & LEG_TIMEOUT
/* (d) A wait with a timeout on a thread that has not exited: STATUS_TIMEOUT. */
static VOID legTimeout(VOID)
{
    LARGE_INTEGER time;
    NTSTATUS status, waited = STATUS_UNSUCCESSFUL, polled = STATUS_UNSUCCESSFUL, stopped;
    WORKER *w;

    begin("timeout");
    w = start("timeout", PROBE_THREAD_ACCESS, FALSE, &status);
    if (!w) {
        end("timeout", FALSE, status);
        return;
    }
    status = reference("timeout", w, PROBE_THREAD_ACCESS, TRUE);
    if (NT_SUCCESS(status) && w->Object) {
        waited = waitObject("timeout", "wait_running_status", w->Object, ms(&time, 300));
        polled = waitObject("timeout", "poll_running_status", w->Object, ms(&time, 0));
    }
    stopped = stop("timeout", w);
    release("timeout", w);
    end("timeout", (BOOLEAN)(waited == STATUS_TIMEOUT && polled == STATUS_TIMEOUT && stopped == STATUS_SUCCESS),
        waited == STATUS_TIMEOUT ? polled : waited);
}
#endif

#if WK_THWAIT_LEGS & LEG_EXITED
/* (e) A wait on a thread that has already exited: STATUS_SUCCESS at once, and
 * again (a thread stays signalled). */
static VOID legExited(VOID)
{
    LARGE_INTEGER time;
    NTSTATUS status, stopped, waited = STATUS_UNSUCCESSFUL, again = STATUS_UNSUCCESSFUL;
    WORKER *w;

    begin("exited");
    w = start("exited", PROBE_THREAD_ACCESS, FALSE, &status);
    if (!w) {
        end("exited", FALSE, status);
        return;
    }
    status = reference("exited", w, PROBE_THREAD_ACCESS, TRUE);
    stopped = stop("exited", w);
    if (NT_SUCCESS(status) && w->Object && stopped == STATUS_SUCCESS) {
        settle(1000);
        waited = waitObject("exited", "wait_exited_status", w->Object, ms(&time, 5000));
        again = waitObject("exited", "poll_exited_status", w->Object, ms(&time, 0));
    }
    release("exited", w);
    end("exited", (BOOLEAN)(waited == STATUS_SUCCESS && again == STATUS_SUCCESS), waited == STATUS_SUCCESS ? again : waited);
}
#endif

#if WK_THWAIT_LEGS & LEG_MULTI
/* (c) KeWaitForMultipleObjects on the thread object and an event: the set
 * event wins a WaitAny while the worker runs (index 1), WaitAll times out
 * then; the thread wins a WaitAny after it ended (index 0) and WaitAll with
 * the set event succeeds. */
static VOID legMulti(VOID)
{
    static KEVENT set, clear;
    LARGE_INTEGER time;
    PVOID objects[2];
    NTSTATUS status, stopped, any1 = STATUS_UNSUCCESSFUL, all0 = STATUS_UNSUCCESSFUL;
    NTSTATUS any0 = STATUS_UNSUCCESSFUL, all1 = STATUS_UNSUCCESSFUL;
    WORKER *w;

    begin("multi");
    CALL(KeInitializeEvent, INIT_EVENT)(&set, NotificationEvent, TRUE);
    CALL(KeInitializeEvent, INIT_EVENT)(&clear, NotificationEvent, FALSE);
    w = start("multi", PROBE_THREAD_ACCESS, FALSE, &status);
    if (!w) {
        end("multi", FALSE, status);
        return;
    }
    status = reference("multi", w, PROBE_THREAD_ACCESS, TRUE);
    if (NT_SUCCESS(status) && w->Object) {
        objects[0] = w->Object;
        objects[1] = &set;
        line("WKTHWAIT multi calling any_running_status");
        any1 = CALL(KeWaitForMultipleObjects, WAIT_MANY)(2, objects, WaitAny, Executive, KernelMode, FALSE, ms(&time, 5000), NULL);
        note("multi", "any_running_status", (ULONG)any1);
        line("WKTHWAIT multi calling all_running_status");
        all0 = CALL(KeWaitForMultipleObjects, WAIT_MANY)(2, objects, WaitAll, Executive, KernelMode, FALSE, ms(&time, 300), NULL);
        note("multi", "all_running_status", (ULONG)all0);
    }
    stopped = stop("multi", w);
    if (NT_SUCCESS(status) && w->Object && stopped == STATUS_SUCCESS) {
        objects[0] = w->Object;
        objects[1] = &clear;
        line("WKTHWAIT multi calling any_exited_status");
        any0 = CALL(KeWaitForMultipleObjects, WAIT_MANY)(2, objects, WaitAny, Executive, KernelMode, FALSE, ms(&time, 10000), NULL);
        note("multi", "any_exited_status", (ULONG)any0);
        objects[1] = &set;
        line("WKTHWAIT multi calling all_exited_status");
        all1 = CALL(KeWaitForMultipleObjects, WAIT_MANY)(2, objects, WaitAll, Executive, KernelMode, FALSE, ms(&time, 10000), NULL);
        note("multi", "all_exited_status", (ULONG)all1);
    }
    release("multi", w);
    end("multi", (BOOLEAN)(any1 == STATUS_WAIT_1 && all0 == STATUS_TIMEOUT && any0 == STATUS_WAIT_0 && all1 == STATUS_SUCCESS),
        any1 != STATUS_WAIT_1 ? any1 : all0 != STATUS_TIMEOUT ? all0 : any0 != STATUS_WAIT_0 ? any0 : all1);
}
#endif

#if (WK_THWAIT_LEGS & LEG_HANDLE) && !defined(WK_THWAIT_NO_ZW)
/* Three arguments pushed and the routine called, with the stack pointer kept
 * in a register the routine preserves and put back afterwards. *moved is
 * the stack pointer after the call less the one before the pushes: 0 for a
 * routine that takes three arguments. */
#pragma optimize("y", off)
static NTSTATUS callThree(PVOID routine, HANDLE handle, ULONG alertable, PLARGE_INTEGER timeout, LONG *moved)
{
    NTSTATUS status;
    LONG delta;

    __asm {
        mov esi, esp
        push timeout
        push alertable
        push handle
        call routine
        mov ecx, esp
        mov esp, esi
        sub ecx, esi
        mov delta, ecx
        mov status, eax
    }
    *moved = delta;
    return status;
}
#pragma optimize("", on)

/* (b) ZwWaitForSingleObject(handle, FALSE, timeout) on the thread handle,
 * which stays open here: STATUS_TIMEOUT while the worker runs,
 * STATUS_SUCCESS after it ended, then with no timeout as a caller of three
 * arguments writes it. */
static VOID legHandle(VOID)
{
    LARGE_INTEGER time;
    NTSTATUS status, stopped, running = STATUS_UNSUCCESSFUL, exited = STATUS_UNSUCCESSFUL, forever = STATUS_UNSUCCESSFUL;
    LONG moved = 0, worst = 0;
    PVOID zw = _imp__ZwWaitForSingleObject;
    ULONG ret = returnBytes((const UCHAR *)zw);
    WORKER *w;

    note("handle", "zw_wait", (ULONG)(ULONG_PTR)zw);
    note("handle", "zw_wait_ret", ret);
#ifndef WK_THWAIT_FORCE_ZW
    if (zw == _imp__KeWaitForSingleObject) {
        skip("handle", "ZwWaitForSingleObject is KeWaitForSingleObject here");
        return;
    }
    if (ret != 0xffffffffUL && ret != 12) {
        skip("handle", "ZwWaitForSingleObject does not return over three arguments here");
        return;
    }
#endif
    begin("handle");
    w = start("handle", PROBE_THREAD_ACCESS, FALSE, &status);
    if (!w) {
        end("handle", FALSE, status);
        return;
    }
    line("WKTHWAIT handle calling wait_running_status");
    running = callThree(zw, w->Handle, FALSE, ms(&time, 300), &moved);
    note("handle", "wait_running_status", (ULONG)running);
    note("handle", "wait_running_stack", (ULONG)moved);
    if (moved) worst = moved;
    stopped = stop("handle", w);
    if (stopped == STATUS_SUCCESS && !worst) {
        settle(1000);
        line("WKTHWAIT handle calling wait_exited_status");
        exited = callThree(zw, w->Handle, FALSE, ms(&time, 10000), &moved);
        note("handle", "wait_exited_status", (ULONG)exited);
        note("handle", "wait_exited_stack", (ULONG)moved);
        if (moved) worst = moved;
        if (exited == STATUS_SUCCESS && !worst) {
            line("WKTHWAIT handle calling wait_no_timeout_status");
            forever = callThree(zw, w->Handle, FALSE, NULL, &moved);
            note("handle", "wait_no_timeout_status", (ULONG)forever);
            note("handle", "wait_no_timeout_stack", (ULONG)moved);
            if (moved) worst = moved;
        }
    }
    release("handle", w);
    end("handle", (BOOLEAN)(running == STATUS_TIMEOUT && exited == STATUS_SUCCESS && forever == STATUS_SUCCESS && !worst),
        worst ? STATUS_UNSUCCESSFUL : running != STATUS_TIMEOUT ? running : exited != STATUS_SUCCESS ? exited : forever);
}
#endif

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    char text[96];

    (void)driver;
    (void)registry;
    note("START", "legs", WK_THWAIT_LEGS);
#if WK_THWAIT_LEGS & LEG_DUMP
    legDump();
#endif
#if WK_THWAIT_LEGS & LEG_BASE
    legBase();
#endif
#if WK_THWAIT_LEGS & (LEG_OBJECT | LEG_OBJECT_NO_TIMEOUT)
    legObject();
#endif
#if WK_THWAIT_LEGS & LEG_TIMEOUT
    legTimeout();
#endif
#if WK_THWAIT_LEGS & LEG_EXITED
    legExited();
#endif
#if WK_THWAIT_LEGS & LEG_MULTI
    legMulti();
#endif
#if WK_THWAIT_LEGS & LEG_HANDLE
#ifdef WK_THWAIT_NO_ZW
    skip("handle", "this image has no ZwWaitForSingleObject import");
#else
    legHandle();
#endif
#endif
    hex(append(hex(append(append(text, "WKTHWAIT DONE"), " failures="), failures), " stranded="), stranded);
    line(text);
    /* No device and nothing kept, unless a worker may still run here. */
    return stranded ? STATUS_SUCCESS : STATUS_UNSUCCESSFUL;
}
