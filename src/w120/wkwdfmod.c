/* Adopted KMDF module binding and kernel lookup.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WKWDF_TEST
#include "../qa/wks600stub_host.h"
#ifndef __cdecl
#define __cdecl
#endif
#else
#include <ntddk.h>
#endif
#include <stdarg.h>
#include "wkwdfmod.h"
#include "../kernel/wkw120ask.h"

#ifdef WKWDF_TEST
/* The fixture maps callable exports to host functions without executable data. */
PVOID WkWdfTestCallable(PVOID address);
#define callable(address) WkWdfTestCallable(address)
#else
#define callable(address) (address)
/* These two object-manager exports are present in every target catalog.
 * The DDK does not publish a named driver-object lookup. The common
 * object is needed because WdfLdr and its clients can use different stubs. */
extern NTSYSAPI POBJECT_TYPE *IoDriverObjectType;
NTSYSAPI NTSTATUS NTAPI ObReferenceObjectByName(PUNICODE_STRING, ULONG,
    PACCESS_STATE, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE, PVOID, PVOID *);
NTSYSAPI NTSTATUS NTAPI ZwLoadDriver(PUNICODE_STRING);
/* The DDK does not publish the loaded-module query. The binder needs it
 * for imports from already loaded drivers outside the stub's tables. */
NTSYSAPI NTSTATUS NTAPI ZwQuerySystemInformation(ULONG, PVOID, ULONG, PULONG);
int __cdecl _vsnprintf(char *, size_t, const char *, va_list);
#endif

static int inside(SIZE_T offset, SIZE_T bytes, SIZE_T size)
{
    return offset <= size && bytes <= size - offset;
}

static unsigned read16(const UCHAR *p)
{
    return p[0] | (unsigned)p[1] << 8;
}

static ULONG read32(const UCHAR *p)
{
    return read16(p) | (ULONG)read16(p + 2) << 16;
}

/* Microsoft PE Format, "Optional Header Data Directories". The image is
 * already mapped, so directory addresses are RVAs, including on PE32+. The
 * headers are read from head (headSize bytes): the image's own, or, for an
 * image placed in a carrier whose headers are the carrier's (design record
 * 0127, section 4.1), a copy of the image's. */
static const UCHAR *directory(const UCHAR *image, const UCHAR *head, SIZE_T headSize, SIZE_T size, unsigned index,
                              SIZE_T *bytes)
{
    SIZE_T pe, opt, optSize, dirs, rva;
    unsigned magic;

    *bytes = 0;
    if (headSize > size) headSize = size;
    if (!image || !head || headSize < 0x40 || read16(head) != 0x5a4d) return NULL;
    pe = read32(head + 0x3c);
    if (!inside(pe, 24, headSize) || read32(head + pe) != 0x4550) return NULL;
    opt = pe + 24;
    optSize = read16(head + pe + 20);
    if (optSize < 2 || !inside(opt, optSize, headSize)) return NULL;
    magic = read16(head + opt);
    if (magic == 0x10b) dirs = 96;
    else if (magic == 0x20b) dirs = 112;
    else return NULL;
    if (!inside(dirs, 8 * (index + 1), optSize) ||
        read32(head + opt + dirs - 4) <= index) return NULL;
    rva = read32(head + opt + dirs + 8 * index);
    *bytes = read32(head + opt + dirs + 8 * index + 4);
    return rva && inside(rva, *bytes, size) ? image + rva : NULL;
}

