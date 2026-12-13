/* Synchronization timer experiment (design record 0097).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
typedef VOID (NTAPI *INIT_TIMER_EX)(PKTIMER, TIMER_TYPE);

static VOID testTimer(PCSTR name, INIT_TIMER_EX initEx)
{
    KTIMER timer;
    LARGE_INTEGER due, timeout;
    ULONG nativeType, armedType;
    NTSTATUS first, second;
    CALL(KeInitializeTimer, VOID (NTAPI *)(PKTIMER))(&timer);
    nativeType = timer.Header.Type;
    if (initEx) initEx(&timer, SynchronizationTimer);
    else timer.Header.Type = (UCHAR)(nativeType + 1);
    armedType = timer.Header.Type;
    due.QuadPart = -1000000; /* 100 ms */
    CALL(KeSetTimer, BOOLEAN (NTAPI *)(PKTIMER, LARGE_INTEGER, PKDPC))(&timer, due, NULL);
    timeout.QuadPart = -10000000; /* 1 s */
    first = CALL(KeWaitForSingleObject, NTSTATUS (NTAPI *)(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))
        (&timer, Executive, KernelMode, FALSE, &timeout);
    second = CALL(KeWaitForSingleObject, NTSTATUS (NTAPI *)(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER))
        (&timer, Executive, KernelMode, FALSE, &timeout);
    CALL(KeCancelTimer, BOOLEAN (NTAPI *)(PKTIMER))(&timer);
    PRINT(INFO "%s native_type=%u armed_type=%u first=%08x second=%08x auto_reset=%u\n",
          name, nativeType, armedType, first, second, first == STATUS_SUCCESS && second == STATUS_TIMEOUT);
}
