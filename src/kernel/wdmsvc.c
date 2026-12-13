/* WDM services whose answer is the same on both backends: see wdmsvc.h and
 * design record 0005, section 3.3.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#if defined(WK_HOST) && !defined(WK_HOST_TEST)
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
#ifdef WK_HOST
    /* WDK IoWMISuggestInstanceName requires both sources for a combined
     * name and exactly one source for a name taken as-is. */
    if (combine ? (!pdo || !link) : (!!pdo == !!link)) return STATUS_INVALID_PARAMETER;
#endif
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

/* The rest of WDM 1.20's WMI names (docs/testing/wdm-120-trivial-names.md).
 * Nothing collects data, so no data block opens, and a call that takes one
 * has no valid one to take. The routines pop their own arguments, so each
 * size of argument list has a routine of its own. */
#define WK_STATUS_WMI_GUID_NOT_FOUND ((NTSTATUS)0xc0000295L)

static NTSTATUS NTAPI ioWMIOpenBlock(GUID *guid, ULONG access, PVOID *object)
{
    (void)guid; (void)access;
    if (object) *object = NULL;
    return WK_STATUS_WMI_GUID_NOT_FOUND;
}
/* IoWMIQueryAllData, IoWMISetNotificationCallback, IoWMIHandleToInstanceName and
 * IoWMIDeviceObjectToInstanceName: three arguments. */
static NTSTATUS NTAPI wmiNoBlock3(PVOID a, PVOID b, PVOID c) { (void)a; (void)b; (void)c; return STATUS_INVALID_HANDLE; }
/* IoWMIQueryAllDataMultiple, IoWMIQuerySingleInstance: four. */
static NTSTATUS NTAPI wmiNoBlock4(PVOID a, PVOID b, PVOID c, PVOID d)
{
    (void)a; (void)b; (void)c; (void)d;
    return STATUS_INVALID_HANDLE;
}
/* IoWMIQuerySingleInstanceMultiple, IoWMISetSingleInstance: five. */
static NTSTATUS NTAPI wmiNoBlock5(PVOID a, PVOID b, PVOID c, PVOID d, PVOID e)
{
    (void)a; (void)b; (void)c; (void)d; (void)e;
    return STATUS_INVALID_HANDLE;
}
/* IoWMISetSingleItem, IoWMIExecuteMethod: six. */
static NTSTATUS NTAPI wmiNoBlock6(PVOID a, PVOID b, PVOID c, PVOID d, PVOID e, PVOID f)
{
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f;
    return STATUS_INVALID_HANDLE;
}

/* The trace calls: no logger runs, so no logger handle is valid.
 * WmiTraceMessage takes a list and is cdecl whatever the build's default,
 * which a function with "..." is; its first four arguments are the
 * logger's 64-bit handle, flags, GUID and number. */
static NTSTATUS wmiTraceMessage(ULONGLONG logger, ULONG flags, PVOID guid, USHORT number, ...)
{
    (void)logger; (void)flags; (void)guid; (void)number;
    return STATUS_INVALID_HANDLE;
}
static NTSTATUS NTAPI wmiTraceMessageVa(ULONGLONG logger, ULONG flags, PVOID guid, USHORT number, PVOID arguments)
{
    (void)logger; (void)flags; (void)guid; (void)number; (void)arguments;
    return STATUS_INVALID_HANDLE;
}
static NTSTATUS NTAPI wmiQueryTraceInformation(ULONG information, PVOID buffer, ULONG bytes, PULONG needed, PVOID extra)
{
    (void)information; (void)buffer; (void)bytes; (void)needed; (void)extra;
    return STATUS_NOT_SUPPORTED;
}

/* ------------------------------------------------------------------ */
/* Constant answers: the checked build, the verifier, the suites       */
/* ------------------------------------------------------------------ */

/* No driver verifier and no product suite: a driver that asks for one does
 * without. (No answer is given for the APCs, whose answer on a system with
 * critical regions of its own is the system's, nor for the processor's
 * features, some of which are errata and an emulated FPU that FALSE would
 * deny: each backend gives them.) */
static BOOLEAN NTAPI exVerifySuite(ULONG suite) { (void)suite; return FALSE; }
/* Class C on the legacy backends. No verifier enrolls a loaded image or
 * interposes on its calls, so no valid driver object is under verification.
 * The native 2000 verifier continues to answer for adopted images. */
