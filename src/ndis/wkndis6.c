/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkn6core.h"

WKN_STATUS WK6_API NdisAllocateMemoryWithTag(PVOID *address, UINT bytes, ULONG tag);
UINT WK6_API NdisSystemProcessorCount(void);
ULONG WK6_API NdisGetSharedDataAlignment(void);
ULONG WK6_API NdisMGetDmaAlignment(PVOID);
WKN_STATUS WK6_API NdisMQueryAdapterInstanceName(PUNICODE_STRING, PVOID);
PVOID WK6_API Wk6RouteGetRoutineAddress(PUNICODE_STRING);
BOOLEAN WK6_API NdisWaitEvent(PVOID event, UINT milliseconds);
VOID WK6_API NdisDprAcquireReadWriteLock(PVOID, BOOLEAN, PVOID);
VOID WK6_API NdisDprReleaseReadWriteLock(PVOID, PVOID);
VOID WK6_API NdisAcquireReadWriteLock(PVOID lock, BOOLEAN write, PVOID state);
VOID WK6_API NdisCloseFile(PVOID file);
VOID WK6_API NdisFreeMemory(PVOID address, UINT bytes, UINT flags);
VOID WK6_API NdisInitializeEvent(PVOID event);
VOID WK6_API NdisInitializeReadWriteLock(PVOID lock);
VOID WK6_API NdisInitializeString(PUNICODE_STRING string, PUCHAR text);
VOID WK6_API NdisMCancelTimer(PVOID timer, PBOOLEAN cancelled);
WKN_STATUS WK6_API NdisAllocateMemory(PVOID *address, UINT bytes, UINT flags, PHYSICAL_ADDRESS highest);
VOID WK6_API NdisCancelTimer(WKN_NDIS_TIMER *timer, PBOOLEAN cancelled);
BOOLEAN WK6_API NdisEqualString(PUNICODE_STRING a, PUNICODE_STRING b, BOOLEAN insensitive);
VOID WK6_API NdisInitAnsiString(PANSI_STRING destination, PCSZ source);
VOID WK6_API NdisInitUnicodeString(PUNICODE_STRING destination, PCWSTR source);
VOID WK6_API NdisInitializeTimer(WKN_NDIS_TIMER *timer, WK6_TIMER_FUNCTION function, PVOID context);
VOID WK6_API NdisMSetTimer(WKN_MINIPORT_TIMER *timer, UINT milliseconds);
VOID WK6_API NdisMSetPeriodicTimer(PVOID timer, UINT milliseconds);
VOID WK6_API NdisMSleep(ULONG microseconds);
VOID WK6_API NdisMapFile(WKN_STATUS *status, PVOID *address, PVOID file);
VOID WK6_API NdisOpenFile(WKN_STATUS *status, PVOID *file, PUINT bytes,
    PUNICODE_STRING name, PHYSICAL_ADDRESS highest);
VOID WK6_API NdisReleaseReadWriteLock(PVOID lock, PVOID state);
VOID WK6_API NdisResetEvent(PVOID event);
VOID WK6_API NdisSetEvent(PVOID event);
VOID WK6_API NdisSetTimer(PVOID timer, UINT milliseconds);
VOID WK6_API NdisUnmapFile(PVOID file);
VOID WK6_API NdisReadConfiguration(WKN_STATUS *status, PVOID *parameter, PVOID handle,
    PUNICODE_STRING key, ULONG type);
VOID WK6_API NdisWriteConfiguration(WKN_STATUS *status, PVOID handle,
    PUNICODE_STRING key, PVOID parameter);
VOID WK6_API NdisReadNetworkAddress(WKN_STATUS *status, PVOID *address, PUINT bytes, PVOID handle);
VOID WK6_API NdisOpenConfigurationKeyByIndex(WKN_STATUS *status, PVOID handle, ULONG index,
    PUNICODE_STRING name, PVOID *result);
VOID WK6_API NdisOpenConfigurationKeyByName(WKN_STATUS *status, PVOID handle,
    PUNICODE_STRING name, PVOID *result);
VOID WK6_API NdisCloseConfiguration(PVOID handle);
VOID WK6_API NdisMGetDeviceProperty(PVOID handle, PDEVICE_OBJECT *pdo, PDEVICE_OBJECT *fdo,
    PDEVICE_OBJECT *next, PVOID *allocated, PVOID *translated);
