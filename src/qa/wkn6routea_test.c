/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkndis_kern.h"
#include "wkn6core.h"
#include "wkn6routea.h"
#include "wkndisif.h"
#include "wkndisnode.h"
#include "../include/wknwpaif.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <malloc.h>
#include <process.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
/* wkn6routea.c: the tagged frees (record 0119, question 1047). */
VOID WK6_API Wk6RouteFreeMemoryWithTag(PVOID, WKN6_U32);
VOID WK6_API Wk6RouteFreeMemoryWithTagPriority(PVOID, PVOID, WKN6_U32);


#define VENDOR_OID 0xff010201U
#define CHECK(test) do { ++checks; KCHECK(test); } while (0)
static void settle(void);

extern const WKN_ANCHOR WkNdisAnchor;
PVOID NTAPI NdisGetRoutineAddress(PUNICODE_STRING);
const WK_ROUTE_A_HOST *NTAPI WkNdisRouteA2(void);
VOID NTAPI WkNdisRouteARequestReset(PVOID);
BOOLEAN NTAPI WkNdisDoorOn(PDRIVER_OBJECT);
BOOLEAN NTAPI WkNdisDoorDispatch(PDEVICE_OBJECT, PIRP, NTSTATUS *);
VOID NTAPI WkNdisDeviceDeleted(PVOID);
PVOID NTAPI WkNdisDeviceDeleting(PDEVICE_OBJECT);
BOOLEAN NTAPI WkNdisHostOwns(PDEVICE_OBJECT);
BOOLEAN NTAPI WkNdisHostDispatch(PDEVICE_OBJECT, PIRP, NTSTATUS *);
BOOLEAN NTAPI WkNdisHostRetired(PDEVICE_OBJECT, PIRP, NTSTATUS *);
VOID NTAPI Wk6HostedEntryResult(PDRIVER_OBJECT, NTSTATUS);
VOID NTAPI Wk5_WkNdisSetBootLevels(ULONG, ULONG);
NTSTATUS NTAPI Wk5_DllInitialize(PUNICODE_STRING);
NTSTATUS NTAPI DllInitialize(PUNICODE_STRING);

static unsigned checks, workCalls, timerCalls;
static unsigned minor, resetLookups, providerResets;
static int legacyProvider, failedInitializeVariant;
static WK_ROUTE_A_HOST *legacyHost;
#ifndef _WIN32
static void *hostPages;
static size_t hostPageSize;
#endif
static unsigned adds, removes, initializes, restarts, pauses, halts, unloads, pnpEvents;
static unsigned starts, failedStarts, filters, pnpStartsBelow, pnpFiltersBelow;
static WKN6_STATUS startResult, filterResult;
static PDEVICE_OBJECT pnpPdo;
static unsigned vendorAdds, vendorIrps, vendorUnloads, oldInits, oldHalts;
static KEVENT controlEntered, controlCanReturn, routeWithdrawn;
static unsigned sends, receives, returns, requests, resets, linkUp, withdrawn;
static unsigned sendCallbacks, requestCallbacks, resetCallbacks, statusEnds, speedChanges;
static ULONG sendStatus, oidStatus, resetStatus;
static WKN6_U32 haltAction;
static PDRIVER_OBJECT driverObject;
static PVOID driverHandle, adapterHandle;
ULONG WK6_API Wk5_NdisMGetDmaAlignment(PVOID);
ULONG WK6_API Wk5_NdisGetSharedDataAlignment(void);
static WKN6_NET_BUFFER_LIST *pendingSend;
static WKN6_OID_REQUEST *pendingOid;
static BOOLEAN pendSend, pendOid, finishInSurprise, completeResetOnAbort;
static unsigned drainOrder, surpriseOrder, haltOrder, withdrawOrder;
static ULONG oidValue;
static UNICODE_STRING path;
static int addContext;
static const WKN_HOST_INTERFACE *table;
static const UCHAR address[6] = { 2, 1, 2, 3, 4, 6 };
static UCHAR frame[60];
static const WKN6_U32 addressingOids[] = { WKN6_OID_802_3_MULTICAST_LIST,
    WKN6_OID_GEN_CURRENT_LOOKAHEAD, WKN6_OID_GEN_CURRENT_PACKET_FILTER };
static const UCHAR multicast[6] = { 1, 0, 0x5e, 0, 0, 1 };
static const WKN6_U32 lookahead = 128, filter = 1;
static unsigned addressingSets, addressingDone;
static int trackAddressing;
static int doorVariant, explicitWithdraw;
static int noDeletionReport;
static PDEVICE_OBJECT hostFdo;           /* never to reach a vendor routine */
static volatile int senderStop;

static const WK_ROUTE_A_HOST *NTAPI legacyRouteQuery(void)
{
    return legacyHost;
}

