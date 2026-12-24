/* The Windows 9x log that survives a hang in WINWDM.386 (design record 0198,
 * sections 4.1 and 4.2): the log's own thread, the pumping caller's write and
 * the points round the calls into hosted drivers.
 *
 * With the log off none of it is reached: the hook of WkSchedPass stays NULL,
 * no thread is made, and the points test one flag before anything is called or
 * worked out for them.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vxd_host.h"

#define WAIT_TICKS (2000UL * 10000)              /* 2 seconds */

typedef struct {
    WK_HANG_WAIT Core;                 /* first: WkHangForEachWaiter gives it */
    KEVENT Look;
} HANG_WAIT;

static KDPC lookDpc;
static BOOLEAN lookReady;
static BOOLEAN threadMade;             /* the log's thread is there to be woken */

static void tell(WK_HANG_WAIT *wait)
{
    WvKeSetEvent(&((HANG_WAIT *)wait)->Look, 0, FALSE);
}

/* In a pass, as the waiting threads: none unlinks its record meanwhile. */
static VOID NTAPI look(PKDPC dpc, PVOID context, PVOID a1, PVOID a2)
{
    (void)dpc; (void)context; (void)a1; (void)a2;
    WkHangForEachWaiter(tell);
}

void WkHangVxdSettled(void)
{
    if (lookReady) WvKeInsertQueueDpc(&lookDpc, NULL, NULL);
}

void WkHangVxdWake(void)
{
    if (threadMade && !WkHangThreadClosed()) WkPlatHangThreadWake();
}

/* What is cached of the log's volume written out, and kept. 0: refused. */
int WkHangVxdFlush(const char *path)
{
    return WkIfsVolFlush((ULONG)((path[0] | 0x20) - 'a'), 0) == 0;
}

/* The log's thread: at its start and each time it is woken. */
static VOID threadServe(VOID)
{
    while (WkHangServe(WK_HANG_BY_THREAD)) ;
}

/* The caller that pumps passes, before it switches into one. While the file
 * worker has a request the caller blocks after its pass, and the log's thread
 * writes then: a write here could wait for a lock of the worker's that it keeps
 * until this caller is gone, and the caller would never look whether it is to
 * leave. FALSE after any write of its own: it may have blocked, and the worker,
 * Windows' end or the caller's time may stand otherwise by now, so the caller's
 * loop looks at them again before it runs a pass (record 0021, section 3.5). */
static BOOLEAN callerServe(VOID)
{
    unsigned long begun = WkHangBegun();
    if (!WkFileCallerBlocks()) (void)WkHangServe(WK_HANG_BY_CALLER);
    return (BOOLEAN)(WkHangBegun() == begun);
}

VOID WkHangVxdReady(VOID)
{
    if (!WkHangActive) return;
    if (!lookReady) WvKeInitializeDpc(&lookDpc, look, NULL);
    lookReady = TRUE;
    WkSchedLogServe = callerServe;
    WkHangReady();
}

VOID WkHangVxdKernel32(VOID)
{
    if (!WkHangActive || threadMade) return;
    threadMade = TRUE;                 /* before the create, whose thread may run at once */
    if (!WkPlatHangThreadStart(threadServe)) {
        threadMade = FALSE;
        WkPlatDebug("WINWDM: hang log: no thread of its own, calls in an event's pass are not waited for\r\n");
    }
}

VOID WkHangVxdKernel32Shutdown(VOID) { WkHangCloseThread(); }

static ULONG put(char *line, ULONG at, PCSTR text)
{
    while (*text && at < WK_HANG_CALL_LINE - 3) line[at++] = *text++;
    return at;
}

static ULONG putNumber(char *line, ULONG at, ULONG value, ULONG base, ULONG digits)
{
    char out[12];
    ULONG n = sizeof(out);
    out[--n] = 0;
    do {
        out[--n] = "0123456789abcdef"[value % base];
        value /= base;
    } while ((value || sizeof(out) - 1 - n < digits) && n);
    return put(line, at, out + n);
}

/* "WINWDM: stack 3: <before>START_DEVICE<after>": the stack's number, else
 * the driver's name; both where both are known. */
