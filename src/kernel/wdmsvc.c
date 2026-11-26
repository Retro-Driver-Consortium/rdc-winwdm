/* WDM services whose answer is the same on both backends: see wdmsvc.h and
 * design record 0005, section 3.3.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef WK_HOST
#include "../host/host.h"
#else
#include <ntddk.h>
#endif
#include "wdmsvc.h"

/* ------------------------------------------------------------------ */
/* WMI: no data consumer on any of these systems                       */
/* ------------------------------------------------------------------ */

typedef struct _INSTANCES {
    struct _INSTANCES *Next;
    GUID Guid;
    ULONG NextId;
} INSTANCES;
static INSTANCES *instances;

static BOOLEAN same(const GUID *a, const GUID *b)
{
    const UCHAR *x = (const UCHAR *)a, *y = (const UCHAR *)b;
    ULONG i;
    for (i = 0; i < sizeof(GUID); ++i) if (x[i] != y[i]) return FALSE;
    return TRUE;
}

/* Instance numbers of one GUID, never given twice while the system runs. */
static NTSTATUS NTAPI ioWMIAllocateInstanceIds(GUID *guid, ULONG count, ULONG *first)
{
    INSTANCES *entry, *fresh;
    KIRQL old;
    GUID wanted;
    ULONG number = 0;
    NTSTATUS status = STATUS_SUCCESS;
    if (!guid || !first || !count) return STATUS_INVALID_PARAMETER;
    wanted = *guid;                    /* the caller's memory may be paged */
    fresh = WkSvcAllocate(sizeof(*fresh));
    old = WkSvcLock();
    for (entry = instances; entry && !same(&entry->Guid, &wanted); entry = entry->Next) ;
    if (!entry && fresh) {
        entry = fresh;
        fresh = NULL;
        entry->Guid = wanted;
        entry->NextId = 0;
        entry->Next = instances;
        instances = entry;
    }
    if (!entry || entry->NextId + count < count) status = STATUS_INSUFFICIENT_RESOURCES;
    else {
        number = entry->NextId;
        entry->NextId += count;
    }
    WkSvcUnlock(old);
    if (fresh) WkSvcFree(fresh);
    if (NT_SUCCESS(status)) *first = number;
    return status;
}

/* The device's description, the link, or both joined by '_' (the DDK asks
 * for both and names no separator). The caller frees the buffer. */
static NTSTATUS NTAPI ioWMISuggestInstanceName(PDEVICE_OBJECT pdo, PUNICODE_STRING link, BOOLEAN combine,
    PUNICODE_STRING name)
{
    ULONG bytes = 0, used = 0, linkChars = 0, i, k, total;
    PWSTR description = NULL, p;
    NTSTATUS status;
    if (!name) return STATUS_INVALID_PARAMETER;
    if (link && link->Buffer && (!pdo || combine)) linkChars = link->Length / sizeof(WCHAR);
    if (pdo) {
        status = WkSvcDescription(pdo, 0, NULL, &bytes);
        if (status != STATUS_BUFFER_TOO_SMALL && !NT_SUCCESS(status)) return status;
        if (bytes) {
            description = WkRtlAllocate(bytes + sizeof(WCHAR));
            if (!description) return STATUS_INSUFFICIENT_RESOURCES;
            status = WkSvcDescription(pdo, bytes, description, &bytes);
            if (!NT_SUCCESS(status)) {
                WkSvcFree(description);
                return status;
            }
            description[bytes / sizeof(WCHAR)] = 0;
            while (description[used]) ++used;
        }
    }
    total = used + linkChars + (used && linkChars ? 1 : 0);
    p = total && total < 0x7fff ? WkRtlAllocate((total + 1) * sizeof(WCHAR)) : NULL;
    if (p) {
        for (i = 0; i < used; ++i) p[i] = description[i];
        if (used && linkChars) p[i++] = '_';
        for (k = 0; k < linkChars; ++k) p[i++] = link->Buffer[k];
        p[i] = 0;
        name->Buffer = p;
        name->Length = (USHORT)(total * sizeof(WCHAR));
        name->MaximumLength = (USHORT)((total + 1) * sizeof(WCHAR));
    }
    if (description) WkSvcFree(description);
    if (p) return STATUS_SUCCESS;
    return total && total < 0x7fff ? STATUS_INSUFFICIENT_RESOURCES : STATUS_INVALID_PARAMETER;
}

