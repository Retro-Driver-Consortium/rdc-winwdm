/* Secure device creation and fallback shared with the KMDF port.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#if defined(RDC_KMDF_SECURITY_HOST_TEST) && !defined(WK_DEVICESEC_KMDF)
#include "kmdf_sec_host.h"
#define WdmlibIoCreateDeviceSecure WkTestNativeIoCreateDeviceSecure
#elif !defined(WK_DEVICESEC_KMDF)
#include <ntddk.h>

/* WDK 7.1 ntifs.h declares these kernel exports. The Windows 2000
 * DDK ntddk.h supplies their argument types and import libraries. */
NTKERNELAPI NTSTATUS NTAPI RtlAddAccessAllowedAce(PACL, ULONG, ACCESS_MASK, PSID);
NTKERNELAPI NTSTATUS NTAPI ObOpenObjectByPointer(PVOID, ULONG, PACCESS_STATE,
    ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE, PHANDLE);
NTSYSAPI NTSTATUS NTAPI ZwSetSecurityObject(HANDLE, SECURITY_INFORMATION, PSECURITY_DESCRIPTOR);
NTKERNELAPI VOID NTAPI ExFreePoolWithTag(PVOID, ULONG);

/* The older route links no C runtime. Keep the variable-length copies
 * local even when the DDK supplies RtlCopyMemory as a CRT macro. */
static void WkSecCopy(void *target, const void *source, SIZE_T bytes)
{
    volatile UCHAR *dst = target;
    const UCHAR *src = source;
    while (bytes--) *dst++ = *src++;
}

static void WkSecZero(void *target, SIZE_T bytes)
{
    volatile UCHAR *dst = target;
    while (bytes--) *dst++ = 0;
}

#undef RtlCopyMemory
#undef RtlZeroMemory
#define RtlCopyMemory WkSecCopy
#define RtlZeroMemory WkSecZero
#endif

#include "wkdevicesec.h"

#define WK_SEC_STRING(text) { sizeof(text) - sizeof(WCHAR), sizeof(text), (WCHAR *)(text) }
#define WK_SEC_COUNT(array) (sizeof(array) / sizeof((array)[0]))

/* The WDK 7.1 ntifs.h self-relative descriptor, SID and ACE layouts
 * also apply to Windows 2000. Use private names so the same source
 * can consume either DDK's declarations. */
typedef struct {
    UCHAR Value[6];
} WK_SEC_AUTHORITY;

typedef struct {
    UCHAR Revision, SubAuthorityCount;
    WK_SEC_AUTHORITY IdentifierAuthority;
    ULONG SubAuthority[1];
} WK_SEC_SID;

typedef struct {
    UCHAR AceType, AceFlags;
    USHORT AceSize;
} WK_SEC_ACE_HEADER;

typedef struct {
    WK_SEC_ACE_HEADER Header;
    ACCESS_MASK Mask;
    ULONG SidStart;
} WK_SEC_ALLOW_ACE;

typedef struct {
    UCHAR Revision, Sbz1;
    USHORT Control;
    ULONG Owner, Group, Sacl, Dacl;
} WK_SEC_RELATIVE;

/* The KMDF wrapper includes ntifs.h. The ntddk.h builds only
 * declare the opaque PSECURITY_DESCRIPTOR. */
#ifdef WK_DEVICESEC_KMDF
typedef SECURITY_DESCRIPTOR WK_SEC_ABSOLUTE;
#else
typedef struct {
    UCHAR Revision, Sbz1;
    USHORT Control;
    PSID Owner, Group;
    PACL Sacl, Dacl;
} WK_SEC_ABSOLUTE;
#endif

/* WDK 7.1 ntifs.h SECURITY_DESCRIPTOR layout on x86 and amd64. */
C_ASSERT(FIELD_OFFSET(WK_SEC_ABSOLUTE, Control) == 2 &&
         FIELD_OFFSET(WK_SEC_ABSOLUTE, Owner) == sizeof(void *) &&
         FIELD_OFFSET(WK_SEC_ABSOLUTE, Group) == 2 * sizeof(void *) &&
         FIELD_OFFSET(WK_SEC_ABSOLUTE, Sacl) == 3 * sizeof(void *) &&
         FIELD_OFFSET(WK_SEC_ABSOLUTE, Dacl) == 4 * sizeof(void *) &&
         sizeof(WK_SEC_ABSOLUTE) == 5 * sizeof(void *));

/* WDK 7.1 ntifs.h, SID revision and subauthority limit. */
#ifndef SID_REVISION
#define SID_REVISION 1
#endif
#ifndef SID_MAX_SUB_AUTHORITIES
#define SID_MAX_SUB_AUTHORITIES 15
#endif

#ifndef SE_SELF_RELATIVE
#define SE_GROUP_DEFAULTED 0x0002
#define SE_DACL_PRESENT 0x0004
#define SE_DACL_DEFAULTED 0x0008
#define SE_SACL_PRESENT 0x0010
#define SE_SACL_DEFAULTED 0x0020
#define SE_DACL_AUTO_INHERITED 0x0400
#define SE_DACL_PROTECTED 0x1000
#define SE_SELF_RELATIVE 0x8000
#endif
#ifndef ACCESS_ALLOWED_ACE_TYPE
#define ACCESS_ALLOWED_ACE_TYPE 0
#define ACCESS_DENIED_ACE_TYPE 1
#define SYSTEM_AUDIT_ACE_TYPE 2
#define OBJECT_INHERIT_ACE 1
#define CONTAINER_INHERIT_ACE 2
#endif

#define WK_SEC_SYSTEM_RID 18
#define WK_SEC_RESTRICTED_RID 12
#define WK_SEC_AUTHENTICATED_RID 11
#define WK_SEC_ANONYMOUS_RID 7
#define WK_SEC_LOCAL_SERVICE_RID 19
#define WK_SEC_NETWORK_SERVICE_RID 20

#define SID_HEADER_SIZE FIELD_OFFSET(WK_SEC_SID, SubAuthority)
#define SETTINGS_TYPE 1
#define SETTINGS_SD 2
#define SETTINGS_CHARACTERISTICS 4
#define SETTINGS_EXCLUSIVE 8
#define KEY_ATTRIBUTES (OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE)

