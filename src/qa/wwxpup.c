/* Read both baseline Unicode uppercase imports with the option off.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern WCHAR (NTAPI *_imp__RtlUpcaseUnicodeChar)(WCHAR);
extern NTSTATUS (NTAPI *_imp__RtlUpcaseUnicodeString)(PUNICODE_STRING, PCUNICODE_STRING, BOOLEAN);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    WCHAR buffer[] = { 0xe9, 0, 'b' };
    UNICODE_STRING source = { 6, 6, buffer }, destination = { 0, 0, NULL };
    ULONG failures = 0;
    (void)driver;
    (void)registry;

    if (_imp__RtlUpcaseUnicodeChar(0xe9) != 0xc9 ||
        _imp__RtlUpcaseUnicodeChar(0xf7) != 0xf7) ++failures;
    if (_imp__RtlUpcaseUnicodeString(&destination, &source, TRUE) != STATUS_SUCCESS) {
        ++failures;
    } else {
        if (!destination.Buffer || destination.Buffer == source.Buffer || destination.Length != 6 ||
            destination.Buffer[0] != 0xc9 || destination.Buffer[1] != 0 ||
            destination.Buffer[2] != 'B' || buffer[2] != 'b') ++failures;
        RtlFreeUnicodeString(&destination);
    }

    DbgPrint("WWXPUP: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
