/* The x86 SystemModuleInformation ABI used by both 9x backends.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_MODULE_INFO_H
#define WK_MODULE_INFO_H

#include <stddef.h>
#include "wkcc.h"

#define WK_SYSTEM_MODULE_INFORMATION 11

typedef struct {
    unsigned int Section, MappedBase, ImageBase, ImageSize, Flags;
    unsigned short LoadOrderIndex, InitOrderIndex, LoadCount, OffsetToFileName;
    unsigned char FullPathName[256];
} WK_MODULE_INFORMATION;

typedef struct {
    unsigned int NumberOfModules;
    WK_MODULE_INFORMATION Modules[1];
} WK_MODULES;

#define WK_MODULE_HEADER offsetof(WK_MODULES, Modules)

static __inline long WkModuleInformationBuffer(WK_MODULES *modules, unsigned long size,
    unsigned int count, unsigned long *returned)
{
    unsigned long required = WK_MODULE_HEADER + count * sizeof(WK_MODULE_INFORMATION);
    /* ReactOS: ntoskrnl/ex/sysinfo.c class 11 reports the full size and
     * count even when only some complete entries fit. */
    if (returned) *returned = required;
    if (size < WK_MODULE_HEADER) return (long)(int)0xc0000004UL; /* STATUS_INFO_LENGTH_MISMATCH */
    if (!modules) return (long)(int)0xc0000005UL; /* STATUS_ACCESS_VIOLATION */
    modules->NumberOfModules = count;
    return size < required ? (long)(int)0xc0000004UL : 0;
}

static __inline unsigned long WkModuleInformationCapacity(unsigned long size)
{
    return size < WK_MODULE_HEADER ? 0 : (size - WK_MODULE_HEADER) / sizeof(WK_MODULE_INFORMATION);
}

static __inline WK_MODULE_INFORMATION *WkModuleInformationAt(WK_MODULES *modules, unsigned int index)
{
    return (WK_MODULE_INFORMATION *)((unsigned char *)modules + WK_MODULE_HEADER) + index;
}

static __inline void WkModuleInformationEntry(WK_MODULE_INFORMATION *module,
    unsigned int base, unsigned int size, unsigned int index, const char *path)
{
    size_t length = 0;
    unsigned int i;
    unsigned short offset = 0;
    while (path[length]) ++length;
    /* Keep the file-name end of paths that exceed the NT field. */
    if (length >= sizeof(module->FullPathName)) path += length - sizeof(module->FullPathName) + 1;
    for (i = 0; path[i]; ++i) {
        module->FullPathName[i] = (unsigned char)path[i];
        if (path[i] == '\\') offset = (unsigned short)(i + 1);
    }
    for (; i < sizeof(module->FullPathName); ++i) module->FullPathName[i] = 0;
    module->Section = module->MappedBase = module->Flags = 0;
    module->ImageBase = base;
    module->ImageSize = size;
    module->LoadOrderIndex = module->InitOrderIndex = (unsigned short)index;
    module->LoadCount = 1;
    module->OffsetToFileName = offset;
}

#endif
