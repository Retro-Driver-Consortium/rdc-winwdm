/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_VXD_TIMER_APC_H
#define WK_VXD_TIMER_APC_H

static VOID clearTimerApc(WK_PRIVATE_TIMER *timer)
{
    WvKeRemoveQueueDpc(&timer->Dpc);
    timer->Issuer = NULL;
    timer->Apc = NULL;
    if (timer->ApcEntry.Flink) listRemove(&timer->ApcEntry);
}

static VOID queueTimerApc(WK_PRIVATE_TIMER *timer)
{
    WK_THREAD *issuer = timer->Issuer;
    LARGE_INTEGER time;

    if (!issuer || timer->ApcEntry.Flink) return;
    WvKeQuerySystemTime(&time);
    timer->ApcTime = time.QuadPart;
    listInsertTail(&issuer->TimerApcs, &timer->ApcEntry);
    if (issuer->State == THREAD_WAITING && issuer->TimerApcWait)
        wake(issuer, STATUS_KERNEL_APC);
}

static VOID NTAPI timerApcDpc(PRKDPC dpc, PVOID context, PVOID low, PVOID high)
{
    (void)dpc; (void)low; (void)high;
    queueTimerApc(context);
}

/* Queue before resolving dispatcher waits at the same deadline. */
static BOOLEAN expireTimerApc(PKTIMER timer)
{
    if (!timer->Dpc || timer->Dpc->DeferredRoutine != timerApcDpc) return FALSE;
    queueTimerApc(timer->Dpc->DeferredContext);
    return TRUE;
}

/* None inside a floating-point pair, which another driver may have open on
 * this thread: they stay queued for the thread's next wait or yield after
 * the restore (record 0184, section 4.2). */
static BOOLEAN deliverTimerApc(WK_THREAD *thread)
{
    PLIST_ENTRY entry;
    BOOLEAN delivered = FALSE;

    while (!WkFpuDepth && (entry = listRemoveHead(&thread->TimerApcs)) != NULL) {
        WK_PRIVATE_TIMER *timer = CONTAINER(entry, WK_PRIVATE_TIMER, ApcEntry);
        WK_TIMER_APC routine = timer->Apc;
        PVOID context = timer->ApcContext;
        ULONGLONG time = timer->ApcTime;

        if (!timer->Timer.Period) clearTimerApc(timer);
        routine(context, (ULONG)time, (LONG)(time >> 32));
        delivered = TRUE;
    }
    return delivered;
}

static VOID rundownTimerApcs(WK_THREAD *thread)
{
    ULONG i;
    for (i = 0; i < WK_TIMER_SLOTS; ++i) {
        WK_PRIVATE_TIMER *timer = xpTimerHandles[i].Object;
        if (timer && timer->Issuer == thread) {
            cancelTimer(&timer->Timer);
            clearTimerApc(timer);
        }
    }
}
#endif
