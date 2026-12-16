/* Check the amd64 owner's build identity and kernel unwind visibility gate.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <ntddk.h>
#include <stdlib.h>
#include <string.h>
#include "../kmdf/wkwdfunwind.h"
#include "../include/wkwdfroute.h"
#include "../kernel/pebind.h"
#include "../kernel/wkcarrier.h"

static struct {
    IMAGE_DOS_HEADER dos;
    IMAGE_NT_HEADERS64 nt;
    IMAGE_RUNTIME_FUNCTION_ENTRY table[2];
    UCHAR code[64];
} sample;
static const IMAGE_RUNTIME_FUNCTION_ENTRY *expectedTable;
static ULONG64 expectedBase;
static unsigned calls, count, failOn;
static BOOLEAN wrongBase;

static PVOID lookup(ULONG64 pc, PULONG64 base, PVOID history)
{
    unsigned i = calls++;
    assert(i < count && !history);
    *base = expectedBase + wrongBase;
    assert(pc == expectedBase + expectedTable[i].BeginAddress);
    return calls == failOn ? NULL : (PVOID)&expectedTable[i];
}

static void testGate(void)
{
    IMAGE_DATA_DIRECTORY *directory =
        &sample.nt.OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    const UCHAR *image = (const UCHAR *)&sample;
    ULONG code = offsetof(__typeof__(sample), code);
    assert(sizeof(ULONG_PTR) == 8 && sizeof(ULONG) == 4);
    assert(WkWdfCarrierBounds(0x1000, 0x2000, 0x3000, 0x1000));
    assert(!WkWdfCarrierBounds(0x2001, 0x2000, 0x3000, 0x1000));
    assert(!WkWdfCarrierBounds(0x3001, 0x4000, 0x3000, 0x1000));
    assert(!WkWdfCarrierBounds(0x1000, 0x4000, 0x3000, 0x1000));
    assert(!WkWdfCarrierBounds(0x1000, 0x2000, 0x3000, 0));
    assert(!WkWdfCarrierBounds(0x1000, 0x2000, 0x3000, 0x2000));
    assert(WkWdfBuildSequence(L"AMD64-2", 8, 2, "amd64-") == 2);
    assert(!WkWdfBuildSequence(L"x86-2", 6, 2, "amd64-"));
    assert(!WkWdfBuildSequence(L"amd64-02", 9, 2, "amd64-"));
    assert(!WkWdfBuildSequence(L"amd64-4294967296", 17, 2, "amd64-"));

    sample.dos.e_magic = IMAGE_DOS_SIGNATURE;
    sample.dos.e_lfanew = sizeof(sample.dos);
    sample.nt.Signature = IMAGE_NT_SIGNATURE;
    sample.nt.FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
    sample.nt.FileHeader.SizeOfOptionalHeader = sizeof(sample.nt.OptionalHeader);
    sample.nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    sample.nt.OptionalHeader.NumberOfRvaAndSizes = 16;
    directory->VirtualAddress = offsetof(__typeof__(sample), table);
    directory->Size = sizeof(sample.table);
    sample.table[0].BeginAddress = code;
    sample.table[0].EndAddress = code + 16;
    sample.table[1].BeginAddress = code + 16;
    sample.table[1].EndAddress = code + 32;
    expectedBase = (ULONG_PTR)&sample;
    expectedTable = sample.table;
    count = 2;
    assert(WkWdfUnwindVisible(image, sizeof(sample), lookup) && calls == 2);

    calls = 0;
    failOn = 2;
    assert(!WkWdfUnwindVisible(image, sizeof(sample), lookup) && calls == 2);
    failOn = 0;
    calls = 0;
    wrongBase = TRUE;
    assert(!WkWdfUnwindVisible(image, sizeof(sample), lookup) && calls == 1);
    wrongBase = FALSE;
    calls = 0;
    sample.nt.FileHeader.Machine = 0x14c;
    assert(!WkWdfUnwindVisible(image, sizeof(sample), lookup) && !calls);
    sample.nt.FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
    ++directory->Size;
    assert(!WkWdfUnwindVisible(image, sizeof(sample), lookup) && !calls);
}

static void *resolveTestImport(void *context, const char *module, const char *name, unsigned ordinal)
{
    assert(!context && module && name && !ordinal);
    return &sample;  /* Only the import slot is written. No image code is called. */
}

