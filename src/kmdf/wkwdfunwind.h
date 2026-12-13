/* Verify kernel unwind visibility before entering an amd64 private image.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKWDFUNWIND_H
#define WINWDM_WKWDFUNWIND_H
#include <ntimage.h>

/* Kernel export in the XP x64, Server 2003 x64 and Vista x64 catalogs.
 * WDK 7.1 winnt.h declares its amd64 calling convention. */
NTSYSAPI PVOID NTAPI RtlLookupFunctionEntry(ULONG64, PULONG64, PVOID);
typedef PVOID (NTAPI *WK_WDF_LOOKUP_FUNCTION)(ULONG64, PULONG64, PVOID);

/* The scratch image and the registered carrier must both contain the copy. */
static BOOLEAN WkWdfCarrierBounds(ULONG start, ULONG imageSize, ULONG carrierSize, ULONG entry)
{
    return start <= imageSize && start <= carrierSize && imageSize <= carrierSize &&
           entry && entry < imageSize;
}

static BOOLEAN WkWdfUnwindVisible(const UCHAR *image, ULONG size, WK_WDF_LOOKUP_FUNCTION lookup)
{
    const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)image;
    const IMAGE_NT_HEADERS64 *nt;
    const IMAGE_DATA_DIRECTORY *directory;
    const IMAGE_RUNTIME_FUNCTION_ENTRY *table;
    ULONG index, previous = 0;
    ULONG64 base = (ULONG_PTR)image;
    if (size < sizeof(*dos) || dos->e_magic != IMAGE_DOS_SIGNATURE ||
        dos->e_lfanew < (LONG)sizeof(*dos) || dos->e_lfanew % sizeof(ULONG) ||
        (ULONG)dos->e_lfanew > size - sizeof(*dos) ||
        size - (ULONG)dos->e_lfanew < sizeof(*nt)) return FALSE;
    nt = (const IMAGE_NT_HEADERS64 *)(image + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt->FileHeader.SizeOfOptionalHeader < sizeof(nt->OptionalHeader) ||
        nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt->OptionalHeader.NumberOfRvaAndSizes <= IMAGE_DIRECTORY_ENTRY_EXCEPTION) return FALSE;
    directory = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    if (!directory->VirtualAddress || directory->VirtualAddress % sizeof(ULONG) ||
        directory->VirtualAddress >= size || !directory->Size ||
        directory->Size > size - directory->VirtualAddress ||
        directory->Size % sizeof(*table)) return FALSE;
    table = (const IMAGE_RUNTIME_FUNCTION_ENTRY *)(image + directory->VirtualAddress);
    for (index = 0; index < directory->Size / sizeof(*table); ++index) {
        ULONG64 foundBase = 0;
        const IMAGE_RUNTIME_FUNCTION_ENTRY *entry = table + index;
        if (entry->BeginAddress < previous || entry->EndAddress <= entry->BeginAddress ||
            entry->EndAddress > size ||
            lookup(base + entry->BeginAddress, &foundBase, NULL) != entry ||
            foundBase != base) return FALSE;
        previous = entry->EndAddress;
    }
    return TRUE;
}
#endif