typedef NTSTATUS (NTAPI *RDC_IO_CREATE_DEVICE_SECURE)(
    PDRIVER_OBJECT, ULONG, PUNICODE_STRING, ULONG, ULONG, BOOLEAN,
    PCUNICODE_STRING, LPCGUID, PDEVICE_OBJECT *);
typedef NTSTATUS (NTAPI *RDC_CAPTURE_SD)(PSECURITY_DESCRIPTOR, KPROCESSOR_MODE,
                                        POOL_TYPE, BOOLEAN, PSECURITY_DESCRIPTOR *);
typedef BOOLEAN (NTAPI *RDC_WDM_VERSION)(UCHAR, UCHAR);
typedef BOOLEAN (NTAPI *RDC_VALID_RELATIVE_SD)(PSECURITY_DESCRIPTOR, ULONG,
                                               SECURITY_INFORMATION);

typedef struct {
    ULONG Flags;
    ULONG DeviceType;
    PSECURITY_DESCRIPTOR Sd;
    ULONG Characteristics;
    ULONG Exclusive;
} CREATION_SETTINGS;

typedef struct {
    UCHAR Revision, SubAuthorityCount;
    WK_SEC_AUTHORITY IdentifierAuthority;
    ULONG Rid;
} SINGLE_RID_SID;

/* facility missing: the NT5 and later SeExports cells can lie beyond the
 * legacy block. These are the same NT-authority SIDs as the later cells.
 */
static SINGLE_RID_SID Restricted = { 1, 1, {{0, 0, 0, 0, 0, 5}}, WK_SEC_RESTRICTED_RID };
static SINGLE_RID_SID Authenticated = { 1, 1, {{0, 0, 0, 0, 0, 5}}, WK_SEC_AUTHENTICATED_RID };
static SINGLE_RID_SID Anonymous = { 1, 1, {{0, 0, 0, 0, 0, 5}}, WK_SEC_ANONYMOUS_RID };
static SINGLE_RID_SID LocalService = { 1, 1, {{0, 0, 0, 0, 0, 5}}, WK_SEC_LOCAL_SERVICE_RID };
static SINGLE_RID_SID NetworkService = { 1, 1, {{0, 0, 0, 0, 0, 5}}, WK_SEC_NETWORK_SERVICE_RID };

/* Well-known SID values from WDK 7.1 ntifs.h. Preserve the KMDF
 * port's native SID export cells on its supported legacy backends. */
#ifndef WK_DEVICESEC_KMDF
static SINGLE_RID_SID World = { 1, 1, {{0, 0, 0, 0, 0, 1}}, 0 };
static SINGLE_RID_SID Network = { 1, 1, {{0, 0, 0, 0, 0, 5}}, 2 };
static SINGLE_RID_SID Interactive = { 1, 1, {{0, 0, 0, 0, 0, 5}}, 4 };
static SINGLE_RID_SID System = { 1, 1, {{0, 0, 0, 0, 0, 5}}, WK_SEC_SYSTEM_RID };
static struct {
    UCHAR Revision, SubAuthorityCount;
    WK_SEC_AUTHORITY Authority;
    ULONG SubAuthority[2];
} Builtin[] = {
    { 1, 2, {{0, 0, 0, 0, 0, 5}}, {32, 544} },
    { 1, 2, {{0, 0, 0, 0, 0, 5}}, {32, 546} },
    { 1, 2, {{0, 0, 0, 0, 0, 5}}, {32, 545} }
};
#define WK_SEC_CELL(name, sid) 0, sid
#else
#define WK_SEC_CELL(name, sid) FIELD_OFFSET(SE_EXPORTS, name), NULL
#endif

static const struct {
    WCHAR Code[3];
    ULONG ExportOffset;
    PSID LocalSid;
    BOOLEAN NeedsWdm120;
} SidCodes[] = {
    { L"WD", WK_SEC_CELL(SeWorldSid, &World), FALSE },
    { L"BA", WK_SEC_CELL(SeAliasAdminsSid, &Builtin[0]), FALSE },
    { L"SY", WK_SEC_CELL(SeLocalSystemSid, &System), FALSE },
    { L"IU", WK_SEC_CELL(SeInteractiveSid, &Interactive), FALSE },
    { L"RC", 0, &Restricted, FALSE },
    { L"AU", 0, &Authenticated, FALSE },
    { L"NU", WK_SEC_CELL(SeNetworkSid, &Network), FALSE },
    { L"AN", 0, &Anonymous, FALSE },
    { L"BG", WK_SEC_CELL(SeAliasGuestsSid, &Builtin[1]), FALSE },
    { L"BU", WK_SEC_CELL(SeAliasUsersSid, &Builtin[2]), FALSE },
    { L"LS", 0, &LocalService, TRUE },
    { L"NS", 0, &NetworkService, TRUE }
};

static const struct {
    WCHAR Code[3];
    ACCESS_MASK Mask;
} RightCodes[] = {
    { L"RC", READ_CONTROL }, { L"WD", WRITE_DAC },
    { L"WO", WRITE_OWNER }, { L"SD", DELETE },
    { L"GA", GENERIC_ALL }, { L"GR", GENERIC_READ },
    { L"GW", GENERIC_WRITE }, { L"GX", GENERIC_EXECUTE }
};

/* not reproduced: use local wide-string primitives with the kernel's
 * C-locale ASCII case folding to avoid adding CRT imports.
 */
static WCHAR Upper(WCHAR ch)
{
    if (ch >= L'a' && ch <= L'z')
        return ch - (L'a' - L'A');
    return ch;
}

static BOOLEAN MatchCode(const WCHAR *text, const WCHAR *code, ULONG length)
{
    for (; length != 0; --length, ++text, ++code) {
        if (*text == L'\0' || Upper(*text) != Upper(*code))
            return FALSE;
    }
    return TRUE;
}

static const WCHAR *FindColon(const WCHAR *text)
{
    while (*text != L'\0' && *text != L':')
        ++text;
    return *text == L':' ? text : NULL;
}

static ULONG StringLength(const WCHAR *text)
{
    const WCHAR *end = text;

    while (*end != L'\0')
        ++end;
    return (ULONG)(end - text);
}

static const WCHAR *SkipSpaces(const WCHAR *text)
{
    while (*text == L' ')
        ++text;
    return text;
}