WKN_STATUS WK6_API NdisMRemoveMiniport(PVOID handle);
VOID WK6_API NdisMInitializeTimer(PVOID timer, PVOID handle, PVOID function, PVOID context);
VOID WK6_API NdisMAllocateSharedMemory(PVOID handle, ULONG bytes, BOOLEAN cached,
    PVOID *address, PHYSICAL_ADDRESS *physical);
VOID WK6_API NdisMFreeSharedMemory(PVOID handle, ULONG bytes, BOOLEAN cached,
    PVOID address, PHYSICAL_ADDRESS physical);
VOID WK6_API NdisMUnmapIoSpace(PVOID handle, PVOID address, UINT bytes);
VOID __cdecl NdisWriteErrorLogEntry(PVOID handle, ULONG code, ULONG count, ...);
/* Record 0119, easy-names amendment (wkn6names.c). */
VOID WK6_API NdisFreeMemoryWithTag(PVOID address, ULONG tag);
VOID WK6_API NdisSetPeriodicTimer(PVOID timer, UINT milliseconds);
VOID WK6_API NdisAcquireSpinLock(WKN_SPIN_LOCK *lock);
VOID WK6_API NdisAllocateSpinLock(WKN_SPIN_LOCK *lock);
VOID WK6_API NdisDprAcquireSpinLock(WKN_SPIN_LOCK *lock);
VOID WK6_API NdisDprReleaseSpinLock(WKN_SPIN_LOCK *lock);
VOID WK6_API NdisFreeSpinLock(WKN_SPIN_LOCK *lock);
VOID WK6_API NdisReleaseSpinLock(WKN_SPIN_LOCK *lock);
VOID WK6_API NdisGetCurrentProcessorCpuUsage(PULONG usage);

#if !defined(WK6_TEST) || defined(WK6_ROUTE_A_TEST)
PVOID WK6_API Wk6RouteAllocateMemory(PVOID, WKN6_U32, WKN6_U32, int);
VOID WK6_API Wk6RouteFreeMemory(PVOID, UINT, UINT);
VOID WK6_API Wk6RouteFreeMemoryWithTagPriority(PVOID, PVOID, WKN6_U32);
VOID WK6_API Wk6RouteFreeMemoryWithTag(PVOID, WKN6_U32);
#endif

static WK6_BENEATH route;
static BOOLEAN routeBound;

VOID NTAPI WkNdisSetBootLevels(ULONG cap, ULONG ignore)
{
    unsigned notes;
    Wk6SetImageLevel(WkN6ReportedLevel(cap != 0 && ignore != 1, 4, 4, cap, &notes));
}

#if !defined(WK6_TEST) || defined(WK6_ROUTE_A_TEST)
static ULONG readDword(HANDLE key, PCWSTR setting)
{
    UNICODE_STRING name;
    ULONG bytes;
    ULONG data[(FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG) + 3) / 4];
    PKEY_VALUE_PARTIAL_INFORMATION value = (PKEY_VALUE_PARTIAL_INFORMATION)data;
    RtlInitUnicodeString(&name, setting);
    if (!NT_SUCCESS(ZwQueryValueKey(key, &name, KeyValuePartialInformation,
        value, sizeof(data), &bytes)) || bytes != FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG) ||
        value->Type != REG_DWORD ||
        value->DataLength != sizeof(ULONG)) return 0;
    return *(ULONG *)value->Data;
}
#endif

NTSTATUS NTAPI DllInitialize(PUNICODE_STRING path)
{
#if !defined(WK6_TEST) || defined(WK6_ROUTE_A_TEST)
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    if (path && path->Buffer) {
        InitializeObjectAttributes(&attributes, path, OBJ_CASE_INSENSITIVE, NULL, NULL);
        if (NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &attributes))) {
            ULONG cap = readDword(key, L"NdisMaxLevel");
            ULONG ignore = readDword(key, L"IgnoreLevels");
            ULONG disabled = readDword(key, L"WkNdis6Disabled");
            ZwClose(key);
            if (disabled == 1) return STATUS_INVALID_DEVICE_REQUEST;
            WkNdisSetBootLevels(cap, ignore);
        }
    }
#else
    (void)path;
#endif
    return STATUS_SUCCESS;
}

/* These routes offer a non-MDL NDIS_BUFFER ABI. A route that can reclaim
 * send MDLs uses CopySendMdls even if the native buffers are MDLs. */
BOOLEAN WK6_API Wk6BindRoute(const WK6_BENEATH *lower, const WK6_KERNEL *kernel, ULONG vmmVersion)
{
    if (routeBound || !Wk6CanBind(lower) || !Wk6BindNbl(kernel)) return FALSE;
    route = *lower;
    if (vmmVersion == 0x0400 || vmmVersion == 0x040a || vmmVersion == 0x045a)
        route.CopyPackets = TRUE;
    if (route.CopyPackets) route.CopySendMdls = TRUE;
    routeBound = (BOOLEAN)Wk6Bind(&route);
    return routeBound;
}

