/* WDFLDR.SYS, the own KMDF loader (design record 0101, sections 3, 7 and 9):
 * the client and framework exports, the mapped-image initializer, the
 * library and class lists, and the registry reads of the kit's own key.
 *
 * PROJECT:     ReactOS WdfLdr driver
 * LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
 * PURPOSE:     WdfLdr driver
 * COPYRIGHT:   Copyright 2019 Max Korostil <mrmks04@yandex.ru>
 *              Copyright 2021 Victor Perevertkin <victor.perevertkin@reactos.org>
 *              Copyright 2024 Justin Miller <justin.miller@reactos.org>
 *
 * Adapted from ReactOS 0.4.16's sdk/lib/drivers/wdf/wdfldr (wdfldr.c,
 * library.c, class.c, registry.c, common.c) for MSVC 6.0 (C89) and every
 * system rdc-winwdm supports. The differences from ReactOS's (record 0101,
 * section 7, item 1):
 *  - the library receives the CLIENT_INFO {Size, RegistryPath} of the
 *    framework release the own library is built from (d9c6040) through
 *    *Context (ReactOS passes NULL), as its LibraryRegisterClient reads it and
 *    opens the client's Parameters\Wdf key by it;
 *  - the library is found under the kit's own key (wkwdfldr.h), never under
 *    Microsoft's Control\Wdf key, and is the kit's own service WkWdf01000,
 *    never Microsoft's Wdf01000;
 *  - an image is loaded through the route's host table when the route has
 *    given one (WdfLdrQueryInterface, wkwdfldr.h), else by ZwLoadDriver.
 *    Step 6 owes routing the kit's service and calling DllInitialize on NT
 *    hosts; no ZwUnloadDriver is imported;
 *  - a client above the library's minor is refused with
 *    STATUS_OBJECT_TYPE_MISMATCH and a log line naming it (wdfbind.h);
 *  - a mutex guards the records, and a per-service notification event
 *    coordinates first binds. ZwLoadDriver can run DriverEntry on a system
 *    worker (ReactOS 0.4.16, ntoskrnl/io/iomgr/driver.c, lines 2109-2143);
 *    the registering thread can acquire the mutex during the load;
 *  - no AuxKlib, no ntstrsafe, no ExAllocatePoolZero: only names every
 *    supported system exports.
 * Changes: Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001
 * and yeokm1. SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wdfldr.h"

#ifndef WDFLDR_TEST
NTSYSAPI NTSTATUS NTAPI ZwLoadDriver(IN PUNICODE_STRING DriverServiceName);
/* The original stdcall export is available on early NT and the VMM.
 * The WDK uses the native amd64 object manager entry point. */
#if defined(_X86_)
#undef ObDereferenceObject
NTKERNELAPI LONG NTAPI ObDereferenceObject(PVOID Object);
#endif
#endif

/* The x86 layouts the clients and the library were built with. */
#if !defined(WDFLDR_TEST) && defined(_X86_)
typedef char wk_size_bind[(sizeof(WDF_BIND_INFO) == 32) ? 1 : -1];
typedef char wk_size_client[(sizeof(CLIENT_INFO) == 8) ? 1 : -1];
typedef char wk_size_library[(sizeof(WDF_LIBRARY_INFO) == 32) ? 1 : -1];
typedef char wk_size_class_bind[(sizeof(WDF_CLASS_BIND_INFO) == 44) ? 1 : -1];
typedef char wk_size_class_library[(sizeof(WDF_CLASS_LIBRARY_INFO) == 32) ? 1 : -1];
#endif

/* Mutex ownership after an unlocked call is carried as a BOOLEAN "held",
 * never folded into an NTSTATUS: a route, a kernel or a provider may return
 * any status, a private-looking one included. */

#define DIAG_ON      0x00000001UL
#define DIAG_VERBOSE 0x00000002UL

static KMUTEX gLock;
static LIST_ENTRY gDropped;
static LIST_ENTRY gLibraries;
static LIST_ENTRY gClients;
static ULONG gDiag;
static BOOLEAN gReady;
static BOOLEAN gHaveHost;
static WK_WDFLDR_HOST gHost;

/* The log: refusals always, the rest when the Diagnostics key says so. */
#define WKL_ERR(args)  DbgPrint args
#define WKL_DIAG(args) do { if (gDiag & DIAG_ON) DbgPrint args; } while (0)
#define WKL_VERB(args) do { if (gDiag & DIAG_VERBOSE) DbgPrint args; } while (0)

static const GUID GuidStandard =
    { 0x49215dff, 0xf5ac, 0x4901, { 0x85, 0x88, 0xab, 0x3d, 0x54, 0x0f, 0x60, 0x21 } };
static const GUID GuidDiagnostic =
    { 0x55905BA4, 0x1DD2, 0x45D3, { 0xAB, 0xEA, 0xF7, 0xA8, 0x70, 0x11, 0xD6, 0x9F } };
static const GUID GuidClassBind =
    { 0xFA4838CB, 0x1D08, 0x41E1, { 0x8B, 0xA8, 0x71, 0x9C, 0xF8, 0x44, 0xEA, 0x74 } };
static const GUID GuidHostCheck = WK_WDFLDR_HOST_CHECK_GUID_INIT;
static const GUID GuidHost = WK_WDFLDR_HOST_GUID_INIT;

/* ---- small helpers (no run-time library names) ---- */

static ULONG WkWcsLen(const WCHAR *s)
{
    ULONG n = 0;
    while (s[n]) n++;
    return n;
}

static BOOLEAN WkGuidEqual(const GUID *a, const GUID *b)
{
    const UCHAR *x = (const UCHAR *)a;
    const UCHAR *y = (const UCHAR *)b;
    ULONG i;
    for (i = 0; i < sizeof(GUID); i++)
        if (x[i] != y[i]) return FALSE;
    return TRUE;
}

static void WkZero(void *p, ULONG n)
{
    UCHAR *b = (UCHAR *)p;
    while (n--) *b++ = 0;
}

static WCHAR WkFold(WCHAR c)
{
    return (c >= L'a' && c <= L'z') ? (WCHAR)(c - L'a' + L'A') : c;
}

static BOOLEAN WkEqualCi(const UNICODE_STRING *a, const UNICODE_STRING *b)
{
    ULONG i, n = a->Length / sizeof(WCHAR);
    if (n != (ULONG)(b->Length / sizeof(WCHAR))) return FALSE;
    for (i = 0; i < n; i++)
        if (WkFold(a->Buffer[i]) != WkFold(b->Buffer[i])) return FALSE;
    return TRUE;
}

/* The part of a path after its last backslash (the whole of a path with
 * none), with no trailing NUL counted. */
static void WkLeaf(const UNICODE_STRING *path, UNICODE_STRING *leaf)
{
    ULONG n = path->Length / sizeof(WCHAR), i = n;

    while (n && path->Buffer[n - 1] == 0) n--;
    i = n;
    while (i && path->Buffer[i - 1] != L'\\') i--;
    leaf->Buffer = path->Buffer + i;
    leaf->Length = (USHORT)((n - i) * sizeof(WCHAR));
    leaf->MaximumLength = leaf->Length;
}

static void WkNarrow(char *dst, ULONG cap, const UNICODE_STRING *s)
{
    ULONG i, n = s ? s->Length / sizeof(WCHAR) : 0;

    if (cap == 0) return;
    if (n > cap - 1) n = cap - 1;
    for (i = 0; i < n; i++) {
        WCHAR c = s->Buffer[i];
        dst[i] = (c >= 0x20 && c < 0x7f) ? (char)c : '?';
    }
    dst[n] = 0;
}

static void WkLogServiceValue(const UNICODE_STRING *value)
{
    char rejected[WK_VALUE_MAX + 1];

    WkNarrow(rejected, sizeof(rejected), value);
    WKL_ERR(("WdfLdr: rejected Service value '%s'\n", rejected));
}

static void WkSInit(UNICODE_STRING *s, WCHAR *buf, ULONG chars)
{
    s->Buffer = buf;
    s->Length = 0;
    s->MaximumLength = (USHORT)(chars * sizeof(WCHAR));
    if (chars) buf[0] = 0;
}

static BOOLEAN WkSAppendN(UNICODE_STRING *s, const WCHAR *w, ULONG n)
{
    ULONG have = s->Length / sizeof(WCHAR), cap = s->MaximumLength / sizeof(WCHAR), i;

    if (have + n + 1 > cap) return FALSE;
    for (i = 0; i < n; i++) s->Buffer[have + i] = w[i];
    s->Buffer[have + n] = 0;
    s->Length = (USHORT)((have + n) * sizeof(WCHAR));
    return TRUE;
}

static BOOLEAN WkSAppendW(UNICODE_STRING *s, const WCHAR *w)
{
    return WkSAppendN(s, w, WkWcsLen(w));
}