static unsigned lowerAscii(unsigned c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static int matches(const UCHAR *image, SIZE_T size, SIZE_T at, const char *name, int fold)
{
    unsigned a, b;
    while (at < size) {
        a = image[at++];
        b = (unsigned char)*name++;
        if (fold) { a = lowerAscii(a); b = lowerAscii(b); }
        if (a != b) return 0;
        if (!a) return 1;
    }
    return 0;
}

static const char loaderModule[] = "wdfldr.sys";

static int isLoaderModule(const char *module)
{
    unsigned i;
    for (i = 0; i < sizeof(loaderModule); ++i)
        if (lowerAscii((unsigned char)module[i]) != (unsigned char)loaderModule[i])
            return 0;
    return 1;
}

/* Distinguish a missing optional initializer from a named invalid export. */
static PVOID lookupExport(const UCHAR *image, const UCHAR *head, SIZE_T headSize, SIZE_T size, const char *name,
                          int *named, const char **forwarder)
{
    const UCHAR *exports;
    SIZE_T bytes, funcs, names, ords, funcCount, nameCount, index;

    *named = 0;
    if (forwarder) *forwarder = NULL;
    if (!name || !*name) return NULL;
    exports = directory(image, head, headSize, size, 0, &bytes);
    if (!exports || bytes < 40) return NULL;
    funcCount = read32(exports + 20);
    nameCount = read32(exports + 24);
    funcs = read32(exports + 28);
    names = read32(exports + 32);
    ords = read32(exports + 36);
    if (!funcs || !names || !ords || funcCount > size / 4 || nameCount > size / 4 ||
        !inside(funcs, 4 * funcCount, size) || !inside(names, 4 * nameCount, size) ||
        !inside(ords, 2 * nameCount, size)) return NULL;
    for (index = 0; index < nameCount; ++index) {
        SIZE_T text = read32(image + names + 4 * index);
        SIZE_T ordinal, rva, start = (SIZE_T)(exports - image);
        if (!text || !matches(image, size, text, name, 0)) continue;
        *named = 1;
        ordinal = read16(image + ords + 2 * index);
        if (ordinal >= funcCount) return NULL;
        rva = read32(image + funcs + 4 * ordinal);
        if (!rva || rva >= size) return NULL;
        if (rva >= start && rva - start < bytes) {
            SIZE_T end = start + bytes, at;
            if (!forwarder) return NULL;
            for (at = rva; at < end; ++at)
                if (!image[at]) {
                    *forwarder = (const char *)(image + rva);
                    break;
                }
            return NULL;
        }
        return (PVOID)(image + rva);
    }
    return NULL;
}

PVOID WkWdfImageExport(const UCHAR *image, SIZE_T size, const char *name)
{
    return WkWdfImageExportHeaders(image, image, size, size, name);
}

PVOID WkWdfImageExportHeaders(const UCHAR *image, const UCHAR *headers, SIZE_T headerSize,
                             SIZE_T size, const char *name)
{
    int named;
    return lookupExport(image, headers, headerSize, size, name, &named, NULL);
}

static const char *forwardedName(const char *forwarder, const char *prefix)
{
    while (*prefix)
        if (lowerAscii((unsigned char)*forwarder++) != lowerAscii((unsigned char)*prefix++))
            return NULL;
    return forwarder;
}

PVOID WkWdfOwnerNativeExport(const WK_WDF_MODULE_IMAGE *kernel, const WK_WDF_MODULE_IMAGE *hal,
                            int fromHal, const char *name)
{
    const WK_WDF_MODULE_IMAGE *module = fromHal ? hal : kernel;
    unsigned hops;
    int named;

    for (hops = 0; ; ++hops) {
        const char *forwarder, *p;
        PVOID address;

        if (!module->Base || !module->Size) return NULL;
        address = lookupExport(module->Base, module->Base, module->Size, module->Size,
                               name, &named, &forwarder);
        /* Permit eight hops ending in a direct export. Cycles exhaust the same bound. */
        if (!forwarder || hops == 8) return address;
        name = forwardedName(forwarder, "ntoskrnl.");
        module = kernel;
        if (!name) {
            name = forwardedName(forwarder, "hal.");
            module = hal;
        }
        if (!name || !*name || *name == '#') return NULL;
        for (p = name; *p; ++p)
            if ((unsigned char)*p <= ' ' || (unsigned char)*p > '~') return NULL;
    }
}

/* SystemModuleInformation (class 11) returns an ULONG count followed by
 * RTL_PROCESS_MODULE_INFORMATION entries. Natural pointer alignment puts
 * the first entry at offset 4 on x86 and 8 on x64. */
typedef struct {
    PVOID Section, MappedBase, ImageBase;
    ULONG ImageSize, Flags;
    USHORT LoadOrderIndex, InitOrderIndex, LoadCount, OffsetToFileName;
    UCHAR FullPathName[256];
} WK_WDF_MODULE;

typedef struct {
    ULONG NumberOfModules;
    WK_WDF_MODULE Modules[1];
} WK_WDF_MODULE_LIST;

#define WK_WDF_SYSTEM_MODULE_INFORMATION 11
#define WK_WDF_MODULE_GRANULARITY 4096UL
#define WK_WDF_MODULE_INITIAL_SIZE (16UL * 1024)
#define WK_WDF_MODULE_MAX_SIZE (1024UL * 1024)
#define WK_WDF_MODULE_TAG 0x6d446b57UL /* WkDm */

/* Called from DriverEntry at PASSIVE_LEVEL. The snapshot does not pin the
 * provider, so only NDIS.SYS is answered: the system loads it at start and
 * never unloads it (record 0099, item 3a). Any other module stays
 * unresolved and the load is refused. */
PVOID WkWdfSystemModule(const char *module, PULONG imageSize)
{
    const ULONG header = FIELD_OFFSET(WK_WDF_MODULE_LIST, Modules);
    WK_WDF_MODULE_LIST *list;
    ULONG size = WK_WDF_MODULE_INITIAL_SIZE, needed, i;
    unsigned attempt;
    NTSTATUS status;
    PVOID address = NULL;

    *imageSize = 0;

    /* Windows 2000 writes the module count before checking the length and
     * answers a mismatch without the needed size: doubling from 16 KB reaches
     * the 1 MB bound in seven queries. */
    for (attempt = 0; attempt < 8; ++attempt) {
        needed = 0;
        list = ExAllocatePoolWithTag(NonPagedPool, size, WK_WDF_MODULE_TAG);
        if (!list) return NULL;
        status = ZwQuerySystemInformation(WK_WDF_SYSTEM_MODULE_INFORMATION, list, size, &needed);
        if (NT_SUCCESS(status)) {
            if (!needed) needed = size;
            if (needed >= header && needed <= size &&
                list->NumberOfModules <= (needed - header) / sizeof(*list->Modules)) {
                for (i = 0; i < list->NumberOfModules; ++i) {
                    const WK_WDF_MODULE *entry = &list->Modules[i];
                    unsigned offset = entry->OffsetToFileName;
                    /* The kernel heads the list, even when booted with a
                     * different kernel file name (records 0024 and 0124). */
                    if (module && (offset >= sizeof(entry->FullPathName) ||
                        (offset && entry->FullPathName[offset - 1] != '\\') ||
                        !matches(entry->FullPathName, sizeof(entry->FullPathName), offset, module, 1)))
                        continue;
                    if (!module && i != 0) break;
                    address = entry->ImageBase;
                    *imageSize = entry->ImageSize;
                    break;
                }
            }
        }
        ExFreePool(list);
        if (status != STATUS_INFO_LENGTH_MISMATCH || size == WK_WDF_MODULE_MAX_SIZE ||
            needed > WK_WDF_MODULE_MAX_SIZE) break;
        size *= 2;
        if (size > WK_WDF_MODULE_MAX_SIZE) size = WK_WDF_MODULE_MAX_SIZE;
        needed = (needed + WK_WDF_MODULE_GRANULARITY - 1) & ~(WK_WDF_MODULE_GRANULARITY - 1);
        if (needed > size) size = needed;
    }
    return address;
}

PVOID WkWdfModuleResolve(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    WK_WDF_BIND *bind = context;
    ULONG bytes;
    PVOID image;
    if (!bind->IsKmdf || !name || ordinal ||
        !matches((const UCHAR *)"ndis.sys", sizeof("ndis.sys"), 0, module, 1)) return NULL;
    image = WkWdfSystemModule(module, &bytes);
    return image ? WkWdfImageExport(image, bytes, name) : NULL;
}

void WkWdfPrepare(void *context, const unsigned char *image, unsigned long size)
{
    WK_WDF_BIND *bind = context;
    const UCHAR *imports;
    SIZE_T bytes, at;

    bind->IsLoader = WkWdfImageExport(image, size, "WdfVersionBind") != NULL;
    bind->IsKmdf = bind->IsLoader;
    imports = directory(image, image, size, size, 1, &bytes);
    if (bind->IsKmdf || !imports) return;
    for (at = 0; inside(at, 20, bytes); at += 20) {
        SIZE_T text = read32(imports + at + 12);
        if (!text) return;
        if (matches(image, size, text, loaderModule, 1)) {
            bind->IsKmdf = 1;
            return;
        }
    }
}

/* Export-driver ABI, as measured in KMDF 1.11.9200 WdfLdr. */
typedef NTSTATUS (NTAPI *DLL_INITIALIZE)(PUNICODE_STRING);
typedef NTSTATUS (NTAPI *DLL_UNLOAD)(VOID);

struct WK_WDF_LOADER {
    const UCHAR *Image;
    const UCHAR *Headers;           /* the image's headers: Image, or a copy for an image in a carrier */
    ULONG HeaderSize;
    ULONG Size;
    DLL_UNLOAD Abort;
    LONG volatile Ready;
};

/* ClientIdentificationAddress is compared as an opaque key by the I/O
 * manager. An address in a stub would differ between L and U. */
#define WK_WDF_LOADER_KEY ((PVOID)(ULONG_PTR)0x5744464cUL)

NTSTATUS WkWdfInitialize(PDRIVER_OBJECT driver, PUNICODE_STRING path, const UCHAR *image,
                        ULONG size, WK_WDF_LOADER **loader)
{
    return WkWdfInitializeHeaders(driver, path, image, image, size, size, loader);
}

NTSTATUS WkWdfInitializeHeaders(PDRIVER_OBJECT driver, PUNICODE_STRING path, const UCHAR *image,
                               const UCHAR *headers, ULONG headerSize, ULONG size, WK_WDF_LOADER **loader)
{
    DLL_INITIALIZE init;
    DLL_UNLOAD unload;
    PVOID address;
    int named;
    NTSTATUS status;
    PVOID extension;
    WK_WDF_LOADER *record;

    *loader = NULL;
    address = lookupExport(image, headers, headerSize, size, "DllInitialize", &named, NULL);
    if (named && !address) return STATUS_INVALID_IMAGE_FORMAT;
    init = (DLL_INITIALIZE)callable(address);
    address = lookupExport(image, headers, headerSize, size, "DllUnload", &named, NULL);
    if (named && !address) return STATUS_INVALID_IMAGE_FORMAT;
    unload = (DLL_UNLOAD)callable(address);
    status = IoAllocateDriverObjectExtension(driver, WK_WDF_LOADER_KEY,
                                              sizeof(*record), &extension);
    if (!NT_SUCCESS(status)) return status;
    record = extension;
    record->Ready = 0;
    record->Abort = NULL;
    record->Image = image;
    record->Headers = headers;
    record->HeaderSize = headerSize;
    record->Size = size;
    if (init) {
        status = init(path);
        if (!NT_SUCCESS(status)) {
            record->Image = NULL;
            record->Headers = NULL;
            record->Size = 0;
            DbgPrint("WkWdf: DllInitialize failed: 0x%08lx\n", (unsigned long)status);
            return status;
        }
        record->Abort = unload;
    }
    *loader = record;
    return STATUS_SUCCESS;
}

void WkWdfPublish(PDRIVER_OBJECT driver, WK_WDF_LOADER *loader)
{
    /* The native loader tracks dependent IATs. These manual bindings have
     * no native dependency count, and a driver object reference does not
     * pin a private mapping. Keep WdfLdr resident once it can be imported. */
    driver->DriverUnload = NULL;
    InterlockedIncrement((PLONG)&loader->Ready);
}

void WkWdfAbort(WK_WDF_LOADER *loader)
{
    if (loader->Abort) {
        NTSTATUS status = loader->Abort();
        if (!NT_SUCCESS(status))
            DbgPrint("WkWdf: DllUnload failed: 0x%08lx\n", (unsigned long)status);
    }
    loader->Abort = NULL;
    loader->Image = NULL;
    loader->Headers = NULL;
    loader->Size = 0;
}

static NTSTATUS referenceLoader(PUNICODE_STRING name, PVOID *object)
{
    return ObReferenceObjectByName(name, OBJ_CASE_INSENSITIVE, NULL, 0,
                                   *IoDriverObjectType, KernelMode, NULL, object);
}

#define WK_WDF_READY_POLLS 100   /* 10 seconds */

#if defined(WK_WDF_NATIVE_ROUTE) && !defined(_WIN64)
static NTSTATUS microsoftNative(BOOLEAN *native)
{
    HANDLE key;
    WCHAR path[260];
    ULONG bytes, start, i;
    NTSTATUS status = WkWdfOpenKey(NULL, WK_WDFLDR_SERVICES L"Wdf01000", KEY_READ, &key);
    if (!NT_SUCCESS(status)) return status;
    status = WkWdfReadValue(key, L"ImagePath", REG_SZ, path, sizeof(path), &bytes);
    if (status == STATUS_INVALID_PARAMETER)
        status = WkWdfReadValue(key, L"ImagePath", REG_EXPAND_SZ, path, sizeof(path), &bytes);
    ZwClose(key);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) {
        /* The native service's default image is System32\\Drivers\\Wdf01000.sys. */
        *native = TRUE;
        return STATUS_SUCCESS;
    }
    if (!NT_SUCCESS(status)) return status;
    if (bytes < sizeof(WCHAR) || bytes % sizeof(WCHAR)) return STATUS_INVALID_PARAMETER;
    bytes /= sizeof(WCHAR);
    if (path[bytes - 1]) return STATUS_INVALID_PARAMETER;
    start = 0;
    for (i = 0; i + 1 < bytes; ++i) {
        if (!path[i]) return STATUS_INVALID_PARAMETER;
        if (path[i] == L'\\') start = i + 1;
    }
    *native = (BOOLEAN)WkWdfRouteEqual(path + start, bytes - start, sizeof(WCHAR), "wdf01000.sys");
    return STATUS_SUCCESS;
}