/* The PE export table and this lookup expose the same vendor entry points.
 * PE export names are case-sensitive; a missing name has no address. */
static const struct {
    const char *Name;
    PVOID Address;
} names[] = {
#define EXPORT(name) { #name, (PVOID)name }
    EXPORT(NdisAcquireRWLockRead),
    EXPORT(NdisAcquireRWLockWrite),
    EXPORT(NdisAcquireReadWriteLock),
    EXPORT(NdisAdvanceNetBufferDataStart),
    EXPORT(NdisAllocateIoWorkItem),
    EXPORT(NdisAllocateMdl),
    EXPORT(NdisAllocateMemoryWithTag),
#if !defined(WK6_TEST) || defined(WK6_ROUTE_A_TEST)
    { "NdisAllocateMemoryWithTagPriority", (PVOID)Wk6RouteAllocateMemory },
#else
    EXPORT(NdisAllocateMemoryWithTagPriority),
#endif
    EXPORT(NdisAllocateNetBuffer),
    EXPORT(NdisAllocateNetBufferAndNetBufferList),
    EXPORT(NdisAllocateNetBufferList),
    EXPORT(NdisAllocateNetBufferListPool),
    EXPORT(NdisAllocateNetBufferPool),
    EXPORT(NdisAllocateRWLock),
    EXPORT(NdisAllocateTimerObject),
    EXPORT(NdisCancelTimerObject),
    EXPORT(NdisCloseConfiguration),
    EXPORT(NdisCloseFile),
    EXPORT(NdisConvertNdisStatusToNtStatus),
    EXPORT(NdisConvertNtStatusToNdisStatus),
    EXPORT(NdisCopyFromNetBufferToNetBuffer),
    EXPORT(NdisDeregisterDeviceEx),
    EXPORT(NdisFreeIoWorkItem),
    EXPORT(NdisFreeMdl),
#if !defined(WK6_TEST) || defined(WK6_ROUTE_A_TEST)
    { "NdisFreeMemory", (PVOID)Wk6RouteFreeMemory },
#else
    EXPORT(NdisFreeMemory),
#endif
    EXPORT(NdisFreeNetBuffer),
    EXPORT(NdisFreeNetBufferList),
    EXPORT(NdisFreeNetBufferListPool),
    EXPORT(NdisFreeNetBufferPool),
    EXPORT(NdisFreeRWLock),
    EXPORT(NdisFreeTimerObject),
    EXPORT(NdisGetDataBuffer),
    EXPORT(NdisGetDeviceReservedExtension),
    { "NdisGetRoutineAddress", (PVOID)Wk6RouteGetRoutineAddress },
    EXPORT(NdisGetSharedDataAlignment),
    EXPORT(NdisGetProcessorInformationEx),
    EXPORT(NdisGetSystemUpTimeEx),
    EXPORT(NdisGetVersion),
    EXPORT(NdisInitializeEvent),
    EXPORT(NdisInitializeReadWriteLock),
    EXPORT(NdisInitializeString),
    EXPORT(NdisMAllocateNetBufferSGList),
    EXPORT(NdisMAllocatePort),
    EXPORT(NdisMAllocateSharedMemory),
    /* Record 0149: asynchronous shared memory, its own block. */
    EXPORT(NdisMAllocateSharedMemoryAsync),
    { "NdisMAllocateSharedMemoryAsyncEx", (PVOID)NdisMAllocateSharedMemoryAsync },
    EXPORT(NdisMCancelTimer),
    EXPORT(NdisMDeregisterInterruptEx),
    EXPORT(NdisMDeregisterIoPortRange),
    EXPORT(NdisMDeregisterMiniportDriver),
    EXPORT(NdisMDeregisterScatterGatherDma),
    EXPORT(NdisMFreeNetBufferSGList),
    EXPORT(NdisMFreePort),
    EXPORT(NdisMFreeSharedMemory),
    EXPORT(NdisMGetBusData),
    EXPORT(NdisMGetDeviceProperty),
    EXPORT(NdisMGetDmaAlignment),
    EXPORT(NdisMQueryAdapterInstanceName),
    EXPORT(NdisMIdleNotificationComplete),
    EXPORT(NdisMIdleNotificationCompleteEx),
    EXPORT(NdisMIdleNotificationConfirm),
    EXPORT(NdisMIndicateReceiveNetBufferLists),
    EXPORT(NdisMIndicateStatusEx),
    EXPORT(NdisMInitializeTimer),
    EXPORT(NdisMMapIoSpace),
    EXPORT(NdisMNetPnPEvent),
    EXPORT(NdisMOidRequestComplete),
    EXPORT(NdisMPauseComplete),
    EXPORT(NdisMQueueDpcEx),
    EXPORT(NdisMRegisterInterruptEx),
    EXPORT(NdisMRegisterIoPortRange),
    EXPORT(NdisMRegisterMiniportDriver),
    EXPORT(NdisMRegisterScatterGatherDma),
    EXPORT(NdisMRemoveMiniport),
    EXPORT(NdisMResetComplete),
    EXPORT(NdisMResetMiniport),
    EXPORT(NdisMRestartComplete),
    EXPORT(NdisMSendNetBufferListsComplete),
    EXPORT(NdisMSetBusData),
    EXPORT(NdisMSetMiniportAttributes),
    EXPORT(NdisMSetPeriodicTimer),
    EXPORT(NdisMSleep),
    EXPORT(NdisMSynchronizeWithInterruptEx),
    EXPORT(NdisMUnmapIoSpace),
    EXPORT(NdisMapFile),
    EXPORT(NdisOpenConfigurationEx),
    EXPORT(NdisOpenConfigurationKeyByIndex),
    EXPORT(NdisOpenConfigurationKeyByName),
    EXPORT(NdisOpenFile),
    EXPORT(NdisQueueIoWorkItem),
    EXPORT(NdisReadConfiguration),
    EXPORT(NdisReadNetworkAddress),
    EXPORT(NdisRegisterDeviceEx),
    EXPORT(NdisReleaseRWLock),
    EXPORT(NdisReleaseReadWriteLock),
    EXPORT(NdisResetEvent),
    EXPORT(NdisRetreatNetBufferDataStart),
    EXPORT(NdisSetEvent),
    EXPORT(NdisSetOptionalHandlers),
    EXPORT(NdisSetTimer),
    EXPORT(NdisSetTimerObject),
    EXPORT(NdisSystemProcessorCount),
    EXPORT(NdisUnmapFile),
    EXPORT(NdisWaitEvent),
    EXPORT(NdisWriteConfiguration),
    EXPORT(NdisWriteErrorLogEntry),

    /* Record 0119, processor-counts amendment */
    EXPORT(NdisGetCurrentProcessorCounts),
    /* Record 0119, easy-names amendment: miniport-callable NDIS 6 names. */
    EXPORT(NdisActiveGroupCount),
    EXPORT(NdisMaxGroupCount),
    EXPORT(NdisGroupMaxProcessorCount),
    EXPORT(NdisGroupActiveProcessorCount),
    EXPORT(NdisGroupActiveProcessorMask),
    EXPORT(NdisSystemActiveProcessorCount),
    EXPORT(NdisCurrentGroupAndProcessor),
    EXPORT(NdisCurrentProcessorIndex),
    EXPORT(NdisProcessorNumberToIndex),
    EXPORT(NdisProcessorIndexToNumber),
    EXPORT(NdisGetProcessorInformation),
    EXPORT(NdisGetRssProcessorInformation),
    EXPORT(NdisGetHypervisorInfo),
#if !defined(WK6_TEST) || defined(WK6_ROUTE_A_TEST)
    { "NdisFreeMemoryWithTag", (PVOID)Wk6RouteFreeMemoryWithTag },
    { "NdisFreeMemoryWithTagPriority", (PVOID)Wk6RouteFreeMemoryWithTagPriority },
#else
    EXPORT(NdisFreeMemoryWithTag),
    EXPORT(NdisFreeMemoryWithTagPriority),
#endif
    EXPORT(NdisSetPeriodicTimer),
    EXPORT(NdisSetCoalescableTimerObject),
    EXPORT(NdisGetPoolFromNetBufferList),
    EXPORT(NdisGetPoolFromNetBuffer),
    EXPORT(NdisGetNetBufferListProtocolId),
    EXPORT(NdisQueryNetBufferPhysicalCount),
    EXPORT(NdisAdjustNetBufferCurrentMdl),
    EXPORT(NdisAdvanceNetBufferListDataStart),
    EXPORT(NdisRetreatNetBufferListDataStart),

    /* Record 0119, spin-lock and CPU-usage amendment */
    EXPORT(NdisAcquireSpinLock),
    EXPORT(NdisAllocateSpinLock),
    EXPORT(NdisDprAcquireSpinLock),
    EXPORT(NdisDprReleaseSpinLock),
    EXPORT(NdisFreeSpinLock),
    EXPORT(NdisReleaseSpinLock),
    EXPORT(NdisGetCurrentProcessorCpuUsage),
    EXPORT(NdisAllocateMemory),
    EXPORT(NdisCancelTimer),
    EXPORT(NdisEqualString),
    EXPORT(NdisInitAnsiString),
    EXPORT(NdisInitUnicodeString),
    EXPORT(NdisInitializeTimer),
    EXPORT(NdisMSetTimer),
    EXPORT(NdisAllocateNetBufferListContext),
    EXPORT(NdisFreeNetBufferListContext),
    EXPORT(NdisAllocateNetBufferMdlAndData),
    EXPORT(NdisCopySendNetBufferListInfo),
    EXPORT(NdisCopyReceiveNetBufferListInfo),
    EXPORT(NdisAllocateCloneOidRequest),
    EXPORT(NdisFreeCloneOidRequest),
    EXPORT(NdisAllocateGenericObject),
    EXPORT(NdisFreeGenericObject),
    EXPORT(NdisGetPacketFromNetBufferList),
    EXPORT(NdisDprAcquireReadWriteLock),
    EXPORT(NdisDprReleaseReadWriteLock),
    EXPORT(NdisMQueueDpc),
    EXPORT(NdisMRequestDpc),
    EXPORT(NdisMDirectOidRequestComplete),
    /* Record 0085, section 13: layer-owned interface registry. */
    EXPORT(NdisIfRegisterProvider),
    EXPORT(NdisIfDeregisterProvider),
    EXPORT(NdisIfRegisterInterface),
    EXPORT(NdisIfDeregisterInterface),
    EXPORT(NdisIfAllocateNetLuidIndex),
    EXPORT(NdisIfFreeNetLuidIndex),
    EXPORT(NdisIfGetInterfaceIndexFromNetLuid),
    EXPORT(NdisIfGetNetLuidFromInterfaceIndex),
    EXPORT(NdisIfAddIfStackEntry),
    EXPORT(NdisIfDeleteIfStackEntry),
    /* Record 0119, hard-names amendment. */
    EXPORT(NdisAllocateCloneNetBufferList),
    EXPORT(NdisFreeCloneNetBufferList),
    EXPORT(NdisAllocateFragmentNetBufferList),
    EXPORT(NdisFreeFragmentNetBufferList),
    EXPORT(NdisAllocateReassembledNetBufferList),
    EXPORT(NdisFreeReassembledNetBufferList),
    EXPORT(NdisBuildScatterGatherList),
    EXPORT(NdisFreeScatterGatherList),
    EXPORT(NdisMConfigMSIXTableEntry),
#undef EXPORT
    { NULL, NULL }
};

