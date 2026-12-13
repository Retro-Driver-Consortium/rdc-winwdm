/* Portable WDM 6.00 services from record 0083 section 11 (phase 2).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_WDM600_P2_H
#define WK_WDM600_P2_H

/* WDK 7.1 wdm.h: KE_PROCESSOR_CHANGE_NOTIFY_CONTEXT has a group-relative
 * PROCESSOR_NUMBER after the Server 2008 fields. These hosts have one group. */
typedef struct {
    ULONG State;
    ULONG NtNumber;
    NTSTATUS Status;
    WK_600_PROCESSOR_NUMBER ProcNumber;
} WK_600_PROCESSOR_CHANGE;
/* The host tests copy this layout (qa/wkw120_test.c, qa/wdm600_test.c). */
WK_STATIC_ASSERT(sizeof(WK_600_PROCESSOR_CHANGE) == 3 * sizeof(ULONG) + sizeof(WK_600_PROCESSOR_NUMBER));
WK_STATIC_ASSERT(offsetof(WK_600_PROCESSOR_CHANGE, NtNumber) == 4);
WK_STATIC_ASSERT(offsetof(WK_600_PROCESSOR_CHANGE, Status) == 8);
WK_STATIC_ASSERT(offsetof(WK_600_PROCESSOR_CHANGE, ProcNumber) == 12);

typedef VOID (NTAPI *WK_600_PROCESSOR_CALLBACK)(PVOID,
    WK_600_PROCESSOR_CHANGE *, NTSTATUS *);

enum {
    WkProcessorAddStart,
    WkProcessorAddComplete,
    WkProcessorAddFailure,
    WkProcessorAddExisting = 1
};

static PVOID NTAPI keRegisterProcessorChangeCallback(
    WK_600_PROCESSOR_CALLBACK callback, PVOID context, ULONG flags)
{
    WK_600_PROCESSOR_CHANGE change = { 0 };
    NTSTATUS status = STATUS_SUCCESS;
    KAFFINITY active = 1, started = 0, bit;
    ULONG cpu;
    PVOID registration;

    if (!callback) return NULL;
    if (flags & WkProcessorAddExisting) {
#ifndef WK_W600_98
        typedef KAFFINITY (NTAPI *QUERY_ACTIVE)(VOID);
        QUERY_ACTIVE query = (QUERY_ACTIVE)Wk600LookupBase("KeQueryActiveProcessors");
        if (!query) return NULL;
        active = query();
        if (!active) return NULL;
#endif
    }

    /* The handle is the entire registration on hosts without CPU hot-add.
     * Keep no driver code or context pointer after the synchronous calls. */
    registration = WkSvcAllocate(1);
    if (!registration || !(flags & WkProcessorAddExisting)) return registration;

    for (cpu = 0, bit = 1; bit; ++cpu, bit <<= 1) {
        if (!(active & bit)) continue;
        change.NtNumber = cpu;
        change.ProcNumber.Number = (UCHAR)cpu;
        status = STATUS_SUCCESS;
        callback(context, &change, &status);
        if (!NT_SUCCESS(status)) break;
        started |= bit;
    }

    /* Every successful start gets a terminal notification. The callback
     * reports errors through OperationStatus and can also save one in its
     * context. The registration handle itself reports allocation success. */
    change.State = NT_SUCCESS(status) ? WkProcessorAddComplete : WkProcessorAddFailure;
    change.Status = status;
    for (cpu = 0, bit = 1; bit; ++cpu, bit <<= 1) {
        if (!(started & bit)) continue;
        change.NtNumber = cpu;
        change.ProcNumber.Number = (UCHAR)cpu;
        callback(context, &change, &status);
    }
    return registration;
}

static VOID NTAPI keDeregisterProcessorChangeCallback(PVOID registration)
{
    /* ExFreePool(NULL) bug checks BAD_POOL_CALLER on NT. */
    if (registration) WkSvcFree(registration);
}

