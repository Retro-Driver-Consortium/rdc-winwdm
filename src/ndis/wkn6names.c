/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkn6core.h"
#include <stdarg.h>

/* Record 0119, processor-counts amendment */
static WK6_PROCESSOR_COUNTS routeCounts;
static ULONG routeCountsIncrement;

VOID Wk6BindProcessorCounts(WK6_PROCESSOR_COUNTS routine, ULONG increment)
{
    routeCounts = routine;
    routeCountsIncrement = increment;
}

VOID WK6_API NdisGetCurrentProcessorCounts(PULONG idle, PULONG total, PULONG index)
{
    Wk6ReadProcessorCounts(routeCounts, routeCountsIncrement, idle, total, index);
}

NTSTATUS WK6_API NdisConvertNdisStatusToNtStatus(WKN6_STATUS status)
{
    if (status & 0x80000000U)
        return (NTSTATUS)(status == WKN6_STATUS_BUFFER_TOO_SHORT ? 0xc0000023U : status);
    if (!status || status == WKN6_STATUS_PENDING || status == 0x40230001U)
        return (NTSTATUS)status;
    return (NTSTATUS)WKN6_STATUS_FAILURE;
}

WKN6_STATUS WK6_API NdisConvertNtStatusToNdisStatus(NTSTATUS status)
{
    WKN6_STATUS code = (WKN6_STATUS)status;
    if (code & 0x80000000U)
        return code == 0xc0000023U ? WKN6_STATUS_BUFFER_TOO_SHORT : code;
    if (code == WKN6_STATUS_PENDING || code == 0x40230001U) return code;
    return WKN6_STATUS_SUCCESS;
}

/* WDK 7.1 ndis.h: the common names keep their NDIS 5 calling forms.
 * One permanent lower provider is installed before the vendor image runs.
 * Each configuration handle also records who owns its lower key. */
typedef PVOID (*WK6_LOWER_LOOKUP)(const char *);
typedef VOID (__cdecl *WK6_ERROR_LOG)(PVOID, ULONG, ULONG, ...);

