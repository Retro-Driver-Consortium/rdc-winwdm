/* Host tests of the native WDM loader stubs over fake systems (design
 * record 0050, step 6, for the AVStream bindings). The Windows 2000 stub (design
 * record 0039, section 8; design record 0042, sections 4.1 and 4.5): the Safe
 * Mode rule, the option read, the supplement's private interfaces in order and
 * a failed initialization ending DriverEntry with nothing mapped, the resolver
 * order, a refused bind naming the import, the target's DriverEntry failure
 * freeing the mapping, the unload wrap, two driver objects' state apart and a
 * reload mapping afresh. The 98-family build adds the VXDLDR bridge API,
 * confirmed absence versus indeterminate detection, and detector lifetimes.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <assert.h>
#ifdef WKW120_9X
#include <sys/mman.h>
#include <unistd.h>
#endif
#include "../w120/wkw120stub.c"
#ifndef WKW120_9X
#include "../w120/wkstubreg.c"
#endif

static int checks, failures;
#define CHECK(c) do { ++checks; if (!(c)) { ++failures; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#if defined(WK_AVS_QEMU_WPP) || defined(WKW120_KMDF)
static DEVICE_OBJECT wmiDevice;
static int wmiCalls;

#ifdef WKW120_KMDF
NTSTATUS NTAPI IoWMIRegistrationControl(PDEVICE_OBJECT device, ULONG action)
{
    CHECK(device == &wmiDevice && action == 2);
    ++wmiCalls;
    return STATUS_UNSUCCESSFUL;
}
#else
static NTSTATUS __stdcall fakeWmiRegister(PDEVICE_OBJECT device, ULONG action)
{
    CHECK(device == &wmiDevice && action == 1);
    ++wmiCalls;
    return STATUS_UNSUCCESSFUL;
}
#endif
#endif

/* ------------------------------------------------------------------ */
/* The fake systems                                                    */
/* ------------------------------------------------------------------ */

static int allocations;
static PUCHAR imageBuffer;
/* An allocation of exactly this many bytes fails (0: none fails). */
static size_t failAllocationOf;

PVOID ExAllocatePoolWithTag(ULONG type, size_t n, ULONG tag)
{
    PVOID p;
    (void)type; (void)tag;
    if (failAllocationOf && n == failAllocationOf) return NULL;
    p = calloc(1, n);
    if (p) ++allocations;
    return p;
}
VOID ExFreePool(PVOID p)
{
    if (p == imageBuffer) imageBuffer = NULL;
    --allocations;
    free(p);
}

/* The registry's WdmApproximate (design record 0042, section 4.1), read by
 * ZwOpenKey and ZwQueryValueKey: its type, data length and first four bytes,
 * and whether the key and the value are present. */
static ULONG optType = REG_DWORD;
static ULONG optDataLength = 4;
static UCHAR optData[4] = { 1, 0, 0, 0 };
static int optPresent = 1;
static int optKeyPresent = 1;
static int fallbackPresent, fallbackOpens;
static int systemOptionKey, softwareOptionKey;

#ifndef WKW120_9X
/* Use the real import-directory reader with the real resolver chain. Keep
 * the public binder names free for the lifecycle tests' fake binder. */
#define WkPbBind gateBind
#define WkPbBindPrepared gateBindPrepared
#define WkPbImageSize gateImageSize
#include "../kernel/pebind.c"
#undef WkPbImageSize
#undef WkPbBind
#undef WkPbBindPrepared

/* Match the data export of the Windows 2000 kernel. */
ULONG InitSafeBootMode;
unsigned long HalDispatchTable[] = { 2 };
unsigned char KdDebuggerEnabled;
signed char KeNumberProcessors = 2;
void *MmHighestUserAddress = (void *)0x7ffeffffUL;
void *MmSystemRangeStart = (void *)0x80000000UL;
unsigned long MmUserProbeAddress = 0x7fff0000UL;
unsigned char NlsMbOemCodePageTag;

#include "../w120/wkw120stubdata.c"

/* The supplement's private exports, recording the order they are called. */
static PVOID setLookupArg;
static ULONG setOptionsArg;
static int setLookupSeq, setOptionsSeq, initSeq, seq;
static NTSTATUS initStatus = STATUS_SUCCESS;
static int supplementFrozen;            /* the supplement's setting: 0 not yet, 1 off, 2 on */
NTSTATUS WkW120Initialize(void)
{
    initSeq = ++seq;
    if (!supplementFrozen && initStatus == STATUS_SUCCESS) supplementFrozen = setOptionsArg ? 2 : 1;
    return initStatus;
}
VOID WkW120SetSystemLookup(PVOID routine) { setLookupArg = routine; setLookupSeq = ++seq; }
VOID WkW120SetOptions(ULONG options) { setOptionsArg = options; setOptionsSeq = ++seq; }

/* The supplement's lookup as the stub reaches it through its override
 * table: an option name answered only with the option in force in the
 * supplement, which froze the setting at its first initialization. */
static PVOID supplementLookup(PUNICODE_STRING u)
{
    static const WCHAR cm[] = L"CmRegisterCallback";
    static const WCHAR version[] = L"RtlGetVersion";
    static const WCHAR verify[] = L"RtlVerifyVersionInfo";
    static const WCHAR process[] = L"PsGetCurrentProcess";
    static const WCHAR thread[] = L"PsGetCurrentThread";
    static const WCHAR volume[] = L"IoVolumeDeviceToDosName";
#ifdef WKW120_W600
    static const WCHAR removeIrp[] = L"IoCsqRemoveIrp";
    static const WCHAR pushSList[] = L"InterlockedPushEntrySList";
    static const WCHAR setTimer[] = L"KeSetTimerEx";
#endif
    size_t n = u->Length / sizeof(WCHAR);
    if (n == (sizeof(cm) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, cm, n))
        return supplementFrozen == 2 ? (PVOID)0x9101 : NULL;
    if (n == (sizeof(version) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, version, n))
        return supplementFrozen == 2 ? (PVOID)0x9102 : NULL;
    if (n == (sizeof(verify) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, verify, n))
        return supplementFrozen == 2 ? (PVOID)0x9103 : NULL;
    if (n == (sizeof(process) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, process, n))
        return (PVOID)0x9104;
    if (n == (sizeof(thread) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, thread, n))
        return (PVOID)0x9105;
    if (n == (sizeof(volume) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, volume, n))
        return (PVOID)0x9106;
#ifdef WKW120_W600
    if (n == sizeof(removeIrp) / sizeof(WCHAR) - 1 && !wcsncmp(u->Buffer, removeIrp, n))
        return (PVOID)0x9107;
    if (n == sizeof(pushSList) / sizeof(WCHAR) - 1 && !wcsncmp(u->Buffer, pushSList, n))
        return (PVOID)0x9108;
    if (n == sizeof(setTimer) / sizeof(WCHAR) - 1 && !wcsncmp(u->Buffer, setTimer, n))
        return (PVOID)0x9109;
#endif
    return NULL;
}

#ifdef WKW120_W600
static int backendReady, backendStarts, backendStops;
static int nativeApcQuery, nativeWorkSize;

VOID Wk600NtSetLookup(PVOID (NTAPI *lookup)(const char *name))
{
    if (!lookup) { ++backendStops; return; }
    ++backendStarts;
    CHECK(lookup("IoCsqRemoveIrp") == (PVOID)0x9107);
    CHECK(lookup("InterlockedPushEntrySList") == (PVOID)0x9108);
    CHECK(lookup("KeSetTimerEx") == (PVOID)0x9109);
}

BOOLEAN Wk600NtReady(VOID) { return (BOOLEAN)backendReady; }

PVOID Wk600LookupWorkItemOverride(const char *name)
{
    if (!nativeWorkSize && (!strcmp(name, "IoAllocateWorkItem") ||
        !strcmp(name, "IoQueueWorkItem") || !strcmp(name, "IoFreeWorkItem")))
        return (PVOID)0x6001;
    return NULL;
}

PVOID Wk600NtLookupSupplement(const char *name)
{
    return !strcmp(name, "IoConnectInterruptEx") ? (PVOID)0x6001 : NULL;
}

static PVOID badPointerValue = (PVOID)(ULONG_PTR)0x7fff0000;
const WK_RTL_EXPORT Wk600Exports[] = {
    { "MmBadPointer", &badPointerValue },
    { "IoConnectInterruptEx", (PVOID)0x6002 },
    { "EtwRegister", (PVOID)0x6003 },
    { "IoQueueWorkItemEx", (PVOID)0x6003 },
    { "IoSizeofWorkItem", (PVOID)0x600e },
    { "IoInitializeWorkItem", (PVOID)0x600f },
    { "IoUninitializeWorkItem", (PVOID)0x6010 },
    { "IoTryQueueWorkItem", (PVOID)0x6011 },
    { "KeAreApcsDisabled", (PVOID)0x6009 },
    { "KeAreAllApcsDisabled", (PVOID)0x600a },
    { "KeEnterGuardedRegion", (PVOID)0x600b },
    { "KeLeaveGuardedRegion", (PVOID)0x600c },
    { "KeFlushQueuedDpcs", (PVOID)0x600d },
    { "RtlIsNtDdiVersionAvailable", (PVOID)0x6004 },
    { "RtlIsServicePackVersionInstalled", (PVOID)0x6005 },
    { NULL, NULL }
};
const WK_RTL_EXPORT Wk600VersionExports[] = {
    { "RtlGetVersion", (PVOID)0x6006 },
    { "RtlVerifyVersionInfo", (PVOID)0x6007 },
    { "PsGetVersion", (PVOID)0x6008 },
    { NULL, NULL }
};

LONG InterlockedCompareExchange(PLONG dest, LONG value, LONG compare)
{
    return __sync_val_compare_and_swap(dest, compare, value);
}

LONG InterlockedExchange(PLONG dest, LONG value)
{
    return __sync_lock_test_and_set(dest, value);
}

NTSTATUS KeDelayExecutionThread(int mode, BOOLEAN alertable, PLARGE_INTEGER delay)
{
    (void)mode; (void)alertable; (void)delay;
    return STATUS_SUCCESS;
}

/* The portable work items' lock and image holds (kernel/wdm600.c). */
static long objectRefs;     /* the driver references the holds take (below) */
static int workLocked, idleLock;     /* idleLock: a queue with no adoption left */
static PVOID (*holdHook)(PVOID);
static PVOID (*releaseHook)(PVOID);
static VOID (NTAPI *entryHook)(PVOID);

ULONG Wk600WorkLock(VOID)
{
    CHECK(!workLocked && (Wk120BackendUsers || idleLock));
    workLocked = 1;
    return 7;
}

VOID Wk600WorkUnlock(ULONG token)
{
    CHECK(workLocked && token == 7);
    workLocked = 0;
}

/* The worker entry the stub takes from the NT backend (w120/wk600nt.c). */
static VOID NTAPI backendWorkEntry(PVOID parameter) { (void)parameter; }
PWORKER_THREAD_ROUTINE Wk600NtWorkEntry(VOID) { return backendWorkEntry; }

VOID Wk600SetImageHolds(PVOID (*hold)(PVOID), PVOID (*release)(PVOID), PWORKER_THREAD_ROUTINE entry)
{
    holdHook = hold;
    releaseHook = release;
    entryHook = entry;
}

/* A portable item queued with a routine at the given address. */
static PVOID queueAt(PVOID routine)
{
    ULONG token;
    PVOID hold;

    if (!holdHook) return NULL;
    token = Wk600WorkLock();
    hold = holdHook(routine);
    Wk600WorkUnlock(token);
    return hold;
}

/* The routine has run: the worker drops the hold with no lock held. The
 * release keeps the driver reference the hold took and answers the driver
 * object; the backend's entry drops it after the stub's last instruction,
 * as here once the release has returned. */
static void runQueued(PVOID hold, PVOID driver)
{
    long refs = objectRefs;
    PVOID last;

    CHECK(!workLocked && entryHook == backendWorkEntry);
    if (!hold || !releaseHook) return;
    last = releaseHook(hold);
    CHECK(last == driver && objectRefs == refs);
    ObDereferenceObject(last);
}

static int entryQueues;
static PVOID entryHold;
#endif

/* The generated tables, cut to the names the checks name. */
const WKPB_ENTRY Wk120Overrides[] = {
    { "IoIsWdmVersionAvailable", (PVOID)0x8001 },
    { "IoStartPacket", (PVOID)0x8002 },
    { "MmGetSystemRoutineAddress", (PVOID)supplementLookup },
    { 0, 0 }
};
const unsigned long Wk120OverrideCount = 3;
const WKPB_ENTRY Wk120Supplement[] = {
    { "ExVerifySuite", (PVOID)0x9001 },
    { "RtlHashUnicodeString", (PVOID)0x9002 },
    { 0, 0 }
};
const unsigned long Wk120SupplementCount = 2;
const WKPB_ENTRY Wk120Option[] = {
    { "CmRegisterCallback", (PVOID)0x9101 },
    { "MmAdvanceMdl", (PVOID)0x9110 },
    { "KeAreApcsDisabled", (PVOID)0x9111 },
    { 0, 0 }
};
const unsigned long Wk120OptionCount = 3;

static void step3SingleImport(const char *name, unsigned opted, unsigned long address)
{
    WKPB_RESOLVER r[WK120_RESOLVERS];
    WKPB_RESULT result = {0};
    unsigned char image[512] = {0};
    HEADERS headers = {0};
    unsigned count = Wk120Resolvers(r, opted);
    headers.ImageSize = sizeof(image);
    headers.Dirs = 2;
    wr32(image + 96 + 8, 0x100);
    wr32(image + 96 + 12, 40);
    wr32(image + 0x100, 0x140);
    wr32(image + 0x10c, 0x160);
    wr32(image + 0x110, 0x150);
    wr32(image + 0x140, 0x180);
    strcpy((char *)image + 0x160, "ntoskrnl.exe");
    strcpy((char *)image + 0x182, name);
    if (address) {
        CHECK(bindImports(image, &headers, r, count, &result) == WKPB_OK);
        CHECK(rd32(image + 0x150) == address);
    } else {
        CHECK(bindImports(image, &headers, r, count, &result) == WKPB_UNRESOLVED);
        CHECK(!strcmp(result.Module, "ntoskrnl.exe") && !strcmp(result.Name, name));
        CHECK(rd32(image + 0x150) == 0);
    }
}

static void step3StaticGate(void)
{
    unsigned opted;
    for (opted = 0; opted <= 1; ++opted) {
        step3SingleImport("MmAdvanceMdl", opted, opted ? 0x9110 : 0);
        step3SingleImport("RtlHashUnicodeString", opted, 0x9002);
        step3SingleImport("DbgPrint", opted, 0x1300);
        step3SingleImport("KeRegisterBugCheckReasonCallback", opted, 0);
        step3SingleImport("KeDeregisterBugCheckReasonCallback", opted, 0);
        step3SingleImport("CmRegisterCallback", opted, opted ? 0x9101 : 0);
    }
}

#ifdef WKW120_AVS
const WKPB_ENTRY Wk120SystemKs[] = {
    { "KsInitializeDriver", (PVOID)0x1101 },
    { "KsGenerateEvent", (PVOID)0x1102 },
    { "KsCreatePin", (PVOID)0x1104 },
};
const unsigned long Wk120SystemKsCount = sizeof(Wk120SystemKs) / sizeof(Wk120SystemKs[0]);
#endif
#endif /* !WKW120_9X */

#ifdef WKW120_AVS
#ifdef WKW120_9X
static unsigned privateFamilyCalls;
#endif
#include "avstream_rebind_names.h"

static PVOID rebindAddress(const char *name)
{
    unsigned i;
    for (i = 0; i < AVS_REBIND_COUNT; ++i)
        if (!strcmp(name, avsRebindNames[i])) return (PVOID)(ULONG_PTR)(0x2300 + i);
    return NULL;
}

PVOID WkW120AvsAddress(const char *name)
{
#ifdef WKW120_9X
    if (WkXpFamilyName(name)) {
        ++privateFamilyCalls;
        return (PVOID)0x3301;
    }
#endif
    if (!strcmp(name, "KsInitializeDriver")) return (PVOID)0x2201;
    if (!strcmp(name, "KsGenerateEvent")) return (PVOID)0x2202;
    if (!strcmp(name, "KsGetParent")) return (PVOID)0x2203;
    if (!strcmp(name, "WkAvsFixtureStartOps")) return (PVOID)0x2205;
    return rebindAddress(name);
}
#endif

#ifndef WKW120_9X
/* The system's lookup as 2000 has it: a name it lacks that sorts before
 * hal.dll's first name, ExAcquireFastMutex, faults in its search. */
static int systemLookups, systemFaults, missingSlotArbiter;
static const WCHAR *const xpMemoryNames[] = {
    L"MmAllocateContiguousMemory", L"MmAllocateNonCachedMemory",
    L"MmFreeContiguousMemory", L"MmFreeNonCachedMemory",
    L"MmGetPhysicalAddress", L"MmIsAddressValid",
    L"MmIsNonPagedSystemAddressValid", L"MmLockPagableSectionByHandle",
    L"MmMapUserAddressesToPage", L"MmMapVideoDisplay",
    L"MmMapViewInSessionSpace", L"MmMapViewInSystemSpace",
    L"MmSecureVirtualMemory", L"MmUnmapVideoDisplay",
    L"MmUnmapViewInSessionSpace", L"MmUnmapViewInSystemSpace",
    L"MmUnsecureVirtualMemory"
};
#define XP_MEMORY_NAMES (sizeof(xpMemoryNames) / sizeof(xpMemoryNames[0]))
static UCHAR xpMemoryAddresses[XP_MEMORY_NAMES];
static int missingMemoryMapping;