/* WDK 7.1 wdm.h, SLIST_HEADER. An 8-byte AMD64 header supplies
 * address bits 4 through 42; its entries share the head's 8 TiB
 * address region (Windows Internals, Sixth Edition, Part 2).
 * Neither format pins the entry against concurrent removal. */
static PVOID NTAPI firstEntrySList(const volatile SLIST_HEADER *head)
{
#ifdef _WIN64
    ULONGLONG region = head->Region;
    ULONGLONG offset;

    if (region & 1) return (PVOID)(ULONG_PTR)(region & ~WK_U64C(15));
    offset = (head->Alignment >> 25) << 4;
    if (!offset) return NULL;
    return (PVOID)(((ULONG_PTR)head & WK_U64C(0xfffff80000000000)) | offset);
#else
    return head->Next.Next;
#endif
}

static ULONG NTAPI rtlNumberOfSetBitsUlongPtr(ULONG_PTR value)
{
    ULONG count = 0;
    while (value) {
        value &= value - 1;
        ++count;
    }
    return count;
}

/* WDK 7.1 wdm.h, CM_PARTIAL_RESOURCE_DESCRIPTOR and
 * IO_RESOURCE_DESCRIPTOR. The older kit has the same Port and Memory
 * fields but does not name the scaled memory formats. */
#define WK_RSRC_PORT 1
#define WK_RSRC_MEMORY 3
#define WK_RSRC_MEMORY_LARGE 7
#define WK_RSRC_LARGE_40 0x200
#define WK_RSRC_LARGE_48 0x400
#define WK_RSRC_LARGE_64 0x800
#define WK_RSRC_LARGE_MASK 0xe00
#define WK_RSRC_MAX_LENGTH WK_U64C(0xffffffff00000000)

static BOOLEAN wk600IsMemoryResource(UCHAR type)
{
    return type == WK_RSRC_MEMORY || type == WK_RSRC_MEMORY_LARGE;
}

/* Pick the smallest format whose 32-bit field has sufficient range. */
static ULONG wk600ResourceShift(ULONGLONG size)
{
    if (size <= WK_U64C(0xffffffff)) return 0;
    if (size <= WK_U64C(0xffffffff00)) return 8;
    if (size <= WK_U64C(0xffffffff0000)) return 16;
    return 32;
}

static ULONGLONG wk600ResourceMask(ULONG shift)
{
    if (shift == 8) return 0xff;
    if (shift == 16) return 0xffff;
    if (shift == 32) return WK_U64C(0xffffffff);
    return 0;
}

/* MSVC 6 can turn even constant 64-bit shifts into calls to compiler
 * helpers. Shift the 32-bit parts separately, then join the two words. */
static ULONGLONG wk600ResourceWords(ULONG high, ULONG low)
{
    return ((ULONGLONG)high << 32) | low;
}

static ULONGLONG wk600EncodeResourceValue(ULONGLONG value, ULONG shift)
{
    ULONG high = (ULONG)(value >> 32), low = (ULONG)value;
    if (!shift) return value;
    if (shift == 32) return high;
    return wk600ResourceWords(high >> shift, (high << (32 - shift)) | (low >> shift));
}

static ULONGLONG wk600DecodeResourceValue(UCHAR type, USHORT flags, ULONG value)
{
    if (type != WK_RSRC_MEMORY_LARGE) return value;
    if (flags & WK_RSRC_LARGE_40) return wk600ResourceWords(value >> 24, value << 8);
    if (flags & WK_RSRC_LARGE_48) return wk600ResourceWords(value >> 16, value << 16);
    if (flags & WK_RSRC_LARGE_64) return wk600ResourceWords(value, 0);
    return 0;
}

