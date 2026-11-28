/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "../kernel/ks_avstream_bind.h"

/* Use the loader's x86 PE layouts with host-sized C pointers. */
typedef uint8_t UCHAR, BOOLEAN, KIRQL, *PUCHAR;
typedef uint16_t USHORT;
typedef uint32_t ULONG, *PULONG;
typedef int32_t LONG, NTSTATUS;
typedef uintptr_t ULONG_PTR;
typedef void *PVOID;
typedef const struct _UNICODE_STRING *PCUNICODE_STRING;

#define WK_PE_HOST_TEST
#include "../kernel/wkpe.h"
#define TRUE 1
#define FALSE 0
#define STATUS_SUCCESS 0
#define STATUS_PROCEDURE_NOT_FOUND ((NTSTATUS)0xc000007a)
#define NT_SUCCESS(status) ((status) >= 0)
#define WhStrICmp strcasecmp

typedef struct {
    char Name[64];
    PUCHAR Base;
    BOOLEAN Hosted, Pinned, WorkUnknown;
    USHORT Level;
    UCHAR Why;
} WH_MODULE;

static WH_MODULE loadedKs = { .Name = "ks.sys" };
static unsigned moduleLookups, exportLookups, tableLookups;
static char diagnosis[128];
static const ULONG ksAddress = 0x12345678;
static const ULONG initializeAddress = 0x23456789;

static WH_MODULE *WhFindModule(const char *name)
{
    assert(!WhStrICmp(name, loadedKs.Name));
    ++moduleLookups;
    return &loadedKs;
}

static PVOID WhModuleExport(WH_MODULE *module, const char *name, USHORT ordinal, BOOLEAN byOrdinal)
{
    (void)ordinal;
    assert(module == &loadedKs && !byOrdinal && !strcmp(name, "KsStreamPointerClone"));
    ++exportLookups;
    return (PVOID)(ULONG_PTR)ksAddress;
}

static PVOID WhResolveImport(const char *dll, const char *name)
{
    assert(!WhStrICmp(dll, "ks.sys"));
    ++tableLookups;
    if (!strcmp(name, "KsInitializeDriver"))
        return (PVOID)(ULONG_PTR)initializeAddress;
    assert(!strcmp(name, "KsCreatePin"));
    return (PVOID)(ULONG_PTR)ksAddress;
}

static PVOID WhPortWrap(const char *name, PVOID address)
{
    (void)name;
    return address;
}

static void WhLog(const char *format, ...)
{
    va_list args;
    int written;
    assert(!diagnosis[0]);
    va_start(args, format);
    written = vsnprintf(diagnosis, sizeof(diagnosis), format, args);
    va_end(args);
    assert(written > 0 && (size_t)written < sizeof(diagnosis));
}

/* Other modules and NT-specific import substitutions are outside this fixture. */
PVOID WhNdisLookup(const char *name) { (void)name; abort(); }
static PVOID WhLevelRoutine(unsigned level) { (void)level; abort(); }
static PVOID WhSehRoutine(const char *name) { (void)name; abort(); }
static void WhStreamProbeAndLock(void) { abort(); }
static unsigned WhGlobalLock;
static void KeAcquireSpinLock(unsigned *lock, KIRQL *old) { (void)lock; (void)old; abort(); }
static void KeReleaseSpinLock(unsigned *lock, KIRQL old) { (void)lock; (void)old; abort(); }
static NTSTATUS loadDependency(const char *dll, PCUNICODE_STRING path, BOOLEAN driversFirst)
{
    (void)dll;
    (void)path;
    (void)driversFirst;
    abort();
}

/* Compile the production linker over the fake module lookups and log. */
#define WH_LINK_HOST_TEST
#include "../host/hload.c"

typedef struct {
    IMAGE_NT_HEADERS nt;
    IMAGE_IMPORT_DESCRIPTOR imports[2];
    ULONG lookup[3], iat[3];
    char dll[sizeof("KS.SYS")];
    struct {
        USHORT hint;
        char name[sizeof("KsStreamPointerClone")];
    } deferred;
    struct {
        USHORT hint;
        char name[sizeof("KsCreatePin")];
    } legacy;
    struct {
        USHORT hint;
        char name[sizeof("KsInitializeDriver")];
    } implemented;
} TEST_IMAGE;

