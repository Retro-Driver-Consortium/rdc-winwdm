/* WDM 1.10 services no other file of the host carries (design record 0005,
 * section 3.5), and the hooks of the portable routines (kernel/wdmrtl.c,
 * kernel/wdmsvc.c). Used where the running kernel does not export the name.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "host.h"
#include "../kernel/wdmsvc.h"

/* ------------------------------------------------------------------ */
/* Hooks of the portable routines                                      */
/* ------------------------------------------------------------------ */

static KSPIN_LOCK svcLock;             /* zero is free */

void *WkRtlAllocate(unsigned long bytes) { return ExAllocatePool(PagedPool, bytes); }
VOID WkSvcFree(PVOID block) { ExFreePool(block); }
ULONG WkSvcTimeIncrement(VOID) { return KeQueryTimeIncrement(); }

KIRQL WkSvcLock(VOID)
{
    KIRQL old;
    KeAcquireSpinLock(&svcLock, &old);
    return old;
}
VOID WkSvcUnlock(KIRQL old) { KeReleaseSpinLock(&svcLock, old); }

void WkRtlPureCall(void) { KeBugCheckEx(0x1e /* KMODE_EXCEPTION_NOT_HANDLED */, 0, 0, 0, 0); }

NTSTATUS WkSvcDescription(PDEVICE_OBJECT pdo, ULONG bytes, PVOID buffer, PULONG needed)
{
    return WhIoGetDeviceProperty(pdo, DevicePropertyDeviceDescription, bytes, buffer, needed);
}

/* ------------------------------------------------------------------ */
/* Remove locks: kernel/remove_lock.c, under the names drivers import  */
/* ------------------------------------------------------------------ */

VOID NTAPI WkIoInitializeRemoveLockEx(PVOID lock, ULONG tag, ULONG minutes, ULONG high, ULONG size);
NTSTATUS NTAPI WkIoAcquireRemoveLockEx(PVOID lock, PVOID tag, PCSTR file, ULONG line, ULONG size);
VOID NTAPI WkIoReleaseRemoveLockEx(PVOID lock, PVOID tag, ULONG size);
VOID NTAPI WkIoReleaseRemoveLockAndWaitEx(PVOID lock, PVOID tag, ULONG size);

/* ------------------------------------------------------------------ */
/* The current thread                                                  */
/* ------------------------------------------------------------------ */

/* NT 3.1 exports KeLeaveCriticalRegion, not its other half, which its
 * drivers had inline over a field of the thread. The host does not touch
 * that field; it gives a hosted driver both halves as nothing (hexport.c
 * takes this table first there), so that they stay a pair. What is lost is
 * only that a thread may be suspended inside the region. */
static VOID NTAPI criticalRegion(VOID) { }
const WH_EXPORT WhNt31Override[] = {
    { "KeEnterCriticalRegion", (PVOID)criticalRegion },
    { "KeLeaveCriticalRegion", (PVOID)criticalRegion },
    { NULL, NULL }
};

/* Where the kernel does not say: a system thread's calls are the kernel's;
 * any other thread's are taken for a user's, so that a driver which probes
 * for users probes (record 0005, question 42). */
static KPROCESSOR_MODE NTAPI exGetPreviousMode(VOID)
{
    return IoGetCurrentProcess() == PsInitialSystemProcess ? KernelMode : UserMode;
}

/* No NT release of the scope exports it, 4.0 included; KeSetPriorityThread
 * gives the priority it replaces. At DISPATCH_LEVEL nothing runs between
 * the two calls that could see the first. */
typedef KPRIORITY (NTAPI *SET_PRIORITY)(PKTHREAD thread, KPRIORITY priority);
static KPRIORITY NTAPI keQueryPriorityThread(PKTHREAD thread)
{
    SET_PRIORITY set = (SET_PRIORITY)WhSystemRoutine("KeSetPriorityThread");
    KPRIORITY priority;
    KIRQL old;
    if (!set) return 0;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    priority = set(thread, LOW_REALTIME_PRIORITY);
    set(thread, priority);
    KeLowerIrql(old);
    return priority;
}

/* ------------------------------------------------------------------ */
/* Formats                                                             */
/* ------------------------------------------------------------------ */

/* The formatters NT 3.1 to 3.51 export do not know I64, which a WDM 1.10
 * driver prints with (read: docs/testing/wdm-110-surface.md, section 4.2);
 * there the portable ones are taken first (hexport.c). Names only: the
 * addresses are the portable table's. */
const WH_EXPORT WhNt3Formats[] = {
    { "sprintf", NULL }, { "_snprintf", NULL }, { "vsprintf", NULL }, { "_vsnprintf", NULL },
    { "swprintf", NULL }, { "_snwprintf", NULL }, { "_vsnwprintf", NULL },
    { NULL, NULL }
};