/* Nothing collects events. On a failure the WNODE stays the caller's, who
 * frees it (the DDK's rule). */
static NTSTATUS NTAPI ioWMIWriteEvent(PVOID event)
{
    (void)event;
    return STATUS_UNSUCCESSFUL;
}

/* ------------------------------------------------------------------ */
/* The processor                                                       */
/* ------------------------------------------------------------------ */

/* Refused: these systems do not give a driver a place to keep the floating
 * point state of the code it runs over. A driver must check the answer and
 * do without. */
#define WK_ILLEGAL_FLOAT_CONTEXT ((NTSTATUS)0xc000014aL)
static NTSTATUS NTAPI keSaveFloatingPointState(PVOID save) { (void)save; return WK_ILLEGAL_FLOAT_CONTEXT; }
static NTSTATUS NTAPI keRestoreFloatingPointState(PVOID save) { (void)save; return WK_ILLEGAL_FLOAT_CONTEXT; }

/* The clock's period is not changed: the period it has is the answer. */
static ULONG NTAPI exSetTimerResolution(ULONG desired, BOOLEAN set)
{
    (void)desired; (void)set;
    return WkSvcTimeIncrement();
}

/* ------------------------------------------------------------------ */
/* Memory: hosted images are never paged                               */
/* ------------------------------------------------------------------ */

static PVOID NTAPI mmLockPagableDataSection(PVOID address) { return address; }
static VOID NTAPI mmUnlockPagableImageSection(PVOID section) { (void)section; }
/* NT 4.0 and later lock a section again by the handle its lock gave; none is paged out here. */
static VOID NTAPI mmLockPagableSectionByHandle(PVOID section) { (void)section; }
static PVOID NTAPI mmPageEntireDriver(PVOID address) { return address; }
static VOID NTAPI mmResetDriverPaging(PVOID address) { (void)address; }
/* Physical addresses above 4 GB are not used. wdm.h declares it extern
 * PBOOLEAN: the import is this variable. */
static BOOLEAN mm64BitPhysicalAddress;

/* ------------------------------------------------------------------ */
/* Power: no idle timers and no system sleep                           */
/* ------------------------------------------------------------------ */

static ULONG systemState;
static PVOID NTAPI poRegisterSystemState(PVOID handle, ULONG flags) { (void)flags; return handle ? handle : &systemState; }
static VOID NTAPI poUnregisterSystemState(PVOID handle) { (void)handle; }
static VOID NTAPI poSetSystemState(ULONG flags) { (void)flags; }
static NTSTATUS NTAPI zwPowerInformation(ULONG level, PVOID in, ULONG inBytes, PVOID out, ULONG outBytes)
{
    (void)level; (void)in; (void)inBytes; (void)out; (void)outBytes;
    return STATUS_NOT_IMPLEMENTED;
}

const WK_RTL_EXPORT WkSvcExports[] = {
    { "IoWMIAllocateInstanceIds", (void *)ioWMIAllocateInstanceIds },
    { "IoWMISuggestInstanceName", (void *)ioWMISuggestInstanceName },
    { "IoWMIWriteEvent", (void *)ioWMIWriteEvent },
    { "KeSaveFloatingPointState", (void *)keSaveFloatingPointState },
    { "KeRestoreFloatingPointState", (void *)keRestoreFloatingPointState },
    { "ExSetTimerResolution", (void *)exSetTimerResolution },
    { "MmLockPagableDataSection", (void *)mmLockPagableDataSection },
    { "MmUnlockPagableImageSection", (void *)mmUnlockPagableImageSection },
    { "MmLockPagableSectionByHandle", (void *)mmLockPagableSectionByHandle },
    { "MmPageEntireDriver", (void *)mmPageEntireDriver },
    { "MmResetDriverPaging", (void *)mmResetDriverPaging },
    { "Mm64BitPhysicalAddress", (void *)&mm64BitPhysicalAddress },
    { "PoRegisterSystemState", (void *)poRegisterSystemState },
    { "PoUnregisterSystemState", (void *)poUnregisterSystemState },
    { "PoSetSystemState", (void *)poSetSystemState },
    { "ZwPowerInformation", (void *)zwPowerInformation },
    { 0, 0 }
};
