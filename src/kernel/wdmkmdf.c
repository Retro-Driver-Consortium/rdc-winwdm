/* Portable KMDF service additions (design record 0084, section 3.3).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include <stddef.h>
#include "wdmkmdf.h"
#include "wdmsd.h"
#include "wdxpntversion.h"
#include "wkcc.h"

BOOLEAN WkKmdfDebuggerEnabled;
ULONG_PTR WkKmdfBugCheckData[5];
PVOID WkKmdfDeviceObjectType;

/* Windows 2000 DDK ntddk.h: descriptor, SID, ACL and allowed ACE layouts.
 * ReactOS 0.4.16 ntoskrnl/se/sd.c documents the capture call's ABI and
 * the kernel-mode borrow when CaptureIfKernel is clear. */
#define SD_UNKNOWN_REVISION ((NTSTATUS)0xc0000058L)
#define SD_INVALID_ACL ((NTSTATUS)0xc0000077L)
#define SD_INVALID_SID ((NTSTATUS)0xc0000078L)
#define SD_INVALID_DESCRIPTOR ((NTSTATUS)0xc0000079L)
#define SD_NO_ACE_SPACE ((NTSTATUS)0xc0000099L)
#define SD_BAD_FORMAT ((NTSTATUS)0xc00000e7L)

typedef struct {
    UCHAR Revision, Sbz1;
    USHORT Control;
    PVOID Owner, Group, Sacl, Dacl;
} KMDF_SD_ABSOLUTE;

typedef struct {
    UCHAR Revision, Sbz1;
    USHORT Size, AceCount, Sbz2;
} KMDF_ACL;

typedef struct {
    UCHAR Type, Flags;
    USHORT Size;
} KMDF_ACE_HEADER;

typedef struct {
    KMDF_ACE_HEADER Header;
    ACCESS_MASK Mask;
} KMDF_ALLOWED_ACE;

typedef struct {
    UCHAR Revision, Count, Authority[6];
    ULONG SubAuthority[2];
} KMDF_SID;

WK_STATIC_ASSERT(sizeof(WK_SD_RELATIVE) == 20);
WK_STATIC_ASSERT(sizeof(KMDF_ACL) == 8);
WK_STATIC_ASSERT(sizeof(KMDF_ALLOWED_ACE) == 8);
WK_STATIC_ASSERT(offsetof(KMDF_SID, SubAuthority) == 8);

/* WDK 7.1 ntifs.h declares SeExports as a pointer variable. Keep the
 * privilege and SID slots in SE_EXPORTS order, including the NT5 additions.
 * The SID and privilege constants are from WDK 7.1 wdm.h and ntifs.h. */
typedef struct {
    ULONG Privileges[23][2];
    const KMDF_SID *LegacySids[19];
    const KMDF_SID *Nt5Sids[3];
    ULONG Nt5Privileges[3][2];
    const KMDF_SID *ServiceSids[2];
    ULONG LaterPrivileges[8][2];
    const KMDF_SID *LaterSids[7];
} KMDF_SE_EXPORTS;

#define SID0(auth) { 1, 0, { 0, 0, 0, 0, 0, auth }, { 0, 0 } }
#define SID1(auth, rid) { 1, 1, { 0, 0, 0, 0, 0, auth }, { rid, 0 } }
#define ALIAS(rid) { 1, 2, { 0, 0, 0, 0, 0, 5 }, { 32, rid } }
static const KMDF_SID legacySids[] = {
    SID1(0, 0), SID1(1, 0), SID1(2, 0), SID1(3, 0), SID1(3, 1),
    SID0(5), SID1(5, 1), SID1(5, 2), SID1(5, 3), SID1(5, 4), SID1(5, 18),
    ALIAS(544), ALIAS(545), ALIAS(546), ALIAS(547), ALIAS(548), ALIAS(549),
    ALIAS(550), ALIAS(551)
};
static const KMDF_SID nt5Sids[] = { SID1(5, 11), SID1(5, 12), SID1(5, 7) };
static const KMDF_SID serviceSids[] = { SID1(5, 19), SID1(5, 20) };
static const KMDF_SID laterSids[] = {
    SID1(5, 17), SID1(16, 0), SID1(16, 4096), SID1(16, 8192),
    SID1(16, 12288), SID1(16, 16384), SID1(3, 4)
};
#define LUID_VALUE(n) { n, 0 }
static const KMDF_SE_EXPORTS seExportTable = {
    { LUID_VALUE(2), LUID_VALUE(3), LUID_VALUE(4), LUID_VALUE(5), LUID_VALUE(6),
      LUID_VALUE(7), LUID_VALUE(8), LUID_VALUE(9), LUID_VALUE(10), LUID_VALUE(11),
      LUID_VALUE(12), LUID_VALUE(13), LUID_VALUE(14), LUID_VALUE(15), LUID_VALUE(16),
      LUID_VALUE(17), LUID_VALUE(18), LUID_VALUE(19), LUID_VALUE(20), LUID_VALUE(21),
      LUID_VALUE(22), LUID_VALUE(23), LUID_VALUE(24) },
    { &legacySids[0], &legacySids[1], &legacySids[2], &legacySids[3], &legacySids[4],
      &legacySids[5], &legacySids[6], &legacySids[7], &legacySids[8], &legacySids[9],
      &legacySids[10], &legacySids[11], &legacySids[12], &legacySids[13], &legacySids[14],
      &legacySids[15], &legacySids[16], &legacySids[17], &legacySids[18] },
    { &nt5Sids[0], &nt5Sids[1], &nt5Sids[2] },
    { LUID_VALUE(25), LUID_VALUE(26), LUID_VALUE(27) },
    { &serviceSids[0], &serviceSids[1] },
    { LUID_VALUE(28), LUID_VALUE(29), LUID_VALUE(30), LUID_VALUE(31), LUID_VALUE(32),
      LUID_VALUE(33), LUID_VALUE(34), LUID_VALUE(35) },
    { &laterSids[0], &laterSids[1], &laterSids[2], &laterSids[3], &laterSids[4],
      &laterSids[5], &laterSids[6] }
};
static const KMDF_SE_EXPORTS *seExports = &seExportTable;

