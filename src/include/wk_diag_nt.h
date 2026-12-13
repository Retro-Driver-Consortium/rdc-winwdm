/* Native NT admission and controls for record 0145.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_DIAG_NT_H
#define WK_DIAG_NT_H

#include "wk_diag_table.h"

#define WK_DIAG_NAME_CHARS 32

/* PASSIVE_LEVEL, Windows 2000 DDK ntddk.h and DDK DispatchCreate.
 * Test the requested access rather than treating a successful ACL check
 * as permission to accept a relative, writable or maximum-access open. */
static __inline BOOLEAN WkDiagDirectRead(PIO_STACK_LOCATION sp)
{
    ACCESS_MASK access;
    if (!sp->FileObject || sp->FileObject->FileName.Length ||
        sp->FileObject->RelatedFileObject || !sp->Parameters.Create.SecurityContext)
        return FALSE;
    access = sp->Parameters.Create.SecurityContext->DesiredAccess;
    return (access & (GENERIC_READ | FILE_READ_DATA)) != 0 &&
        (access & ~(GENERIC_READ | FILE_GENERIC_READ)) == 0;
}

static __inline void WkDiagNtName(PUNICODE_STRING name, PWSTR buffer,
    PCWSTR prefix, PCWSTR family, ULONG number)
{
    PWSTR p = buffer;
    while (*prefix) *p++ = *prefix++;
    while (*family) *p++ = *family++;
    if (number >= 10) *p++ = (WCHAR)(L'0' + number / 10);
    *p++ = (WCHAR)(L'0' + number % 10);
    *p = 0;
    RtlInitUnicodeString(name, buffer);
}

static __inline NTSTATUS WkDiagNtStatus(int result)
{
    if (result == WK_DIAG_OK) return STATUS_SUCCESS;
    if (result == WK_DIAG_SHORT) return STATUS_BUFFER_TOO_SMALL;
    if (result == WK_DIAG_CLOSING) return STATUS_DELETE_PENDING;
    return STATUS_INVALID_PARAMETER;
}

#endif
