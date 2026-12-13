/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_VXD_XP_ACCESS_H
#define WK_VXD_XP_ACCESS_H

#include "wdxpaccess.h"

#define WK_SD_RELATIVE 0x8000
#define WK_SD_DACL_PRESENT 0x0004
typedef struct {
    UCHAR Revision, Reserved;
    USHORT Control;
    const UCHAR *Owner, *Group, *Sacl, *Dacl;
} WK_ABSOLUTE_SECURITY;

static UCHAR ownedToken;

static VOID NTAPI captureOwnedSubject(PSECURITY_SUBJECT_CONTEXT subject)
{
    subject->ClientToken = NULL;
    subject->PrimaryToken = (PACCESS_TOKEN)&ownedToken;
    subject->ImpersonationLevel = SecurityAnonymous;
    subject->ProcessAuditId = WkSchedCurrentProcess();
}

static VOID NTAPI releaseOwnedSubject(PSECURITY_SUBJECT_CONTEXT subject)
{
    subject->PrimaryToken = NULL;
}

static VOID NTAPI lockOwnedSubject(PSECURITY_SUBJECT_CONTEXT subject)
{
    (void)subject; /* The token and all its grants are immutable. */
}

static BOOLEAN NTAPI accessCheckOwned(PSECURITY_DESCRIPTOR descriptor,
    PSECURITY_SUBJECT_CONTEXT subject, BOOLEAN locked, ACCESS_MASK desired,
    ACCESS_MASK previous, PPRIVILEGE_SET *privileges, PGENERIC_MAPPING mapping,
    KPROCESSOR_MODE mode, PACCESS_MASK granted, PNTSTATUS status)
{
    const UCHAR *raw = descriptor, *acl, *owner;
    WK_ACCESS_MAPPING generic;
    ULONG control, result;
    BOOLEAN ok = FALSE;
    int shortcut;

    (void)locked;
    if (privileges) *privileges = NULL;
    *granted = 0;
    *status = STATUS_ACCESS_DENIED;
    shortcut = ownedAccessShortcut(desired, previous, (BOOLEAN)(mode == KernelMode),
                                   mapping ? &mapping->GenericAll : NULL, granted);
    if (shortcut >= 0) {
        if (shortcut) *status = STATUS_SUCCESS;
        return (BOOLEAN)shortcut;
    }
    if (!mapping) return FALSE;
    generic.Read = mapping->GenericRead;
    generic.Write = mapping->GenericWrite;
    generic.Execute = mapping->GenericExecute;
    generic.All = mapping->GenericAll;
    desired = mapOwnedAccess(desired, &generic);
    if (!subject || subject->PrimaryToken != (PACCESS_TOKEN)&ownedToken ||
        subject->ClientToken || !raw || WkIrql >= DISPATCH_LEVEL || !WkSehActive())
        return FALSE;

    __try {
        control = accessU16(raw + 2);
        if (raw[0] != 1) return FALSE;
        if (control & WK_SD_RELATIVE) {
            ULONG ownerOffset = accessU32(raw + 4);
            ULONG aclOffset = (control & WK_SD_DACL_PRESENT) ? accessU32(raw + 16) : 0;
            if ((ownerOffset && (ownerOffset < 20 || (ownerOffset & 3))) ||
                (aclOffset && (aclOffset < 20 || (aclOffset & 3))) ||
                ownerOffset > (ULONG_PTR)-1 - (ULONG_PTR)raw ||
                aclOffset > (ULONG_PTR)-1 - (ULONG_PTR)raw) return FALSE;
            owner = ownerOffset ? raw + ownerOffset : NULL;
            acl = aclOffset ? raw + aclOffset : NULL;
        } else {
            const WK_ABSOLUTE_SECURITY *absolute = descriptor;
            owner = absolute->Owner;
            acl = (control & WK_SD_DACL_PRESENT) ? (const UCHAR *)absolute->Dacl : NULL;
        }

        /* SeSecurityPrivilege is enabled in the owned LocalSystem
         * policy. The caller receives the privilege-use record. */
        ok = (BOOLEAN)ownedDaclAccess(acl, owner, desired & ~WK_ACCESS_SACL, previous,
                                     &generic, &result);
        if (ok && (desired & WK_ACCESS_SACL)) {
            if (privileges) {
                PPRIVILEGE_SET used = WkPoolAllocate(sizeof(*used));
                if (!used) {
                    *status = STATUS_INSUFFICIENT_RESOURCES;
                    return FALSE;
                }
                used->PrivilegeCount = 1;
                used->Control = PRIVILEGE_SET_ALL_NECESSARY;
                used->Privilege[0].Luid.LowPart = SE_SECURITY_PRIVILEGE;
                used->Privilege[0].Luid.HighPart = 0;
                used->Privilege[0].Attributes = SE_PRIVILEGE_USED_FOR_ACCESS;
                *privileges = used;
            }
            result |= WK_ACCESS_SACL;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return FALSE;
    }
    if (!ok) return FALSE;
    *granted = result;
    *status = STATUS_SUCCESS;
    return TRUE;
}

static VOID NTAPI freeOwnedPrivileges(PPRIVILEGE_SET privileges)
{
    if (privileges) WkPoolFree(privileges);
}

static const WK_EXPORT ownedAccessExports[] = {
    { "SeAccessCheck", (PVOID)accessCheckOwned },
    { "SeCaptureSubjectContext", (PVOID)captureOwnedSubject },
    { "SeReleaseSubjectContext", (PVOID)releaseOwnedSubject },
    { "SeLockSubjectContext", (PVOID)lockOwnedSubject },
    { "SeUnlockSubjectContext", (PVOID)lockOwnedSubject },
    { "SeFreePrivileges", (PVOID)freeOwnedPrivileges },
    { NULL, NULL }
};
#endif