static void checkLink(void)
{
    TEST_IMAGE image = {
        .imports = {{
            .OriginalFirstThunk = offsetof(TEST_IMAGE, lookup),
            .Name = offsetof(TEST_IMAGE, dll),
            .FirstThunk = offsetof(TEST_IMAGE, iat),
        }},
        .lookup = {offsetof(TEST_IMAGE, deferred), offsetof(TEST_IMAGE, legacy)},
        .iat = {offsetof(TEST_IMAGE, deferred), offsetof(TEST_IMAGE, legacy)},
        .dll = "KS.SYS",
        .deferred = { .name = "KsStreamPointerClone" },
        .legacy = { .name = "KsCreatePin" },
        .implemented = { .name = "KsInitializeDriver" },
    };
    WH_MODULE driver = { .Name = "camera.sys", .Base = (PUCHAR)&image };
    PIMAGE_DATA_DIRECTORY dir = &image.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    dir->VirtualAddress = offsetof(TEST_IMAGE, imports);
    dir->Size = sizeof(image.imports);

    /* The deferred import is the sole miss. The linker diagnoses it, keeps
     * its IAT slot untouched, and continues to resolve the legacy import. */
    assert(link(&driver, &image.nt, NULL) == STATUS_PROCEDURE_NOT_FOUND);
    assert(!strcmp(diagnosis, "host: camera.sys: unavailable KS.SYS!KsStreamPointerClone (AVStream step 3)\n"));
    assert(image.iat[0] == offsetof(TEST_IMAGE, deferred) && image.iat[1] == ksAddress);
    assert(!moduleLookups && !exportLookups && tableLookups == 1);

    /* With only the legacy import, the same table links and logs no error. */
    image.lookup[0] = offsetof(TEST_IMAGE, legacy);
    image.lookup[1] = 0;
    diagnosis[0] = 0;
    assert(link(&driver, &image.nt, NULL) == STATUS_SUCCESS);
    assert(image.iat[0] == ksAddress && !diagnosis[0]);
    assert(!moduleLookups && !exportLookups && tableLookups == 2);

    /* Replacing the deferred import with a step 2 name binds both imports. */
    image.lookup[0] = image.iat[0] = offsetof(TEST_IMAGE, implemented);
    image.lookup[1] = image.iat[1] = offsetof(TEST_IMAGE, legacy);
    assert(link(&driver, &image.nt, NULL) == STATUS_SUCCESS);
    assert(image.iat[0] == initializeAddress && image.iat[1] == ksAddress && !diagnosis[0]);
    assert(!moduleLookups && !exportLookups && tableLookups == 4);
}

int main(void)
{
    assert(WkAvsDeferredStep("KsInitializeDriver") == 0);
    assert(WkAvsDeferredStep("KsGetObjectFromFileObject") == 0);
    assert(WkAvsDeferredStep("_KsEdit") == 0);
    assert(WkAvsDeferredStep("KsStreamPointerAdvanceOffsetsAndUnlock") == 3);
    assert(WkAvsDeferredStep("KsPinGetReferenceClockInterface") == 3);
    assert(WkAvsDeferredStep("KsCreatePin") == 0);
    assert(WkAvsDeferredStep("KsInitialize") == 0);
    assert(WkAvsDeferredStep("KsInitializeDriverEx") == 0);
    assert(WkAvsDeferredStep("ksInitializeDriver") == 0);
    assert(WkAvsDeferredStep("KsEdit") == 0);
    assert(WkAvsDeferredStep("") == 0);
#define WK_AVS_AVAILABLE_2 0
#define WK_AVS_AVAILABLE_3 3
#define WK_AVS_EXPORT(owner, step, name, bytes, type, args, failure) \
    assert(WkAvsDeferredStep(#name) == WK_AVS_AVAILABLE_##step);
#include "../kernel/ks_avstream_exports.inc"
#undef WK_AVS_EXPORT
    checkLink();
    puts("avstream_bind_test: exact names, step 3 refusal, and step 2 and legacy binding passed");
    return 0;
}