PVOID MmGetSystemRoutineAddress(PUNICODE_STRING u)
{
    static const WCHAR ioCreateDevice[] = L"IoCreateDevice";
    static const WCHAR dbgPrint[] = L"DbgPrint";
    static const WCHAR cacheAllocate[] = L"MmAllocateContiguousMemorySpecifyCache";
    static const WCHAR cacheFree[] = L"MmFreeContiguousMemorySpecifyCache";
    static const WCHAR busWrite[] = L"HalSetBusData";
    static const WCHAR slotArbiter[] = L"HalAssignSlotResources";
    static const WCHAR first[] = L"ExAcquireFastMutex";
#ifdef WKW120_W600
    static const WCHAR apcQuery[] = L"KeAreApcsDisabled";
#endif
    size_t n = u->Length / sizeof(WCHAR), i;
    ++systemLookups;
#ifdef WKW120_W600
    if ((n == 18 && !wcsncmp(u->Buffer, L"IoAllocateWorkItem", n)) ||
        (n == 15 && !wcsncmp(u->Buffer, L"IoQueueWorkItem", n)) ||
        (n == 14 && !wcsncmp(u->Buffer, L"IoFreeWorkItem", n)))
        return (PVOID)0x1302;
    if (nativeWorkSize && ((n == 16 && !wcsncmp(u->Buffer, L"IoSizeofWorkItem", n)) ||
        (n == 20 && !wcsncmp(u->Buffer, L"IoInitializeWorkItem", n)) ||
        (n == 22 && !wcsncmp(u->Buffer, L"IoUninitializeWorkItem", n)) ||
        (n == 17 && !wcsncmp(u->Buffer, L"IoQueueWorkItemEx", n))))
        return (PVOID)0x1302;
    if (nativeApcQuery && n == sizeof(apcQuery) / sizeof(WCHAR) - 1 && !wcsncmp(u->Buffer, apcQuery, n))
        return (PVOID)0x1301;
#endif
    if (n == (sizeof(ioCreateDevice) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, ioCreateDevice, n))
        return (PVOID)0x1234;
    if (n == (sizeof(dbgPrint) / sizeof(WCHAR) - 1) && !wcsncmp(u->Buffer, dbgPrint, n))
        return (PVOID)0x1300;
    if (n == sizeof(cacheAllocate) / sizeof(WCHAR) - 1 && !wcsncmp(u->Buffer, cacheAllocate, n))
        return (PVOID)0x1400;
    if (n == sizeof(cacheFree) / sizeof(WCHAR) - 1 && !wcsncmp(u->Buffer, cacheFree, n))
        return (PVOID)0x1500;
    if (n == sizeof(busWrite) / sizeof(WCHAR) - 1 && !wcsncmp(u->Buffer, busWrite, n))
        return (PVOID)0x1600;
    if (n == sizeof(slotArbiter) / sizeof(WCHAR) - 1 && !wcsncmp(u->Buffer, slotArbiter, n))
        return missingSlotArbiter ? NULL : (PVOID)0x1700;
    for (i = 0; i < XP_MEMORY_NAMES; ++i) {
        const WCHAR *name = xpMemoryNames[i];
        if (n == wcslen(name) && !wcsncmp(u->Buffer, name, n))
            return missingMemoryMapping && !wcscmp(name, L"MmMapViewInSessionSpace") ?
                NULL : &xpMemoryAddresses[i];
    }
#if defined(WKW120_KMDF) || defined(WK_AVS_QEMU_WPP)
    if (n == 24 && !wcsncmp(u->Buffer, L"IoWMIRegistrationControl", n)) {
#ifdef WKW120_KMDF
        return (PVOID)IoWMIRegistrationControl;
#else
        return (PVOID)fakeWmiRegister;
#endif
    }
#endif
    for (i = 0; i < n && first[i] && u->Buffer[i] == first[i]; ++i)
        ;
    if (i < n ? first[i] && u->Buffer[i] < first[i] : first[i] != 0) {
        ++systemFaults;
        return (PVOID)0xDEAD;
    }
    return NULL;
}
#endif

#ifdef WKW120_9X
/* indeterminateKs: 1, KS.SYS answers indeterminate for KsGetParent and the
 * rebind names; 2, for KsGetParent alone, the rebind names absent. */
static int activeLeases, absentKs, indeterminateKs, unloadLeases, privateBinds;
static int bindScoped;
static PVOID boundDelay, boundSpin;
static unsigned nativeFamilyCalls;
static const char *bindFamilyNames[8];
static PVOID boundFamily[8];
static int addTraces, startTraces, surpriseTraces, removeTraces, removeCallbacks, removeReturns;
static const char *windowsDirectory;
static int noDirectoryMember, noReadMember, noEditionMember, directoryCalls;
static unsigned oldBridgeLogs;
static const WK_AVS_9X_API_V1 *oldApi;
static unsigned apiRequests, apiVersions[4], pathSkips, conversions, conversionTraces;
/* The 98 first edition's image read through the VxD (bridge version 3). */
static const WK_AVS_9X_API_V2 *v2Api;
static int firstEdition, firstEditionCalls;
static unsigned readCalls, readLogs, undeterminedLogs, readTraces, ansiConversions;
static long readAnswer[2];
static unsigned long readSize, readSecondSize, readTraceCode;
static const char *expectedReadName;
static unsigned char fileBytes[0x200]; /* defined with the file fakes below */
static NTSTATUS ansiStatus;
static int ansiExactFit;
static NTSTATUS conversionStatus;
static const WCHAR *imageNameOverride;
/* The image open and read failure lines go to the qualification trace in a
 * WK_AVS_QEMU_TRACE build (traceImageOpenFailure), which the host trace test
 * compiles out; every other build writes them through the bridge's log. */
#ifdef WK_AVS_QEMU_TRACE
#define FAILURE_LINES(n) 0
#else
#define FAILURE_LINES(n) (n)
#endif
static const WCHAR *expectedOpens[3];
static NTSTATUS openStatus[3];
static unsigned openAttempts, fileCloses, registryCloses, openTraces;

static const char *WK_CDECL directory9x(void)
{
    ++directoryCalls;
    return windowsDirectory;
}

NTSTATUS NTAPI RtlAnsiStringToUnicodeString(PUNICODE_STRING out, const ANSI_STRING *in,
                                           BOOLEAN allocate)
{
    unsigned i;
    ++conversions;
    CHECK(!allocate && out->MaximumLength == 225 * sizeof(WCHAR));
    CHECK(in->MaximumLength == in->Length + 1 && in->Length == strlen(in->Buffer));
    if (!NT_SUCCESS(conversionStatus)) return conversionStatus;
    if ((in->Length + 1U) * sizeof(WCHAR) > out->MaximumLength) return STATUS_BUFFER_OVERFLOW;
    for (i = 0; i < in->Length; ++i) {
        UCHAR byte = (UCHAR)in->Buffer[i];
        out->Buffer[i] = byte == 0x80 ? 0x20ac : byte;
    }
    out->Buffer[i] = 0;
    out->Length = (USHORT)(i * sizeof(WCHAR));
    return STATUS_SUCCESS;
}

static int WK_CDECL firstEdition9x(void)
{
    ++firstEditionCalls;
    return firstEdition;
}

/* As WKW120.VXD answers: the size with no buffer, then the whole file into
 * a buffer of exactly that size. */
static long WK_CDECL readImage9x(const char *name, void *buffer, unsigned long capacity,
                                 unsigned long *size)
{
    unsigned call = readCalls++;
    CHECK(call < 2);
    CHECK(!strcmp(name, expectedReadName ? expectedReadName : "adopted.sys"));
    CHECK(size != NULL);
    if (call >= 2) return WK_AVS_9X_READ_REFUSED;
    if (!call) {
        CHECK(!buffer && !capacity);
        if (readAnswer[0]) return readAnswer[0];
        *size = readSize;
        return 0;
    }
    CHECK(buffer != NULL && capacity == readSize);
    if (readAnswer[1]) return readAnswer[1];
    if (capacity <= sizeof(fileBytes)) memcpy(buffer, fileBytes, capacity);
    *size = readSecondSize ? readSecondSize : capacity;
    return 0;
}

NTSTATUS NTAPI RtlUnicodeStringToAnsiString(ANSI_STRING *out, const UNICODE_STRING *in, BOOLEAN allocate)
{
    unsigned i, n = in->Length / sizeof(WCHAR);
    ++ansiConversions;
    CHECK(!allocate && out->MaximumLength == WK_AVS_9X_IMAGE_NAME_MAX + 1);
    if (!NT_SUCCESS(ansiStatus)) return ansiStatus;
    if (ansiExactFit) {
        /* A result of exactly MaximumLength bytes succeeds with no NUL. */
        memset(out->Buffer, 'y', out->MaximumLength);
        out->Length = out->MaximumLength;
        return STATUS_SUCCESS;
    }
    if (n + 1 > out->MaximumLength) return STATUS_BUFFER_OVERFLOW;
    for (i = 0; i < n; ++i) out->Buffer[i] = in->Buffer[i] == 0x20ac ? (char)0x80 : (char)in->Buffer[i];
    out->Buffer[n] = 0;
    out->Length = (USHORT)n;
    return STATUS_SUCCESS;
}

static int WK_CDECL resolve9x(const char *module, const char *name, unsigned long *leases, void **out)
{
    unsigned slot;
    if (!strcmp(module, "ntoskrnl.exe") && !strcmp(name, "KeDelayExecutionThread")) {
        *out = (PVOID)0x1201;
        return 1;
    }
    if (!strcmp(module, "HAL.DLL") && !strcmp(name, "KeAcquireSpinLockRaiseToSynch")) {
        *out = (PVOID)0x1202;
        return 1;
    }
#ifdef WK_AVS_QEMU_WPP
    if (!strcmp(module, "NTOSKRNL.EXE") && !strcmp(name, "IoWMIRegistrationControl")) {
        *out = (PVOID)fakeWmiRegister;
        return 1;
    }
#endif
    if (!strcmp(module, "ntoskrnl.exe") && WkXpFamilyName(name)) {
        ++nativeFamilyCalls;
        *out = (PVOID)0x3302;
        return 1;
    }
    CHECK(!strcmp(module, "KS.SYS"));
    *out = NULL;
    if (absentKs) return 0;
    if (!strcmp(name, "KsInitializeDriver")) slot = 0;
    else if (!strcmp(name, "KsGenerateEvent")) slot = 1;
    else if (!strcmp(name, "KsGetParent")) return indeterminateKs ? -1 : 0;
    else if (rebindAddress(name)) return indeterminateKs == 1 ? -1 : 0;
    else return -1;

    if (!leases[slot]) {
        leases[slot] = slot + 1;
        ++activeLeases;
    }
    *out = slot == 0 ? (PVOID)0x1101 : (PVOID)0x1102;
    return 1;
}

static void WK_CDECL release9x(unsigned long *leases)
{
    unsigned i;
    for (i = 0; i < WK_AVS_9X_LEASES; ++i) {
        if (leases[i]) --activeLeases;
        leases[i] = 0;
    }
}

static void WK_CDECL log9x(const char *line)
{
    if (!strncmp(line, "WKW120: image open via ", sizeof("WKW120: image open via ") - 1)) {
        static const char *const roots[] = { "SystemRoot", "DosDevices", "??" };
        char expected[96];
        CHECK(openTraces < 3 && openTraces < openAttempts);
        if (openTraces < 3) {
            snprintf(expected, sizeof(expected), "WKW120: image open via %s failed NTSTATUS=0x%08lx\r\n",
                     roots[openTraces], (unsigned long)(ULONG)openStatus[openTraces]);
            CHECK(!strcmp(line, expected));
        }
        ++openTraces;
    }
    if (!strcmp(line, "WKW120: drive path skipped: path too long\r\n")) ++pathSkips;
    if (!strcmp(line, "WKW120: image read through the VxD (98 first edition)\r\n")) ++readLogs;
    if (!strcmp(line, "WKW120: AVStream bridge older than version 4; load refused\r\n")) ++oldBridgeLogs;
    if (!strcmp(line, "WKW120: image read through the VxD (build not determined under VMM 4.10)\r\n"))
        ++undeterminedLogs;
    if (!strncmp(line, "WKW120: image read through the VxD failed code=0x",
                 sizeof("WKW120: image read through the VxD failed code=0x") - 1)) {
        char expected[80];
        snprintf(expected, sizeof(expected), "WKW120: image read through the VxD failed code=0x%08lx\r\n",
                 readTraceCode);
        CHECK(!strcmp(line, expected));
        ++readTraces;
    }
    if (!strcmp(line, "WKW120: Windows directory conversion failed NTSTATUS=0xc000000d\r\n"))
        ++conversionTraces;
    if (!strcmp(line, "WKW120: private AVStream group bound\r\n")) ++privateBinds;
    if (!strcmp(line, "WKW120: native AddDevice entered\r\n")) ++addTraces;
    if (!strcmp(line, "WKW120: native START dispatch entered\r\n")) ++startTraces;
    if (!strcmp(line, "WKW120: native SURPRISE_REMOVAL dispatch entered\r\n")) ++surpriseTraces;
    if (!strcmp(line, "WKW120: native REMOVE_DEVICE dispatch entered\r\n")) ++removeTraces;
    if (!strcmp(line, "WKW120: native KS Remove callback entered\r\n")) ++removeCallbacks;
    if (!strcmp(line, "WKW120: native KS Remove callback returned\r\n")) ++removeReturns;
}

#ifdef WK_AVS_TRACE_TEST
static int imageProbeAvailable, imageProbeSuccess, imageProbeCalls;
static KIRQL imageProbeIrql;
KIRQL KeGetCurrentIrql(void) { return imageProbeIrql; }

static void *WK_CDECL probeImage(const char *leaf, WK_AVS_IMAGE_ALLOC allocate,
                                WK_AVS_IMAGE_FREE release, unsigned long *bytes)
{
    unsigned char *data;
    (void)release;
    CHECK(!strcmp(leaf, "adopted.sys"));
    ++imageProbeCalls;
    if (!imageProbeSuccess) return NULL;
    data = allocate(4);
    memset(data, 0x5a, 4);
    *bytes = 4;
    return data;
}

#endif

static unsigned long imageState = 0x50000000;
static int dosAvailable = 1;
static int dosMode, dosImageCalls, zwImageOpens;

static unsigned long WK_CDECL imageInitState(void) { return imageState; }

static void *WK_CDECL dosImage(const char *leaf, WK_AVS_IMAGE_ALLOC allocate,
                              WK_AVS_IMAGE_FREE release, unsigned long *bytes)
{
    unsigned char *data;
    ++dosImageCalls;
    if (dosMode == 3) {
        CHECK(!strcmp(leaf, "toolongxx.sys"));
        return NULL;
    }
    CHECK(!strcmp(leaf, "adopted.sys"));
    if (dosMode == 1) return NULL;
    data = allocate(0x8003);
    if (dosMode == 2) {
        release(data);
        return NULL;
    }
    memset(data, 0x5a, 0x8003);
    *bytes = 0x8003;
    return data;
}

static PVOID WK_CDECL probePrivateKs(const char *name)
{
    static const WK_AVS_IMAGE_PROBE dos = { imageInitState, dosImage };
    if (!strcmp(name, "WkAvsImageDos")) return dosAvailable ? (PVOID)&dos : NULL;
#ifdef WK_AVS_TRACE_TEST
    static const WK_AVS_IMAGE_PROBE probe = { imageInitState, probeImage };
    if (!strcmp(name, WK_AVS_9X_IMAGE_PROBE)) return imageProbeAvailable ? (PVOID)&probe : NULL;
#endif
    return WkW120AvsAddress(name);
}

/* Version 4, flat: the version 1 members, the user lock (unused here), the
 * Windows folder, the build answer and the VxD read. The refusal cases
 * answer an older table or a version 4 table missing a member. */
const void *WK_CDECL WkAvs9xApi(unsigned abi)
{
    static const WK_AVS_9X_API api = { resolve9x, release9x, probePrivateKs, log9x, NULL, NULL,
                                       directory9x, firstEdition9x, readImage9x };
    static const WK_AVS_9X_API noDirectory = { resolve9x, release9x, probePrivateKs, log9x, NULL, NULL,
                                               NULL, firstEdition9x, readImage9x };
    static const WK_AVS_9X_API noEdition = { resolve9x, release9x, probePrivateKs, log9x, NULL, NULL,
                                             directory9x, NULL, readImage9x };
    static const WK_AVS_9X_API noRead = { resolve9x, release9x, probePrivateKs, log9x, NULL, NULL,
                                          directory9x, firstEdition9x, NULL };
    if (apiRequests < 4) apiVersions[apiRequests++] = abi;
    if (oldApi) return abi == WK_AVS_9X_ABI_V1 ? oldApi : NULL;
    if (v2Api) return abi == WK_AVS_9X_ABI_V2 ? v2Api : NULL;
    if (abi == WK_AVS_9X_ABI && noReadMember) return &noRead;
    if (abi == WK_AVS_9X_ABI && noEditionMember) return &noEdition;
    return abi == WK_AVS_9X_ABI ? (noDirectoryMember ? &noDirectory : &api) : NULL;
}
#endif

static char lastDbg[256];
static int dbgCalls;
ULONG DbgPrint(const char *fmt, ...)
{
    va_list ap;
    ++dbgCalls;
    va_start(ap, fmt);
    vsnprintf(lastDbg, sizeof(lastDbg), fmt, ap);
    va_end(ap);
    return 0;
}

static WCHAR imageName[16] = L"adopted.sys";
static const WCHAR *registryImage = imageName;
#ifndef WKW120_9X
static WCHAR writtenImage[WK_STUB_NAME_BYTES / sizeof(WCHAR)];
static int parametersPresent, imagePresent, deleteParameters, failCreate, creates, writes;
#endif
static unsigned char fileBytes[0x200];
static ULONG fileSize = sizeof(fileBytes);
static int registryOpened;

