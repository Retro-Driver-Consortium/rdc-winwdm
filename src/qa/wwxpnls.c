/* Read the common subset of the native and reduced XP string providers.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern LONG (NTAPI *_imp__RtlCompareString)(const STRING *, const STRING *, BOOLEAN);
extern BOOLEAN (NTAPI *_imp__RtlEqualString)(const STRING *, const STRING *, BOOLEAN);
extern BOOLEAN (NTAPI *_imp__RtlPrefixUnicodeString)(PUNICODE_STRING, PUNICODE_STRING, BOOLEAN);
extern WCHAR (NTAPI *_imp__RtlUpcaseUnicodeChar)(WCHAR);
extern NTSTATUS (NTAPI *_imp__RtlUpcaseUnicodeString)(PUNICODE_STRING, PCUNICODE_STRING, BOOLEAN);
extern CHAR (NTAPI *_imp__RtlUpperChar)(CHAR);
extern VOID (NTAPI *_imp__RtlUpperString)(PSTRING, const STRING *);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    CHAR lower[] = { 'a', 0, 'b' }, upper[] = { 'A', 0, 'C' }, output[] = { '?', '?', '?' };
    STRING a = { 3, 3, lower }, b = { 3, 3, upper }, dst = { 0, 2, output };
    WCHAR wlower[] = { 0x00e9, 0, 'z' }, wupper[] = { 0x00c9, 0, 'Z' };
    UNICODE_STRING prefix = { 4, 6, wlower }, whole = { 6, 6, wupper };
    UNICODE_STRING wide = { 0, 0, NULL };
    ULONG failures = 0;
    (void)driver;
    (void)registry;

    if (_imp__RtlCompareString(&a, &b, TRUE) >= 0) ++failures;
    b.Length = a.Length = 2;
    if (!_imp__RtlEqualString(&a, &b, TRUE) || _imp__RtlEqualString(&a, &b, FALSE))
        ++failures;
    if (_imp__RtlUpperChar('z') != 'Z' || _imp__RtlUpperChar('0') != '0') ++failures;
    a.Length = 3;
    _imp__RtlUpperString(&dst, &a);
    if (dst.Length != 2 || dst.MaximumLength != 2 || dst.Buffer != output ||
        output[0] != 'A' || output[1] != 0 || output[2] != '?') ++failures;
    if (!_imp__RtlPrefixUnicodeString(&prefix, &whole, TRUE) ||
        _imp__RtlPrefixUnicodeString(&whole, &prefix, TRUE)) ++failures;
    if (_imp__RtlUpcaseUnicodeChar(0x00e9) != 0x00c9 ||
        _imp__RtlUpcaseUnicodeChar(0x00f7) != 0x00f7) ++failures;
    if (_imp__RtlUpcaseUnicodeString(&wide, &prefix, FALSE) != STATUS_BUFFER_OVERFLOW ||
        wide.Buffer != NULL || wide.Length) ++failures;
    if (_imp__RtlUpcaseUnicodeString(&wide, &prefix, TRUE) != STATUS_SUCCESS) {
        ++failures;
    } else {
        if (!wide.Buffer || wide.Buffer == prefix.Buffer || wide.Length != 4 ||
            wide.Buffer[0] != 0x00c9 || wide.Buffer[1] != 0) ++failures;
        RtlFreeUnicodeString(&wide);
    }
    DbgPrint("WWXPNLS: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