static ULONG NTAPI mmIsDriverVerifying(PDRIVER_OBJECT driver) { (void)driver; return 0; }
static NTSTATUS NTAPI mmIsVerifierEnabled(PULONG flags)
{
    if (flags) *flags = 0;
    return STATUS_NOT_SUPPORTED;
}
static NTSTATUS NTAPI mmAddVerifierThunks(PVOID thunks, ULONG bytes)
{
    (void)thunks; (void)bytes;
    return STATUS_NOT_SUPPORTED;
}
/* The pages of a hosted driver's MDLs are not made read-only here. */
static NTSTATUS NTAPI mmProtectMdlSystemAddress(PVOID mdl, ULONG protect)
{
    (void)mdl; (void)protect;
    return STATUS_NOT_SUPPORTED;
}
/* XP starts with a 64-byte alignment and a 32-byte prefetch stride.
 * Intel leaf 2 supplies the legacy cache descriptors and prefetch hints.
 * AMD supplies the prefetch stride in extended leaf 80000005h:ECX[7:0].
 * Reference: XP SP3 x86 initialization at RVA 1d5430 and 1e58e3. */
#ifdef WK_CPU_SERVICE_TEST
extern int WkCpuServiceRead(unsigned int leaf, unsigned int words[4]);
extern void WkCpuServiceHint(PVOID address);
#else
static int WkCpuServiceRead(unsigned int leaf, unsigned int words[4])
{
#if defined(_MSC_VER) && defined(_M_IX86)
    if (!leaf) {
        unsigned int changed;
        __asm {
            pushfd
            pop edx
            mov eax, edx
            xor eax, 200000h
            push eax
            popfd
            pushfd
            pop eax
            push edx
            popfd
            xor eax, edx
            mov changed, eax
        }
        if (!(changed & 0x200000))
            return 0;
    }
    __asm {
        push ebx
        push edi
        mov eax, leaf
        xor ecx, ecx
        _emit 0x0f
        _emit 0xa2
        mov edi, words
        mov [edi], eax
        mov [edi+4], ebx
        mov [edi+8], ecx
        mov [edi+12], edx
        pop edi
        pop ebx
    }
    return 1;
#else
    (void)leaf;
    (void)words;
    return 0;
#endif
}

static void WkCpuServiceHint(PVOID address)
{
#if defined(_MSC_VER) && defined(_M_IX86)
    __asm {
        mov eax, address
        _emit 0x0f
        _emit 0x18
        _emit 0x00
    }
#else
    (void)address;
#endif
}
#endif

static ULONG cachePolicy(void)
{
    unsigned int cpu[4], maximum, vendor, stride = 32, alignment = 64, sse = 0;
    if (WkCpuServiceRead(0, cpu) && cpu[0]) {
        maximum = cpu[0];
        vendor = cpu[1];
        WkCpuServiceRead(1, cpu);
        sse = (cpu[3] & 0x03000000U) == 0x03000000U;
        if (vendor == 0x756e6547 && maximum >= 2) {
            unsigned int calls = 1;
            unsigned int pass;
            for (pass = 0; pass < calls; ++pass) {
                unsigned int i;
                WkCpuServiceRead(2, cpu);
                if (!pass) calls = cpu[0] & 0xff;
                cpu[0] &= ~0xffU;
                for (i = 0; i < 4; ++i) {
                    unsigned int value = cpu[i];
                    if (value & 0x80000000U)
                        continue;
                    for (; value; value >>= 8) {
                        unsigned int byte = value & 0xff;
                        if (byte >= 0x22 && byte <= 0x29) alignment = 128;
                        if (byte == 0xf1) stride = 128;
                        else if (byte == 0xf0 || byte == 0x2c || (byte >= 0x66 && byte <= 0x68))
                            stride = 64;
                    }
                }
            }
        } else if (vendor == 0x68747541) {
            WkCpuServiceRead(0x80000000U, cpu);
            if (cpu[0] >= 0x80000005U) {
                WkCpuServiceRead(0x80000005U, cpu);
                if (cpu[2] & 0xff) stride = cpu[2] & 0xff;
            }
        }
    }
    return alignment | (stride << 8) | (sse << 16);
}

static ULONG cpuPolicy(void)
{
#ifdef WK_CPU_SERVICE_TEST
    return cachePolicy();
#else
    /* Publish only a complete x86 word. Racing first calls compute the same
     * values on the supported homogeneous x86 systems. */
    static volatile ULONG policy;
    ULONG value = policy;
    if (!value) {
        value = cachePolicy();
        policy = value;
    }
    return value;
#endif
}

static ULONG NTAPI keGetRecommendedSharedDataAlignment(VOID) { return cpuPolicy() & 0xff; }
static VOID FASTCALL rtlPrefetchMemoryNonTemporal(PVOID source, ULONG bytes)
{
    ULONG policy = cpuPolicy();
    ULONG stride = (policy >> 8) & 0xff;
    ULONG_PTR address = (ULONG_PTR)source;
    if (!(policy & 0x10000))
        return;
    for (;;) {
        WkCpuServiceHint((PVOID)address);
        if (bytes <= stride || address > ~(ULONG_PTR)0 - stride)
            break;
        bytes -= stride;
        address += stride;
    }
}