PVOID WK6_API Wk6Lookup(const char *name)
{
    unsigned i;
    if (!name) return NULL;
    for (i = 0; names[i].Name; ++i) {
        const char *a = names[i].Name, *b = name;
        while (*a && *a == *b) { ++a; ++b; }
        if (*a == *b) return names[i].Address;
    }
    return NULL;
}

/* Record 0119, section 4.3: NdisGetRoutineAddress answers the layer's own
 * names, as a static import binds them, and NULL for any other; the lower
 * lookup would hand out WKNDIS.SYS names that take its own handles. */
PVOID WK6_API Wk6RouteGetRoutineAddress(PUNICODE_STRING name)
{
    unsigned i, count, k;
    if (!name || !name->Buffer) return NULL;
    count = name->Length / sizeof(WCHAR);
    for (i = 0; names[i].Name; ++i) {
        const char *entry = names[i].Name;
        for (k = 0; k < count && entry[k] && (WCHAR)(unsigned char)entry[k] == name->Buffer[k]; ++k) ;
        if (k == count && !entry[k]) return names[i].Address;
    }
    return NULL;
}

static VOID NTAPI unload(PDRIVER_OBJECT object)
{
    /* Hosted callers pin the library. A native driver object has no device
     * objects or allocations owned by DriverEntry. */
    (void)object;
    Wk6FreeInterfaces();
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT object, PUNICODE_STRING path)
{
    object->DriverUnload = unload;
    return DllInitialize(path);
}

/* Route A is part of the hosted library image. The other routes bind their
 * own beneath tables through Wk6BindRoute. */
#if !defined(WK6_TEST) || defined(WK6_ROUTE_A_TEST)
#include "wkn6routea.c"
#endif
