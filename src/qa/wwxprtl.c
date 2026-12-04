/* Read the static imports and x86 return width of the portable XP RTL names.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern NTSTATUS (NTAPI *_imp__RtlCharToInteger)(const CHAR *, ULONG, PULONG);
extern VOID (NTAPI *_imp__RtlCopyString)(PSTRING, const STRING *);
extern ULONG (NTAPI *_imp__RtlFindNextForwardRunClear)(PRTL_BITMAP, ULONG, PULONG);
extern ULONGLONG (NTAPI *_imp__RtlLargeIntegerNegate)(ULONGLONG);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    CHAR input[] = { 'a', 0, 'z' }, output[] = { '?', '?', '?' };
    STRING source = { 3, 3, input }, target = { 0, 2, output };
    ULONG bits[] = { 0x7fffffff, 0xfffffffe };
    RTL_BITMAP map = { 33, bits };
    ULONG value = 0, run = 0, failures = 0;
    (void)driver;
    (void)registry;

    if (_imp__RtlCharToInteger(" -0x100000001", 0, &value) != STATUS_SUCCESS ||
        value != 0xffffffffUL) ++failures;
    if (_imp__RtlCharToInteger("9", 3, &value) != STATUS_INVALID_PARAMETER ||
        value != 0xffffffffUL) ++failures;
    _imp__RtlCopyString(&target, &source);
    if (target.Length != 2 || target.MaximumLength != 2 || target.Buffer != output ||
        output[0] != 'a' || output[1] != 0 || output[2] != '?') ++failures;
    _imp__RtlCopyString(&target, NULL);
    if (target.Length || output[0] != 'a') ++failures;
    if (_imp__RtlFindNextForwardRunClear(&map, 0, &run) != 2 || run != 31 ||
        _imp__RtlFindNextForwardRunClear(&map, 33, &run) != 0 ||
        bits[0] != 0x7fffffff || bits[1] != 0xfffffffe) ++failures;
    if (_imp__RtlLargeIntegerNegate(0x100000001ui64) != 0xfffffffeffffffffui64 ||
        _imp__RtlLargeIntegerNegate(0x8000000000000000ui64) != 0x8000000000000000ui64)
        ++failures;

    DbgPrint("WWXPRTL: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
