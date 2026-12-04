/* Single-DDI adoption probes for the Windows 2000 step 3 gate.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

#ifdef WK_XP_GATE_HASH
extern NTSTATUS (NTAPI *_imp__RtlHashUnicodeString)(PCUNICODE_STRING, BOOLEAN, ULONG, PULONG);
#else
extern NTSTATUS (NTAPI *_imp__MmAdvanceMdl)(PMDL, ULONG);
#endif

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG failures = 0;
#ifdef WK_XP_GATE_HASH
    WCHAR buffer[] = { 0x0430, 0x00e9 };
    UNICODE_STRING text = { sizeof(buffer), sizeof(buffer), buffer };
    ULONG algorithm, value;
#else
    MDL mdl = { 0 };
#endif
    (void)driver;
    (void)registry;
#ifdef WK_XP_GATE_HASH
    for (algorithm = 0; algorithm <= 1; ++algorithm) {
        if (_imp__RtlHashUnicodeString(&text, TRUE, algorithm, &value) != STATUS_SUCCESS ||
            value != 0x0410u * 65599u + 0x00c9u) ++failures;
        if (_imp__RtlHashUnicodeString(&text, FALSE, algorithm, &value) != STATUS_SUCCESS ||
            value != 0x0430u * 65599u + 0x00e9u) ++failures;
    }
    if (_imp__RtlHashUnicodeString(&text, TRUE, 2, &value) != STATUS_INVALID_PARAMETER) ++failures;
    DbgPrint("WWXPGTH: failures=%lu\r\n", failures);
#else
    /* Test the scoped provider's mapped-MDL refusal without locking pages. */
    mdl.ByteCount = 4;
    mdl.MdlFlags = MDL_MAPPED_TO_SYSTEM_VA;
    if (_imp__MmAdvanceMdl(&mdl, 1) != STATUS_NOT_SUPPORTED ||
        mdl.ByteOffset != 0 || mdl.ByteCount != 4) ++failures;
    DbgPrint("WWXPGTM: failures=%lu\r\n", failures);
#endif
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
