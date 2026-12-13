/* Windows 98 family guest probe: KeWaitForMutexObject status results.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9MTX"
#include "wwxpe9.h"

extern NTSTATUS (NTAPI *_imp__KeWaitForMutexObject)(PVOID, KWAIT_REASON,
    KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);

static KMUTEX mutex;
static KEVENT polled, released, done;
static WORK_QUEUE_ITEM pollItem;
static NTSTATUS contendedStatus, releasedStatus;

static NTSTATUS PollMutex(void)
{
    LARGE_INTEGER zero;
    zero.QuadPart = 0;
    return _imp__KeWaitForMutexObject(&mutex, Executive, KernelMode, FALSE, &zero);
}

static VOID NTAPI PollOnWorker(PVOID context)
{
    (void)context;
    contendedStatus = PollMutex();
    if (contendedStatus == STATUS_SUCCESS)
        KeReleaseMutex(&mutex, FALSE);
    KeSetEvent(&polled, 0, FALSE);
    KeWaitForSingleObject(&released, Executive, KernelMode, FALSE, NULL);
    releasedStatus = PollMutex();
    if (releasedStatus == STATUS_SUCCESS)
        KeReleaseMutex(&mutex, FALSE);
    KeSetEvent(&done, 0, FALSE);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    NTSTATUS status;

    (void)driver;
    (void)registry;
    BEGIN();
    KeInitializeMutex(&mutex, 0);
    status = PollMutex();
    LOG("first status", status);
    CHECK(status == STATUS_SUCCESS);
    if (status == STATUS_SUCCESS) {
        status = PollMutex();
        LOG("recursive status", status);
        CHECK(status == STATUS_SUCCESS);
        if (status == STATUS_SUCCESS)
            KeReleaseMutex(&mutex, FALSE);
        KeReleaseMutex(&mutex, FALSE);
    }

    status = PollMutex();
    LOG("owner status", status);
    CHECK(status == STATUS_SUCCESS);
    if (status == STATUS_SUCCESS) {
        KeInitializeEvent(&polled, NotificationEvent, FALSE);
        KeInitializeEvent(&released, NotificationEvent, FALSE);
        KeInitializeEvent(&done, NotificationEvent, FALSE);
        ExInitializeWorkItem(&pollItem, PollOnWorker, NULL);
        ExQueueWorkItem(&pollItem, DelayedWorkQueue);
        /* The system worker polls while this thread still owns the mutex. */
        CHECK(KeWaitForSingleObject(&polled, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
        KeReleaseMutex(&mutex, FALSE);
        KeSetEvent(&released, 0, FALSE);
        CHECK(KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL) == STATUS_SUCCESS);
        LOG("contended status", contendedStatus);
        CHECK(contendedStatus == STATUS_TIMEOUT);
        LOG("released status", releasedStatus);
        CHECK(releasedStatus == STATUS_SUCCESS);
    }
    FINISH();
}