static BOOLEAN WkSAppendU(UNICODE_STRING *s, const UNICODE_STRING *u)
{
    return WkSAppendN(s, u->Buffer, u->Length / sizeof(WCHAR));
}

/* Decimal, at least minDigits wide. */
static BOOLEAN WkSAppendDec(UNICODE_STRING *s, ULONG v, ULONG minDigits)
{
    WCHAR tmp[12];
    ULONG n = 0, i;

    do { tmp[n++] = (WCHAR)(L'0' + v % 10); v /= 10; } while (v && n < 11);
    while (n < minDigits && n < 11) tmp[n++] = L'0';
    for (i = 0; i < n; i++)
        if (!WkSAppendN(s, &tmp[n - 1 - i], 1)) return FALSE;
    return TRUE;
}

/* A client or component name from its WDF structure: NUL-terminated, short. */
static BOOLEAN WkSAppendName(UNICODE_STRING *s, const WCHAR *name)
{
    ULONG n = 0, i;
    if (name == NULL) return FALSE;
    while (n <= WK_NAME_MAX && name[n]) n++;
    if (n == 0 || n > WK_NAME_MAX) return FALSE;
    for (i = 0; i < n; i++)
        if (name[i] == L'\\' || name[i] == L'/') return FALSE;   /* a name is one key component */
    return WkSAppendN(s, name, n);
}

static PVOID WkThread(void)
{
    return (PVOID)KeGetCurrentThread();
}

static BOOLEAN WkAtPassive(const char *name)
{
    if (KeGetCurrentIrql() == PASSIVE_LEVEL) return TRUE;
    WKL_ERR(("WdfLdr: %s requires PASSIVE_LEVEL, status 0x%x\n",
             name, (unsigned)STATUS_INVALID_DEVICE_STATE));
    return FALSE;
}

static NTSTATUS WkWaitStatus(NTSTATUS status)
{
    if (status == STATUS_SUCCESS || !NT_SUCCESS(status)) return status;
    return STATUS_INVALID_DEVICE_STATE;
}

static NTSTATUS WkLock(void)
{
    NTSTATUS status = KeWaitForSingleObject(&gLock, Executive, KernelMode, FALSE, NULL);

    if (status == STATUS_ABANDONED_WAIT_0) (void)KeReleaseMutex(&gLock, FALSE);
    return WkWaitStatus(status);
}

/* The mutex again after an unlocked call. A refusal is never retried: the
 * VMM refuses a wait from outside its threads while a scheduler pass runs
 * (vxd_sched.c, waitOutsideThread), and the pass cannot end while the
 * caller retries. The caller then holds nothing, touches no record and
 * returns "not held": its reservation (Loading, Registering, Retiring,
 * a counted waiter, a busy client) stays set, so no other thread frees or
 * reuses the record, and an event it owns is set so its waiters are
 * refused instead of waiting. */
static NTSTATUS WkRelock(void)
{
    NTSTATUS status = WkLock();

    if (status != STATUS_SUCCESS)
        WKL_ERR(("WdfLdr: mutex refused after an unlocked call, status 0x%x: operation abandoned, its records kept\n",
                 (unsigned)status));
    return status;
}

/* Release the mutex, then the provider references and memory of the records
 * dropped while it was held: dereferencing a file object can call into the
 * provider, which may call the loader. */
static void WkUnlock(void)
{
    LIST_ENTRY done;

    if (IsListEmpty(&gDropped)) {
        (void)KeReleaseMutex(&gLock, FALSE);
        return;
    }
    done.Flink = gDropped.Flink;
    done.Blink = gDropped.Blink;
    done.Flink->Blink = &done;
    done.Blink->Flink = &done;
    InitializeListHead(&gDropped);
    (void)KeReleaseMutex(&gLock, FALSE);
    while (!IsListEmpty(&done)) {
        PWK_DROPPED dropped = CONTAINING_RECORD(done.Flink, WK_DROPPED, Link);

        RemoveEntryList(&dropped->Link);
        if (dropped->DropFile) ObDereferenceObject(dropped->DropFile);
        ExFreePool(dropped);
    }
}

/* Without gLock: wake the waiters of a record whose operation was abandoned.
 * Its Loading or Retiring flag stays set, so they are refused. */
static BOOLEAN WkAbandon(WK_IMAGE *image)
{
    (void)KeSetEvent(&image->Loaded, 0, FALSE);
    return FALSE;
}

static PVOID WkAlloc(ULONG size)
{
    PVOID p = ExAllocatePoolWithTag(NonPagedPool, size, WDFLDR_TAG);
    if (p) WkZero(p, size);
    return p;
}

/* ---- the registry: the kit's key only ---- */

/* Request private handles. WDMHOST strips OBJ_KERNEL_HANDLE before passing
 * the attributes to a pre-2000 NT kernel (hreg.c, record 0045 section 3.6).
 * The VMM registry shim uses its own handle table (vxd_reg.c).
 *
 * A REG_SZ value into out (a string over a buffer), NUL and all trailing
 * NULs dropped. REG_EXPAND_SZ is a type mismatch: nothing is expanded. */