static VOID wk600SetMemoryResource(UCHAR *type, USHORT *flags, ULONG shift)
{
    *type = WK_RSRC_MEMORY;
    *flags &= (USHORT)~WK_RSRC_LARGE_MASK;
    if (!shift) return;
    *type = WK_RSRC_MEMORY_LARGE;
    if (shift == 8) *flags |= WK_RSRC_LARGE_40;
    else if (shift == 16) *flags |= WK_RSRC_LARGE_48;
    else *flags |= WK_RSRC_LARGE_64;
}

static ULONGLONG NTAPI rtlCmDecodeMemIoResource(PCM_PARTIAL_RESOURCE_DESCRIPTOR descriptor,
                                               ULONGLONG *start)
{
    if (descriptor->Type != WK_RSRC_PORT && !wk600IsMemoryResource(descriptor->Type)) return 0;
    if (start) *start = (ULONGLONG)descriptor->u.Memory.Start.QuadPart;
    return wk600DecodeResourceValue(descriptor->Type, descriptor->Flags, descriptor->u.Memory.Length);
}

static NTSTATUS NTAPI rtlCmEncodeMemIoResource(PCM_PARTIAL_RESOURCE_DESCRIPTOR descriptor,
                                              UCHAR type, ULONGLONG length, ULONGLONG start)
{
    ULONG shift = wk600ResourceShift(length);

    if (type == WK_RSRC_PORT) {
        if (shift) return STATUS_INVALID_PARAMETER;
        descriptor->Type = type;
    } else {
        if (!wk600IsMemoryResource(type)) return STATUS_INVALID_PARAMETER;
        if (length & wk600ResourceMask(shift)) return STATUS_UNSUCCESSFUL;
        wk600SetMemoryResource(&descriptor->Type, &descriptor->Flags, shift);
    }
    descriptor->u.Memory.Start.QuadPart = (LONGLONG)start;
    descriptor->u.Memory.Length = (ULONG)wk600EncodeResourceValue(length, shift);
    return STATUS_SUCCESS;
}

static ULONGLONG NTAPI rtlIoDecodeMemIoResource(PIO_RESOURCE_DESCRIPTOR descriptor, ULONGLONG *alignment,
                                               ULONGLONG *minimum, ULONGLONG *maximum)
{
    if (descriptor->Type != WK_RSRC_PORT && !wk600IsMemoryResource(descriptor->Type)) return 0;
    if (alignment)
        *alignment = wk600DecodeResourceValue(descriptor->Type, descriptor->Flags, descriptor->u.Memory.Alignment);
    if (minimum) *minimum = (ULONGLONG)descriptor->u.Memory.MinimumAddress.QuadPart;
    if (maximum) *maximum = (ULONGLONG)descriptor->u.Memory.MaximumAddress.QuadPart;
    return wk600DecodeResourceValue(descriptor->Type, descriptor->Flags, descriptor->u.Memory.Length);
}