static const WCHAR *ParseMask(const WCHAR *text, ACCESS_MASK *mask)
{
    const WCHAR *start = text;
    ULONG base = 16, value = 0;

    *mask = 0;
    if (text[0] == L'0' && Upper(text[1]) == L'X')
        start += 2;
    else if (text[0] >= L'0' && text[0] <= L'9')
        base = 10;

    for (text = start; *text != L'\0'; ++text) {
        WCHAR ch = Upper(*text);
        ULONG digit, next;

        if (ch >= L'0' && ch <= L'9')
            digit = ch - L'0';
        else if (base == 16 && ch >= L'A' && ch <= L'F')
            digit = ch - L'A' + 10;
        else
            break;
        next = value * base + digit;
        if (next < value)
            return NULL;
        value = next;
    }
    if (text == start)
        return NULL;
    *mask = value;
    return text;
}

static const WCHAR *ReadRight(const WCHAR *text, ACCESS_MASK *mask)
{
    ULONG i;

    for (i = 0; i < WK_SEC_COUNT(RightCodes); ++i) {
        if (MatchCode(text, RightCodes[i].Code, 2)) {
            *mask |= RightCodes[i].Mask;
            return text + 2;
        }
    }
    return ParseMask(text, mask);
}

static BOOLEAN Wdm120Available(void)
{
    UNICODE_STRING name = WK_SEC_STRING(L"IoIsWdmVersionAvailable");
    RDC_WDM_VERSION available;

    /* facility missing: older hosts may lack this export. Treat that as
     * FALSE, the same result as a host below WDM 1.20.
     */
    available = (RDC_WDM_VERSION)MmGetSystemRoutineAddress(&name);
    return available != NULL && available(1, 0x20);
}

static NTSTATUS GetSid(const WCHAR *text, PSID *sid)
{
    ULONG i;

    *sid = NULL;
    for (i = 0; i < WK_SEC_COUNT(SidCodes); ++i) {
        if (!MatchCode(text, SidCodes[i].Code, 2))
            continue;
        if (SidCodes[i].NeedsWdm120 && !Wdm120Available())
            return STATUS_SUCCESS;
        if (SidCodes[i].LocalSid != NULL)
            *sid = SidCodes[i].LocalSid;
#ifdef WK_DEVICESEC_KMDF
        else
            *sid = *(PSID *)((PUCHAR)SeExports + SidCodes[i].ExportOffset);
#endif
        return STATUS_SUCCESS;
    }
    return STATUS_NONE_MAPPED;
}

static NTSTATUS AddAce(PACL *acl, ULONG *used, ACCESS_MASK mask, ULONG remaining, PSID sid)
{
    /* not reproduced: compute RtlLengthSid locally to avoid a new import. */
    ULONG need = SID_HEADER_SIZE + 4 * ((WK_SEC_SID *)sid)->SubAuthorityCount + 8;
    ULONG newUsed = *used + need;

    if (newUsed > (MAXUSHORT & ~3UL))
        return STATUS_INVALID_ACL;
    if (newUsed > (*acl)->AclSize) {
        ULONG size = need * remaining + *used;
        PACL larger;

        if (size > (MAXUSHORT & ~3UL))
            size = MAXUSHORT & ~3UL;
        larger = ExAllocatePoolWithTag(PagedPool, size, 'lAeS');
        if (larger == NULL)
            return STATUS_INSUFFICIENT_RESOURCES;
        RtlZeroMemory(larger, size);
        RtlCopyMemory(larger, *acl, *used);
        larger->AclSize = (USHORT)size;
        ExFreePoolWithTag(*acl, 0);
        *acl = larger;
    }
    *used = newUsed;
    return RtlAddAccessAllowedAce(*acl, ACL_REVISION, mask, sid);
}

static NTSTATUS ReadAce(const WCHAR **position, ACCESS_MASK *mask, PSID *sid)
{
    const WCHAR *text = SkipSpaces(*position);
    NTSTATUS status;
    ULONG i;

    *mask = 0;
    if (*text == L'(')
        text = SkipSpaces(text + 1);
    if (!MatchCode(text, L"A", 1) || text[1] == L'\0')
        return STATUS_INVALID_PARAMETER;
    text = SkipSpaces(text + 2);
    if (*text != L';')
        return STATUS_INVALID_PARAMETER;

    text = SkipSpaces(text + 1);
    if (*text != L';') {
        do {
            text = ReadRight(SkipSpaces(text), mask);
            if (text == NULL)
                return STATUS_INVALID_PARAMETER;
        } while (*text != L';');
    }
    ++text;
    for (i = 0; i < 2; ++i) {
        text = SkipSpaces(text);
        /* not reproduced: stop on a missing delimiter instead of advancing
         * unconditionally. This preserves the status and bounds the read.
         */
        if (*text != L';')
            return STATUS_INVALID_PARAMETER;
        ++text;
    }
    text = SkipSpaces(text);
    status = GetSid(text, sid);
    if (!NT_SUCCESS(status))
        return status;
    text = SkipSpaces(text + 2);
    if (*text != L')')
        return STATUS_INVALID_ACL;
    ++text;
    if (*text == L'(')
        ++text;
    *position = text;
    return STATUS_SUCCESS;
}

