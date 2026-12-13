/* WWXPPFT: the processor-feature answers on the guest's processor and
 * system, as one bitmap of XP's x86 PF_ numbers (XP DDK wdm.h); the two
 * non-x86 features and an out-of-range number must answer FALSE. The
 * WINWDM provider gates MMX, 3DNow, SSE and SSE2 on x87 emulation.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include <stddef.h>

extern BOOLEAN (NTAPI *_imp__ExIsProcessorFeaturePresent)(ULONG);

static BOOLEAN nativeNt4(VOID)
{
    static const WCHAR build[] = L"1381";
    UNICODE_STRING path, value;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    union {
        KEY_VALUE_PARTIAL_INFORMATION info;
        UCHAR bytes[offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(build)];
    } result;
    const WCHAR *text = (const WCHAR *)(result.bytes + offsetof(KEY_VALUE_PARTIAL_INFORMATION, Data));
    NTSTATUS status;
    ULONG used, i;

    /* DriverEntry runs at PASSIVE_LEVEL (2000 DDK). The Windows NT key
     * distinguishes build 1381 without an optional version import. */
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\Software\\Microsoft\\Windows NT\\CurrentVersion");
    InitializeObjectAttributes(&attributes, &path, OBJ_CASE_INSENSITIVE, NULL, NULL);
    status = ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes);
    if (!NT_SUCCESS(status)) return FALSE;

    RtlInitUnicodeString(&value, L"CurrentBuildNumber");
    status = ZwQueryValueKey(key, &value, KeyValuePartialInformation, &result, sizeof(result), &used);
    ZwClose(key);
    if (!NT_SUCCESS(status) || used < sizeof(result.bytes) ||
        result.info.Type != REG_SZ || result.info.DataLength != sizeof(build))
        return FALSE;
    for (i = 0; i < sizeof(build) / sizeof(build[0]); ++i)
        if (text[i] != build[i]) return FALSE;
    return TRUE;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG failures = 0, features = 0, feature;
    ULONG requiresX87 = (1UL << 3) | (1UL << 6) | (1UL << 7) | (1UL << 10);
    (void)driver;
    (void)registry;
    for (feature = 0; feature < 32; ++feature)
        if (_imp__ExIsProcessorFeaturePresent(feature)) features |= 1UL << feature;
    if (features & ((1UL << 4) | (1UL << 5))) ++failures;   /* PowerPC, Alpha */
    if (_imp__ExIsProcessorFeaturePresent(0xffffffffUL)) ++failures;
    /* NT 4.0's native export reports its MMX and x87 flags independently. */
    if ((features & 2UL) && (features & (1UL << 3)) && nativeNt4())
        requiresX87 &= ~(1UL << 3);
    if ((features & 2UL) && (features & requiresX87)) ++failures;
    DbgPrint("WWXPPFT: failures=%lu features=%08lx\r\n", failures, features);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
