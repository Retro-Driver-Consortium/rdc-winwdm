/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
/* Bound registry names for hosted images only (record 0040, 4.6).
 * Calls made directly by the system and other drivers are not observed. */
#include "host.h"
#include "htree.h"
#include "haffinity.h"
NTKERNELAPI NTSTATUS NTAPI ObReferenceObjectByHandle(HANDLE handle, ACCESS_MASK access, POBJECT_TYPE type,
    KPROCESSOR_MODE mode, PVOID *object, POBJECT_HANDLE_INFORMATION information);
static KSPIN_LOCK regSpin;
static PVOID regAlloc(SIZE_T bytes) { return WhAlloc(NonPagedPool, bytes); }
static VOID regFree(PVOID block) { WhFree(block); }
static ULONG regLock(VOID) { KIRQL old; KeAcquireSpinLock(&regSpin, &old); return old; }
static VOID regUnlock(ULONG token) { KeReleaseSpinLock(&regSpin, (KIRQL)token); }
static VOID regPause(VOID)
{
    KEVENT event;
    LARGE_INTEGER delay;
    delay.QuadPart = -10000;
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, &delay);
}
#include "../kernel/wdmregcb.h"

static PVOID regSystemName(PCSTR name)
{
    WH_MODULE *kernel = WhFindModule("ntoskrnl.exe");
    return kernel ? WhModuleExport(kernel, name, 0, FALSE) : NULL;
}
static PVOID regObject(HANDLE handle)
{
    PVOID object;
    ULONG needed = 0;
    NTSTATUS status;
    /* Older kernels do not export CmKeyObjectType. Pin the object and
     * let the registry's own query validate this handle instead of
     * reading an object header. Callers must serialize handle closes. */
    status = ObReferenceObjectByHandle(handle, 0, NULL, KernelMode, &object, NULL);
    if (!NT_SUCCESS(status)) return NULL;
    status = ZwQueryKey(handle, KeyBasicInformation, NULL, 0, &needed);
    if (status != STATUS_SUCCESS && status != STATUS_BUFFER_TOO_SMALL && status != STATUS_BUFFER_OVERFLOW &&
        status != (NTSTATUS)0xc000017cL) { /* STATUS_KEY_DELETED */
        ObDereferenceObject(object);
        return NULL;
    }
    return object;
}
static VOID regRelease(PVOID object) { ObDereferenceObject(object); }
static NTSTATUS regName(POBJECT_ATTRIBUTES attributes, PUNICODE_STRING name)
{
    typedef NTSTATUS (NTAPI *QUERY_NAME)(PVOID, PVOID, ULONG, PULONG);
    QUERY_NAME query = (QUERY_NAME)regSystemName("ObQueryNameString");
    PVOID parent = NULL, information = NULL;
    PUNICODE_STRING prefix = NULL;
    ULONG bytes = 0, chars = 0, tail;
    NTSTATUS status = STATUS_SUCCESS;
    if (!attributes->ObjectName || !attributes->ObjectName->Buffer) return STATUS_OBJECT_NAME_INVALID;
    tail = attributes->ObjectName->Length / sizeof(WCHAR);
    if (attributes->RootDirectory) {
        parent = regObject(attributes->RootDirectory);
        if (!parent) return STATUS_INVALID_HANDLE;
        /* The parent's name where the kernel gives it; else the relative
         * name alone, the operation itself not refused for want of it. */
        if (query) {
            status = query(parent, NULL, 0, &bytes);
            if (bytes) information = regAlloc(bytes);
            if (information) status = query(parent, information, bytes, &bytes);
        }
        regRelease(parent);
        if (information && NT_SUCCESS(status)) {
            prefix = information;
            chars = prefix->Length / sizeof(WCHAR);
        }
    }
    if (chars + tail + 2 > 0x7fff) { regFree(information); return STATUS_NAME_TOO_LONG; }
    name->Buffer = regAlloc((chars + tail + 2) * sizeof(WCHAR));
    if (!name->Buffer) { regFree(information); return STATUS_INSUFFICIENT_RESOURCES; }
    status = WkRegNameJoin(prefix, attributes->ObjectName, name->Buffer,
        (chars + tail + 2) * sizeof(WCHAR), name);
    if (!NT_SUCCESS(status)) { regFree(name->Buffer); name->Buffer = NULL; }
    regFree(information);
    return status;
}
NTSYSAPI NTSTATUS NTAPI ZwDeleteKey(HANDLE handle);
#define rawZwDeleteKey ZwDeleteKey
NTSYSAPI NTSTATUS NTAPI ZwSetValueKey(HANDLE handle, PUNICODE_STRING name, ULONG title, ULONG type, PVOID data, ULONG bytes);
#define rawZwSetValueKey ZwSetValueKey
NTSYSAPI NTSTATUS NTAPI ZwDeleteValueKey(HANDLE handle, PUNICODE_STRING name);
#define rawZwDeleteValueKey ZwDeleteValueKey
NTSYSAPI NTSTATUS NTAPI ZwEnumerateKey(HANDLE handle, ULONG index, KEY_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG result);
#define rawZwEnumerateKey ZwEnumerateKey
NTSYSAPI NTSTATUS NTAPI ZwEnumerateValueKey(HANDLE handle, ULONG index, KEY_VALUE_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG result);
#define rawZwEnumerateValueKey ZwEnumerateValueKey
NTSYSAPI NTSTATUS NTAPI ZwQueryKey(HANDLE handle, KEY_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG result);
#define rawZwQueryKey ZwQueryKey
NTSYSAPI NTSTATUS NTAPI ZwQueryValueKey(HANDLE handle, PUNICODE_STRING name, KEY_VALUE_INFORMATION_CLASS kind, PVOID buffer, ULONG length, PULONG result);
#define rawZwQueryValueKey ZwQueryValueKey
/* The kernel's ZwCreateKey and ZwOpenKey take the caller's
 * OBJECT_ATTRIBUTES. OBJ_KERNEL_HANDLE (0x200) has no meaning before
 * Windows 2000: the host clears it on a copy before the kernel sees it, as
 * for PsCreateSystemThread (design record 0045, section 3.6). */
