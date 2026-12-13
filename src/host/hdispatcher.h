/* KePulseEvent for NT 3.1 and 3.50, which do not export it (record 0090,
 * section 3.4). Included by hkernel2.c and by the host test.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_HDISPATCHER_H
#define WINWDM_HDISPATCHER_H

/* XP's pulse satisfies the waiters and clears the signal inside one hold
 * of the dispatcher lock. KeSetEvent with Wait TRUE gives that hold: it
 * satisfies the waiters under the lock and returns with the lock still
 * held and the IRQL at DISPATCH_LEVEL, for the caller's next wait (the
 * NT 3.1 and 3.50 kernels, UP and MP, store WaitNext and WaitIrql in the
 * thread and keep the lock; record 0090 names the images read). So the
 * signal state, DISPATCHER_HEADER.SignalState at offset 4 (Windows 2000
 * DDK ntddk.h:9208-9214, the offset these kernels' KeSetEvent writes), is
 * cleared while no other processor can test the event, as XP clears it. With Wait FALSE the hold is ended by a zero-time wait on
 * an event of our own that is never signalled: the kernel's wait consumes
 * WaitNext and unlocks at the saved IRQL. On 3.50 the WaitNext consumption
 * is taken from 3.1 and is part of the owed WWXPSCH reading. If the wait
 * first delivers a kernel APC and tests again, it cannot take a signal
 * meant for the pulsed event. With Wait TRUE the hold passes to the caller's
 * next wait, as XP's does. */
static LONG NTAPI kePulseEventEarly(PRKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    KEVENT never;
    LARGE_INTEGER zero;
    LONG previous;

    KeInitializeEvent(&never, NotificationEvent, FALSE);
    previous = KeSetEvent(event, increment, TRUE);
    event->Header.SignalState = 0;
    if (!wait) {
        zero.QuadPart = 0;
        KeWaitForSingleObject(&never, Executive, KernelMode, FALSE, &zero);
    }
    return previous;
}

/* Bound where the kernel lacks the export: NT 3.1 and 3.50 only. */
static __inline int WhPulseEventHosted(unsigned long ntVersion, int nativePresent)
{
    return !nativePresent && (ntVersion == 0x0310 || ntVersion == 0x0350);
}

#endif
