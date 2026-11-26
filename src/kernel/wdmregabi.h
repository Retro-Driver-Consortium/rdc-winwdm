/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
/* XP wdm.h 9071-9187 notification layouts, with private names so the
 * Windows 2000 DDK and host-test stand-ins can use the same ABI. */
#ifndef WK_REG_ABI_H
#define WK_REG_ABI_H
typedef NTSTATUS (NTAPI *WK_REG_CALLBACK)(PVOID, PVOID, PVOID);
typedef struct { PVOID Object; } WK_REG_OBJECT;
typedef struct { PVOID Object; PUNICODE_STRING ValueName; ULONG TitleIndex, Type; PVOID Data; ULONG DataSize; } WK_REG_SET;
typedef struct { PVOID Object; PUNICODE_STRING ValueName; } WK_REG_DELETE_VALUE;
typedef struct { PVOID Object; ULONG Index, Class; PVOID Information; ULONG Length; PULONG ResultLength; } WK_REG_ENUM;
typedef struct { PVOID Object; ULONG Class; PVOID Information; ULONG Length; PULONG ResultLength; } WK_REG_QUERY;
typedef struct { PVOID Object; PUNICODE_STRING ValueName; ULONG Class; PVOID Information; ULONG Length; PULONG ResultLength; } WK_REG_QUERY_VALUE;
typedef struct { PUNICODE_STRING CompleteName; } WK_REG_PRE;
typedef struct { PUNICODE_STRING CompleteName; PVOID Object; NTSTATUS Status; } WK_REG_POST;
/* Join a native parent's counted name and the relative name without
 * relying on either input having a terminator. */
static __inline NTSTATUS WkRegNameJoin(PUNICODE_STRING prefix, PUNICODE_STRING suffix,
    PWSTR buffer, ULONG bytes, PUNICODE_STRING result)
{
    ULONG parent = prefix ? prefix->Length / sizeof(WCHAR) : 0;
    ULONG tail = suffix->Length / sizeof(WCHAR), n = 0, i;
    BOOLEAN separator = parent && tail && suffix->Buffer[0] != '\\';
    ULONG chars = parent + tail + separator;
    if ((prefix && (prefix->Length & 1)) || (suffix->Length & 1) || chars > 0x7ffe)
        return STATUS_INVALID_PARAMETER;
    if (bytes < (chars + 1) * sizeof(WCHAR)) return STATUS_BUFFER_TOO_SMALL;
    for (i = 0; i < parent; ++i) buffer[n++] = prefix->Buffer[i];
    if (separator) buffer[n++] = '\\';
    for (i = 0; i < tail; ++i) buffer[n++] = suffix->Buffer[i];
    buffer[n] = 0;
    result->Buffer = buffer;
    result->Length = (USHORT)(n * sizeof(WCHAR));
    result->MaximumLength = (USHORT)((n + 1) * sizeof(WCHAR));
    return STATUS_SUCCESS;
}
#endif