/* The forwarding's context: the arguments besides the attributes. */
typedef struct {
    PHANDLE Result;
    ACCESS_MASK Access;
} WH_OPEN_KEY_CTX;
static long openKeyCall(void *context, void *attributes)
{
    WH_OPEN_KEY_CTX *ctx = (WH_OPEN_KEY_CTX *)context;
    return ZwOpenKey(ctx->Result, ctx->Access, (POBJECT_ATTRIBUTES)attributes);
}
static NTSTATUS NTAPI hostZwOpenKey(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes)
{
    WH_OPEN_KEY_CTX ctx;
    ctx.Result = result;
    ctx.Access = access;
    return (NTSTATUS)WhAttributesForward(openKeyCall, &ctx,
        (const WH_OBJECT_ATTRIBUTES *)attributes, WhNtVersion);
}
typedef struct {
    PHANDLE Result;
    ACCESS_MASK Access;
    ULONG Title;
    PUNICODE_STRING ClassName;
    ULONG Options;
    PULONG Disposition;
} WH_CREATE_KEY_CTX;
static long createKeyCall(void *context, void *attributes)
{
    WH_CREATE_KEY_CTX *ctx = (WH_CREATE_KEY_CTX *)context;
    return ZwCreateKey(ctx->Result, ctx->Access, (POBJECT_ATTRIBUTES)attributes,
        ctx->Title, ctx->ClassName, ctx->Options, ctx->Disposition);
}
static NTSTATUS NTAPI hostZwCreateKey(PHANDLE result, ACCESS_MASK access, POBJECT_ATTRIBUTES attributes,
                                      ULONG title, PUNICODE_STRING className, ULONG options, PULONG disposition)
{
    WH_CREATE_KEY_CTX ctx;
    ctx.Result = result;
    ctx.Access = access;
    ctx.Title = title;
    ctx.ClassName = className;
    ctx.Options = options;
    ctx.Disposition = disposition;
    return (NTSTATUS)WhAttributesForward(createKeyCall, &ctx,
        (const WH_OBJECT_ATTRIBUTES *)attributes, WhNtVersion);
}
#define rawZwOpenKey hostZwOpenKey
#define rawZwCreateKey hostZwCreateKey
#include "../kernel/wdmregwrap.h"
static NTSTATUS NTAPI regZwClose(HANDLE handle)
{
    PVOID object = regWatched() ? regObject(handle) : NULL;
    if (object) {
        WK_REG_OBJECT information = { object };
        regNotify(14, &information);
        regRelease(object);
    }
    return ZwClose(handle);
}
static VOID regClose(HANDLE handle) { regZwClose(handle); }
#include "../kernel/wdmregroot.h"
/* RTL_REGISTRY_USER's root: the current user's hive, .Default only for the
 * system process. A logged-on user's SID is read from the process's token
 * the way the native Rtl names read it; on a kernel that does not give the
 * SID, .Default is used with the log's line (the names stay partial under
 * the option, record 0040, 4.6). The token path is the pure routine in
 * wdmregroot.h; the hooks below bind the system names. */
