/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef WK_XP_NT_VERSION_H
#define WK_XP_NT_VERSION_H

#include "wdxpversion.h"

/* Windows 2000 DDK 5.00.2195, inc/ddk/ntddk.h:12639-12645.
 * PsGetVersion returns the checked-build flag and borrows its CSD buffer
 * from the running kernel. */
typedef BOOLEAN (NTAPI *WK_XP_PS_VERSION)(PULONG, PULONG, PULONG, PUNICODE_STRING);
typedef NTSTATUS (NTAPI *WK_XP_GET_VERSION)(WK_XP_VERSION *);

static __inline BOOLEAN WkXpReportedPsVersion(ULONG level, PULONG major, PULONG minor,
                                              PULONG build, PUNICODE_STRING csd)
{
    const WK_XP_VERSION_FACTS *facts = WkXpFactsForWdm(level);
    if (major) *major = facts->Major;
    if (minor) *minor = facts->Minor;
    if (build) *build = facts->Build;
    if (csd) {
        csd->Length = (USHORT)(facts->CsdUnits * sizeof(WCHAR));
        csd->MaximumLength = facts->Csd ? (USHORT)(csd->Length + sizeof(WCHAR)) : 0;
        csd->Buffer = (WCHAR *)facts->Csd;
    }
    return FALSE; /* The compatibility version describes a free build. */
}

static __inline NTSTATUS WkXpNtGetVersion(WK_XP_PS_VERSION get, WK_XP_VERSION *version,
                                          ULONG product, ULONG suites, BOOLEAN haveSp, ULONG sp)
{
    WK_XP_VERSION_FACTS facts;
    ULONG major = 0, minor = 0, build = 0;
    UNICODE_STRING csd = { 0, 0, NULL };

    if (!version || (version->Size != sizeof(*version) &&
                     version->Size != sizeof(WK_XP_VERSION_EX)))
        return STATUS_INVALID_PARAMETER;
    if (!get || (version->Size == sizeof(WK_XP_VERSION_EX) &&
                 (product < 1 || product > 3 || suites > 0xffff)))
        return STATUS_NOT_SUPPORTED;

    (void)get(&major, &minor, &build, &csd);
    if (!major || !build || (csd.Length & 1) ||
        csd.Length > csd.MaximumLength || (csd.Length && !csd.Buffer))
        return STATUS_NOT_SUPPORTED;

    facts.Major = major;
    facts.Minor = minor;
    facts.Build = build;
    facts.Platform = 2;   /* VER_PLATFORM_WIN32_NT, XP ntddk.h */
    facts.Csd = csd.Buffer;
    facts.CsdUnits = csd.Length / sizeof(*csd.Buffer);
    facts.ServicePackMajor = (unsigned short)(sp >> 8);
    facts.ServicePackMinor = (unsigned short)(sp & 0xff);
    facts.SuiteMask = (unsigned short)suites;
    facts.ProductType = (unsigned char)product;
    /* A maintenance string is not a reliable source of numeric SP fields. */
    facts.ExtendedAvailable = (unsigned char)(product != 0 && (haveSp || !csd.Length));
    return WkXpGetVersion(&facts, version);
}

#endif