static int uHas(PUNICODE_STRING u, const WCHAR *needle)
{
    size_t n = u->Length / sizeof(WCHAR), m = wcslen(needle), i, j;
    if (n < m) return 0;
    for (i = 0; i + m <= n; ++i) {
        for (j = 0; j < m; ++j)
            if (u->Buffer[i + j] != needle[j]) break;
        if (j == m) return 1;
    }
    return 0;
}

NTSTATUS ZwOpenKey(PHANDLE key, ULONG access, POBJECT_ATTRIBUTES oa)
{
#ifndef WKW120_9X
    if (access == KEY_QUERY_VALUE) {
        CHECK(!oa->RootDirectory && uHas(oa->ObjectName,
              L"\\Registry\\Machine\\System\\Services\\adopted\\Parameters"));
        CHECK(oa->Attributes == (OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE));
        if (!parametersPresent) return STATUS_OBJECT_NAME_NOT_FOUND;
    }
#else
    (void)access;
#endif
    if (oa->ObjectName && uHas(oa->ObjectName,
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Control\\WdmKit")) {
        if (!optKeyPresent) return STATUS_OBJECT_PATH_NOT_FOUND;
        *key = &systemOptionKey;
        return STATUS_SUCCESS;
    }
    if (oa->ObjectName && uHas(oa->ObjectName,
        L"\\Registry\\Machine\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit")) {
        ++fallbackOpens;
        if (!fallbackPresent) return STATUS_OBJECT_NAME_NOT_FOUND;
        *key = &softwareOptionKey;
        return STATUS_SUCCESS;
    }
    ++registryOpened;
    *key = (HANDLE)0x1;
    return STATUS_SUCCESS;
}
NTSTATUS ZwQueryValueKey(HANDLE key, PUNICODE_STRING value, ULONG cls, PVOID info, ULONG bytes, PULONG result)
{
    KEY_VALUE_PARTIAL_INFORMATION *k = info;
    if (cls != KeyValuePartialInformation) return STATUS_UNSUCCESSFUL;
    if (uHas(value, L"WdmApproximate")) {
        if (key == &softwareOptionKey) {
            ULONG enabled = 1;
            k->Type = REG_DWORD;
            k->DataLength = sizeof(enabled);
            memcpy(k->Data, &enabled, sizeof(enabled));
        } else {
            CHECK(key == &systemOptionKey);
            if (!optPresent) return STATUS_OBJECT_NAME_NOT_FOUND;
            k->Type = optType;
            k->DataLength = optDataLength;
            memcpy(k->Data, optData, optDataLength < 4 ? optDataLength : 4);
        }
        k->TitleIndex = 0;
        *result = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + k->DataLength;
        return *result <= bytes ? STATUS_SUCCESS : STATUS_BUFFER_OVERFLOW;
    }
    {
        const WCHAR *basename = registryImage;
#ifdef WKW120_9X
        if (imageNameOverride) basename = imageNameOverride;
#endif
        ULONG dataLen = (ULONG)(wcslen(basename) + 1) * (ULONG)sizeof(WCHAR);
#ifndef WKW120_9X
        if (!imagePresent) return STATUS_OBJECT_NAME_NOT_FOUND;
#endif
        if (bytes < FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + dataLen) return STATUS_BUFFER_OVERFLOW;
        k->TitleIndex = 0;
        k->Type = REG_SZ;
        k->DataLength = dataLen;
        memcpy(k->Data, basename, dataLen);
        *result = FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + dataLen;
        return STATUS_SUCCESS;
    }
}
#ifndef WKW120_9X
NTSTATUS ZwCreateKey(PHANDLE key, ULONG access, POBJECT_ATTRIBUTES oa, ULONG title,
                     PUNICODE_STRING className, ULONG options, PULONG disposition)
{
    CHECK(access == KEY_SET_VALUE && !title && !className && !disposition);
    CHECK(!oa->RootDirectory && uHas(oa->ObjectName,
          L"\\Registry\\Machine\\System\\Services\\adopted\\Parameters"));
    CHECK(oa->Attributes == (OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE));
    CHECK(options == REG_OPTION_NON_VOLATILE);
    ++creates;
    if (failCreate) return STATUS_UNSUCCESSFUL;
    parametersPresent = 1;
    *key = (HANDLE)0x1;
    return STATUS_SUCCESS;
}

NTSTATUS ZwSetValueKey(HANDLE key, PUNICODE_STRING name, ULONG title,
                       ULONG type, PVOID data, ULONG bytes)
{
    CHECK(key == (HANDLE)0x1 && uHas(name, L"WkW120Image") && !title && type == REG_SZ);
    CHECK(bytes && bytes <= sizeof(writtenImage) && !(bytes % sizeof(WCHAR)));
    if (!bytes || bytes > sizeof(writtenImage) || bytes % sizeof(WCHAR))
        return STATUS_UNSUCCESSFUL;
    CHECK(((PWSTR)data)[bytes / sizeof(WCHAR) - 1] == 0);
    memcpy(writtenImage, data, bytes);
    registryImage = writtenImage;
    imagePresent = 1;
    ++writes;
    return STATUS_SUCCESS;
}
#endif

NTSTATUS ZwCreateFile(PHANDLE handle, ULONG access, POBJECT_ATTRIBUTES oa, PIO_STATUS_BLOCK io,
    PLARGE_INTEGER sz, ULONG attrs, ULONG share, ULONG disp, ULONG create, PVOID ea, ULONG opts)
{
#ifdef WKW120_9X
    CHECK(oa->Attributes == (OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE));
    /* The first open is through SystemRoot; the later ones are the drive
     * path fallbacks, each checked against expectedOpens below. */
    CHECK(openAttempts != 0 || uHas(oa->ObjectName, L"\\SystemRoot\\System32\\Drivers\\"));
    CHECK(uHas(oa->ObjectName, imageNameOverride ? imageNameOverride : imageName));
    ++zwImageOpens;
#endif
    (void)access; (void)oa; (void)sz; (void)attrs; (void)share; (void)disp; (void)create; (void)ea; (void)opts;
#ifdef WKW120_9X
    unsigned attempt = openAttempts++;
    CHECK(attempt < 3);
    CHECK(*handle == NULL);
    if (attempt >= 3) return STATUS_UNSUCCESSFUL;
    if (expectedOpens[attempt]) {
        CHECK(!wcscmp(oa->ObjectName->Buffer, expectedOpens[attempt]));
        CHECK(oa->ObjectName->Length == wcslen(expectedOpens[attempt]) * sizeof(WCHAR));
    }
    if (!NT_SUCCESS(openStatus[attempt])) {
        *handle = (HANDLE)0x3; /* An error may leave a stray value. */
        return openStatus[attempt];
    }
#endif
    *handle = (HANDLE)0x2;
    io->Status = STATUS_SUCCESS;
    io->Information = 0;
    return STATUS_SUCCESS;
}
NTSTATUS ZwQueryInformationFile(HANDLE h, PIO_STATUS_BLOCK io, PVOID info, ULONG bytes, ULONG cls)
{
    FILE_STANDARD_INFORMATION *f = info;
    (void)h; (void)io; (void)bytes;
    if (cls != FileStandardInformation) return STATUS_UNSUCCESSFUL;
    f->EndOfFile.LowPart = fileSize;
    f->EndOfFile.HighPart = 0;
    return STATUS_SUCCESS;
}
NTSTATUS ZwReadFile(HANDLE h, HANDLE ev, PVOID apc, PVOID ctx, PIO_STATUS_BLOCK io, PVOID buffer,
    ULONG bytes, PLARGE_INTEGER off, PULONG key)
{
    ULONG n = bytes < fileSize ? bytes : fileSize;
    (void)h; (void)ev; (void)apc; (void)ctx; (void)off; (void)key;
    memcpy(buffer, fileBytes, n);
    io->Status = STATUS_SUCCESS;
    io->Information = n;
    return STATUS_SUCCESS;
}
NTSTATUS ZwClose(HANDLE h)
{
#ifdef WKW120_9X
    CHECK(h == (HANDLE)0x1 || h == (HANDLE)0x2);
    if (h == (HANDLE)0x1) ++registryCloses;
    if (h == (HANDLE)0x2) ++fileCloses;
#else
    (void)h;
#endif
    return STATUS_SUCCESS;
}
VOID RtlInitUnicodeString(PUNICODE_STRING u, PCWSTR s)
{
    size_t n = wcslen(s);
    u->Buffer = (PWSTR)s;
    u->Length = (USHORT)(n * sizeof(WCHAR));
    u->MaximumLength = (USHORT)((n + 1) * sizeof(WCHAR));
}

/* The binder, cut to what DriverEntry needs: the image size and the entry
 * RVA, which the test names through Wk120TestEntryRva so that the stub's
 * entry hook calls the fake target below rather than code in the buffer. */
static NTSTATUS targetStatus = STATUS_SUCCESS;
static int targetCalls;
static VOID (*targetUnload)(PDRIVER_OBJECT);
static int targetUnloadCalls;
#ifdef WKW120_9X
static DRIVER_EXTENSION nativeExtension;
static PDRIVER_ADD_DEVICE targetAdd;
static PDRIVER_DISPATCH targetPnp;
#endif
static int bindResult = WKPB_OK;
static char bindModule[64], bindName[128];
static unsigned bindOrdinal;

NTSTATUS Wk120TestEntry(PDRIVER_OBJECT d, PUNICODE_STRING path)
{
    (void)path;
    ++targetCalls;
#ifdef WKW120_W600
    if (entryQueues) entryHold = queueAt(Wk120Get(d)->image + 0x10);
#endif
    if (targetUnload) d->DriverUnload = targetUnload;
#ifdef WKW120_9X
    if (targetAdd) {
        nativeExtension.AddDevice = targetAdd;
        d->DriverExtension = &nativeExtension;
    }
    d->MajorFunction[IRP_MJ_PNP] = targetPnp;
#endif
    return targetStatus;
}
static VOID targetUnloadFn(PDRIVER_OBJECT d)
{
#ifdef WKW120_9X
    WK120_STATE *state = Wk120Get(d);
    CHECK(state && state->image);
    unloadLeases = activeLeases;
#else
    CHECK(Wk120Get(d)->image != NULL);
    if (deleteParameters) parametersPresent = imagePresent = 0;
#endif
    ++targetUnloadCalls;
}

static void fixtureCopyCut(char *to, size_t room, const char *from)
{
    size_t i = 0;
    if (from)
        for (; from[i] && i + 1 < room; ++i) to[i] = from[i];
    to[i] = 0;
}

unsigned long WkPbImageSize(const unsigned char *file, unsigned long fileSize)
{
    (void)file;
    return fileSize ? 0x1000 : 0;
}
#ifndef WKW120_9X
static unsigned bindCount;
static int bindOption;                  /* the option table given to the binder */
#endif
#ifdef WKW120_AVS
static const char *bindKsNames[4];
static PVOID boundKs[4];
static int avsBinds;
#endif
int WkPbBind(const unsigned char *file, unsigned long fileSize, unsigned char *image,
    unsigned long imageSize, unsigned long imageBase, const WKPB_RESOLVER *resolvers, unsigned count,
    WKPB_RESULT *result)
{
    (void)file; (void)fileSize; (void)imageSize; (void)imageBase;
#ifdef WKW120_AVS
    const WKPB_RESOLVER *ks = &resolvers[--count];
    unsigned i;
#endif
#ifdef WKW120_9X
    CHECK(count == 0 && ks->Callback != NULL);
    if (bindScoped && ks->Callback) {
        boundDelay = ks->Callback(ks->Context, "ntoskrnl.exe", "KeDelayExecutionThread", 0);
        boundSpin = ks->Callback(ks->Context, "HAL.DLL", "KeAcquireSpinLockRaiseToSynch", 0);
    }
#else
    bindCount = count;
    bindOption = (count == 4 && resolvers[3].Table == Wk120Option) ||
                 (count == 6 && resolvers[4].Table == Wk120Option);
#endif
    imageBuffer = image;
    result->Status = bindResult;
    result->ImageSize = 0x1000;
    result->EntryRva = Wk120TestEntryRva;
    result->Module[0] = result->Name[0] = 0;
    result->Ordinal = 0;
    if (bindResult == WKPB_UNRESOLVED) {
        fixtureCopyCut(result->Module, sizeof(result->Module), bindModule);
        fixtureCopyCut(result->Name, sizeof(result->Name), bindName);
        result->Ordinal = bindOrdinal;
    }
#ifdef WKW120_AVS
#ifdef WKW120_9X
    if (ks->Callback == scanFamily) {
        for (i = 0; i < sizeof(bindFamilyNames) / sizeof(bindFamilyNames[0]) && bindFamilyNames[i]; ++i)
            CHECK(ks->Callback(ks->Context, "ntoskrnl.exe", bindFamilyNames[i], 0));
        for (i = 0; i < sizeof(bindKsNames) / sizeof(bindKsNames[0]) && bindKsNames[i]; ++i)
            CHECK(ks->Callback(ks->Context, "KS.SYS", bindKsNames[i], 0));
        return result->Status = WKPB_OK;
    }
    for (i = 0; i < sizeof(bindFamilyNames) / sizeof(bindFamilyNames[0]) && bindFamilyNames[i]; ++i) {
        boundFamily[i] = ks->Callback(ks->Context, "ntoskrnl.exe", bindFamilyNames[i], 0);
        if (!boundFamily[i]) return result->Status = WKPB_UNRESOLVED;
    }
#endif
    ++avsBinds;
    memset(boundKs, 0, sizeof(boundKs));
    for (i = 0; i < sizeof(bindKsNames) / sizeof(bindKsNames[0]) && bindKsNames[i]; ++i) {
        const char *name = bindKsNames[i];
        if (ks->Callback) boundKs[i] = ks->Callback(ks->Context, "KS.SYS", name, 0);
        else {
            unsigned long j;
            CHECK(!strcmp(ks->Module, "ks.sys"));
            for (j = 0; j < ks->Count; ++j)
                if (!strcmp(ks->Table[j].Name, name)) boundKs[i] = ks->Table[j].Address;
        }
        if (!boundKs[i]) {
            fixtureCopyCut(result->Module, sizeof(result->Module), "KS.SYS");
            fixtureCopyCut(result->Name, sizeof(result->Name), name);
            return result->Status = WKPB_UNRESOLVED;
        }
    }
#endif
    return bindResult;
}

#ifdef WKW120_KMDF
static PVOID boundWmi;

#ifdef WK_WDF_NATIVE_ROUTE
static NTSTATUS testRouteStatus, testExportStatus;

BOOLEAN WkWdfMicrosoftLibrary(PUNICODE_STRING name)
{
    (void)name;
    return FALSE;
}

VOID WkWdfLogDecision(PCWSTR step, NTSTATUS status)
{
    (void)step;
    CHECK(!NT_SUCCESS(status));
}
#endif

ULONG __cdecl WkWdfDbgPrintEx(ULONG component, ULONG level, const char *format, ...)
{ (void)component; (void)level; (void)format; return 0; }

PVOID WkWdfRoutineAddress(PUNICODE_STRING name, WK_WDF_SYSTEM_LOOKUP system,
                          WK_WDF_FALLBACK fallback)
{
    (void)fallback;
    return system(name);
}

void WkWdfPrepare(void *context, const unsigned char *image, unsigned long size)
{
    WK_WDF_BIND *bind = context;
    (void)image; (void)size;
    bind->IsKmdf = bind->IsLoader = 0;
}

PVOID WkWdfResolve(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    (void)context; (void)module; (void)name; (void)ordinal;
    return NULL;
}

NTSTATUS WkWdfInitialize(PDRIVER_OBJECT driver, PUNICODE_STRING path, const UCHAR *image,
                        ULONG size, WK_WDF_LOADER **loader)
{
    (void)driver; (void)path; (void)image; (void)size; (void)loader;
    CHECK(0);
    return STATUS_UNSUCCESSFUL;
}

void WkWdfPublish(PDRIVER_OBJECT driver, WK_WDF_LOADER *loader)
{ (void)driver; (void)loader; CHECK(0); }

void WkWdfAbort(WK_WDF_LOADER *loader) { (void)loader; CHECK(0); }

int WkPbBindPrepared(const unsigned char *file, unsigned long fileSize, unsigned char *image,
    unsigned long imageSize, WKPB_ADDR imageBase, const WKPB_RESOLVER *resolvers, unsigned count,
    WKPB_RESULT *result, void (*prepare)(void *, const unsigned char *, unsigned long), void *context)
{
    prepare(context, image, imageSize);
#ifdef WK_WDF_NATIVE_ROUTE
    ((WK_WDF_BIND *)context)->RouteStatus = testRouteStatus;
    ((WK_WDF_BIND *)context)->ExportStatus = testExportStatus;
#endif
    boundWmi = resolve(resolvers, count, "NTOSKRNL.EXE", "IoWMIRegistrationControl", 0);
    count -= 2;  /* Exclude the framework resolvers from the option table checks. */
    if (resolvers[0].Callback == Wk120KmdfOverride) {
        /* Exclude the KMDF override ahead of the 6.00 answers and its
         * DbgPrintEx resolver after the 6.00 services as well. */
        ++resolvers;
        count -= 2;
    }
    return WkPbBind(file, fileSize, image, imageSize, imageBase, resolvers, count, result);
}

PVOID WkWdfModuleResolve(PVOID context, const char *module, const char *name, unsigned ordinal)
{ return WkWdfResolve(context, module, name, ordinal); }
#endif

/* The driver object extensions, one state per (driver object, id); a second
 * allocation for one id answers the real collision, and a destroyed driver
 * object's extensions are freed. */
#define EXT_SLOTS 8
static PDRIVER_OBJECT extObjects[EXT_SLOTS];
static void *extIds[EXT_SLOTS];
static void *extState[EXT_SLOTS];
static int extCount;
NTSTATUS IoAllocateDriverObjectExtension(PDRIVER_OBJECT d, PVOID id, ULONG size, PVOID *out)
{
    int i;
    for (i = 0; i < extCount; ++i)
        if (extObjects[i] == d && extIds[i] == id)
            return STATUS_OBJECT_NAME_COLLISION;
    if (extCount >= EXT_SLOTS) return STATUS_INSUFFICIENT_RESOURCES;
    extObjects[extCount] = d;
    extIds[extCount] = id;
    extState[extCount] = calloc(1, size);
    ++extCount;
    *out = extState[extCount - 1];
    return STATUS_SUCCESS;
}
PVOID IoGetDriverObjectExtension(PDRIVER_OBJECT d, PVOID id)
{
    int i;
    for (i = 0; i < extCount; ++i)
        if (extObjects[i] == d && extIds[i] == id) return extState[i];
    return NULL;
}
static void clearExtensions(void)
{
    int i;
    for (i = 0; i < extCount; ++i) free(extState[i]);
    extCount = 0;
}
static void destroyDriverObject(PDRIVER_OBJECT d)
{
    int i, j = 0;
    for (i = 0; i < extCount; ++i) {
        if (extObjects[i] == d) {
            free(extState[i]);
        } else {
            extObjects[j] = extObjects[i];
            extIds[j] = extIds[i];
            extState[j] = extState[i];
            ++j;
        }
    }
    extCount = j;
}

/* ------------------------------------------------------------------ */
/* The checks                                                          */
/* ------------------------------------------------------------------ */

#ifndef WKW120_9X
static void resolverCases(void)
{
    WKPB_RESOLVER r[WK120_RESOLVERS];
    unsigned n;
    unsigned opted;

    puts("native_xp_memory_addresses_and_held_mapping_in_both_modes");
    for (opted = 0; opted <= 1; ++opted) {
        size_t i;
        Wk120Resolvers(r, opted);
        for (i = 0; i < XP_MEMORY_NAMES; ++i) {
            char name[80];
            size_t length = wcstombs(name, xpMemoryNames[i], sizeof(name));
            CHECK(length < sizeof(name));
            if (length >= sizeof(name)) continue;
            CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", name, 0) == &xpMemoryAddresses[i]);
            CHECK(r[1].Callback(r[1].Context, "hal.dll", name, 0) == &xpMemoryAddresses[i]);
        }
        missingMemoryMapping = 1;
        CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "MmMapViewInSessionSpace", 0) == NULL);
        missingMemoryMapping = 0;
    }

    puts("specify_cache_native_pair_with_option_off_and_on");
    for (opted = 0; opted <= 1; ++opted) {
        Wk120Resolvers(r, opted);
        CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe",
                            "MmAllocateContiguousMemorySpecifyCache", 0) == (PVOID)0x1400);
        CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe",
                            "MmFreeContiguousMemorySpecifyCache", 0) == (PVOID)0x1500);
    }

    puts("native_hal_write_and_slot_arbiter_in_both_modes");
    for (opted = 0; opted <= 1; ++opted) {
        Wk120Resolvers(r, opted);
        CHECK(r[1].Callback(r[1].Context, "hal.dll", "HalSetBusData", 0) == (PVOID)0x1600);
        CHECK(r[1].Callback(r[1].Context, "hal.dll", "HalAssignSlotResources", 0) == (PVOID)0x1700);
        missingSlotArbiter = 1;
        CHECK(r[1].Callback(r[1].Context, "hal.dll", "HalAssignSlotResources", 0) == NULL);
        missingSlotArbiter = 0;
    }

    puts("resolver_order_override_system_supplement_and_none_refused");
    n = Wk120Resolvers(r, 1);
    CHECK(n == 4);
    CHECK(r[3].Module && !strcmp(r[3].Module, "ntoskrnl.exe") && r[3].Table == Wk120Option && r[3].Count == Wk120OptionCount);
    supplementFrozen = 2;
    CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "RtlVerifyVersionInfo", 0) == (PVOID)0x9103);
    CHECK(r[1].Callback(r[1].Context, "hal.dll", "RtlVerifyVersionInfo", 0) == NULL);
    CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "RtlGetVersion", 0) == (PVOID)0x9102);
    CHECK(r[1].Callback(r[1].Context, "hal.dll", "RtlGetVersion", 0) == NULL);
    supplementFrozen = 1;
    CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "RtlGetVersion", 0) == NULL);
    /* Without the option the option names are no resolver's. */
    n = Wk120Resolvers(r, 0);
    CHECK(n == 3);
    supplementFrozen = 2;
    CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "RtlGetVersion", 0) == NULL);
    CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "RtlVerifyVersionInfo", 0) == NULL);
    CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "PsGetCurrentProcess", 0) == (PVOID)0x9104);
    CHECK(r[1].Callback(r[1].Context, "ntoskrnl.exe", "PsGetCurrentThread", 0) == (PVOID)0x9105);
    CHECK(r[1].Callback(r[1].Context, "hal.dll", "PsGetCurrentProcess", 0) == NULL);
    supplementFrozen = 0;
    CHECK(r[0].Module && !strcmp(r[0].Module, "ntoskrnl.exe") && r[0].Table == Wk120Overrides && r[0].Count == Wk120OverrideCount);
    CHECK(r[1].Callback == kernelAddress && !r[1].Table && !r[1].Module);
    CHECK(r[2].Module && !strcmp(r[2].Module, "ntoskrnl.exe") && r[2].Table == Wk120Supplement && r[2].Count == Wk120SupplementCount);
    /* An override name answered by the supplement though the system has it. */
    CHECK(!strcmp(Wk120Overrides[1].Name, "IoStartPacket") && Wk120Overrides[1].Address == (PVOID)0x8002);
    /* A supplement name absent from the system. */
    CHECK(!strcmp(Wk120Supplement[0].Name, "ExVerifySuite") && Wk120Supplement[0].Address == (PVOID)0x9001);
    /* A system name, and a none name answering NULL. */
    CHECK(kernelAddress(NULL, "ntoskrnl.exe", "IoCreateDevice", 0) == (PVOID)0x1234);
    CHECK(kernelAddress(NULL, "ntoskrnl.exe", "NoneName", 0) == NULL);
    CHECK(kernelAddress(NULL, "other.dll", "IoCreateDevice", 0) == NULL);
    CHECK(kernelAddress(NULL, "ntoskrnl.exe", "IoVolumeDeviceToDosName", 0) == (PVOID)0x9106);
    CHECK(kernelAddress(r, "ntoskrnl.exe", "IoVolumeDeviceToDosName", 0) == (PVOID)0x9106);
    CHECK(kernelAddress(r, "hal.dll", "IoVolumeDeviceToDosName", 0) == NULL);
    {
        const char *const held[] = {
            "HalExamineMBR", "IoCreateDisk", "IoReadDiskSignature", "IoReadPartitionTableEx",
            "IoSetPartitionInformationEx", "IoSetSystemPartition", "IoVerifyPartitionTable",
            "IoWritePartitionTableEx", "DbgPrintEx", "vDbgPrintEx"
        };
        unsigned i;
        int before = allocations;
        for (i = 0; i < sizeof(held) / sizeof(held[0]); ++i) {
            CHECK(kernelAddress(NULL, "ntoskrnl.exe", held[i], 0) == NULL);
            CHECK(kernelAddress(r, "ntoskrnl.exe", held[i], 0) == NULL);
        }
        CHECK(allocations == before);
    }
    {
        int before = systemLookups;
        PVOID *highest = kernelAddress(NULL, "ntoskrnl.exe", "MmHighestUserAddress", 0);
        unsigned long *probe = kernelAddress(NULL, "ntoskrnl.exe", "MmUserProbeAddress", 0);
        signed char *processors = kernelAddress(NULL, "ntoskrnl.exe", "KeNumberProcessors", 0);
        unsigned char *debugger = kernelAddress(NULL, "ntoskrnl.exe", "KdDebuggerEnabled", 0);
        unsigned char *oem = kernelAddress(NULL, "ntoskrnl.exe", "NlsMbOemCodePageTag", 0);
        CHECK(highest == &MmHighestUserAddress && *highest == (PVOID)0x7ffeffffUL);
        CHECK(probe == &MmUserProbeAddress && *probe == 0x7fff0000UL);
        CHECK(processors == &KeNumberProcessors && *processors == 2);
        CHECK(debugger == &KdDebuggerEnabled && oem == &NlsMbOemCodePageTag);
        KdDebuggerEnabled = NlsMbOemCodePageTag = 1;
        CHECK(*debugger == 1 && *oem == 1);
        KdDebuggerEnabled = NlsMbOemCodePageTag = 0;
        CHECK(kernelAddress(NULL, "ntoskrnl.exe", "MmSystemRangeStart", 0) == &MmSystemRangeStart);
        CHECK(kernelAddress(NULL, "ntoskrnl.exe", "HalDispatchTable", 0) == HalDispatchTable);
        CHECK(kernelAddress(NULL, "hal.dll", "MmUserProbeAddress", 0) == NULL);
        CHECK(kernelAddress(r, "hal.dll", "MmUserProbeAddress", 0) == NULL && systemLookups == before);
    }
    /* Below hal.dll's first name, only a name every 2000 catalog has is
     * asked: CmRegisterCallback answers NULL without asking the system. */
    systemLookups = systemFaults = 0;
    CHECK(kernelAddress(NULL, "ntoskrnl.exe", "CmRegisterCallback", 0) == NULL && systemLookups == 0);
    CHECK(kernelAddress(NULL, "hal.dll", "AbsentName", 0) == NULL && systemLookups == 0);
    CHECK(kernelAddress(NULL, "ntoskrnl.exe", "DbgPrint", 0) == (PVOID)0x1300 && systemLookups == 1);
    CHECK(kernelAddress(NULL, "ntoskrnl.exe", "ExAcquireFastMutex", 0) == NULL && systemLookups == 2);
    CHECK(systemFaults == 0);
}
#endif