/* Windows 2000 DDK ntddk.h: KeNumberProcessors is imported as a
 * pointer to a CCHAR cell; KeQueryActiveProcessors returns a KAFFINITY.
 * Both 9x hosts expose a single processor and have no thread affinity. */
static CCHAR kmdfNumberProcessors = 1;
static KAFFINITY NTAPI kmdfQueryActiveProcessors(VOID) { return 1; }
static VOID NTAPI keSetSystemAffinityThread(ULONG_PTR affinity) { (void)affinity; }
static VOID NTAPI keRevertToUserAffinityThread(VOID) { }

/* 9x has no NT object-manager handle table or object security to update. */
static NTSTATUS NTAPI obOpenObjectByPointer(PVOID object, ULONG attributes,
    PVOID accessState, ACCESS_MASK desiredAccess, PVOID type, KPROCESSOR_MODE mode,
    PHANDLE handle)
{
    (void)object; (void)attributes; (void)accessState; (void)desiredAccess;
    (void)type; (void)mode; (void)handle;
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS NTAPI zwSetSecurityObject(HANDLE handle, ULONG information, PVOID sd)
{
    (void)handle; (void)information; (void)sd;
    return STATUS_SUCCESS;
}

static ULONG NTAPI rtlLengthSid(const KMDF_SID *sid)
{
    return 8u + 4u * sid->Count;
}

#define SD_GET_SID(fn, member, bit) \
static NTSTATUS NTAPI fn(const KMDF_SD_ABSOLUTE *sd, PVOID *sid, PBOOLEAN defaulted) \
{ \
    if (sd->Revision != 1) return SD_UNKNOWN_REVISION; \
    *defaulted = (sd->Control & (bit)) != 0; \
    if (sd->Control & WK_SD_SELF_RELATIVE) { \
        ULONG offset = ((const WK_SD_RELATIVE *)sd)->member; \
        *sid = offset ? (UCHAR *)sd + offset : NULL; \
    } else { \
        *sid = sd->member; \
    } \
    return STATUS_SUCCESS; \
}

#define SD_GET_ACL(fn, member, presentBit, defaultBit) \
static NTSTATUS NTAPI fn(const KMDF_SD_ABSOLUTE *sd, PBOOLEAN present, \
                          PVOID *acl, PBOOLEAN defaulted) \
{ \
    if (sd->Revision != 1) return SD_UNKNOWN_REVISION; \
    *present = (sd->Control & (presentBit)) != 0; \
    if (*present) { \
        *defaulted = (sd->Control & (defaultBit)) != 0; \
        if (sd->Control & WK_SD_SELF_RELATIVE) { \
            ULONG offset = ((const WK_SD_RELATIVE *)sd)->member; \
            *acl = offset ? (UCHAR *)sd + offset : NULL; \
        } else { \
            *acl = sd->member; \
        } \
    } \
    return STATUS_SUCCESS; \
}

SD_GET_SID(rtlGetOwner, Owner, 0x0001)
SD_GET_SID(rtlGetGroup, Group, 0x0002)
SD_GET_ACL(rtlGetDacl, Dacl, WK_SD_DACL_PRESENT, 0x0008)
SD_GET_ACL(rtlGetSacl, Sacl, WK_SD_SACL_PRESENT, 0x0020)

static VOID copyBytes(UCHAR *to, const UCHAR *from, ULONG size)
{
    while (size--) *to++ = *from++;
}

static NTSTATUS NTAPI rtlAddAccessAllowedAce(KMDF_ACL *acl, ULONG revision,
                                             ACCESS_MASK mask, const KMDF_SID *sid)
{
    ULONG offset = sizeof(*acl), size, i;
    KMDF_ALLOWED_ACE *allowed;
    if (sid->Revision != 1 || sid->Count > 15) return SD_INVALID_SID;
    if (acl->Revision < 2 || acl->Revision > 4 || acl->Size < offset)
        return SD_INVALID_ACL;
    if (revision < 2 || revision > 4) return SD_UNKNOWN_REVISION;
    for (i = 0; i < acl->AceCount; ++i) {
        const KMDF_ACE_HEADER *ace;
        if (acl->Size - offset < sizeof(*ace)) return SD_INVALID_ACL;
        ace = (const KMDF_ACE_HEADER *)((const UCHAR *)acl + offset);
        size = ace->Size;
        if (size < sizeof(*ace) || (size & 3) || size > acl->Size - offset)
            return SD_INVALID_ACL;
        offset += size;
    }

    size = sizeof(*allowed) + rtlLengthSid(sid);
    if (size > acl->Size - offset) return SD_NO_ACE_SPACE;
    allowed = (KMDF_ALLOWED_ACE *)((UCHAR *)acl + offset);
    allowed->Header.Type = 0; /* ACCESS_ALLOWED_ACE_TYPE */
    allowed->Header.Flags = 0;
    allowed->Header.Size = (USHORT)size;
    allowed->Mask = mask;
    copyBytes((UCHAR *)(allowed + 1), (const UCHAR *)sid, size - sizeof(*allowed));
    ++acl->AceCount;
    if (revision > acl->Revision) acl->Revision = (UCHAR)revision;
    return STATUS_SUCCESS;
}

typedef struct {
    WK_SD_RELATIVE Header;
    const void *Parts[4];
    ULONG Lengths[4], Offsets[4];
    ULONG Size;
} KMDF_RELATIVE_LAYOUT;

static VOID layoutRelative(const KMDF_SD_ABSOLUTE *sd, KMDF_RELATIVE_LAYOUT *layout)
{
    ULONG i, required = sizeof(layout->Header);
    layout->Header.Revision = sd->Revision;
    layout->Header.Sbz1 = sd->Sbz1;
    layout->Header.Control = sd->Control | WK_SD_SELF_RELATIVE;
    layout->Parts[0] = (sd->Control & WK_SD_SACL_PRESENT) ? sd->Sacl : NULL;
    layout->Parts[1] = (sd->Control & WK_SD_DACL_PRESENT) ? sd->Dacl : NULL;
    layout->Parts[2] = sd->Owner;
    layout->Parts[3] = sd->Group;
    for (i = 0; i < 4; ++i) {
        const void *part = layout->Parts[i];
        layout->Offsets[i] = 0;
        layout->Lengths[i] = 0;
        if (part) {
            ULONG length = i < 2 ? ((const KMDF_ACL *)part)->Size : rtlLengthSid(part);
            layout->Offsets[i] = required;
            layout->Lengths[i] = length;
            required += (length + 3u) & ~3u;
        }
    }
    layout->Header.Sacl = layout->Offsets[0];
    layout->Header.Dacl = layout->Offsets[1];
    layout->Header.Owner = layout->Offsets[2];
    layout->Header.Group = layout->Offsets[3];
    layout->Size = required;
}

static VOID writeRelative(const KMDF_RELATIVE_LAYOUT *layout, WK_SD_RELATIVE *out)
{
    ULONG i;
    *out = layout->Header;
    for (i = 0; i < 4; ++i) {
        if (layout->Offsets[i]) {
            UCHAR *dst = (UCHAR *)out + layout->Offsets[i];
            ULONG size = layout->Lengths[i];
            ULONG j;
            copyBytes(dst, layout->Parts[i], size);
            for (j = size; j & 3; ++j) dst[j] = 0;
        }
    }
}

static NTSTATUS NTAPI rtlAbsoluteToSelfRelativeSD(const KMDF_SD_ABSOLUTE *sd,
                                                 WK_SD_RELATIVE *out, PULONG size)
{
    KMDF_RELATIVE_LAYOUT layout;
    if (sd->Revision != 1) return SD_UNKNOWN_REVISION;
    if (sd->Control & WK_SD_SELF_RELATIVE) return SD_BAD_FORMAT;
    layoutRelative(sd, &layout);
    if (!out || *size < layout.Size) {
        *size = layout.Size;
        return STATUS_BUFFER_TOO_SMALL;
    }
    writeRelative(&layout, out);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI seCaptureSecurityDescriptor(PVOID input, KPROCESSOR_MODE mode,
    ULONG pool, BOOLEAN captureIfKernel, PVOID *output)
{
    const KMDF_SD_ABSOLUTE *sd = input;
    PVOID copy;
    *output = NULL;
    if (!sd) return STATUS_SUCCESS;
    if (mode != KernelMode) return WkKmdfCaptureUserSecurityDescriptor(input, pool, output);
    if (sd->Revision != 1) return SD_UNKNOWN_REVISION;
    if (!captureIfKernel) {
        *output = input;
        return STATUS_SUCCESS;
    }
    if (sd->Control & WK_SD_SELF_RELATIVE) {
        ULONG size = WkSdRelativeLength(sd);
        if (!size) return SD_INVALID_DESCRIPTOR;
        copy = WkKmdfAllocateSecurityDescriptor(pool, size);
        if (!copy) return STATUS_INSUFFICIENT_RESOURCES;
        copyBytes(copy, input, size);
    } else {
        KMDF_RELATIVE_LAYOUT layout;
        layoutRelative(sd, &layout);
        copy = WkKmdfAllocateSecurityDescriptor(pool, layout.Size);
        if (!copy) return STATUS_INSUFFICIENT_RESOURCES;
        writeRelative(&layout, copy);
    }
    *output = copy;
    return STATUS_SUCCESS;
}

const WK_RTL_EXPORT WkKmdfExports[] = {
    { "KeSetSystemAffinityThread", (PVOID)keSetSystemAffinityThread },
    { "KeRevertToUserAffinityThread", (PVOID)keRevertToUserAffinityThread },
    { "KdDebuggerEnabled", &WkKmdfDebuggerEnabled },
    { "KiBugCheckData", WkKmdfBugCheckData },
    { "IoRegisterLastChanceShutdownNotification", (PVOID)WkKmdfRegisterLastChanceShutdown },
    { "IoDeviceObjectType", &WkKmdfDeviceObjectType },
    { "ObOpenObjectByPointer", (PVOID)obOpenObjectByPointer },
    { "ZwQuerySystemInformation", (PVOID)WkKmdfQuerySystemInformation },
    { "RtlAnsiCharToUnicodeChar", (PVOID)WkKmdfAnsiCharToUnicodeChar },
    { "SeExports", (PVOID)&seExports },
    { "RtlLengthSid", (PVOID)rtlLengthSid },
    { "RtlGetOwnerSecurityDescriptor", (PVOID)rtlGetOwner },
    { "RtlGetGroupSecurityDescriptor", (PVOID)rtlGetGroup },
    { "RtlGetDaclSecurityDescriptor", (PVOID)rtlGetDacl },
    { "RtlGetSaclSecurityDescriptor", (PVOID)rtlGetSacl },
    { "RtlAddAccessAllowedAce", (PVOID)rtlAddAccessAllowedAce },
    { "RtlAbsoluteToSelfRelativeSD", (PVOID)rtlAbsoluteToSelfRelativeSD },
    { "SeCaptureSecurityDescriptor", (PVOID)seCaptureSecurityDescriptor },
    { "ZwSetSecurityObject", (PVOID)zwSetSecurityObject },
    { "KeNumberProcessors", &kmdfNumberProcessors },
    { "KeQueryActiveProcessors", (PVOID)kmdfQueryActiveProcessors },
    { NULL, NULL }
};

static BOOLEAN NTAPI kmdfPsGetVersion(PULONG major, PULONG minor, PULONG build,
                                     PUNICODE_STRING csd)
{
    return WkXpReportedPsVersion(WkKmdfSelectedLevel(), major, minor, build, csd);
}

PVOID WkKmdfLookup(BOOLEAN enabled, const char *name,
                   int (*same)(const char *, const char *))
{
    const WK_RTL_EXPORT *entry;
    if (!enabled) return NULL;
    /* The 6.00 table already names PsGetVersion. Here the level comes from
     * the user's explicit choice, even if KMDF implied the 1.20 library. */
    if (same(name, "PsGetVersion")) return (PVOID)kmdfPsGetVersion;
    for (entry = WkKmdfExports; entry->Name; ++entry)
        if (same(name, entry->Name)) return entry->Address;
    return NULL;
}
