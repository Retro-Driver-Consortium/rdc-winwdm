/* Host test of the adopted KMDF module binding (export reader, loader record,
 * module resolvers, kernel lookup wrapper, DbgPrintEx level rules).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "wks600stub_host.h"

#define STATUS_INVALID_IMAGE_FORMAT ((NTSTATUS)0xc000007bU)
#define STATUS_IMAGE_ALREADY_LOADED ((NTSTATUS)0xc000010eU)
#define STATUS_INFO_LENGTH_MISMATCH ((NTSTATUS)0xc0000004U)
#define STATUS_INVALID_PARAMETER ((NTSTATUS)0xc000000dU)
#define STATUS_ACCESS_VIOLATION ((NTSTATUS)0xc0000005U)
#define KernelMode 0
typedef int KPROCESSOR_MODE;
typedef void *POBJECT_TYPE, *PACCESS_STATE;
typedef ULONG ACCESS_MASK;
typedef struct _GUID GUID;
typedef POBJECT_TYPE *PPOBJECT_TYPE;
LONG InterlockedCompareExchange(volatile LONG *, LONG, LONG);
NTSTATUS ObReferenceObjectByName(PUNICODE_STRING, ULONG, PACCESS_STATE, ACCESS_MASK,
                                 POBJECT_TYPE, KPROCESSOR_MODE, PVOID, PVOID *);
VOID ObDereferenceObject(PVOID);
NTSTATUS ZwLoadDriver(PUNICODE_STRING);
NTSTATUS ZwQuerySystemInformation(ULONG, PVOID, ULONG, PULONG);
VOID ExFreePool(PVOID);
static POBJECT_TYPE driverType;
static POBJECT_TYPE *IoDriverObjectType = &driverType;

#define _vsnprintf vsnprintf
#include "../w120/wkwdfmod.c"

_Static_assert(sizeof(WCHAR) == 2, "the registry uses UTF-16");
_Static_assert(offsetof(WK_WDF_MODULE_LIST, Modules) == sizeof(PVOID), "module list alignment");
_Static_assert(offsetof(WK_WDF_MODULE, FullPathName) == 3 * sizeof(PVOID) + 16, "module path offset");

static unsigned failures, checks;
#define CHECK(c) do { \
    ++checks; \
    if (!(c)) { ++failures; printf("FAIL line %d: %s\n", __LINE__, #c); } \
} while (0)

/* ---- kernel stand-ins ---- */
static char logText[256];
static unsigned dbgCalls;
ULONG DbgPrint(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(logText, sizeof(logText), format, args);
    va_end(args);
    ++dbgCalls;
    return 0;
}
LONG InterlockedIncrement(volatile LONG *v) { return ++*v; }
LONG InterlockedDecrement(volatile LONG *v) { return --*v; }
LONG InterlockedCompareExchange(volatile LONG *d, LONG x, LONG c)
{
    LONG old = *d;
    if (old == c) *d = x;
    return old;
}
VOID RtlInitUnicodeString(PUNICODE_STRING name, PCWSTR text)
{
    size_t n = 0;
    while (text[n]) ++n;
    name->Buffer = (PWSTR)text;
    name->Length = (USHORT)(n * sizeof(WCHAR));
    name->MaximumLength = (USHORT)(name->Length + sizeof(WCHAR));
}
static int wideIs(const UNICODE_STRING *u, PCWSTR text)
{
    UNICODE_STRING t;
    RtlInitUnicodeString(&t, text);
    return u->Length == t.Length && !memcmp(u->Buffer, text, t.Length);
}

/* Driver objects: Extension holds the record under the key. */
static const void *lastKey;
static void *extensions[4];
static DRIVER_OBJECT ldrObject;
static int extensionFor(PDRIVER_OBJECT d) { return d == &ldrObject ? 0 : 1; }
NTSTATUS IoAllocateDriverObjectExtension(PDRIVER_OBJECT d, PVOID key, ULONG size, PVOID *out)
{
    int i = extensionFor(d);
    lastKey = key;
    if (extensions[i]) return STATUS_OBJECT_NAME_COLLISION;
    extensions[i] = calloc(1, size);
    *out = extensions[i];
    return STATUS_SUCCESS;
}
PVOID IoGetDriverObjectExtension(PDRIVER_OBJECT d, PVOID key)
{
    CHECK(key == lastKey);
    return extensions[extensionFor(d)];
}

#ifdef WK_WDF_NATIVE_ROUTE
static int routePair = WK_WDF_MICROSOFT;
static NTSTATUS routeStatus, loggedStatus;
static PCWSTR loggedStep;
static unsigned chooseCalls, ownerCalls;
static UCHAR ownerExport;

static NTSTATUS NTAPI resolveOwn(PCSTR name, PVOID *address)
{
    ++ownerCalls;
    if (strcmp(name, "WdfVersionBind")) {
        *address = NULL;
        return STATUS_UNSUCCESSFUL;
    }
    *address = &ownerExport;
    return STATUS_SUCCESS;
}

VOID WkWdfLogDecision(PCWSTR step, NTSTATUS status)
{
    CHECK(step && !NT_SUCCESS(status));
    loggedStep = step;
    loggedStatus = status;
}

NTSTATUS WkWdfChoosePair(int *pair, WK_WDFH_V1 *table)
{
    ++chooseCalls;
    *pair = routePair;
    table->ResolveWdfLdrExport = resolveOwn;
    return routeStatus;
}
#ifndef _WIN64
static NTSTATUS microsoftStatus;
static int nativeLibrary;

NTSTATUS WkWdfOpenKey(HANDLE parent, PCWSTR name, ACCESS_MASK access, PHANDLE key)
{
    UNICODE_STRING text;

    RtlInitUnicodeString(&text, name);
    CHECK(!parent && access == KEY_READ && wideIs(&text, WK_WDFLDR_SERVICES L"Wdf01000"));
    if (NT_SUCCESS(microsoftStatus)) *key = &nativeLibrary;
    return microsoftStatus;
}