static NTSTATUS NTAPI rtlIoEncodeMemIoResource(PIO_RESOURCE_DESCRIPTOR descriptor,
                                              UCHAR type, ULONGLONG length, ULONGLONG alignment,
                                              ULONGLONG minimum, ULONGLONG maximum)
{
    ULONG shift;
    ULONGLONG mask;

    if (type == WK_RSRC_PORT) {
        if ((length | alignment) > WK_U64C(0xffffffff)) return STATUS_INVALID_PARAMETER;
        shift = 0;
        descriptor->Type = type;
    } else {
        if (!wk600IsMemoryResource(type)) return STATUS_INVALID_PARAMETER;
        /* Length selects the format. A wide alignment promotes a
         * plain length to the 40-bit format, where it must fit. */
        shift = wk600ResourceShift(length);
        if (!shift && alignment > WK_U64C(0xffffffff)) shift = 8;
        mask = wk600ResourceMask(shift);
        if (length & mask) return STATUS_UNSUCCESSFUL;
        /* Preserve the requested alignment as a divisor when scaling. */
        while (alignment & mask) {
            if (alignment > WK_U64C(0x7fffffffffffffff)) return STATUS_UNSUCCESSFUL;
            alignment += alignment;
        }
        alignment = wk600EncodeResourceValue(alignment, shift);
        if (alignment > WK_U64C(0xffffffff)) return STATUS_UNSUCCESSFUL;
        wk600SetMemoryResource(&descriptor->Type, &descriptor->Flags, shift);
    }
    descriptor->u.Memory.Length = (ULONG)wk600EncodeResourceValue(length, shift);
    descriptor->u.Memory.Alignment = (ULONG)alignment;
    descriptor->u.Memory.MinimumAddress.QuadPart = (LONGLONG)minimum;
    descriptor->u.Memory.MaximumAddress.QuadPart = (LONGLONG)maximum;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI rtlFindClosestEncodableLength(ULONGLONG length, ULONGLONG *result)
{
    ULONGLONG mask;
    if (length > WK_RSRC_MAX_LENGTH) {
        *result = 0;
        return STATUS_UNSUCCESSFUL;
    }
    mask = wk600ResourceMask(wk600ResourceShift(length));
    *result = (length + mask) & ~mask;
    return STATUS_SUCCESS;
}

/* WDK 7.1 wdm.h: this mask describes kernel-enabled XSAVE state, not
 * CPU capability. The legacy backends have no XSTATE save area. */
static ULONGLONG NTAPI rtlGetEnabledExtendedFeatures(ULONGLONG featureMask)
{
    (void)featureMask;
    return 0;
}

/* The older power manager does not expose a per-PDO watchdog deadline. */
static BOOLEAN NTAPI poQueryWatchdogTime(PDEVICE_OBJECT pdo, PULONG secondsRemaining)
{
    (void)pdo;
    (void)secondsRemaining;
    return FALSE;
}

typedef KIRQL (NTAPI *WK600_P2_GET_IRQL)(VOID);

/* An IRQL that cannot be read counts as too high for every gate. */
static KIRQL wk600CurrentIrql(VOID)
{
    WK600_P2_GET_IRQL current = (WK600_P2_GET_IRQL)Wk600LookupBase("KeGetCurrentIrql");
    return current ? current() : (KIRQL)31;
}

/* WDK 7.1 wdm.h: KDPC_WATCHDOG_INFORMATION is five ULONGs. */
typedef struct {
    ULONG DpcTimeLimit, DpcTimeCount, DpcWatchdogLimit, DpcWatchdogCount, Reserved;
} WK600_DPC_WATCHDOG_INFORMATION;

/* Windows 7 fails, before writing the output, when no DPC watchdog data
 * exists for the processor. These systems have no DPC watchdog, so the
 * fallback fails at every level and writes nothing, as the NT 3.x and 4.0
 * host does (host/hcov2a.c). */
static NTSTATUS NTAPI keQueryDpcWatchdogInformation(PVOID output)
{
    (void)output;
    return STATUS_UNSUCCESSFUL;
}

/* WDK 7.1 wdm.h, KD_OPTION. Legacy kernels have no block-enable
 * option; report the Windows 7 debugger-inactive case. */
static NTSTATUS NTAPI kdChangeOption(ULONG option, ULONG inLength, PVOID in,
                                     ULONG outLength, PVOID out, PULONG needed)
{
    (void)option;
    (void)inLength;
    (void)in;
    (void)outLength;
    (void)out;
    (void)needed;
    return (NTSTATUS)0xc0000354L; /* STATUS_DEBUGGER_INACTIVE */
}

/* Windows 7 x86 leaves both values alone and succeeds: there is no
 * WOW64 dispatcher. AMD64 needs the native export to wrap an APC. */
static NTSTATUS NTAPI psWrapApcWow64Thread(PVOID *context, PVOID *routine)
{
    (void)context;
    (void)routine;
#ifdef _WIN64
    return STATUS_NOT_SUPPORTED;
#else
    return STATUS_SUCCESS;
#endif
}

/* WDK 7.1 wdm.h, IoCheckShareAccessEx and IoSetShareAccessEx.
 * Windows treats a false permission as shared-read even when the caller
 * requested an exclusive read. The legacy I/O manager owns the counters. */
static ULONG wk600ShareMode(ULONG desiredShare, const BOOLEAN *writePermission)
{
    if (writePermission && !*writePermission) desiredShare |= FILE_SHARE_READ;
    return desiredShare;
}

static NTSTATUS NTAPI ioCheckShareAccessEx(ACCESS_MASK access, ULONG desiredShare,
                                          PFILE_OBJECT file, PSHARE_ACCESS share,
                                          BOOLEAN update, PBOOLEAN writePermission)
{
    typedef NTSTATUS (NTAPI *CHECK_SHARE)(ACCESS_MASK, ULONG, PFILE_OBJECT, PSHARE_ACCESS, BOOLEAN);
    CHECK_SHARE check = (CHECK_SHARE)Wk600LookupBase("IoCheckShareAccess");
    if (!check) return STATUS_NOT_SUPPORTED;
    return check(access, wk600ShareMode(desiredShare, writePermission), file, share, update);
}

static VOID NTAPI ioSetShareAccessEx(ACCESS_MASK access, ULONG desiredShare,
                                    PFILE_OBJECT file, PSHARE_ACCESS share, PBOOLEAN writePermission)
{
    typedef VOID (NTAPI *SET_SHARE)(ACCESS_MASK, ULONG, PFILE_OBJECT, PSHARE_ACCESS);
    SET_SHARE set = (SET_SHARE)Wk600LookupBase("IoSetShareAccess");
    if (set) set(access, wk600ShareMode(desiredShare, writePermission), file, share);
}

/* The fallback stores one pointer-sized rundown reference. The native
 * cache-aware family is present or absent as a whole on the target systems,
 * so native operations always use the native size and initializer. */
static SIZE_T NTAPI exSizeOfRundownProtectionCacheAware(VOID)
{
    return sizeof(ULONG_PTR);
}

static VOID NTAPI exInitializeRundownProtectionCacheAware(PVOID reference, SIZE_T size)
{
    if (size >= exSizeOfRundownProtectionCacheAware()) *(ULONG_PTR *)reference = 0;
}

/* The interrupt activity parameter blocks have no consumer on legacy
 * hosts. As in WDMHOST.SYS, keep the connected interrupt unchanged. */
static VOID NTAPI ioReportInterruptActive(PVOID parameters) { (void)parameters; }
static VOID NTAPI ioReportInterruptInactive(PVOID parameters) { (void)parameters; }

/* WDK 8.1 wdm.h defines RTL_QUERY_REGISTRY_TYPECHECK as 0x100. The
 * legacy query cannot enforce a direct-buffer type, so reject the
 * whole table before calling it if any entry needs that protection.
 * The WDK gives PASSIVE_LEVEL; a NULL table is refused, not read. */
static NTSTATUS NTAPI rtlQueryRegistryValuesEx(ULONG relative, PCWSTR path,
    PRTL_QUERY_REGISTRY_TABLE table, PVOID context, PVOID environment)
{
    typedef NTSTATUS (NTAPI *QUERY)(ULONG, PWSTR, PRTL_QUERY_REGISTRY_TABLE, PVOID, PVOID);
    PRTL_QUERY_REGISTRY_TABLE entry;
    QUERY query;

    if (wk600CurrentIrql() != PASSIVE_LEVEL) return (NTSTATUS)0xc0000184L; /* STATUS_INVALID_DEVICE_STATE */
    if (!table) return STATUS_INVALID_PARAMETER;
    for (entry = table; entry->QueryRoutine || entry->Name; ++entry)
        if (entry->Flags & 0x100) return STATUS_NOT_SUPPORTED;
    query = (QUERY)Wk600LookupBase("RtlQueryRegistryValues");
    return query ? query(relative, (PWSTR)path, table, context, environment) : STATUS_NOT_SUPPORTED;
}

#endif
