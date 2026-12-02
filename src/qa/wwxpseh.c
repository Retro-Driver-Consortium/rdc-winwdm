/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

typedef VOID (NTAPI *RAISE)(VOID);
extern RAISE _imp__ExRaiseAccessViolation, _imp__ExRaiseDatatypeMisalignment;

static LONG caught(PEXCEPTION_POINTERS pointers, NTSTATUS expected, ULONG *failures)
{
    PEXCEPTION_RECORD record = pointers->ExceptionRecord;
    if (record->ExceptionCode != expected || !record->ExceptionAddress ||
        !(record->ExceptionFlags & EXCEPTION_NONCONTINUABLE))
        ++*failures;
    return EXCEPTION_EXECUTE_HANDLER;
}

static VOID exercise(RAISE raise, NTSTATUS expected, ULONG *failures)
{
    volatile ULONG unwound = 0;
    __try {
        __try {
            raise();
            ++*failures;
        } __finally {
            unwound++;
        }
    } __except (caught(GetExceptionInformation(), expected, failures)) {
        if (unwound != 1) ++*failures;
    }
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG failures = 0;
    (void)driver;
    (void)registry;
    exercise(_imp__ExRaiseAccessViolation, STATUS_ACCESS_VIOLATION, &failures);
    exercise(_imp__ExRaiseDatatypeMisalignment, STATUS_DATATYPE_MISALIGNMENT, &failures);
    DbgPrint("WWXPSEH: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