/* ntifs.h's declarations, which the DDK's ntddk.h does not carry:
 * TOKEN_USER is one SID_AND_ATTRIBUTES, TokenUser is 1 of
 * TOKEN_INFORMATION_CLASS. The token PsReferencePrimaryToken gave is
 * released with ObDereferenceObject: NT 3.1 to 4.0 do not export
 * PsDereferencePrimaryToken (a macro over ObDereferenceObject there). */
typedef struct { PVOID Sid; ULONG Attributes; } WH_TOKEN_USER;
typedef PACCESS_TOKEN (NTAPI *REF_PRIMARY)(PEPROCESS);
typedef NTSTATUS (NTAPI *QUERY_TOKEN)(PACCESS_TOKEN, ULONG, PVOID *);
typedef NTSTATUS (NTAPI *SID_TEXT)(PUNICODE_STRING, PVOID, BOOLEAN);
typedef VOID (NTAPI *FREE_TEXT)(PUNICODE_STRING);
static BOOLEAN regIsSystem(VOID) { return IoGetCurrentProcess() == PsInitialSystemProcess; }
static PVOID regReferenceToken(VOID)
{
    REF_PRIMARY reference = (REF_PRIMARY)WhSystemRoutine("PsReferencePrimaryToken");
    return reference ? reference(IoGetCurrentProcess()) : NULL;
}
static NTSTATUS regQueryToken(PVOID token, PVOID *user)
{
    QUERY_TOKEN query = (QUERY_TOKEN)WhSystemRoutine("SeQueryInformationToken");
    return query ? query(token, 1, user) : STATUS_PROCEDURE_NOT_FOUND;
}
static NTSTATUS regConvertSid(PUNICODE_STRING text, PVOID sid)
{
    SID_TEXT convert = (SID_TEXT)WhSystemRoutine("RtlConvertSidToUnicodeString");
    return convert ? convert(text, sid, TRUE) : STATUS_PROCEDURE_NOT_FOUND;
}
static PVOID regUserSid(PVOID user) { return ((WH_TOKEN_USER *)user)->Sid; }
static VOID regFreeUser(PVOID user) { ExFreePool(user); }
static VOID regReleaseToken(PVOID token) { ObDereferenceObject(token); }
static VOID regFreeText(PUNICODE_STRING text)
{
    FREE_TEXT freeText = (FREE_TEXT)WhSystemRoutine("RtlFreeUnicodeString");
    if (freeText) freeText(text);
}
static VOID regLog(const char *text) { WhLog(text); }
static NTSTATUS regUserRoot(PSTR buffer, ULONG chars)
{
    WK_USER_ROOT_OPS ops;
    ops.IsSystem = regIsSystem;
    ops.Reference = regReferenceToken;
    ops.Query = NULL;
    ops.Convert = NULL;
    if (WhSystemRoutine("SeQueryInformationToken")) ops.Query = regQueryToken;
    if (WhSystemRoutine("RtlConvertSidToUnicodeString")) ops.Convert = regConvertSid;
    ops.UserSid = regUserSid;
    ops.FreeUser = regFreeUser;
    ops.Release = regReleaseToken;
    ops.FreeText = regFreeText;
    ops.Log = regLog;
    return regUserRootResolve(&ops, buffer, chars);
}
#include "../kernel/wdmregrtl.h"
#include "hregnt.h"

