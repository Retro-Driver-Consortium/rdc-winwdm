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
static const ULONG streamAddress = 0x3456789a;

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
    if (!strcmp(name, "KsCreatePin")) return (PVOID)(ULONG_PTR)ksAddress;
    if (!strcmp(name, "KsStreamPointerClone")) return (PVOID)(ULONG_PTR)streamAddress;
    assert(!strcmp(name, "ksStreamPointerClone"));
    return NULL;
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
    } stream;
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
        .lookup = {offsetof(TEST_IMAGE, stream), offsetof(TEST_IMAGE, legacy)},
        .iat = {offsetof(TEST_IMAGE, stream), offsetof(TEST_IMAGE, legacy)},
        .dll = "KS.SYS",
        .stream = { .name = "KsStreamPointerClone" },
        .legacy = { .name = "KsCreatePin" },
        .implemented = { .name = "KsInitializeDriver" },
    };
    WH_MODULE driver = { .Name = "camera.sys", .Base = (PUCHAR)&image };
    PIMAGE_DATA_DIRECTORY dir = &image.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    dir->VirtualAddress = offsetof(TEST_IMAGE, imports);
    dir->Size = sizeof(image.imports);

    assert(link(&driver, &image.nt, NULL) == STATUS_SUCCESS);
    assert(image.iat[0] == streamAddress && image.iat[1] == ksAddress && !diagnosis[0]);
    assert(!moduleLookups && !exportLookups && tableLookups == 2);

    /* An unknown spelling cannot fall through to a loaded KS provider. */
    image.stream.name[0] = 'k';
    image.iat[0] = offsetof(TEST_IMAGE, stream);
    assert(link(&driver, &image.nt, NULL) == STATUS_PROCEDURE_NOT_FOUND);
    assert(!strcmp(diagnosis, "host: camera.sys: unresolved KS.SYS!ksStreamPointerClone\n"));
    assert(image.iat[0] == offsetof(TEST_IMAGE, stream) && image.iat[1] == ksAddress);
    assert(!moduleLookups && !exportLookups && tableLookups == 4);
    diagnosis[0] = 0;
    image.lookup[0] = image.iat[0] = offsetof(TEST_IMAGE, implemented);
    image.lookup[1] = image.iat[1] = offsetof(TEST_IMAGE, legacy);
    assert(link(&driver, &image.nt, NULL) == STATUS_SUCCESS);
    assert(image.iat[0] == initializeAddress && image.iat[1] == ksAddress && !diagnosis[0]);
    assert(!moduleLookups && !exportLookups && tableLookups == 6);
}

int main(void)
{
    checkLink();
    puts("avstream_bind_test: streaming and legacy names bind through the hosted KS table");
    return 0;
}