static DRIVER_OBJECT object;
static UNICODE_STRING path;

static void fresh(void)
{
    memset(&object, 0, sizeof(object));
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\System\\Services\\adopted");
    imageBuffer = NULL;
    targetStatus = STATUS_SUCCESS;
    targetCalls = 0;
    targetUnload = NULL;
    targetUnloadCalls = 0;
#ifndef WKW120_9X
    parametersPresent = imagePresent = 1;
    deleteParameters = failCreate = creates = writes = 0;
    registryImage = imageName;
#endif
    bindResult = WKPB_OK;
    bindModule[0] = bindName[0] = 0;
    bindOrdinal = 0;
#ifdef WKW120_9X
    CHECK(activeLeases == 0);
    dosAvailable = 1;
    imageState = 0x50000000;
    absentKs = indeterminateKs = unloadLeases = privateBinds = 0;
    addTraces = startTraces = surpriseTraces = removeTraces = 0;
    removeCallbacks = removeReturns = 0;
    targetAdd = NULL;
    targetPnp = NULL;
    windowsDirectory = "D:\\WIN98";
    noDirectoryMember = noReadMember = noEditionMember = directoryCalls = 0;
    oldBridgeLogs = 0;
    apiRequests = pathSkips = conversions = conversionTraces = 0;
    conversionStatus = STATUS_SUCCESS;
    imageNameOverride = NULL;
    v2Api = NULL;
    firstEdition = firstEditionCalls = 0;
    readCalls = readLogs = undeterminedLogs = readTraces = ansiConversions = 0;
    readAnswer[0] = readAnswer[1] = 0;
    readSize = sizeof(fileBytes);
    readSecondSize = readTraceCode = 0;
    expectedReadName = NULL;
    ansiStatus = STATUS_SUCCESS;
    ansiExactFit = 0;
    memset(expectedOpens, 0, sizeof(expectedOpens));
    memset(openStatus, 0, sizeof(openStatus));
    openAttempts = fileCloses = registryCloses = openTraces = 0;
#else
    setLookupArg = NULL;
    setOptionsArg = 99;
    setLookupSeq = setOptionsSeq = initSeq = 0;
    seq = 0;
    initStatus = STATUS_SUCCESS;
    optType = REG_DWORD;
    optDataLength = 4;
    optData[0] = 1; optData[1] = optData[2] = optData[3] = 0;
    optPresent = 1;
    optKeyPresent = 1;
    fallbackPresent = fallbackOpens = 0;
    InitSafeBootMode = 0;
    supplementFrozen = 0;
#ifdef WKW120_W600
    CHECK(Wk120BackendUsers == 0 && Wk120BackendGuard == 0);
    backendReady = 1;
    backendStarts = backendStops = 0;
#endif
#endif
    dbgCalls = 0;
    lastDbg[0] = 0;
    registryOpened = 0;
    Wk120TestEntryRva = 0x200;
#ifdef WKW120_AVS
    avsBinds = 0;
    memset(bindKsNames, 0, sizeof(bindKsNames));
#ifdef WKW120_9X
    nativeFamilyCalls = privateFamilyCalls = 0;
    memset(bindFamilyNames, 0, sizeof(bindFamilyNames));
#endif
#endif
    clearExtensions();
}

#ifdef WKW120_9X
static void imageOpenCases(void)
{
    static const WCHAR *const paths[] = {
        L"\\SystemRoot\\System32\\Drivers\\adopted.sys",
        L"\\DosDevices\\D:\\WIN98\\SYSTEM32\\DRIVERS\\adopted.sys",
        L"\\?" L"?\\D:\\WIN98\\SYSTEM32\\DRIVERS\\adopted.sys"
    };
    static const WCHAR *const invalidNames[] = {
        L"folder\\adopted.sys", L"folder/adopted.sys", L"C:adopted.sys",
        L".adopted.sys", L"adopted..sys"
    };
    static const NTSTATUS errors[] = {
        STATUS_INVALID_PARAMETER, STATUS_OBJECT_NAME_NOT_FOUND, STATUS_UNSUCCESSFUL
    };
    unsigned failuresWanted, i;
    char longDirectory[225];
    WCHAR longName[100], longPath[300];

    puts("image_open_fallback_order_and_cleanup");
    for (failuresWanted = 0; failuresWanted <= 3; ++failuresWanted) {
        fresh();
        memcpy(expectedOpens, paths, sizeof(paths));
        for (i = 0; i < failuresWanted; ++i) openStatus[i] = errors[i];
        targetUnload = targetUnloadFn;
        CHECK(DriverEntry(&object, &path) == (failuresWanted == 3 ? errors[2] : STATUS_SUCCESS));
        CHECK(apiRequests == 1 && apiVersions[0] == 4);
        CHECK(firstEditionCalls == 1 && readCalls == 0 && readLogs == 0);
        CHECK(openAttempts == (failuresWanted == 3 ? 3 : failuresWanted + 1));
        CHECK(openTraces == FAILURE_LINES(failuresWanted) && directoryCalls == (failuresWanted != 0));
        CHECK(conversions == (failuresWanted != 0));
        CHECK(fileCloses == (failuresWanted < 3) && registryCloses == 2);
        CHECK(targetCalls == (failuresWanted < 3));
        if (object.DriverUnload) object.DriverUnload(&object);
    }

    for (i = 0; i < 2; ++i) {
        fresh();
        expectedOpens[0] = paths[0];
        openStatus[0] = errors[0];
        windowsDirectory = NULL;
        noDirectoryMember = i != 0;
        CHECK(DriverEntry(&object, &path) == errors[0]);
        CHECK(openAttempts == 1 && openTraces == FAILURE_LINES(1) && directoryCalls == !noDirectoryMember);
        CHECK(fileCloses == 0 && registryCloses == 2 && !targetCalls);
    }

    fresh();
    memcpy(longDirectory, "D:\\", 3);
    memset(longDirectory + 3, 'x', sizeof(longDirectory) - 4);
    longDirectory[sizeof(longDirectory) - 1] = 0;
    for (i = 0; i < sizeof(longName) / sizeof(*longName) - 1; ++i) longName[i] = L'x';
    longName[i] = 0;
    windowsDirectory = longDirectory;
    imageNameOverride = longName;
    openStatus[0] = errors[0];
    CHECK(DriverEntry(&object, &path) == errors[0]);
    CHECK(openAttempts == 1 && openTraces == FAILURE_LINES(1) && directoryCalls == 1);
    CHECK(fileCloses == 0 && registryCloses == 2 && !targetCalls);
    CHECK(pathSkips == 2);

    fresh();
    windowsDirectory = longDirectory;
    openStatus[0] = errors[0];
    CHECK(swprintf(longPath, sizeof(longPath) / sizeof(*longPath),
                   L"\\DosDevices\\%hs\\SYSTEM32\\DRIVERS\\adopted.sys", longDirectory) > 0);
    expectedOpens[1] = longPath;
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(openAttempts == 2 && pathSkips == 0 && directoryCalls == 1);
    if (object.DriverUnload) object.DriverUnload(&object);

    fresh();
    windowsDirectory = "D:\\WIN\x80\\";
    openStatus[0] = errors[0];
    expectedOpens[1] = L"\\DosDevices\\D:\\WIN\u20ac\\SYSTEM32\\DRIVERS\\adopted.sys";
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(openAttempts == 2 && directoryCalls == 1 && conversions == 1);
    if (object.DriverUnload) object.DriverUnload(&object);

    fresh();
    openStatus[0] = errors[1];
    conversionStatus = STATUS_INVALID_PARAMETER;
    CHECK(DriverEntry(&object, &path) == errors[1]);
    CHECK(openAttempts == 1 && directoryCalls == 1 && conversions == 1 && conversionTraces == FAILURE_LINES(1));
    CHECK(fileCloses == 0 && registryCloses == 2 && !targetCalls);

    for (i = 0; i < sizeof(invalidNames) / sizeof(*invalidNames); ++i) {
        fresh();
        imageNameOverride = invalidNames[i];
        CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
        CHECK(openAttempts == 0 && openTraces == 0 && directoryCalls == 0);
        CHECK(fileCloses == 0 && registryCloses == 2 && !targetCalls);
    }
}