NTSTATUS WkWdfReadValue(HANDLE key, PCWSTR name, ULONG type, PVOID buffer, ULONG capacity,
                        PULONG bytes)
{
    static const WCHAR adopted[] = L"WKW120L_Wdf01000.SYS";
    UNICODE_STRING text;

    RtlInitUnicodeString(&text, name);
    CHECK(key == &nativeLibrary && type == REG_SZ && wideIs(&text, L"ImagePath"));
    if (nativeLibrary) return STATUS_OBJECT_NAME_NOT_FOUND;
    CHECK(capacity >= sizeof(adopted));
    memcpy(buffer, adopted, sizeof(adopted));
    *bytes = sizeof(adopted);
    return STATUS_SUCCESS;
}

NTSTATUS ZwClose(HANDLE key)
{
    CHECK(key == &nativeLibrary);
    return STATUS_SUCCESS;
}
#endif
#endif

static int ldrPresent, loadAttempts, referenced, dereferenced, loadMakesPresent;
static NTSTATUS loadStatus;
/* The bounded wait for publication: each delay counted; one may publish. */
static unsigned delays;
static WK_WDF_LOADER *publishOnDelay;
NTSTATUS KeDelayExecutionThread(int mode, BOOLEAN alertable, PLARGE_INTEGER delay)
{
    (void)mode; (void)alertable;
    CHECK(delay && delay->QuadPart < 0);
    ++delays;
    if (publishOnDelay) {
        WkWdfPublish(&ldrObject, publishOnDelay);
        publishOnDelay = NULL;
    }
    return STATUS_SUCCESS;
}
NTSTATUS ObReferenceObjectByName(PUNICODE_STRING name, ULONG attr, PACCESS_STATE as,
                                 ACCESS_MASK am, POBJECT_TYPE type, KPROCESSOR_MODE mode,
                                 PVOID ctx, PVOID *object)
{
    CHECK(wideIs(name, L"\\Driver\\WdfLdr"));
    CHECK(attr == OBJ_CASE_INSENSITIVE && !as && !am && !ctx && mode == KernelMode);
    CHECK(type == driverType);
    if (!ldrPresent) return STATUS_OBJECT_NAME_NOT_FOUND;
    ++referenced;
    *object = &ldrObject;
    return STATUS_SUCCESS;
}
VOID ObDereferenceObject(PVOID o) { CHECK(o == &ldrObject); ++dereferenced; }
NTSTATUS ZwLoadDriver(PUNICODE_STRING service)
{
    CHECK(wideIs(service,
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WdfLdr")
#if defined(WK_WDF_NATIVE_ROUTE) && !defined(_WIN64)
        || (nativeLibrary && wideIs(service, WK_WDFLDR_SERVICES L"Wdf01000"))
#endif
    );
    ++loadAttempts;
    if (NT_SUCCESS(loadStatus) || loadStatus == STATUS_IMAGE_ALREADY_LOADED)
        ldrPresent = loadMakesPresent;
    return loadStatus;
}

static WK_WDF_MODULE_LIST moduleList;
static unsigned moduleQueries, moduleAllocations, moduleFrees, moduleGrowths;
static ULONG moduleRequired, moduleAllocFailSize;
static ULONG moduleQuerySizes[32], moduleAllocatedSize;
static NTSTATUS moduleStatus;
static int moduleWindows2000 = 1;
static PVOID moduleBuffer;

PVOID ExAllocatePoolWithTag(ULONG pool, SIZE_T size, ULONG tag)
{
    CHECK(pool == NonPagedPool && size >= 16 * 1024 && size <= 1024 * 1024 &&
          tag == WK_WDF_MODULE_TAG && !moduleBuffer);
    if (size == moduleAllocFailSize) return NULL;
    ++moduleAllocations;
    moduleAllocatedSize = (ULONG)size;
    moduleBuffer = malloc(size);
    assert(moduleBuffer);
    return moduleBuffer;
}

VOID ExFreePool(PVOID buffer)
{
    CHECK(buffer && buffer == moduleBuffer);
    ++moduleFrees;
    free(buffer);
    moduleBuffer = NULL;
}

NTSTATUS ZwQuerySystemInformation(ULONG infoClass, PVOID buffer, ULONG size, PULONG needed)
{
    CHECK(infoClass == 11);
    CHECK(buffer && buffer == moduleBuffer && size == moduleAllocatedSize && *needed == 0);
    assert(moduleQueries < sizeof(moduleQuerySizes) / sizeof(moduleQuerySizes[0]));
    moduleQuerySizes[moduleQueries++] = size;
    if (moduleWindows2000) {
        if (!buffer || size < sizeof(ULONG)) return STATUS_ACCESS_VIOLATION;
        ((WK_WDF_MODULE_LIST *)buffer)->NumberOfModules = moduleList.NumberOfModules;
    }
    if (!buffer || size < sizeof(moduleList) || size < moduleRequired || moduleGrowths) {
        if (moduleGrowths) --moduleGrowths;
        if (!moduleWindows2000)
            *needed = moduleRequired > sizeof(moduleList) ? moduleRequired : sizeof(moduleList);
        return STATUS_INFO_LENGTH_MISMATCH;
    }
    if (NT_SUCCESS(moduleStatus)) {
        memcpy(buffer, &moduleList, sizeof(moduleList));
        if (!moduleWindows2000) *needed = sizeof(moduleList);
    }
    return moduleStatus;
}

/* ---- PE fixtures (mapped form) ---- */
#define SZ 0x2000
#define DLLINIT_RVA 0x1100
#define DLLUNLOAD_RVA 0x1110
#define BIND_RVA 0x1120
#define EXPDIR 0x200
static UCHAR *wr16(UCHAR *p, unsigned v) { p[0] = v; p[1] = v >> 8; return p; }
static UCHAR *wr32(UCHAR *p, unsigned long v) { wr16(p, v & 0xffff); wr16(p + 2, v >> 16); return p; }

typedef struct {
    int pe32plus;
    int withInit, withUnload, withBind;
    unsigned long initRva;       /* where the DllInitialize function entry points */
    int forwardBind;             /* WdfVersionBind export forwards (rva inside dir) */
    const char *importModule;    /* NULL: no import directory */
} FIX;

static UCHAR *build(const FIX *f)
{
    UCHAR *m = calloc(1, SZ), *e;
    unsigned long opt = 0x40 + 24, dirs, nn = 0, names[4], funcs[4], ords[4], at;
    unsigned optSize = f->pe32plus ? 240 : 224;
    wr16(m, 0x5a4d);
    wr32(m + 0x3c, 0x40);
    wr32(m + 0x40, 0x4550);
    wr16(m + 0x40 + 20, optSize);
    wr16(m + opt, f->pe32plus ? 0x20b : 0x10b);
    dirs = opt + (f->pe32plus ? 112 : 96);
    wr32(m + dirs - 4, 16);
    e = m + EXPDIR;
    at = EXPDIR + 40 + 0x80;
    /* names sorted: DllInitialize, DllUnload, WdfVersionBind */
    {
        const char *list[3]; unsigned long rv[3]; int have[3], i;
        list[0] = "DllInitialize"; rv[0] = f->initRva; have[0] = f->withInit;
        list[1] = "DllUnload"; rv[1] = DLLUNLOAD_RVA; have[1] = f->withUnload;
        list[2] = "WdfVersionBind"; rv[2] = f->forwardBind ? EXPDIR + 8 : BIND_RVA;
        have[2] = f->withBind;
        for (i = 0; i < 3; ++i) {
            if (!have[i]) continue;
            strcpy((char *)m + at, list[i]);
            names[nn] = at; at += strlen(list[i]) + 1;
            funcs[nn] = rv[i]; ords[nn] = nn;
            ++nn;
        }
    }
    wr32(e + 20, nn); wr32(e + 24, nn);
    wr32(e + 28, EXPDIR + 40); wr32(e + 32, EXPDIR + 40 + 0x20); wr32(e + 36, EXPDIR + 40 + 0x40);
    for (at = 0; at < nn; ++at) {
        wr32(m + EXPDIR + 40 + 4 * at, funcs[at]);
        wr32(m + EXPDIR + 40 + 0x20 + 4 * at, names[at]);
        wr16(m + EXPDIR + 40 + 0x40 + 2 * at, (unsigned)ords[at]);
    }
    wr32(m + dirs, EXPDIR); wr32(m + dirs + 4, 0x100);
    if (f->importModule) {
        wr32(m + 0x800 + 12, 0x900);
        strcpy((char *)m + 0x900, f->importModule);
        wr32(m + dirs + 8, 0x800); wr32(m + dirs + 12, 40);
    }
    return m;
}

static unsigned initCalls, unloadCalls;
static NTSTATUS initStatus;
static UCHAR *currentImage;
static NTSTATUS NTAPI hostInit(PUNICODE_STRING p) { (void)p; ++initCalls; return initStatus; }
static NTSTATUS NTAPI hostUnload(VOID) { ++unloadCalls; return STATUS_SUCCESS; }
PVOID WkWdfTestCallable(PVOID a)
{
    if (!a) return NULL;
    if ((UCHAR *)a == currentImage + DLLINIT_RVA) return (PVOID)hostInit;
    if ((UCHAR *)a == currentImage + DLLUNLOAD_RVA) return (PVOID)hostUnload;
    return NULL;
}

/* ---- DbgPrintEx and the lookup wrapper ---- */
static PVOID systemAnswer;
static unsigned systemCalls, fallbackCalls;
static PVOID NTAPI systemLookup(PUNICODE_STRING n) { (void)n; ++systemCalls; return systemAnswer; }
static int fallbackToken;
static PVOID fallback(const char *name)
{
    ++fallbackCalls;
    return !strcmp(name, "RtlGetVersion") ? &fallbackToken : NULL;
}

static void testExports(void)
{
    FIX f = {0, 1, 1, 1, DLLINIT_RVA, 0, NULL};
    int pass;
    for (pass = 0; pass < 2; ++pass) {
        UCHAR *m;
        f.pe32plus = pass;
        m = build(&f);
        CHECK(WkWdfImageExport(m, SZ, "WdfVersionBind") == m + BIND_RVA);
        CHECK(WkWdfImageExport(m, SZ, "DllInitialize") == m + DLLINIT_RVA);
        CHECK(WkWdfImageExport(m, SZ, "DllUnload") == m + DLLUNLOAD_RVA);
        CHECK(!WkWdfImageExport(m, SZ, "Absent"));
        CHECK(!WkWdfImageExport(m, SZ, ""));
        CHECK(!WkWdfImageExport(m, SZ, NULL));
        CHECK(!WkWdfImageExport(NULL, SZ, "DllUnload"));
        CHECK(!WkWdfImageExport(m, 0x20, "DllUnload"));
        CHECK(!WkWdfImageExport(m, EXPDIR + 20, "DllUnload"));  /* directory cut short */
        CHECK(!WkWdfImageExport(m, 0x1000, "DllUnload"));       /* RVA past the image */
        wr16(m, 0x4d5b);
        CHECK(!WkWdfImageExport(m, SZ, "DllUnload"));
        free(m);
    }
    /* A loaded carrier has its own PE header and no export directory.
     * Exports must use the saved header but point into the mapped image. */
    {
        UCHAR *m = build(&f);
        UCHAR header[0x200];
        memcpy(header, m, sizeof(header));
        memset(m, 0, sizeof(header));
        CHECK(!WkWdfImageExport(m, SZ, "WdfVersionBind"));
        CHECK(WkWdfImageExportHeaders(m, header, sizeof(header), SZ, "WdfVersionBind") == m + BIND_RVA);
        CHECK(!WkWdfImageExportHeaders(m, header, 0x40, SZ, "WdfVersionBind"));
        CHECK(!WkWdfImageExportHeaders(m, header, sizeof(header), EXPDIR + 20, "WdfVersionBind"));
#ifdef _WIN64
        {
            const SIZE_T high = (SIZE_T)1 << 32;
            /* The successful lookup touches only the fixture bytes. A
             * DWORD conversion would cut either bound inside the fixture. */
            CHECK(WkWdfImageExportHeaders(m, header, high + 0x40, SZ, "WdfVersionBind") == m + BIND_RVA);
            CHECK(WkWdfImageExportHeaders(m, header, sizeof(header), high + EXPDIR + 20,
                                          "WdfVersionBind") == m + BIND_RVA);
        }
#endif
        free(m);
    }
    f.pe32plus = 0; f.forwardBind = 1;
    {
        UCHAR *m = build(&f);
        CHECK(!WkWdfImageExport(m, SZ, "WdfVersionBind"));      /* forwarder refused */
        CHECK(WkWdfImageExport(m, SZ, "DllUnload") == m + DLLUNLOAD_RVA);
        free(m);
    }
    f.forwardBind = 0;
    {
        UCHAR *m = build(&f);
        wr32(m + EXPDIR + 28 + 0, 0x1ffffUL);                    /* function table out of range */
        wr32(m + EXPDIR + 28, 0xfff0);
        CHECK(!WkWdfImageExport(m, SZ, "DllUnload"));
        free(m);
        m = build(&f);
        wr32(m + EXPDIR + 24, 0x7fffffffUL);                     /* absurd name count */
        CHECK(!WkWdfImageExport(m, SZ, "DllUnload"));
        free(m);
    }
}

static void testOwnerNativeExports(void)
{
    static const char *const refused[] = {
        "other.DllUnload", "ntoskrnl.#1", "ntoskrnl.", "ntoskrnl",
        "ntoskrnl.dllunload", "ntoskrnl.DllUnload "
    };
    FIX f = {0, 0, 1, 1, 0, 0, NULL};
    unsigned i;
    const char forwarder[] = "hAl.DllUnload";

    CHECK(forwardedName(forwarder, "HaL.") == forwarder + 4);
    for (f.pe32plus = 0; f.pe32plus < 2; ++f.pe32plus) {
        UCHAR *nt = build(&f), *hal = build(&f);
        WK_WDF_MODULE_IMAGE kernel = {nt, SZ}, hardware = {hal, SZ}, absent = {NULL, 0};
        char *target = (char *)hal + EXPDIR + 0x70;
        CHECK(WkWdfOwnerNativeExport(&kernel, &hardware, 0, "WdfVersionBind") == nt + BIND_RVA);
        CHECK(WkWdfOwnerNativeExport(&kernel, &hardware, 1, "DllUnload") == hal + DLLUNLOAD_RVA);
        CHECK(!WkWdfOwnerNativeExport(&absent, &hardware, 0, "WdfVersionBind"));
        CHECK(WkWdfOwnerNativeExport(&absent, &hardware, 1, "DllUnload") == hal + DLLUNLOAD_RVA);
        CHECK(WkWdfOwnerNativeExport(&kernel, &absent, 0, "WdfVersionBind") == nt + BIND_RVA);
        CHECK(!WkWdfOwnerNativeExport(&kernel, &absent, 1, "DllUnload"));

        wr32(hal + EXPDIR + 44, EXPDIR + 0x70);
        strcpy(target, "NtOsKrNl.DllUnload");
        CHECK(WkWdfOwnerNativeExport(&kernel, &hardware, 1, "WdfVersionBind") == nt + DLLUNLOAD_RVA);
        CHECK(!WkWdfOwnerNativeExport(&absent, &hardware, 1, "WdfVersionBind"));
        CHECK(!WkWdfImageExport(hal, SZ, "WdfVersionBind"));
        CHECK(!WkWdfImageExportHeaders(hal, hal, EXPDIR, SZ, "WdfVersionBind"));

        for (i = 0; i < sizeof(refused) / sizeof(refused[0]); ++i) {
            strcpy(target, refused[i]);
            CHECK(!WkWdfOwnerNativeExport(&kernel, &hardware, 1, "WdfVersionBind"));
        }

        /* The terminator lies one byte beyond the export directory. */
        wr32(hal + EXPDIR + 44, EXPDIR + 0x100 - strlen("ntoskrnl.DllUnload"));
        strcpy((char *)hal + EXPDIR + 0x100 - strlen("ntoskrnl.DllUnload"), "ntoskrnl.DllUnload");
        CHECK(!WkWdfOwnerNativeExport(&kernel, &hardware, 1, "WdfVersionBind"));

        wr32(hal + EXPDIR + 44, EXPDIR + 0x70);
        wr32(nt + EXPDIR + 40, EXPDIR + 0x70);
        strcpy(target, "ntoskrnl.DllUnload");
        strcpy((char *)nt + EXPDIR + 0x70, "HAL.WdfVersionBind");
        CHECK(!WkWdfOwnerNativeExport(&kernel, &absent, 0, "DllUnload"));
        CHECK(!WkWdfOwnerNativeExport(&kernel, &hardware, 1, "WdfVersionBind"));
        free(hal);
        free(nt);
    }
}

static void testOwnerForwarderLimit(void)
{
    FIX f = {0, 0, 0, 0, 0, 0, NULL};
    UCHAR *nt = build(&f), *hal = build(&f);
    WK_WDF_MODULE_IMAGE kernel = {nt, SZ}, hardware = {hal, SZ};
    unsigned i;

    /* Export Step0 through Step9, alternating between HAL and kernel.
     * Step8 initially ends the chain, then forwards one more time. */
    wr32(nt + EXPDIR + 20, 5); wr32(nt + EXPDIR + 24, 5);
    wr32(hal + EXPDIR + 20, 5); wr32(hal + EXPDIR + 24, 5);
    for (i = 0; i < 10; ++i) {
        UCHAR *image = i % 2 ? nt : hal;
        unsigned slot = i / 2, nameRva = 0x400 + 8 * slot;
        unsigned targetRva = EXPDIR + 0x80 + 0x10 * slot;
        sprintf((char *)image + nameRva, "Step%u", i);
        sprintf((char *)image + targetRva, "%s.Step%u", i % 2 ? "hal" : "ntoskrnl", i + 1);
        wr32(image + EXPDIR + 40 + 4 * slot, i < 8 ? targetRva : BIND_RVA);
        wr32(image + EXPDIR + 40 + 0x20 + 4 * slot, nameRva);
        wr16(image + EXPDIR + 40 + 0x40 + 2 * slot, slot);
    }
    CHECK(WkWdfOwnerNativeExport(&kernel, &hardware, 1, "Step0") == hal + BIND_RVA);
    wr32(hal + EXPDIR + 40 + 4 * 4, EXPDIR + 0xc0);
    CHECK(WkWdfOwnerNativeExport(&kernel, &hardware, 1, "Step0") == NULL);
    CHECK(WkWdfOwnerNativeExport(&kernel, &hardware, 0, "Step1") == nt + BIND_RVA);
    free(hal);
    free(nt);
}

static void testPrepare(void)
{
    FIX loader = {0, 1, 1, 1, DLLINIT_RVA, 0, "wdfldr.sys"};
    FIX client = {0, 0, 0, 0, 0, 0, "WDFLDR.SYS"};
    FIX other = {0, 0, 0, 0, 0, 0, "ntoskrnl.exe"};
    FIX none = {1, 0, 0, 0, 0, 0, NULL};
    WK_WDF_BIND b;
    UCHAR *m;

    m = build(&loader); WkWdfPrepare(&b, m, SZ);
    CHECK(b.IsLoader && b.IsKmdf); free(m);
    m = build(&client); WkWdfPrepare(&b, m, SZ);
    CHECK(!b.IsLoader && b.IsKmdf); free(m);
    m = build(&other); WkWdfPrepare(&b, m, SZ);
    CHECK(!b.IsLoader && !b.IsKmdf); free(m);
    m = build(&none); WkWdfPrepare(&b, m, SZ);
    CHECK(!b.IsLoader && !b.IsKmdf); free(m);
}

static void testLoaderLifecycle(void)
{
    FIX f = {0, 1, 1, 1, DLLINIT_RVA, 0, NULL};
    UNICODE_STRING path;
    WK_WDF_LOADER *loader;
    UCHAR *m;
    NTSTATUS st;

    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WdfLdr");

    /* DllInitialize fails: the load is refused, nothing is published. */
    m = currentImage = build(&f);
    memset(extensions, 0, sizeof(extensions)); initCalls = unloadCalls = 0;
    initStatus = STATUS_UNSUCCESSFUL; ldrPresent = 0;
    st = WkWdfInitialize(&ldrObject, &path, m, SZ, &loader);
    CHECK(st == STATUS_UNSUCCESSFUL && !loader && initCalls == 1 && unloadCalls == 0);
    CHECK(strstr(logText, "DllInitialize failed"));
    {
        WK_WDF_BIND b = {0};
        free(extensions[0]); extensions[0] = NULL;
        CHECK(!WkWdfResolve(&b, "wdfldr.sys", "WdfVersionBind", 0));
    }
    free(extensions[0]); extensions[0] = NULL;

    /* DllInitialize succeeds, a failing target entry aborts through DllUnload. */
    initStatus = STATUS_SUCCESS;
    st = WkWdfInitialize(&ldrObject, &path, m, SZ, &loader);
    CHECK(st == STATUS_SUCCESS && loader && initCalls == 2);
    ldrObject.DriverUnload = (void (*)(DRIVER_OBJECT *))1;
    WkWdfAbort(loader);
    CHECK(unloadCalls == 1);
    WkWdfAbort(loader);
    CHECK(unloadCalls == 1);  /* a second abort does nothing */
    free(extensions[0]); extensions[0] = NULL;

    /* Success then publish: resident, resolvable by name only afterwards. */
    st = WkWdfInitialize(&ldrObject, &path, m, SZ, &loader);
    CHECK(st == STATUS_SUCCESS && loader && lastKey == (PVOID)(ULONG_PTR)0x5744464cUL);
    {
        WK_WDF_BIND client = {.IsKmdf = 1}, lib = {.IsKmdf = 1}, self = {.IsKmdf = 1, .IsLoader = 1};
        ldrPresent = 1; referenced = dereferenced = 0;
        delays = 0;
        CHECK(!WkWdfResolve(&client, "wdfldr.sys", "WdfVersionBind", 0));  /* never published */
        CHECK(delays == WK_WDF_READY_POLLS);
        /* a concurrent first bind: published while this one waits */
        delays = 0;
        publishOnDelay = loader;
        CHECK(WkWdfResolve(&client, "wdfldr.sys", "WdfVersionBind", 0) == m + BIND_RVA);
        CHECK(delays == 1 && !publishOnDelay);
#ifdef WK_WDF_NATIVE_ROUTE
        CHECK(client.RouteStatus == STATUS_SUCCESS && client.ExportStatus == STATUS_SUCCESS);
#endif
        CHECK(ldrObject.DriverUnload == NULL);
        CHECK(WkWdfResolve(&client, "wdfldr.sys", "WdfVersionBind", 0) == m + BIND_RVA);
        CHECK(WkWdfResolve(&lib, "WDFLDR.SYS", "DllInitialize", 0) == m + DLLINIT_RVA);
        CHECK(!WkWdfResolve(&client, "wdfldr.sys", "NoSuchExport", 0));
#ifdef WK_WDF_NATIVE_ROUTE
        CHECK(client.RouteStatus == STATUS_SUCCESS && client.ExportStatus == STATUS_PROCEDURE_NOT_FOUND);
        CHECK(loggedStatus == client.ExportStatus);
#endif
        CHECK(!WkWdfResolve(&client, "ntoskrnl.exe", "WdfVersionBind", 0));
        CHECK(!WkWdfResolve(&client, "wdfldr.sys", NULL, 5));
        CHECK(!WkWdfResolve(&self, "wdfldr.sys", "WdfVersionBind", 0));   /* the loader never self-binds */
        CHECK(referenced == dereferenced && referenced >= 3);
    }

    /* Driver object absent: the service is started, then looked up again. */
    {
        WK_WDF_BIND client = {.IsKmdf = 1};
        ldrPresent = 0; loadMakesPresent = 1; loadAttempts = 0; loadStatus = STATUS_SUCCESS;
        CHECK(WkWdfResolve(&client, "wdfldr.sys", "WdfVersionBind", 0) == m + BIND_RVA);
        CHECK(loadAttempts == 1);
        ldrPresent = 0; loadStatus = STATUS_IMAGE_ALREADY_LOADED; loadAttempts = 0;
        CHECK(WkWdfResolve(&client, "wdfldr.sys", "WdfVersionBind", 0) == m + BIND_RVA);
        ldrPresent = 0; loadStatus = STATUS_UNSUCCESSFUL; loadAttempts = 0;
        CHECK(!WkWdfResolve(&client, "wdfldr.sys", "WdfVersionBind", 0));
        CHECK(loadAttempts == 1);
        ldrPresent = 0; loadStatus = STATUS_SUCCESS; loadMakesPresent = 0;
        CHECK(!WkWdfResolve(&client, "wdfldr.sys", "WdfVersionBind", 0)); /* still absent */
    }

    /* Named but unusable optional export: the load is refused. */
    free(extensions[0]); extensions[0] = NULL; free(m);
    f.initRva = EXPDIR + 4;  /* DllInitialize points inside the export directory */
    m = currentImage = build(&f);
    CHECK(WkWdfInitialize(&ldrObject, &path, m, SZ, &loader) == STATUS_INVALID_IMAGE_FORMAT);
    free(m);
    f.initRva = DLLINIT_RVA; f.withInit = 0; f.withUnload = 0;
    m = currentImage = build(&f);   /* neither export: nothing to call, still loads */
    free(extensions[0]); extensions[0] = NULL;
    CHECK(WkWdfInitialize(&ldrObject, &path, m, SZ, &loader) == STATUS_SUCCESS && loader);
    WkWdfAbort(loader);
    free(m);
    free(extensions[0]); extensions[0] = NULL;

    /* An image in a carrier (record 0127): the carrier's headers at its base, the image's own in a copy.
     * DllInitialize and the published exports are found through the copy. */
    {
        UCHAR head[0x200];
        WK_WDF_BIND client = {.IsKmdf = 1};
        f.withInit = 1; f.withUnload = 1;
        m = currentImage = build(&f);
        memcpy(head, m, sizeof(head));
        memset(m, 0, sizeof(head));                         /* other headers at the base */
        initCalls = 0;
        CHECK(WkWdfInitialize(&ldrObject, &path, m, SZ, &loader) == STATUS_SUCCESS && initCalls == 0);
        free(extensions[0]); extensions[0] = NULL;
        CHECK(WkWdfInitializeHeaders(&ldrObject, &path, m, head, sizeof(head), SZ, &loader) == STATUS_SUCCESS &&
              loader && initCalls == 1);
        WkWdfPublish(&ldrObject, loader);
        ldrPresent = 1;
        CHECK(WkWdfResolve(&client, "wdfldr.sys", "WdfVersionBind", 0) == m + BIND_RVA);
        free(m);
        free(extensions[0]); extensions[0] = NULL;
    }
}

#ifdef WK_WDF_NATIVE_ROUTE
static void testOwnRoute(void)
{
    WK_WDF_BIND client = {0}, library = {.MicrosoftLibrary = 1}, refused = {0}, fallback = {0};
    FIX fixture = {1, 0, 0, 0, 0, 0, "wdfldr.sys"};
    UCHAR *image = build(&fixture);
    chooseCalls = ownerCalls = 0;
    loadAttempts = referenced = 0;
    routePair = WK_WDF_OWN;
    WkWdfPrepare(&client, image, SZ);
    CHECK(client.IsKmdf && !client.IsLoader);
    CHECK(!WkWdfResolve(&client, "wdfldr.sys", NULL, 1));
    CHECK(!WkWdfResolve(&client, "other.sys", "WdfVersionBind", 0));
    CHECK(!chooseCalls);
    CHECK(WkWdfResolve(&client, "WDFLDR.SYS", "WdfVersionBind", 0) == &ownerExport);
    CHECK(!WkWdfResolve(&client, "wdfldr.sys", "MissingExport", 0));
    CHECK(client.RouteStatus == STATUS_SUCCESS && client.ExportStatus == STATUS_UNSUCCESSFUL);
    CHECK(WkWdfResolve(&client, "wdfldr.sys", "WdfVersionBind", 0) == &ownerExport);
    CHECK(client.RouteStatus == STATUS_SUCCESS && client.ExportStatus == STATUS_SUCCESS);
    CHECK(chooseCalls == 1 && ownerCalls == 3);
    CHECK(!WkWdfResolve(&library, "wdfldr.sys", "WdfVersionBind", 0));
    routeStatus = STATUS_OBJECT_NAME_NOT_FOUND;
    CHECK(!WkWdfResolve(&refused, "wdfldr.sys", "WdfVersionBind", 0));
    CHECK(!WkWdfResolve(&refused, "wdfldr.sys", "WdfVersionBind", 0));
    CHECK(chooseCalls == 3 && ownerCalls == 3 && !loadAttempts && !referenced);
    CHECK(strstr(logText, "boot pair refused"));
    routePair = WK_WDF_MICROSOFT;
    routeStatus = STATUS_SUCCESS;
    ldrPresent = loadMakesPresent = 0;
    loadStatus = STATUS_OBJECT_NAME_NOT_FOUND;
    WkWdfLogDecision(L"LoadOwner", STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!WkWdfResolve(&fallback, "wdfldr.sys", "WdfVersionBind", 0));
    CHECK(fallback.RouteStatus == STATUS_SUCCESS && fallback.ExportStatus == loadStatus);
    CHECK(loggedStatus == loadStatus && !strcmp(logText, "WkWdf: Microsoft export WdfVersionBind refused: 0xc0000034\n"));
    ldrPresent = 1;
    CHECK(!WkWdfResolve(&fallback, "wdfldr.sys", "WdfVersionBind", 0));
    CHECK(fallback.RouteStatus == STATUS_SUCCESS && fallback.ExportStatus == STATUS_IO_TIMEOUT);
    CHECK(loggedStatus == fallback.ExportStatus);
    free(image);
}

#ifndef _WIN64
static void testNativeMicrosoft(void)
{
    WK_WDF_BIND client = {0}, refused = {0};
    FIX fixture = {0, 0, 0, 1, 0, 0, NULL};
    UCHAR *image = build(&fixture);
    PVOID address = image;
    UNICODE_STRING step;
    static const char path[] = "\\SystemRoot\\System32\\drivers\\WdfLdr.sys";
    WK_WDF_MODULE *entry = moduleList.Modules;

    moduleQueries = moduleAllocations = moduleFrees = 0;
    moduleStatus = STATUS_SUCCESS;
    moduleList.NumberOfModules = 0;
    loadStatus = STATUS_UNSUCCESSFUL;
    nativeLibrary = 1;
    CHECK(resolveNativeWdfLdr("WdfVersionBind", &address) == loadStatus && !address);
    CHECK(!WkWdfResolve(&client, "wdfldr.sys", "WdfVersionBind", 0));
    CHECK(client.MicrosoftNative && client.RouteStatus == STATUS_SUCCESS && client.ExportStatus == loadStatus);
    CHECK(loggedStatus == client.ExportStatus);

    moduleList.NumberOfModules = 1;
    entry->ImageBase = image;
    entry->ImageSize = SZ;
    memcpy(entry->FullPathName, path, sizeof(path));
    entry->OffsetToFileName = (USHORT)(strrchr(path, '\\') + 1 - path);
    CHECK(WkWdfResolve(&client, "wdfldr.sys", "WdfVersionBind", 0) == image + BIND_RVA);
    CHECK(client.ExportStatus == STATUS_SUCCESS && client.RouteStatus == STATUS_SUCCESS);
    CHECK(!WkWdfResolve(&client, "wdfldr.sys", "MissingExport", 0));
    CHECK(client.ExportStatus == STATUS_PROCEDURE_NOT_FOUND && client.RouteStatus == STATUS_SUCCESS);
    RtlInitUnicodeString(&step, loggedStep);
    CHECK(wideIs(&step, L"ResolveMicrosoftExport") && loggedStatus == client.ExportStatus);

    microsoftStatus = STATUS_OBJECT_NAME_NOT_FOUND;
    CHECK(!WkWdfResolve(&refused, "wdfldr.sys", "WdfVersionBind", 0));
    CHECK(refused.RouteStatus == microsoftStatus && refused.ExportStatus == STATUS_SUCCESS);
    RtlInitUnicodeString(&step, loggedStep);
    CHECK(wideIs(&step, L"ReadMicrosoftLibrary") && loggedStatus == refused.RouteStatus);
    free(image);
}
#endif
#endif

static void testModuleResolve(void)
{
    static const char path[] = "\\SystemRoot\\System32\\drivers\\NDIS.SYS";
    static const char *reserved[] = { "NTOSKRNL.EXE", "HAL.DLL", "WdfLdr.Sys", "USBD.SYS" };
    FIX fixture = { 0, 0, 0, 1, 0, 0, NULL };
    WK_WDF_BIND bind = {.IsKmdf = 1};
    WK_WDF_MODULE *entry = moduleList.Modules;
    UCHAR *image = build(&fixture);
    const char *name = "WdfVersionBind";
    unsigned i;

    moduleList.NumberOfModules = 1;
    entry->ImageBase = image;
    entry->ImageSize = SZ;
    memcpy(entry->FullPathName, path, sizeof(path));
    entry->OffsetToFileName = (USHORT)(strrchr(path, '\\') + 1 - path);

    CHECK(WkWdfModuleResolve(&bind, "ndis.sys", NULL, 1) == NULL);
    bind.IsKmdf = 0;
    CHECK(WkWdfModuleResolve(&bind, "ndis.sys", name, 0) == NULL);
    bind.IsKmdf = 1;
    for (i = 0; i < sizeof(reserved) / sizeof(reserved[0]); ++i)
        CHECK(WkWdfModuleResolve(&bind, reserved[i], name, 0) == NULL);
    CHECK(moduleQueries == 0 && moduleAllocations == 0 && moduleFrees == 0);

    CHECK(WkWdfModuleResolve(&bind, "nDiS.sYs", name, 0) == image + BIND_RVA);
    CHECK(moduleAllocations == 1 && moduleFrees == 1);
    /* only NDIS.SYS is answered, without a query for any other module */
    CHECK(WkWdfModuleResolve(&bind, "absent.sys", name, 0) == NULL);
    CHECK(moduleAllocations == 1 && moduleFrees == 1);
    memcpy(entry->FullPathName + entry->OffsetToFileName, "other.sys", sizeof("other.sys"));
    CHECK(WkWdfModuleResolve(&bind, "other.sys", name, 0) == NULL);
    CHECK(moduleAllocations == 1 && moduleFrees == 1);
    /* NDIS.SYS asked while it is not loaded: queried, not found */
    CHECK(WkWdfModuleResolve(&bind, "ndis.sys", name, 0) == NULL);
    CHECK(moduleAllocations == 2 && moduleFrees == 2);
    memcpy(entry->FullPathName, path, sizeof(path));
    CHECK(WkWdfModuleResolve(&bind, "ndis.sys", "MissingExport", 0) == NULL);
    CHECK(moduleAllocations == 3 && moduleFrees == 3);
    moduleGrowths = 1;
    CHECK(WkWdfModuleResolve(&bind, "ndis.sys", name, 0) == image + BIND_RVA);
    CHECK(moduleAllocations == 5 && moduleFrees == 5 && moduleGrowths == 0);
    CHECK(moduleQuerySizes[3] == 16384 && moduleQuerySizes[4] == 32768);

    entry->OffsetToFileName = sizeof(entry->FullPathName);
    CHECK(WkWdfModuleResolve(&bind, "ndis.sys", name, 0) == NULL);
    CHECK(moduleAllocations == 6 && moduleFrees == 6);
    entry->OffsetToFileName = (USHORT)(strrchr(path, '\\') + 1 - path);
    moduleWindows2000 = 0;
    moduleList.NumberOfModules = 2;
    CHECK(WkWdfModuleResolve(&bind, "ndis.sys", name, 0) == NULL);
    CHECK(moduleAllocations == 7 && moduleFrees == 7);
    moduleList.NumberOfModules = 1;

    moduleStatus = STATUS_UNSUCCESSFUL;
    CHECK(WkWdfModuleResolve(&bind, "ndis.sys", name, 0) == NULL);
    CHECK(moduleAllocations == 8 && moduleFrees == 8);
    moduleStatus = STATUS_SUCCESS;
    moduleAllocFailSize = 16384;
    CHECK(WkWdfModuleResolve(&bind, "ndis.sys", name, 0) == NULL);
    CHECK(moduleQueries == 8 && moduleAllocations == 8 && moduleFrees == 8);

    moduleAllocFailSize = 49152;
    moduleRequired = 45057;
    CHECK(WkWdfModuleResolve(&bind, "ndis.sys", name, 0) == NULL);
    CHECK(moduleQueries == 9 && moduleAllocations == 9 && moduleFrees == 9);
    moduleAllocFailSize = 0;
    CHECK(WkWdfModuleResolve(&bind, "ndis.sys", name, 0) == image + BIND_RVA);
    CHECK(moduleQueries == 11 && moduleAllocations == 11 && moduleFrees == 11);
    CHECK(moduleQuerySizes[9] == 16384 && moduleQuerySizes[10] == 49152);

    moduleRequired = 1024 * 1024 + 1;
    CHECK(WkWdfModuleResolve(&bind, "ndis.sys", name, 0) == NULL);
    CHECK(moduleQueries == 12 && moduleAllocations == 12 && moduleFrees == 12);
    moduleRequired = 1024 * 1024;
    CHECK(WkWdfModuleResolve(&bind, "ndis.sys", name, 0) == image + BIND_RVA);
    CHECK(moduleQueries == 14 && moduleAllocations == 14 && moduleFrees == 14);
    CHECK(moduleQuerySizes[13] == 1024 * 1024);

    moduleRequired = 0;
    moduleWindows2000 = 1;
    moduleGrowths = 8;
    CHECK(WkWdfModuleResolve(&bind, "ndis.sys", name, 0) == NULL);
    CHECK(moduleQueries == 21 && moduleAllocations == 21 && moduleFrees == 21 && moduleGrowths == 1);
    CHECK(moduleQuerySizes[14] == 16384 && moduleQuerySizes[15] == 32768 &&
          moduleQuerySizes[16] == 65536 && moduleQuerySizes[17] == 131072 &&
          moduleQuerySizes[18] == 262144 && moduleQuerySizes[19] == 524288 &&
          moduleQuerySizes[20] == 1024 * 1024);
    free(image);
}

static void testRoutineAddress(void)
{
    UNICODE_STRING n;
    static const WCHAR ok[] = L"RtlGetVersion";
    static const WCHAR other[] = L"ZzNotThere";
    static const WCHAR wide[] = { 'R', 't', 'l', 0x100, 0 };
    static const WCHAR below[] = L"AaaaNotAskedBelowFirst";

    n.Buffer = (PWSTR)ok; n.Length = sizeof(ok) - 2; n.MaximumLength = sizeof(ok);
    systemAnswer = &systemAnswer; systemCalls = fallbackCalls = 0;
    CHECK(WkWdfRoutineAddress(&n, systemLookup, fallback) == &systemAnswer);
    CHECK(systemCalls == 1 && fallbackCalls == 0);                /* the system answers first */
    systemAnswer = NULL;
    CHECK(WkWdfRoutineAddress(&n, systemLookup, fallback) == &fallbackToken);
    CHECK(WkWdfRoutineAddress(&n, systemLookup, NULL) == NULL);
    n.Buffer = (PWSTR)other; n.Length = sizeof(other) - 2;
    CHECK(WkWdfRoutineAddress(&n, systemLookup, fallback) == NULL);  /* Windows 8 names stay NULL */
    n.Buffer = (PWSTR)wide; n.Length = sizeof(wide) - 2;
    CHECK(WkWdfRoutineAddress(&n, systemLookup, fallback) == NULL);
    n.Buffer = (PWSTR)ok; n.Length = 3;
    CHECK(WkWdfRoutineAddress(&n, systemLookup, fallback) == NULL);  /* odd byte length */
    n.Length = 0;
    CHECK(WkWdfRoutineAddress(&n, systemLookup, fallback) == NULL);
    CHECK(WkWdfRoutineAddress(NULL, systemLookup, fallback) == NULL);
    n.Buffer = NULL; n.Length = 4;
    CHECK(WkWdfRoutineAddress(&n, systemLookup, fallback) == NULL);
    /* A name sorting below the legacy lookup's first export is never asked. */
    n.Buffer = (PWSTR)below; n.Length = sizeof(below) - 2;
    systemCalls = 0; systemAnswer = &systemAnswer;
    CHECK(WkWdfRoutineAddress(&n, systemLookup, NULL) == NULL && systemCalls == 0);
}

static void testDbgPrintEx(void)
{
    ULONG r;
    dbgCalls = 0; logText[0] = 0;
    r = WkWdfDbgPrintEx(77, 0, "error %d\n", 7);
    CHECK(r == 1 && dbgCalls == 1 && !strcmp(logText, "error 7\n"));
    dbgCalls = 0;
    CHECK(WkWdfDbgPrintEx(77, 1, "warning\n") == 0);            /* bit number 1: not printed */
    CHECK(WkWdfDbgPrintEx(77, 3, "info\n") == 0);
    CHECK(WkWdfDbgPrintEx(77, 31, "trace\n") == 0);
    CHECK(dbgCalls == 0);
    CHECK(WkWdfDbgPrintEx(77, 0xffffffffUL, "mask all\n") == 1); /* mask with bit 0 */
    CHECK(dbgCalls == 1);
    CHECK(WkWdfDbgPrintEx(77, 0x80000000UL, "mask other\n") == 0);
    CHECK(WkWdfDbgPrintEx(77, 32, "mask 32\n") == 0);
    CHECK(dbgCalls == 1);
    CHECK(WkWdfDbgPrintEx(77, 33, "mask 33\n") == 1);
    CHECK(dbgCalls == 2);
}

int main(void)
{
    testExports();
    testOwnerNativeExports();
    testOwnerForwarderLimit();
    testPrepare();
    testLoaderLifecycle();
#ifdef WK_WDF_NATIVE_ROUTE
    testOwnRoute();
#endif
    testModuleResolve();
#if defined(WK_WDF_NATIVE_ROUTE) && !defined(_WIN64)
    testNativeMicrosoft();
#endif
    testRoutineAddress();
    testDbgPrintEx();
    printf("%u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