static ULONG describe(char *line, PCSTR before, PCSTR request, ULONG stack, PCSTR name, PCSTR after)
{
    ULONG at = put(line, 0, "WINWDM: ");
    if (stack) at = putNumber(line, put(line, at, "stack "), stack, 10, 1);
    else at = put(line, at, name ? name : "a driver");
    at = put(line, put(line, put(line, at, ": "), before), request);
    if (stack && name) at = put(line, put(line, at, " "), name);
    return put(line, at, after);
}

static void finish(char *line, ULONG at)
{
    line[at++] = '\r';
    line[at++] = '\n';
    line[at] = 0;
}

/* The line logged, asked for and, where a writer can come, waited for.
 * TRUE only when it is on the disk.
 *
 * The wait ends: with no writer at work, at one deadline 2 seconds from the
 * asking, however often it is woken. With one at work it waits for that write,
 * since the writer may hold the file system's locks; a write claimed after the
 * asking takes in the line and so settles it either way, so there are at most
 * two, the one under way at the asking and the next. The log's thread closed at
 * Kernel32_Shutdown is waited for in neither case.
 *
 * A write at work is waited for only where its writer can go on: in an event's
 * pass, with no caller pumping. A caller that pumps spins in ring 0, where the
 * VMM switches to no other thread, or blocks for the file worker, not for the
 * log's writer, and may do so until this very call is over. An event's pass can
 * come between its own, so it is told by their count. */
static BOOLEAN sayAndWait(PCSTR line)
{
    HANG_WAIT wait;
    int state;
    BOOLEAN pumping = (BOOLEAN)(WkSchedPumpHere() && !WkSchedPassHere());
    BOOLEAN byThread = (BOOLEAN)!WkSchedPassPumped();
    /* Not on another VMM thread, while the hosted one is blocked in the VMM. */
    BOOLEAN waits = (BOOLEAN)(WkSchedCallerHosted() && WkSchedPassHere() && WkIrql == PASSIVE_LEVEL &&
        (!byThread || (WkSchedInEventPass() && threadMade && !WkHangThreadClosed())));
    ULONGLONG deadline = WkSchedInterruptTime() + WAIT_TICKS;
    ULONG passes = WkSchedCallerPasses();

    WvKeInitializeEvent(&wait.Look, SynchronizationEvent, FALSE);
    WkHangAskFor(&wait.Core, line);
    /* The pumping caller itself, outside a pass: the shutdown's requests
     * where they have no thread of their own. */
    if (pumping) (void)WkHangServe(WK_HANG_BY_CALLER);
    state = WkHangWaitState(&wait.Core);
    while (waits && (state == WK_HANG_OPEN || state == WK_HANG_IDLE)) {
        ULONGLONG now = WkSchedInterruptTime();
        if (state == WK_HANG_IDLE && (now >= deadline || (byThread && WkHangThreadClosed()))) break;
        if (state == WK_HANG_OPEN && (!WkSchedInEventPass() || passes != WkSchedCallerPasses())) break;
        passes = WkSchedCallerPasses();
        /* No driver's timer routine runs here, on the caller's stack. */
        WkSchedPark(&wait.Look, (ULONG)(deadline > now ? deadline - now : WAIT_TICKS));
        state = WkHangWaitState(&wait.Core);
    }
    WkHangForget(&wait.Core);
    return (BOOLEAN)(state == WK_HANG_SAVED);
}

VOID WkHangCallBeginOn(PCSTR request, ULONG stack, PCSTR name)
{
    char line[WK_HANG_CALL_LINE];
    finish(line, describe(line, "before ", request, stack, name, ""));
    if (sayAndWait(line)) return;
    /* The driver is called all the same. */
    finish(line, describe(line, "", request, stack, name, " called, its line was not on the disk"));
    WkPlatDebug(line);
}

VOID WkHangCallEndOn(PCSTR request, ULONG stack, PCSTR name, NTSTATUS status)
{
    char line[WK_HANG_CALL_LINE];
    finish(line, putNumber(line, describe(line, "after ", request, stack, name, " "), (ULONG)status, 16, 8));
    (void)sayAndWait(line);
}