static void oldBridgeCase(void)
{
    static const WK_AVS_9X_API_V1 v1 = { resolve9x, release9x, WkW120AvsAddress, log9x };
    long pageSize = sysconf(_SC_PAGESIZE);
    char *pages, *guard;

    puts("image_open_with_four_member_bridge");
    CHECK(pageSize > 0);
    if (pageSize <= 0) return;
    pages = mmap(NULL, 2 * pageSize, PROT_READ | PROT_WRITE,
                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(pages != MAP_FAILED);
    if (pages == MAP_FAILED) return;
    fresh();
    guard = pages + pageSize;
    if (munmap(guard, pageSize) != 0) {
        CHECK(0);
        munmap(pages, 2 * pageSize);
        return;
    }
    oldApi = memcpy(guard - sizeof(v1), &v1, sizeof(v1));
    /* Version 1 is asked only to log the refusal: no file call at all. */
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(apiRequests == 4 && apiVersions[0] == 4 && apiVersions[1] == 3 && apiVersions[2] == 2 &&
          apiVersions[3] == 1);
    CHECK(openAttempts == 0 && openTraces == 0 && directoryCalls == 0 && conversions == 0);
    CHECK(fileCloses == 0 && registryCloses == 0 && !targetCalls && oldBridgeLogs == 1);
    oldApi = NULL;
    CHECK(munmap(pages, pageSize) == 0);
}
#endif

#ifdef WKW120_9X
/* Record 0109, section 6: on the 98 first edition the stub reads the image
 * through the VxD and never calls ZwCreateFile, whose first open stops that
 * system; the choice follows the detected build, not a failure. */
static void firstEditionReadCases(void)
{
    static const WCHAR *const invalidNames[] = {
        L"folder\\adopted.sys", L"C:adopted.sys", L".adopted.sys", L"adopted..sys"
    };
    static const struct { long code; NTSTATUS status; } readFailures[] = {
        { 2, STATUS_OBJECT_NAME_NOT_FOUND }, { 3, STATUS_OBJECT_PATH_NOT_FOUND },
        { 5, STATUS_DRIVER_UNABLE_TO_LOAD }, { WK_AVS_9X_READ_REFUSED, STATUS_DRIVER_UNABLE_TO_LOAD },
        { WK_AVS_9X_READ_CHANGED, STATUS_DRIVER_UNABLE_TO_LOAD }
    };
    WCHAR longName[WK_AVS_9X_IMAGE_NAME_MAX + 2];
    unsigned i, call, longCount;

    puts("first_edition_reads_through_the_vxd");
    fresh();
    firstEdition = 1;
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(apiRequests == 1 && apiVersions[0] == 4 && firstEditionCalls == 1);
    CHECK(openAttempts == 0 && openTraces == 0 && directoryCalls == 0 && fileCloses == 0);
    CHECK(readCalls == 2 && readLogs == 1 && readTraces == 0 && ansiConversions == 1);
    CHECK(undeterminedLogs == 0);
    CHECK(registryCloses == 2 && targetCalls == 1);
    if (object.DriverUnload) object.DriverUnload(&object);

    /* A build the VxD cannot tell from FE under VMM 4.10 (unreadable
     * VersionNumber, another build: answer -1) reads through the VxD too,
     * with its own line; a failed size call is the answer as on FE. */
    puts("undetermined_build_reads_through_the_vxd");
    fresh();
    firstEdition = -1;
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(apiRequests == 1 && apiVersions[0] == 4 && firstEditionCalls == 1);
    CHECK(openAttempts == 0 && openTraces == 0 && directoryCalls == 0 && fileCloses == 0);
    CHECK(readCalls == 2 && readLogs == 0 && undeterminedLogs == 1 && readTraces == 0);
    CHECK(registryCloses == 2 && targetCalls == 1);
    if (object.DriverUnload) object.DriverUnload(&object);
    {
        int before = allocations;
        fresh();
        firstEdition = -1;
        readAnswer[0] = 2;
        readTraceCode = 2;
        CHECK(DriverEntry(&object, &path) == STATUS_OBJECT_NAME_NOT_FOUND);
        CHECK(openAttempts == 0 && fileCloses == 0 && directoryCalls == 0);
        CHECK(readCalls == 1 && readTraces == FAILURE_LINES(1) && undeterminedLogs == 1 && !targetCalls);
        CHECK(allocations == before && registryCloses == 2);
    }

    /* A bridge that answers the build but has no read member: refused
     * with no ZwCreateFile, for FE and an undetermined build alike. */
    puts("a_bridge_without_the_read_is_refused");
    for (i = 0; i < 2; ++i) {
        int before = allocations;
        fresh();
        noReadMember = 1;
        firstEdition = i ? -1 : 1;
        CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
        CHECK(firstEditionCalls == 1 && openAttempts == 0 && fileCloses == 0 && directoryCalls == 0);
        CHECK(readCalls == 0 && ansiConversions == 0 && !targetCalls);
        CHECK(allocations == before && registryCloses == 2);
    }
    fresh();
    noReadMember = 1;                           /* SE and Me: the open as before */
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(firstEditionCalls == 1 && openAttempts == 1 && readCalls == 0 && targetCalls == 1);
    if (object.DriverUnload) object.DriverUnload(&object);

    /* A failure of either call is the answer: no ZwCreateFile, no retry. */
    for (call = 0; call < 2; ++call)
        for (i = 0; i < sizeof(readFailures) / sizeof(*readFailures); ++i) {
            int before = allocations;
            fresh();
            firstEdition = 1;
            readAnswer[call] = readFailures[i].code;
            readTraceCode = (ULONG)readFailures[i].code;
            CHECK(DriverEntry(&object, &path) == readFailures[i].status);
            CHECK(openAttempts == 0 && fileCloses == 0 && directoryCalls == 0);
            CHECK(readCalls == call + 1 && readTraces == FAILURE_LINES(1) && !targetCalls);
            CHECK(allocations == before && registryCloses == 2);
        }

    puts("first_edition_read_refusals");
    {
        int before = allocations;
        fresh();
        firstEdition = 1;
        readSize = 0;                           /* an empty file */
        readTraceCode = (ULONG)WK_AVS_9X_READ_REFUSED;
        CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
        CHECK(openAttempts == 0 && readCalls == 1 && readTraces == FAILURE_LINES(1) && !targetCalls);
        CHECK(allocations == before);

        fresh();
        firstEdition = 1;
        readSecondSize = readSize - 1;          /* the second answer is short */
        readTraceCode = (ULONG)WK_AVS_9X_READ_CHANGED;
        CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
        CHECK(openAttempts == 0 && readCalls == 2 && readTraces == FAILURE_LINES(1) && !targetCalls);
        CHECK(allocations == before);

        fresh();
        firstEdition = 1;
        ansiStatus = STATUS_INVALID_PARAMETER;  /* the name does not convert */
        CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
        CHECK(openAttempts == 0 && readCalls == 0 && ansiConversions == 1 && !targetCalls);
        CHECK(allocations == before && registryCloses == 2);

        /* A result that fills the buffer leaves no room for the NUL. */
        fresh();
        firstEdition = 1;
        ansiExactFit = 1;
        CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
        CHECK(openAttempts == 0 && readCalls == 0 && ansiConversions == 1 && !targetCalls);
        CHECK(allocations == before && registryCloses == 2);

        /* The value holds 512 bytes with its terminator: 255 characters on
         * the system, as many as the host's WCHAR allows here. */
        fresh();
        firstEdition = 1;
        longCount = 512 / sizeof(WCHAR);
        for (i = 0; i < longCount; ++i) longName[i] = L'x';
        longName[i] = 0;                        /* one character too many */
        imageNameOverride = longName;
        CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
        CHECK(openAttempts == 0 && readCalls == 0 && ansiConversions == 0 && !targetCalls);
        CHECK(allocations == before);

        fresh();
        firstEdition = 1;
        longName[longCount - 1] = 0;            /* the longest name fits */
        imageNameOverride = longName;
        {
            static char longAnsi[WK_AVS_9X_IMAGE_NAME_MAX + 1];
            memset(longAnsi, 'x', longCount - 1);
            longAnsi[longCount - 1] = 0;
            expectedReadName = longAnsi;
        }
        targetUnload = targetUnloadFn;
        CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
        CHECK(openAttempts == 0 && readCalls == 2 && targetCalls == 1);
        if (object.DriverUnload) object.DriverUnload(&object);

        fresh();
        firstEdition = 1;
        imageNameOverride = L"adopt\u20ac.sys";
        expectedReadName = "adopt\x80.sys";
        targetUnload = targetUnloadFn;
        CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
        CHECK(openAttempts == 0 && readCalls == 2 && targetCalls == 1);
        if (object.DriverUnload) object.DriverUnload(&object);

        /* Allocation of the file buffer fails: nothing read, nothing held. */
        fresh();
        firstEdition = 1;
        failAllocationOf = readSize;
        CHECK(DriverEntry(&object, &path) == STATUS_INSUFFICIENT_RESOURCES);
        CHECK(openAttempts == 0 && readCalls == 1 && !targetCalls);
        CHECK(allocations == before);
        failAllocationOf = 0;
    }

    for (i = 0; i < sizeof(invalidNames) / sizeof(*invalidNames); ++i) {
        fresh();
        firstEdition = 1;
        imageNameOverride = invalidNames[i];
        CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
        CHECK(openAttempts == 0 && readCalls == 0 && ansiConversions == 0 && !targetCalls);
    }

    /* Other systems keep the system open, whatever the VxD offers. */
    puts("second_edition_and_me_keep_zwcreatefile");
    fresh();
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(firstEditionCalls == 1 && openAttempts == 1 && readCalls == 0 && readLogs == 0);
    CHECK(fileCloses == 1 && targetCalls == 1);
    if (object.DriverUnload) object.DriverUnload(&object);
}

/* A version 2 bridge has no first-edition answer: the load is refused
 * before any file call, so FE never reaches ZwCreateFile. */
static void v2BridgeCase(void)
{
    static const WK_AVS_9X_API_V2 v2 = { { resolve9x, release9x, WkW120AvsAddress, log9x }, directory9x };

    puts("image_open_with_version_2_bridge");
    fresh();
    v2Api = &v2;
    firstEdition = 1;
    openStatus[0] = STATUS_INVALID_PARAMETER;
    expectedOpens[1] = L"\\DosDevices\\D:\\WIN98\\SYSTEM32\\DRIVERS\\adopted.sys";
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(apiRequests == 3 && apiVersions[0] == 4 && apiVersions[1] == 3 && apiVersions[2] == 2 &&
          oldBridgeLogs == 1);
    CHECK(firstEditionCalls == 0 && readCalls == 0 && registryCloses == 0);
    CHECK(openAttempts == 0 && directoryCalls == 0 && !targetCalls);

    /* Version 3 without its build answer: refused the same way, logged
     * through that bridge. */
    puts("version_3_bridge_without_the_build_answer_is_refused");
    fresh();
    noEditionMember = 1;
    firstEdition = 1;
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(apiRequests == 1 && apiVersions[0] == 4 && oldBridgeLogs == 1);
    CHECK(firstEditionCalls == 0 && readCalls == 0 && registryCloses == 0);
    CHECK(openAttempts == 0 && directoryCalls == 0 && !targetCalls);
}
#endif

#ifndef WKW120_9X
static void dropMapping(void)
{
    CHECK(imageBuffer != NULL);
    ExFreePool(imageBuffer);
    CHECK(imageBuffer == NULL);
}

static void optionAndSafeModeCases(void)
{
    ULONG mode;
    int before = allocations;
    puts("option_read_and_safe_mode_turn_it_off");
    fresh();
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(setOptionsArg == 1 && targetCalls == 1);
    CHECK(fallbackOpens == 0);
    CHECK(bindCount == 4 && bindOption);  /* the option names bound with it */
    CHECK(setLookupSeq && setLookupSeq < setOptionsSeq && setOptionsSeq < initSeq);
    CHECK(setLookupArg == (PVOID)MmGetSystemRoutineAddress);
    CHECK(object.DriverUnload == NULL && imageBuffer != NULL && !targetUnloadCalls);
    dropMapping();
    /* A REG_DWORD 0 off. */
    fresh(); optData[0] = 0;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 0);
    CHECK(bindCount == 3 && !bindOption);
    dropMapping();
#ifndef WKW120_W600
    /* The AVStream stub only offers level 1. */
    fresh(); optData[0] = 2;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 0);
    dropMapping();
#endif
    /* A REG_SZ off. */
    fresh(); optType = REG_SZ; optDataLength = 4;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 0);
    dropMapping();
    /* A REG_BINARY of four bytes off, though its bytes read 1. */
    fresh(); optType = REG_BINARY; optDataLength = 4;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 0);
    dropMapping();
    /* An absent value off. */
    fresh(); optPresent = 0;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 0);
    dropMapping();
    /* An absent key off. */
    fresh(); optKeyPresent = 0;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 0);
    dropMapping();
    fresh(); optKeyPresent = 0; fallbackPresent = 1;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 1);
    CHECK(fallbackOpens == 1);
    dropMapping();
    fresh(); optPresent = 0; fallbackPresent = 1;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 1);
    CHECK(fallbackOpens == 1);
    dropMapping();
    fresh(); optType = REG_SZ; fallbackPresent = 1;
    CHECK(WkW120Option() == 0 && fallbackOpens == 0);
    CHECK(strstr(lastDbg, "WdmApproximate not understood") != NULL);
    /* Safe Mode turns the option off whatever the setting. */
    for (mode = 1; mode <= 3; ++mode) {
        fresh(); InitSafeBootMode = mode;
        CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 0);
        CHECK(bindCount == 3 && !bindOption);
        dropMapping();
    }
    CHECK(allocations == before);
}

#ifdef WKW120_W600
static PVOID askAtRunTime(PVOID (NTAPI *lookup)(PUNICODE_STRING), const char *name)
{
    WCHAR wide[64];
    UNICODE_STRING query;
    size_t i;

    assert(strlen(name) < 64);
    for (i = 0; name[i]; ++i) wide[i] = (WCHAR)name[i];
    wide[i] = 0;
    RtlInitUnicodeString(&query, wide);
    return lookup(&query);
}

/* The adopted image's MmGetSystemRoutineAddress gives the work-item family the
 * answer of its static imports at 6.00, with IoSizeofWorkItem and without. */
static void workItemLookupCases(PVOID (NTAPI *lookup)(PUNICODE_STRING))
{
    static const char *const family[] = {
        "IoAllocateWorkItem", "IoQueueWorkItem", "IoFreeWorkItem", "IoSizeofWorkItem",
        "IoInitializeWorkItem", "IoUninitializeWorkItem", "IoQueueWorkItemEx",
        "IoTryQueueWorkItem"
    };
    WKPB_RESOLVER r[WK120_RESOLVERS];
    unsigned n = Wk120Resolvers(r, 0x600), i;
    PVOID found, bound;

    puts("run_time_lookup_of_the_work_item_family_matches_the_static_import");
    for (nativeWorkSize = 0; nativeWorkSize <= 1; ++nativeWorkSize) {
        for (i = 0; i < sizeof(family) / sizeof(family[0]); ++i) {
            found = askAtRunTime(lookup, family[i]);
            bound = resolve(r, n, "ntoskrnl.exe", family[i], 0);
            CHECK(found && found == bound);
            if (!found || found != bound)
                printf("  run-time %s differs from the static import (native size %d)\n",
                       family[i], nativeWorkSize);
        }
    }
    nativeWorkSize = 0;
    CHECK(askAtRunTime(lookup, "IoAllocateWorkItem") == (PVOID)0x6001);
    CHECK(askAtRunTime(lookup, "IoQueueWorkItem") == (PVOID)0x6001);
    CHECK(askAtRunTime(lookup, "IoFreeWorkItem") == (PVOID)0x6001);
    CHECK(askAtRunTime(lookup, "IoSizeofWorkItem") == (PVOID)0x600e);
    CHECK(askAtRunTime(lookup, "IoInitializeWorkItem") == (PVOID)0x600f);
    CHECK(askAtRunTime(lookup, "IoUninitializeWorkItem") == (PVOID)0x6010);
    CHECK(askAtRunTime(lookup, "IoQueueWorkItemEx") == (PVOID)0x6003);
    CHECK(askAtRunTime(lookup, "IoTryQueueWorkItem") == (PVOID)0x6011);
    nativeWorkSize = 1;
    CHECK(askAtRunTime(lookup, "IoAllocateWorkItem") == (PVOID)0x1302);
    CHECK(askAtRunTime(lookup, "IoQueueWorkItem") == (PVOID)0x1302);
    CHECK(askAtRunTime(lookup, "IoFreeWorkItem") == (PVOID)0x1302);
    CHECK(askAtRunTime(lookup, "IoSizeofWorkItem") == (PVOID)0x1302);
    CHECK(askAtRunTime(lookup, "IoInitializeWorkItem") == (PVOID)0x1302);
    CHECK(askAtRunTime(lookup, "IoUninitializeWorkItem") == (PVOID)0x1302);
    CHECK(askAtRunTime(lookup, "IoQueueWorkItemEx") == (PVOID)0x1302);
    nativeWorkSize = 0;
}

/* An image stays mapped, and the backend with it, until the last portable
 * item whose routine lies in it has run (record 0088). */
/* The driver objects the image holds reference (no other object is referenced). */
static long objectRefs;
static PVOID objectLast;

VOID ObReferenceObject(PVOID object)
{
    ++objectRefs;
    objectLast = object;
}

VOID ObDereferenceObject(PVOID object)
{
    CHECK(objectRefs > 0 && object == objectLast);
    --objectRefs;
}