static NTSTATUS GetAcl(const WCHAR *text, PACL *result, const WCHAR **end)
{
    const WCHAR *colon = FindColon(text), *p;
    ULONG semicolons = 0, count, size, used = sizeof(ACL), i;
    BOOLEAN nonspace = FALSE;
    PACL acl;
    NTSTATUS status;

    *result = NULL;
    if (colon == text)
        return STATUS_INVALID_PARAMETER;
    *end = colon == NULL ? text + StringLength(text) : colon - 1;
    for (p = text; p < *end; ++p) {
        if (*p == L';')
            ++semicolons;
        else if (*p != L' ')
            nonspace = TRUE;
    }
    if (semicolons % 5 != 0 || (semicolons == 0 && nonspace))
        return STATUS_INVALID_PARAMETER;

    count = semicolons / 5;
    size = count * 48 + sizeof(ACL);
    if (size > (MAXUSHORT & ~3UL))
        size = MAXUSHORT & ~3UL;
    acl = ExAllocatePoolWithTag(PagedPool, size, 'lAeS');
    if (acl == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;
    /* The library writes the ACL header directly. */
    RtlZeroMemory(acl, size);
    acl->AclRevision = ACL_REVISION;
    acl->AclSize = (USHORT)size;

    for (i = 0; i < count; ++i) {
        ACCESS_MASK mask;
        PSID sid;

        status = ReadAce(&text, &mask, &sid);
        if (!NT_SUCCESS(status))
            goto fail;
        if (sid != NULL) {
            status = AddAce(&acl, &used, mask, count - i, sid);
            if (!NT_SUCCESS(status))
                goto fail;
        }
    }
    acl->AclSize = (USHORT)used;
    *result = acl;
    return STATUS_SUCCESS;

fail:
    ExFreePoolWithTag(acl, 0);
    return status;
}

static NTSTATUS DaclFromString(const WCHAR *text, USHORT *control, PACL *acl)
{
    const WCHAR *end;
    NTSTATUS status;

    *acl = NULL;
    *control = 0;
    text = SkipSpaces(text);
    if (text[0] != L'D' || text[1] != L':')
        return STATUS_INVALID_PARAMETER;
    text += 2;
    *control = SE_DACL_DEFAULTED;
    if (*text == L'P') {
        *control |= SE_DACL_PROTECTED;
        ++text;
    }
    status = GetAcl(text, acl, &end);
    if (NT_SUCCESS(status) && *SkipSpaces(end) != L'\0') {
        ExFreePoolWithTag(*acl, 0);
        *acl = NULL;
        status = STATUS_INVALID_PARAMETER;
    }
    return status;
}

static NTSTATUS SddlToSd(PCUNICODE_STRING sddl, PSECURITY_DESCRIPTOR *result)
{
    const WCHAR *text;
    WCHAR *copy = NULL;
    PACL acl;
    USHORT control;
    ULONG length;
    WK_SEC_RELATIVE *sd;
    NTSTATUS status;

    *result = NULL;
    /* not reproduced: a NULL UNICODE_STRING returns a status instead of
     * faulting in the library.
     */
    if (sddl == NULL)
        return STATUS_INVALID_PARAMETER;
    length = sddl->Length + sizeof(WCHAR);
    text = sddl->Buffer;
    if (sddl->MaximumLength != length || text[sddl->Length / sizeof(WCHAR)] != L'\0') {
        copy = ExAllocatePoolWithTag(PagedPool, length, 'sTeS');
        if (copy == NULL)
            return STATUS_INSUFFICIENT_RESOURCES;
        RtlCopyMemory(copy, text, sddl->Length);
        copy[sddl->Length / sizeof(WCHAR)] = L'\0';
        text = copy;
    }

    status = DaclFromString(text, &control, &acl);
    if (NT_SUCCESS(status)) {
        /* not reproduced: write the DACL-only self-relative layout and
         * length directly to avoid the descriptor-conversion imports.
         */
        sd = ExAllocatePoolWithTag(PagedPool, sizeof(*sd) + acl->AclSize, 'dSeS');
        if (sd != NULL) {
            RtlZeroMemory(sd, sizeof(*sd));
            sd->Revision = SECURITY_DESCRIPTOR_REVISION;
            sd->Control = SE_SELF_RELATIVE | SE_DACL_PRESENT | control;
            sd->Dacl = sizeof(*sd);
            RtlCopyMemory(sd + 1, acl, acl->AclSize);
            *result = sd;
        } else {
            status = STATUS_INSUFFICIENT_RESOURCES;
        }
        ExFreePoolWithTag(acl, 0);
    }
    if (copy != NULL)
        ExFreePoolWithTag(copy, 0);
    return status;
}

/* Retain the legacy bounds checks for hosts without descriptor capture. */
static BOOLEAN ValidSid(const WK_SEC_SID *sid, ULONG length)
{
    return length >= SID_HEADER_SIZE && sid->Revision == SID_REVISION &&
           sid->SubAuthorityCount <= SID_MAX_SUB_AUTHORITIES &&
           sid->SubAuthorityCount * sizeof(ULONG) <= length - SID_HEADER_SIZE;
}

/* Microsoft [MS-DTYP] 2.4.4 defines the ACE layout and DWORD alignment. */
static BOOLEAN ValidLegacyAcl(const ACL *acl, ULONG length, BOOLEAN audit)
{
    ULONG offset = sizeof(*acl);
    ULONG i;

    if (length < sizeof(*acl) || acl->AclSize < sizeof(*acl) ||
        acl->AclSize > length || (acl->AclSize & 3) != 0 ||
        acl->AclRevision != ACL_REVISION)
        return FALSE;
    for (i = 0; i < acl->AceCount; ++i) {
        const WK_SEC_ACE_HEADER *ace;
        ULONG sidOffset = FIELD_OFFSET(WK_SEC_ALLOW_ACE, SidStart);

        if (acl->AclSize - offset < sizeof(*ace))
            return FALSE;
        ace = (const WK_SEC_ACE_HEADER *)((const UCHAR *)acl + offset);
        if (ace->AceSize < sidOffset + SID_HEADER_SIZE ||
            ace->AceSize > acl->AclSize - offset || (ace->AceSize & 3) != 0 ||
            (audit ? ace->AceType != SYSTEM_AUDIT_ACE_TYPE :
             (ace->AceType != ACCESS_ALLOWED_ACE_TYPE &&
              ace->AceType != ACCESS_DENIED_ACE_TYPE)) ||
            !ValidSid((const WK_SEC_SID *)((const UCHAR *)ace + sidOffset),
                      ace->AceSize - sidOffset))
            return FALSE;
        offset += ace->AceSize;
    }
    /* AclSize can include unused bytes (WDK ACL_SIZE_INFORMATION). */
    return TRUE;
}

/* RtlValidAcl's structural rules, for the check before the kernel's capture:
 * ACL revisions 2 to 4, every ACE inside AclSize and DWORD-sized, the WK_SEC_SID of
 * the four original ACE kinds (allowed, denied, audit, alarm) inside its ACE.
 * Other ACE kinds are held to the size rules only, so no well-formed
 * descriptor is refused here that the capture would take.
 */
#define RDC_ACL_REVISION_MIN 2
#define RDC_ACL_REVISION_MAX 4
#define RDC_SID_ACE_TYPE_MAX 3

static BOOLEAN ValidAcl(const ACL *acl, ULONG length)
{
    ULONG sidOffset = FIELD_OFFSET(WK_SEC_ALLOW_ACE, SidStart);
    ULONG offset = sizeof(*acl);
    ULONG i;

    if (length < sizeof(*acl) || acl->AclRevision < RDC_ACL_REVISION_MIN ||
        acl->AclRevision > RDC_ACL_REVISION_MAX || acl->AclSize < sizeof(*acl) ||
        acl->AclSize > length || (acl->AclSize & 3) != 0)
        return FALSE;
    for (i = 0; i < acl->AceCount; ++i) {
        const WK_SEC_ACE_HEADER *ace;

        if (acl->AclSize - offset < sizeof(*ace))
            return FALSE;
        ace = (const WK_SEC_ACE_HEADER *)((const UCHAR *)acl + offset);
        if (ace->AceSize < sizeof(*ace) || (ace->AceSize & 3) != 0 ||
            ace->AceSize > acl->AclSize - offset)
            return FALSE;
        if (ace->AceType <= RDC_SID_ACE_TYPE_MAX &&
            (ace->AceSize < sidOffset ||
             !ValidSid((const WK_SEC_SID *)((const UCHAR *)ace + sidOffset),
                       ace->AceSize - sidOffset)))
            return FALSE;
        offset += ace->AceSize;
    }
    return TRUE;
}

typedef enum {
    RelativeSid, RelativeDacl, RelativeSacl, RelativeAcl
} RELATIVE_PART_KIND;

static BOOLEAN ValidRelativePart(const WK_SEC_RELATIVE *sd,
                                 ULONG length, ULONG offset, RELATIVE_PART_KIND kind)
{
    const UCHAR *part;

    if (offset == 0)
        return TRUE;
    if ((offset & 3) != 0 || offset < sizeof(*sd) || offset >= length)
        return FALSE;
    part = (const UCHAR *)sd + offset;
    if (kind == RelativeSid)
        return ValidSid((const WK_SEC_SID *)part, length - offset);
    if (kind == RelativeAcl)
        return ValidAcl((const ACL *)part, length - offset);
    return ValidLegacyAcl((const ACL *)part, length - offset, (BOOLEAN)(kind == RelativeSacl));
}

/* RtlValidRelativeSecurityDescriptor(sd, length, 0), for kernels that do
 * not export it (NT 4.0 and earlier): a self-relative header inside length,
 * each present part DWORD-aligned, past the header and inside length.
 */
static BOOLEAN ValidRelativeDescriptor(const WK_SEC_RELATIVE *sd,
                                       ULONG length)
{
    return length >= sizeof(*sd) && (sd->Control & SE_SELF_RELATIVE) &&
           ValidRelativePart(sd, length, sd->Owner, RelativeSid) &&
           ValidRelativePart(sd, length, sd->Group, RelativeSid) &&
           ValidRelativePart(sd, length, sd->Sacl, RelativeAcl) &&
           ValidRelativePart(sd, length, sd->Dacl, RelativeAcl);
}

static NTSTATUS CaptureDescriptor(PSECURITY_DESCRIPTOR descriptor, ULONG length,
                                  PSECURITY_DESCRIPTOR *result)
{
    UNICODE_STRING name = WK_SEC_STRING(L"SeCaptureSecurityDescriptor");
    UNICODE_STRING validName = WK_SEC_STRING(L"RtlValidRelativeSecurityDescriptor");
    RDC_CAPTURE_SD capture;
    RDC_VALID_RELATIVE_SD valid;
    const WK_SEC_RELATIVE *sd = descriptor;

    *result = NULL;
    /* The capture's own status for a descriptor of another revision. */
    if (length != 0 && sd->Revision != SECURITY_DESCRIPTOR_REVISION)
        return STATUS_UNKNOWN_REVISION;
    capture = (RDC_CAPTURE_SD)MmGetSystemRoutineAddress(&name);
    if (capture != NULL) {
        /* not reproduced: the library passes the registry bytes to
         * SeCaptureSecurityDescriptor without checking DataLength; checked
         * here so a short or malformed value cannot make the kernel read
         * past the value (identical for well-formed values). The capture
         * reads the header, the owner and group SIDs by their counts and
         * each ACL by its AclSize, all held inside the value here; ACE
         * bodies of other kinds lie inside AclSize and so inside the value.
         */
        valid = (RDC_VALID_RELATIVE_SD)MmGetSystemRoutineAddress(&validName);
        if (length < sizeof(*sd) ||
            (valid != NULL ? !valid(descriptor, length, 0) :
                             !ValidRelativeDescriptor(sd, length)))
            return STATUS_INVALID_SECURITY_DESCR;
        return capture(descriptor, KernelMode, PagedPool, TRUE, result);
    }

    /* facility missing: bound every component before copying when the
     * kernel has no capture export. Classic allow, deny and audit ACEs
     * are the layouts understood by this legacy validation path.
     */
    if (length < sizeof(*sd) || !(sd->Control & SE_SELF_RELATIVE) ||
        !ValidRelativePart(sd, length, sd->Owner, RelativeSid) ||
        !ValidRelativePart(sd, length, sd->Group, RelativeSid) ||
        !ValidRelativePart(sd, length, sd->Sacl, RelativeSacl) ||
        !ValidRelativePart(sd, length, sd->Dacl, RelativeDacl))
        return STATUS_INVALID_SECURITY_DESCR;

    *result = ExAllocatePoolWithTag(PagedPool, length, 'sKdR');
    if (*result == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;
    RtlCopyMemory(*result, sd, length);
    return STATUS_SUCCESS;
}

static NTSTATUS SecInfo(PSECURITY_DESCRIPTOR descriptor, BOOLEAN *defaulted,
                        SECURITY_INFORMATION *info)
{
    const WK_SEC_ABSOLUTE *sd = descriptor;
    const WK_SEC_RELATIVE *relative = descriptor;
    USHORT control = sd->Control;

    /* not reproduced: combine the four Rtl descriptor queries locally
     * to avoid imports. Owner and Group always write their defaulted
     * flag, but each ACL only writes it when present.
     */
    if (sd->Revision != SECURITY_DESCRIPTOR_REVISION)
        return STATUS_UNKNOWN_REVISION;
    *info = 0;
    if ((control & SE_SELF_RELATIVE) ? relative->Owner != 0 : sd->Owner != NULL)
        *info |= OWNER_SECURITY_INFORMATION;
    if ((control & SE_SELF_RELATIVE) ? relative->Group != 0 : sd->Group != NULL)
        *info |= GROUP_SECURITY_INFORMATION;
    *defaulted = (control & SE_GROUP_DEFAULTED) != 0;
    if (control & SE_SACL_PRESENT) {
        *info |= SACL_SECURITY_INFORMATION;
        *defaulted = (control & SE_SACL_DEFAULTED) != 0;
    }
    if (control & SE_DACL_PRESENT) {
        *info |= DACL_SECURITY_INFORMATION;
        *defaulted = (control & SE_DACL_DEFAULTED) != 0;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS ApplySecurity(PDEVICE_OBJECT device, const CREATION_SETTINGS *settings)
{
    UNICODE_STRING name = WK_SEC_STRING(L"IoDeviceObjectType");
    POBJECT_TYPE *type;
    SECURITY_INFORMATION info;
    ACCESS_MASK access = 0;
    BOOLEAN defaulted;
    HANDLE handle;
    NTSTATUS status;

    if (!(settings->Flags & SETTINGS_SD))
        return STATUS_SUCCESS;
    status = SecInfo(settings->Sd, &defaulted, &info);
    if (!NT_SUCCESS(status))
        return status;
#if defined(WK_DEVICESEC_KMDF) && !defined(_WIN64)
    {
        UNICODE_STRING capability = WK_SEC_STRING(L"WkKmdfHasNoObjectSecurity");
        BOOLEAN (NTAPI *hasNoObjectSecurity)(void);

        /* The 98-family host can create the device but cannot secure it. */
        hasNoObjectSecurity = (BOOLEAN (NTAPI *)(void))MmGetSystemRoutineAddress(&capability);
        if (hasNoObjectSecurity && hasNoObjectSecurity())
            return STATUS_SUCCESS;
    }
#endif
    if (info & (OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION))
        access = WRITE_OWNER;
    if (info & DACL_SECURITY_INFORMATION)
        access |= WRITE_DAC;
    if (info & SACL_SECURITY_INFORMATION)
        access |= ACCESS_SYSTEM_SECURITY;

    /* WDK 7.1 ObOpenObjectByPointer permits a NULL type in KernelMode.
     * This is the device pointer just returned by IoCreateDevice. */
    type = (POBJECT_TYPE *)MmGetSystemRoutineAddress(&name);
    status = ObOpenObjectByPointer(device, OBJ_KERNEL_HANDLE, NULL, access,
                                   type != NULL ? *type : NULL, KernelMode, &handle);
    if (!NT_SUCCESS(status))
        return status;

    status = ZwSetSecurityObject(handle, info, settings->Sd);
    ZwClose(handle);
    return status;
}

static WCHAR *WriteHex(WCHAR *text, ULONG value, ULONG digits)
{
    static const WCHAR hex[] = L"0123456789ABCDEF";
    ULONG i;

    for (i = digits; i != 0; --i) {
        text[i - 1] = hex[value & 15];
        value >>= 4;
    }
    return text + digits;
}

static void GuidString(LPCGUID guid, WCHAR *text)
{
    ULONG i;

    /* not reproduced: format the uppercase GUID directly, avoiding a
     * kernel formatting import.
     */
    *text++ = L'{';
    text = WriteHex(text, guid->Data1, 8);
    *text++ = L'-';
    text = WriteHex(text, guid->Data2, 4);
    *text++ = L'-';
    text = WriteHex(text, guid->Data3, 4);
    *text++ = L'-';
    for (i = 0; i < 8; ++i) {
        if (i == 2)
            *text++ = L'-';
        text = WriteHex(text, guid->Data4[i], 2);
    }
    *text++ = L'}';
    *text = L'\0';
}

static NTSTATUS OpenClassKey(LPCGUID guid, ACCESS_MASK access, BOOLEAN create,
                             ULONG *disposition, HANDLE *key)
{
    UNICODE_STRING rootName = WK_SEC_STRING(
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\Class");
    WCHAR text[39];
    UNICODE_STRING className = WK_SEC_STRING(text);
    OBJECT_ATTRIBUTES attributes;
    ULONG opened = REG_OPENED_EXISTING_KEY;
    HANDLE root, current;
    NTSTATUS status;

    *key = NULL;
    if (disposition != NULL)
        *disposition = 0;
    InitializeObjectAttributes(&attributes, &rootName, KEY_ATTRIBUTES, NULL, NULL);
    status = ZwOpenKey(&root, KEY_READ, &attributes);
    if (!NT_SUCCESS(status))
        return status;

    GuidString(guid, text);
    InitializeObjectAttributes(&attributes, &className, KEY_ATTRIBUTES, root, NULL);
    if (create)
        status = ZwCreateKey(&current, access, &attributes, 0, NULL, 0, &opened);
    else
        status = ZwOpenKey(&current, access, &attributes);
    ZwClose(root);
    if (NT_SUCCESS(status)) {
        *key = current;
        if (disposition != NULL)
            *disposition = opened;
    }
    return status;
}

static NTSTATUS SetString(HANDLE key, PUNICODE_STRING name, PUNICODE_STRING value)
{
    WCHAR *buffer = value->Buffer;
    ULONG length = value->Length + sizeof(WCHAR);
    NTSTATUS status;

    if (value->MaximumLength < length) {
        buffer = ExAllocatePoolWithTag(PagedPool, length, 'cUpP');
        if (buffer == NULL)
            return STATUS_INSUFFICIENT_RESOURCES;
        RtlCopyMemory(buffer, value->Buffer, value->Length);
    }
    buffer[value->Length / sizeof(WCHAR)] = L'\0';
    status = ZwSetValueKey(key, name, 0, REG_SZ, buffer, length);
    if (buffer != value->Buffer)
        ExFreePoolWithTag(buffer, 0);
    return status;
}

static NTSTATUS GetDword(HANDLE key, PUNICODE_STRING name, ULONG *value)
{
    KEY_VALUE_PARTIAL_INFORMATION info;
    ULONG length;
    NTSTATUS status;

    *value = 0;
    status = ZwQueryValueKey(key, name, KeyValuePartialInformation, &info,
                            sizeof(info), &length);
    if (!NT_SUCCESS(status))
        return status;
    if (info.Type != REG_DWORD || info.DataLength != sizeof(*value))
        return STATUS_OBJECT_TYPE_MISMATCH;
    RtlCopyMemory(value, info.Data, sizeof(*value));
    return status;
}

static NTSTATUS GetFullValue(HANDLE key, PUNICODE_STRING name, ULONG type,
                             PKEY_VALUE_FULL_INFORMATION *result)
{
    ULONG size = ((ULONG)name->Length + 27) & ~3UL;
    ULONG length;
    PKEY_VALUE_FULL_INFORMATION info;
    NTSTATUS status;

    *result = NULL;
    info = ExAllocatePoolWithTag(NonPagedPool, size, 'bRpP');
    if (info == NULL)
        return STATUS_INSUFFICIENT_RESOURCES;
    status = ZwQueryValueKey(key, name, KeyValueFullInformation, info, size, &length);
    if (status == STATUS_BUFFER_OVERFLOW || status == STATUS_BUFFER_TOO_SMALL) {
        ExFreePoolWithTag(info, 0);
        size = length;
        info = ExAllocatePoolWithTag(NonPagedPool, size, 'bRpP');
        if (info == NULL)
            return STATUS_INSUFFICIENT_RESOURCES;
        status = ZwQueryValueKey(key, name, KeyValueFullInformation, info, size, &length);
    }
    if (NT_SUCCESS(status) && type != 0 && info->Type != type)
        status = STATUS_OBJECT_TYPE_MISMATCH;
    if (!NT_SUCCESS(status)) {
        ExFreePoolWithTag(info, 0);
        return status;
    }
    *result = info;
    return STATUS_SUCCESS;
}

static NTSTATUS ReadSettings(HANDLE properties, CREATION_SETTINGS *settings)
{
    UNICODE_STRING securityName = WK_SEC_STRING(L"Security");
    UNICODE_STRING typeName = WK_SEC_STRING(L"DeviceType");
    UNICODE_STRING characteristicsName = WK_SEC_STRING(L"DeviceCharacteristics");
    UNICODE_STRING exclusiveName = WK_SEC_STRING(L"Exclusive");
    PKEY_VALUE_FULL_INFORMATION value;
    PSECURITY_DESCRIPTOR captured = NULL;
    BOOLEAN defaulted;
    SECURITY_INFORMATION info;
    NTSTATUS status;

    RtlZeroMemory(settings, sizeof(*settings));
    status = GetFullValue(properties, &securityName, REG_BINARY, &value);
    if (NT_SUCCESS(status)) {
        status = CaptureDescriptor((PUCHAR)value + value->DataOffset,
                                   value->DataLength, &captured);
        ExFreePoolWithTag(value, 0);
    } else if (status == STATUS_OBJECT_NAME_NOT_FOUND) {
        status = STATUS_SUCCESS;
    }
    if (!NT_SUCCESS(status))
        goto error;
    if (captured != NULL) {
        status = SecInfo(captured, &defaulted, &info);
        if (!NT_SUCCESS(status)) {
            /* not reproduced: freed here, the library leaks the capture. */
            ExFreePoolWithTag(captured, 0);
            goto error;
        }
#ifndef WK_DEVICESEC_KMDF
        /* The native diagnostic device requires a class DACL or the
         * caller's default. KMDF retains its documented class overrides. */
        {
            const WK_SEC_ABSOLUTE *sd = captured;
            if (!(info & DACL_SECURITY_INFORMATION) ||
                (sd->Control & SE_SELF_RELATIVE ?
                 ((const WK_SEC_RELATIVE *)sd)->Dacl == 0 : sd->Dacl == NULL))
                defaulted = TRUE;
        }
#endif
        if (defaulted || !info) {
            ExFreePoolWithTag(captured, 0);
        } else {
            settings->Flags |= SETTINGS_SD;
            settings->Sd = captured;
        }
    }

    status = GetDword(properties, &typeName, &settings->DeviceType);
    if (NT_SUCCESS(status))
        settings->Flags |= SETTINGS_TYPE;
    else if (status != STATUS_OBJECT_NAME_NOT_FOUND)
        goto error;
    status = GetDword(properties, &characteristicsName, &settings->Characteristics);
    if (NT_SUCCESS(status))
        settings->Flags |= SETTINGS_CHARACTERISTICS;
    else if (status != STATUS_OBJECT_NAME_NOT_FOUND)
        goto error;
    status = GetDword(properties, &exclusiveName, &settings->Exclusive);
    if (NT_SUCCESS(status))
        settings->Flags |= SETTINGS_EXCLUSIVE;
    else if (status != STATUS_OBJECT_NAME_NOT_FOUND)
        goto error;
    return status == STATUS_OBJECT_NAME_NOT_FOUND ? STATUS_SUCCESS : status;

error:
    if (settings->Sd != NULL)
        ExFreePoolWithTag(settings->Sd, 0);
    RtlZeroMemory(settings, sizeof(*settings));
    return status;
}

static NTSTATUS ReadCreateClass(LPCGUID guid, PDRIVER_OBJECT driver,
                                CREATION_SETTINGS *settings)
{
    UNICODE_STRING propertiesName = WK_SEC_STRING(L"Properties");
    UNICODE_STRING className = WK_SEC_STRING(L"Class");
    UNICODE_STRING displayName = WK_SEC_STRING(L"NoDisplayClass");
    UNICODE_STRING useName = WK_SEC_STRING(L"NoUseClass");
    WCHAR one[] = L"1";
    UNICODE_STRING oneString = WK_SEC_STRING(one);
    OBJECT_ATTRIBUTES attributes;
    ULONG disposition;
    HANDLE key, properties;
    NTSTATUS status;

    RtlZeroMemory(settings, sizeof(*settings));
    status = OpenClassKey(guid, KEY_ALL_ACCESS, TRUE, &disposition, &key);
    if (!NT_SUCCESS(status))
        return status;
    if (disposition == REG_OPENED_EXISTING_KEY) {
        InitializeObjectAttributes(&attributes, &propertiesName, KEY_ATTRIBUTES, key, NULL);
        status = ZwOpenKey(&properties, KEY_READ, &attributes);
        ZwClose(key);
        if (status == STATUS_OBJECT_NAME_NOT_FOUND)
            return STATUS_SUCCESS;
        if (NT_SUCCESS(status)) {
            status = ReadSettings(properties, settings);
            ZwClose(properties);
        }
        return status;
    }

    status = SetString(key, &className, &driver->DriverExtension->ServiceKeyName);
    if (NT_SUCCESS(status))
        status = SetString(key, &displayName, &oneString);
    if (NT_SUCCESS(status))
        status = SetString(key, &useName, &oneString);
    ZwClose(key);
    return status;
}

/* D:PAI(A;OICI;GA;;;SY), as used by the library for the Properties key. */
static struct {
    WK_SEC_RELATIVE Sd;
    ACL Acl;
    WK_SEC_ACE_HEADER Ace;
    ACCESS_MASK Mask;
    SINGLE_RID_SID Sid;
} SysAllInherited = {
    { 1, 0, SE_SELF_RELATIVE | SE_DACL_PROTECTED | SE_DACL_AUTO_INHERITED | SE_DACL_PRESENT,
      0, 0, 0, 20 },
    { 2, 0, 28, 1, 0 },
    { ACCESS_ALLOWED_ACE_TYPE, OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE, 20 },
    GENERIC_ALL,
    { 1, 1, {{0, 0, 0, 0, 0, 5}}, WK_SEC_SYSTEM_RID }
};
C_ASSERT(sizeof(SysAllInherited) == 48);

static NTSTATUS PersistDefault(LPCGUID guid, PSECURITY_DESCRIPTOR descriptor)
{
    static enum { Untested, Usable, Unusable } probe;
    UNICODE_STRING propertiesName = WK_SEC_STRING(L"Properties");
    UNICODE_STRING securityName = WK_SEC_STRING(L"Security");
    const WK_SEC_RELATIVE *sd = descriptor;
    const ACL *acl = (const ACL *)((const UCHAR *)sd + sd->Dacl);
    OBJECT_ATTRIBUTES attributes;
    HANDLE key, properties;
    NTSTATUS status;

    status = OpenClassKey(guid, KEY_ALL_ACCESS, FALSE, NULL, &key);
    if (!NT_SUCCESS(status))
        return status;
    if (probe == Untested) {
        PSECURITY_DESCRIPTOR captured;

        status = CaptureDescriptor(&SysAllInherited, sizeof(SysAllInherited), &captured);
        if (NT_SUCCESS(status)) {
            probe = Usable;
            ExFreePoolWithTag(captured, 0);
        } else {
            probe = Unusable;
        }
    }
    InitializeObjectAttributes(&attributes, &propertiesName, KEY_ATTRIBUTES, key,
                               probe == Usable ? &SysAllInherited : NULL);
    status = ZwCreateKey(&properties, KEY_ALL_ACCESS, &attributes, 0, NULL, 0, NULL);
    ZwClose(key);
    if (!NT_SUCCESS(status))
        return status;
    status = ZwSetValueKey(properties, &securityName, 0, REG_BINARY, descriptor,
                           sizeof(*sd) + acl->AclSize);
    ZwClose(properties);
    return status;
}

static NTSTATUS NTAPI CreateDeviceFallback(PDRIVER_OBJECT driver, ULONG size,
                                          PUNICODE_STRING name, ULONG type,
                                          ULONG characteristics, BOOLEAN exclusive,
                                          PCUNICODE_STRING sddl, LPCGUID classGuid,
                                          PDEVICE_OBJECT *device)
{
    CREATION_SETTINGS settings;
    PDEVICE_OBJECT created;
    NTSTATUS status;

    *device = NULL;
    if (name == NULL && !(characteristics & FILE_AUTOGENERATED_DEVICE_NAME))
        return STATUS_INVALID_PARAMETER;

    RtlZeroMemory(&settings, sizeof(settings));
    if (classGuid != NULL) {
        status = ReadCreateClass(classGuid, driver, &settings);
        if (!NT_SUCCESS(status))
            return status;
    }
    if (!(settings.Flags & SETTINGS_SD)) {
        status = SddlToSd(sddl, &settings.Sd);
        if (!NT_SUCCESS(status))
            goto exit;
        /* The library drops all registry overrides when it uses the default. */
        settings.Flags = SETTINGS_SD;
        if (classGuid != NULL) {
            status = PersistDefault(classGuid, settings.Sd);
            if (!NT_SUCCESS(status))
                goto exit;
        }
    }
    if (settings.Flags & SETTINGS_TYPE)
        type = settings.DeviceType;
    if (settings.Flags & SETTINGS_CHARACTERISTICS)
        characteristics = settings.Characteristics;
    if (settings.Flags & SETTINGS_EXCLUSIVE)
        exclusive = (BOOLEAN)(UCHAR)settings.Exclusive;
    status = IoCreateDevice(driver, size, name, type, characteristics, exclusive, &created);
    if (!NT_SUCCESS(status))
        goto exit;
    /* Keep DO_DEVICE_INITIALIZING set through security setup. The
     * caller publishes the link and finishes initialization afterwards
     * (WDK 7.1 DEVICE_OBJECT and IoCreateDevice). */
    status = ApplySecurity(created, &settings);
    if (!NT_SUCCESS(status))
        IoDeleteDevice(created);
    else
        *device = created;

exit:
    if (settings.Flags & SETTINGS_SD)
        ExFreePoolWithTag(settings.Sd, 0);
    return status;
}

NTSTATUS NTAPI WdmlibIoCreateDeviceSecure(PDRIVER_OBJECT driver, ULONG size,
                                        PUNICODE_STRING name, ULONG type,
                                        ULONG characteristics, BOOLEAN exclusive,
                                        PCUNICODE_STRING sddl, LPCGUID classGuid,
                                        PDEVICE_OBJECT *device)
{
    static RDC_IO_CREATE_DEVICE_SECURE createSecure;
    RDC_IO_CREATE_DEVICE_SECURE create = createSecure;

    if (KeGetCurrentIrql() != PASSIVE_LEVEL) {
        *device = NULL;
        return STATUS_INVALID_DEVICE_STATE;
    }
    if (create == NULL) {
        UNICODE_STRING name = WK_SEC_STRING(L"IoCreateDeviceSecure");

        create = (RDC_IO_CREATE_DEVICE_SECURE)MmGetSystemRoutineAddress(&name);
        if (create == NULL)
            create = CreateDeviceFallback;
        createSecure = create;
    }
    return create(driver, size, name, type, characteristics, exclusive,
                  sddl, classGuid, device);
}