/* With no routine registered the system's own Rtl names serve, with every
 * table rule; hregnt.h's walk serves only while one is registered, so that
 * its Zw calls are seen (design record 0066). The other four names use the
 * shared walk's helpers. */
typedef NTSTATUS (NTAPI *RTL_QUERY)(ULONG, PCWSTR, PRTL_QUERY_REGISTRY_TABLE, PVOID, PVOID);
typedef NTSTATUS (NTAPI *RTL_WRITE)(ULONG, PCWSTR, PCWSTR, ULONG, PVOID, ULONG);
typedef NTSTATUS (NTAPI *RTL_DELETE)(ULONG, PCWSTR, PCWSTR);
typedef NTSTATUS (NTAPI *RTL_KEY)(ULONG, PWSTR);
static PVOID regSystemRtl(PCSTR name) { return regWatched() ? NULL : regSystemName(name); }
static NTSTATUS NTAPI hostRtlQueryRegistryValues(ULONG relative, PCWSTR path,
    PRTL_QUERY_REGISTRY_TABLE table, PVOID context, PVOID environment)
{
    RTL_QUERY system = (RTL_QUERY)regSystemRtl("RtlQueryRegistryValues");
    return system ? system(relative, path, table, context, environment)
                  : ntRtlQueryRegistryValues(relative, path, table, context, environment);
}
static NTSTATUS NTAPI hostRtlWriteRegistryValue(ULONG relative, PCWSTR path, PCWSTR value,
    ULONG type, PVOID data, ULONG bytes)
{
    RTL_WRITE system = (RTL_WRITE)regSystemRtl("RtlWriteRegistryValue");
    return system ? system(relative, path, value, type, data, bytes)
                  : wvRtlWriteRegistryValue(relative, path, value, type, data, bytes);
}
static NTSTATUS NTAPI hostRtlDeleteRegistryValue(ULONG relative, PCWSTR path, PCWSTR value)
{
    RTL_DELETE system = (RTL_DELETE)regSystemRtl("RtlDeleteRegistryValue");
    return system ? system(relative, path, value) : wvRtlDeleteRegistryValue(relative, path, value);
}
static NTSTATUS NTAPI hostRtlCheckRegistryKey(ULONG relative, PWSTR path)
{
    RTL_KEY system = (RTL_KEY)regSystemRtl("RtlCheckRegistryKey");
    return system ? system(relative, path) : wvRtlCheckRegistryKey(relative, path);
}
static NTSTATUS NTAPI hostRtlCreateRegistryKey(ULONG relative, PWSTR path)
{
    RTL_KEY system = (RTL_KEY)regSystemRtl("RtlCreateRegistryKey");
    return system ? system(relative, path) : wvRtlCreateRegistryKey(relative, path);
}

const WH_EXPORT WhRegistryOverride[] = {
    { "CmRegisterCallback", (PVOID)regRegister },
    { "CmUnRegisterCallback", (PVOID)regUnregister },
    { "ZwClose", (PVOID)regZwClose },
    { "ZwDeleteKey", (PVOID)regZwDeleteKey },
    { "ZwSetValueKey", (PVOID)regZwSetValueKey },
    { "ZwDeleteValueKey", (PVOID)regZwDeleteValueKey },
    { "ZwEnumerateKey", (PVOID)regZwEnumerateKey },
    { "ZwEnumerateValueKey", (PVOID)regZwEnumerateValueKey },
    { "ZwQueryKey", (PVOID)regZwQueryKey },
    { "ZwQueryValueKey", (PVOID)regZwQueryValueKey },
    { "ZwOpenKey", (PVOID)regZwOpenKey },
    { "ZwCreateKey", (PVOID)regZwCreateKey },
    { "RtlWriteRegistryValue", (PVOID)hostRtlWriteRegistryValue },
    { "RtlDeleteRegistryValue", (PVOID)hostRtlDeleteRegistryValue },
    { "RtlCheckRegistryKey", (PVOID)hostRtlCheckRegistryKey },
    { "RtlCreateRegistryKey", (PVOID)hostRtlCreateRegistryKey },
    { "RtlQueryRegistryValues", (PVOID)hostRtlQueryRegistryValues },
    { NULL, NULL }
};
