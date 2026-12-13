/*
 * rdckmdfaux.c - auxiliary kernel library and processor group compatibility.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <aux_klib.h>

#define RDC_MODULE_TAG 'mKdR'

/*
 * The AUX API has no kernel export on the downlevel target. Translate the
 * class 11 ZwQuerySystemInformation layout to the public AUX ABI. See WDK
 * 7.1 aux_klib.h and Geoff Chappell's RTL_PROCESS_MODULE_INFORMATION notes.
 */
typedef struct _RDC_SYSTEM_MODULE {
    PVOID Section;
    PVOID MappedBase;
    PVOID ImageBase;
    ULONG ImageSize;
    ULONG Flags;
    USHORT LoadOrder;
    USHORT InitOrder;
    USHORT LoadCount;
    USHORT FileNameOffset;
    UCHAR Path[256];
} RDC_SYSTEM_MODULE;

typedef struct _RDC_SYSTEM_MODULES {
    ULONG Count;
    RDC_SYSTEM_MODULE Entries[ANYSIZE_ARRAY];
} RDC_SYSTEM_MODULES;

#ifdef _WIN64
C_ASSERT(FIELD_OFFSET(RDC_SYSTEM_MODULE, Path) == 40);
C_ASSERT(sizeof(RDC_SYSTEM_MODULE) == 296);
C_ASSERT(FIELD_OFFSET(RDC_SYSTEM_MODULES, Entries) == 8);
#else
C_ASSERT(FIELD_OFFSET(RDC_SYSTEM_MODULE, Path) == 28);
C_ASSERT(sizeof(RDC_SYSTEM_MODULE) == 284);
C_ASSERT(FIELD_OFFSET(RDC_SYSTEM_MODULES, Entries) == 4);
#endif
C_ASSERT(AUX_KLIB_MODULE_PATH_LEN == sizeof(((RDC_SYSTEM_MODULE *)0)->Path));

NTSYSAPI NTSTATUS NTAPI ZwQuerySystemInformation(ULONG, PVOID, ULONG, PULONG);

/* The framework's pool is freed by tag (its image imports ExFreePoolWithTag, not ExFreePool). */
#define WK_MODQUERY_FREE(list, tag) ExFreePoolWithTag((list), (tag))
#include "../../kernel/wkmodquery.h"

NTSTATUS NTAPI AuxKlibInitialize(VOID)
{
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI AuxKlibQueryModuleInformation(PULONG size, ULONG elementSize,
                                           PVOID info)
{
    const ULONG headerSize = FIELD_OFFSET(RDC_SYSTEM_MODULES, Entries);
    RDC_SYSTEM_MODULES *modules;
    ULONG bytes, needed, capacity, i;
    NTSTATUS status;

    if (size == NULL || (elementSize != sizeof(AUX_MODULE_BASIC_INFO) &&
                        elementSize != sizeof(AUX_MODULE_EXTENDED_INFO)))
        return STATUS_INVALID_PARAMETER;

    /* Sized with a buffer that holds the count: Windows 2000 gives no size
     * to a query with none (issue 0009). */
    modules = WkModQueryList(ZwQuerySystemInformation, headerSize,
                             RDC_MODULE_TAG, &bytes, &status);
    if (modules == NULL)
        return status;

    if (bytes < headerSize ||
        modules->Count > (bytes - headerSize) / sizeof(RDC_SYSTEM_MODULE)) {
        status = STATUS_INFO_LENGTH_MISMATCH;
        goto done;
    }

    needed = modules->Count * elementSize;
    capacity = info != NULL ? *size : 0;
    *size = needed;
    if (info == NULL)
        goto done;
    if (capacity < needed) {
        status = STATUS_BUFFER_TOO_SMALL;
        goto done;
    }

    /* The framework's scan uses the count from its first, sizing call. */
    RtlZeroMemory(info, capacity);
    for (i = 0; i < modules->Count; ++i) {
        RDC_SYSTEM_MODULE *module = &modules->Entries[i];
        if (elementSize == sizeof(AUX_MODULE_BASIC_INFO)) {
            ((PAUX_MODULE_BASIC_INFO)info)[i].ImageBase = module->ImageBase;
        } else {
            PAUX_MODULE_EXTENDED_INFO entry = &((PAUX_MODULE_EXTENDED_INFO)info)[i];
            entry->BasicInfo.ImageBase = module->ImageBase;
            entry->ImageSize = module->ImageSize;
            entry->FileNameOffset = module->FileNameOffset;
            RtlCopyMemory(entry->FullPathName, module->Path, sizeof(entry->FullPathName));
        }
    }

done:
    ExFreePoolWithTag(modules, RDC_MODULE_TAG);
    return status;
}

NTSTATUS NTAPI AuxKlibGetBugCheckData(PKBUGCHECK_DATA data)
{
    /* TODO: Obtain bug-check parameters through a supported kernel contract. */
    UNREFERENCED_PARAMETER(data);
    return STATUS_NOT_SUPPORTED;
}

VOID NTAPI WdmlibProcgrpInitialize(VOID)
{
    /* The downlevel kernel has a single processor group. */
}
