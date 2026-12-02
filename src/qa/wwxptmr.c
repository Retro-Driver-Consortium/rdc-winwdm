/* Read the XP timer handle ABI on NT 3.51 and adopted Windows 2000.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

typedef VOID (NTAPI *TIMER_APC)(PVOID, ULONG, LONG);
extern NTSTATUS (NTAPI *_imp__ZwCreateTimer)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, TIMER_TYPE);
extern NTSTATUS (NTAPI *_imp__ZwSetTimer)(HANDLE, PLARGE_INTEGER, TIMER_APC, PVOID, BOOLEAN, LONG, PBOOLEAN);
#ifdef WK_XP_TIMER_CANCEL
extern NTSTATUS (NTAPI *_imp__ZwCancelTimer)(HANDLE, PBOOLEAN);
extern NTSTATUS (NTAPI *_imp__ZwWaitForSingleObject)(HANDLE, BOOLEAN, PLARGE_INTEGER);
#define MARKER "WWXPCAN"
#else
#define MARKER "WWXPTMR"
#endif

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    LARGE_INTEGER due;
#ifdef WK_XP_TIMER_CANCEL
    LARGE_INTEGER timeout;
#endif
    HANDLE timer = NULL, queryOnly = NULL;
    BOOLEAN previous = TRUE;
    ULONG failures = 0;
    (void)driver;
    (void)registry;

    due.QuadPart = -600000000;
    if (!NT_SUCCESS(_imp__ZwCreateTimer(&timer, SYNCHRONIZE | 2, NULL, NotificationTimer)) || !timer)
        ++failures;
    else {
        if (!NT_SUCCESS(_imp__ZwSetTimer(timer, &due, NULL, NULL, FALSE, 0, &previous)) ||
            previous) ++failures;
#ifdef WK_XP_TIMER_CANCEL
        previous = TRUE;
        if (!NT_SUCCESS(_imp__ZwCancelTimer(timer, &previous)) || previous) ++failures;
        timeout.QuadPart = 0;
        if (_imp__ZwWaitForSingleObject(timer, FALSE, &timeout) != STATUS_TIMEOUT) ++failures;
        due.QuadPart = -10000;
        timeout.QuadPart = -10000000;
        if (!NT_SUCCESS(_imp__ZwSetTimer(timer, &due, NULL, NULL, FALSE, 0, NULL)) ||
            _imp__ZwWaitForSingleObject(timer, FALSE, &timeout) != STATUS_SUCCESS) ++failures;
        previous = FALSE;
        if (!NT_SUCCESS(_imp__ZwCancelTimer(timer, &previous)) || !previous) ++failures;
        due.QuadPart = -600000000;
#endif
        if (!NT_SUCCESS(ZwClose(timer))) ++failures;
    }
    if (!NT_SUCCESS(_imp__ZwCreateTimer(&queryOnly, 1, NULL, NotificationTimer)) || !queryOnly)
        ++failures;
    else {
        NTSTATUS status;
        previous = TRUE;
        status = _imp__ZwSetTimer(queryOnly, &due, NULL, NULL, FALSE, 0, &previous);
        /* A kernel-mode handle check can bypass granted-access bits. */
        if (status == STATUS_ACCESS_DENIED ? !previous : !NT_SUCCESS(status) || previous) ++failures;
#ifdef WK_XP_TIMER_CANCEL
        previous = TRUE;
        status = _imp__ZwCancelTimer(queryOnly, &previous);
        if (status == STATUS_ACCESS_DENIED ? !previous : !NT_SUCCESS(status) || previous) ++failures;
#endif
        if (!NT_SUCCESS(ZwClose(queryOnly))) ++failures;
    }
    previous = TRUE;
    if (_imp__ZwSetTimer(NULL, &due, NULL, NULL, FALSE, 0, &previous) != STATUS_INVALID_HANDLE ||
        !previous) ++failures;
#ifdef WK_XP_TIMER_CANCEL
    if (_imp__ZwCancelTimer(NULL, &previous) != STATUS_INVALID_HANDLE || !previous) ++failures;
#endif
    DbgPrint(MARKER ": failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