static NTSTATUS resolveNativeWdfLdr(PCSTR name, PVOID *address)
{
    ULONG bytes;
    PVOID image = WkWdfSystemModule(loaderModule, &bytes);

    *address = NULL;
    if (!image) {
        UNICODE_STRING path;
        NTSTATUS status;
        /* The native library imports WdfLdr. Never use this loader for
         * an own session or when Wdf01000 is an adopted role copy. */
        RtlInitUnicodeString(&path, WK_WDFLDR_SERVICES L"Wdf01000");
        status = ZwLoadDriver(&path);
        if (!NT_SUCCESS(status) && status != STATUS_IMAGE_ALREADY_LOADED) return status;
        image = WkWdfSystemModule(loaderModule, &bytes);
    }
    *address = image ? WkWdfImageExport(image, bytes, name) : NULL;
    return *address ? STATUS_SUCCESS : STATUS_PROCEDURE_NOT_FOUND;
}
#endif

PVOID WkWdfResolve(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    WK_WDF_BIND *bind = context;
    UNICODE_STRING path;
    PVOID object, address = NULL;
    NTSTATUS status;
    WK_WDF_LOADER *loader;
    LARGE_INTEGER delay;
    unsigned polls;

    if (!name || ordinal || !isLoaderModule(module) || bind->IsLoader) return NULL;
#ifdef WK_WDF_NATIVE_ROUTE
    bind->ExportStatus = STATUS_SUCCESS;
    if (!bind->Pair && NT_SUCCESS(bind->RouteStatus)) {
        bind->RouteStatus = WkWdfChoosePair(&bind->Pair, &bind->Owner);
#ifndef _WIN64
        if (NT_SUCCESS(bind->RouteStatus) && bind->Pair == WK_WDF_MICROSOFT) {
            bind->RouteStatus = microsoftNative(&bind->MicrosoftNative);
            if (!NT_SUCCESS(bind->RouteStatus))
                WkWdfLogDecision(L"ReadMicrosoftLibrary", bind->RouteStatus);
        }
#endif
    }
    if (!NT_SUCCESS(bind->RouteStatus)) {
        DbgPrint("WkWdf: boot pair refused: 0x%08lx\n", (ULONG)bind->RouteStatus);
        return NULL;
    }
    if (bind->Pair == WK_WDF_OWN) {
        if (bind->MicrosoftLibrary) {
            bind->RouteStatus = STATUS_INVALID_DEVICE_STATE;
            WkWdfLogDecision(L"MicrosoftLibraryOnOwnBoot", bind->RouteStatus);
            return NULL;
        }
        status = bind->Owner.ResolveWdfLdrExport(name, &address);
        if (!NT_SUCCESS(status)) {
            bind->ExportStatus = status;
            WkWdfLogDecision(L"ResolveOwnExport", status);
            DbgPrint("WkWdf: own export %s refused: 0x%08lx\n", name, (ULONG)status);
        }
        return NT_SUCCESS(status) ? address : NULL;
    }
#ifndef _WIN64
    if (bind->MicrosoftNative) {
        status = resolveNativeWdfLdr(name, &address);
        goto loaderResult;
    }
#endif
#endif
    RtlInitUnicodeString(&path, L"\\Driver\\WdfLdr");
    status = referenceLoader(&path, &object);
    if (status == STATUS_OBJECT_NAME_NOT_FOUND) {
        UNICODE_STRING service;
        RtlInitUnicodeString(&service,
            L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\WdfLdr");
        status = ZwLoadDriver(&service);
        if (!NT_SUCCESS(status) && status != STATUS_IMAGE_ALREADY_LOADED) goto loaderResult;
        status = referenceLoader(&path, &object);
    }
    if (!NT_SUCCESS(status)) goto loaderResult;
    /* Another stub may still be in the loader's DllInitialize or DriverEntry
     * (a concurrent first bind): wait a bounded time for its publication. The
     * reference keeps the driver object, and so the record, meanwhile. */
    for (polls = 0; ; ++polls) {
        loader = IoGetDriverObjectExtension(object, WK_WDF_LOADER_KEY);
        if (loader && InterlockedCompareExchange((PLONG)&loader->Ready, 0, 0)) {
            int named;
            status = STATUS_PROCEDURE_NOT_FOUND;
            address = lookupExport(loader->Image, loader->Headers, loader->HeaderSize, loader->Size, name, &named, NULL);
            break;
        }
        if (polls == WK_WDF_READY_POLLS) {
            status = STATUS_IO_TIMEOUT;
            break;
        }
        delay.QuadPart = -1000000;   /* 100 ms */
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
    ObDereferenceObject(object);
loaderResult:
#ifdef WK_WDF_NATIVE_ROUTE
    if (!address) {
        bind->ExportStatus = status;
        WkWdfLogDecision(L"ResolveMicrosoftExport", status);
        DbgPrint("WkWdf: Microsoft export %s refused: 0x%08lx\n", name, (ULONG)status);
    }
#endif
    return address;
}

PVOID WkWdfRoutineAddress(PUNICODE_STRING name, WK_WDF_SYSTEM_LOOKUP system,
                          WK_WDF_FALLBACK fallback)
{
    char ansi[128];
    unsigned i, count;
    PVOID address;

    if (!name || !name->Buffer || name->Length % sizeof(WCHAR)) return NULL;
    count = name->Length / sizeof(WCHAR);
    if (!count) return NULL;
    /* The legacy lookup can fault when an absent name sorts below its
     * first export. The same catalog guard protects static imports. */
    address = WkW120MayAsk(name->Buffer, count, sizeof(WCHAR)) ? system(name) : NULL;
    if (address || !fallback || count >= sizeof(ansi)) return address;
    for (i = 0; i < count; ++i) {
        WCHAR c = name->Buffer[i];
        if (!c || c > 0x7f) return NULL;
        ansi[i] = (char)c;
    }
    ansi[count] = 0;
    return fallback(ansi);
}

ULONG __cdecl WkWdfDbgPrintEx(ULONG component, ULONG level, const char *format, ...)
{
    char message[512];
    va_list args;
    (void)component;
    /* Microsoft DbgPrintEx uses a bit number below 32 and a mask above it.
     * Windows 2000 has DbgPrint but no per-component debug filter. */
    if (level < 32 ? level != 0 : !(level & 1)) return STATUS_SUCCESS;
    message[0] = 0;
    va_start(args, format);
    _vsnprintf(message, sizeof(message) - 1, format, args);
    va_end(args);
    message[sizeof(message) - 1] = 0;
    DbgPrint("%s", message);
    return 1;
}