static void drainCases(void)
{
    DRIVER_OBJECT spare;
    WK120_STATE *kept, *spareState;
    PVOID hold, again;

    puts("an_adopted_image_stays_until_its_queued_work_items_have_run");
    fresh(); optData[0] = 2; targetUnload = targetUnloadFn;
    memset(&spare, 0, sizeof(spare));
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(DriverEntry(&spare, &path) == STATUS_SUCCESS);
    kept = Wk120Get(&object);
    spareState = Wk120Get(&spare);
    assert(kept && spareState && object.DriverUnload && spare.DriverUnload);
    CHECK(holdHook && releaseHook && backendStarts == 1);
    /* a routine outside both images holds only the list's head, the image
     * loaded last */
    hold = queueAt(&backendStarts);
    CHECK(hold == spareState && objectRefs == 1 && objectLast == &spare);
    CHECK(spareState->holds == 1 && !kept->holds);
    runQueued(hold, &spare);
    CHECK(!objectRefs && !spareState->holds && spareState->image && kept->image);
    hold = queueAt(kept->image + 0x10);
    CHECK(hold != NULL && objectRefs == 1 && objectLast == &object);
    spare.DriverUnload(&spare);
    CHECK(targetUnloadCalls == 1 && !spareState->image && !backendStops);
    object.DriverUnload(&object);
    CHECK(targetUnloadCalls == 2 && kept->image && !backendStops);
    /* the routine queues its item again: the image waits for that run too */
    again = kept->image ? queueAt(kept->image + 0x20) : NULL;
    CHECK(again != NULL && again == hold && objectRefs == 2);
    runQueued(hold, &object);
    CHECK(kept->image && !backendStops && objectRefs == 1);
    runQueued(again, &object);
    CHECK(!kept->image && backendStops == 1 && !Wk120BackendUsers && objectRefs == 0);
    destroyDriverObject(&spare);

    /* a routine outside every adopted image (another driver's, on another
     * driver's device): with no image listed the item is refused; with one,
     * that image holds the stub until it has run, past the last unload */
    idleLock = 1;
    CHECK(!queueAt(&backendStarts) && objectRefs == 0);
    idleLock = 0;
    fresh(); optData[0] = 2; targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    kept = Wk120Get(&object);
    assert(kept && object.DriverUnload);
    hold = queueAt(&backendStarts);
    CHECK(hold == kept && objectRefs == 1 && objectLast == &object);
    object.DriverUnload(&object);
    CHECK(kept->image && !backendStops);
    runQueued(hold, &object);
    CHECK(!kept->image && backendStops == 1 && !Wk120BackendUsers && objectRefs == 0);

    /* a DriverEntry that queued an item and failed: the image waits for it */
    fresh(); optData[0] = 2; targetStatus = STATUS_UNSUCCESSFUL;
    entryQueues = 1;
    entryHold = NULL;
    CHECK(DriverEntry(&object, &path) == STATUS_UNSUCCESSFUL);
    kept = Wk120Get(&object);
    CHECK(entryHold != NULL && kept && kept->image && !backendStops && objectRefs == 1);
    runQueued(entryHold, &object);
    CHECK(kept && !kept->image && backendStops == 1 && !Wk120BackendUsers && objectRefs == 0);
    entryQueues = 0;

    /* with nothing queued, a failed DriverEntry lets both go at once */
    fresh(); optData[0] = 2; targetStatus = STATUS_UNSUCCESSFUL;
    CHECK(DriverEntry(&object, &path) == STATUS_UNSUCCESSFUL);
    kept = Wk120Get(&object);
    CHECK(kept && !kept->image && backendStops == 1 && !Wk120BackendUsers);
    targetStatus = STATUS_SUCCESS;
}

static void wdm600Cases(void)
{
    WKPB_RESOLVER r[WK120_RESOLVERS];
    DRIVER_OBJECT other = {0};
    UNICODE_STRING query;
    PVOID (NTAPI *lookup)(PUNICODE_STRING);
    BOOLEAN (NTAPI *version)(UCHAR, UCHAR);
    unsigned n;
    int before = allocations;

    puts("level_2_keeps_level_1_services_and_binds_6_00_versions_first");
    step3SingleImport("EtwRegister", 0, 0);
    step3SingleImport("EtwRegister", 0x120, 0);
    step3SingleImport("EtwRegister", 0x600, 0x6003);
    step3SingleImport("IoConnectInterruptEx", 0x600, 0x6001);
    step3SingleImport("IoAllocateWorkItem", 0x600, 0x6001);
    step3SingleImport("IoQueueWorkItem", 0x600, 0x6001);
    step3SingleImport("IoFreeWorkItem", 0x600, 0x6001);
    step3SingleImport("IoQueueWorkItemEx", 0x600, 0x6003);
    step3SingleImport("IoAllocateWorkItem", 0x120, 0x1302);
    step3SingleImport("IoQueueWorkItem", 0x120, 0x1302);
    step3SingleImport("IoFreeWorkItem", 0x120, 0x1302);
    nativeWorkSize = 1;
    step3SingleImport("IoAllocateWorkItem", 0x600, 0x1302);
    step3SingleImport("IoQueueWorkItem", 0x600, 0x1302);
    step3SingleImport("IoFreeWorkItem", 0x600, 0x1302);
    step3SingleImport("IoSizeofWorkItem", 0x600, 0x1302);
    step3SingleImport("IoQueueWorkItemEx", 0x600, 0x1302);
    nativeWorkSize = 0;
    step3SingleImport("KeAreApcsDisabled", 0x120, 0x9111);
    step3SingleImport("KeAreApcsDisabled", 0x600, 0x6009);
    step3SingleImport("KeAreAllApcsDisabled", 0x600, 0x600a);
    step3SingleImport("KeEnterGuardedRegion", 0x600, 0x600b);
    step3SingleImport("KeLeaveGuardedRegion", 0x600, 0x600c);
    step3SingleImport("KeFlushQueuedDpcs", 0x600, 0x600d);
    nativeApcQuery = 1;
    step3SingleImport("KeAreApcsDisabled", 0x600, 0x1301);
    nativeApcQuery = 0;
    step3SingleImport("CmRegisterCallback", 0x600, 0x9101);
    step3SingleImport("RtlHashUnicodeString", 0x600, 0x9002);
    step3SingleImport("DbgPrint", 0x600, 0x1300);
    step3SingleImport("IoStartPacket", 0x600, 0x8002);
    step3SingleImport("RtlGetVersion", 0x600, 0x6006);
    step3SingleImport("RtlVerifyVersionInfo", 0x600, 0x6007);
    step3SingleImport("PsGetVersion", 0x600, 0x6008);
    step3SingleImport("RtlIsNtDdiVersionAvailable", 0x600, 0x6004);
    step3SingleImport("RtlIsServicePackVersionInstalled", 0x600, 0x6005);
    n = Wk120Resolvers(r, 0x600);
    version = (BOOLEAN (NTAPI *)(UCHAR, UCHAR))resolve(r, n, "ntoskrnl.exe", "IoIsWdmVersionAvailable", 0);
    CHECK(version && version(6, 0) && !version(6, 1) && version(1, 0x20));
    lookup = (PVOID (NTAPI *)(PUNICODE_STRING))resolve(r, n, "ntoskrnl.exe", "MmGetSystemRoutineAddress", 0);
    CHECK(lookup == Wk120GetRoutine600);
    RtlInitUnicodeString(&query, L"PsGetVersion");
    CHECK(lookup && lookup(&query) == (PVOID)0x6008);
    RtlInitUnicodeString(&query, L"KeSetTimerEx");
    CHECK(lookup && lookup(&query) == (PVOID)0x9109);
    if (lookup) workItemLookupCases(lookup);
    /* KeAreApcsDisabled: the run-time lookup and a static import get one
     * address, the system's when it exports one, else the 6.00 form. */
    RtlInitUnicodeString(&query, L"KeAreApcsDisabled");
    for (nativeApcQuery = 0; nativeApcQuery < 2; ++nativeApcQuery) {
        PVOID bound = resolve(r, n, "ntoskrnl.exe", "KeAreApcsDisabled", 0);
        CHECK(bound && lookup && lookup(&query) == bound);
        CHECK(nativeApcQuery ? bound == (PVOID)0x1301 : bound != (PVOID)0x1301);
    }
    nativeApcQuery = 0;
    CHECK(resolve(r, n, "hal.dll", "EtwRegister", 0) == NULL);

    fresh(); optData[0] = 2;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(setOptionsArg == 1 && bindCount == 6 && bindOption && targetCalls == 1 && backendStarts == 1);
    CHECK(DriverEntry(&other, &path) == STATUS_SUCCESS && backendStarts == 1);
    freeMapping(Wk120Get(&object));
    CHECK(!backendStops);
    freeMapping(Wk120Get(&other));
    CHECK(backendStops == 1 && !Wk120BackendUsers && !allocations);

    fresh(); optData[0] = 2; InitSafeBootMode = 1;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(setOptionsArg == 0 && bindCount == 3 && !bindOption && !backendStarts);
    dropMapping();

    fresh(); optData[0] = 2; backendReady = 0;
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!imageBuffer && !targetCalls && backendStarts == 1 && backendStops == 1);
    CHECK(strstr(lastDbg, "load refused") != NULL);

    fresh(); optData[0] = 2; supplementFrozen = 1;
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!imageBuffer && !targetCalls && !backendStarts);

    fresh(); optData[0] = 2; bindResult = WKPB_UNRESOLVED;
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(!imageBuffer && !targetCalls && backendStarts == 1 && backendStops == 1);
    CHECK(allocations == before);
    drainCases();
    CHECK(allocations == before);
}
#endif

static void initializeFailureCases(void)
{
    int before = allocations;
    puts("initialize_failure_ends_driver_entry_with_nothing_mapped");
    fresh();
    initStatus = STATUS_UNSUCCESSFUL;
    CHECK(DriverEntry(&object, &path) == STATUS_UNSUCCESSFUL);
    CHECK(registryOpened == 0 && allocations == before && imageBuffer == NULL);
    CHECK(setLookupSeq && setLookupSeq < setOptionsSeq && setOptionsSeq < initSeq);
}
#endif

static void bindRefusedCases(void)
{
    int before = allocations;
    puts("a_name_no_resolver_answers_is_refused_naming_it");
    fresh();
    bindResult = WKPB_UNRESOLVED;
    strcpy(bindModule, "ntoskrnl.exe");
    strcpy(bindName, "NoneName");
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(strstr(lastDbg, "NoneName") != NULL && strstr(lastDbg, "ntoskrnl.exe") != NULL);
    CHECK(allocations == before && imageBuffer == NULL);

#ifdef WK_WDF_NATIVE_ROUTE
    fresh();
    bindResult = WKPB_UNRESOLVED;
    testExportStatus = STATUS_OBJECT_NAME_NOT_FOUND;
    CHECK(DriverEntry(&object, &path) == testExportStatus);
    CHECK(allocations == before && imageBuffer == NULL);

    fresh();
    bindResult = WKPB_UNRESOLVED;
    testExportStatus = STATUS_SUCCESS;
    testRouteStatus = STATUS_INVALID_PARAMETER;
    CHECK(DriverEntry(&object, &path) == testRouteStatus);
    CHECK(allocations == before && imageBuffer == NULL);
    testRouteStatus = STATUS_SUCCESS;
#endif
}

static void targetFailureCases(void)
{
    int before = allocations;
    puts("target_driver_entry_failure_frees_the_mapping");
    fresh();
    targetStatus = STATUS_UNSUCCESSFUL;
#ifdef WKW120_9X
    bindKsNames[0] = "KsInitializeDriver";
#endif
    CHECK(DriverEntry(&object, &path) == STATUS_UNSUCCESSFUL);
#ifdef WKW120_9X
    CHECK(activeLeases == 0);
#endif
    CHECK(allocations == before && imageBuffer == NULL);
    CHECK(object.DriverUnload == NULL);
}

static void unloadCases(void)
{
    int before = allocations;
    puts("unload_wrap_calls_the_target_then_frees_the_mapping");
    fresh();
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(object.DriverUnload != NULL && object.DriverUnload != targetUnloadFn);
    CHECK(imageBuffer != NULL && targetUnloadCalls == 0);
    object.DriverUnload(&object);
    CHECK(targetUnloadCalls == 1 && imageBuffer == NULL);
    /* A NULL unload stays NULL and the mapping is kept. */
    fresh();
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(object.DriverUnload == NULL && imageBuffer != NULL);
    CHECK(allocations != before);       /* the mapping is still held */
    ExFreePool(imageBuffer); imageBuffer = NULL;
    CHECK(allocations == before);
}

#ifndef WKW120_9X
static void restoreImageCases(void)
{
    WCHAR longName[WK_STUB_NAME_BYTES / sizeof(WCHAR) + 1];
    unsigned i;
    int logs;

    puts("unload_preserves_the_adopted_image_registry_value");
    for (i = 0; i < 5; ++i) {
        fresh();
        targetUnload = targetUnloadFn;
        CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
        if (i == 1 || i == 4) deleteParameters = 1;
        if (i == 2) imagePresent = 0;
        if (i == 3) registryImage = L"other.sys";
        if (i == 4) failCreate = 1;
        RtlInitUnicodeString(&path, L"\\Registry\\Unrelated");
        logs = dbgCalls;
        object.DriverUnload(&object);
        CHECK(targetUnloadCalls == 1 && !imageBuffer);
        /* i == 3: a value rewritten since the load is kept, not reverted */
        CHECK(creates == (i != 0 && i != 3));
        CHECK(writes == (i == 1 || i == 2));
        CHECK(dbgCalls == logs + (i != 0 && i != 3));
        if (writes) {
            CHECK(parametersPresent && imagePresent && !wcscmp(writtenImage, imageName));
            CHECK(strstr(lastDbg, "restored Parameters") != NULL);
        }
        if (failCreate) CHECK(strstr(lastDbg, "could not restore Parameters") != NULL);
    }

    fresh();
    for (i = 0; i < sizeof(longName) / sizeof(longName[0]) - 2; ++i) longName[i] = L'a';
    longName[i] = 0;
    registryImage = longName;
    targetUnload = targetUnloadFn;
    deleteParameters = 1;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    object.DriverUnload(&object);
    CHECK(writes == 1 && !memcmp(writtenImage, longName, sizeof(writtenImage)));

    fresh();
    longName[i] = L'a';
    longName[i + 1] = 0;
    registryImage = longName;
    CHECK(!NT_SUCCESS(DriverEntry(&object, &path)));
    CHECK(!imageBuffer && !targetCalls && !writes);
}
#endif

static void twoDriverObjectsCases(void)
{
    DRIVER_OBJECT other;
    int before = allocations;
    puts("two_driver_objects_keep_their_state_apart");
    fresh();
#ifdef WKW120_9X
    bindKsNames[0] = "KsInitializeDriver";
#endif
    targetUnload = targetUnloadFn;
    memset(&other, 0, sizeof(other));
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(DriverEntry(&other, &path) == STATUS_SUCCESS);
    /* Both share the stub's unload; each keeps its own extension and mapping. */
    CHECK(object.DriverUnload != NULL && other.DriverUnload == object.DriverUnload);
    CHECK(IoGetDriverObjectExtension(&object, &Wk120ExtensionId) !=
          IoGetDriverObjectExtension(&other, &Wk120ExtensionId));
    CHECK(allocations == before + 2);
#if defined(WKW120_9X) && defined(WK_AVS_QEMU_KS_START)
    CHECK(activeLeases == 2);
#endif
    /* Unloading one leaves the other's mapping in place. */
    other.DriverUnload(&other);
    CHECK(allocations == before + 1);
#if defined(WKW120_9X) && defined(WK_AVS_QEMU_KS_START)
    CHECK(activeLeases == 1);
#endif
    object.DriverUnload(&object);
    CHECK(allocations == before);
#ifdef WKW120_9X
    CHECK(activeLeases == 0);
#endif
}

#ifndef WKW120_9X
/* Two adopted drivers sharing one supplement: the second binds by the
 * setting the supplement froze at the first's load, whatever the registry
 * says by then, both ways. */
static void frozenOptionCases(void)
{
    DRIVER_OBJECT other;
    puts("a_later_load_binds_by_the_supplements_frozen_option");
    fresh();                                /* the option on at the first load */
    targetUnload = targetUnloadFn;
    memset(&other, 0, sizeof(other));
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && supplementFrozen == 2 && bindOption);
    optData[0] = 0;                         /* turned off before the second */
    CHECK(DriverEntry(&other, &path) == STATUS_SUCCESS && setOptionsArg == 0);
    CHECK(bindCount == 4 && bindOption);    /* still in force: bound */
    other.DriverUnload(&other);
    object.DriverUnload(&object);
    destroyDriverObject(&other);
    destroyDriverObject(&object);
    fresh();                                /* the option off at the first load */
    targetUnload = targetUnloadFn;
    optData[0] = 0;
    memset(&other, 0, sizeof(other));
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && supplementFrozen == 1 && !bindOption);
    optData[0] = 1;                         /* turned on before the second */
    CHECK(DriverEntry(&other, &path) == STATUS_SUCCESS && setOptionsArg == 1);
    CHECK(bindCount == 3 && !bindOption);   /* not in force: not bound */
    other.DriverUnload(&other);
    object.DriverUnload(&object);
    destroyDriverObject(&other);
    destroyDriverObject(&object);
}
#endif

static void reloadCases(void)
{
    puts("a_later_start_maps_afresh");
    fresh();
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    object.DriverUnload(&object);
    destroyDriverObject(&object);        /* the system destroys the driver object */
    targetCalls = 0;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(targetCalls == 1 && imageBuffer != NULL);
    object.DriverUnload(&object);
    CHECK(imageBuffer == NULL);
}

#ifdef WKW120_AVS
/* Private binding takes one pass where an image importing KS binds the
 * private group alone (the 98 family without the qualification KS start),
 * else a native pass that misses and the private pass. */
#if defined(WKW120_9X) && !defined(WK_AVS_QEMU_KS_START)
#define REBIND_PASSES 1
#else
#define REBIND_PASSES 2
#endif
#ifndef WKW120_9X
static PVOID systemKsAddress(const char *name)
{
    unsigned long i;
    for (i = 0; i < Wk120SystemKsCount; ++i)
        if (!strcmp(name, Wk120SystemKs[i].Name)) return Wk120SystemKs[i].Address;
    return NULL;
}
#endif