/* ------------------------------------------------------------------ */
/* Exceptions                                                          */
/* ------------------------------------------------------------------ */

/* NT 3.51 has ExRaiseException; before it only the status can be raised,
 * and the record's flags and parameters are lost. */
typedef VOID (NTAPI *RAISE)(PEXCEPTION_RECORD record);
typedef VOID (NTAPI *RAISE_STATUS)(NTSTATUS status);
static VOID NTAPI rtlRaiseException(PEXCEPTION_RECORD record)
{
    RAISE raise = (RAISE)WhSystemRoutine("ExRaiseException");
    RAISE_STATUS status = (RAISE_STATUS)WhSystemRoutine("ExRaiseStatus");
    if (raise) raise(record);
    else if (status) status(record->ExceptionCode);
}

/* ------------------------------------------------------------------ */
/* Memory                                                              */
/* ------------------------------------------------------------------ */

/* Another process's pages would be locked attached to it, and a probe that
 * raises there would leave the thread attached: refused with the exception
 * a caller of this routine handles. */
static VOID NTAPI mmProbeAndLockProcessPages(PMDL mdl, PEPROCESS process, KPROCESSOR_MODE mode, LOCK_OPERATION operation)
{
    RAISE_STATUS raise;
    if (process == IoGetCurrentProcess()) {
        MmProbeAndLockPages(mdl, mode, operation);
        return;
    }
    raise = (RAISE_STATUS)WhSystemRoutine("ExRaiseStatus");
    if (raise) raise(STATUS_NOT_SUPPORTED);
}

/* ------------------------------------------------------------------ */

NTSTATUS NTAPI WhIoOpenDeviceInterfaceRegistryKey(PUNICODE_STRING link, ACCESS_MASK access, PHANDLE key);

/* Where the kernel does not export its types: a type of NULL is not checked
 * by its ObReferenceObjectByHandle. */
static POBJECT_TYPE anyType;

#define E(name, fn) { name, (PVOID)(fn) }
const WH_EXPORT WhKernelFallback5[] = {
    E("IoInitializeRemoveLockEx", WkIoInitializeRemoveLockEx),
    E("IoAcquireRemoveLockEx", WkIoAcquireRemoveLockEx),
    E("IoReleaseRemoveLockEx", WkIoReleaseRemoveLockEx),
    E("IoReleaseRemoveLockAndWaitEx", WkIoReleaseRemoveLockAndWaitEx),
    E("ExGetPreviousMode", exGetPreviousMode),
    E("KeQueryPriorityThread", keQueryPriorityThread),
    E("RtlRaiseException", rtlRaiseException),
    E("MmProbeAndLockProcessPages", mmProbeAndLockProcessPages),
    E("IoOpenDeviceInterfaceRegistryKey", WhIoOpenDeviceInterfaceRegistryKey),
    E("ExEventObjectType", &anyType),
    E("ExSemaphoreObjectType", &anyType),
    { NULL, NULL }
};

/* ------------------------------------------------------------ self test */

typedef int (__cdecl *SNPRINTF)(char *, SIZE_T, const char *, ...);
typedef VOID (NTAPI *TO_FIELDS)(PLARGE_INTEGER, PTIME_FIELDS);
typedef ULONG (FASTCALL *SWAP32)(ULONG);
typedef ULONGLONG (FASTCALL *SWAP64)(ULONGLONG);
typedef ULONG (FASTCALL *ADD_ULONG)(PULONG, ULONG, PKSPIN_LOCK);
typedef VOID (NTAPI *REGION)(VOID);
typedef KPRIORITY (NTAPI *PRIORITY)(PVOID);
typedef PVOID (NTAPI *THREAD)(VOID);
typedef NTSTATUS (NTAPI *INSTANCE_IDS)(GUID *, ULONG, ULONG *);
typedef PKEVENT (NTAPI *CREATE_EVENT)(PUNICODE_STRING, PHANDLE);
typedef VOID (NTAPI *LOCK_INIT)(PVOID, ULONG, ULONG, ULONG, ULONG);
typedef NTSTATUS (NTAPI *LOCK_ACQUIRE)(PVOID, PVOID, PCSTR, ULONG, ULONG);
typedef VOID (NTAPI *LOCK_RELEASE)(PVOID, PVOID, ULONG);

/* Calls the services above as a hosted driver does, by what its import
 * resolves to on the running system (the kernel's own routine or the
 * host's); returns the number of failed checks. */