static void prepareLegacyHost(void)
{
    size_t bytes = offsetof(WK_ROUTE_A_HOST, Version) + sizeof(legacyHost->Version);
    CHECK(bytes == sizeof(WK_ROUTE_A_HOST));
#ifdef _WIN32
    legacyHost = malloc(bytes);
    CHECK(legacyHost);
#else
    int fd;
    long pageSize = sysconf(_SC_PAGESIZE);
    CHECK(pageSize > 0 && (size_t)pageSize >= bytes);
    hostPageSize = (size_t)pageSize;
    fd = open("/dev/zero", O_RDWR);
    CHECK(fd >= 0);
    hostPages = mmap(NULL, 2 * hostPageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    CHECK(!close(fd) && hostPages != MAP_FAILED);
    CHECK(!mprotect((char *)hostPages + hostPageSize, hostPageSize, PROT_NONE));
    legacyHost = (WK_ROUTE_A_HOST *)((char *)hostPages + hostPageSize - bytes);
#endif
    memcpy(legacyHost, WkNdisRouteA2(), bytes);
}

static VOID NTAPI providerReset(PVOID handle)
{
    ++providerResets;
    WkNdisRouteARequestReset(handle);
}

/* The host's NdisMRegisterMiniport, as the route A layer calls it: a
 * request for a vendor device sent once the host's entries are on the
 * driver object, before the layer binds (record 0030, section 3.4f). */
static WKN_STATUS (WK6_API *realRegister)(PVOID, WKN_CHARS *, UINT);
static PDEVICE_OBJECT probeDevice;
static PDRIVER_DISPATCH probeLayer;
static NTSTATUS probeStatus;
static unsigned probeIrps;

static WKN_STATUS WK6_API probeRegister(PVOID wrapper, WKN_CHARS *chars, UINT size)
{
    WKN_STATUS status = realRegister(wrapper, chars, size);
    PDEVICE_OBJECT device = probeDevice;
    if (device) {
        probeDevice = NULL;
        CHECK(device->DriverObject->MajorFunction[IRP_MJ_SYSTEM_CONTROL] != probeLayer);
        probeStatus = kern_irp(device, IRP_MJ_SYSTEM_CONTROL, 0);
        ++probeIrps;
    }
    return status;
}

static VOID (WK6_API *realFree)(PVOID, UINT, UINT);
static PVOID expectedFree;
static int skipExpectedFree, forbidNativeFree;
static unsigned nativeFrees;

static VOID WK6_API captureFree(PVOID address, UINT bytes, UINT flags)
{
    ++nativeFrees;
    CHECK(!forbidNativeFree);
    if (expectedFree) {
        CHECK(address == expectedFree && bytes == 107 && flags == 0x12);
        expectedFree = NULL;
        /* An interior pointer must reach the native provider. Stop at the
         * mock boundary because it cannot be freed as a pool allocation. */
        if (skipExpectedFree) return;
    }
    realFree(address, bytes, flags);
}

static PVOID hostLookup(const char *name)
{
    PVOID found;
    UNICODE_STRING key;
    WCHAR wide[80];
    unsigned i;
    if (!strcmp(name, "WkNdisRouteA2"))
        return legacyProvider ? (PVOID)legacyRouteQuery : (PVOID)WkNdisRouteA2;
    if (!strcmp(name, "WkNdisDoorOn")) return legacyProvider ? NULL : (PVOID)WkNdisDoorOn;
    if (!strcmp(name, "WkNdisDoorDispatch")) return legacyProvider ? NULL : (PVOID)WkNdisDoorDispatch;
    if (!strcmp(name, "WkNdisRouteARequestReset")) {
        ++resetLookups;
        return legacyProvider ? NULL : (PVOID)providerReset;
    }
    /* The backend loads the host and says it reports deletions before the
     * layer reads the host's names (WDMHOST.SYS's WhNdisLookup), and this
     * test's kernel reports them as WDMHOST.SYS does. */
    if (!strcmp(name, "WkNdisHostOwns")) {
        if (!noDeletionReport) {
            WkNdisDeviceDeleted(NULL);
            kern_delete_report(WkNdisDeviceDeleting, WkNdisDeviceDeleted);
        }
        return (PVOID)WkNdisHostOwns;
    }
    if (!strcmp(name, "WkNdisHostDispatch")) return (PVOID)WkNdisHostDispatch;
    if (!strcmp(name, "WkNdisHostRetired")) return (PVOID)WkNdisHostRetired;
    CHECK(strlen(name) < sizeof(wide) / sizeof(wide[0]));
    for (i = 0; name[i]; ++i) wide[i] = (WCHAR)name[i];
    wide[i] = 0;
    RtlInitUnicodeString(&key, wide);
    found = NdisGetRoutineAddress(&key);
    if (found && !strcmp(name, "NdisMRegisterMiniport")) {
        realRegister = (WKN_STATUS (WK6_API *)(PVOID, WKN_CHARS *, UINT))found;
        return (PVOID)probeRegister;
    }
    if (found && !strcmp(name, "NdisFreeMemory")) {
        realFree = (VOID (WK6_API *)(PVOID, UINT, UINT))found;
        return (PVOID)captureFree;
    }
    return found;
}

static const char *missingLowerName;

static PVOID incompleteHostLookup(const char *name)
{
    if (!strcmp(name, missingLowerName)) return NULL;
    return hostLookup(name);
}

static void checkIncompleteLower(void)
{
    static const char *const requiredNames[] = {
        "NdisMResetComplete",
        "NdisAcquireSpinLock",
        "NdisAllocateSpinLock",
        "NdisDprAcquireSpinLock",
        "NdisDprReleaseSpinLock",
        "NdisFreeSpinLock",
        "NdisReleaseSpinLock"
    };
    unsigned i;
    for (i = 0; i < sizeof(requiredNames) / sizeof(requiredNames[0]); ++i) {
        missingLowerName = requiredNames[i];
        CHECK(!Wk6BindLowerNames(incompleteHostLookup));
        CHECK(!resetLookups);
    }
}

static void checkSpinLocks(void)
{
    typedef VOID (WK6_API *SPIN)(WKN_SPIN_LOCK *);
    SPIN allocate = (SPIN)Wk6Lookup("NdisAllocateSpinLock");
    SPIN acquire = (SPIN)Wk6Lookup("NdisAcquireSpinLock");
    SPIN release = (SPIN)Wk6Lookup("NdisReleaseSpinLock");
    SPIN acquireDpr = (SPIN)Wk6Lookup("NdisDprAcquireSpinLock");
    SPIN releaseDpr = (SPIN)Wk6Lookup("NdisDprReleaseSpinLock");
    SPIN freeLock = (SPIN)Wk6Lookup("NdisFreeSpinLock");
    WKN_SPIN_LOCK lock = { 99, DISPATCH_LEVEL };
    KIRQL old;
    int locks = kern_locks();

    _Static_assert(sizeof(lock.SpinLock) == sizeof(KSPIN_LOCK), "NDIS spin lock width");
    CHECK(allocate && acquire && release && acquireDpr && releaseDpr && freeLock);
    CHECK(kern_irql() == PASSIVE_LEVEL);
    allocate(&lock);
    CHECK(!lock.SpinLock);
    acquire(&lock);
    CHECK(lock.SpinLock && lock.OldIrql == PASSIVE_LEVEL);
    CHECK(kern_irql() == DISPATCH_LEVEL && kern_locks() == locks + 1);
    release(&lock);
    CHECK(!lock.SpinLock && kern_irql() == PASSIVE_LEVEL && kern_locks() == locks);

    KeRaiseIrql(DISPATCH_LEVEL, &old);
    acquireDpr(&lock);
    CHECK(lock.SpinLock && lock.OldIrql == DISPATCH_LEVEL);
    CHECK(kern_irql() == DISPATCH_LEVEL && kern_locks() == locks + 1);
    releaseDpr(&lock);
    CHECK(!lock.SpinLock && kern_irql() == DISPATCH_LEVEL && kern_locks() == locks);
    KeLowerIrql(old);
    freeLock(&lock);
}

/* The test's PFN list models one already mapped page. The bridge still
 * allocates its target MDL and uses the real WDM calling form at the seam. */
VOID IoBuildPartialMdl(PMDL source, PMDL target, PVOID va, ULONG bytes);
VOID IoBuildPartialMdl(PMDL source, PMDL target, PVOID va, ULONG bytes)
{
    size_t offset = (PUCHAR)va - (PUCHAR)MmGetMdlVirtualAddress(source);
    CHECK(!target->Next && offset + bytes <= source->ByteCount && target->ByteCount == bytes);
    target->MappedSystemVa = (PUCHAR)source->MappedSystemVa + offset;
    target->MdlFlags = MDL_MAPPED_TO_SYSTEM_VA;
}

static WKN6_OBJECT_HEADER header(unsigned type, unsigned revision, unsigned size)
{
    WKN6_OBJECT_HEADER h;
    h.Type = type;
    h.Revision = revision;
    h.Size = size;
    return h;
}

static void checkConfig(PVOID owner)
{
    WK6_CONFIGURATION_OBJECT config;
    PVOID result, parameter;
    UNICODE_STRING keyword;
    WKN_STATUS status;
    struct { ULONG Type; union { ULONG Integer; UNICODE_STRING String; } Data; } *value;
    VOID (WK6_API *read)(WKN_STATUS *, PVOID *, PVOID, PUNICODE_STRING, ULONG);
    VOID (WK6_API *close)(PVOID) = (VOID (WK6_API *)(PVOID))Wk6Lookup("NdisCloseConfiguration");
    config.Header = header(0xa9, 1, WKN6_THROUGH(WK6_CONFIGURATION_OBJECT, Flags));
    config.NdisHandle = owner;
    config.Flags = 0;
    CHECK(NdisOpenConfigurationEx(&config, &result) == WKN6_STATUS_SUCCESS);
    CHECK(result && *(WKN6_U32 *)result == WK6_CONFIGURATION_SIGNATURE);
    RtlInitUnicodeString(&keyword, L"ndisversion");
    read = (VOID (WK6_API *)(WKN_STATUS *, PVOID *, PVOID, PUNICODE_STRING, ULONG))
        Wk6Lookup("NdisReadConfiguration");
    read(&status, &parameter, result, &keyword, 0);
    value = parameter;
    CHECK(status == WKN_SUCCESS && value && !value->Type && value->Data.Integer == NdisGetVersion());
    if (owner == adapterHandle) {
        CHECK(pnpPdo != NULL);
    }
    if (owner == adapterHandle && pnpPdo) {
        /* Record 0117, section 4: the layer's handles, the adapter's root
         * and its subkeys by name and by index, are told the saved level,
         * 6.20 here, whatever the registry holds, in each numeric read. */
        static const ULONG stored51 = 0x00050001U;
        static const WCHAR stored51Text[] = L"50001";
        VOID (WK6_API *openName)(WKN_STATUS *, PVOID, PUNICODE_STRING, PVOID *) =
            (VOID (WK6_API *)(WKN_STATUS *, PVOID, PUNICODE_STRING, PVOID *))
            Wk6Lookup("NdisOpenConfigurationKeyByName");
        VOID (WK6_API *openIndex)(WKN_STATUS *, PVOID, ULONG, PUNICODE_STRING, PVOID *) =
            (VOID (WK6_API *)(WKN_STATUS *, PVOID, ULONG, PUNICODE_STRING, PVOID *))
            Wk6Lookup("NdisOpenConfigurationKeyByIndex");
        UNICODE_STRING subName, name;
        PVOID sub;
        ULONG t, i, children = 0;
        CHECK(NdisGetVersion() == 0x00060014U);
        kern_reg_set(pnpPdo, "NdisVersion", REG_DWORD, &stored51, sizeof(stored51));
        kern_reg_subkey(pnpPdo, "Keyword");
        kern_reg_set(pnpPdo, "Keyword\\NdisVersion", REG_SZ, stored51Text, sizeof(stored51Text));
        for (t = 0; t < 2; ++t) {
            read(&status, &parameter, result, &keyword, t);
            value = parameter;
            CHECK(status == WKN_SUCCESS && value && value->Type == t && value->Data.Integer == 0x00060014U);
        }
        RtlInitUnicodeString(&subName, L"Keyword");
        openName(&status, result, &subName, &sub);
        CHECK(status == WKN_SUCCESS && sub);
        if (status == WKN_SUCCESS) {
            for (t = 0; t < 2; ++t) {
                read(&status, &parameter, sub, &keyword, t);
                value = parameter;
                CHECK(status == WKN_SUCCESS && value && value->Type == t && value->Data.Integer == 0x00060014U);
            }
            close(sub);
        }
        for (i = 0; i < 8; ++i) {
            openIndex(&status, result, i, &name, &sub);
            if (status != WKN_SUCCESS) break;
            ++children;
            for (t = 0; t < 2; ++t) {
                read(&status, &parameter, sub, &keyword, t);
                value = parameter;
                CHECK(status == WKN_SUCCESS && value && value->Type == t && value->Data.Integer == 0x00060014U);
            }
            close(sub);
        }
        CHECK(children >= 1);
    }
    close(result);
    CHECK(Wk6ReferenceConfiguration(result) == NULL);
}

static void checkIndexedConfigFailure(PDEVICE_OBJECT pdo)
{
    WK6_CONFIGURATION_OBJECT config;
    PVOID parent, child = NULL;
    UNICODE_STRING name;
    WKN_STATUS status;
    long pool = kern_outstanding(KM_POOL), keys = kern_outstanding(KM_KEY);
    VOID (WK6_API *openIndex)(WKN_STATUS *, PVOID, ULONG, PUNICODE_STRING, PVOID *) =
        (VOID (WK6_API *)(WKN_STATUS *, PVOID, ULONG, PUNICODE_STRING, PVOID *))
        Wk6Lookup("NdisOpenConfigurationKeyByIndex");
    VOID (WK6_API *close)(PVOID) = (VOID (WK6_API *)(PVOID))Wk6Lookup("NdisCloseConfiguration");

    kern_reg_subkey(pdo, "Child");
    config.Header = header(0xa9, 1, WKN6_THROUGH(WK6_CONFIGURATION_OBJECT, Flags));
    config.NdisHandle = adapterHandle;
    config.Flags = 0;
    CHECK(NdisOpenConfigurationEx(&config, &parent) == WKN6_STATUS_SUCCESS);
    /* The enumeration record, parent-owned name and lower child allocate
     * first. Fail only the bridge's adoption of that open child. */
    kern_fail_pool_after(4);
    openIndex(&status, parent, 0, &name, &child);
    kern_fail_pool_after(0);
    CHECK(status == WKN_RESOURCES && !child && !name.Buffer && !name.Length && !name.MaximumLength);
    CHECK(kern_outstanding(KM_KEY) == keys + 1);
    CHECK(kern_outstanding(KM_POOL) == pool + 3);
    close(parent);
    CHECK(kern_outstanding(KM_POOL) == pool && kern_outstanding(KM_KEY) == keys);
}

static WKN6_STATUS WK6_API imageAdd(PVOID handle, PVOID context)
{
    WK6_ADD_DEVICE_ATTRIBUTES attrs;
    CHECK(context == &driverHandle && kern_irql() == PASSIVE_LEVEL);
    attrs.Header = header(WK6_OBJECT_ADD_DEVICE, 1, WKN6_THROUGH(WK6_ADD_DEVICE_ATTRIBUTES, Flags));
    attrs.MiniportAddDeviceContext = &addContext;
    attrs.Flags = 0;
    ++adds;
    return NdisMSetMiniportAttributes(handle, &attrs.Header);
}

static VOID WK6_API imageRemove(PVOID context)
{
    CHECK(context == &addContext);
    ++removes;
}

static WKN6_STATUS WK6_API imageStart(PVOID context, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    CHECK(context == &addContext && kern_irql() == PASSIVE_LEVEL);
    CHECK(stack->MajorFunction == IRP_MJ_PNP && stack->MinorFunction == IRP_MN_START_DEVICE);
    CHECK(stack->DeviceObject == pnpPdo->AttachedDevice);
    CHECK(kern_pdo_seen(pnpPdo, IRP_MN_START_DEVICE) == pnpStartsBelow);
    ++starts;
    return startResult;
}

static NTSTATUS NTAPI failPdoStart(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(device == pnpPdo && IoGetCurrentIrpStackLocation(irp)->MinorFunction == IRP_MN_START_DEVICE);
    irp->IoStatus.Status = STATUS_UNSUCCESSFUL;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_UNSUCCESSFUL;
}

static WKN6_STATUS WK6_API imageFilter(PVOID context, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    CHECK(context == &addContext && kern_irql() == PASSIVE_LEVEL);
    CHECK(stack->MajorFunction == IRP_MJ_PNP && stack->MinorFunction == IRP_MN_FILTER_RESOURCE_REQUIREMENTS);
    CHECK(stack->DeviceObject == pnpPdo->AttachedDevice);
    CHECK(kern_pdo_seen(pnpPdo, IRP_MN_FILTER_RESOURCE_REQUIREMENTS) == ++pnpFiltersBelow);
    CHECK(irp->IoStatus.Status == STATUS_NOT_SUPPORTED);
    irp->IoStatus.Information = 42;
    ++filters;
    return filterResult;
}

static WKN6_STATUS WK6_API imageOptions(PVOID driver, PVOID context)
{
    WK6_PNP_OPTIONS options;
    WKN6_SS_CHARACTERISTICS idle = {0};
    WKN6_STATUS idleStatus = minor >= 30 ? WKN6_STATUS_SUCCESS : WKN6_STATUS_BAD_CHARACTERISTICS;
    CHECK(context == &driverHandle && driver != context);
    CHECK(((WK6_DRIVER *)driver)->Wrapper == NULL);
    checkConfig(driver);
    memset(&options, 0, sizeof(options));
    options.Header = header(WK6_OBJECT_PNP_OPTIONS, 1, WKN6_THROUGH(WK6_PNP_OPTIONS, Flags));
    options.AddDevice = imageAdd;
    options.RemoveDevice = imageRemove;
    options.FilterResourceRequirements = imageFilter;
    options.StartDevice = imageStart;
    idle.Header = header(WK6_OBJECT_SS, 1, WKN6_SIZE_SS_1 - 1);
    idle.Flags = 0xffffffffU;   /* reserved: ignored by the layer */
    idle.IdleNotificationHandler = idle.CancelIdleNotificationHandler = &idle;
    CHECK(NdisSetOptionalHandlers(driver, &idle.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    ++idle.Header.Size;
    CHECK(NdisSetOptionalHandlers(driver, &idle.Header) == idleStatus);
    idle.Header.Size += 4;
    CHECK(NdisSetOptionalHandlers(driver, &idle.Header) == idleStatus);
    ++idle.Header.Revision;
    CHECK(NdisSetOptionalHandlers(driver, &idle.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    return NdisSetOptionalHandlers(driver, &options.Header);
}

static VOID WK6_API failedStartTimer(PVOID a, PVOID b, PVOID c, PVOID d)
{
    (void)a; (void)b; (void)c; (void)d;
    CHECK(0);
}

static WKN6_STATUS WK6_API imageInitialize(PVOID adapter, PVOID context, WK6_INIT_PARAMETERS *init)
{
    WKN6_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES r;
    WKN6_MINIPORT_ADAPTER_GENERAL_ATTRIBUTES g;
    WKN6_PM_CAPABILITIES pm = {0};
    WKN6_U32 oids[] = { VENDOR_OID };
    CHECK(context == &driverHandle && init->MiniportAddDeviceContext == &addContext);
    CHECK(kern_irql() == PASSIVE_LEVEL && init->Header.Type == WK6_OBJECT_INIT);
    CHECK(((WK6_ADAPTER *)adapter)->State.State == WKN6_INITIALIZING);
    CHECK(starts == initializes + failedStarts + 1);
    CHECK(kern_pdo_seen(pnpPdo, IRP_MN_START_DEVICE) == ++pnpStartsBelow);
    ++initializes;
    adapterHandle = adapter;
    if (failedInitializeVariant && initializes == 1) {
        WK6_TIMER_CHARACTERISTICS timer = {0};
        LARGE_INTEGER due;
        PVOID unused, armed;
        timer.Header = header(0x97, 1, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext));
        timer.TimerFunction = failedStartTimer;
        due.QuadPart = -50000000;
        CHECK(NdisAllocateTimerObject(adapter, &timer, &unused) == WKN6_STATUS_SUCCESS);
        CHECK(NdisAllocateTimerObject(adapter, &timer, &armed) == WKN6_STATUS_SUCCESS);
        NdisSetTimerObject(armed, due, 0, NULL);
        return WKN6_STATUS_FAILURE;
    }
    checkConfig(adapter);
    memset(&r, 0, sizeof(r));
    r.Header = header(WKN6_OBJECT_ADAPTER_REGISTRATION, 2, WKN6_SIZE_REGISTRATION_2 - 1);
    r.MiniportAdapterContext = &adapterHandle;
    r.AttributeFlags = WKN6_SURPRISE_REMOVE_OK | WKN6_NO_PAUSE_ON_SUSPEND |
        WKN6_NO_OID_INTERCEPT_ON_NONDEFAULT_PORTS | WKN6_REGISTER_BUGCHECK_CALLBACK;
    CHECK(NdisMSetMiniportAttributes(adapter, &r.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    r.Header.Size += 5;
    CHECK(NdisMSetMiniportAttributes(adapter, &r.Header) == WKN6_STATUS_SUCCESS);
    CHECK(((WK6_ADAPTER *)adapter)->Registration.AttributeFlags == r.AttributeFlags);
    NdisMResetMiniport(adapter);
    CHECK(!((WK6_ADAPTER *)adapter)->ResetRequested);
    memset(&g, 0, sizeof(g));
    g.Header = header(WKN6_OBJECT_ADAPTER_GENERAL, 2, WKN6_SIZE_GENERAL_2);
    g.MediaType = WKN6_MEDIUM_802_3;
    g.MtuSize = 1500;
    g.LookaheadSize = lookahead;
    g.MaxMulticastListSize = 1;
    g.SupportedPacketFilters = filter;
    g.MacAddressLength = sizeof(address);
    g.MaxXmitLinkSpeed = 100000000;
    g.MaxRcvLinkSpeed = g.MaxXmitLinkSpeed;
    g.MediaConnectState = WKN6_MEDIA_DISCONNECTED;
    g.SupportedOidList = oids;
    g.SupportedOidListLength = sizeof(oids);
    memcpy(g.PermanentMacAddress, address, sizeof(address));
    memcpy(g.CurrentMacAddress, address, sizeof(address));
    pm.Header = header(WKN6_OBJECT_DEFAULT, 2, WKN6_SIZE_PM_2 - 1);
    pm.Flags = 2; /* selective suspend capability */
    g.PowerManagementCapabilitiesEx = &pm;
    CHECK(NdisMSetMiniportAttributes(adapter, &g.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    pm.Header.Size += 5;
    pm.Header.Type = WKN6_OBJECT_ADAPTER_GENERAL;
    CHECK(NdisMSetMiniportAttributes(adapter, &g.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    pm.Header.Type = WKN6_OBJECT_DEFAULT;
    --g.Header.Size;
    CHECK(NdisMSetMiniportAttributes(adapter, &g.Header) == WKN6_STATUS_BAD_CHARACTERISTICS);
    g.Header.Size += 5;
    return NdisMSetMiniportAttributes(adapter, &g.Header);
}

static WKN6_STATUS WK6_API imageRestart(PVOID ctx, WK6_RESTART_PARAMETERS *parameters)
{
    CHECK(ctx == &adapterHandle && kern_irql() == PASSIVE_LEVEL && !parameters->Flags);
    ++restarts;
    return WKN6_STATUS_SUCCESS;
}

static WKN6_STATUS WK6_API imagePause(PVOID ctx, WK6_PAUSE_PARAMETERS *parameters)
{
    CHECK(ctx == &adapterHandle && kern_irql() == PASSIVE_LEVEL && !parameters->Flags);
    ++pauses;
    return WKN6_STATUS_SUCCESS;
}

/* Set by the door test: requests sent from inside a halt that a driver's
 * withdrawal calls, after the host has taken the adapter off its list but
 * before its FDO is deleted. */
static PDEVICE_OBJECT haltProbeFdo, haltProbeVendor;
static int haltProbed;

static VOID WK6_API imageHalt(PVOID ctx, WKN6_U32 action)
{
    CHECK(ctx == &adapterHandle && kern_irql() == PASSIVE_LEVEL);
    if (haltProbeFdo) {
        unsigned before = vendorIrps;
        /* the FDO is the host's, retiring: answered as a device being
         * deleted (record 0030, section 3.4f) */
        CHECK(kern_irp(haltProbeFdo, IRP_MJ_CREATE, 0) == STATUS_DELETE_PENDING);
        CHECK(kern_irp(haltProbeVendor, IRP_MJ_CREATE, 0) == STATUS_INVALID_DEVICE_REQUEST);
        CHECK(vendorIrps == before);   /* nothing of the withdrawal reaches the vendor's entry */
        ++haltProbed;
    }
    ++halts;
    haltAction = action;
    haltOrder = ++drainOrder;
    CHECK(!pendingSend && !pendingOid);
    CHECK(((WK6_ADAPTER *)adapterHandle)->State.State == WKN6_HALTING);
    CHECK(!((WK6_ADAPTER *)adapterHandle)->State.ResetPending);
}

static VOID WK6_API imageUnload(PDRIVER_OBJECT object)
{
    CHECK(driverObject == object && kern_irql() == PASSIVE_LEVEL);
    ++unloads;
    NdisMDeregisterMiniportDriver(driverHandle);
}

static WKN6_STATUS WK6_API imageOid(PVOID ctx, WKN6_OID_REQUEST *request)
{
    CHECK(ctx == &adapterHandle && KeGetCurrentIrql() == PASSIVE_LEVEL);
    CHECK(request->Header.Type == WKN6_OBJECT_OID_REQUEST && !request->SupportedRevision);
    if (minor == 20) {
        CHECK(request->Header.Revision == 1 && request->Header.Size == WKN6_SIZE_OID_REQUEST_1);
    } else {
        CHECK(request->Header.Revision == 2 && request->Header.Size == WKN6_SIZE_OID_REQUEST_2);
        CHECK(!request->SwitchId && !request->VPortId && !request->Flags);
    }
    if (request->RequestType == WKN6_REQUEST_SET) {
        if (trackAddressing) {
            unsigned index = addressingSets % 3;
            const VOID *values[] = { multicast, &lookahead, &filter };
            const unsigned lengths[] = { sizeof(multicast), sizeof(lookahead), sizeof(filter) };
            CHECK(!pendingOid && request->Data.Set.Oid == addressingOids[index]);
            CHECK(request->Data.Set.InformationBufferLength == lengths[index]);
            CHECK(!memcmp(request->Data.Set.InformationBuffer, values[index], lengths[index]));
            ++addressingSets;
        }
        request->Data.Set.BytesRead = request->Data.Set.InformationBufferLength;
        return WKN6_STATUS_SUCCESS;
    }
    CHECK(request->RequestType == WKN6_REQUEST_QUERY);
    if (doorVariant && request->Data.Query.Oid != VENDOR_OID) {
        /* a probe of the door the layer does not answer itself */
        return WKN6_STATUS_NOT_SUPPORTED;
    }
    CHECK(request->Data.Query.Oid == VENDOR_OID);
    CHECK(request->Data.Query.InformationBufferLength >= sizeof(oidValue));
    ++requests;
    if (pendOid) {
        CHECK(!pendingOid);
        pendingOid = request;
        return WKN6_STATUS_PENDING;
    }
    *(WKN6_U32 *)request->Data.Query.InformationBuffer = 0x1234abcdU;
    request->Data.Query.BytesWritten = sizeof(oidValue);
    return WKN6_STATUS_SUCCESS;
}

static void completeSend(void)
{
    WKN6_NET_BUFFER_LIST *list = pendingSend;
    WKN6_NET_BUFFER *nb;
    PMDL mdl;
    CHECK(list != NULL);
    pendingSend = NULL;
    nb = list->FirstNetBuffer;
    mdl = nb->CurrentMdl;
    CHECK(nb->DataLength == sizeof(frame) && nb->CurrentMdlOffset == 0);
    CHECK(!memcmp(mdl->MappedSystemVa, frame, sizeof(frame)));
    list->Status = WKN6_STATUS_SUCCESS;
    NdisMSendNetBufferListsComplete(adapterHandle, list, 0);
}

static VOID WK6_API imageSend(PVOID ctx, WKN6_NET_BUFFER_LIST *list, WKN6_U32 port, WKN6_U32 flags)
{
    CHECK(ctx == &adapterHandle && !port && flags == WKN6_SEND_DISPATCH_LEVEL);
    CHECK(list->SourceHandle == adapterHandle && !list->Next && !pendingSend);
    ++sends;
    pendingSend = list;
    if (!pendSend) completeSend();
}

static VOID WK6_API imageReturn(PVOID ctx, WKN6_NET_BUFFER_LIST *list, WKN6_U32 flags)
{
    CHECK(ctx == &adapterHandle && !list->Next);
    CHECK(flags == (kern_irql() == DISPATCH_LEVEL ? 1U : 0U));
    ++returns;
}

static WKN6_STATUS WK6_API imageReset(PVOID ctx, PBOOLEAN addressing)
{
    CHECK(ctx == &adapterHandle && kern_irql() == DISPATCH_LEVEL);
    CHECK(addressing && !*addressing);
    ++resets;
    return WKN6_STATUS_PENDING;
}

static VOID WK6_API imagePnP(PVOID ctx, WK6_DEVICE_PNP_EVENT *event)
{
    CHECK(ctx == &adapterHandle && kern_irql() == PASSIVE_LEVEL);
    if (event->DevicePnPEvent == WK6_PNP_POWER_PROFILE) {
        CHECK(event->InformationBufferLength == sizeof(WKN6_U32));
        return;
    }
    CHECK(event->DevicePnPEvent == WK6_PNP_SURPRISE && !event->InformationBuffer);
    CHECK(finishInSurprise && pendingSend && pendingOid);
    ++pnpEvents;
    surpriseOrder = ++drainOrder;
    completeSend();
    NdisMOidRequestComplete(adapterHandle, pendingOid, WKN6_STATUS_FAILURE);
    pendingOid = NULL;
}

static VOID WK6_API imageCancel(PVOID ctx, PVOID id)
{
    (void)ctx; (void)id;
    CHECK(0);
}

static VOID WK6_API imageCancelOid(PVOID ctx, PVOID id)
{
    WKN6_OID_REQUEST *retired = pendingOid;
    CHECK(ctx == &adapterHandle && retired && id == retired->RequestId);
    CHECK(resetCallbacks == 3 && resetStatus == WKN_REQUEST_ABORTED && addressingSets == 3);
    pendingOid = NULL;
    NdisMOidRequestComplete(adapterHandle, retired, WKN6_STATUS_REQUEST_ABORTED);
}

static VOID WK6_API imageShutdown(PVOID ctx, WKN6_U32 action)
{
    (void)ctx; (void)action;
    CHECK(0);
}

static WKN6_STATUS WK6_API directOid(PVOID ctx, WKN6_OID_REQUEST *request)
{
    (void)ctx; (void)request;
    CHECK(0);
    return WKN6_STATUS_NOT_SUPPORTED;
}

static WKN6_MINIPORT_DRIVER_CHARACTERISTICS characteristics(void)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c;
    memset(&c, 0, sizeof(c));
    c.Header = header(WKN6_OBJECT_MINIPORT_DRIVER_CHARACTERISTICS, minor == 20 ? 2 : 3,
        minor == 20 ? WKN6_SIZE_CHARACTERISTICS_2 : WKN6_SIZE_CHARACTERISTICS_3);
    c.MajorNdisVersion = 6;
    c.MinorNdisVersion = (WKN6_U8)minor;
    c.SetOptionsHandler = (PVOID)imageOptions;
    c.InitializeHandlerEx = (PVOID)imageInitialize;
    c.HaltHandlerEx = (PVOID)imageHalt;
    c.UnloadHandler = (PVOID)imageUnload;
    c.PauseHandler = (PVOID)imagePause;
    c.RestartHandler = (PVOID)imageRestart;
    c.OidRequestHandler = (PVOID)imageOid;
    c.SendNetBufferListsHandler = (PVOID)imageSend;
    c.ReturnNetBufferListsHandler = (PVOID)imageReturn;
    c.CancelSendHandler = (PVOID)imageCancel;
    c.ResetHandlerEx = (PVOID)imageReset;
    c.DevicePnPEventNotifyHandler = (PVOID)imagePnP;
    c.ShutdownHandlerEx = (PVOID)imageShutdown;
    c.CancelOidRequestHandler = (PVOID)imageCancelOid;
    c.DirectOidRequestHandler = (PVOID)directOid;
    c.CancelDirectOidRequestHandler = (PVOID)imageCancel;
    if (minor == 89) c.SynchronousOidRequestHandler = (PVOID)directOid;
    return c;
}

static NTSTATUS NTAPI vendorAdd(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    CHECK(driver == driverObject && pdo && kern_irql() == PASSIVE_LEVEL);
    ++vendorAdds;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI vendorIrp(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(device->DriverObject == driverObject && device != hostFdo);
    ++vendorIrps;
    irp->IoStatus.Status = STATUS_SUCCESS;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI blockedControl(PDEVICE_OBJECT device, PIRP irp)
{
    KeSetEvent(&controlEntered, IO_NO_INCREMENT, FALSE);
    KeWaitForSingleObject(&controlCanReturn, Executive, KernelMode, FALSE, NULL);
    return vendorIrp(device, irp);
}

static void controlThread(void *device)
{
    CHECK(kern_irp(device, IRP_MJ_CREATE, 0) == STATUS_SUCCESS);
}

static void withdrawThread(void *unused)
{
    (void)unused;
    driverObject->DriverUnload(driverObject);
    KeSetEvent(&routeWithdrawn, IO_NO_INCREMENT, FALSE);
}

static void testWithdraw(void)
{
    PDRIVER_DISPATCH entries[IRP_MJ_MAXIMUM_FUNCTION + 1] = { NULL };
    WK6_DEVICE_ATTRIBUTES attrs = {0};
    UNICODE_STRING name;
    PDEVICE_OBJECT device, pdo;
    WK6_DRIVER *driver;
    PVOID handle;
    int caller, withdrawer, closing;
    KIRQL irql;
    pdo = kern_make_pdo();
    CHECK(NT_SUCCESS(driverObject->DriverExtension->AddDevice(driverObject, pdo)));
    entries[IRP_MJ_CREATE] = blockedControl;
    attrs.Header = header(0x85, 1, WKN6_THROUGH(WK6_DEVICE_ATTRIBUTES, ClassGuid));
    RtlInitUnicodeString(&name, L"\\Device\\RouteAClosing");
    attrs.DeviceName = &name;
    attrs.MajorFunctions = entries;
    CHECK(NdisRegisterDeviceEx(driverHandle, &attrs, &device, &handle) == WKN6_STATUS_SUCCESS);
    KeInitializeEvent(&controlEntered, NotificationEvent, FALSE);
    KeInitializeEvent(&controlCanReturn, NotificationEvent, FALSE);
    KeInitializeEvent(&routeWithdrawn, NotificationEvent, FALSE);
    caller = kern_spawn(controlThread, device, "control");
    CHECK(caller >= 0);
    KeWaitForSingleObject(&controlEntered, Executive, KernelMode, FALSE, NULL);
    driver = Wk6ReferenceDriver(driverHandle);
    CHECK(driver != NULL);
    withdrawer = kern_spawn(withdrawThread, NULL, "withdraw");
    CHECK(withdrawer >= 0);
    do {
        Wk6Lock(&irql);
        closing = driver->Closing;
        Wk6Unlock(irql);
        if (!closing) kern_point();
    } while (!closing);
    CHECK(kern_named("\\Device\\RouteAClosing") == device);
    /* The host's devices, which no registration admits now: the host answers. */
    CHECK(kern_irp(device, IRP_MJ_CREATE, 0) == STATUS_DELETE_PENDING);
    CHECK(!NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_START_DEVICE)));
    CHECK(Wk6PnpIrp(driver, pdo, NULL, TRUE) == WKN6_STATUS_FAILURE);
    CHECK(!kern_pdo_seen(pdo, IRP_MN_START_DEVICE));
    Wk6ReleaseDriver(driver);
    KeSetEvent(&controlCanReturn, IO_NO_INCREMENT, FALSE);
    KeWaitForSingleObject(&routeWithdrawn, Executive, KernelMode, FALSE, NULL);
    CHECK(!kern_named("\\Device\\RouteAClosing"));
    NdisDeregisterDeviceEx(handle);
}

static VOID NTAPI vendorUnload(PDRIVER_OBJECT driver)
{
    CHECK(driver == driverObject && unloads == 1);
    ++vendorUnloads;
}

static WKN_STATUS WK6_API oldInitialize(WKN_STATUS *error, PUINT media, PVOID types,
    UINT count, PVOID handle, PVOID config)
{
    VOID (WK6_API *attributes)(PVOID, PVOID, UINT, ULONG, ULONG);
    CHECK(count && types && config == handle);
    *error = WKN_SUCCESS;
    *media = 0;
    attributes = (VOID (WK6_API *)(PVOID, PVOID, UINT, ULONG, ULONG))hostLookup("NdisMSetAttributesEx");
    attributes(handle, handle, 0, 0, 0);
    ++oldInits;
    return WKN_SUCCESS;
}

static VOID WK6_API oldHalt(PVOID handle)
{
    CHECK(handle != adapterHandle);
    ++oldHalts;
}

static WKN_STATUS WK6_API oldOid(PVOID adapter, ULONG oid, PVOID buffer,
    ULONG bytes, PULONG done, PULONG needed)
{
    static const UCHAR oldAddress[6] = { 2, 1, 2, 3, 4, 5 };
    (void)adapter;
    *done = *needed = 0;
    if (oid == WKN6_OID_802_3_PERMANENT_ADDRESS && bytes >= sizeof(oldAddress)) {
        memcpy(buffer, oldAddress, sizeof(oldAddress));
        *done = sizeof(oldAddress);
        return WKN_SUCCESS;
    }
    return WKN_NOT_SUPPORTED;
}

static WKN_STATUS WK6_API oldReset(PBOOLEAN addressing, PVOID context)
{
    (void)context;
    *addressing = FALSE;
    return WKN_SUCCESS;
}

static WKN_STATUS WK6_API oldSend(PVOID context, WKN_PACKET *packet, UINT flags)
{
    (void)context; (void)packet; (void)flags;
    return WKN_SUCCESS;
}

static PDEVICE_OBJECT startOldDriver(void)
{
    PDRIVER_OBJECT driver = kern_make_driver();
    PDEVICE_OBJECT pdo = kern_make_pdo();
    WKN_CHARS c;
    PVOID wrapper;
    VOID (WK6_API *initialize)(PVOID *, PVOID, PVOID, PVOID);
    WKN_STATUS (WK6_API *reg)(PVOID, WKN_CHARS *, UINT);
    initialize = (VOID (WK6_API *)(PVOID *, PVOID, PVOID, PVOID))hostLookup("NdisInitializeWrapper");
    reg = (WKN_STATUS (WK6_API *)(PVOID, WKN_CHARS *, UINT))hostLookup("NdisMRegisterMiniport");
    memset(&c, 0, sizeof(c));
    c.MajorNdisVersion = 5;
    c.InitializeHandler = (PVOID)oldInitialize;
    c.HaltHandler = (PVOID)oldHalt;
    c.QueryInformationHandler = c.SetInformationHandler = (PVOID)oldOid;
    c.ResetHandler = (PVOID)oldReset;
    c.SendHandler = (PVOID)oldSend;
    initialize(&wrapper, driver, &path, NULL);
    CHECK(wrapper && reg(wrapper, &c, offsetof(WKN_CHARS, CancelSendPacketsHandler)) == WKN_SUCCESS);
    CHECK(NT_SUCCESS(driver->DriverExtension->AddDevice(driver, pdo)));
    CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_START_DEVICE)));
    CHECK(oldInits == 1);
    return pdo;
}

static VOID receiveFrame(PVOID context, const UCHAR *data, unsigned length)
{
    CHECK(context == &adapterHandle && length == sizeof(frame));
    CHECK(!memcmp(data, frame, length));
    ++receives;
}

static VOID clientStatus(PVOID context, ULONG status, const VOID *data, unsigned bytes)
{
    CHECK(context == &adapterHandle);
    if (status == WKN6_STATUS_LINK_SPEED_CHANGE) {
        CHECK(data && bytes == sizeof(WKN6_U32) && *(const WKN6_U32 *)data == 25000000);
        ++speedChanges;
        return;
    }
    CHECK(!bytes);
    if (status == WKN_MEDIA_CONNECT) ++linkUp;
    else CHECK(status == WKN_RESET_START || status == WKN_RESET_END || status == WKN_MEDIA_DISCONNECT);
}

static VOID statusComplete(PVOID context)
{
    CHECK(context == &adapterHandle);
    ++statusEnds;
}

static VOID sendDone(PVOID context, PVOID cookie, ULONG status)
{
    CHECK(context == &adapterHandle && cookie == frame);
    ++sendCallbacks;
    sendStatus = status;
    ++drainOrder;
}

static VOID requestDone(PVOID context, PVOID cookie, ULONG status, ULONG done, ULONG needed)
{
    if (cookie == &addressingDone) {
        CHECK(context == &adapterHandle && status == WKN_SUCCESS && !needed);
        CHECK(done == (addressingDone ? sizeof(filter) : sizeof(multicast)));
        ++addressingDone;
        return;
    }
    CHECK(context == &adapterHandle && cookie == &oidValue && !needed);
    CHECK(done == (status == WKN_SUCCESS ? sizeof(oidValue) : 0));
    ++requestCallbacks;
    oidStatus = status;
    ++drainOrder;
}

static VOID resetDone(PVOID context, ULONG status)
{
    CHECK(context == &adapterHandle);
    ++resetCallbacks;
    resetStatus = status;
    if (completeResetOnAbort && status == WKN_REQUEST_ABORTED)
        NdisMResetComplete(adapterHandle, WKN6_STATUS_SUCCESS, TRUE);
}

static VOID clientWithdrawn(PVOID context)
{
    CHECK(context == &adapterHandle);
    ++withdrawn;
    withdrawOrder = ++drainOrder;
}

static const WKN_CLIENT client = {
    &adapterHandle, receiveFrame, clientStatus, statusComplete, sendDone,
    requestDone, resetDone, clientWithdrawn, NULL
};

static void indicateLink(void)
{
    WKN6_LINK_STATE link;
    WKN6_STATUS_INDICATION indication;
    memset(&link, 0, sizeof(link));
    memset(&indication, 0, sizeof(indication));
    link.Header = header(WKN6_OBJECT_DEFAULT, 1, WKN6_SIZE_LINK_STATE_1);
    link.MediaConnectState = WKN6_MEDIA_CONNECTED;
    link.XmitLinkSpeed = link.RcvLinkSpeed = 100000000;
    indication.Header = header(WKN6_OBJECT_STATUS_INDICATION, 1, WKN6_SIZE_STATUS_INDICATION_1);
    indication.StatusCode = WKN6_STATUS_LINK_STATE;
    indication.StatusBuffer = &link;
    indication.StatusBufferSize = sizeof(link);
    NdisMIndicateStatusEx(adapterHandle, &indication);
    link.XmitLinkSpeed = link.RcvLinkSpeed = 2500000000ULL;
    NdisMIndicateStatusEx(adapterHandle, &indication);
    NdisMIndicateStatusEx(adapterHandle, &indication);
    indication.StatusCode = WKN6_STATUS_RESET_START;
    NdisMIndicateStatusEx(adapterHandle, &indication);
    indication.StatusCode = WKN6_STATUS_RESET_END;
    NdisMIndicateStatusEx(adapterHandle, &indication);
    indication.StatusCode = 0x7ffc0001U;
    NdisMIndicateStatusEx(adapterHandle, &indication);
    CHECK(kern_logged("wkndis6: dropped status 7ffc0001") == 1);
}

/* kern_quiesce waits for DPCs and daemon threads only. A work item
 * (ExQueueWorkItem: the layer's OID drain at PASSIVE_LEVEL, the hang check)
 * runs on an ordinary test thread, so the results it delivers are awaited
 * too, within a bound. */
static void settle(void)
{
    unsigned waited;
    kern_quiesce();
    for (waited = 0; kern_work_pending() && waited < 1000; ++waited) {
        kern_sleep(1);
        kern_quiesce();
    }
    CHECK(!kern_work_pending());
}

static PVOID claim(void)
{
    PVOID adapter;
    unsigned number;
    CHECK(table->Find(address, &number) == WKN_SUCCESS);
    CHECK(table->Claim(1, TRUE, number, TRUE, &client, &adapter) == WKN_SUCCESS);
    return adapter;
}

static void saveAddressing(PVOID adapter)
{
    UCHAR mac[sizeof(multicast)];
    WKN6_U32 size = lookahead, mask = filter;
    PVOID buffers[] = { mac, &size, &mask };
    const unsigned lengths[] = { sizeof(mac), sizeof(size), sizeof(mask) };
    unsigned i;
    ULONG done, needed;
    memcpy(mac, multicast, sizeof(mac));
    addressingSets = addressingDone = 0;
    trackAddressing = 1;
    for (i = 0; i < 3; ++i) {
        CHECK(table->Request(adapter, TRUE, addressingOids[i], buffers[i], lengths[i],
            &done, &needed, &addressingDone) == WKN_PENDING);
        settle();
        CHECK(addressingSets == i + 1 && addressingDone == i + 1);
    }
}

static void testTraffic(PVOID adapter)
{
    UCHAR receiveBuffer[sizeof(frame) + 12];
    WKN6_NET_BUFFER_LIST *list;
    WKN6_NET_BUFFER_LIST_POOL_PARAMETERS poolParams;
    PVOID mdl, pool;
    WKN_PIECE piece = { frame, sizeof(frame) };
    ULONG done, needed;
    unsigned i;

    for (i = 0; i < sizeof(frame); ++i) frame[i] = (UCHAR)i;
    CHECK(table->Send(adapter, &piece, 1, frame) == WKN_PENDING);
    settle();
    CHECK(sends == 1 && sendCallbacks == 1 && sendStatus == WKN_SUCCESS);

    memset(&poolParams, 0, sizeof(poolParams));
    poolParams.Header = header(WKN6_OBJECT_DEFAULT, 1, WKN6_SIZE_NBL_POOL_PARAMETERS_1);
    poolParams.AllocateNetBuffer = TRUE;
    pool = NdisAllocateNetBufferListPool(adapterHandle, &poolParams);
    CHECK(pool != NULL);
    memcpy(receiveBuffer + 5, frame, sizeof(frame));
    mdl = NdisAllocateMdl(adapterHandle, receiveBuffer, sizeof(receiveBuffer));
    CHECK(mdl != NULL);
    list = NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, mdl, 5, sizeof(frame));
    CHECK(list != NULL);
    NdisMIndicateReceiveNetBufferLists(adapterHandle, list, 0, 1, 0);
    settle();
    CHECK(receives == 1 && returns == 1);
    CHECK(((PMDL)mdl)->ByteCount == sizeof(receiveBuffer) && !((PMDL)mdl)->Next);
    NdisMIndicateReceiveNetBufferLists(adapterHandle, list, 0, 1, WKN6_RECEIVE_RESOURCES);
    settle();
    CHECK(receives == 2 && returns == 1);
    NdisFreeNetBufferList(list);
    NdisFreeMdl(mdl);
    NdisFreeNetBufferListPool(pool);

    CHECK(table->Request(adapter, FALSE, VENDOR_OID, &oidValue, sizeof(oidValue), &done, &needed, &oidValue) == WKN_PENDING);
    settle();
    CHECK(requests == 1 && requestCallbacks == 1 && oidStatus == WKN_SUCCESS && oidValue == 0x1234abcdU);
    indicateLink();
    settle();
    CHECK(linkUp == 1 && speedChanges == 1 && statusEnds == 2);

    saveAddressing(adapter);
    pendSend = pendOid = TRUE;
    CHECK(table->Send(adapter, &piece, 1, frame) == WKN_PENDING);
    CHECK(table->Request(adapter, FALSE, VENDOR_OID, &oidValue, sizeof(oidValue), &done, &needed, &oidValue) == WKN_PENDING);
    settle();
    CHECK(pendingSend && pendingOid);
    CHECK(table->Reset(adapter) == WKN_PENDING);
    settle();
    CHECK(resets == 1 && resetCallbacks == 0);
    CHECK(kern_outstanding(KM_MDL) == 2);
    NdisMResetComplete(adapterHandle, WKN6_STATUS_SUCCESS, TRUE);
    settle();
    CHECK(sendCallbacks == 2 && sendStatus == WKN_REQUEST_ABORTED);
    CHECK(requestCallbacks == 2 && oidStatus == WKN_REQUEST_ABORTED);
    if (resetCallbacks) fprintf(stderr, "addressing reset completed early with %08lx\n", (unsigned long)resetStatus);
    CHECK(resetCallbacks == 0 && addressingSets == 3);
    CHECK(kern_outstanding(KM_MDL) == 1);
    completeSend();
    {
        WKN6_OID_REQUEST *retired = pendingOid;
        pendingOid = NULL;
        NdisMOidRequestComplete(adapterHandle, retired, WKN6_STATUS_SUCCESS);
    }
    NdisMResetComplete(adapterHandle, WKN6_STATUS_FAILURE, FALSE);
    /* Address replay can queue a passive OID worker from the lower DPC. */
    kern_sleep(1);
    settle();
    CHECK(sendCallbacks == 2 && requestCallbacks == 2 && resetCallbacks == 1);
    CHECK(resetStatus == WKN_SUCCESS && addressingSets == 6 && addressingDone == 3);
    trackAddressing = 0;
}

static VOID WK6_API workRun(PVOID context, PVOID work)
{
    CHECK(context == &driverHandle && work && kern_irql() == PASSIVE_LEVEL);
    ++workCalls;
    NdisFreeIoWorkItem(work);
}

static VOID WK6_API timerRun(PVOID a, PVOID context, PVOID b, PVOID c)
{
    CHECK(!a && !b && !c && context && kern_irql() == DISPATCH_LEVEL);
    ++timerCalls;
    NdisFreeTimerObject(*(PVOID *)context);
}

static void testDriverObjects(int rollback)
{
    WK6_TIMER_CHARACTERISTICS timerChars;
    WK6_DEVICE_ATTRIBUTES attributes;
    PDRIVER_DISPATCH entries[IRP_MJ_MAXIMUM_FUNCTION + 1] = { NULL };
    PDEVICE_OBJECT device;
    PVOID timer, work, control;
    UNICODE_STRING name;
    LARGE_INTEGER due;

    timerChars.Header = header(0x97, 1, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext));
    timerChars.AllocationTag = 0;
    timerChars.TimerFunction = timerRun;
    timerChars.FunctionContext = &timer;
    CHECK(NdisAllocateTimerObject(driverHandle, &timerChars, &timer) == WKN6_STATUS_SUCCESS);
    due.QuadPart = rollback ? -50000000 : -10000;
    CHECK(!NdisSetTimerObject(timer, due, 0, NULL));
    work = NdisAllocateIoWorkItem(driverHandle);
    CHECK(work != NULL);
    if (rollback) {
        RtlInitUnicodeString(&name, L"\\Device\\RouteATest");
        memset(&attributes, 0, sizeof(attributes));
        attributes.Header = header(0x85, 1, WKN6_THROUGH(WK6_DEVICE_ATTRIBUTES, ClassGuid));
        attributes.DeviceName = &name;
        attributes.MajorFunctions = entries;
        attributes.ExtensionSize = 8;
        CHECK(NdisRegisterDeviceEx(driverHandle, &attributes, &device, &control) == WKN6_STATUS_SUCCESS);
        CHECK(NdisGetDeviceReservedExtension(device) != NULL);
        entries[IRP_MJ_CREATE] = vendorIrp;
        CHECK(kern_irp(device, IRP_MJ_CREATE, 0) == STATUS_INVALID_DEVICE_REQUEST);
        NdisQueueIoWorkItem(work, workRun, &driverHandle);
        /* A slot the vendor writes after its registration, before failing:
         * the layer's dispatch is put back over it. */
        {
            PDRIVER_DISPATCH layer = driverObject->MajorFunction[IRP_MJ_CREATE];
            driverObject->MajorFunction[IRP_MJ_SYSTEM_CONTROL] = vendorIrp;
            Wk6HostedEntryResult(driverObject, STATUS_UNSUCCESSFUL);
            CHECK(driverObject->MajorFunction[IRP_MJ_SYSTEM_CONTROL] == layer);
        }
        CHECK(kern_named("\\Device\\RouteATest") == NULL && !timerCalls);
        NdisFreeTimerObject(timer);
        NdisDeregisterDeviceEx(control);
    } else {
        unsigned count = workCalls, tick;
        NdisQueueIoWorkItem(work, workRun, &driverHandle);
        /* The test clock reports interrupt time in 10 ms ticks. */
        for (tick = 0; tick < 25 && (workCalls == count || !timerCalls); ++tick)
            kern_sleep(1);
        settle();
        CHECK(workCalls == count + 1 && timerCalls == 1);
        CHECK(!NdisCancelTimerObject(timer));
        NdisFreeTimerObject(timer);
    }
}

static void checkChild(PDEVICE_OBJECT fdo)
{
    ULONG_PTR information;
    PDEVICE_RELATIONS relations;
    PDEVICE_OBJECT child;
    PWSTR id;
    CHECK(NT_SUCCESS(kern_irp_info(fdo, IRP_MJ_PNP, IRP_MN_QUERY_DEVICE_RELATIONS,
        BusRelations, &information)));
    relations = (PDEVICE_RELATIONS)information;
    CHECK(relations && relations->Count == 1);
    child = relations->Objects[0];
    ExFreePool(relations);
    CHECK(NT_SUCCESS(kern_irp_info(child, IRP_MJ_PNP, IRP_MN_QUERY_ID, BusQueryDeviceID, &information)));
    id = (PWSTR)information;
    CHECK(id && !memcmp(id, L"WKNDIS\\ADAPTER", sizeof(L"WKNDIS\\ADAPTER")));
    ExFreePool(id);
    ObDereferenceObject(child);
}

#define LARGE_NDIS_BYTES 0x81d570U
#define HALF_MAP_BUDGET (16U << 20)

enum { MAP_OK, FAIL_ROUTINE, FAIL_RECORD, FAIL_VIEW, FAIL_MDL, FAIL_PROBE, FAIL_MAP, FAIL_RELEASE };

typedef struct {
    PVOID Address;
    PMDL Mdl;
    int Worker;
    BOOLEAN FollowsPeer, Unlocked, Freed;
} MAPPED_RELEASE;

static unsigned mappingFault, viewCalls, probeCalls, mapCalls;
static unsigned views, lockedPages, mappings;
static unsigned releaseFailures, requestedMapBytes;
static unsigned concurrentUnlocks;
static PMDL lastMappedMdl;
static MAPPED_RELEASE *concurrentReleases;
static PVOID systemProcess = &systemProcess;
static PVOID currentProcess;
static PVOID (WK6_API *ndisAlloc)(PVOID, WKN6_U32, WKN6_U32, int);
static VOID (WK6_API *ndisFree)(PVOID, UINT, UINT);

static SIZE_T mappingPageBytes(SIZE_T bytes)
{
    return (bytes + PAGE_SIZE - 1) & ~(SIZE_T)(PAGE_SIZE - 1);
}

static PVOID allocateMappingPages(SIZE_T bytes)
{
#ifdef _WIN32
    return _aligned_malloc(bytes, PAGE_SIZE);
#else
    return aligned_alloc(PAGE_SIZE, bytes);
#endif
}

static void freeMappingPages(PVOID address)
{
#ifdef _WIN32
    _aligned_free(address);
#else
    free(address);
#endif
}

static BOOLEAN NTAPI mapVersion(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd)
{
    CHECK(!build && !csd);
    *major = 4;
    *minor = 0;
    return FALSE;
}

static PVOID NTAPI mapProcess(VOID) { return currentProcess; }

static NTSTATUS NTAPI mapView(HANDLE process, PVOID *base, ULONG_PTR zeroBits,
    SIZE_T *bytes, ULONG type, ULONG protect)
{
    CHECK(process == (HANDLE)(ULONG_PTR)-1 && !*base && !zeroBits);
    CHECK(type == 0x3000 && protect == 4 && *bytes == requestedMapBytes);
    CHECK(kern_irql() == PASSIVE_LEVEL && currentProcess == systemProcess);
    ++viewCalls;
    if (mappingFault == FAIL_VIEW) return STATUS_INSUFFICIENT_RESOURCES;
    *bytes = mappingPageBytes(*bytes);
    *base = allocateMappingPages(*bytes);
    CHECK(*base);
    ++views;
    if (mappingFault == FAIL_MDL) kern_fail_mdl();
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI dropView(HANDLE process, PVOID *base, SIZE_T *bytes, ULONG type)
{
    CHECK(kern_irql() == PASSIVE_LEVEL && currentProcess == systemProcess);
    CHECK(process == (HANDLE)(ULONG_PTR)-1 && *base && !*bytes && type == 0x8000 && views);
    if (mappingFault == FAIL_RELEASE && releaseFailures) {
        --releaseFailures;
        return STATUS_UNSUCCESSFUL;
    }
    freeMappingPages(*base);
    --views;
    return STATUS_SUCCESS;
}

static VOID NTAPI probePages(PMDL mdl, KPROCESSOR_MODE mode, int operation)
{
    CHECK(kern_irql() == PASSIVE_LEVEL && currentProcess == systemProcess);
    CHECK(MmGetMdlVirtualAddress(mdl) && !mdl->ByteOffset && mode == 1 && operation == 2);
    CHECK(mdl->ByteCount == requestedMapBytes);
    ++probeCalls;
    ++lockedPages;
}

static PVOID NTAPI mapPages(PMDL mdl, KPROCESSOR_MODE mode)
{
    CHECK(lockedPages && mode == KernelMode && (mdl->MdlFlags & MDL_MAPPING_CAN_FAIL));
    ++mapCalls;
    if (mappingFault == FAIL_MAP) return NULL;
    mdl->MappedSystemVa = allocateMappingPages(mappingPageBytes(mdl->ByteCount));
    CHECK(mdl->MappedSystemVa);
    lastMappedMdl = mdl;
    ++mappings;
    return mdl->MappedSystemVa;
}

static MAPPED_RELEASE *currentMappedRelease(void)
{
    int worker = kern_self();
    if (concurrentReleases[0].Worker == worker) return &concurrentReleases[0];
    CHECK(concurrentReleases[1].Worker == worker);
    return &concurrentReleases[1];
}

static VOID NTAPI unlockPages(PMDL mdl)
{
    CHECK(kern_irql() <= DISPATCH_LEVEL);
    if (concurrentReleases) {
        MAPPED_RELEASE *release = currentMappedRelease();
        unsigned waited;
        CHECK(kern_irql() == DISPATCH_LEVEL && !kern_locks());
        CHECK(mdl == release->Mdl && mdl->MappedSystemVa == release->Address);
        CHECK(!release->Unlocked);
        release->Unlocked = TRUE;
        ++concurrentUnlocks;
        /* Keep the first free in flight until the other processor detaches
         * its own record and reaches MmUnlockPages. */
        for (waited = 0; waited < 100 && concurrentUnlocks < 2; ++waited)
            kern_stall(1);
        CHECK(concurrentUnlocks == 2);
    }
    CHECK(lockedPages && !(mdl->MdlFlags & MDL_MAPPING_CAN_FAIL));
    --lockedPages;
    if (mdl->MappedSystemVa) {
        CHECK(mappings);
        --mappings;
        freeMappingPages(mdl->MappedSystemVa);
    }
    kern_point();
}

static PVOID mapLookup(const char *name)
{
    if (!strcmp(name, "PsGetVersion")) return (PVOID)mapVersion;
    if (!strcmp(name, "IoGetCurrentProcess")) return (PVOID)mapProcess;
    if (!strcmp(name, "PsInitialSystemProcess")) return &systemProcess;
    if (!strcmp(name, "ZwAllocateVirtualMemory")) return (PVOID)mapView;
    if (!strcmp(name, "ZwFreeVirtualMemory")) return (PVOID)dropView;
    if (!strcmp(name, "MmProbeAndLockPages")) return (PVOID)probePages;
    if (!strcmp(name, "MmMapLockedPages")) return mappingFault == FAIL_ROUTINE ? NULL : (PVOID)mapPages;
    if (!strcmp(name, "MmUnlockPages")) {
        if (mappingFault == FAIL_RECORD) kern_fail_pool_after(1);
        return (PVOID)unlockPages;
    }
    return NULL;
}

static PVOID allocateUnderPressure(unsigned bytes)
{
    requestedMapBytes = bytes;
    kern_fail_pool_after(1);
    return ndisAlloc(NULL, bytes, 0x54455354, 0);
}

static void freeMappedMdl(PMDL mdl)
{
    MAPPED_RELEASE *release = currentMappedRelease();
    CHECK(mdl == release->Mdl && release->Unlocked && !release->Freed);
    release->Freed = TRUE;
}

static void checkListHelpers(PVOID handle)
{
    WKN6_NET_BUFFER_LIST list = {0}, dest = {0};
    WK6_NB_POOL_PARAMETERS p = {0};
    WKN6_NET_BUFFER *buffer;
    WK6_GENERIC_OBJECT *object;
    WKN6_OID_REQUEST source = {0}, *clone;
    KIRQL old;
    PVOID pool;
    long poolsBefore = kern_outstanding(KM_POOL), mdlsBefore = kern_outstanding(KM_MDL);

    KeRaiseIrql(DISPATCH_LEVEL, &old);
    kern_fail_pool_after(1);
    CHECK(NdisAllocateNetBufferListContext(&list, sizeof(PVOID), 0, 1) == WKN6_STATUS_RESOURCES);
    CHECK(NdisAllocateNetBufferListContext(&list, sizeof(PVOID), 0, 1) == WKN6_STATUS_SUCCESS);
    NdisFreeNetBufferListContext(&list, sizeof(PVOID));
    CHECK(!list.Context);
    p.Header.Type = WKN6_OBJECT_DEFAULT;
    p.Header.Revision = 1;
    p.Header.Size = sizeof(p);
    p.DataSize = 32;
    pool = NdisAllocateNetBufferPool(handle, &p);
    CHECK(pool);
    kern_fail_mdl();
    CHECK(!NdisAllocateNetBufferMdlAndData(pool));
    buffer = NdisAllocateNetBufferMdlAndData(pool);
    CHECK(buffer && buffer->CurrentMdl == buffer->MdlChain && buffer->CurrentMdlOffset == 32);
    NdisFreeNetBuffer(buffer);
    NdisFreeNetBufferPool(pool);
    list.NetBufferListInfo[7] = (PVOID)(ULONG_PTR)0xf9;
    dest.NetBufferListInfo[7] = (PVOID)(ULONG_PTR)0xabc0;
    NdisCopySendNetBufferListInfo(&dest, &list);
    CHECK((ULONG_PTR)dest.NetBufferListInfo[7] == 0xabc9);
    NdisCopyReceiveNetBufferListInfo(&dest, &list);
    CHECK(dest.NetBufferListInfo[7] == list.NetBufferListInfo[7]);
    CHECK(!NdisGetPacketFromNetBufferList(handle, &list));
    source.Header.Type = WKN6_OBJECT_OID_REQUEST;
    source.Header.Revision = 1;
    source.Header.Size = WKN6_SIZE_OID_REQUEST_1;
    kern_fail_pool_after(1);
    CHECK(NdisAllocateCloneOidRequest(handle, &source, 1, &clone) == WKN6_STATUS_RESOURCES && !clone);
    CHECK(NdisAllocateCloneOidRequest(handle, &source, 1, &clone) == WKN6_STATUS_SUCCESS);
    NdisFreeCloneOidRequest(handle, clone);
    kern_fail_pool_after(1);
    CHECK(!NdisAllocateGenericObject(NULL, 1, 12));
    object = NdisAllocateGenericObject(NULL, 1, 12);
    CHECK(object && object->Header.Size == sizeof(*object) + 12);
    NdisFreeGenericObject(object);
    CHECK(KeGetCurrentIrql() == DISPATCH_LEVEL);
    KeLowerIrql(old);
    CHECK(kern_outstanding(KM_POOL) == poolsBefore && kern_outstanding(KM_MDL) == mdlsBefore);
}

static void freeMappedAtDpc(void *arg)
{
    MAPPED_RELEASE *release = arg;
    KIRQL old;
    unsigned waited;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    if (release->FollowsPeer) {
        /* Choose which record detaches first while keeping both frees in flight. */
        for (waited = 0; waited < 100 && !concurrentUnlocks; ++waited)
            kern_stall(1);
        CHECK(concurrentUnlocks == 1);
    }
    CHECK(*(volatile unsigned char *)release->Address == 0x72);
    ndisFree(release->Address, LARGE_NDIS_BYTES, 0);
    CHECK(release->Unlocked && release->Freed);
    KeLowerIrql(old);
}

static void allocateMappedRelease(MAPPED_RELEASE *release)
{
    memset(release, 0, sizeof(*release));
    lastMappedMdl = NULL;
    release->Address = allocateUnderPressure(LARGE_NDIS_BYTES);
    release->Mdl = lastMappedMdl;
    CHECK(release->Address && release->Mdl && release->Mdl->MappedSystemVa == release->Address);
    *(unsigned char *)release->Address = 0x72;
}

static void releaseMappedPair(MAPPED_RELEASE *pair, unsigned leader)
{
    unsigned waited;
    CHECK(pair[0].Address != pair[1].Address && pair[0].Mdl != pair[1].Mdl);
    pair[1 - leader].FollowsPeer = TRUE;
    concurrentUnlocks = 0;
    concurrentReleases = pair;
    kern_mdl_free_hook(freeMappedMdl);
    pair[0].Worker = kern_spawn(freeMappedAtDpc, &pair[0], "release-first");
    pair[1].Worker = kern_spawn(freeMappedAtDpc, &pair[1], "release-second");
    for (waited = 0; waited < 100 && (!kern_done(pair[0].Worker) || !kern_done(pair[1].Worker)); ++waited)
        kern_sleep(1);
    CHECK(kern_done(pair[0].Worker) && kern_done(pair[1].Worker) && concurrentUnlocks == 2);
    kern_mdl_free_hook(NULL);
    concurrentReleases = NULL;
}

static void checkLargeAllocation(void)
{
    MAPPED_RELEASE pair[2];
    PVOID ordinary, first, second;
    WKN6_STATUS (WK6_API *tagAlloc)(PVOID *, UINT, ULONG);
    VOID (WK6_API *freeTag)(PVOID, WKN6_U32);
    VOID (WK6_API *freePriority)(PVOID, PVOID, WKN6_U32);
    KIRQL old;
    unsigned fault, nativeBefore, beforeBudgetView;
    long pool = kern_outstanding(KM_POOL), mdl = kern_outstanding(KM_MDL);

    ndisAlloc = (PVOID)Wk6Lookup("NdisAllocateMemoryWithTagPriority");
    ndisFree = (PVOID)Wk6Lookup("NdisFreeMemory");
    tagAlloc = (WKN6_STATUS (WK6_API *)(PVOID *, UINT, ULONG))Wk6Lookup("NdisAllocateMemoryWithTag");
    freeTag = (VOID (WK6_API *)(PVOID, WKN6_U32))Wk6Lookup("NdisFreeMemoryWithTag");
    freePriority = (VOID (WK6_API *)(PVOID, PVOID, WKN6_U32))Wk6Lookup("NdisFreeMemoryWithTagPriority");
    CHECK(ndisAlloc && ndisFree && tagAlloc && freeTag && freePriority);
    CHECK(freeTag == Wk6RouteFreeMemoryWithTag && freePriority == Wk6RouteFreeMemoryWithTagPriority);
    ordinary = ndisAlloc(NULL, 107, 0, 0);
    CHECK(ordinary && !viewCalls);
    expectedFree = ordinary;
    ndisFree(ordinary, 107, 0x12);
    CHECK(!expectedFree && nativeFrees == 1);
    CHECK(kern_outstanding(KM_POOL) == pool);
    CHECK(!allocateUnderPressure(LARGE_NDIS_BYTES));

    kern_system_lookup(mapLookup);
    CHECK(!allocateUnderPressure(LARGE_NDIS_BYTES));
    currentProcess = systemProcess;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    CHECK(!allocateUnderPressure(LARGE_NDIS_BYTES));
    KeLowerIrql(old);
    CHECK(!allocateUnderPressure(4096) && !allocateUnderPressure(0x1900000));
    CHECK(!viewCalls);

    allocateMappedRelease(&pair[0]);
    CHECK(views == 0 && lockedPages == 1 && mappings == 1);
    allocateMappedRelease(&pair[1]);
    CHECK(views == 0 && lockedPages == 2 && mappings == 2);
    CHECK(!allocateUnderPressure(0x1800000));
    expectedFree = (PUCHAR)pair[0].Address + 1;
    skipExpectedFree = 1;
    ndisFree(expectedFree, 107, 0x12);
    skipExpectedFree = 0;
    CHECK(!expectedFree && nativeFrees == 2 && mappings == 2);
    nativeBefore = nativeFrees;
    forbidNativeFree = 1;
    /* New records go at the head. Also release the head with its successor live. */
    releaseMappedPair(pair, 0);
    CHECK(!views && !lockedPages && !mappings);
    CHECK(kern_outstanding(KM_POOL) == pool && kern_outstanding(KM_MDL) == mdl);
    allocateMappedRelease(&pair[0]);
    allocateMappedRelease(&pair[1]);
    releaseMappedPair(pair, 1);
    CHECK(!views && !lockedPages && !mappings);
    CHECK(kern_outstanding(KM_POOL) == pool && kern_outstanding(KM_MDL) == mdl);
    CHECK(nativeFrees == nativeBefore);
    /* The requests total 32 MiB, but their pages total 32 MiB plus one page. */
    first = allocateUnderPressure(HALF_MAP_BUDGET + 1);
    CHECK(first && mappings == 1);
    beforeBudgetView = viewCalls;
    CHECK(!allocateUnderPressure(HALF_MAP_BUDGET - 1));
    CHECK(viewCalls == beforeBudgetView && mappings == 1);
    ndisFree(first, HALF_MAP_BUDGET + 1, 0);
    second = allocateUnderPressure(HALF_MAP_BUDGET - 1);
    CHECK(second && mappings == 1);
    ndisFree(second, HALF_MAP_BUDGET - 1, 0);
    CHECK(nativeFrees == nativeBefore);
    CHECK(!views && !lockedPages && !mappings);
    CHECK(kern_outstanding(KM_POOL) == pool && kern_outstanding(KM_MDL) == mdl);
    forbidNativeFree = 0;

    for (fault = FAIL_ROUTINE; fault <= FAIL_RELEASE; ++fault) {
        unsigned beforeView = viewCalls, beforeProbe = probeCalls, beforeMap = mapCalls;
        mappingFault = fault;
        kern_mdl_probe_fails(fault == FAIL_PROBE);
        releaseFailures = 1;
        CHECK(!allocateUnderPressure(LARGE_NDIS_BYTES));
        kern_mdl_probe_fails(0);
        CHECK(viewCalls == beforeView + (fault >= FAIL_VIEW));
        CHECK(probeCalls == beforeProbe + (fault >= FAIL_MAP));
        CHECK(mapCalls == beforeMap + (fault >= FAIL_MAP));
        CHECK(!views && !lockedPages && !mappings);
        CHECK(kern_outstanding(KM_POOL) == pool && kern_outstanding(KM_MDL) == mdl);
    }
    mappingFault = FAIL_RELEASE;
    releaseFailures = 2;
    CHECK(!allocateUnderPressure(LARGE_NDIS_BYTES));
    CHECK(views == 1 && !lockedPages && !mappings);
    mappingFault = MAP_OK;
    first = allocateUnderPressure(HALF_MAP_BUDGET);
    CHECK(first && !views);
    /* Filling the budget again checks that recovery refunded the full charge. */
    second = allocateUnderPressure(HALF_MAP_BUDGET);
    CHECK(second && mappings == 2);
    /* Question 1047: either tagged free takes a mapping back as its own. */
    forbidNativeFree = 1;
    freeTag(first, 0x41424344);
    CHECK(mappings == 1);
    freePriority(NULL, second, 0);
    forbidNativeFree = 0;
    CHECK(nativeFrees == nativeBefore);
    CHECK(!views && !lockedPages && !mappings);
    CHECK(kern_outstanding(KM_POOL) == pool && kern_outstanding(KM_MDL) == mdl);
    /* A pool block of either allocator, through either tagged free: the lower free,
     * once, which serves both (one kernel pool). NULL is no block. */
    ordinary = ndisAlloc(NULL, 107, 0, 0);
    CHECK(ordinary);
    freeTag(ordinary, 0x41424344);
    CHECK(nativeFrees == nativeBefore + 1);
    ordinary = NULL;
    CHECK(tagAlloc(&ordinary, 107, 0x41424344) == WKN6_STATUS_SUCCESS && ordinary);
    freePriority(NULL, ordinary, 0x41424344);
    CHECK(nativeFrees == nativeBefore + 2);
    ordinary = NULL;
    CHECK(tagAlloc(&ordinary, 107, 0x41424344) == WKN6_STATUS_SUCCESS && ordinary);
    freeTag(ordinary, 0);
    CHECK(nativeFrees == nativeBefore + 3);
    freeTag(NULL, 0);
    freePriority(NULL, NULL, 0);
    CHECK(nativeFrees == nativeBefore + 3);
    CHECK(kern_outstanding(KM_POOL) == pool && kern_outstanding(KM_MDL) == mdl);
    kern_system_lookup(NULL);
}

static void run(void *unused)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS chars = characteristics();
    WKN6_OID_REQUEST source = {0}, *clone;
    PVOID cloneHandle;
    PDEVICE_OBJECT oldPdo, pdo, testDevice;
    ULONG_PTR information;
    PVOID adapter;
    PDRIVER_ADD_DEVICE add;
    WKN6_STATUS (WK6_API *registerDriver)(PDRIVER_OBJECT, PUNICODE_STRING, PVOID,
        const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *, PVOID *);
    WKN_PIECE piece = { frame, sizeof(frame) };
    ULONG done, needed;
    long pool;
    unsigned number;
    (void)unused;
    table = WkNdisAnchor.Table;
    kern_host_key("\\Registry\\Machine\\RouteATest");
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\RouteATest");
    checkIncompleteLower();
    CHECK(Wk6BindLowerNames(hostLookup));
    CHECK(Wk6BindLowerNames(hostLookup));
    checkSpinLocks();
    /* An older host without the door's exports is said so at the bind. */
    CHECK(legacyProvider ? kern_logged("wkndis6: the host serves no door dispatch") >= 1
        : !kern_logged("wkndis6: the host serves no door dispatch"));
    CHECK(resetLookups == 1);
    if (minor == 20) checkLargeAllocation();
    CHECK(Wk6Lookup("NdisMRegisterMiniport") == NULL);
    registerDriver = (WKN6_STATUS (WK6_API *)(PDRIVER_OBJECT, PUNICODE_STRING, PVOID,
        const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *, PVOID *))Wk6Lookup("NdisMRegisterMiniportDriver");
    CHECK(registerDriver != NULL && NdisGetVersion() == 0x00060014U);
    {
        ULONG disabled = 1;
        kern_host_set("WkNdis6Disabled", REG_DWORD, &disabled, sizeof(disabled));
        CHECK(DllInitialize(&path) == STATUS_INVALID_DEVICE_REQUEST);
        kern_host_set("WkNdis6Disabled", REG_SZ, "1", 2);
        CHECK(DllInitialize(&path) == STATUS_SUCCESS);
        disabled = 0;
        kern_host_set("WkNdis6Disabled", REG_DWORD, &disabled, sizeof(disabled));
        CHECK(DllInitialize(&path) == STATUS_SUCCESS);
    }
    Wk5_WkNdisSetBootLevels(WKN6_LEVEL_61, 0);
    CHECK(NT_SUCCESS(Wk5_DllInitialize(&path)));
    CHECK(NdisGetVersion() == 0x00060001U);
    /* An NDIS 5 image bound to the host is told 5.1 (record 0117, section 4). */
    CHECK(((UINT (WK6_API *)(void))hostLookup("NdisGetVersion"))() == 0x00050001U);
    driverObject = kern_make_driver();
    CHECK(registerDriver(driverObject, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
    NdisMDeregisterMiniportDriver(driverHandle);
    Wk5_WkNdisSetBootLevels(WKN6_LEVEL_60, 0);
    CHECK(NT_SUCCESS(Wk5_DllInitialize(&path)) && NdisGetVersion() == 0x00060000U);
    CHECK(registerDriver(driverObject, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
    NdisMDeregisterMiniportDriver(driverHandle);
    Wk5_WkNdisSetBootLevels(WKN6_LEVEL_620, 0);
    CHECK(NT_SUCCESS(Wk5_DllInitialize(&path)));
    CHECK(((UINT (WK6_API *)(void))hostLookup("NdisGetVersion"))() == 0x00050001U && NdisGetVersion() == 0x00060014U);

    driverObject->DriverExtension->AddDevice = vendorAdd;
    driverObject->MajorFunction[IRP_MJ_CREATE] = vendorIrp;
    driverObject->DriverUnload = vendorUnload;
    pool = kern_outstanding(KM_POOL);
    CHECK(registerDriver(driverObject, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
    CHECK(kern_named("\\Device\\WkNdis") == NULL && kern_named("\\Device\\WkNdisWpa") == NULL);
    testDriverObjects(TRUE);
    CHECK(!unloads && kern_outstanding(KM_POOL) == pool);
    CHECK(Wk6ReferenceDriver(driverHandle) == NULL);
    CHECK(driverObject->DriverExtension->AddDevice == vendorAdd);
    /* The layer's dispatch stays on the object; its own device is the
     * vendor's, served by the kept entry. */
    CHECK(driverObject->MajorFunction[IRP_MJ_CREATE] != vendorIrp && driverObject->DriverUnload == vendorUnload);
    CHECK(NT_SUCCESS(IoCreateDevice(driverObject, 0, NULL, FILE_DEVICE_NETWORK, 0, FALSE, &testDevice)));
    CHECK(NT_SUCCESS(kern_irp(testDevice, IRP_MJ_CREATE, 0)) && vendorIrps == 1);
    IoDeleteDevice(testDevice);

    WkNdisNodes();
    oldPdo = startOldDriver();
    CHECK(registerDriver(driverObject, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
    CHECK(driverObject->DriverExtension->AddDevice != vendorAdd);
    driverObject->MajorFunction[IRP_MJ_CREATE] = vendorIrp;
    Wk6HostedEntryResult(driverObject, STATUS_SUCCESS);
    CHECK(driverObject->MajorFunction[IRP_MJ_CREATE] != vendorIrp);
    testDriverObjects(FALSE);
    CHECK(NT_SUCCESS(IoCreateDevice(driverObject, 0, NULL, FILE_DEVICE_NETWORK, 0, FALSE, &testDevice)));
    CHECK(NT_SUCCESS(kern_irp(testDevice, IRP_MJ_CREATE, 0)) && vendorIrps == 2);
    IoDeleteDevice(testDevice);
    pdo = kern_make_pdo();
    add = driverObject->DriverExtension->AddDevice;
    CHECK(NT_SUCCESS(add(driverObject, pdo)));
    CHECK(adds == 1 && vendorAdds == 1);
    /* The NDIS 5 miniport came first: the door is its own, not made again. */
    testDevice = kern_named("\\Device\\WkNdisWpa");
    CHECK(testDevice != NULL && testDevice->DriverObject != driverObject);
    pnpPdo = pdo;
    CHECK(NT_SUCCESS(kern_irp_info(pdo->AttachedDevice, IRP_MJ_PNP,
        IRP_MN_FILTER_RESOURCE_REQUIREMENTS, 0, &information)) && information == 42);
    filterResult = WKN6_STATUS_RESOURCES;
    CHECK(kern_irp_info(pdo->AttachedDevice, IRP_MJ_PNP,
        IRP_MN_FILTER_RESOURCE_REQUIREMENTS, 0, &information) == STATUS_NOT_SUPPORTED && !information);
    CHECK(filters == 2 && !starts && !initializes);
    if (failedInitializeVariant) {
        WK6_ADAPTER *original;
        unsigned called = timerCalls;
        CHECK(kern_pnp(pdo->AttachedDevice, IRP_MN_START_DEVICE) == STATUS_UNSUCCESSFUL);
        original = adapterHandle;
        CHECK(original && !original->Refs && !original->Lower && !original->Signature &&
            original->AddContext == &addContext && !halts && !removes && timerCalls == called);
        CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_STOP_DEVICE)));
        CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_START_DEVICE)));
        CHECK(adapterHandle == original && initializes == 2 && adds == 1);
        CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
        CHECK(halts == 1 && removes == 1);
        CHECK(NT_SUCCESS(kern_pnp(oldPdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
        NdisMDeregisterMiniportDriver(driverHandle);
        return;
    }
    CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_START_DEVICE)));
    CHECK(!NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_START_DEVICE)));
    CHECK(starts == 1 && initializes == 1 && kern_pdo_seen(pdo, IRP_MN_START_DEVICE) == 1);
    if (legacyProvider) {
        WK6_ADAPTER *bridge = adapterHandle;
        CHECK(!bridge->Driver->Beneath->RequestReset && !bridge->ResetRequested);
        NdisMResetMiniport(adapterHandle);
        CHECK(bridge->ResetRequested && !providerResets);
        kern_sleep(6100);
        settle();
        CHECK(resets == 1 && bridge->State.ResetPending && !bridge->ResetRequested);
        NdisMResetComplete(adapterHandle, WKN6_STATUS_SUCCESS, FALSE);
        settle();
        CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
        CHECK(NT_SUCCESS(kern_pnp(oldPdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
        NdisMDeregisterMiniportDriver(driverHandle);
        return;
    }
    checkIndexedConfigFailure(pdo);
    CHECK(initializes == 1 && restarts == 1 && ((WK6_ADAPTER *)adapterHandle)->State.State == WKN6_RUNNING);
    checkListHelpers(adapterHandle);
    {
        PVOID memory = &done;
        VOID (WK6_API *shared)(PVOID, ULONG, BOOLEAN, PVOID *, PHYSICAL_ADDRESS *);
        shared = (VOID (WK6_API *)(PVOID, ULONG, BOOLEAN, PVOID *, PHYSICAL_ADDRESS *))
            Wk6Lookup("NdisMAllocateSharedMemory");
        CHECK(shared != NULL);
        shared(adapterHandle, 4, FALSE, &memory, NULL);
        CHECK(memory == NULL);
    }
    {
        /* Record 0119, section 4.3: WKNDIS.SYS answers both alignments, the
         * DMA one for the adapter beneath this one. */
        ULONG (WK6_API *dma)(PVOID) = (ULONG (WK6_API *)(PVOID))Wk6Lookup("NdisMGetDmaAlignment");
        ULONG (WK6_API *aligned)(void) = (ULONG (WK6_API *)(void))Wk6Lookup("NdisGetSharedDataAlignment");
        CHECK(dma && aligned && ((WK6_ADAPTER *)adapterHandle)->Lower);
        CHECK(dma(adapterHandle) == Wk5_NdisMGetDmaAlignment(((WK6_ADAPTER *)adapterHandle)->Lower));
        CHECK(dma(adapterHandle) >= 1 && dma(&done) == 1);
        CHECK(aligned() == Wk5_NdisGetSharedDataAlignment() && aligned() >= 1);
    }
    {
        static const WCHAR prefix[] = L"WKNDIS adapter ";
        typedef WKN_STATUS (WK6_API *QUERY_NAME)(PUNICODE_STRING, PVOID);
        typedef VOID (WK6_API *FREE_MEMORY)(PVOID, UINT, UINT);
        QUERY_NAME query = (QUERY_NAME)Wk6Lookup("NdisMQueryAdapterInstanceName");
        FREE_MEMORY release = (FREE_MEMORY)Wk6Lookup("NdisFreeMemory");
        UNICODE_STRING name;
        CHECK(query && release);
        CHECK(query(&name, adapterHandle) == WKN_SUCCESS);
        CHECK(name.Buffer && name.Length >= sizeof(prefix));
        CHECK(!memcmp(name.Buffer, prefix, sizeof(prefix) - sizeof(WCHAR)));
        CHECK(name.MaximumLength == name.Length + sizeof(WCHAR) && !name.Buffer[name.Length / sizeof(WCHAR)]);
        release(name.Buffer, name.MaximumLength, 0);

        kern_fail_pool_after(1);
        CHECK(query(&name, adapterHandle) == WKN_RESOURCES);
        CHECK(!name.Buffer && !name.Length && !name.MaximumLength);
        RtlInitUnicodeString(&name, prefix);
        CHECK(query(&name, &done) == WKN_FAILURE);
        CHECK(!name.Buffer && !name.Length && !name.MaximumLength);
    }
    checkChild(pdo->AttachedDevice);
    adapter = claim();
    testTraffic(adapter);

    pendSend = pendOid = FALSE;
    CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_STOP_DEVICE)));
    CHECK(pauses == 1 && halts == 1 && haltAction == WK6_HALT_STOPPED && removes == 0);
    table->Release(1);
    CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_START_DEVICE)));
    CHECK(adds == 1 && starts == 2 && initializes == 2 && restarts == 2 && vendorAdds == 1);
    adapter = claim();
    pendSend = pendOid = TRUE;
    CHECK(table->Send(adapter, &piece, 1, frame) == WKN_PENDING);
    CHECK(table->Request(adapter, FALSE, VENDOR_OID, &oidValue, sizeof(oidValue), &done, &needed, &oidValue) == WKN_PENDING);
    settle();
    finishInSurprise = completeResetOnAbort = TRUE;
    CHECK(table->Reset(adapter) == WKN_PENDING);
    settle();
    CHECK(resets == 2 && resetCallbacks == 1);
    source.Header.Type = WKN6_OBJECT_OID_REQUEST;
    source.Header.Revision = 1;
    source.Header.Size = WKN6_SIZE_OID_REQUEST_1;
    source.Data.Query.InformationBuffer = &oidValue;
    cloneHandle = adapterHandle;
    CHECK(NdisAllocateCloneOidRequest(cloneHandle, &source, 1, &clone) == WKN6_STATUS_SUCCESS);
    CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_SURPRISE_REMOVAL)));
    CHECK(pnpEvents == 1 && pauses == 2 && halts == 2 && haltAction == WKN6_HALT_SURPRISE_REMOVED);
    CHECK(surpriseOrder < withdrawOrder && withdrawOrder < haltOrder);
    CHECK(sendCallbacks == 3 && requestCallbacks == 3 && withdrawn == 2 && removes == 0);
    CHECK(resetCallbacks == 2 && resetStatus == WKN_REQUEST_ABORTED);
    CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
    CHECK(pnpEvents == 1 && halts == 2 && removes == 1 && !pdo->AttachedDevice);
    CHECK(!Wk6ReferenceAdapter(cloneHandle) && clone->Data.Query.InformationBuffer == &oidValue);
    NdisFreeCloneOidRequest(cloneHandle, clone);
    table->Release(1);
    pdo = kern_make_pdo();
    CHECK(NT_SUCCESS(add(driverObject, pdo)));
    pnpPdo = pdo;
    pnpStartsBelow = 0;
    CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_START_DEVICE)));
    finishInSurprise = completeResetOnAbort = FALSE;
    adapter = claim();
    saveAddressing(adapter);
    CHECK(table->Request(adapter, FALSE, VENDOR_OID, &oidValue, sizeof(oidValue),
        &done, &needed, &oidValue) == WKN_PENDING);
    settle();
    CHECK(pendingOid && table->Reset(adapter) == WKN_PENDING);
    settle();
    NdisMResetComplete(adapterHandle, WKN6_STATUS_SUCCESS, TRUE);
    settle();
    CHECK(pendingOid && resetCallbacks == 2 && addressingSets == 3);
    CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_STOP_DEVICE)));
    CHECK(!pendingOid && resetCallbacks == 3 && resetStatus == WKN_REQUEST_ABORTED);
    CHECK(addressingSets == 3 && requestCallbacks == 4 && oidStatus == WKN_REQUEST_ABORTED);
    trackAddressing = 0;
    table->Release(1);
    CHECK(removes == 1);
    CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
    CHECK(removes == 2 && !pdo->AttachedDevice);
    pnpPdo = kern_make_pdo();
    pnpStartsBelow = 0;
    startResult = WKN6_STATUS_RESOURCES;
    CHECK(NT_SUCCESS(add(driverObject, pnpPdo)));
    CHECK(kern_pnp(pnpPdo->AttachedDevice, IRP_MN_START_DEVICE) == STATUS_INSUFFICIENT_RESOURCES);
    ++failedStarts;
    CHECK(starts == 4 && initializes == 3 && removes == 2 && !kern_pdo_seen(pnpPdo, IRP_MN_START_DEVICE));
    startResult = WKN6_STATUS_SUCCESS;
    {
        PDRIVER_DISPATCH *busPnp = &pnpPdo->DriverObject->MajorFunction[IRP_MJ_PNP];
        PDRIVER_DISPATCH original = *busPnp;
        *busPnp = failPdoStart;
        CHECK(kern_pnp(pnpPdo->AttachedDevice, IRP_MN_START_DEVICE) == STATUS_UNSUCCESSFUL);
        *busPnp = original;
    }
    ++failedStarts;
    CHECK(starts == 5 && initializes == 3 && removes == 2);
    CHECK(NT_SUCCESS(kern_pnp(pnpPdo->AttachedDevice, IRP_MN_START_DEVICE)));
    CHECK(adds == 3 && vendorAdds == 3 && starts == 6 && initializes == 4);
    CHECK(NT_SUCCESS(kern_pnp(pnpPdo->AttachedDevice, IRP_MN_STOP_DEVICE)));
    startResult = WKN6_STATUS_RESOURCES;
    CHECK(kern_pnp(pnpPdo->AttachedDevice, IRP_MN_START_DEVICE) == STATUS_INSUFFICIENT_RESOURCES);
    ++failedStarts;
    CHECK(NT_SUCCESS(kern_pnp(pnpPdo->AttachedDevice, IRP_MN_STOP_DEVICE)));
    CHECK(starts == 7 && initializes == 4 && removes == 2);
    startResult = WKN6_STATUS_SUCCESS;
    CHECK(NT_SUCCESS(kern_pnp(pnpPdo->AttachedDevice, IRP_MN_START_DEVICE)));
    CHECK(adds == 3 && vendorAdds == 3 && starts == 8 && initializes == 5);
    {
        typedef VOID (WK6_API *REQUEST_RESET)(PVOID);
        REQUEST_RESET requestReset = (REQUEST_RESET)Wk6Lookup("NdisMResetMiniport");
        unsigned before = resets, callbacksBefore = resetCallbacks;
        unsigned expected = before + (minor == 89);
        CHECK(requestReset == NdisMResetMiniport);
        requestReset(driverHandle);
        requestReset(adapterHandle);
        requestReset(adapterHandle);
        settle();
        CHECK(resets == expected && ((WK6_ADAPTER *)adapterHandle)->State.ResetPending == (minor == 89));
        /* a request reaches the provider only while no reset is pending, so one or two of the
         * two requests are forwarded, by when the reset loop first runs; the reset count above is fixed */
        CHECK(minor == 89 ? (providerResets == 1U || providerResets == 2U) : providerResets == 0U);
        if (minor == 89) {
            requestReset(adapterHandle);
            NdisMResetComplete(adapterHandle, WKN6_STATUS_SUCCESS, FALSE);
        }
        kern_sleep(2100);
        settle();
        CHECK(resets == expected && !((WK6_ADAPTER *)adapterHandle)->State.ResetPending);
        CHECK(resetCallbacks == callbacksBefore);
    }
    if (minor == 89) {
        WKN6_OID_REQUEST *retired;
        unsigned i;
        unsigned before = resets, callbacksBefore = requestCallbacks;
        adapter = claim();
        CHECK(table->Request(adapter, FALSE, VENDOR_OID, &oidValue, sizeof(oidValue),
            &done, &needed, &oidValue) == WKN_PENDING);
        kern_quiesce();
        /* The request reaches the image from the layer's passive worker, which
         * kern_quiesce does not wait for; wait for it, a bounded time. */
        for (i = 0; !pendingOid && i < 100; ++i) kern_sleep(1);
        CHECK(pendingOid && resets == before);
        {
            WKN6_OID_REQUEST saved;
            KIRQL old;
            memcpy(&saved, pendingOid, sizeof(saved));
            KeRaiseIrql(DISPATCH_LEVEL, &old);
            NdisMDirectOidRequestComplete(adapterHandle, pendingOid, WKN6_STATUS_FAILURE);
            KeLowerIrql(old);
            CHECK(requestCallbacks == callbacksBefore && !memcmp(pendingOid, &saved, sizeof(saved)));
        }
        kern_sleep(6100);
        settle();
        CHECK(resets == before + 1 && ((WK6_ADAPTER *)adapterHandle)->State.ResetPending);
        NdisMResetComplete(adapterHandle, WKN6_STATUS_SUCCESS, FALSE);
        settle();
        CHECK(requestCallbacks == callbacksBefore + 1 && oidStatus == WKN_REQUEST_ABORTED);
        retired = pendingOid;
        pendingOid = NULL;
        NdisMOidRequestComplete(adapterHandle, retired, WKN6_STATUS_SUCCESS);
        CHECK(requestCallbacks == callbacksBefore + 1 && resets == before + 1);
        table->Release(1);
    }
    CHECK(NT_SUCCESS(kern_pnp(pnpPdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
    CHECK(removes == 3 && !pnpPdo->AttachedDevice);
    testWithdraw();
    CHECK(unloads == 1 && vendorUnloads == 1 && Wk6ReferenceDriver(driverHandle) == NULL);
    CHECK(driverObject->DriverExtension->AddDevice == vendorAdd && driverObject->DriverUnload == vendorUnload);
    CHECK(table->Find(address, &number) == WKN_ADAPTER_NOT_FOUND);
    CHECK(add(driverObject, pdo) == STATUS_NO_SUCH_DEVICE);
    CHECK(NT_SUCCESS(kern_pnp(oldPdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)) && oldHalts == 1);
    CHECK(kern_outstanding(KM_MDL) == 0 && kern_outstanding(KM_KEY) == 0);
}

/* Question 976: with only a route A wrapper registered, the host makes the
 * supplicant's door at the wrapper's first adapter, on its driver object,
 * reached through the route's dispatch; once, and the host's, so neither a
 * miniport's deregistration nor its adapters' removal takes it. */
/* A vendor device's requests while its driver is withdrawn: each either
 * served by the vendor's own entry or refused, never given to anything else
 * (the stress of the harness's interleavings, as the door prober below). */
static PDEVICE_OBJECT busyDevice;
static volatile int busyStop;
static unsigned busyServed, busyRefused;

static void vendorBusy(void *unused)
{
    (void)unused;
    while (!busyStop) {
        if (NT_SUCCESS(kern_irp(busyDevice, IRP_MJ_CREATE, 0))) ++busyServed; else ++busyRefused;
        kern_point();
    }
}

static void runDoor(void *unused)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS chars = characteristics();
    WKN6_STATUS (WK6_API *registerDriver)(PDRIVER_OBJECT, PUNICODE_STRING, PVOID,
        const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *, PVOID *);
    WKN_STATUS (NTAPI *deregisterDevice)(PVOID);
    struct { WKN_WPA_LIST_REPLY H; WKN_WPA_ADAPTER A[2]; } list;
    PDEVICE_OBJECT door, pdo, second;
    PFILE_OBJECT f;
    ULONG_PTR info = 0;
    (void)unused;
    kern_host_key("\\Registry\\Machine\\RouteATest");
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\RouteATest");
    CHECK(Wk6BindLowerNames(hostLookup));
    Wk5_WkNdisSetBootLevels(WKN6_LEVEL_620, 0);
    CHECK(NT_SUCCESS(Wk5_DllInitialize(&path)));
    registerDriver = (WKN6_STATUS (WK6_API *)(PDRIVER_OBJECT, PUNICODE_STRING, PVOID,
        const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *, PVOID *))Wk6Lookup("NdisMRegisterMiniportDriver");
    CHECK(registerDriver != NULL);
    driverObject = kern_make_driver();
    driverObject->MajorFunction[IRP_MJ_CREATE] = vendorIrp;   /* the vendor's own entry, kept below */
    CHECK(registerDriver(driverObject, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
    Wk6HostedEntryResult(driverObject, STATUS_SUCCESS);
    /* Registered, its DriverEntry done, no adapter: no anchor, no door yet. */
    CHECK(!kern_named("\\Device\\WkNdis") && !kern_named("\\Device\\WkNdisWpa"));
    pdo = kern_make_pdo();
    CHECK(NT_SUCCESS(driverObject->DriverExtension->AddDevice(driverObject, pdo)));
    door = kern_named("\\Device\\WkNdisWpa");
    CHECK(door != NULL && door->DriverObject == driverObject);
    CHECK(kern_link("\\DosDevices\\WKNWPA") && !strcmp(kern_link("\\DosDevices\\WKNWPA"), "\\Device\\WkNdisWpa"));
    /* Through the route's dispatch to the door's own routines. */
    f = kern_file();
    CHECK(kern_open(door, f, UserMode) == STATUS_SUCCESS);
    memset(&list, 0xA5, sizeof(list));
    CHECK(kern_ioctl(door, f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list), &info) == STATUS_SUCCESS);
    CHECK(info >= sizeof(WKN_WPA_REPLY) && ((WKN_WPA_REPLY *)&list)->Result == WKN_WPA_OK);
    CHECK(list.H.Level == WKN_WPA_LEVEL && list.H.Total == 0 && list.H.Count == 0);
    /* The route A adapter started is listed through it, as any other. */
    pnpPdo = pdo;
    CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_START_DEVICE)));
    CHECK(starts == 1 && initializes == 1);
    settle();
    memset(&list, 0xA5, sizeof(list));
    CHECK(kern_ioctl(door, f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list), &info) == STATUS_SUCCESS);
    CHECK(((WKN_WPA_REPLY *)&list)->Result == WKN_WPA_OK && list.H.Total == 1 && list.H.Count == 1);
    CHECK(!memcmp(list.A[0].Permanent, address, sizeof(address)) && list.A[0].Wireless == WKN_WPA_NO);
    /* A miniport's deregistration does not take the host's door. */
    deregisterDevice = (WKN_STATUS (NTAPI *)(PVOID))hostLookup("NdisMDeregisterDevice");
    CHECK(deregisterDevice != NULL && deregisterDevice(door) == WKN_FAILURE);
    CHECK(kern_named("\\Device\\WkNdisWpa") == door);
    /* A second adapter makes no second door. */
    second = kern_make_pdo();
    CHECK(NT_SUCCESS(driverObject->DriverExtension->AddDevice(driverObject, second)));
    CHECK(kern_named("\\Device\\WkNdisWpa") == door && kern_logged("wkndis: WKNWPA device and link ready") == 1);
    CHECK(kern_cleanup(door, f) == STATUS_SUCCESS && kern_close(door, f) == STATUS_SUCCESS);
    CHECK(f->FsContext == NULL);
    free(f);
    CHECK(NT_SUCCESS(kern_pnp(second->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
    CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
    CHECK(removes == 2 && !pdo->AttachedDevice && !second->AttachedDevice);
    /* The adapters gone, the door stays and still answers. */
    CHECK(kern_named("\\Device\\WkNdisWpa") == door);
    f = kern_file();
    CHECK(kern_open(door, f, UserMode) == STATUS_SUCCESS);
    CHECK(kern_cleanup(door, f) == STATUS_SUCCESS && kern_close(door, f) == STATUS_SUCCESS);
    free(f);
    /* The door's wrapper withdrawn explicitly with a door handle open and
     * another wrapper's adapter present (record 0122, section 3.1, item 5):
     * the open handle's controls, cleanup and close still reach the door, the
     * other adapter is still listed, and the vendor's own entry still serves
     * its other devices. */
    {
        PDRIVER_OBJECT first = driverObject, other = kern_make_driver();
        PVOID firstHandle = driverHandle, otherHandle;
        PDEVICE_OBJECT otherPdo = kern_make_pdo(), vendorDevice;
        unsigned irpsBefore;
        f = kern_file();
        CHECK(kern_open(door, f, UserMode) == STATUS_SUCCESS);
        driverObject = other;
        CHECK(registerDriver(other, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
        Wk6HostedEntryResult(other, STATUS_SUCCESS);
        otherHandle = driverHandle;
        CHECK(NT_SUCCESS(other->DriverExtension->AddDevice(other, otherPdo)));
        pnpPdo = otherPdo;
        pnpStartsBelow = 0;
        CHECK(NT_SUCCESS(kern_pnp(otherPdo->AttachedDevice, IRP_MN_START_DEVICE)));
        settle();
        driverObject = first;
        driverHandle = firstHandle;
        if (explicitWithdraw)
            NdisMDeregisterMiniportDriver(firstHandle);   /* outside any unload (record 0122, section 3.1, item 5) */
        else
            first->DriverUnload(first);        /* the vendor's unload deregisters it */
        driverHandle = otherHandle;
        CHECK(kern_named("\\Device\\WkNdisWpa") == door && door->DriverObject == first);
        memset(&list, 0xA5, sizeof(list));
        CHECK(kern_ioctl(door, f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list), &info) == STATUS_SUCCESS);
        CHECK(((WKN_WPA_REPLY *)&list)->Result == WKN_WPA_OK && list.H.Total == 1 && list.H.Count == 1);
        CHECK(kern_cleanup(door, f) == STATUS_SUCCESS && kern_close(door, f) == STATUS_SUCCESS);
        free(f);
        irpsBefore = vendorIrps;
        CHECK(NT_SUCCESS(IoCreateDevice(first, 0, NULL, FILE_DEVICE_NETWORK, 0, FALSE, &vendorDevice)));
        CHECK(NT_SUCCESS(kern_irp(vendorDevice, IRP_MJ_CREATE, 0)) && vendorIrps == irpsBefore + 1);
        /* The same driver object is not registered again while the door keeps
         * this layer's dispatch on it: the refusal leaves the vendor's entry
         * serving its device and the door answering. */
        driverObject = first;
        CHECK(first->MajorFunction[IRP_MJ_CREATE] != vendorIrp);
        {
            PVOID again = NULL;
            CHECK(registerDriver(first, &path, &driverHandle, &chars, &again) != WKN6_STATUS_SUCCESS && !again);
        }
        CHECK(kern_logged("wkndis6: a driver object that keeps the supplicant's door is not registered again") == 1);
        CHECK(first->MajorFunction[IRP_MJ_CREATE] != vendorIrp && first->MajorFunction[IRP_MJ_CREATE] != NULL);
        CHECK(NT_SUCCESS(kern_irp(vendorDevice, IRP_MJ_CREATE, 0)) && vendorIrps == irpsBefore + 2);
        f = kern_file();
        CHECK(kern_open(door, f, UserMode) == STATUS_SUCCESS);
        memset(&list, 0xA5, sizeof(list));
        CHECK(kern_ioctl(door, f, WKN_WPA_LIST, NULL, 0, &list, sizeof(list), &info) == STATUS_SUCCESS);
        CHECK(((WKN_WPA_REPLY *)&list)->Result == WKN_WPA_OK);
        CHECK(kern_cleanup(door, f) == STATUS_SUCCESS && kern_close(door, f) == STATUS_SUCCESS);
        free(f);
        driverHandle = otherHandle;
        IoDeleteDevice(vendorDevice);
        driverObject = other;
        CHECK(NT_SUCCESS(kern_pnp(otherPdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
        /* A driver without the door withdrawn while its own device is busy:
         * its requests are refused while it is withdrawn and reach the
         * vendor's kept entry after, through the layer's dispatch, which
         * stays on the object (record 0030, section 3.4f). */
        {
            PDRIVER_OBJECT third = kern_make_driver();
            PVOID thirdHandle;
            int busy;
            unsigned irpsAt;
            third->MajorFunction[IRP_MJ_CREATE] = vendorIrp;
            driverObject = third;
            CHECK(registerDriver(third, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
            Wk6HostedEntryResult(third, STATUS_SUCCESS);
            thirdHandle = driverHandle;
            CHECK(NT_SUCCESS(IoCreateDevice(third, 0, NULL, FILE_DEVICE_NETWORK, 0, FALSE, &busyDevice)));
            busyStop = 0;
            busyServed = busyRefused = 0;
            irpsAt = vendorIrps;
            busy = kern_spawn(vendorBusy, NULL, "vendor-busy-2");
            NdisMDeregisterMiniportDriver(thirdHandle);
            busyStop = 1;
            while (!kern_done(busy)) kern_sleep(1);
            CHECK(vendorIrps == irpsAt + busyServed);   /* refused while withdrawn, never misrouted */
            CHECK(third->MajorFunction[IRP_MJ_CREATE] != vendorIrp && third->MajorFunction[IRP_MJ_CREATE] != NULL);
            CHECK(NT_SUCCESS(kern_irp(busyDevice, IRP_MJ_CREATE, 0)) && vendorIrps == irpsAt + busyServed + 1);
            IoDeleteDevice(busyDevice);
            driverHandle = otherHandle;
            driverObject = other;
        }
        /* A driver withdrawn with a started adapter: inside its halt, after
         * the host has taken the adapter off its list, requests for the
         * adapter's FDO and for the vendor's other device are both refused,
         * neither reaching the vendor's entry. */
        {
            PDRIVER_OBJECT fourth = kern_make_driver();
            PDEVICE_OBJECT fourthPdo = kern_make_pdo(), vendorOwn;
            PVOID fourthHandle;
            fourth->MajorFunction[IRP_MJ_CREATE] = vendorIrp;
            driverObject = fourth;
            CHECK(registerDriver(fourth, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
            Wk6HostedEntryResult(fourth, STATUS_SUCCESS);
            fourthHandle = driverHandle;
            CHECK(NT_SUCCESS(fourth->DriverExtension->AddDevice(fourth, fourthPdo)));
            pnpPdo = fourthPdo;
            pnpStartsBelow = 0;
            CHECK(NT_SUCCESS(kern_pnp(fourthPdo->AttachedDevice, IRP_MN_START_DEVICE)));
            settle();
            CHECK(NT_SUCCESS(IoCreateDevice(fourth, 0, NULL, FILE_DEVICE_NETWORK, 0, FALSE, &vendorOwn)));
            haltProbeFdo = fourthPdo->AttachedDevice;
            haltProbeVendor = vendorOwn;
            haltProbed = 0;
            NdisMDeregisterMiniportDriver(fourthHandle);
            CHECK(haltProbed == 1 && !fourthPdo->AttachedDevice);
            haltProbeFdo = haltProbeVendor = NULL;
            IoDeleteDevice(vendorOwn);
            driverHandle = otherHandle;
            driverObject = other;
        }
    }
}

/* The door's link refused (a link of that name already there): the host
 * clears its door pointer under its lock and deletes the device, while
 * another processor asks WkNdisDoorOn about the same driver object. The
 * prober never touches the deleted device (the harness unmaps freed
 * memory) and the door is reported off once it is gone. A stress of the
 * interleavings the harness's preemption points allow, over the seeds
 * make check runs, not a forced order. */
static volatile int proberStop;
static unsigned proberOn, proberOff;

static void doorProber(void *unused)
{
    (void)unused;
    while (!proberStop) {
        if (WkNdisDoorOn(driverObject)) ++proberOn; else ++proberOff;
        kern_point();
    }
}

static void runDoorLink(void *unused)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS chars = characteristics();
    WKN6_STATUS (WK6_API *registerDriver)(PDRIVER_OBJECT, PUNICODE_STRING, PVOID,
        const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *, PVOID *);
    PDEVICE_OBJECT pdo;
    int prober;
    (void)unused;
    kern_host_key("\\Registry\\Machine\\RouteATest");
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\RouteATest");
    CHECK(Wk6BindLowerNames(hostLookup));
    Wk5_WkNdisSetBootLevels(WKN6_LEVEL_620, 0);
    CHECK(NT_SUCCESS(Wk5_DllInitialize(&path)));
    registerDriver = (WKN6_STATUS (WK6_API *)(PDRIVER_OBJECT, PUNICODE_STRING, PVOID,
        const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *, PVOID *))Wk6Lookup("NdisMRegisterMiniportDriver");
    CHECK(registerDriver != NULL);
    driverObject = kern_make_driver();
    CHECK(registerDriver(driverObject, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
    Wk6HostedEntryResult(driverObject, STATUS_SUCCESS);
    kern_link_set("\\DosDevices\\WKNWPA", "\\Device\\Elsewhere");
    CHECK(!WkNdisDoorOn(driverObject) && !WkNdisDoorOn(NULL));
    prober = kern_spawn(doorProber, NULL, "door-prober");
    pdo = kern_make_pdo();
    driverObject->DriverExtension->AddDevice(driverObject, pdo);
    CHECK(kern_logged("wkndis: a control device's link not made") >= 1);
    CHECK(!kern_named("\\Device\\WkNdisWpa") && !WkNdisDoorOn(driverObject));
    CHECK(!strcmp(kern_link("\\DosDevices\\WKNWPA"), "\\Device\\Elsewhere"));
    proberStop = 1;
    while (!kern_done(prober)) kern_sleep(1);
    CHECK(proberOn + proberOff > 0);
    if (pdo->AttachedDevice) CHECK(NT_SUCCESS(kern_pnp(pdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
}

/* Record 0030, section 3.4f, and record 0085, section 3.10a: a route A
 * wrapper withdrawn while a filter is still attached above its adapter's FDO,
 * a file still open on its control and on the host's anchor. WDMHOST.SYS
 * holds the FDO's deletion until the filter detaches; until then a request
 * the filter sends the FDO is the host's, never the vendor's, as are the
 * control's and the anchor file's, while the vendor's own device is served
 * by its kept entries. Once by NdisMDeregisterMiniportDriver, then, after
 * the same driver object registers again, by the system's unload. */
static unsigned senderLive, senderHost;
static PDEVICE_OBJECT reusedAt;          /* the last round's FDO, its report held */

/* Bounded, as the harness keeps every IRP it makes. */
static void fdoSender(void *device)
{
    unsigned sent = 0;
    while (!senderStop && sent++ < 4000) {
        NTSTATUS s = kern_irp(device, IRP_MJ_DEVICE_CONTROL, 0);
        CHECK(s == STATUS_INVALID_DEVICE_REQUEST || s == STATUS_DELETE_PENDING);
        if (s == STATUS_INVALID_DEVICE_REQUEST) ++senderLive;
        else ++senderHost;
        kern_point();
    }
}

/* A request for a device of the host's that the kernel admitted before its
 * deletion and that is dispatched after the backend's token: answered as for
 * a device being deleted (record 0030, section 3.4f), whatever registration
 * the object has, and never given to a vendor's entry (vendorIrp checks
 * hostFdo). The device is held as the request's reference holds it. */
static void retiredOpen(PDEVICE_OBJECT device)
{
    PDEVICE_OBJECT was = hostFdo;
    PFILE_OBJECT file = kern_file();
    unsigned before = vendorIrps;
    hostFdo = device;
    CHECK(kern_open(device, file, UserMode) == STATUS_DELETE_PENDING);
    CHECK(kern_irp(device, IRP_MJ_DEVICE_CONTROL, 0) == STATUS_DELETE_PENDING);
    CHECK(kern_irp(device, IRP_MJ_CLOSE, 0) == STATUS_SUCCESS);
    CHECK(vendorIrps == before);
    hostFdo = was;
    free(file);
}

static PDEVICE_OBJECT admissionPdo, rejectedFdo;

static void takeLastLiveSlot(PDEVICE_OBJECT source)
{
    kern_device_hold(source);
    rejectedFdo = source;
    CHECK(NT_SUCCESS(driverObject->DriverExtension->AddDevice(driverObject, admissionPdo)));
}

static void retireFailedAdd(int liveFull)
{
    PDEVICE_OBJECT pdo = kern_make_pdo(), fdo = NULL;
    PDEVICE_OBJECT fillers[WKN_LIVE_MAX - 1];
    unsigned i, reported;
    IRP create = {0};
    NTSTATUS status;

    if (liveFull) {
        admissionPdo = kern_make_pdo();
        for (i = 0; i < WKN_LIVE_MAX - 1; ++i) {
            fillers[i] = kern_make_pdo();
            CHECK(NT_SUCCESS(driverObject->DriverExtension->AddDevice(driverObject, fillers[i])));
        }
        /* The preflight sees one free slot. Another add takes it after the
         * first FDO attaches, before makeLive can admit that FDO. */
        rejectedFdo = NULL;
        kern_on_attach(takeLastLiveSlot);
        kern_delete_report_hold(1);
    } else {
        kern_fail_attach(&fdo);
    }
    reported = kern_deletes_reported();
    CHECK(driverObject->DriverExtension->AddDevice(driverObject, pdo) ==
          (liveFull ? STATUS_INSUFFICIENT_RESOURCES : STATUS_UNSUCCESSFUL));
    if (liveFull) fdo = rejectedFdo;
    CHECK(fdo && !pdo->AttachedDevice);
    create.Current = &create.Stack[0];
    create.Current->MajorFunction = IRP_MJ_CREATE;
    if (liveFull) {
        /* A create admitted before deletion can see the stamp while the report is held. */
        CHECK(kern_deletes_reported() == reported);
        CHECK(WkNdisHostRetired(fdo, &create, &status));
        CHECK(status == STATUS_DELETE_PENDING && create.IoStatus.Status == status);
        kern_delete_report_hold(0);
        kern_delete_report_release();
        memset(&create, 0, sizeof(create));
        create.Current = &create.Stack[0];
        create.Current->MajorFunction = IRP_MJ_CREATE;
    }
    CHECK(kern_deletes_reported() == reported + 1 && !WkNdisHostOwns(fdo));
    CHECK(WkNdisHostRetired(fdo, &create, &status));
    CHECK(status == STATUS_DELETE_PENDING && create.IoStatus.Status == status);
    retiredOpen(fdo);
    kern_device_release(fdo);
    /* kern_make_pdo uses calloc outside the kernel device allocator. */
    free(pdo->DeviceExtension);
    free(pdo);
    if (liveFull) {
        CHECK(NT_SUCCESS(kern_pnp(admissionPdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
        free(admissionPdo->DeviceExtension);
        free(admissionPdo);
        for (i = 0; i < WKN_LIVE_MAX - 1; ++i) {
            CHECK(NT_SUCCESS(kern_pnp(fillers[i]->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
            free(fillers[i]->DeviceExtension);
            free(fillers[i]);
        }
    }
}

static void retireRound(PDEVICE_OBJECT own, int byUnload)
{
    PDRIVER_DISPATCH entries[IRP_MJ_MAXIMUM_FUNCTION + 1] = { NULL };
    WK6_DEVICE_ATTRIBUTES attrs = {0};
    UNICODE_STRING name;
    PDEVICE_OBJECT pdo, fdo, filter, anchor, control;
    PDRIVER_OBJECT filterDriver = kern_make_driver();
    PFILE_OBJECT controlFile = kern_file(), anchorFile = kern_file();
    PVOID controlHandle;
    unsigned before, reported;
    int sender;
    pdo = kern_make_pdo();
    CHECK(NT_SUCCESS(driverObject->DriverExtension->AddDevice(driverObject, pdo)));
    fdo = pdo->AttachedDevice;
    if (reusedAt) {
        /* The host's new FDO at the address of the last round's, whose
         * report is still held: the report, late, ends the old record only. */
        CHECK(fdo == reusedAt && WkNdisHostOwns(fdo));
        kern_delete_report_hold(0);
        reported = kern_deletes_reported();
        kern_delete_report_release();
        CHECK(kern_deletes_reported() == reported + 1 && WkNdisHostOwns(fdo));
        reusedAt = NULL;
    }
    pnpPdo = pdo;
    pnpStartsBelow = 0;
    CHECK(NT_SUCCESS(kern_pnp(fdo, IRP_MN_START_DEVICE)));
    CHECK(NT_SUCCESS(IoCreateDevice(filterDriver, 0, NULL, FILE_DEVICE_NETWORK, 0, FALSE, &filter)));
    CHECK(IoAttachDeviceToDeviceStack(filter, pdo) == fdo && fdo->AttachedDevice == filter);
    entries[IRP_MJ_CREATE] = vendorIrp;
    entries[IRP_MJ_CLOSE] = vendorIrp;
    attrs.Header = header(0x85, 1, WKN6_THROUGH(WK6_DEVICE_ATTRIBUTES, ClassGuid));
    RtlInitUnicodeString(&name, L"\\Device\\RouteARetire");
    attrs.DeviceName = &name;
    attrs.MajorFunctions = entries;
    CHECK(NdisRegisterDeviceEx(driverHandle, &attrs, &control, &controlHandle) == WKN6_STATUS_SUCCESS);
    before = vendorIrps;
    CHECK(kern_open(control, controlFile, UserMode) == STATUS_SUCCESS && vendorIrps == before + 1);
    kern_device_hold(control);
    anchor = kern_named("\\Device\\WkNdis");
    CHECK(anchor && anchor->DriverObject == driverObject);
    CHECK(kern_open(anchor, anchorFile, KernelMode) == STATUS_SUCCESS);
    kern_device_hold(anchor);
    /* A live host device gives no token (a deletion of another driver's
     * device at its address meanwhile ends no record), and a report with
     * anything but a token ends nothing. */
    CHECK(!WkNdisDeviceDeleting(fdo) && !WkNdisDeviceDeleting(control));
    WkNdisDeviceDeleted(fdo);
    WkNdisDeviceDeleted(control);
    CHECK(WkNdisHostOwns(fdo) && WkNdisHostOwns(control));
    reported = kern_deletes_reported();

    /* A filter's requests to the FDO throughout the withdrawal, on another
     * processor: none reaches a vendor routine (vendorIrp checks). */
    hostFdo = fdo;
    senderStop = 0;
    senderLive = senderHost = 0;
    sender = kern_spawn(fdoSender, fdo, "filter-sender");
    CHECK(sender >= 0);
    while (!senderLive) kern_point();
    if (byUnload) driverObject->DriverUnload(driverObject);
    else NdisMDeregisterMiniportDriver(driverHandle);
    senderStop = 1;
    while (!kern_done(sender)) kern_point();
    /* It sent both to the live adapter and to the withdrawn one. */
    CHECK(senderLive && senderHost);
    CHECK(Wk6ReferenceDriver(driverHandle) == NULL && !kern_named("\\Device\\WkNdis"));

    /* The FDO waits for the filter; what the filter sends it is the host's. */
    CHECK(kern_delete_waiting(fdo) && fdo->AttachedDevice == filter);
    before = vendorIrps;
    CHECK(kern_irp(fdo, IRP_MJ_CREATE, 0) == STATUS_DELETE_PENDING);
    CHECK(kern_irp(fdo, IRP_MJ_DEVICE_CONTROL, 0) == STATUS_DELETE_PENDING);
    CHECK(kern_irp(fdo, IRP_MJ_CLOSE, 0) == STATUS_SUCCESS);
    CHECK(kern_irp(fdo, IRP_MJ_PNP, IRP_MN_QUERY_CAPABILITIES) == (NTSTATUS)0xC00000BB);
    CHECK(kern_irp(fdo, IRP_MJ_POWER, IRP_MN_SET_POWER) == STATUS_SUCCESS);
    /* The control, deleted with its file still open, is the host's until
     * that file's close, as is the anchor with the translator's file. */
    CHECK(!kern_named("\\Device\\RouteARetire"));
    hostFdo = control;
    {
        PFILE_OBJECT refused = kern_file();
        CHECK(kern_open(control, refused, UserMode) == STATUS_DELETE_PENDING);
        free(refused);
    }
    CHECK(kern_close(control, controlFile) == STATUS_SUCCESS);
    CHECK(!WkNdisHostOwns(control));
    /* Its record gone, an open the kernel admitted before the deletion is
     * still the host's: refused, never the vendor's kept entry. */
    retiredOpen(control);
    kern_device_release(control);
    hostFdo = anchor;
    CHECK(WkNdisHostOwns(anchor) && kern_close(anchor, anchorFile) == STATUS_SUCCESS);
    CHECK(!WkNdisHostOwns(anchor));
    retiredOpen(anchor);
    kern_device_release(anchor);
    hostFdo = fdo;
    CHECK(vendorIrps == before);
    /* The vendor's own device is the vendor's. */
    CHECK(kern_irp(own, IRP_MJ_CREATE, 0) == STATUS_SUCCESS && vendorIrps == before + 1);

    hostFdo = NULL;
    if (byUnload) {
        /* The filter detaches: the deletion is done and reported. A
         * request the kernel admitted before then is the host's. */
        reported = kern_deletes_reported();
        kern_device_hold(fdo);
        IoDetachDevice(fdo);
        CHECK(kern_deletes_reported() == reported + 1 && !WkNdisHostOwns(fdo));
        hostFdo = fdo;
        retiredOpen(fdo);
        hostFdo = NULL;
        kern_device_release(fdo);
    } else {
        /* The filter detaches; the report is held past reuses of the
         * address. From the backend's question on, the FDO is no longer
         * answered as the host's, and its token is taken once. */
        PDEVICE_OBJECT other;
        reported = kern_deletes_reported();
        kern_delete_report_hold(1);
        IoDetachDevice(fdo);
        CHECK(kern_deletes_reported() == reported && !WkNdisHostOwns(fdo));
        CHECK(!WkNdisDeviceDeleting(fdo));
        /* Another device of the vendor's at the address before the report:
         * the vendor's (its kept entry), and its deletion gives no token. */
        CHECK(NT_SUCCESS(IoCreateDevice(driverObject, 0, NULL, FILE_DEVICE_NETWORK, 0, FALSE, &other)));
        CHECK(other == fdo && !WkNdisHostOwns(other));
        before = vendorIrps;
        CHECK(kern_irp(other, IRP_MJ_CREATE, 0) == STATUS_SUCCESS && vendorIrps == before + 1);
        IoDeleteDevice(other);
        CHECK(kern_deletes_reported() == reported);
        reusedAt = fdo;                  /* the next round's FDO is made there */
    }
    /* Another driver's deletion is not reported to the host. */
    reported = kern_deletes_reported();
    IoDeleteDevice(filter);
    CHECK(kern_deletes_reported() == reported);
    free(controlFile);
    free(anchorFile);
}

/* A close, and an open, racing their control's deregistration on another
 * processor, run by one worker. A close is answered (the vendor's routine,
 * or the host's once the control retires) and the file's count comes back,
 * so the record goes. An open either succeeds with its count taken, the
 * record then kept until its close, which is the host's, or is refused: a
 * file is never opened on the control without its count. */
static PDEVICE_OBJECT raceControl;
static PFILE_OBJECT raceFile;
static NTSTATUS raceStatus;
static volatile int raceJob;             /* 1 close, 2 open, -1 stop; 0 when done */
static unsigned raceCreates;
static BOOLEAN raceViaControl;

/* The control's own create routine, apart from the driver object's. */
static NTSTATUS NTAPI raceCreate(PDEVICE_OBJECT device, PIRP irp)
{
    ++raceCreates;
    return vendorIrp(device, irp);
}

static void raceWorker(void *unused)
{
    (void)unused;
    for (;;) {
        int job = raceJob;
        if (job == -1) return;
        if (job == 1) raceStatus = kern_close(raceControl, raceFile);
        else if (job == 2) {
            unsigned before = raceCreates;
            raceStatus = kern_open(raceControl, raceFile, UserMode);
            raceViaControl = raceCreates != before;
        }
        if (job) raceJob = 0;
        kern_point();
    }
}

static void controlRace(void)
{
    PDRIVER_DISPATCH entries[IRP_MJ_MAXIMUM_FUNCTION + 1] = { NULL };
    WK6_DEVICE_ATTRIBUTES attrs = {0};
    UNICODE_STRING name;
    unsigned i, opened = 0, refused = 0;
    int worker;
    entries[IRP_MJ_CREATE] = raceCreate;
    entries[IRP_MJ_CLOSE] = vendorIrp;
    attrs.Header = header(0x85, 1, WKN6_THROUGH(WK6_DEVICE_ATTRIBUTES, ClassGuid));
    RtlInitUnicodeString(&name, L"\\Device\\RouteARace");
    attrs.DeviceName = &name;
    attrs.MajorFunctions = entries;
    raceJob = 0;
    worker = kern_spawn(raceWorker, NULL, "racer");
    CHECK(worker >= 0);
    for (i = 0; i < 48; ++i) {
        PVOID handle;
        int open = i & 1;
        CHECK(NdisRegisterDeviceEx(driverHandle, &attrs, &raceControl, &handle) == WKN6_STATUS_SUCCESS);
        raceFile = kern_file();
        if (!open) CHECK(kern_open(raceControl, raceFile, UserMode) == STATUS_SUCCESS);
        kern_device_hold(raceControl);
        raceJob = open ? 2 : 1;
        while (kern_random(4)) kern_point();
        NdisDeregisterDeviceEx(handle);
        while (raceJob) kern_point();
        if (!open) {
            CHECK(raceStatus == STATUS_SUCCESS && !WkNdisHostOwns(raceControl));
        } else if (raceStatus == STATUS_SUCCESS && !raceViaControl) {
            kern_fail("an open sent once the control's record was gone reached a vendor's entry");
        } else if (raceStatus == STATUS_SUCCESS) {
            ++opened;
            /* The open was counted: the control is the host's until the
             * file closes, and the close is the host's. */
            CHECK(WkNdisHostOwns(raceControl));
            hostFdo = raceControl;
            CHECK(kern_close(raceControl, raceFile) == STATUS_SUCCESS && !WkNdisHostOwns(raceControl));
            hostFdo = NULL;
        } else {
            ++refused;
            /* Refused by the host (STATUS_DELETE_PENDING), its record
             * there or gone (its extension stamped). */
            CHECK(raceStatus == STATUS_DELETE_PENDING && !WkNdisHostOwns(raceControl));
        }
        kern_device_release(raceControl);
        free(raceFile);
    }
    raceJob = -1;
    while (!kern_done(worker)) kern_point();
    CHECK(opened + refused == 24);
}

/* An open of a control whose deregistration comes at each point where the
 * open's dispatch takes a lock in turn, between the control's lookup and its
 * open's count among them: the open is counted and the control kept the
 * host's for its close, or it is refused. One sent through the layer once
 * the control's record is gone (the window record 0030, section 3.4f leaves)
 * does not reach the control's routine. */
static PVOID stepHandle;
static unsigned stepAt, stepSeen;
static int stepDone, stepBusy;

static void stepHook(void)
{
    if (stepBusy || stepDone || ++stepSeen != stepAt) return;
    stepBusy = 1;
    NdisDeregisterDeviceEx(stepHandle);
    stepDone = 1;
    stepBusy = 0;
}

static void openAtEachLock(void)
{
    PDRIVER_DISPATCH entries[IRP_MJ_MAXIMUM_FUNCTION + 1] = { NULL };
    WK6_DEVICE_ATTRIBUTES attrs = {0};
    UNICODE_STRING name;
    unsigned counted = 0, refused = 0;
    entries[IRP_MJ_CREATE] = raceCreate;
    entries[IRP_MJ_CLOSE] = vendorIrp;
    attrs.Header = header(0x85, 1, WKN6_THROUGH(WK6_DEVICE_ATTRIBUTES, ClassGuid));
    RtlInitUnicodeString(&name, L"\\Device\\RouteAStep");
    attrs.DeviceName = &name;
    attrs.MajorFunctions = entries;
    for (stepAt = 1; stepAt < 64; ++stepAt) {
        PDEVICE_OBJECT control;
        PFILE_OBJECT file = kern_file();
        unsigned before = raceCreates;
        NTSTATUS s;
        CHECK(NdisRegisterDeviceEx(driverHandle, &attrs, &control, &stepHandle) == WKN6_STATUS_SUCCESS);
        kern_device_hold(control);
        stepSeen = 0;
        stepDone = 0;
        kern_lock_hook(stepHook);
        s = kern_open(control, file, UserMode);
        kern_lock_hook(NULL);
        if (!stepDone) {
            /* Past the open's last lock: done. */
            CHECK(s == STATUS_SUCCESS && raceCreates == before + 1);
            CHECK(kern_close(control, file) == STATUS_SUCCESS);
            NdisDeregisterDeviceEx(stepHandle);
            kern_device_release(control);
            free(file);
            break;
        }
        if (s == STATUS_SUCCESS && raceCreates == before + 1) {
            ++counted;
            CHECK(WkNdisHostOwns(control));
            hostFdo = control;
            CHECK(kern_close(control, file) == STATUS_SUCCESS && !WkNdisHostOwns(control));
            hostFdo = NULL;
        } else {
            CHECK(raceCreates == before && !WkNdisHostOwns(control) && s == STATUS_DELETE_PENDING);
            ++refused;
        }
        kern_device_release(control);
        free(file);
    }
    CHECK(stepAt < 64 && counted && refused);
}

/* A control deregistered while its registration stays: an open the kernel
 * admitted before its deletion and dispatched after the backend's token,
 * before the report and after it, is refused by the host and never reaches
 * the driver object's own create routine (record 0030, section 3.4f). */
static void openAcrossToken(void)
{
    PDRIVER_DISPATCH entries[IRP_MJ_MAXIMUM_FUNCTION + 1] = { NULL };
    WK6_DEVICE_ATTRIBUTES attrs = {0};
    UNICODE_STRING name;
    PDEVICE_OBJECT control;
    PVOID handle;
    unsigned reported, creates = raceCreates;
    entries[IRP_MJ_CREATE] = raceCreate;
    entries[IRP_MJ_CLOSE] = vendorIrp;
    attrs.Header = header(0x85, 1, WKN6_THROUGH(WK6_DEVICE_ATTRIBUTES, ClassGuid));
    RtlInitUnicodeString(&name, L"\\Device\\RouteAToken");
    attrs.DeviceName = &name;
    attrs.MajorFunctions = entries;
    CHECK(NdisRegisterDeviceEx(driverHandle, &attrs, &control, &handle) == WKN6_STATUS_SUCCESS);
    kern_device_hold(control);
    reported = kern_deletes_reported();
    kern_delete_report_hold(1);
    NdisDeregisterDeviceEx(handle);
    kern_delete_report_hold(0);
    CHECK(kern_deletes_reported() == reported && !WkNdisHostOwns(control));
    retiredOpen(control);
    kern_delete_report_release();
    CHECK(kern_deletes_reported() == reported + 1 && !WkNdisHostOwns(control));
    retiredOpen(control);
    CHECK(raceCreates == creates);
    kern_device_release(control);
}

static void runRetire(void *unused)
{
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS chars = characteristics();
    WKN6_STATUS (WK6_API *registerDriver)(PDRIVER_OBJECT, PUNICODE_STRING, PVOID,
        const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *, PVOID *);
    PDEVICE_OBJECT own;
    unsigned before;
    (void)unused;
    kern_host_key("\\Registry\\Machine\\RouteATest");
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\RouteATest");
    CHECK(Wk6BindLowerNames(hostLookup));
    Wk5_WkNdisSetBootLevels(WKN6_LEVEL_620, 0);
    CHECK(NT_SUCCESS(Wk5_DllInitialize(&path)));
    registerDriver = (WKN6_STATUS (WK6_API *)(PDRIVER_OBJECT, PUNICODE_STRING, PVOID,
        const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *, PVOID *))Wk6Lookup("NdisMRegisterMiniportDriver");
    CHECK(registerDriver != NULL);
    /* The supplicant's door goes on the driver object of the first route A
     * wrapper that gets an adapter, and that object is not registered again
     * (record 0122, section 3.1, item 5; the door variants hold it). Another
     * wrapper takes the door first and is withdrawn, so that the object
     * registered again below is one without the door. */
    {
        PDRIVER_OBJECT holder = kern_make_driver();
        PDEVICE_OBJECT holderPdo = kern_make_pdo(), door;
        PVOID holderHandle;
        CHECK(registerDriver(holder, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
        holderHandle = driverHandle;
        Wk6HostedEntryResult(holder, STATUS_SUCCESS);
        CHECK(NT_SUCCESS(holder->DriverExtension->AddDevice(holder, holderPdo)));
        door = kern_named("\\Device\\WkNdisWpa");
        CHECK(door && door->DriverObject == holder && WkNdisDoorOn(holder));
        CHECK(NT_SUCCESS(kern_pnp(holderPdo->AttachedDevice, IRP_MN_REMOVE_DEVICE)));
        NdisMDeregisterMiniportDriver(holderHandle);
        CHECK(kern_named("\\Device\\WkNdisWpa") == door && !kern_named("\\Device\\WkNdis"));
    }
    driverObject = kern_make_driver();
    driverObject->MajorFunction[IRP_MJ_CREATE] = vendorIrp;
    driverObject->MajorFunction[IRP_MJ_CLOSE] = vendorIrp;
    CHECK(registerDriver(driverObject, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
    Wk6HostedEntryResult(driverObject, STATUS_SUCCESS);
    CHECK(NT_SUCCESS(IoCreateDevice(driverObject, 0, NULL, FILE_DEVICE_NETWORK, 0, FALSE, &own)));
    controlRace();
    openAtEachLock();
    openAcrossToken();
    retireFailedAdd(0);
    retireFailedAdd(1);
    retireRound(own, 0);
    CHECK(driverObject->MajorFunction[IRP_MJ_CREATE] != vendorIrp && !WkNdisDoorOn(driverObject));
    /* Registered again on the same object: the vendor's device is still
     * served by the vendor's entry, not by the layer's dispatch again. A
     * request for it while the host's entries are on the object, before the
     * layer binds, is refused, never taken for an adapter's. */
    probeLayer = driverObject->MajorFunction[IRP_MJ_CREATE];
    probeDevice = own;
    CHECK(registerDriver(driverObject, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
    CHECK(probeIrps == 1 && probeStatus == STATUS_INVALID_DEVICE_REQUEST);
    before = vendorIrps;
    CHECK(kern_irp(own, IRP_MJ_CREATE, 0) == STATUS_SUCCESS && vendorIrps == before + 1);
    retireRound(own, 1);
    CHECK(unloads == 1);
    /* Registered again, then deregistered by the vendor inside a DriverEntry
     * that fails, after it wrote a slot: the slot is taken as its entry and
     * the layer's dispatch put back over it. */
    {
        PDRIVER_DISPATCH layer = driverObject->MajorFunction[IRP_MJ_CREATE];
        CHECK(layer != vendorIrp);
        CHECK(registerDriver(driverObject, &path, &driverHandle, &chars, &driverHandle) == WKN6_STATUS_SUCCESS);
        driverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] = vendorIrp;
        NdisMDeregisterMiniportDriver(driverHandle);
        CHECK(driverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] == layer);
        Wk6HostedEntryResult(driverObject, STATUS_UNSUCCESSFUL);
        CHECK(driverObject->MajorFunction[IRP_MJ_DEVICE_CONTROL] == layer);
        before = vendorIrps;
        CHECK(kern_irp(own, IRP_MJ_DEVICE_CONTROL, 0) == STATUS_SUCCESS && vendorIrps == before + 1);
    }
    IoDeleteDevice(own);
}

static int runVariant(const char *program, const char *seed, const char *version)
{
#ifdef _WIN32
    return _spawnlp(_P_WAIT, program, program, seed, version, (char *)NULL) == 0;
#else
    int status;
    pid_t child = fork();
    if (child == 0) {
        execlp(program, program, seed, version, (char *)NULL);
        perror(program);
        _exit(1);
    }
    return child > 0 && waitpid(child, &status, 0) == child &&
        WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}

int main(int argc, char **argv)
{
    const char *seed = argc > 1 ? argv[1] : "85";
    if (argc < 3) {
        int passed620 = runVariant(argv[0], seed, "20");
        int passed689 = runVariant(argv[0], seed, "89");
        int passedLegacy = runVariant(argv[0], seed, "legacy");
        int passedDoor = runVariant(argv[0], seed, "door") && runVariant(argv[0], seed, "doorexplicit");
        int passedDoorLink = runVariant(argv[0], seed, "doorlink");
        int passedRetire = runVariant(argv[0], seed, "retire");
        int passedRundown = runVariant(argv[0], seed, "rundown");
        return !(passed620 && passed689 && passedLegacy && passedDoor && passedDoorLink &&
            passedRetire && passedRundown);
    }
    if (!strcmp(argv[2], "retire")) {
        minor = 20;
        kern_start((unsigned)strtoul(seed, NULL, 10), 27, 2);
        kern_spawn(runRetire, NULL, "route-a-retire");
        kern_run();
        printf("wkn6routea_test: route A withdrawn under a filter: %u checks passed\n", checks);
        return 0;
    }
    if (!strcmp(argv[2], "doorlink")) {
        minor = 20;
        doorVariant = 1;
        kern_start((unsigned)strtoul(seed, NULL, 10), 27, 2);
        kern_spawn(runDoorLink, NULL, "route-a-door-link");
        kern_run();
        printf("wkn6routea_test: the door's link refused on route A: %u checks passed\n", checks);
        return 0;
    }
    if (!strcmp(argv[2], "door") || !strcmp(argv[2], "doorexplicit")) {
        minor = 20;
        doorVariant = 1;
        explicitWithdraw = !strcmp(argv[2], "doorexplicit");
        kern_start((unsigned)strtoul(seed, NULL, 10), 27, 2);
        kern_spawn(runDoor, NULL, "route-a-door");
        kern_run();
        printf("wkn6routea_test: the door on route A: %u checks passed\n", checks);
        return 0;
    }
    legacyProvider = !strcmp(argv[2], "legacy");
    failedInitializeVariant = !strcmp(argv[2], "rundown");
    minor = legacyProvider ? 89 : failedInitializeVariant ? 20 : (unsigned)strtoul(argv[2], NULL, 10);
    if (minor != 20 && minor != 89) return 1;
    if (legacyProvider) prepareLegacyHost();
    kern_start((unsigned)strtoul(seed, NULL, 10), 27, 2);
    kern_spawn(run, NULL, "route-a");
    kern_run();
    if (legacyProvider) {
#ifdef _WIN32
        free(legacyHost);
#else
        CHECK(!munmap(hostPages, 2 * hostPageSize));
#endif
    }
    printf("wkn6routea_test: NDIS 6.%u%s: %u checks passed\n", minor,
        legacyProvider ? " (legacy provider)" : failedInitializeVariant ? " (failed initialize)" : "", checks);
    return 0;
}