static NTSTATUS WkQueryString(const UNICODE_STRING *keyPath, const WCHAR *valueName,
                              UNICODE_STRING *out, BOOLEAN *absent)
{
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING name;
    HANDLE key = NULL;
    NTSTATUS status;
    ULONG raw[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + (WK_VALUE_MAX + 1) * sizeof(WCHAR)) / sizeof(ULONG) + 1];
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)raw;
    ULONG len = 0, chars;

    *absent = FALSE;
    InitializeObjectAttributes(&oa, (PUNICODE_STRING)keyPath,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwOpenKey(&key, KEY_QUERY_VALUE, &oa);
    if (!NT_SUCCESS(status)) {
        *absent = (BOOLEAN)(status == STATUS_OBJECT_NAME_NOT_FOUND ||
                            status == STATUS_OBJECT_PATH_NOT_FOUND);
        WKL_VERB(("WdfLdr: key not open, status 0x%x\n", (unsigned)status));
        return status;
    }
    RtlInitUnicodeString(&name, valueName);
    status = ZwQueryValueKey(key, &name, KeyValuePartialInformation, info, sizeof(raw), &len);
    (void)ZwClose(key);
    if (!NT_SUCCESS(status)) {
        *absent = (BOOLEAN)(status == STATUS_OBJECT_NAME_NOT_FOUND);
        WKL_VERB(("WdfLdr: value not read, status 0x%x\n", (unsigned)status));
        return status;
    }
    if (info->Type != REG_SZ ||
        (info->DataLength % sizeof(WCHAR)) != 0 ||
        info->DataLength > sizeof(raw) - (ULONG)(info->Data - (UCHAR *)raw))
        return STATUS_OBJECT_TYPE_MISMATCH;
    chars = info->DataLength / sizeof(WCHAR);
    while (chars && ((WCHAR *)info->Data)[chars - 1] == 0) chars--;
    out->Length = 0;
    if (!WkSAppendN(out, (WCHAR *)info->Data, chars)) {
        UNICODE_STRING rejected;

        rejected.Buffer = (WCHAR *)info->Data;
        rejected.Length = rejected.MaximumLength = (USHORT)info->DataLength;
        WkLogServiceValue(&rejected);
        return STATUS_NAME_TOO_LONG;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS WkQueryUlong(const UNICODE_STRING *keyPath, const UNICODE_STRING *valueName,
                             PULONG value)
{
    OBJECT_ATTRIBUTES oa;
    HANDLE key = NULL;
    NTSTATUS status;
    ULONG raw[(sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG)) / sizeof(ULONG) + 1];
    PKEY_VALUE_PARTIAL_INFORMATION info = (PKEY_VALUE_PARTIAL_INFORMATION)raw;
    ULONG len = 0;

    InitializeObjectAttributes(&oa, (PUNICODE_STRING)keyPath,
                               OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    status = ZwOpenKey(&key, KEY_QUERY_VALUE, &oa);
    if (!NT_SUCCESS(status)) return status;
    status = ZwQueryValueKey(key, (PUNICODE_STRING)valueName, KeyValuePartialInformation,
                             info, sizeof(raw), &len);
    (void)ZwClose(key);
    if (!NT_SUCCESS(status)) return status;
    if (info->Type != REG_DWORD || info->DataLength != sizeof(ULONG))
        return STATUS_OBJECT_TYPE_MISMATCH;
    *value = *(ULONG *)info->Data;
    return STATUS_SUCCESS;
}

/* A service identity is a single key directly under Services. The Wk
 * prefix is reserved for the kit's defaults and private overrides. The
 * alphabet is ASCII letters, digits, underscore, hyphen and period, the one
 * WkEqualCi folds exactly as the registry compares key names. */
static BOOLEAN WkServiceName(const UNICODE_STRING *name)
{
    ULONG i, n = name->Length / sizeof(WCHAR);

    if (n <= 2 || n > WK_VALUE_MAX ||
        WkFold(name->Buffer[0]) != L'W' || WkFold(name->Buffer[1]) != L'K')
        return FALSE;
    for (i = 2; i < n; i++) {
        WCHAR c = WkFold(name->Buffer[i]);
        if (!((c >= L'A' && c <= L'Z') || (c >= L'0' && c <= L'9') ||
              c == L'_' || c == L'-' || c == L'.'))
            return FALSE;
    }
    return TRUE;
}

/* Consume the case-insensitive literal lit at *at; TRUE when it is there. */
static BOOLEAN WkTake(const UNICODE_STRING *s, ULONG *at, const WCHAR *lit)
{
    ULONG n = WkWcsLen(lit), have = s->Length / sizeof(WCHAR), i;

    if (*at + n > have) return FALSE;
    for (i = 0; i < n; i++)
        if (WkFold(s->Buffer[*at + i]) != WkFold(lit[i])) return FALSE;
    *at += n;
    return TRUE;
}

/* A bare name, or the path a service's DriverEntry receives:
 * \Registry\Machine\System\<set>\Services\<name>, where <set> is
 * CurrentControlSet (the name ZwLoadDriver was given, kept by the hosted
 * routes) or ControlSetnnn (the name NT gives a driver it loads, the
 * symbolic link resolved). Nothing else is a service identity. */
static BOOLEAN WkServiceIdentity(const UNICODE_STRING *path, UNICODE_STRING *name)
{
    ULONG at = 0, i;

    if (path == NULL || path->Buffer == NULL || path->Length % sizeof(WCHAR)) return FALSE;
    if (WkTake(path, &at, L"\\Registry\\Machine\\System\\")) {
        if (!WkTake(path, &at, L"CurrentControlSet")) {
            if (!WkTake(path, &at, L"ControlSet")) return FALSE;
            for (i = 0; i < 3; i++, at++)
                if (at >= path->Length / sizeof(WCHAR) ||
                    path->Buffer[at] < L'0' || path->Buffer[at] > L'9')
                    return FALSE;
        }
        if (!WkTake(path, &at, L"\\Services\\")) return FALSE;
    }
    name->Buffer = path->Buffer + at;
    name->Length = (USHORT)(path->Length - at * sizeof(WCHAR));
    name->MaximumLength = name->Length;
    return WkServiceName(name);
}

/* <path> = the kit's service path of a Service value, or the default name. */
static NTSTATUS WkServicePath(UNICODE_STRING *path, const UNICODE_STRING *key,
                              const UNICODE_STRING *defaultName)
{
    WCHAR vbuf[WK_VALUE_MAX + 1];
    UNICODE_STRING value;
    NTSTATUS status;
    BOOLEAN absent;

    WkSInit(&value, vbuf, WK_VALUE_MAX + 1);
    status = WkQueryString(key, L"Service", &value, &absent);
    if (!NT_SUCCESS(status) && !absent) return status;
    WkSInit(path, path->Buffer, path->MaximumLength / sizeof(WCHAR));
    if (!WkSAppendW(path, WK_WDFLDR_SERVICES)) return STATUS_NAME_TOO_LONG;
    if (NT_SUCCESS(status)) {
        if (!WkServiceName(&value)) {
            WkLogServiceValue(&value);
            return STATUS_INVALID_PARAMETER;
        }
        if (!WkSAppendU(path, &value)) return STATUS_NAME_TOO_LONG;
        WKL_VERB(("WdfLdr: service from the kit's key\n"));
        return STATUS_SUCCESS;
    }
    if (!WkServiceName(defaultName)) return STATUS_INVALID_PARAMETER;
    if (!WkSAppendU(path, defaultName)) return STATUS_NAME_TOO_LONG;
    WKL_VERB(("WdfLdr: default service name\n"));
    return STATUS_SUCCESS;
}

/* The library's service for a client: Kmdf\<Component>\Versions\<major>. */
static NTSTATUS WkLibraryService(PWDF_BIND_INFO bind, UNICODE_STRING *path)
{
    WCHAR kbuf[WK_PATH_MAX], dbuf[32];
    UNICODE_STRING key, def;

    WkSInit(&key, kbuf, WK_PATH_MAX);
    if (!WkSAppendW(&key, WK_WDFLDR_ROOT L"\\Kmdf\\")) return STATUS_NAME_TOO_LONG;
    if (bind->Component == NULL) {
        if (!WkSAppendW(&key, L"KmdfLibrary")) return STATUS_NAME_TOO_LONG;
    } else if (!WkSAppendName(&key, bind->Component)) {
        return STATUS_INVALID_PARAMETER;
    }
    if (!WkSAppendW(&key, L"\\Versions\\") || !WkSAppendDec(&key, bind->Version.Major, 1))
        return STATUS_NAME_TOO_LONG;
    WkSInit(&def, dbuf, 32);
    if (!WkSAppendW(&def, WK_WDFLDR_LIBRARY_PREFIX) || !WkSAppendDec(&def, bind->Version.Major, 2) ||
        !WkSAppendW(&def, WK_WDFLDR_LIBRARY_SUFFIX))
        return STATUS_NAME_TOO_LONG;
    return WkServicePath(path, &key, &def);
}

/* A class library's service: Kmdf\<Class>\Versions\<cmajor>\<bmajor>. */
static NTSTATUS WkClassService(PWDF_CLASS_BIND_INFO cbind, PWDF_BIND_INFO bind, UNICODE_STRING *path)
{
    WCHAR kbuf[WK_PATH_MAX], dbuf[WK_NAME_MAX + 16];
    UNICODE_STRING key, def;

    WkSInit(&key, kbuf, WK_PATH_MAX);
    if (!WkSAppendW(&key, WK_WDFLDR_ROOT L"\\Kmdf\\") || !WkSAppendName(&key, cbind->ClassName))
        return STATUS_INVALID_PARAMETER;
    if (!WkSAppendW(&key, L"\\Versions\\") || !WkSAppendDec(&key, cbind->Version.Major, 1) ||
        !WkSAppendW(&key, L"\\") || !WkSAppendDec(&key, bind->Version.Major, 1))
        return STATUS_NAME_TOO_LONG;
    WkSInit(&def, dbuf, WK_NAME_MAX + 16);
    if (!WkSAppendW(&def, WK_WDFLDR_CLASS_PREFIX) || !WkSAppendName(&def, cbind->ClassName) ||
        !WkSAppendDec(&def, cbind->Version.Major, 2) || !WkSAppendDec(&def, bind->Version.Major, 2))
        return STATUS_NAME_TOO_LONG;
    return WkServicePath(path, &key, &def);
}

NTSTATUS NTAPI WdfLdrDiagnosticsValueByNameAsULONG(PUNICODE_STRING ValueName, PULONG Value)
{
    WCHAR kbuf[WK_PATH_MAX];
    UNICODE_STRING key;
    NTSTATUS status;

    if (!WkAtPassive("diagnostics query")) return STATUS_INVALID_DEVICE_STATE;
    if (ValueName == NULL || Value == NULL) return STATUS_INVALID_PARAMETER;
    *Value = 0;
    WkSInit(&key, kbuf, WK_PATH_MAX);
    if (!WkSAppendW(&key, WK_WDFLDR_ROOT L"\\Kmdf\\Diagnostics")) return STATUS_NAME_TOO_LONG;
    status = WkQueryUlong(&key, ValueName, Value);
    if (!NT_SUCCESS(status)) *Value = 0;
    return status;
}

/* IoGetDeviceObjectPointer returns a referenced file object (WDK WDM
 * documentation, IoGetDeviceObjectPointer). Keep it for the registration.
 * An absent name or unsupported operation selects the residency contract. */
static NTSTATUS WkReferenceProvider(BOOLEAN hosted, PCUNICODE_STRING name,
                                     PFILE_OBJECT *file)
{
    PDEVICE_OBJECT device;
    NTSTATUS status;

    *file = NULL;
    if (hosted || name == NULL || name->Length == 0) return STATUS_SUCCESS;
    if (name->Buffer == NULL || name->Length % sizeof(WCHAR)) return STATUS_INVALID_PARAMETER;
    status = IoGetDeviceObjectPointer((PUNICODE_STRING)name, FILE_READ_ATTRIBUTES, file, &device);
    if (status == STATUS_NOT_IMPLEMENTED || status == STATUS_NOT_SUPPORTED)
        return STATUS_SUCCESS;
    return WkWaitStatus(status);
}

/* Called with gLock held. Only the loading thread publishes the host token.
 * Hosted reserves its provider across the call, even before a token exists.
 * FALSE: gLock is not held and the record is Loading still. */
static BOOLEAN WkLoadImage(WK_IMAGE *image, PUNICODE_STRING service, NTSTATUS *result)
{
    NTSTATUS status;

    image->Hosted = gHaveHost;
    WkUnlock();
    if (image->Hosted)
        status = gHost.LoadImage(service, &image->Handle);
    else
        status = ZwLoadDriver(service);
    if (WkRelock() != STATUS_SUCCESS) return FALSE;
    image->LoadStatus = status;
    if (!NT_SUCCESS(status) && !image->Registering) image->Hosted = FALSE;
    *result = status;
    return TRUE;
}

static BOOLEAN WkUnloadImage(PUNICODE_STRING service, PVOID handle)
{
    WkUnlock();
    gHost.UnloadImage(service, handle);
    return (BOOLEAN)(WkRelock() == STATUS_SUCCESS);
}

static BOOLEAN WkCanUnload(WK_IMAGE *image)
{
    return (BOOLEAN)(image->Hosted && gHost.UnloadImage != NULL);
}

static void WkBeginLoad(WK_IMAGE *image)
{
    KeInitializeEvent(&image->Loaded, NotificationEvent, FALSE);
    image->Owner = WkThread();
    image->Loading = TRUE;
}

static void WkFinishLoad(WK_IMAGE *image, NTSTATUS status)
{
    image->Result = status;
    image->Loading = FALSE;
    image->Owner = NULL;
    (void)KeSetEvent(&image->Loaded, 0, FALSE);
}

/* Teardown outside the mutex. The callbacks run on this thread; a bind of the
 * same service from inside them is refused (WkWaitForLoad), never waited. */
static void WkBeginRetire(WK_IMAGE *image)
{
    image->Retiring = TRUE;
    image->Owner = WkThread();
    KeInitializeEvent(&image->Loaded, NotificationEvent, FALSE);
}

static void WkEndRetire(WK_IMAGE *image)
{
    image->Owner = NULL;
    (void)KeSetEvent(&image->Loaded, 0, FALSE);
}

/* FALSE: gLock is not held and this waiter stays counted. *retry: the
 * record retired while this waiter waited; look the service up again. */
static BOOLEAN WkWaitForLoad(WK_IMAGE *image, NTSTATUS *result, BOOLEAN *retry)
{
    NTSTATUS status;
    BOOLEAN retiring = (BOOLEAN)(image->Retiring && !image->Loading);
    PVOID self = WkThread();

    *retry = FALSE;
    *result = STATUS_INVALID_DEVICE_STATE;
    if (image->Pinned) return TRUE;
    if ((image->Loading || retiring) &&
        (image->Owner == self || (image->Registering && image->Registrar == self))) {
        /* A load, registration or teardown callback binding its own service
         * would wait for an event that is set only after it returns. */
        WKL_ERR(("WdfLdr: a bind re-entered the load or teardown of its own service: refused\n"));
        return TRUE;
    }
    if (image->Loading || retiring) {
        image->Waiters++;
        WkUnlock();
        status = WkWaitStatus(KeWaitForSingleObject(&image->Loaded, Executive, KernelMode, FALSE, NULL));
        if (WkRelock() != STATUS_SUCCESS) return FALSE;
        image->Waiters--;
        if (status != STATUS_SUCCESS) {
            *result = status;
            return TRUE;
        }
    }
    if (image->Pinned) return TRUE;
    if (retiring && image->Unlisted) {
        *retry = TRUE;
        return TRUE;
    }
    if (image->Loading || image->Retiring) return TRUE;
    *result = STATUS_SUCCESS;
    return TRUE;
}

/* ---- lists ---- */

static PWK_LIBRARY WkFindLibrary(const UNICODE_STRING *identity)
{
    UNICODE_STRING have;
    PLIST_ENTRY e;

    for (e = gLibraries.Flink; e != &gLibraries; e = e->Flink) {
        PWK_LIBRARY lib = CONTAINING_RECORD(e, WK_LIBRARY, Link);
        WkLeaf(&lib->Service, &have);
        if (WkEqualCi(identity, &have)) return lib;
    }
    return NULL;
}

static BOOLEAN WkLibraryListed(PWK_LIBRARY lib)
{
    PLIST_ENTRY e;
    for (e = gLibraries.Flink; e != &gLibraries; e = e->Flink)
        if (CONTAINING_RECORD(e, WK_LIBRARY, Link) == lib) return TRUE;
    return FALSE;
}

/* Called with gLock held; the reference and the memory go at WkUnlock. */
static void WkDrop(PWK_DROPPED dropped, WK_IMAGE *image)
{
    if (!image->Unlisted) RemoveEntryList(&dropped->Link);
    dropped->DropFile = image->ProviderFile;
    InsertTailList(&gDropped, &dropped->Link);
}

static PWK_LIBRARY WkNewLibrary(const UNICODE_STRING *service)
{
    PWK_LIBRARY lib = (PWK_LIBRARY)WkAlloc(sizeof(WK_LIBRARY));

    if (lib == NULL) return NULL;
    InitializeListHead(&lib->Classes);
    WkSInit(&lib->Service, lib->ServiceBuf, WK_PATH_MAX);
    if (!WkSAppendU(&lib->Service, service)) {      /* a name that does not fit is never matched again */
        ExFreePool(lib);
        return NULL;
    }
    InsertTailList(&gLibraries, &lib->Link);
    return lib;
}

static void WkDropLibrary(PWK_LIBRARY lib)
{
    WkDrop((PWK_DROPPED)lib, &lib->Image);
}

static PWK_CLASS WkFindClass(PWK_LIBRARY lib, const UNICODE_STRING *identity)
{
    UNICODE_STRING have;
    PLIST_ENTRY e;

    for (e = lib->Classes.Flink; e != &lib->Classes; e = e->Flink) {
        PWK_CLASS cls = CONTAINING_RECORD(e, WK_CLASS, Link);
        WkLeaf(&cls->Service, &have);
        if (WkEqualCi(identity, &have)) return cls;
    }
    return NULL;
}

static PWK_CLASS WkFindClassAnywhere(const UNICODE_STRING *identity, PWK_LIBRARY *where)
{
    PLIST_ENTRY e;

    for (e = gLibraries.Flink; e != &gLibraries; e = e->Flink) {
        PWK_LIBRARY lib = CONTAINING_RECORD(e, WK_LIBRARY, Link);
        PWK_CLASS cls = WkFindClass(lib, identity);
        if (cls) { *where = lib; return cls; }
    }
    return NULL;
}

static PWK_CLASS WkNewClass(PWK_LIBRARY lib, const UNICODE_STRING *service)
{
    PWK_CLASS cls = (PWK_CLASS)WkAlloc(sizeof(WK_CLASS));

    if (cls == NULL) return NULL;
    InitializeListHead(&cls->Clients);
    cls->Library = lib;
    WkSInit(&cls->Service, cls->ServiceBuf, WK_PATH_MAX);
    if (!WkSAppendU(&cls->Service, service)) {
        ExFreePool(cls);
        return NULL;
    }
    InsertTailList(&lib->Classes, &cls->Link);
    return cls;
}

static void WkDropClass(PWK_CLASS cls)
{
    WkDrop((PWK_DROPPED)cls, &cls->Image);
}

/* These callbacks can call into the kernel or the loader. Reserve their
 * records under gLock and hold no loader mutex when invoking them.
 * TRUE with gLock held, FALSE without it. */
static BOOLEAN WkReleaseClass(PWK_CLASS cls)
{
    WK_IMAGE *image = &cls->Image;

    if (cls->ClientCount || image->Loading || image->Waiters || image->Retiring ||
        !WkCanUnload(image))
        return TRUE;
    WkBeginRetire(image);
    if (cls->Info && cls->Info->ClassLibraryDeinitialize) {
        WkUnlock();
        cls->Info->ClassLibraryDeinitialize();
        if (WkRelock() != STATUS_SUCCESS) return WkAbandon(image);
    }
    if (!WkUnloadImage(&cls->Service, image->Handle)) return WkAbandon(image);
    RemoveEntryList(&cls->Link);
    image->Unlisted = TRUE;
    WkEndRetire(image);
    if (!image->Waiters) WkDropClass(cls);
    return TRUE;
}

static BOOLEAN WkReleaseLibrary(PWK_LIBRARY lib)
{
    WK_IMAGE *image = &lib->Image;
    NTSTATUS status = STATUS_SUCCESS;

    if (lib->ClientCount || !IsListEmpty(&lib->Classes) || image->Loading ||
        image->Waiters || image->Retiring || !WkCanUnload(image))
        return TRUE;
    WkBeginRetire(image);
    if (lib->Info && lib->Info->LibraryDecommission) {
        WkUnlock();
        status = lib->Info->LibraryDecommission();
        if (WkRelock() != STATUS_SUCCESS) return WkAbandon(image);
    }
    if (!NT_SUCCESS(status)) {
        image->Pinned = TRUE;
        WkEndRetire(image);
        /* A partly decommissioned provider cannot take new clients safely. */
        WKL_ERR(("WdfLdr: LibraryDecommission failed, status 0x%x\n", (unsigned)status));
        return TRUE;
    }
    if (!WkUnloadImage(&lib->Service, image->Handle)) return WkAbandon(image);
    RemoveEntryList(&lib->Link);
    image->Unlisted = TRUE;
    WkEndRetire(image);
    if (!image->Waiters) WkDropLibrary(lib);
    return TRUE;
}

static PWK_CLIENT WkFindClient(PWDF_BIND_INFO info)
{
    PLIST_ENTRY e;
    for (e = gClients.Flink; e != &gClients; e = e->Flink) {
        PWK_CLIENT client = CONTAINING_RECORD(e, WK_CLIENT, Link);
        if (client->Info == info) return client;
    }
    return NULL;
}

/* gLock is held across lookups, but the route and the event wait run without
 * it. All waiters consume the result of the same load before it can retire. */
/* FALSE: gLock is not held (the operation is abandoned). */
static BOOLEAN WkReferenceLibrary(PUNICODE_STRING service, PWK_LIBRARY *out, NTSTATUS *result)
{
    PWK_LIBRARY lib;
    UNICODE_STRING identity;
    NTSTATUS status;
    BOOLEAN retry;

    WkLeaf(service, &identity);
lookup:
    lib = WkFindLibrary(&identity);
    if (lib == NULL) {
        lib = WkNewLibrary(service);
        if (lib == NULL) {
            *result = STATUS_INSUFFICIENT_RESOURCES;
            return TRUE;
        }
        WkBeginLoad(&lib->Image);
        if (!WkLoadImage(&lib->Image, &lib->Service, &status)) return WkAbandon(&lib->Image);
        if (lib->Image.Registering) {
            WKL_ERR(("WdfLdr: registration outlived the load\n"));
            lib->Image.Pinned = TRUE;
            status = STATUS_DRIVER_INTERNAL_ERROR;
        } else if (NT_SUCCESS(status) && lib->Info == NULL) {
            if (WkCanUnload(&lib->Image)) {
                lib->Image.Retiring = TRUE;
                if (!WkUnloadImage(&lib->Service, lib->Image.Handle))
                    return WkAbandon(&lib->Image);
                lib->Image.Hosted = FALSE;
                lib->Image.Retiring = FALSE;
            }
            status = STATUS_DRIVER_INTERNAL_ERROR;
        }
        WkFinishLoad(&lib->Image, status);
    }
    if (!WkWaitForLoad(&lib->Image, &status, &retry)) return FALSE;
    if (lib->Image.Unlisted) {
        if (!lib->Image.Waiters) WkDropLibrary(lib);
        if (retry) goto lookup;
        *result = status == STATUS_SUCCESS ? STATUS_INVALID_DEVICE_STATE : status;
        return TRUE;
    }
    if (status == STATUS_SUCCESS) status = lib->Image.Result;
    *result = status;
    if (!NT_SUCCESS(status)) {
        if (!lib->Image.Loading && !lib->Image.Waiters && !lib->Image.Registering &&
            !lib->Image.Pinned && !lib->Image.Retiring) {
            if (!NT_SUCCESS(lib->Image.Result) && !lib->Image.Hosted) WkDropLibrary(lib);
            else if (NT_SUCCESS(lib->Image.Result)) return WkReleaseLibrary(lib);
        }
        return TRUE;
    }
    *out = lib;
    return TRUE;
}

NTSTATUS NTAPI WdfRegisterLibrary(PWDF_LIBRARY_INFO LibraryInfo, PUNICODE_STRING ServicePath,
                                  PCUNICODE_STRING LibraryDeviceName)
{
    PWK_LIBRARY lib;
    BOOLEAN created = FALSE, hosted;
    UNICODE_STRING identity;
    PFILE_OBJECT file;
    NTSTATUS status;

    if (!WkAtPassive("register library")) return STATUS_INVALID_DEVICE_STATE;
    if (!gReady || LibraryInfo == NULL || LibraryInfo->Size < sizeof(*LibraryInfo) ||
        !LibraryInfo->LibraryRegisterClient || !LibraryInfo->LibraryUnregisterClient ||
        !WkServiceIdentity(ServicePath, &identity))
        return STATUS_INVALID_PARAMETER;
    status = WkLock();
    if (status != STATUS_SUCCESS) return status;
    lib = WkFindLibrary(&identity);
    if (lib == NULL) {
        lib = WkNewLibrary(ServicePath);
        if (lib == NULL) {
            WkUnlock();
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        WkBeginLoad(&lib->Image);
        created = TRUE;
    } else if (lib->Info || lib->Image.Registering || lib->Image.Retiring || !lib->Image.Loading) {
        WkUnlock();
        return STATUS_INVALID_DEVICE_STATE;
    }

    /* Commission belongs to this registering thread and must not re-enter.
     * The reserved record is visible and its callback table is unpublished. */
    lib->Image.Registering = TRUE;
    lib->Image.Registrar = WkThread();
    hosted = lib->Image.Hosted;
    WkUnlock();
    status = WkReferenceProvider(hosted, LibraryDeviceName, &file);
    if (NT_SUCCESS(status) && LibraryInfo->LibraryCommission)
        status = LibraryInfo->LibraryCommission();
    if (WkRelock() != STATUS_SUCCESS) {
        /* Registering stays set: a loading thread pins the record when its
         * load returns; a record created here stays Loading. */
        if (created) (void)WkAbandon(&lib->Image);
        if (file) ObDereferenceObject(file);
        return STATUS_INVALID_DEVICE_STATE;
    }
    if (lib->Image.Pinned) status = STATUS_INVALID_DEVICE_STATE;
    lib->Image.Registering = FALSE;
    lib->Image.Registrar = NULL;
    if (NT_SUCCESS(status)) {
        lib->Major = LibraryInfo->Version.Major;
        lib->Info = LibraryInfo;
        lib->Image.ProviderFile = file;
    } else {
        WKL_ERR(("WdfLdr: LibraryCommission failed, status 0x%x\n", (unsigned)status));
    }
    if (created) {
        WkFinishLoad(&lib->Image, status);
        if (!NT_SUCCESS(status) && !lib->Image.Waiters) WkDropLibrary(lib);
    }
    WkUnlock();
    if (!NT_SUCCESS(status) && file) ObDereferenceObject(file);
    return status;
}

/* ---- the client ---- */

NTSTATUS NTAPI WdfVersionBind(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath,
                              PWDF_BIND_INFO BindInfo, PWDF_COMPONENT_GLOBALS *ComponentGlobals)
{
    WCHAR sbuf[WK_PATH_MAX];
    UNICODE_STRING service, leaf;
    char name[64];
    PWK_LIBRARY lib = NULL;
    PWK_CLIENT client;
    CLIENT_INFO clientInfo;
    PVOID context;
    PWDF_COMPONENT_GLOBALS globals = NULL;
    NTSTATUS status;
    int verdict;

    (void)DriverObject;
    if (!WkAtPassive("bind")) return STATUS_INVALID_DEVICE_STATE;
    if (ComponentGlobals == NULL || BindInfo == NULL || BindInfo->Size < sizeof(WDF_BIND_INFO) || BindInfo->FuncTable == NULL ||
        RegistryPath == NULL || RegistryPath->Buffer == NULL)
        return STATUS_INVALID_PARAMETER;
    if (!gReady) return STATUS_INVALID_DEVICE_STATE;

    WkLeaf(RegistryPath, &leaf);
    WkNarrow(name, sizeof(name), &leaf);
    status = WkLock();
    if (status != STATUS_SUCCESS) return status;
    if (WkFindClient(BindInfo) || BindInfo->Module) {
        WkUnlock();
        WKL_ERR(("WdfLdr: client %s already bound or binding\n", name));
        return STATUS_INVALID_DEVICE_STATE;
    }
    client = (PWK_CLIENT)WkAlloc(sizeof(WK_CLIENT));
    if (client == NULL) {
        WkUnlock();
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    client->Info = BindInfo;
    client->Busy = TRUE;
    WkNarrow(client->Name, sizeof(client->Name), &leaf);
    InsertTailList(&gClients, &client->Link);

    /* Reserve this bind entry before the unlocked registry read and load. */
    WkUnlock();
    WkSInit(&service, sbuf, WK_PATH_MAX);
    status = WkLibraryService(BindInfo, &service);
    if (WkRelock() != STATUS_SUCCESS) return STATUS_INVALID_DEVICE_STATE;   /* the entry stays busy */
    if (!NT_SUCCESS(status)) goto refused;
    if (!WkReferenceLibrary(&service, &lib, &status)) return STATUS_INVALID_DEVICE_STATE;
    if (!NT_SUCCESS(status)) goto refused;
    if (BindInfo->Version.Major != lib->Major) {
        WKL_ERR(("WdfLdr: client %s is KMDF major %lu, this framework is %lu: refused\n",
                 name, (unsigned long)BindInfo->Version.Major, (unsigned long)lib->Major));
        status = STATUS_OBJECT_TYPE_MISMATCH;
        if (!WkReleaseLibrary(lib)) return STATUS_INVALID_DEVICE_STATE;
        goto refused;
    }
    verdict = WkbCheckBind(BindInfo->Version.Minor, BindInfo->FuncCount, lib->Info->Version.Minor);
    if (verdict != WKB_OK) {
        if (verdict == WKB_MINOR_TOO_NEW) {
            WKL_ERR(("WdfLdr: client %s is KMDF %lu.%lu, above this framework's %lu.%lu: refused\n",
                     name, (unsigned long)BindInfo->Version.Major, (unsigned long)BindInfo->Version.Minor,
                     (unsigned long)lib->Major, (unsigned long)lib->Info->Version.Minor));
            status = STATUS_OBJECT_TYPE_MISMATCH;
        } else {
            WKL_ERR(("WdfLdr: client %s function table count %lu is not a released size: refused\n",
                     name, (unsigned long)BindInfo->FuncCount));
            status = STATUS_INVALID_PARAMETER;
        }
        if (!WkReleaseLibrary(lib)) return STATUS_INVALID_DEVICE_STATE;
        goto refused;
    }

    client->Library = lib;
    lib->ClientCount++;
    BindInfo->Module = lib;
    clientInfo.Size = sizeof(CLIENT_INFO);
    clientInfo.RegistryPath = RegistryPath;
    context = &clientInfo;
    WkUnlock();
    status = lib->Info->LibraryRegisterClient(BindInfo, &globals, &context);
    if (WkRelock() != STATUS_SUCCESS) return STATUS_INVALID_DEVICE_STATE;   /* the entry stays busy */
    if (!NT_SUCCESS(status)) {
        lib->ClientCount--;
        BindInfo->Module = NULL;
        if (!WkReleaseLibrary(lib)) return STATUS_INVALID_DEVICE_STATE;
        goto refused;
    }
    client->Globals = globals;
    client->Busy = FALSE;
    *ComponentGlobals = globals;
    WkUnlock();
    return status;

refused:
    RemoveEntryList(&client->Link);
    ExFreePool(client);
    WkUnlock();
    WKL_ERR(("WdfLdr: client %s refused, status 0x%x\n", name, (unsigned)status));
    return status;
}

NTSTATUS NTAPI WdfVersionUnbind(PUNICODE_STRING RegistryPath, PWDF_BIND_INFO BindInfo,
                                PWDF_COMPONENT_GLOBALS ComponentGlobals)
{
    PWK_LIBRARY lib;
    PWK_CLIENT client;
    NTSTATUS status;

    (void)RegistryPath;
    if (!WkAtPassive("unbind")) return STATUS_INVALID_DEVICE_STATE;
    if (BindInfo == NULL || !gReady) return STATUS_INVALID_PARAMETER;
    status = WkLock();
    if (status != STATUS_SUCCESS) return status;
    client = WkFindClient(BindInfo);
    if (client == NULL || client->Library == NULL || BindInfo->Module != client->Library ||
        ComponentGlobals != client->Globals) {
        WKL_ERR(("WdfLdr: unbind refused for client %s (binding or globals mismatch)\n",
                 client ? client->Name : "?"));
        WkUnlock();
        return STATUS_INVALID_PARAMETER;
    }
    if (client->Busy || client->ClassCount) {
        WKL_ERR(("WdfLdr: unbind refused for client %s (client busy or classes bound)\n", client->Name));
        WkUnlock();
        return STATUS_INVALID_DEVICE_STATE;
    }
    lib = client->Library;
    client->Busy = TRUE;
    WkUnlock();
    status = lib->Info->LibraryUnregisterClient(client->Info, client->Globals);
    if (WkRelock() != STATUS_SUCCESS) return STATUS_INVALID_DEVICE_STATE;   /* the entry stays busy */
    if (!NT_SUCCESS(status)) {
        WKL_ERR(("WdfLdr: LibraryUnregisterClient failed for %s, status 0x%x\n",
                 client->Name, (unsigned)status));
        client->Busy = FALSE;
        WkUnlock();
        return status;
    }
    RemoveEntryList(&client->Link);
    ExFreePool(client);
    lib->ClientCount--;
    BindInfo->Module = NULL;
    /* The client is unbound; the library's retirement was abandoned. */
    if (!WkReleaseLibrary(lib)) return STATUS_INVALID_DEVICE_STATE;
    WkUnlock();
    return status;
}

/* ---- class libraries ---- */

NTSTATUS NTAPI WdfRegisterClassLibrary(PWDF_CLASS_LIBRARY_INFO ClassLibInfo,
                                       PUNICODE_STRING SourceString, PUNICODE_STRING ObjectName)
{
    PWK_LIBRARY lib = NULL;
    PWK_CLASS cls;
    BOOLEAN created = FALSE, hosted;
    UNICODE_STRING identity;
    PFILE_OBJECT file;
    NTSTATUS status;

    if (!WkAtPassive("register class library")) return STATUS_INVALID_DEVICE_STATE;
    if (!gReady || ClassLibInfo == NULL || ClassLibInfo->Size < sizeof(*ClassLibInfo) ||
        !ClassLibInfo->ClassLibraryBindClient || !ClassLibInfo->ClassLibraryUnbindClient ||
        !WkServiceIdentity(SourceString, &identity))
        return STATUS_INVALID_PARAMETER;
    status = WkLock();
    if (status != STATUS_SUCCESS) return status;
    cls = WkFindClassAnywhere(&identity, &lib);
    if (cls == NULL) {
        /* A route may start a class on its own under the first framework. */
        if (!IsListEmpty(&gLibraries))
            lib = CONTAINING_RECORD(gLibraries.Flink, WK_LIBRARY, Link);
        if (lib == NULL || lib->Image.Loading || lib->Image.Retiring || !lib->Info) {
            WKL_ERR(("WdfLdr: class library registered with no ready framework library\n"));
            WkUnlock();
            return STATUS_INVALID_DEVICE_STATE;
        }
        cls = WkNewClass(lib, SourceString);
        if (cls == NULL) {
            WkUnlock();
            return STATUS_INSUFFICIENT_RESOURCES;
        }
        WkBeginLoad(&cls->Image);
        created = TRUE;
    } else if (cls->Info || cls->Image.Registering || cls->Image.Retiring || !cls->Image.Loading) {
        WkUnlock();
        return STATUS_INVALID_DEVICE_STATE;
    }

    /* As with commission, initialize on the registering thread without
     * gLock. The initializer must not re-enter the loader. */
    cls->Image.Registering = TRUE;
    cls->Image.Registrar = WkThread();
    hosted = cls->Image.Hosted;
    WkUnlock();
    status = WkReferenceProvider(hosted, ObjectName, &file);
    if (NT_SUCCESS(status) && ClassLibInfo->ClassLibraryInitialize)
        status = ClassLibInfo->ClassLibraryInitialize();
    if (WkRelock() != STATUS_SUCCESS) {
        if (created) (void)WkAbandon(&cls->Image);
        if (file) ObDereferenceObject(file);
        return STATUS_INVALID_DEVICE_STATE;
    }
    if (cls->Image.Pinned) status = STATUS_INVALID_DEVICE_STATE;
    cls->Image.Registering = FALSE;
    cls->Image.Registrar = NULL;
    if (NT_SUCCESS(status)) {
        cls->Info = ClassLibInfo;
        cls->Image.ProviderFile = file;
    } else {
        WKL_ERR(("WdfLdr: ClassLibraryInitialize failed, status 0x%x\n", (unsigned)status));
    }
    if (created) {
        WkFinishLoad(&cls->Image, status);
        if (!NT_SUCCESS(status) && !cls->Image.Waiters) {
            WkDropClass(cls);
            if (!WkReleaseLibrary(lib)) {
                if (file) ObDereferenceObject(file);
                return STATUS_INVALID_DEVICE_STATE;
            }
        }
    }
    WkUnlock();
    if (!NT_SUCCESS(status) && file) ObDereferenceObject(file);
    return status;
}

/* FALSE: gLock is not held (the operation is abandoned). */
static BOOLEAN WkReferenceClass(PWK_LIBRARY lib, PUNICODE_STRING service, PWK_CLASS *out,
                                NTSTATUS *loadStatus, NTSTATUS *result)
{
    PWK_LIBRARY parent;
    PWK_CLASS cls;
    UNICODE_STRING identity;
    NTSTATUS status;
    BOOLEAN retry;

    WkLeaf(service, &identity);
lookup:
    parent = NULL;
    cls = WkFindClassAnywhere(&identity, &parent);
    /* The provider registers by service alone, so a service belongs to one
     * framework at a time. */
    if (cls != NULL && parent != lib && !cls->Image.Retiring) {
        *result = STATUS_INVALID_DEVICE_STATE;
        return TRUE;
    }
    if (cls == NULL) {
        cls = WkNewClass(lib, service);
        if (cls == NULL) {
            *result = STATUS_INSUFFICIENT_RESOURCES;
            return TRUE;
        }
        WkBeginLoad(&cls->Image);
        if (!WkLoadImage(&cls->Image, &cls->Service, &status)) return WkAbandon(&cls->Image);
        if (cls->Image.Registering) {
            WKL_ERR(("WdfLdr: registration outlived the load\n"));
            cls->Image.Pinned = TRUE;
            status = STATUS_INSUFFICIENT_RESOURCES;
        } else if (!NT_SUCCESS(status) || !cls->Info) {
            /* Microsoft's KMDF 1.9 on XP SP3 and 1.11 on Vista SP2 give
             * c000009a for an unregistered class (kconf_leg.py CLASS_BIND
             * and the class bind entry in kconf.c). */
            if (NT_SUCCESS(status) && WkCanUnload(&cls->Image)) {
                cls->Image.Retiring = TRUE;
                if (!WkUnloadImage(&cls->Service, cls->Image.Handle))
                    return WkAbandon(&cls->Image);
                cls->Image.Hosted = FALSE;
                cls->Image.Retiring = FALSE;
            }
            status = STATUS_INSUFFICIENT_RESOURCES;
        }
        WkFinishLoad(&cls->Image, status);
    }
    if (!WkWaitForLoad(&cls->Image, &status, &retry)) return FALSE;
    *loadStatus = cls->Image.LoadStatus;
    if (cls->Image.Unlisted) {
        if (!cls->Image.Waiters) WkDropClass(cls);
        if (retry) goto lookup;
        *result = status == STATUS_SUCCESS ? STATUS_INVALID_DEVICE_STATE : status;
        return TRUE;
    }
    if (status == STATUS_SUCCESS && !NT_SUCCESS(cls->Image.Result))
        status = STATUS_INSUFFICIENT_RESOURCES;
    *result = status;
    if (!NT_SUCCESS(status)) {
        if (!cls->Image.Loading && !cls->Image.Waiters && !cls->Image.Registering &&
            !cls->Image.Pinned && !cls->Image.Retiring) {
            if (!NT_SUCCESS(cls->Image.Result) && !cls->Image.Hosted) WkDropClass(cls);
            else if (NT_SUCCESS(cls->Image.Result)) return WkReleaseClass(cls);
        }
        return TRUE;
    }
    *out = cls;
    return TRUE;
}

/* ClassModule is a cookie. Find the record by its bind entry before comparing
 * the cookie, so a stale or foreign pointer is never dereferenced. */
static PWK_CLASS_CLIENT WkFindClassClient(PWK_LIBRARY lib, PWDF_CLASS_BIND_INFO bind,
                                          PWK_CLASS *where)
{
    PLIST_ENTRY e, f;

    for (e = lib->Classes.Flink; e != &lib->Classes; e = e->Flink) {
        PWK_CLASS cls = CONTAINING_RECORD(e, WK_CLASS, Link);
        for (f = cls->Clients.Flink; f != &cls->Clients; f = f->Flink) {
            PWK_CLASS_CLIENT client = CONTAINING_RECORD(f, WK_CLASS_CLIENT, Link);
            if (client->Bind == bind) {
                *where = cls;
                return client;
            }
        }
    }
    return NULL;
}

static void WkLogClassRefusal(const char *client, const char *name, NTSTATUS status,
                              NTSTATUS loadStatus)
{
    WKL_ERR(("WdfLdr: client %s class %s bind refused, status 0x%x, load status 0x%x\n",
             client, name[0] ? name : "?", (unsigned)status, (unsigned)loadStatus));
}

/* WDFDRIVERENTRY.LIB's FxStubBindClasses and FxStubUnbindClasses pass their
 * WdfDriverGlobals value (WDK 7.1 KMDF 1.9 and WDK 8.1 KMDF 1.11, x86).
 * Only the provider callbacks take a pointer to a globals slot. */
NTSTATUS NTAPI WdfVersionBindClass(PWDF_BIND_INFO BindInfo, PWDF_COMPONENT_GLOBALS ClientGlobals,
                                   PWDF_CLASS_BIND_INFO ClassBindInfo)
{
    WCHAR sbuf[WK_PATH_MAX], nbuf[WK_NAME_MAX + 1];
    UNICODE_STRING service, className;
    char name[64];
    PWK_CLIENT owner;
    PWK_LIBRARY lib;
    PWK_CLASS cls = NULL;
    PWK_CLASS_CLIENT client = NULL;
    PWDF_COMPONENT_GLOBALS globals;
    NTSTATUS status, loadStatus = STATUS_SUCCESS;

    if (!WkAtPassive("class bind")) return STATUS_INVALID_DEVICE_STATE;
    WkSInit(&className, nbuf, WK_NAME_MAX + 1);
    if (ClassBindInfo != NULL && ClassBindInfo->Size >= sizeof(*ClassBindInfo))
        (void)WkSAppendName(&className, ClassBindInfo->ClassName);
    WkNarrow(name, sizeof(name), &className);
    if (!gReady) {
        WkLogClassRefusal("?", name, STATUS_INVALID_DEVICE_STATE, loadStatus);
        return STATUS_INVALID_DEVICE_STATE;
    }
    status = WkLock();
    if (status != STATUS_SUCCESS) {
        WkLogClassRefusal("?", name, status, loadStatus);
        return status;
    }
    owner = WkFindClient(BindInfo);
    if (owner == NULL || owner->Library == NULL || BindInfo->Module != owner->Library ||
        ClientGlobals != owner->Globals || !className.Length) {
        status = STATUS_INVALID_PARAMETER;
        goto refused;
    }
    lib = owner->Library;
    if (owner->Busy || ClassBindInfo->ClassModule ||
        WkFindClassClient(lib, ClassBindInfo, &cls)) {
        status = STATUS_INVALID_DEVICE_STATE;
        goto refused;
    }
    owner->Busy = TRUE;
    WkUnlock();
    WkSInit(&service, sbuf, WK_PATH_MAX);
    status = WkClassService(ClassBindInfo, BindInfo, &service);
    if (WkRelock() != STATUS_SUCCESS) goto lost;
    if (!NT_SUCCESS(status)) goto done;

    if (!WkReferenceClass(lib, &service, &cls, &loadStatus, &status)) goto lost;
    if (!NT_SUCCESS(status)) goto done;
    if (ClassBindInfo->ClassModule)
        status = STATUS_INVALID_DEVICE_STATE;
    else if (ClassBindInfo->Version.Major != cls->Info->Version.Major ||
             ClassBindInfo->Version.Minor > cls->Info->Version.Minor)
        status = STATUS_OBJECT_TYPE_MISMATCH;
    /* The provider resolves the requested table and checks its own count. */
    else if (ClassBindInfo->FunctionTable == NULL || ClassBindInfo->FunctionTableCount == 0)
        status = STATUS_INVALID_PARAMETER;
    else if ((client = (PWK_CLASS_CLIENT)WkAlloc(sizeof(WK_CLASS_CLIENT))) == NULL)
        status = STATUS_INSUFFICIENT_RESOURCES;
    if (!NT_SUCCESS(status)) {
        if (!WkReleaseClass(cls)) goto lost;
        goto done;
    }

    client->Bind = ClassBindInfo;
    client->Owner = owner;
    InsertTailList(&cls->Clients, &client->Link);
    cls->ClientCount++;
    owner->ClassCount++;
    ClassBindInfo->ClassModule = cls;
    globals = owner->Globals;
    WkUnlock();
    status = cls->Info->ClassLibraryBindClient(ClassBindInfo, &globals);
    if (WkRelock() != STATUS_SUCCESS) goto lost;
    if (!NT_SUCCESS(status)) {
        RemoveEntryList(&client->Link);
        ExFreePool(client);
        cls->ClientCount--;
        owner->ClassCount--;
        ClassBindInfo->ClassModule = NULL;
        if (!WkReleaseClass(cls)) goto lost;
        goto done;
    }
    client->Globals = globals;

done:
    owner->Busy = FALSE;
    if (NT_SUCCESS(status)) {
        WkUnlock();
        return status;
    }
refused:
    WkLogClassRefusal(owner ? owner->Name : "?", name, status, loadStatus);
    WkUnlock();
    return status;

lost:
    /* gLock is not held; the owner stays busy, so its record is not freed. */
    status = STATUS_INVALID_DEVICE_STATE;
    WkLogClassRefusal(owner->Name, name, status, loadStatus);
    return status;
}

VOID NTAPI WdfVersionUnbindClass(PWDF_BIND_INFO BindInfo, PWDF_COMPONENT_GLOBALS Globals,
                                 PWDF_CLASS_BIND_INFO ClassBindInfo)
{
    PWK_CLIENT owner;
    PWK_CLASS cls;
    PWK_LIBRARY lib;
    PWK_CLASS_CLIENT client = NULL;
    PWDF_COMPONENT_GLOBALS globals;

    if (!WkAtPassive("class unbind") || !gReady) return;
    if (WkLock() != STATUS_SUCCESS) {
        WKL_ERR(("WdfLdr: class unbind could not acquire the mutex\n"));
        return;
    }
    owner = WkFindClient(BindInfo);
    if (owner != NULL && !owner->Busy && owner->Library != NULL &&
        BindInfo->Module == owner->Library && ClassBindInfo != NULL) {
        lib = owner->Library;
        client = WkFindClassClient(lib, ClassBindInfo, &cls);
        if (client && client->Owner == owner && ClassBindInfo->ClassModule == cls &&
            Globals == owner->Globals) {
            owner->Busy = TRUE;
            globals = client->Globals;
            WkUnlock();
            cls->Info->ClassLibraryUnbindClient(client->Bind, &globals);
            /* The VOID ABI cannot report an abandoned unbind: it is logged,
             * and the owner, the class client and the class stay reserved. */
            if (WkRelock() != STATUS_SUCCESS) goto lost;
            RemoveEntryList(&client->Link);
            ExFreePool(client);
            cls->ClientCount--;
            owner->ClassCount--;
            ClassBindInfo->ClassModule = NULL;
            lib = cls->Library;
            if (!WkReleaseClass(cls)) goto lost;
            /* The owner is a client of lib, so this releases nothing while it is bound;
             * the owner stays busy until the mutex is known to be held again. */
            if (WkLibraryListed(lib) && !WkReleaseLibrary(lib)) goto lost;
            owner->Busy = FALSE;
            WkUnlock();
            return;
        }
    }
    WKL_ERR(("WdfLdr: class unbind refused for client %s (binding or globals mismatch, or busy)\n",
             owner ? owner->Name : "?"));
    WkUnlock();
    return;

lost:
    WKL_ERR(("WdfLdr: class unbind of client %s abandoned after a refused mutex wait, status 0x%x\n",
             owner->Name, (unsigned)STATUS_INVALID_DEVICE_STATE));
}

static BOOLEAN WkHostOwnsImages(void)
{
    PLIST_ENTRY e, f;

    for (e = gLibraries.Flink; e != &gLibraries; e = e->Flink) {
        PWK_LIBRARY lib = CONTAINING_RECORD(e, WK_LIBRARY, Link);
        if (lib->Image.Hosted) return TRUE;
        for (f = lib->Classes.Flink; f != &lib->Classes; f = f->Flink)
            if (CONTAINING_RECORD(f, WK_CLASS, Link)->Image.Hosted) return TRUE;
    }
    return FALSE;
}

/* ---- the interfaces ---- */

NTSTATUS NTAPI WdfLdrQueryInterface(PWDF_INTERFACE_HEADER LoaderInterface)
{
    if (LoaderInterface == NULL || LoaderInterface->InterfaceType == NULL)
        return STATUS_INVALID_PARAMETER;

    if (WkGuidEqual(LoaderInterface->InterfaceType, &GuidStandard)) {
        PWDF_LOADER_INTERFACE i = (PWDF_LOADER_INTERFACE)LoaderInterface;
        if (LoaderInterface->InterfaceSize < sizeof(WDF_LOADER_INTERFACE)) return STATUS_INVALID_PARAMETER;
        i->RegisterLibrary = WdfRegisterLibrary;
        i->VersionBind = WdfVersionBind;
        i->VersionUnbind = WdfVersionUnbind;
        i->DiagnosticsValueByNameAsULONG = WdfLdrDiagnosticsValueByNameAsULONG;
        return STATUS_SUCCESS;
    }
    if (WkGuidEqual(LoaderInterface->InterfaceType, &GuidDiagnostic)) {
        PWDF_LOADER_INTERFACE_DIAGNOSTIC i = (PWDF_LOADER_INTERFACE_DIAGNOSTIC)LoaderInterface;
        if (LoaderInterface->InterfaceSize < sizeof(WDF_LOADER_INTERFACE_DIAGNOSTIC))
            return STATUS_INVALID_PARAMETER;
        i->DiagnosticsValueByNameAsULONG = WdfLdrDiagnosticsValueByNameAsULONG;
        return STATUS_SUCCESS;
    }
    if (WkGuidEqual(LoaderInterface->InterfaceType, &GuidClassBind)) {
        PWDF_LOADER_INTERFACE_CLASS_BIND i = (PWDF_LOADER_INTERFACE_CLASS_BIND)LoaderInterface;
        if (LoaderInterface->InterfaceSize < sizeof(WDF_LOADER_INTERFACE_CLASS_BIND))
            return STATUS_INVALID_PARAMETER;
        i->ClassBind = WdfVersionBindClass;
        i->ClassUnbind = WdfVersionUnbindClass;
        return STATUS_SUCCESS;
    }
    if (WkGuidEqual(LoaderInterface->InterfaceType, &GuidHostCheck)) {
        WK_WDFLDR_HOST_CHECK *i = (WK_WDFLDR_HOST_CHECK *)LoaderInterface;
        UNICODE_STRING name;
        PWK_LIBRARY lib;
        NTSTATUS status;

        if (LoaderInterface->InterfaceSize < sizeof(*i) || !i->Token || !i->LoadImage)
            return STATUS_INVALID_PARAMETER;
        if (!WkAtPassive("check hosted library") || !gReady) return STATUS_INVALID_DEVICE_STATE;
        status = WkLock();
        if (status != STATUS_SUCCESS) return status;
        RtlInitUnicodeString(&name, L"WkWdf01000");
        lib = WkFindLibrary(&name);
        status = STATUS_DRIVER_INTERNAL_ERROR;
        if (gHaveHost && gHost.LoadImage == i->LoadImage && !gHost.UnloadImage &&
            lib && lib->Image.Hosted && lib->Image.Handle == i->Token &&
            !lib->Image.Loading && !lib->Image.Registering && !lib->Image.Pinned &&
            !lib->Image.Retiring && NT_SUCCESS(lib->Image.Result) && lib->Info)
            status = STATUS_SUCCESS;
        WkUnlock();
        return status;
    }
    if (WkGuidEqual(LoaderInterface->InterfaceType, &GuidHost)) {
        PWK_WDFLDR_HOST_INTERFACE i = (PWK_WDFLDR_HOST_INTERFACE)LoaderInterface;
        NTSTATUS status;

        if (LoaderInterface->InterfaceSize < sizeof(WK_WDFLDR_HOST_INTERFACE) || i->Host.LoadImage == NULL)
            return STATUS_INVALID_PARAMETER;
        if (!WkAtPassive("install host table") || !gReady) return STATUS_INVALID_DEVICE_STATE;
        status = WkLock();
        if (status != STATUS_SUCCESS) return status;
        if (gHaveHost && gHost.LoadImage == i->Host.LoadImage && gHost.UnloadImage == i->Host.UnloadImage) {
            WkUnlock();
            return STATUS_SUCCESS;
        }
        if (WkHostOwnsImages()) {
            WkUnlock();
            return STATUS_INVALID_DEVICE_STATE;
        }
        gHost.LoadImage = i->Host.LoadImage;
        gHost.UnloadImage = i->Host.UnloadImage;
        gHaveHost = TRUE;
        WkUnlock();
        return STATUS_SUCCESS;
    }
    return STATUS_NOINTERFACE;
}

/* ---- the driver ---- */

static VOID WkReadDiagnostics(void)
{
    static const WCHAR *const names[3] = { L"DbgPrintOn", L"VerboseLogging", L"TraceEntry" };
    ULONG i, v;
    UNICODE_STRING n;

    gDiag = 0;
    for (i = 0; i < 3; i++) {
        RtlInitUnicodeString(&n, names[i]);
        if (NT_SUCCESS(WdfLdrDiagnosticsValueByNameAsULONG(&n, &v)) && v != 0)
            gDiag |= (i == 1) ? (DIAG_ON | DIAG_VERBOSE) : DIAG_ON;
    }
}

/* Native and mapped entry points are serialized by their image loaders.
 * The loader is resident: installing a DriverUnload would let NT remove
 * the image after the callback returned, even with a live provider. */
static NTSTATUS WkInitialize(void)
{
    if (!WkAtPassive("initialize")) return STATUS_INVALID_DEVICE_STATE;
    if (gReady) return STATUS_SUCCESS;
    InitializeListHead(&gDropped);
    InitializeListHead(&gLibraries);
    InitializeListHead(&gClients);
    KeInitializeMutex(&gLock, 0);
    WkReadDiagnostics();
    gReady = TRUE;
    WKL_DIAG(("WdfLdr: loader ready\n"));
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DllInitialize(PUNICODE_STRING RegistryPath)
{
    (void)RegistryPath;
    return WkInitialize();
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    (void)RegistryPath;
    if (DriverObject) DriverObject->DriverUnload = NULL;
    return WkInitialize();
}