ULONG WhWdmSelfTest(void)
{
    static const char *const names[] = {
        "strcat", "wcsncat", "_strrev", "wctomb", "qsort", "vsprintf", "IoInitializeRemoveLockEx",
        "ExfInterlockedInsertTailList", "KeSaveFloatingPointState", "MmLockPagableDataSection", "RtlRaiseException",
        "MmProbeAndLockProcessPages", "ExGetPreviousMode", "ExEventObjectType", "ExSetTimerResolution", "PoSetSystemState",
        "Mm64BitPhysicalAddress", "IoOpenDeviceInterfaceRegistryKey", "IoWMISuggestInstanceName", "ZwPowerInformation",
        "RtlCopyMemory", "ExInterlockedCompareExchange64", NULL
    };
    ULONG failures = 0, i, value = 5, first = 9, second = 9;
    KSPIN_LOCK lock = 0;
    char text[40];
    LARGE_INTEGER time;
    TIME_FIELDS fields;
    GUID guid = { 0x57444d31, 0x3130, 0x7374, { 1, 2, 3, 4, 5, 6, 7, 8 } };
    UNICODE_STRING name;
    HANDLE handle = NULL;
    PKEVENT event;
    IO_REMOVE_LOCK removeLock;
    PVOID p;
#define CHECK(c, what) do { if (!(c)) { ++failures; WhLog("selftest: %s FAILED\n", what); } else WhLog("selftest: %s ok\n", what); } while (0)
    for (i = 0; names[i]; ++i) if (!WhResolveImport("ntoskrnl.exe", names[i])) CHECK(FALSE, names[i]);
    /* Each call's import is looked up first: a name that does not resolve
     * is a failed check, not a call. */
#define IMPORT(name) ((p = WhResolveImport("ntoskrnl.exe", name)) != NULL)
    CHECK(IMPORT("_snprintf") && ((SNPRINTF)p)(text, sizeof(text), "%04x %s", 0x1f, "ok") == 7 && text[2] == '1' && text[6] == 'k',
          "_snprintf");
    CHECK(IMPORT("RtlUlongByteSwap") && ((SWAP32)p)(0x11223344) == 0x44332211, "RtlUlongByteSwap");
    CHECK(IMPORT("RtlUlonglongByteSwap") && ((SWAP64)p)(0x1122334455667788ULL) == 0x8877665544332211ULL, "RtlUlonglongByteSwap");
    CHECK(IMPORT("ExfInterlockedAddUlong") && ((ADD_ULONG)p)(&value, 3, &lock) == 5 && value == 8 && !lock, "ExfInterlockedAddUlong");
    time.QuadPart = 0;
    CHECK(IMPORT("RtlTimeToTimeFields") && (((TO_FIELDS)p)(&time, &fields), fields.Year == 1601 && fields.Month == 1 &&
          fields.Day == 1 && fields.Weekday == 1), "RtlTimeToTimeFields");
    CHECK(IMPORT("KeEnterCriticalRegion") && (((REGION)p)(), IMPORT("KeLeaveCriticalRegion")) && (((REGION)p)(), TRUE),
          "critical region");
    {
        PVOID thread = IMPORT("KeGetCurrentThread") ? ((THREAD)p)() : NULL;
        KPRIORITY once = thread && IMPORT("KeQueryPriorityThread") ? ((PRIORITY)p)(thread) : -1;
        CHECK(once > 0 && once < 32 && ((PRIORITY)p)(thread) == once, "KeQueryPriorityThread twice the same");
    }
    CHECK(IMPORT("IoWMIAllocateInstanceIds") && NT_SUCCESS(((INSTANCE_IDS)p)(&guid, 3, &first)) &&
          NT_SUCCESS(((INSTANCE_IDS)p)(&guid, 1, &second)) && second == first + 3, "IoWMIAllocateInstanceIds");
    CHECK(IMPORT("IoInitializeRemoveLockEx") && (((LOCK_INIT)p)(&removeLock, 0, 0, 0, sizeof(removeLock)),
          IMPORT("IoAcquireRemoveLockEx")) && NT_SUCCESS(((LOCK_ACQUIRE)p)(&removeLock, NULL, "", 1, sizeof(removeLock))) &&
          IMPORT("IoReleaseRemoveLockAndWaitEx") && (((LOCK_RELEASE)p)(&removeLock, NULL, sizeof(removeLock)), TRUE) &&
          IMPORT("IoAcquireRemoveLockEx") &&
          ((LOCK_ACQUIRE)p)(&removeLock, NULL, "", 1, sizeof(removeLock)) == STATUS_DELETE_PENDING, "remove lock");
    RtlInitUnicodeString(&name, L"\\BaseNamedObjects\\WinwdmSelfTest");
    event = IMPORT("IoCreateNotificationEvent") ? ((CREATE_EVENT)p)(&name, &handle) : NULL;
    /* The self test runs in its caller's thread, a user's: NT 3.1's
     * NtCreateEvent refuses the kernel's pointers there (hkernel2.c). */
    CHECK(event ? KeReadStateEvent(event) != 0 : WhNtVersion < 0x0350, "IoCreateNotificationEvent, signaled (refused on NT 3.1)");
    if (event) ZwClose(handle);
    return failures;
#undef IMPORT
#undef CHECK
}
