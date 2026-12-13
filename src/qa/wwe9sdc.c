/* Windows 98 family guest probe: ObLogSecurityDescriptor and ObDereferenceSecurityDescriptor.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9SDC"
#include "wwxpe9.h"

extern NTSTATUS (NTAPI *_imp__ObLogSecurityDescriptor)(PSECURITY_DESCRIPTOR,
    PSECURITY_DESCRIPTOR *, ULONG);
extern VOID (NTAPI *_imp__ObDereferenceSecurityDescriptor)(PSECURITY_DESCRIPTOR, ULONG);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    struct { UCHAR Revision, Reserved; USHORT Control; ULONG Owner, Group, Sacl, Dacl; } a, b;
    PSECURITY_DESCRIPTOR first = NULL, second = NULL, third = NULL;
    NTSTATUS sa, sb, sc;

    (void)driver;
    (void)registry;
    BEGIN();
    RtlZeroMemory(&a, sizeof(a));
    a.Revision = SECURITY_DESCRIPTOR_REVISION;
    a.Control = 0x8000; /* SE_SELF_RELATIVE */
    b = a;
    sa = _imp__ObLogSecurityDescriptor(&a, &first, 2);
    sb = _imp__ObLogSecurityDescriptor(&b, &second, 1);
    CHECK(NT_SUCCESS(sa) && first != NULL && first != &a);
    CHECK(NT_SUCCESS(sb) && second != NULL && second == first);
    if (NT_SUCCESS(sa) && first)
        _imp__ObDereferenceSecurityDescriptor(first, 2);
    if (NT_SUCCESS(sb) && second) {
        sc = _imp__ObLogSecurityDescriptor(&a, &third, 1);
        CHECK(NT_SUCCESS(sc) && third == second);
        if (NT_SUCCESS(sc) && third)
            _imp__ObDereferenceSecurityDescriptor(third, 1);
        _imp__ObDereferenceSecurityDescriptor(second, 1);
    }
    FINISH();
}