static void avsAdditionalRebindCases(void)
{
    unsigned i;
#ifdef WKW120_9X
    const unsigned count = AVS_REBIND_COUNT;
#else
    const unsigned count = AVS_LEGACY_REBIND_COUNT;
#endif
    for (i = 0; i < count; ++i) {
#ifndef WKW120_9X
        PVOID native = systemKsAddress(avsRebindNames[i]);
        if (native) {
            /* The system KS of this fixture exports the name: the group is
             * complete and stays native, Safe Mode or not. */
            fresh();
            bindKsNames[0] = avsRebindNames[i];
            bindKsNames[1] = "KsInitializeDriver";
            targetUnload = targetUnloadFn;
            CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && avsBinds == 1 && targetCalls == 1);
            CHECK(boundKs[0] == native && boundKs[1] == (PVOID)0x1101);
            if (imageBuffer) object.DriverUnload(&object);
            CHECK(!imageBuffer);

            fresh();
            bindKsNames[0] = "KsInitializeDriver";
            bindKsNames[1] = avsRebindNames[i];
            InitSafeBootMode = 1;
            targetUnload = targetUnloadFn;
            CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && avsBinds == 1 && targetCalls == 1);
            CHECK(boundKs[0] == (PVOID)0x1101 && boundKs[1] == native);
            if (imageBuffer) object.DriverUnload(&object);
            CHECK(!imageBuffer);
            continue;
        }
#endif
        fresh();
        bindKsNames[0] = avsRebindNames[i];
        bindKsNames[1] = "KsInitializeDriver";
        targetUnload = targetUnloadFn;
        CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && avsBinds == REBIND_PASSES && targetCalls == 1);
        CHECK(boundKs[0] == rebindAddress(avsRebindNames[i]) && boundKs[1] == (PVOID)0x2201);
        if (imageBuffer) object.DriverUnload(&object);
        CHECK(!imageBuffer);

        fresh();
        bindKsNames[0] = "KsInitializeDriver";
        bindKsNames[1] = avsRebindNames[i];
#ifdef WKW120_9X
        indeterminateKs = 1;
#else
        InitSafeBootMode = 1;
#endif
#if defined(WKW120_9X) && !defined(WK_AVS_QEMU_KS_START)
        /* An image importing KS binds the private group alone (the adopted
         * driver's KS initializer and queue need one provider), so KS.SYS's
         * indeterminate answer is never asked and nothing falls back. */
        targetUnload = targetUnloadFn;
        CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && avsBinds == 1 && targetCalls == 1);
        CHECK(boundKs[0] == (PVOID)0x2201 && boundKs[1] == rebindAddress(avsRebindNames[i]));
        if (imageBuffer) object.DriverUnload(&object);
        CHECK(!imageBuffer && !activeLeases);
#else
        CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 1);
        CHECK(!imageBuffer && !targetCalls && strstr(lastDbg, avsRebindNames[i]));
#ifdef WKW120_9X
        CHECK(!activeLeases);
#endif
#endif
    }
    puts("additional KS names rebind privately after a miss and refuse unsafe fallback");
}

static void avsGroupCases(void)
{
#if defined(WKW120_9X) && !defined(WK_AVS_QEMU_KS_START)
    puts("98-family adoption requires an owned KS initializer and queue");
    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsGenerateEvent";
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && avsBinds == 1 && targetCalls == 1);
    CHECK(boundKs[0] == (PVOID)0x2201 && boundKs[1] == (PVOID)0x2202 && !activeLeases);
    if (object.DriverUnload) object.DriverUnload(&object);
    CHECK(targetUnloadCalls == 1 && !imageBuffer && !unloadLeases);

    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsGetParent";
    bindKsNames[2] = "KsCreatePin";
    indeterminateKs = 2; /* KsGetParent indeterminate, KsCreatePin absent from KS.SYS */
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && avsBinds == 1 && targetCalls == 1);
    CHECK(boundKs[0] == (PVOID)0x2201 && boundKs[1] == (PVOID)0x2203 &&
          boundKs[2] == rebindAddress("KsCreatePin"));
    if (object.DriverUnload) object.DriverUnload(&object);
    CHECK(targetUnloadCalls == 1 && !imageBuffer && !activeLeases);

    fresh();
    bindKsNames[0] = "KsGenerateEvent";
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 1);
    CHECK(!targetCalls && !imageBuffer && !activeLeases && strstr(lastDbg, "KsInitializeDriver"));

    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsUnknown";
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 1);
    CHECK(!targetCalls && !imageBuffer && !activeLeases && strstr(lastDbg, "KsUnknown"));

    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "WkAvsFixtureStartOps";
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 1);
    CHECK(!targetCalls && !imageBuffer && !activeLeases && strstr(lastDbg, "WkAvsFixtureStartOps"));

    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindResult = WKPB_UNRESOLVED;
    strcpy(bindModule, "ks.sys");
    bindOrdinal = 12;
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 1);
    CHECK(!targetCalls && !imageBuffer && !activeLeases);
#else
    puts("a complete native KS group stays native, a partial one binds privately or refuses");
    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsGenerateEvent";
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && avsBinds == 1 && targetCalls == 1);
#if defined(WKW120_9X) && defined(WK_AVS_QEMU_KS_START)
    CHECK(boundKs[0] == (PVOID)Wk120FixtureInitialize && Wk120NativeInitialize == (WK120_KS_INITIALIZE)0x1101);
#else
    CHECK(boundKs[0] == (PVOID)0x1101);
#endif
    CHECK(boundKs[1] == (PVOID)0x1102);
    object.DriverUnload(&object);
    CHECK(targetUnloadCalls == 1 && !imageBuffer);
#ifdef WKW120_9X
    CHECK(unloadLeases == 2 && activeLeases == 0);
#endif

#ifdef WKW120_9X
    puts("an absent native KS module binds the entire private AVStream group");
    fresh();
    absentKs = 1;
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsGenerateEvent";
    bindKsNames[2] = "KsGetParent";
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && avsBinds == 2 && targetCalls == 1);
    CHECK(privateBinds == 1 && !activeLeases);
    CHECK(boundKs[0] == (PVOID)0x2201 && boundKs[1] == (PVOID)0x2202 && boundKs[2] == (PVOID)0x2203);
    if (imageBuffer) object.DriverUnload(&object);
    CHECK(targetUnloadCalls == 1 && !imageBuffer && !unloadLeases);
#endif

    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsGenerateEvent";
    bindKsNames[2] = "KsGetParent";
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && avsBinds == 2 && targetCalls == 1);
    CHECK(boundKs[0] == (PVOID)0x2201 && boundKs[1] == (PVOID)0x2202 && boundKs[2] == (PVOID)0x2203);
    object.DriverUnload(&object);
    CHECK(targetUnloadCalls == 1 && !imageBuffer);
#ifdef WKW120_9X
    CHECK(unloadLeases == 2 && activeLeases == 0);
#endif

    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsGetParent";
    bindKsNames[2] = "KsUnknown";
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 2);
    CHECK(!targetCalls && !imageBuffer && strstr(lastDbg, "KsUnknown"));

#ifndef WKW120_9X
    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsCreatePin";
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && avsBinds == 1 && targetCalls == 1);
    CHECK(boundKs[0] == (PVOID)0x1101 && boundKs[1] == (PVOID)0x1104);
    object.DriverUnload(&object);
    CHECK(targetUnloadCalls == 1 && !imageBuffer);
#endif

    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsCreatePin";
    bindKsNames[2] = "KsGetParent";
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && avsBinds == 2 && targetCalls == 1);
    CHECK(boundKs[0] == (PVOID)0x2201 && boundKs[1] == rebindAddress("KsCreatePin") &&
          boundKs[2] == (PVOID)0x2203);
    object.DriverUnload(&object);
    CHECK(targetUnloadCalls == 1 && !imageBuffer);

    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsGetParent";
    bindKsNames[2] = "WkAvsFixtureStartOps";
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 2);
    CHECK(!targetCalls && !imageBuffer && strstr(lastDbg, "WkAvsFixtureStartOps"));

    fresh();
    bindKsNames[0] = "KsGetParent";
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 2);
    CHECK(!targetCalls && !imageBuffer && strstr(lastDbg, "KsInitializeDriver"));

    fresh();
#ifdef WKW120_9X
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsGetParent";
    indeterminateKs = 1;
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 1);
    CHECK(!targetCalls && !imageBuffer && activeLeases == 0 && strstr(lastDbg, "KsGetParent"));
#else
    bindKsNames[0] = "KsGetParent";
    InitSafeBootMode = 1;
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 1);
    CHECK(!targetCalls && !imageBuffer && !bindOption);
#endif

    fresh();
    bindResult = WKPB_UNRESOLVED;
    strcpy(bindModule, "ks.sys");
    bindOrdinal = 12;
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && avsBinds == 1);
    CHECK(!targetCalls && !imageBuffer);
#endif
}
#endif

#ifdef WKW120_9X
static void adoptedScopedCases(void)
{
    fresh();
    targetUnload = targetUnloadFn;
    boundDelay = boundSpin = NULL;
    bindScoped = 1;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && avsBinds == 1 && targetCalls == 1);
    CHECK(boundDelay == (PVOID)0x1201 && boundSpin == (PVOID)0x1202);
    bindScoped = 0;
    if (object.DriverUnload)
        object.DriverUnload(&object);
    CHECK(!imageBuffer && !activeLeases);
}

static void ioGroupCases(void)
{
    fresh();
    targetUnload = targetUnloadFn;
    bindFamilyNames[0] = "IoAllocateErrorLogEntry";
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && targetCalls == 1);
    CHECK(nativeFamilyCalls == 1 && privateFamilyCalls == 0 && boundFamily[0] == (PVOID)0x3302);
    object.DriverUnload(&object);

    fresh();
    targetUnload = targetUnloadFn;
    bindFamilyNames[0] = "IoAllocateErrorLogEntry";
    bindFamilyNames[1] = "IoWriteErrorLogEntry";
    bindFamilyNames[2] = "IoFreeErrorLogEntry";
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && targetCalls == 1);
    CHECK(nativeFamilyCalls == 0 && privateFamilyCalls == 3);
    CHECK(boundFamily[0] == (PVOID)0x3301 && boundFamily[1] == (PVOID)0x3301 &&
          boundFamily[2] == (PVOID)0x3301);
    object.DriverUnload(&object);

    fresh();
    bindFamilyNames[0] = "IoAllocateErrorLogEntry";
    bindFamilyNames[1] = "IoFreeErrorLogEntry";
    bindFamilyNames[2] = "MmGetSystemRoutineAddress";
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD && !targetCalls);
    CHECK(!imageBuffer && !nativeFamilyCalls && !privateFamilyCalls);
}

static DEVICE_OBJECT nativeDevice = { &object };
static IRP nativeIrp;

/* The native PnP wrappers trace each call first in a qualification-trace
 * image; without the trace (a release image, whatever the host test defines)
 * the adopted driver's own routines are called. Keyed to the image's own
 * defines, not to the stub's macro, so a stub that wraps them in a release
 * image fails here. */
#if defined(WKW120_9X) && defined(WK_AVS_QEMU_TRACE)
#define NATIVE_TRACED 1
#else
#define NATIVE_TRACED 0
#endif

static NTSTATUS fakeNativeAdd(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    CHECK(driver == &object && pdo == &nativeDevice && addTraces == NATIVE_TRACED);
    return STATUS_UNSUCCESSFUL;
}

static NTSTATUS fakeNativePnp(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(device == &nativeDevice && irp == &nativeIrp && startTraces == NATIVE_TRACED);
    if (irp->MinorFunction == IRP_MN_SURPRISE_REMOVAL)
        CHECK(surpriseTraces == NATIVE_TRACED && removeTraces == 0);
    if (irp->MinorFunction == IRP_MN_REMOVE_DEVICE)
        CHECK(surpriseTraces == NATIVE_TRACED && removeTraces == NATIVE_TRACED);
    return irp->MinorFunction == IRP_MN_START_DEVICE ? 0x103 : STATUS_UNSUCCESSFUL;
}

#ifdef WK_AVS_QEMU_KS_START
static int ksLockCalls;
static int caller, otherCaller;
static PVOID currentThread = &caller;
static KSDEVICE nativeKsDevice, otherKsDevice;
static const KSDEVICE_DESCRIPTOR *nativeDescriptor;

static PVOID NTAPI fakeCurrentThread(VOID) { return currentThread; }
static VOID NTAPI fakeInitializeLock(PKSPIN_LOCK lock) { *lock = 0; }

static KIRQL FASTCALL fakeAcquireLock(PKSPIN_LOCK lock)
{
    CHECK(!*lock);
    *lock = 1;
    return 0;
}

static VOID FASTCALL fakeReleaseLock(PKSPIN_LOCK lock, KIRQL old)
{
    CHECK(*lock && !old);
    *lock = 0;
}

static PVOID WK_CDECL fakeStartOps(const char *name)
{
    static const WK_AVS_START_OPS ops = {
        fakeCurrentThread, fakeInitializeLock, fakeAcquireLock, fakeReleaseLock
    };
    return !strcmp(name, "WkAvsFixtureStartOps") ? (PVOID)&ops : NULL;
}

static VOID __stdcall fakeKsLock(PKSDEVICE device)
{
    CHECK(device == &nativeKsDevice || device == &otherKsDevice);
    ++ksLockCalls;
}

