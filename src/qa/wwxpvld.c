/* WWXPVLD: the two descriptor validators over an absolute and a bounded
 * self-relative descriptor, each passed and refused once. XP accepts an
 * absent DACL even when requested. No unreadable descriptor is passed: the 98 SE and
 * Me supplement reads its validators' input directly.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

extern BOOLEAN (NTAPI *_imp__RtlValidSecurityDescriptor)(PSECURITY_DESCRIPTOR);
extern BOOLEAN (NTAPI *_imp__RtlValidRelativeSecurityDescriptor)(PSECURITY_DESCRIPTOR, ULONG, ULONG);

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    /* The absolute x86 layout of the Windows 2000 DDK's winnt.h. */
    struct {
        UCHAR Revision, Sbz1;
        USHORT Control;
        PVOID Owner, Group, Sacl, Dacl;
    } absolute;
    /* Self-relative: the header (revision 1, SE_SELF_RELATIVE), the owner at
     * 20, the SID S-1-5-18; the invalid copy's SID has revision 2. */
    ULONG relative[8] = { 0x80000001, 20, 0, 0, 0, 0x101, 0x05000000, 18 };
    ULONG invalid[8] = { 0x80000001, 20, 0, 0, 0, 0x102, 0x05000000, 18 };
    ULONG failures = 0;
    (void)driver;
    (void)registry;

    absolute.Sbz1 = 0;
    absolute.Control = 0;
    absolute.Group = NULL;
    absolute.Sacl = NULL;
    absolute.Dacl = NULL;
    absolute.Revision = 1;
    absolute.Owner = &relative[5];
    if (!_imp__RtlValidSecurityDescriptor((PSECURITY_DESCRIPTOR)&absolute)) ++failures;
    absolute.Owner = &invalid[5];
    if (_imp__RtlValidSecurityDescriptor((PSECURITY_DESCRIPTOR)&absolute)) ++failures;
    if (!_imp__RtlValidRelativeSecurityDescriptor((PSECURITY_DESCRIPTOR)relative, sizeof(relative),
                                                  OWNER_SECURITY_INFORMATION)) ++failures;
    if (_imp__RtlValidRelativeSecurityDescriptor((PSECURITY_DESCRIPTOR)invalid, sizeof(invalid),
                                                 OWNER_SECURITY_INFORMATION)) ++failures;
    if (_imp__RtlValidRelativeSecurityDescriptor((PSECURITY_DESCRIPTOR)relative, sizeof(relative) - 1,
                                                 OWNER_SECURITY_INFORMATION)) ++failures;
    if (!_imp__RtlValidRelativeSecurityDescriptor((PSECURITY_DESCRIPTOR)relative, sizeof(relative),
                                                  DACL_SECURITY_INFORMATION)) ++failures;
    DbgPrint("WWXPVLD: failures=%lu\r\n", failures);
    return failures ? STATUS_UNSUCCESSFUL : STATUS_SUCCESS;
}