/* The pool, by the type's low bit (the DDK's paged types are the odd ones);
 * the tag and the priority are not kept, and a low-priority request is not
 * refused early. A failed allocation gives NULL whatever the flags
 * (POOL_RAISE_IF_ALLOCATION_FAILURE, 16, included): a hosted driver cannot be
 * raised a status on either backend (the VMM has no raise), as
 * ExAllocatePoolWithQuota of the VMM backend does not. WkSvcFree and each
 * backend's ExFreePool free what this gives. */
static PVOID NTAPI exAllocatePoolWithTagPriority(ULONG type, ULONG bytes, ULONG tag, ULONG priority)
{
    (void)tag; (void)priority;
    return (type & 1) ? WkRtlAllocate(bytes) : WkSvcAllocate(bytes);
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
/* Both hosted PE loaders keep their images resident until unload. A
 * handle from the resident-image fallback does not need to pin pages. */
static VOID NTAPI mmLockPagableSectionByHandle(PVOID section) { (void)section; }
static PVOID NTAPI mmPageEntireDriver(PVOID address) { return address; }
static VOID NTAPI mmResetDriverPaging(PVOID address) { (void)address; }
/* Physical addresses above 4 GB are not used. wdm.h declares it extern
 * PBOOLEAN: the import is this variable. */
static BOOLEAN mm64BitPhysicalAddress;

/* ------------------------------------------------------------------ */
/* Power: no idle timers and no system sleep                           */
/* ------------------------------------------------------------------ */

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
    { "IoWMIOpenBlock", (void *)ioWMIOpenBlock },
    { "IoWMIQueryAllData", (void *)wmiNoBlock3 },
    { "IoWMISetNotificationCallback", (void *)wmiNoBlock3 },
    { "IoWMIHandleToInstanceName", (void *)wmiNoBlock3 },
    { "IoWMIDeviceObjectToInstanceName", (void *)wmiNoBlock3 },
    { "IoWMIQueryAllDataMultiple", (void *)wmiNoBlock4 },
    { "IoWMIQuerySingleInstance", (void *)wmiNoBlock4 },
    { "IoWMIQuerySingleInstanceMultiple", (void *)wmiNoBlock5 },
    { "IoWMISetSingleInstance", (void *)wmiNoBlock5 },
    { "IoWMISetSingleItem", (void *)wmiNoBlock6 },
    { "IoWMIExecuteMethod", (void *)wmiNoBlock6 },
    { "WmiTraceMessage", (void *)wmiTraceMessage },
    { "WmiTraceMessageVa", (void *)wmiTraceMessageVa },
    { "WmiQueryTraceInformation", (void *)wmiQueryTraceInformation },
    { "ExVerifySuite", (void *)exVerifySuite },
    { "MmIsDriverVerifying", (void *)mmIsDriverVerifying },
    { "MmIsVerifierEnabled", (void *)mmIsVerifierEnabled },
    { "MmAddVerifierThunks", (void *)mmAddVerifierThunks },
    { "MmProtectMdlSystemAddress", (void *)mmProtectMdlSystemAddress },
    { "KeGetRecommendedSharedDataAlignment", (void *)keGetRecommendedSharedDataAlignment },
    { "RtlPrefetchMemoryNonTemporal", (void *)rtlPrefetchMemoryNonTemporal },
    { "ExAllocatePoolWithTagPriority", (void *)exAllocatePoolWithTagPriority },
    { "KeSaveFloatingPointState", (void *)keSaveFloatingPointState },
    { "KeRestoreFloatingPointState", (void *)keRestoreFloatingPointState },
    { "ExSetTimerResolution", (void *)exSetTimerResolution },
    { "MmLockPagableDataSection", (void *)mmLockPagableDataSection },
    { "MmUnlockPagableImageSection", (void *)mmUnlockPagableImageSection },
    { "MmLockPagableSectionByHandle", (void *)mmLockPagableSectionByHandle },
    { "MmPageEntireDriver", (void *)mmPageEntireDriver },
    { "MmResetDriverPaging", (void *)mmResetDriverPaging },
    { "Mm64BitPhysicalAddress", (void *)&mm64BitPhysicalAddress },
    { "PoRegisterSystemState", (void *)WkPoRegisterSystemState },
    { "PoUnregisterSystemState", (void *)WkPoUnregisterSystemState },
    { "PoSetSystemState", (void *)poSetSystemState },
    { "ZwPowerInformation", (void *)zwPowerInformation },
    { 0, 0 }
};
