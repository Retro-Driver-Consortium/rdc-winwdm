/* NT security service bindings (design record 0107).
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include "hzwservice.h"
#include "hsdcapture.h"
#include "hsacl.h"

/* PE/COFF section characteristics, omitted from the legacy DDK headers. */
#define WH_SCN_INITIALIZED 0x00000040UL
#define WH_SCN_DISCARDABLE 0x02000000UL

typedef NTSTATUS (NTAPI *WH_ZW_SET_SECURITY)(HANDLE, SECURITY_INFORMATION, PSECURITY_DESCRIPTOR);
typedef VOID (NTAPI *WH_SD_PROBE)(const volatile VOID *, SIZE_T, ULONG);
typedef PVOID (NTAPI *WH_SD_ALLOCATE)(POOL_TYPE, SIZE_T, ULONG);
typedef struct {
    POOL_TYPE Pool;
    KPROCESSOR_MODE Mode;
} WH_SD_CONTEXT;

/* Legacy x86 has no execute-disable page permission. This resident stub
 * is written once before any hosted image can bind it. */
static UCHAR setSecurityStub[WH_ZW_STUB_BYTES];
static WH_ZW_SET_SECURITY setSecurity;
static WH_SD_PROBE nativeProbe;
static WH_SD_ALLOCATE taggedAllocate;
static ULONG userProbeLimit;

static NTSTATUS readDescriptor(PVOID context, PVOID to, const VOID *from, ULONG size, ULONG alignment)
{
    WH_SD_CONTEXT *capture = context;
    ULONG_PTR address = (ULONG_PTR)from;
    __try {
        if (capture->Mode != KernelMode) {
            if (nativeProbe) nativeProbe(from, size, alignment);
            else {
                if (address & (alignment - 1)) return STATUS_DATATYPE_MISALIGNMENT;
                if (address >= userProbeLimit || size > userProbeLimit - address)
                    return STATUS_ACCESS_VIOLATION;
            }
        }
        WhCopy(to, from, size);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
    return STATUS_SUCCESS;
}

static PVOID allocateDescriptor(PVOID context, ULONG bytes)
{
    POOL_TYPE pool = ((WH_SD_CONTEXT *)context)->Pool;
    /* Native SeCaptureSecurityDescriptor uses the pool tag SeSc. */
    PVOID block;
    if (!taggedAllocate) return WhAlloc(pool, bytes);
    block = taggedAllocate(pool, bytes, 0x63536553UL);
    if (block) WhZero(block, bytes);
    return block;
}

static VOID freeDescriptor(PVOID context, PVOID block)
{
    (void)context;
    WhFree(block);
}

static NTSTATUS NTAPI seCaptureSecurityDescriptor(PSECURITY_DESCRIPTOR input, KPROCESSOR_MODE mode,
                                                  POOL_TYPE pool, BOOLEAN captureIfKernel,
                                                  PSECURITY_DESCRIPTOR *output)
{
    WH_SD_CONTEXT context;
    WH_SD_CAPTURE ops;
    context.Mode = mode;
    context.Pool = pool;
    ops.Context = &context;
    ops.Kernel = (BOOLEAN)(mode == KernelMode);
    ops.Read = readDescriptor;
    ops.Allocate = allocateDescriptor;
    ops.Free = freeDescriptor;
    return WhCaptureDescriptor(&ops, input, (BOOLEAN)!captureIfKernel, output);
}

static BOOLEAN setSecurityIndex(WH_MODULE *module, ULONG *index)
{
    static const char *const zw[] = { "ZwClose", "ZwCreateFile", "ZwReadFile", "ZwWriteFile" };
    static const char *const nt[] = { "NtClose", "NtCreateFile", "NtReadFile", "NtWriteFile" };
    static const UCHAR args[] = { 4, 44, 36, 36 };
    WH_ZW_ANCHOR anchors[WH_ZW_ANCHORS];
    PIMAGE_NT_HEADERS headers = WhImageHeaders(module->Base);
    PIMAGE_SECTION_HEADER section;
    ULONG target, i;

    if (!headers) return FALSE;
    target = (ULONG)WhModuleExport(module, "NtSetSecurityObject", 0, FALSE);
    for (i = 0; i < WH_ZW_ANCHORS; ++i) {
        const UCHAR *stub = WhModuleExport(module, zw[i], 0, FALSE);
        anchors[i].Address = (ULONG)WhModuleExport(module, nt[i], 0, FALSE);
        if (!stub || !WhDecodeZw(stub, args[i], &anchors[i].Slot)) return FALSE;
    }

    section = IMAGE_FIRST_SECTION(headers);
    for (i = 0; i < headers->FileHeader.NumberOfSections; ++i, ++section) {
        ULONG rva = section->VirtualAddress;
        ULONG size = section->Misc.VirtualSize ? section->Misc.VirtualSize : section->SizeOfRawData;
        if (WhStrICmp((const char *)section->Name, ".data")) continue;
        if (!size || (rva & 3) || rva >= module->Size || size > module->Size - rva ||
            !(section->Characteristics & WH_SCN_INITIALIZED) ||
            (section->Characteristics & WH_SCN_DISCARDABLE)) return FALSE;
        return WhFindZwSlot((const ULONG *)(module->Base + rva), size / sizeof(ULONG),
                            anchors, target, index);
    }
    return FALSE;
}

VOID WhSecurityInit(VOID)
{
    WH_MODULE *kernel;
    const ULONG *limit;
    ULONG index;
    BOOLEAN found = FALSE;

    if (WhNtVersion < 0x0310 || WhNtVersion > 0x0400) return;
    nativeProbe = (WH_SD_PROBE)WhSystemRoutine("ProbeForRead");
    taggedAllocate = (WH_SD_ALLOCATE)WhSystemRoutine("ExAllocatePoolWithTag");
    limit = WhSystemData("MmUserProbeAddress", sizeof(ULONG));
    userProbeLimit = limit ? *limit : 0x7fff0000UL;
    if (WhSystemRoutine("ZwSetSecurityObject")) return;
    kernel = WhFindModule("ntoskrnl.exe");
    if (kernel) {
        __try {
            found = setSecurityIndex(kernel, &index);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            found = FALSE;
        }
    }
    if (found) {
        WhEncodeZw(setSecurityStub, index, 12);
        setSecurity = (WH_ZW_SET_SECURITY)setSecurityStub;
    } else {
        WhLog("host: ZwSetSecurityObject withheld: native service slot could not be verified\n");
    }
}

static NTSTATUS NTAPI rtlGetSaclSecurityDescriptor(
    PSECURITY_DESCRIPTOR descriptor, PBOOLEAN present, PACL *sacl, PBOOLEAN defaulted)
{
    return WhGetSaclSecurityDescriptor(descriptor, present, sacl, defaulted);
}

PVOID WhLegacySecurityRoutine(const char *name)
{
    if (!WhStrICmp(name, "RtlGetSaclSecurityDescriptor")) return (PVOID)rtlGetSaclSecurityDescriptor;
    if (WhNtVersion < 0x0310 || WhNtVersion > 0x0400) return NULL;
    if (!WhStrICmp(name, "ZwSetSecurityObject")) return (PVOID)setSecurity;
    if (!WhStrICmp(name, "SeCaptureSecurityDescriptor")) return (PVOID)seCaptureSecurityDescriptor;
    return NULL;
}