/* Exercise the real pair's layout, relocation and untranslated table using
 * the production planner, writer, binder, code check and lookup gate. */
static void testImage(const char *path)
{
    FILE *input = fopen(path, "rb");
    long bytes;
    UCHAR *file, *carrier, *mapped, *scratch;
    WKN6_CARRIER plan;
    WKPB_RESULT result;
    WKPB_RESOLVER resolver = { NULL, NULL, 0, resolveTestImport, NULL };
    const IMAGE_RUNTIME_FUNCTION_ENTRY *entry;

    assert(input && !fseek(input, 0, SEEK_END));
    bytes = ftell(input);
    assert(bytes > 0 && !fseek(input, 0, SEEK_SET));
    file = malloc(bytes);
    assert(file && fread(file, 1, bytes, input) == (size_t)bytes && !fclose(input));
    assert(WkN6CarrierPlan(file, bytes, &plan) == WKN6C_OK && !plan.UnwSize && plan.ExceptionSize);
    assert(plan.VendorImageSize == WkPbImageSizeForMachine(file, bytes, IMAGE_FILE_MACHINE_AMD64));
    carrier = malloc(plan.FileSize);
    mapped = malloc(plan.ImageSize);
    scratch = malloc(plan.VendorImageSize);
    assert(carrier && mapped && scratch);
    assert(WkN6CarrierWrite(file, bytes, &plan, carrier, plan.FileSize) == WKN6C_OK);
    assert(WkPbBindEx(carrier, plan.FileSize, mapped, plan.ImageSize, (ULONG_PTR)mapped,
                      NULL, 0, WKPB_SYSTEM_UNWIND, &result) == WKPB_OK);
    assert(WkN6CarrierMatches(mapped, plan.ImageSize, &plan, carrier) == WKN6C_OK);
    assert(WkPbBindEx(file, bytes, scratch, plan.VendorImageSize, (ULONG_PTR)mapped, &resolver, 1,
                      WKPB_SYSTEM_UNWIND, &result) == WKPB_OK);
    assert(WkN6CarrierCheckCode(mapped, plan.ImageSize, scratch, &plan, result.EntryRva) == WKN6C_OK);
    assert(WkN6CarrierCheckCode(mapped, plan.ImageSize - 1, scratch, &plan, result.EntryRva) == WKN6C_MISMATCH);
    assert(WkN6CarrierCheckCode(mapped, plan.ImageSize, scratch, &plan, 0) == WKN6C_CODE);
    assert(WkN6CarrierCheckCode(mapped, plan.ImageSize, scratch, &plan, plan.VendorImageSize) == WKN6C_CODE);
    assert(WkWdfCarrierBounds(plan.CopyStart, plan.VendorImageSize, plan.ImageSize, result.EntryRva));
    memcpy(mapped + plan.CopyStart, scratch + plan.CopyStart, plan.VendorImageSize - plan.CopyStart);
    assert(!memcmp(mapped, carrier, plan.HeaderSize));
    expectedBase = (ULONG_PTR)mapped;
    expectedTable = (const IMAGE_RUNTIME_FUNCTION_ENTRY *)(mapped + plan.ExceptionRva);
    count = plan.ExceptionSize / sizeof(*expectedTable);
    calls = 0;
    assert(!WkWdfUnwindVisible(mapped, plan.ExceptionRva + plan.ExceptionSize - 1, lookup) && !calls);
    assert(WkWdfUnwindVisible(mapped, plan.ImageSize, lookup) && calls == count);
    entry = expectedTable + count / 2;
    mapped[entry->UnwindInfoAddress] = (mapped[entry->UnwindInfoAddress] & ~7U) | 2;
    assert(WkN6CarrierCheckCode(mapped, plan.ImageSize, mapped, &plan, result.EntryRva) == WKN6C_CODE);
    printf("%s: carrier layout and %u version 1 lookup entries passed, altered record refused\n", path, count);
    free(scratch);
    free(mapped);
    free(carrier);
    free(file);
}

int main(int argc, char **argv)
{
    int i;
    testGate();
    for (i = 1; i < argc; ++i) testImage(argv[i]);
    puts("KMDF amd64 owner identity and unwind visibility tests passed");
    return 0;
}