#define LOWER_VOID(name, signature, args) \
    typedef VOID (WK6_API *name##_LOWER) signature; \
    static name##_LOWER lower##name; \
    VOID WK6_API name signature { if (lower##name) lower##name args; }

#define LOWER_RESULT(result, name, signature, args, absent) \
    typedef result (WK6_API *name##_LOWER) signature; \
    static name##_LOWER lower##name; \
    result WK6_API name signature { return lower##name ? lower##name args : absent; }

LOWER_VOID(NdisAcquireReadWriteLock, (PVOID lock, BOOLEAN write, PVOID state), (lock, write, state))
LOWER_RESULT(WKN_STATUS, NdisAllocateMemoryWithTag, (PVOID *address, UINT bytes, ULONG tag),
    (address, bytes, tag), WKN6_STATUS_RESOURCES)
LOWER_VOID(NdisCloseFile, (PVOID file), (file))
LOWER_VOID(NdisFreeMemory, (PVOID address, UINT bytes, UINT flags), (address, bytes, flags))
LOWER_VOID(NdisInitializeEvent, (PVOID event), (event))
LOWER_VOID(NdisInitializeReadWriteLock, (PVOID lock), (lock))
LOWER_VOID(NdisInitializeString, (PUNICODE_STRING string, PUCHAR text), (string, text))
LOWER_VOID(NdisMCancelTimer, (PVOID timer, PBOOLEAN cancelled), (timer, cancelled))
LOWER_VOID(NdisMSetPeriodicTimer, (PVOID timer, UINT milliseconds), (timer, milliseconds))
LOWER_VOID(NdisMSleep, (ULONG microseconds), (microseconds))
LOWER_VOID(NdisMapFile, (WKN_STATUS *status, PVOID *address, PVOID file), (status, address, file))
LOWER_VOID(NdisOpenFile, (WKN_STATUS *status, PVOID *file, PUINT bytes,
    PUNICODE_STRING name, PHYSICAL_ADDRESS highest), (status, file, bytes, name, highest))
LOWER_VOID(NdisReleaseReadWriteLock, (PVOID lock, PVOID state), (lock, state))
LOWER_VOID(NdisResetEvent, (PVOID event), (event))
LOWER_VOID(NdisSetEvent, (PVOID event), (event))
LOWER_VOID(NdisSetTimer, (PVOID timer, UINT milliseconds), (timer, milliseconds))
LOWER_RESULT(UINT, NdisSystemProcessorCount, (void), (), 1)
/* Record 0119, section 4.3: WKNDIS.SYS's own answer (records 0043 and 0044). */
LOWER_RESULT(ULONG, NdisGetSharedDataAlignment, (void), (), 64)
LOWER_VOID(NdisUnmapFile, (PVOID file), (file))
LOWER_RESULT(BOOLEAN, NdisWaitEvent, (PVOID event, UINT milliseconds), (event, milliseconds), FALSE)

LOWER_VOID(NdisAcquireSpinLock, (WKN_SPIN_LOCK *lock), (lock))
LOWER_VOID(NdisAllocateSpinLock, (WKN_SPIN_LOCK *lock), (lock))
LOWER_VOID(NdisDprAcquireSpinLock, (WKN_SPIN_LOCK *lock), (lock))
LOWER_VOID(NdisDprReleaseSpinLock, (WKN_SPIN_LOCK *lock), (lock))
LOWER_VOID(NdisFreeSpinLock, (WKN_SPIN_LOCK *lock), (lock))
LOWER_VOID(NdisReleaseSpinLock, (WKN_SPIN_LOCK *lock), (lock))

/* The route A provider has no CPU-usage counter (0043 section 3.1). */
VOID WK6_API NdisGetCurrentProcessorCpuUsage(PULONG usage)
{
    *usage = 0;
}

/* Only the miniport initializer translates a layer adapter handle. Both
 * timer forms use storage already initialized by the same lower host. */
LOWER_VOID(NdisCancelTimer, (WKN_NDIS_TIMER *timer, PBOOLEAN cancelled), (timer, cancelled))
LOWER_RESULT(BOOLEAN, NdisEqualString, (PUNICODE_STRING a, PUNICODE_STRING b, BOOLEAN insensitive),
    (a, b, insensitive), FALSE)
LOWER_VOID(NdisInitAnsiString, (PANSI_STRING destination, PCSZ source), (destination, source))
LOWER_VOID(NdisInitUnicodeString, (PUNICODE_STRING destination, PCWSTR source), (destination, source))
LOWER_VOID(NdisInitializeTimer, (WKN_NDIS_TIMER *timer, WK6_TIMER_FUNCTION function, PVOID context),
    (timer, function, context))
LOWER_VOID(NdisMSetTimer, (WKN_MINIPORT_TIMER *timer, UINT milliseconds), (timer, milliseconds))

#define LOWER(name, result, signature) \
    typedef result (WK6_API *name##_LOWER) signature; \
    static name##_LOWER lower##name

LOWER(NdisReadConfiguration, VOID, (WKN_STATUS *, PVOID *, PVOID, PUNICODE_STRING, ULONG));
LOWER(NdisWriteConfiguration, VOID, (WKN_STATUS *, PVOID, PUNICODE_STRING, PVOID));
LOWER(NdisReadNetworkAddress, VOID, (WKN_STATUS *, PVOID *, PUINT, PVOID));
LOWER(NdisOpenConfigurationKeyByIndex, VOID, (WKN_STATUS *, PVOID, ULONG, PUNICODE_STRING, PVOID *));
LOWER(NdisOpenConfigurationKeyByName, VOID, (WKN_STATUS *, PVOID, PUNICODE_STRING, PVOID *));
LOWER(NdisMGetDeviceProperty, VOID, (PVOID, PDEVICE_OBJECT *, PDEVICE_OBJECT *,
    PDEVICE_OBJECT *, PVOID *, PVOID *));
LOWER(NdisMRemoveMiniport, WKN_STATUS, (PVOID));
LOWER(NdisMInitializeTimer, VOID, (PVOID, PVOID, PVOID, PVOID));
#ifndef WK6_PCI_HW
LOWER(NdisMAllocateSharedMemory, VOID, (PVOID, ULONG, BOOLEAN, PVOID *, PHYSICAL_ADDRESS *));
LOWER(NdisMFreeSharedMemory, VOID, (PVOID, ULONG, BOOLEAN, PVOID, PHYSICAL_ADDRESS));
#endif
LOWER(NdisMUnmapIoSpace, VOID, (PVOID, PVOID, UINT));
LOWER(NdisSetPeriodicTimer, VOID, (PVOID, UINT));
LOWER(NdisMGetDmaAlignment, ULONG, (PVOID));
LOWER(NdisMQueryAdapterInstanceName, WKN_STATUS, (PUNICODE_STRING, PVOID));
LOWER(NdisAllocateMemory, WKN_STATUS, (PVOID *, UINT, UINT, PHYSICAL_ADDRESS));
static WK6_ERROR_LOG lowerErrorLog;
static WK6_LOWER_LOOKUP boundLookup;

#if !defined(WK6_TEST) || defined(WK6_ROUTE_A_TEST)
BOOLEAN WK6_API Wk6BindRouteA(WK6_LOWER_LOOKUP);
#endif

BOOLEAN WK6_API Wk6BindLowerNames(WK6_LOWER_LOOKUP lookup)
{
    typedef VOID (WK6_API *SPIN)(WKN_SPIN_LOCK *);
    SPIN acquire, allocate, acquireDpr, releaseDpr, freeLock, release;
    if (boundLookup || !lookup) return boundLookup && lookup == boundLookup;

    /* A missing lower lock operation would drop mutual exclusion. */
    acquire = (SPIN)lookup("NdisAcquireSpinLock");
    allocate = (SPIN)lookup("NdisAllocateSpinLock");
    acquireDpr = (SPIN)lookup("NdisDprAcquireSpinLock");
    releaseDpr = (SPIN)lookup("NdisDprReleaseSpinLock");
    freeLock = (SPIN)lookup("NdisFreeSpinLock");
    release = (SPIN)lookup("NdisReleaseSpinLock");
    if (!acquire || !allocate || !acquireDpr || !releaseDpr || !freeLock || !release) return FALSE;
#if !defined(WK6_TEST) || defined(WK6_ROUTE_A_TEST)
    if (!Wk6BindRouteA(lookup)) return FALSE;
#endif
    lowerNdisAcquireSpinLock = acquire;
    lowerNdisAllocateSpinLock = allocate;
    lowerNdisDprAcquireSpinLock = acquireDpr;
    lowerNdisDprReleaseSpinLock = releaseDpr;
    lowerNdisFreeSpinLock = freeLock;
    lowerNdisReleaseSpinLock = release;
#define BIND(name) lower##name = (name##_LOWER)lookup(#name)
    BIND(NdisAcquireReadWriteLock);
    BIND(NdisAllocateMemoryWithTag);
    BIND(NdisCloseFile);
    BIND(NdisFreeMemory);
    BIND(NdisInitializeEvent);
    BIND(NdisInitializeReadWriteLock);
    BIND(NdisInitializeString);
#ifndef WK6_PCI_HW
    BIND(NdisMAllocateSharedMemory);
    BIND(NdisMFreeSharedMemory);
#endif
    BIND(NdisMCancelTimer);
    BIND(NdisMGetDeviceProperty);
    BIND(NdisMInitializeTimer);
    BIND(NdisMRemoveMiniport);
    BIND(NdisMSetPeriodicTimer);
    BIND(NdisMSleep);
    BIND(NdisMUnmapIoSpace);
    BIND(NdisMapFile);
    BIND(NdisOpenConfigurationKeyByIndex);
    BIND(NdisOpenConfigurationKeyByName);
    BIND(NdisOpenFile);
    BIND(NdisReadConfiguration);
    BIND(NdisReadNetworkAddress);
    BIND(NdisReleaseReadWriteLock);
    BIND(NdisResetEvent);
    BIND(NdisSetEvent);
    BIND(NdisSetPeriodicTimer);
    BIND(NdisSetTimer);
    BIND(NdisSystemProcessorCount);
    BIND(NdisGetSharedDataAlignment);
    BIND(NdisMGetDmaAlignment);
    BIND(NdisMQueryAdapterInstanceName);
    BIND(NdisUnmapFile);
    BIND(NdisWaitEvent);
    BIND(NdisWriteConfiguration);
    BIND(NdisAllocateMemory);
    BIND(NdisCancelTimer);
    BIND(NdisEqualString);
    BIND(NdisInitAnsiString);
    BIND(NdisInitUnicodeString);
    BIND(NdisInitializeTimer);
    BIND(NdisMSetTimer);
#undef BIND
    lowerErrorLog = (WK6_ERROR_LOG)lookup("NdisWriteErrorLogEntry");
    boundLookup = lookup;
    return TRUE;
}

/* Record 0119, section 4.3: the alignment WKNDIS.SYS answers for the
 * adapter beneath (its DMA adapter's, else the HAL's 1); 1 with no adapter
 * or no lower name, the x86 HAL's requirement. */
ULONG WK6_API NdisMGetDmaAlignment(PVOID handle)
{
    WK6_ADAPTER *a = Wk6ReferenceAdapter(handle);
    ULONG alignment = 1;
    if (a) {
        if (a->Lower && lowerNdisMGetDmaAlignment) alignment = lowerNdisMGetDmaAlignment(a->Lower);
        Wk6ReleaseAdapter(a);
    }
    return alignment;
}

/* Record 0119, section 4.3: the returned allocation belongs to the caller. */
WKN_STATUS WK6_API NdisMQueryAdapterInstanceName(PUNICODE_STRING name, PVOID handle)
{
    WK6_ADAPTER *a;
    WKN_STATUS status = WKN_FAILURE;

    if (!name) return status;
    name->Buffer = NULL;
    name->Length = name->MaximumLength = 0;
    a = Wk6ReferenceAdapter(handle);
    if (a) {
        if (a->Lower && lowerNdisMQueryAdapterInstanceName)
            status = lowerNdisMQueryAdapterInstanceName(name, a->Lower);
        Wk6ReleaseAdapter(a);
    }
    return status;
}

VOID WK6_API NdisReadConfiguration(WKN_STATUS *status, PVOID *parameter, PVOID handle,
    PUNICODE_STRING key, ULONG type)
{
    WK6_CONFIGURATION *config = Wk6ReferenceConfiguration(handle);
    PVOID value = NULL;
    /* *parameter only on success, as Windows (see wkndis.c's NdisReadConfiguration). */
    *status = WKN6_STATUS_FAILURE;
    if (config && lowerNdisReadConfiguration)
        lowerNdisReadConfiguration(status, &value, config->Lower, key, type);
    if (*status == WKN6_STATUS_SUCCESS && value) *parameter = value;
    else if (*status == WKN6_STATUS_SUCCESS) *status = WKN6_STATUS_FAILURE;
    if (config) Wk6ReleaseConfiguration(config);
}

VOID WK6_API NdisWriteConfiguration(WKN_STATUS *status, PVOID handle,
    PUNICODE_STRING key, PVOID parameter)
{
    WK6_CONFIGURATION *config = Wk6ReferenceConfiguration(handle);
    *status = WKN6_STATUS_FAILURE;
    if (config && lowerNdisWriteConfiguration)
        lowerNdisWriteConfiguration(status, config->Lower, key, parameter);
    if (config) Wk6ReleaseConfiguration(config);
}

VOID WK6_API NdisReadNetworkAddress(WKN_STATUS *status, PVOID *address, PUINT bytes, PVOID handle)
{
    WK6_CONFIGURATION *config = Wk6ReferenceConfiguration(handle);
    *status = WKN6_STATUS_FAILURE;
    *address = NULL;
    *bytes = 0;
    if (config && lowerNdisReadNetworkAddress)
        lowerNdisReadNetworkAddress(status, address, bytes, config->Lower);
    if (config) Wk6ReleaseConfiguration(config);
}

/* WDK 7.1 ndis.h, NdisOpenConfigurationKeyByIndex (up to APC_LEVEL). */
VOID WK6_API NdisOpenConfigurationKeyByIndex(WKN_STATUS *status, PVOID handle, ULONG index,
    PUNICODE_STRING name, PVOID *result)
{
    WK6_CONFIGURATION *config = Wk6ReferenceConfiguration(handle);
    PVOID child = NULL;
    *result = NULL;
    *status = WKN6_STATUS_FAILURE;
    if (config && lowerNdisOpenConfigurationKeyByIndex) {
        lowerNdisOpenConfigurationKeyByIndex(status, config->Lower, index, name, &child);
        if (*status == WKN6_STATUS_SUCCESS)
            *status = Wk6AdoptConfiguration(config->Provider, child, result);
    }
    if (*status != WKN6_STATUS_SUCCESS) {
        name->Buffer = NULL;
        name->Length = name->MaximumLength = 0;
    }
    if (config) Wk6ReleaseConfiguration(config);
}

VOID WK6_API NdisOpenConfigurationKeyByName(WKN_STATUS *status, PVOID handle,
    PUNICODE_STRING name, PVOID *result)
{
    WK6_CONFIGURATION *config = Wk6ReferenceConfiguration(handle);
    PVOID child = NULL;
    *result = NULL;
    *status = WKN6_STATUS_FAILURE;
    if (config && lowerNdisOpenConfigurationKeyByName) {
        lowerNdisOpenConfigurationKeyByName(status, config->Lower, name, &child);
        if (*status == WKN6_STATUS_SUCCESS)
            *status = Wk6AdoptConfiguration(config->Provider, child, result);
    }
    if (config) Wk6ReleaseConfiguration(config);
}

VOID WK6_API NdisCloseConfiguration(PVOID handle)
{
    Wk6CloseConfiguration(handle);
}

VOID WK6_API NdisDprAcquireReadWriteLock(PVOID lock, BOOLEAN write, PVOID state)
{
    NdisAcquireReadWriteLock(lock, write, state);
}

VOID WK6_API NdisDprReleaseReadWriteLock(PVOID lock, PVOID state)
{
    NdisReleaseReadWriteLock(lock, state);
}

VOID WK6_API NdisMGetDeviceProperty(PVOID handle, PDEVICE_OBJECT *pdo, PDEVICE_OBJECT *fdo,
    PDEVICE_OBJECT *next, PVOID *allocated, PVOID *translated)
{
    WK6_ADAPTER *adapter = Wk6ReferenceAdapter(handle);
    if (pdo) *pdo = NULL;
    if (fdo) *fdo = NULL;
    if (next) *next = NULL;
    if (allocated) *allocated = NULL;
    if (translated) *translated = NULL;
    if (adapter && lowerNdisMGetDeviceProperty)
        lowerNdisMGetDeviceProperty(adapter->Lower, pdo, fdo, next, allocated, translated);
    if (adapter) Wk6ReleaseAdapter(adapter);
}

WKN_STATUS WK6_API NdisMRemoveMiniport(PVOID handle)
{
    WK6_ADAPTER *adapter = Wk6ReferenceAdapter(handle);
    WKN_STATUS status = WKN6_STATUS_NOT_SUPPORTED;
    if (adapter && lowerNdisMRemoveMiniport) status = lowerNdisMRemoveMiniport(adapter->Lower);
    if (adapter) Wk6ReleaseAdapter(adapter);
    return status;
}

WKN_STATUS WK6_API NdisAllocateMemory(PVOID *address, UINT bytes, UINT flags,
    PHYSICAL_ADDRESS highest)
{
    if (lowerNdisAllocateMemory) return lowerNdisAllocateMemory(address, bytes, flags, highest);
    *address = NULL;
    return WKN6_STATUS_RESOURCES;
}

VOID WK6_API NdisMInitializeTimer(PVOID timer, PVOID handle, PVOID function, PVOID context)
{
    WK6_ADAPTER *adapter = Wk6ReferenceAdapter(handle);
    if (adapter && lowerNdisMInitializeTimer)
        lowerNdisMInitializeTimer(timer, adapter->Lower, function, context);
    if (adapter) Wk6ReleaseAdapter(adapter);
}

#ifndef WK6_PCI_HW
/* Route A serves these in wkn6hw.c after a scatter-gather registration. */
VOID WK6_API NdisMAllocateSharedMemory(PVOID handle, ULONG bytes, BOOLEAN cached,
    PVOID *address, PHYSICAL_ADDRESS *physical)
{
    WK6_ADAPTER *adapter;
    if (address) *address = NULL;
    if (physical) physical->QuadPart = 0;
    /* WDK 7.1 declares both outputs required by the lower API. */
    if (!address || !physical) return;
    adapter = Wk6ReferenceAdapter(handle);
    if (adapter && lowerNdisMAllocateSharedMemory)
        lowerNdisMAllocateSharedMemory(adapter->Lower, bytes, cached, address, physical);
    if (adapter) Wk6ReleaseAdapter(adapter);
}

VOID WK6_API NdisMFreeSharedMemory(PVOID handle, ULONG bytes, BOOLEAN cached,
    PVOID address, PHYSICAL_ADDRESS physical)
{
    WK6_ADAPTER *adapter = Wk6ReferenceAdapter(handle);
    if (adapter && lowerNdisMFreeSharedMemory)
        lowerNdisMFreeSharedMemory(adapter->Lower, bytes, cached, address, physical);
    if (adapter) Wk6ReleaseAdapter(adapter);
}
#endif

/* Record 0119, easy-names amendment: NdisAllocateMemoryWithTag is the lower
 * provider's, so its free is too; the lower NdisFreeMemory takes no length
 * from a block it allocated without flags (wkndis.c). */
VOID WK6_API NdisFreeMemoryWithTag(PVOID address, ULONG tag)
{
    (void)tag;
    if (address && lowerNdisFreeMemory) lowerNdisFreeMemory(address, 0, 0);
}

/* The lower host owns miniport timer state. Older hosts use the kernel
 * fallback (wkn6hw.c), or the lower one-shot arm. */
VOID WK6_API NdisSetPeriodicTimer(PVOID timer, UINT milliseconds)
{
    if (!timer) return;
    if (lowerNdisSetPeriodicTimer)
        lowerNdisSetPeriodicTimer(timer, milliseconds);
    else if (!Wk6SetPeriodicKernelTimer(timer, milliseconds) && lowerNdisSetTimer)
        lowerNdisSetTimer(timer, milliseconds);
}

VOID WK6_API NdisMUnmapIoSpace(PVOID handle, PVOID address, UINT bytes)
{
    WK6_ADAPTER *adapter = Wk6ReferenceAdapter(handle);
    if (adapter && lowerNdisMUnmapIoSpace) lowerNdisMUnmapIoSpace(adapter->Lower, address, bytes);
    if (adapter) Wk6ReleaseAdapter(adapter);
}

/* Even the largest WDK I/O error log packet is smaller than 256 bytes.
 * C has no va_list entry point for this API. Pass the count unchanged
 * with an argument area large enough for every representable packet. */
VOID __cdecl NdisWriteErrorLogEntry(PVOID handle, ULONG code, ULONG count, ...)
{
    ULONG values[64], i;
    va_list args;
    WK6_ADAPTER *adapter = Wk6ReferenceAdapter(handle);
    if (adapter && lowerErrorLog && count <= sizeof(values) / sizeof(values[0])) {
        va_start(args, count);
        for (i = 0; i < count; ++i) values[i] = va_arg(args, ULONG);
        va_end(args);
        for (; i < sizeof(values) / sizeof(values[0]); ++i) values[i] = 0;
        lowerErrorLog(adapter->Lower, code, count,
            values[0], values[1], values[2], values[3], values[4], values[5], values[6], values[7],
            values[8], values[9], values[10], values[11], values[12], values[13], values[14], values[15],
            values[16], values[17], values[18], values[19], values[20], values[21], values[22], values[23],
            values[24], values[25], values[26], values[27], values[28], values[29], values[30], values[31],
            values[32], values[33], values[34], values[35], values[36], values[37], values[38], values[39],
            values[40], values[41], values[42], values[43], values[44], values[45], values[46], values[47],
            values[48], values[49], values[50], values[51], values[52], values[53], values[54], values[55],
            values[56], values[57], values[58], values[59], values[60], values[61], values[62], values[63]);
    }
    if (adapter) Wk6ReleaseAdapter(adapter);
}
