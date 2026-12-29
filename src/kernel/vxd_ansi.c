/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "xp1252.h"

static BOOLEAN have1252;
BOOLEAN WkVxd95MultiByte = FALSE;    /* initialised: coff_res refuses a communal symbol */

VOID WkVxd95AnsiInit(VOID)
{
    WK_HKEY key;
    ULONG type, bytes;
    char acp[5];
    LONG result;
    have1252 = FALSE;
    WkVxd95MultiByte = FALSE;
    if (WkPlatRegOpenKey(WK_HKEY_LOCAL_MACHINE,
        "System\\CurrentControlSet\\Control\\Nls\\CodePage", &key) != WK_ERROR_SUCCESS) return;
    bytes = sizeof(acp);
    result = WkPlatRegQueryValue(key, "ACP", &type, acp, &bytes);
    WkPlatRegCloseKey(key);
    /* The system ACP is selected at boot. There is no per-thread fallback. */
    have1252 = result == WK_ERROR_SUCCESS && type == 1 && bytes == sizeof(acp) &&
        acp[0] == '1' && acp[1] == '2' && acp[2] == '5' && acp[3] == '2' && !acp[4];
    /* Windows 95's double-byte code pages: 932, 936, 949 and 950. */
    WkVxd95MultiByte = result == WK_ERROR_SUCCESS && type == 1 && bytes == 4 && acp[0] == '9' && !acp[3] &&
        ((acp[1] == '3' && (acp[2] == '2' || acp[2] == '6')) || (acp[1] == '4' && acp[2] == '9') ||
         (acp[1] == '5' && acp[2] == '0'));
}

static WCHAR decode1252(UCHAR c)
{
    return c >= 0x80 && c < 0xa0 ? decodeControls[c - 0x80] : c;
}

static UCHAR encode1252(WCHAR c)
{
    ULONG low = 0, high = sizeof(windows1252Fits) / sizeof(windows1252Fits[0]);
    if (c < 0x80) return (UCHAR)c;
    while (low < high) {
        ULONG mid = low + (high - low) / 2;
        if (c < windows1252Fits[mid].First) high = mid;
        else if (c > windows1252Fits[mid].Last) low = mid + 1;
        else return (UCHAR)(c + windows1252Fits[mid].Delta);
    }
    return '?';
}

static ULONG NTAPI ansiToUnicodeSize(PCANSI_STRING source)
{
    return ((ULONG)source->Length + 1) * sizeof(WCHAR);
}

static ULONG NTAPI unicodeToAnsiSize(PCUNICODE_STRING source)
{
    return source->Length / sizeof(WCHAR) + 1;
}

static NTSTATUS NTAPI ansiToUnicode(PUNICODE_STRING target, PCANSI_STRING source, BOOLEAN allocate)
{
    ULONG i, bytes = ansiToUnicodeSize(source);
    if (bytes > 0xffff) return STATUS_INVALID_PARAMETER_2;
    target->Length = (USHORT)(bytes - sizeof(WCHAR));
    if (allocate) {
        target->MaximumLength = (USHORT)bytes;
        target->Buffer = WkPoolAllocate(bytes);
        if (!target->Buffer) return STATUS_NO_MEMORY;
    } else if (bytes > target->MaximumLength) {
        return STATUS_BUFFER_OVERFLOW;
    }
    for (i = 0; i < source->Length; ++i)
        target->Buffer[i] = decode1252((UCHAR)source->Buffer[i]);
    target->Buffer[i] = 0;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI unicodeToAnsi(PANSI_STRING target, PCUNICODE_STRING source, BOOLEAN allocate)
{
    ULONG i, bytes = unicodeToAnsiSize(source);
    NTSTATUS status = STATUS_SUCCESS;
    target->Length = (USHORT)(bytes - 1);
    if (allocate) {
        target->MaximumLength = (USHORT)bytes;
        target->Buffer = WkPoolAllocate(bytes);
        if (!target->Buffer) return STATUS_NO_MEMORY;
    } else if (bytes > target->MaximumLength) {
        if (!target->MaximumLength) return STATUS_BUFFER_OVERFLOW;
        target->Length = (USHORT)(target->MaximumLength - 1);
        status = STATUS_BUFFER_OVERFLOW;
    }
    for (i = 0; i < target->Length; ++i)
        target->Buffer[i] = (CHAR)encode1252(source->Buffer[i]);
    target->Buffer[i] = 0;
    return status;
}

BOOLEAN WkVxd95AnsiOverride(const char *name, int (*same)(const char *, const char *), PVOID *address)
{
    static const WK_EXPORT WkVxd95AnsiExports[] = {
        { "RtlAnsiStringToUnicodeString", (PVOID)ansiToUnicode },
        { "RtlUnicodeStringToAnsiString", (PVOID)unicodeToAnsi },
        { "RtlxAnsiStringToUnicodeSize", (PVOID)ansiToUnicodeSize },
        { "RtlxUnicodeStringToAnsiSize", (PVOID)unicodeToAnsiSize },
        { NULL, NULL }
    };
    const WK_EXPORT *entry;
    for (entry = WkVxd95AnsiExports; entry->Name; ++entry) {
        if (same(name, entry->Name)) {
            *address = have1252 ? entry->Address : NULL;
            return TRUE;
        }
    }
    return FALSE;
}