static NTSTATUS NTAPI fakeKsInitialize(PDRIVER_OBJECT driver, PUNICODE_STRING registry,
                                      const KSDEVICE_DESCRIPTOR *descriptor)
{
    CHECK(driver == &object && registry == &path);
    nativeDescriptor = descriptor;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI fakeKsStart(PKSDEVICE device, PIRP irp,
                                 PCM_RESOURCE_LIST translated, PCM_RESOURCE_LIST untranslated)
{
    CHECK(device == &nativeKsDevice && irp == &nativeIrp);
    CHECK(translated == &object && untranslated == &nativeDevice);
    Wk120TraceAcquire(device);
    Wk120TraceAcquire(&otherKsDevice);
    Wk120TraceRelease(&otherKsDevice);
    currentThread = &otherCaller;
    Wk120TraceAcquire(device);
    Wk120TraceRelease(device);
    currentThread = &caller;
    Wk120TraceRelease(device);
    return STATUS_UNSUCCESSFUL;
}

static int targetRemoves;

static VOID NTAPI fakeKsRemove(PKSDEVICE device, PIRP irp)
{
    CHECK(device == &nativeKsDevice && irp == &nativeIrp);
    CHECK(irp->MinorFunction == IRP_MN_REMOVE_DEVICE && removeCallbacks == 1 && !removeReturns);
    ++targetRemoves;
}

static NTSTATUS fakeKsRemovePnp(PDEVICE_OBJECT device, PIRP irp)
{
    CHECK(device == &nativeDevice && irp == &nativeIrp);
    CHECK(irp->MinorFunction == IRP_MN_REMOVE_DEVICE && !surpriseTraces && removeTraces == 1);
    nativeDescriptor->Dispatch->Remove(&nativeKsDevice, irp);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI fakeKsQuery(PKSDEVICE device, PIRP irp)
{
    (void)device;
    (void)irp;
    return STATUS_NOT_SUPPORTED;
}

static NTSTATUS __stdcall fakeKsFactory(PDEVICE_OBJECT device, const VOID *descriptor,
    PWSTR reference, PVOID security, ULONG flags, WK120_KS_FACTORY_POWER sleep,
    WK120_KS_FACTORY_POWER wake, PVOID *factory)
{
    CHECK(device == &nativeDevice && descriptor == &nativeIrp && reference == imageName);
    CHECK(security == &object && flags == 9 && !sleep && !wake);
    *factory = device;
    return STATUS_UNSUCCESSFUL;
}

static void nativeKsTraceCases(void)
{
    KSDEVICE_DISPATCH dispatch = { .Start = fakeKsStart, .Remove = fakeKsRemove };
    KSDEVICE_DESCRIPTOR descriptor = { .Dispatch = &dispatch };
    WK_AVS_9X_API provider = { .PrivateKs = fakeStartOps, .Log = log9x };
    size_t legacyBytes = offsetof(KSDEVICE_DISPATCH, QueryInterface);
    void *legacyDispatch = malloc(legacyBytes);
    WK120_STATE *state;
    WK120_KS_DEVICE_LOCK lock;
    WK120_KS_INITIALIZE initialize;
    WK120_KS_FACTORY create;
    PVOID factory = NULL;
    fresh();
    state = Wk120Alloc(&object);
    CHECK(state);
    state->api = &provider;
    nativeKsDevice.FunctionalDeviceObject = &nativeDevice;
    otherKsDevice.FunctionalDeviceObject = &nativeDevice;
    ksLockCalls = 0;
    lock = (WK120_KS_DEVICE_LOCK)Wk120NativeKsAddress("KS.SYS", "KsAcquireDevice", (PVOID)fakeKsLock);
    CHECK(lock == Wk120TraceAcquire);
    lock(&nativeKsDevice);
    lock = (WK120_KS_DEVICE_LOCK)Wk120NativeKsAddress("KS.SYS", "KsReleaseDevice", (PVOID)fakeKsLock);
    CHECK(lock == Wk120TraceRelease);
    lock(&nativeKsDevice);
    CHECK(ksLockCalls == 2);
    initialize = (WK120_KS_INITIALIZE)Wk120NativeKsAddress("KS.SYS", "KsInitializeDriver", (PVOID)fakeKsInitialize);
    CHECK(initialize(&object, &path, &descriptor) == STATUS_SUCCESS);
    CHECK(nativeDescriptor != &descriptor && nativeDescriptor->Dispatch != &dispatch);
    CHECK(nativeDescriptor->Dispatch->Start == Wk120FixtureStart && dispatch.Start == fakeKsStart);
    CHECK(nativeDescriptor->Dispatch->Remove == Wk120FixtureRemove && dispatch.Remove == fakeKsRemove);
    CHECK(nativeDescriptor->Dispatch->Start(&nativeKsDevice, &nativeIrp, &object, &nativeDevice) == STATUS_UNSUCCESSFUL);
    CHECK(ksLockCalls == 6 && !Wk120Get(&object)->starts);
    Wk120TraceAcquire(&nativeKsDevice);
    Wk120TraceRelease(&nativeKsDevice);
    CHECK(ksLockCalls == 8);
    object.MajorFunction[IRP_MJ_PNP] = fakeKsRemovePnp;
    Wk120TraceNativePnp(&object, state);
    targetRemoves = removeTraces = removeCallbacks = removeReturns = 0;
    nativeIrp.MinorFunction = IRP_MN_REMOVE_DEVICE;
    CHECK(object.MajorFunction[IRP_MJ_PNP](&nativeDevice, &nativeIrp) == STATUS_SUCCESS);
    CHECK(removeTraces == 1 && removeCallbacks == 1 && removeReturns == 1 && targetRemoves == 1);
    if (legacyDispatch) {
        memcpy(legacyDispatch, &dispatch, legacyBytes);
        descriptor.Dispatch = legacyDispatch;
        Wk120Get(&object)->dispatch.QueryInterface = fakeKsQuery;
        CHECK(initialize(&object, &path, &descriptor) == STATUS_SUCCESS &&
              !nativeDescriptor->Dispatch->QueryInterface);
        free(legacyDispatch);
        descriptor.Dispatch = &dispatch;
    } else CHECK(legacyDispatch);
    descriptor.Version = KSDEVICE_DESCRIPTOR_VERSION_2;
    dispatch.QueryInterface = fakeKsQuery;
    CHECK(initialize(&object, &path, &descriptor) == STATUS_SUCCESS && nativeDescriptor != &descriptor);
    CHECK(nativeDescriptor->Version == KSDEVICE_DESCRIPTOR_VERSION_2);
    CHECK(nativeDescriptor->Dispatch->Start == Wk120FixtureStart);
    CHECK(nativeDescriptor->Dispatch->Remove == Wk120FixtureRemove);
    CHECK(nativeDescriptor->Dispatch->QueryInterface == fakeKsQuery);
    descriptor.Version++;
    CHECK(initialize(&object, &path, &descriptor) == STATUS_SUCCESS && nativeDescriptor == &descriptor);
    create = (WK120_KS_FACTORY)Wk120NativeKsAddress("KS.SYS", "KsCreateFilterFactory", (PVOID)fakeKsFactory);
    CHECK(create == Wk120TraceFactory);
    CHECK(create(&nativeDevice, &nativeIrp, imageName, &object, 9, NULL, NULL, &factory) == STATUS_UNSUCCESSFUL);
    CHECK(factory == &nativeDevice);
    CHECK(Wk120NativeKsAddress("hal.dll", "KsAcquireDevice", (PVOID)fakeKsLock) == (PVOID)fakeKsLock);
    CHECK(!Wk120NativeKsAddress("KS.SYS", "KsReleaseDevice", NULL));
    clearExtensions();
}
#endif

static void nativePnpCases(void)
{
#if !NATIVE_TRACED
    /* An image without the qualification trace keeps the adopted driver's own
     * AddDevice and PnP dispatch, and its native PnP prints nothing. */
    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    targetAdd = fakeNativeAdd;
    targetPnp = fakeNativePnp;
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(object.DriverExtension->AddDevice == fakeNativeAdd);
    CHECK(object.MajorFunction[IRP_MJ_PNP] == fakeNativePnp);
    CHECK(object.DriverExtension->AddDevice(&object, &nativeDevice) == STATUS_UNSUCCESSFUL);
    nativeIrp.MinorFunction = IRP_MN_START_DEVICE;
    CHECK(object.MajorFunction[IRP_MJ_PNP](&nativeDevice, &nativeIrp) == 0x103);
    nativeIrp.MinorFunction = IRP_MN_SURPRISE_REMOVAL;
    object.MajorFunction[IRP_MJ_PNP](&nativeDevice, &nativeIrp);
    nativeIrp.MinorFunction = IRP_MN_REMOVE_DEVICE;
    object.MajorFunction[IRP_MJ_PNP](&nativeDevice, &nativeIrp);
    CHECK(addTraces == 0 && startTraces == 0 && surpriseTraces == 0 && removeTraces == 0);
    object.DriverUnload(&object);
#else
    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    targetAdd = fakeNativeAdd;
    targetPnp = fakeNativePnp;
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(object.DriverExtension->AddDevice == Wk120NativeAddDevice);
    CHECK(object.DriverExtension->AddDevice(&object, &nativeDevice) == STATUS_UNSUCCESSFUL);
    CHECK(object.MajorFunction[IRP_MJ_PNP] == Wk120NativePnp);
    nativeIrp.MinorFunction = IRP_MN_START_DEVICE;
    CHECK(object.MajorFunction[IRP_MJ_PNP](&nativeDevice, &nativeIrp) == 0x103);
    nativeIrp.MinorFunction = 1;
    CHECK(object.MajorFunction[IRP_MJ_PNP](&nativeDevice, &nativeIrp) == STATUS_UNSUCCESSFUL);
    CHECK(surpriseTraces == 0 && removeTraces == 0);
    nativeIrp.MinorFunction = IRP_MN_SURPRISE_REMOVAL;
    CHECK(object.MajorFunction[IRP_MJ_PNP](&nativeDevice, &nativeIrp) == STATUS_UNSUCCESSFUL);
    nativeIrp.MinorFunction = IRP_MN_REMOVE_DEVICE;
    CHECK(object.MajorFunction[IRP_MJ_PNP](&nativeDevice, &nativeIrp) == STATUS_UNSUCCESSFUL);
    CHECK(addTraces == 1 && startTraces == 1 && surpriseTraces == 1 && removeTraces == 1);
    object.DriverUnload(&object);
#endif

    fresh();
    bindKsNames[0] = "KsInitializeDriver";
    bindKsNames[1] = "KsGetParent";
    targetAdd = fakeNativeAdd;
    targetPnp = fakeNativePnp;
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(object.DriverExtension->AddDevice == fakeNativeAdd);
    CHECK(object.MajorFunction[IRP_MJ_PNP] == fakeNativePnp);
    object.DriverUnload(&object);
}
#endif

#ifdef WKW120_KMDF
static void kmdfWmiCases(void)
{
    NTSTATUS (NTAPI *reg)(PDEVICE_OBJECT, ULONG);
    WK_WDF_SYSTEM_LOOKUP lookup;
    WK_WDF_BIND bind = {.IsKmdf = 1};
    UNICODE_STRING name;

    puts("wmi_callback_registration_at_level_600");
    fresh();
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS);
    CHECK(boundWmi == (PVOID)IoWMIRegistrationControl);
    dropMapping();
    fresh();
    optData[0] = 2;
    CHECK(DriverEntry(&object, &path) == STATUS_SUCCESS && setOptionsArg == 1);
    reg = (NTSTATUS (NTAPI *)(PDEVICE_OBJECT, ULONG))boundWmi;
    CHECK(reg == W120_IoWMIRegistrationControl);
    freeMapping(Wk120Get(&object));   /* the 6.00 load holds the backend */
    CHECK(!Wk120BackendUsers);
    if (reg != W120_IoWMIRegistrationControl) return;

    wmiCalls = 0;
    CHECK(reg(NULL, 0x80000001UL) == STATUS_SUCCESS);
    CHECK(reg(NULL, 0x80000002UL) == STATUS_SUCCESS);
    CHECK(reg(NULL, 0x80000004UL) == STATUS_SUCCESS);
    CHECK(wmiCalls == 0);
    CHECK(reg(&wmiDevice, 2) == STATUS_UNSUCCESSFUL);
    CHECK(wmiCalls == 1);

    lookup = (WK_WDF_SYSTEM_LOOKUP)Wk120KmdfOverride(&bind, "ntoskrnl.exe",
                                                      "MmGetSystemRoutineAddress", 0);
    CHECK(lookup != NULL);
    if (!lookup) return;
    RtlInitUnicodeString(&name, L"IoWMIRegistrationControl");
    CHECK(MmGetSystemRoutineAddress(&name) == (PVOID)IoWMIRegistrationControl);
    CHECK(lookup(&name) == (PVOID)reg);
    /* The rest is the 6.00 image's own run-time lookup: its version answers,
     * then the supplement's. */
    RtlInitUnicodeString(&name, L"RtlIsNtDdiVersionAvailable");
    CHECK(lookup(&name) == (PVOID)0x6004);
    RtlInitUnicodeString(&name, L"IoCreateDevice");
    CHECK(lookup(&name) == Wk120GetRoutine600(&name));
}
#endif

#ifdef WK_AVS_QEMU_WPP
static void fixtureWmiCases(void)
{
    WK120_WMI_REGISTER reg;
#ifdef WKW120_9X
    WK120_STATE state = {0};
    WK120_AVS_BIND bind = {0};
    state.api = WkAvs9xApi(WK_AVS_9X_ABI);
    bind.State = &state;
    reg = (WK120_WMI_REGISTER)native9x(&bind, "NTOSKRNL.EXE", "IoWMIRegistrationControl", 0);
#else
    reg = (WK120_WMI_REGISTER)kernelAddress(NULL, "NTOSKRNL.EXE", "IoWMIRegistrationControl", 0);
#endif
    CHECK(reg == Wk120FixtureWmiRegister);
    if (reg != Wk120FixtureWmiRegister) return;
    CHECK(reg(NULL, WK_WMI_FLAG_CALLBACK | 1) == STATUS_NOT_SUPPORTED);
    CHECK(reg(NULL, WK_WMI_FLAG_CALLBACK | 2) == STATUS_NOT_SUPPORTED);
    CHECK(wmiCalls == 0);
    CHECK(reg(&wmiDevice, 1) == STATUS_UNSUCCESSFUL);
    CHECK(wmiCalls == 1);
    CHECK(!Wk120FixtureWmiAddress("NTOSKRNL.EXE", "IoWMIRegistrationControl", NULL));
    CHECK(Wk120FixtureWmiAddress("hal.dll", "IoWMIRegistrationControl", (PVOID)fakeWmiRegister) ==
          (PVOID)fakeWmiRegister);
}
#endif

static void testOptInLevel(void)
{
    unsigned notes;
    CHECK(WkVerCapOptIn(1, 4, 4, 1, &notes) == 1 && !notes);
    CHECK(WkVerCapOptInLevel(1, 4, 4, 1, &notes) == 0x120 && !notes);
    CHECK(WkVerCapOptInLevel(1, 4, 4, 2, &notes) == 0x600 && !notes);
    CHECK(!WkVerCapOptIn(1, 4, 4, 2, &notes) && notes == WKVC_NOTE_NOT_UNDERSTOOD);
}

#ifdef WK_AVS_TRACE_TEST
static void imageProbeCases(void)
{
    enum { NO_BRIDGE, ABOVE_PASSIVE, NON_ASCII, PROBE_FAILED, PROBE_OK } scenario;
    WK120_STATE state = {0};
    UNICODE_STRING path;
    PUCHAR file;
    ULONG bytes;
    NTSTATUS openFailure = STATUS_SUCCESS;
    int before = allocations;
    RtlInitUnicodeString(&path, L"\\Registry\\Machine\\Adopted");
    state.abi = WK_AVS_9X_ABI;
    state.api = WkAvs9xApi(WK_AVS_9X_ABI);
    for (scenario = NO_BRIDGE; scenario <= PROBE_OK; ++scenario) {
        file = NULL;
        bytes = 0;
        zwImageOpens = imageProbeCalls = 0;
        openAttempts = 0;
        imageProbeAvailable = scenario != NO_BRIDGE;
        imageProbeIrql = scenario == ABOVE_PASSIVE;
        imageName[0] = scenario == NON_ASCII ? 0xe9 : L'a';
        imageProbeSuccess = scenario == PROBE_OK;
        CHECK(readImage(&path, &file, &bytes, NULL, &state, &openFailure) == STATUS_SUCCESS && file);
        CHECK(imageProbeCalls == (scenario == PROBE_FAILED || scenario == PROBE_OK));
        CHECK(zwImageOpens == (scenario != PROBE_OK));
        if (file) {
            if (scenario == PROBE_OK) CHECK(bytes == 4 && file[3] == 0x5a);
            else CHECK(bytes == fileSize && !memcmp(file, fileBytes, fileSize));
            ExFreePool(file);
        }
        CHECK(allocations == before);
    }
    imageName[0] = L'a';
    imageProbeAvailable = 0;
}
#endif

#ifdef WKW120_9X
static void imageDosCases(void)
{
    static const unsigned long states[] = { 0x10000000, 0x40000000, 0x50000000 };
    unsigned i;
    int scenario, early;
    NTSTATUS status;

    puts("DriverEntry routes early images exclusively to DOS");
    for (i = 0; i < sizeof(states) / sizeof(states[0]); ++i) {
        early = states[i] < 0x50000000;
        for (scenario = 0; scenario <= (early ? 4 : 0); ++scenario) {
            fresh();
            imageState = states[i];
            wcscpy(imageName, scenario == 3 ? L"toolongxx.sys" : L"adopted.sys");
            if (scenario == 4) imageName[0] = 0xe9;
            dosMode = scenario;
            dosImageCalls = zwImageOpens = 0;
#ifdef WK_AVS_TRACE_TEST
            imageProbeAvailable = imageProbeSuccess = 1;
            imageProbeIrql = PASSIVE_LEVEL;
            imageProbeCalls = 0;
#endif
            targetUnload = targetUnloadFn;
            status = DriverEntry(&object, &path);
            CHECK(dosImageCalls == (early && scenario != 4));
#ifdef WK_AVS_TRACE_TEST
            CHECK(zwImageOpens == 0 && imageProbeCalls == !early);
#else
            CHECK(zwImageOpens == !early);
#endif
            if (scenario) {
                CHECK(status == STATUS_DRIVER_UNABLE_TO_LOAD);
                CHECK(avsBinds == 0 && targetCalls == 0 && !imageBuffer);
            } else {
                CHECK(status == STATUS_SUCCESS);
                CHECK(avsBinds == 1 && targetCalls == 1 && imageBuffer);
            }
            if (object.DriverUnload) object.DriverUnload(&object);
            destroyDriverObject(&object);
            CHECK(allocations == 0);
        }
    }
    wcscpy(imageName, L"adopted.sys");
#ifdef WK_AVS_TRACE_TEST
    imageProbeAvailable = 0;
#endif
}

static void imageDosLookupMissingCase(void)
{
    puts("DriverEntry refuses to load when the DOS image lookup is missing");
    fresh();
    dosAvailable = 0;
    dosImageCalls = zwImageOpens = 0;
#ifdef WK_AVS_TRACE_TEST
    imageProbeAvailable = imageProbeSuccess = 1;
    imageProbeIrql = PASSIVE_LEVEL;
    imageProbeCalls = 0;
#endif
    targetUnload = targetUnloadFn;
    CHECK(DriverEntry(&object, &path) == STATUS_DRIVER_UNABLE_TO_LOAD);
    CHECK(dosImageCalls == 0 && zwImageOpens == 0);
#ifdef WK_AVS_TRACE_TEST
    CHECK(imageProbeCalls == 0);
    imageProbeAvailable = 0;
#endif
    CHECK(avsBinds == 0 && targetCalls == 0 && !imageBuffer);
    CHECK(allocations == 0);
    if (object.DriverUnload) object.DriverUnload(&object);
    destroyDriverObject(&object);
    CHECK(allocations == 0 && extCount == 0);
    dosAvailable = 1;
}
#endif

int main(void)
{
#if defined(WKW120_9X)
#ifdef WK_AVS_TRACE_TEST
    const char *suite = "avstream_stub9x_test";
#else
    const char *suite = "avstream_stub9x_release_test";
#endif
#elif defined(WKW120_AVS)
    const char *suite = "avstream_stub_test";
#else
    const char *suite = "wkw120stub_test";
#endif

    testOptInLevel();
#ifndef WKW120_9X
    resolverCases();
    step3StaticGate();
    optionAndSafeModeCases();
    initializeFailureCases();
#ifdef WKW120_W600
    wdm600Cases();
#endif
#endif
#ifdef WKW120_KMDF
    kmdfWmiCases();
#endif
#ifdef WK_AVS_QEMU_WPP
    fixtureWmiCases();
#endif
    bindRefusedCases();
    targetFailureCases();
    unloadCases();
#ifndef WKW120_9X
    restoreImageCases();
#endif
    twoDriverObjectsCases();
#ifndef WKW120_9X
    frozenOptionCases();
#endif
    reloadCases();
#ifdef WKW120_AVS
    avsGroupCases();
#ifdef WKW120_9X
    ioGroupCases();
#endif
    avsAdditionalRebindCases();
#endif
#ifdef WKW120_9X
    imageOpenCases();
    firstEditionReadCases();
    v2BridgeCase();
    adoptedScopedCases();
    nativePnpCases();
    imageDosCases();
    imageDosLookupMissingCase();
#ifdef WK_AVS_TRACE_TEST
    imageProbeCases();
#endif
#ifdef WK_AVS_QEMU_KS_START
    nativeKsTraceCases();
#endif
    oldBridgeCase();
    CHECK(activeLeases == 0);
#endif
#if defined(WKW120_W600) && !defined(WKW120_9X)
    CHECK(Wk120Services600(NULL, "ntoskrnl.exe", "MmBadPointer", 0) == &badPointerValue);
#endif
    CHECK(allocations == 0);
    if (failures) { printf("%s: %d checks, %d failures\n", suite, checks, failures); return 1; }
    printf("%s: %d checks passed\n", suite, checks);
    return 0;
}
