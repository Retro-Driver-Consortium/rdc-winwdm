/* WKW110.SYS: a driver that imports every name of the Windows 2000 DDK's
 * wdm.lib, WDM 1.10 (design record 0005, sections 2 and 5; qa/wdm110_names.h
 * and the two wdm110_*.def files, written by qa/wdm_level_surface.py), and
 * calls a selection of them as a hosted driver does: through its own import
 * table. It needs no device; a system thread DriverEntry makes runs the
 * checks and prints each with DbgPrint:
 *
 *   WKW110: <what> ok | FAILED
 *   WKW110: <n> names imported, <m> null; <k> checks, <f> failed
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

#ifdef WK_VMM_NAMES
#define NAMES "wdm110v_names.h"        /* WKW110V.SYS: what the VMM backend supplies */
#else
#define NAMES "wdm110_names.h"
#endif

#define NAME(n) extern PVOID imp_##n __asm__("__imp__" #n);
#include NAMES
#undef NAME
static PVOID *const imports[] = {
#define NAME(n) &imp_##n,
#include NAMES
#undef NAME
};

#define print ((ULONG (__cdecl *)(PCSTR, ...))imp_DbgPrint)
static ULONG checks, failed;
static VOID check(BOOLEAN ok, PCSTR what)
{
    ++checks;
    if (!ok) ++failed;
    print("WKW110: %s %s\n", what, ok ? "ok" : "FAILED");
}

#define F(name, type) ((type)imp_##name)
typedef LONGLONG (NTAPI *COUNTER)(PLARGE_INTEGER);
typedef NTSTATUS (NTAPI *DELAY)(KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
typedef NTSTATUS (NTAPI *WAIT)(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
typedef VOID (NTAPI *INIT_EVENT)(PKEVENT, EVENT_TYPE, BOOLEAN);
typedef LONG (NTAPI *SET_EVENT)(PKEVENT, KPRIORITY, BOOLEAN);
typedef NTSTATUS (NTAPI *CREATE_THREAD)(PHANDLE, ULONG, PVOID, HANDLE, PVOID, PKSTART_ROUTINE, PVOID);
typedef NTSTATUS (NTAPI *CLOSE)(HANDLE);
typedef VOID (NTAPI *INIT_STRING)(PUNICODE_STRING, PCWSTR);

static PDRIVER_OBJECT self;
static PDEVICE_OBJECT device;

static VOID pause(ULONG ms)
{
    LARGE_INTEGER t;
    t.QuadPart = -(LONGLONG)ms * 10000;
    F(KeDelayExecutionThread, DELAY)(KernelMode, FALSE, &t);
}

/* ---------------------------------------------------------------- pieces */

static int __cdecl compare(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

static VOID runtime(VOID)
{
    char text[64];
    WCHAR wide[32];
    int numbers[5] = { 3, 1, 5, 2, 4 };
    LARGE_INTEGER time;
    TIME_FIELDS f;
    ULONG remainder = 0, value = 5;
    KSPIN_LOCK lock = 0;
    LONGLONG big = 7, next = 9, want = 7;
    GUID guid = { 0x00112233, 0x4455, 0x6677, { 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff } }, back;
    UNICODE_STRING string;
    int n = F(_snprintf, int (__cdecl *)(char *, SIZE_T, const char *, ...))(text, sizeof(text), "%05d|%-4s|%#x|%I64u", -42, "ab", 255, 1ULL << 40);
    print("WKW110: _snprintf gave %d characters: %s\n", n, text);
    check(n == 29 && !F(strcmp, int (__cdecl *)(const char *, const char *))(text, "-0042|ab  |0xff|1099511627776"), "_snprintf and strcmp");
    F(swprintf, int (__cdecl *)(WCHAR *, const WCHAR *, ...))(wide, L"%s-%S", L"wide", "narrow");
    check(!F(_wcsicmp, int (__cdecl *)(const WCHAR *, const WCHAR *))(wide, L"WIDE-NARROW"), "swprintf and _wcsicmp");
    F(strcpy, char *(__cdecl *)(char *, const char *))(text, "abc");
    F(strncat, char *(__cdecl *)(char *, const char *, SIZE_T))(text, "def", 2);
    F(_strrev, char *(__cdecl *)(char *))(text);
    F(_strupr, char *(__cdecl *)(char *))(text);
    check(F(strstr, char *(__cdecl *)(const char *, const char *))(text, "DCB") == text + 1 &&
          F(strrchr, char *(__cdecl *)(const char *, int))(text, 'A') == text + 4 && F(strlen, SIZE_T (__cdecl *)(const char *))(text) == 5,
          "string routines");
    check(F(mbstowcs, SIZE_T (__cdecl *)(WCHAR *, const char *, SIZE_T))(wide, "xy", 8) == 2 && wide[1] == 'y' &&
          F(atoi, int (__cdecl *)(const char *))("-12") == -12 && F(toupper, int (__cdecl *)(int))('q') == 'Q' &&
          F(isxdigit, int (__cdecl *)(int))('f'), "conversions");
    F(qsort, VOID (__cdecl *)(PVOID, SIZE_T, SIZE_T, int (__cdecl *)(const void *, const void *)))(numbers, 5, sizeof(int), compare);
    check(numbers[0] == 1 && numbers[2] == 3 && numbers[4] == 5, "qsort");
    check(F(RtlUlonglongByteSwap, ULONGLONG (FASTCALL *)(ULONGLONG))(0x0102030405060708ULL) == 0x0807060504030201ULL &&
          F(RtlUshortByteSwap, USHORT (FASTCALL *)(USHORT))(0x1234) == 0x3412, "byte swaps");
    check(F(RtlExtendedLargeIntegerDivide, LONGLONG (NTAPI *)(LONGLONG, ULONG, PULONG))(1000000000007LL, 10, &remainder) == 100000000000LL && remainder == 7 &&
          F(RtlExtendedIntegerMultiply, LONGLONG (NTAPI *)(LONGLONG, LONG))(0x100000001LL, -3) == -0x300000003LL &&
          F(RtlExtendedMagicDivide, LONGLONG (NTAPI *)(LONGLONG, ULONGLONG, CCHAR))(-123456789012LL, 0xd1b71758e219652cULL, 13) == -12345678, "64-bit arithmetic");
    time.QuadPart = 116444736000000000LL;
    F(RtlTimeToTimeFields, VOID (NTAPI *)(PLARGE_INTEGER, PTIME_FIELDS))(&time, &f);
    check(f.Year == 1970 && f.Month == 1 && f.Day == 1 && f.Weekday == 4, "RtlTimeToTimeFields");
    check(F(ExfInterlockedAddUlong, ULONG (FASTCALL *)(PULONG, ULONG, PKSPIN_LOCK))(&value, 3, &lock) == 5 && value == 8 && !lock, "ExfInterlockedAddUlong");
    check(F(ExInterlockedCompareExchange64, LONGLONG (FASTCALL *)(PLONGLONG, PLONGLONG, PLONGLONG, PKSPIN_LOCK))(&big, &next, &want, &lock) == 7 && big == 9,
          "ExInterlockedCompareExchange64");
    check(F(RtlStringFromGUID, NTSTATUS (NTAPI *)(const GUID *, PUNICODE_STRING))(&guid, &string) == STATUS_SUCCESS && string.Length == 76 &&
          F(RtlGUIDFromString, NTSTATUS (NTAPI *)(PUNICODE_STRING, GUID *))(&string, &back) == STATUS_SUCCESS && back.Data4[7] == 0xff && back.Data1 == guid.Data1,
          "GUID and string");
    F(RtlFreeUnicodeString, VOID (NTAPI *)(PUNICODE_STRING))(&string);
}

static IO_REMOVE_LOCK removeLock;
static KEVENT removed;
static VOID NTAPI remover(PVOID context)
{
    (void)context;
    F(IoAcquireRemoveLockEx, NTSTATUS (NTAPI *)(PVOID, PVOID, PCSTR, ULONG, ULONG))(&removeLock, &removed, "", 1, sizeof(removeLock));
    F(IoReleaseRemoveLockAndWaitEx, VOID (NTAPI *)(PVOID, PVOID, ULONG))(&removeLock, &removed, sizeof(removeLock));
    F(KeSetEvent, SET_EVENT)(&removed, 0, FALSE);
    F(PsTerminateSystemThread, NTSTATUS (NTAPI *)(NTSTATUS))(STATUS_SUCCESS);
}

static VOID locks(VOID)
{
    HANDLE thread = NULL;
    LARGE_INTEGER none, second;
    NTSTATUS status;
    none.QuadPart = 0;
    second.QuadPart = -20000000;
    F(KeInitializeEvent, INIT_EVENT)(&removed, NotificationEvent, FALSE);
    F(IoInitializeRemoveLockEx, VOID (NTAPI *)(PVOID, ULONG, ULONG, ULONG, ULONG))(&removeLock, 0, 0, 0, sizeof(removeLock));
    status = F(IoAcquireRemoveLockEx, NTSTATUS (NTAPI *)(PVOID, PVOID, PCSTR, ULONG, ULONG))(&removeLock, NULL, "", 1, sizeof(removeLock));
    check(status == STATUS_SUCCESS, "remove lock acquired");
    if (!NT_SUCCESS(F(PsCreateSystemThread, CREATE_THREAD)(&thread, THREAD_ALL_ACCESS, NULL, NULL, NULL, remover, NULL))) {
        check(FALSE, "the remover's thread");
        return;
    }
    F(ZwClose, CLOSE)(thread);
    pause(300);
    check(F(KeWaitForSingleObject, WAIT)(&removed, Executive, KernelMode, FALSE, &none) == STATUS_TIMEOUT, "the remover waits");
    check(F(IoAcquireRemoveLockEx, NTSTATUS (NTAPI *)(PVOID, PVOID, PCSTR, ULONG, ULONG))(&removeLock, NULL, "", 1, sizeof(removeLock)) == STATUS_DELETE_PENDING,
          "an acquire while removing is refused");
    F(IoReleaseRemoveLockEx, VOID (NTAPI *)(PVOID, PVOID, ULONG))(&removeLock, NULL, sizeof(removeLock));
    check(F(KeWaitForSingleObject, WAIT)(&removed, Executive, KernelMode, FALSE, &second) == STATUS_SUCCESS, "the last release ends its wait");
}

static PIRP startedIrp;
static ULONG starts;
static VOID NTAPI startIo(PDEVICE_OBJECT d, PIRP irp) { (void)d; startedIrp = irp; ++starts; }
static volatile LONG ticks;
static VOID NTAPI onTimer(PDEVICE_OBJECT d, PVOID context) { (void)d; (void)context; ++ticks; }

static VOID devices(VOID)
{
    KDEVICE_QUEUE queue;
    KDEVICE_QUEUE_ENTRY e[3];
    PIRP irp[2];
    typedef VOID (NTAPI *START)(PDEVICE_OBJECT, PIRP, PULONG, PVOID);
    typedef VOID (NTAPI *NEXT)(PDEVICE_OBJECT, BOOLEAN);
    typedef BOOLEAN (NTAPI *INSERT)(PVOID, PVOID, ULONG);
    KIRQL old;
    BOOLEAN ok;
    F(KeInitializeDeviceQueue, VOID (NTAPI *)(PVOID))(&queue);
    old = F(KfRaiseIrql, KIRQL (FASTCALL *)(KIRQL))(DISPATCH_LEVEL);
    ok = !F(KeInsertDeviceQueue, BOOLEAN (NTAPI *)(PVOID, PVOID))(&queue, &e[0]);
    ok = ok && F(KeInsertByKeyDeviceQueue, INSERT)(&queue, &e[1], 20) && F(KeInsertByKeyDeviceQueue, INSERT)(&queue, &e[2], 10);
    ok = ok && F(KeRemoveDeviceQueue, PVOID (NTAPI *)(PVOID))(&queue) == &e[2] &&
        F(KeRemoveByKeyDeviceQueue, PVOID (NTAPI *)(PVOID, ULONG))(&queue, 15) == &e[1] && !F(KeRemoveDeviceQueue, PVOID (NTAPI *)(PVOID))(&queue);
    F(KfLowerIrql, VOID (FASTCALL *)(KIRQL))(old);
    check(ok, "device queue, by key");
    if (!device) return;
    irp[0] = F(IoAllocateIrp, PIRP (NTAPI *)(CCHAR, BOOLEAN))(1, FALSE);
    irp[1] = F(IoAllocateIrp, PIRP (NTAPI *)(CCHAR, BOOLEAN))(1, FALSE);
    if (irp[0] && irp[1]) {
        F(IoStartPacket, START)(device, irp[0], NULL, NULL);
        F(IoStartPacket, START)(device, irp[1], NULL, NULL);
        ok = starts == 1 && startedIrp == irp[0] && device->CurrentIrp == irp[0];
        old = F(KfRaiseIrql, KIRQL (FASTCALL *)(KIRQL))(DISPATCH_LEVEL);
        F(IoStartNextPacket, NEXT)(device, FALSE);
        ok = ok && starts == 2 && startedIrp == irp[1];
        F(IoStartNextPacket, NEXT)(device, FALSE);
        F(KfLowerIrql, VOID (FASTCALL *)(KIRQL))(old);
        check(ok && starts == 2 && !device->CurrentIrp, "IoStartPacket and IoStartNextPacket");
    }
    if (irp[0]) F(IoFreeIrp, VOID (NTAPI *)(PIRP))(irp[0]);
    if (irp[1]) F(IoFreeIrp, VOID (NTAPI *)(PIRP))(irp[1]);
    if (NT_SUCCESS(F(IoInitializeTimer, NTSTATUS (NTAPI *)(PDEVICE_OBJECT, PVOID, PVOID))(device, (PVOID)onTimer, NULL))) {
        LONG seen;
        F(IoStartTimer, VOID (NTAPI *)(PDEVICE_OBJECT))(device);
        pause(3500);
        F(IoStopTimer, VOID (NTAPI *)(PDEVICE_OBJECT))(device);
        seen = ticks;
        pause(2500);
        print("WKW110: %d I/O timer calls in 3.5 s, %d after the stop\n", seen, ticks - seen);
        check(seen >= 2 && seen <= 5 && ticks - seen <= 1, "I/O timer");
    } else check(FALSE, "IoInitializeTimer");
}

static VOID others(VOID)
{
    LARGE_INTEGER frequency, none;
    LONGLONG before, after;
    HANDLE a = NULL, b = NULL;
    UNICODE_STRING name;
    PKEVENT one, two;
    PAGED_LOOKASIDE_LIST list;
    PVOID block, again;
    SHARE_ACCESS share;
    static FILE_OBJECT file;
    ULONG first = 0, second = 0;
    GUID guid = { 0x57444d31, 0x3130, 0x7377, { 1 } };
    ULONG state[16];
    NTSTATUS status;
    before = F(KeQueryPerformanceCounter, COUNTER)(&frequency);
    pause(1000);
    after = F(KeQueryPerformanceCounter, COUNTER)(NULL);
    print("WKW110: counter at %d Hz, %d counts over a 1 s wait\n", frequency.LowPart, (ULONG)(after - before));
    check(frequency.QuadPart > 0 && after - before >= frequency.QuadPart * 9 / 10 && after - before <= frequency.QuadPart * 4, "performance counter over 1 s, up to 4 on a loaded host");
    F(KeEnterCriticalRegion, VOID (NTAPI *)(VOID))();
    F(KeLeaveCriticalRegion, VOID (NTAPI *)(VOID))();
    check(TRUE, "critical region");
    F(RtlInitUnicodeString, INIT_STRING)(&name, L"\\BaseNamedObjects\\Wkw110");
    one = F(IoCreateNotificationEvent, PKEVENT (NTAPI *)(PUNICODE_STRING, PHANDLE))(&name, &a);
    if (!one) {
        F(RtlInitUnicodeString, INIT_STRING)(&name, L"\\Wkw110");
        one = F(IoCreateNotificationEvent, PKEVENT (NTAPI *)(PUNICODE_STRING, PHANDLE))(&name, &a);
    }
    none.QuadPart = 0;
    two = one ? F(IoCreateNotificationEvent, PKEVENT (NTAPI *)(PUNICODE_STRING, PHANDLE))(&name, &b) : NULL;
    check(one && one == two && F(KeWaitForSingleObject, WAIT)(one, Executive, KernelMode, FALSE, &none) == STATUS_SUCCESS, "IoCreateNotificationEvent twice, one event");
    if (one) F(ZwClose, CLOSE)(a);
    if (two) F(ZwClose, CLOSE)(b);
    F(ExInitializePagedLookasideList, VOID (NTAPI *)(PVOID, PVOID, PVOID, ULONG, SIZE_T, ULONG, USHORT))(&list, NULL, NULL, 0, 64, 0x31314457, 0);
    block = F(ExAllocateFromPagedLookasideList, PVOID (NTAPI *)(PVOID))(&list);
    if (block) F(ExFreeToPagedLookasideList, VOID (NTAPI *)(PVOID, PVOID))(&list, block);
    again = F(ExAllocateFromPagedLookasideList, PVOID (NTAPI *)(PVOID))(&list);
    check(block && again == block, "paged lookaside list");
    if (again) F(ExFreeToPagedLookasideList, VOID (NTAPI *)(PVOID, PVOID))(&list, again);
    F(ExDeletePagedLookasideList, VOID (NTAPI *)(PVOID))(&list);
    F(IoSetShareAccess, VOID (NTAPI *)(ACCESS_MASK, ULONG, PFILE_OBJECT, PSHARE_ACCESS))(FILE_READ_DATA, FILE_SHARE_READ, &file, &share);
    check(F(IoCheckShareAccess, NTSTATUS (NTAPI *)(ACCESS_MASK, ULONG, PFILE_OBJECT, PSHARE_ACCESS, BOOLEAN))(FILE_WRITE_DATA, FILE_SHARE_READ, &file, &share, FALSE) ==
          STATUS_SHARING_VIOLATION && share.OpenCount == 1, "share access");
    status = F(IoWMIAllocateInstanceIds, NTSTATUS (NTAPI *)(GUID *, ULONG, PULONG))(&guid, 2, &first);
    check(NT_SUCCESS(status) && NT_SUCCESS(F(IoWMIAllocateInstanceIds, NTSTATUS (NTAPI *)(GUID *, ULONG, PULONG))(&guid, 1, &second)) && second == first + 2,
          "IoWMIAllocateInstanceIds");
    status = F(KeSaveFloatingPointState, NTSTATUS (NTAPI *)(PVOID))(state);
    print("WKW110: KeSaveFloatingPointState %x\n", status);
    if (NT_SUCCESS(status)) F(KeRestoreFloatingPointState, NTSTATUS (NTAPI *)(PVOID))(state);
    print("WKW110: clock period %d, ExSetTimerResolution %d\n", F(KeQueryTimeIncrement, ULONG (NTAPI *)(VOID))(),
        F(ExSetTimerResolution, ULONG (NTAPI *)(ULONG, BOOLEAN))(10000, FALSE));
    check(F(KeQueryPriorityThread, KPRIORITY (NTAPI *)(PVOID))(F(KeGetCurrentThread, PVOID (NTAPI *)(VOID))()) > 0, "KeQueryPriorityThread");
    check(F(ExGetPreviousMode, KPROCESSOR_MODE (NTAPI *)(VOID))() == KernelMode, "ExGetPreviousMode in a system thread");
    F(RtlInitUnicodeString, INIT_STRING)(&name, L"KeSetEvent");
    check(F(MmGetSystemRoutineAddress, PVOID (NTAPI *)(PUNICODE_STRING))(&name) == imp_KeSetEvent, "MmGetSystemRoutineAddress");
    check(!*(PBOOLEAN)imp_Mm64BitPhysicalAddress && imp_KeFlushWriteBuffer != NULL, "data imports");
}

static VOID NTAPI worker(PVOID context)
{
    ULONG i, nulls = 0, count = sizeof(imports) / sizeof(imports[0]);
    (void)context;
    for (i = 0; i < count; ++i) if (!*imports[i]) ++nulls;
    runtime();
    locks();
    devices();
    others();
    print("WKW110: %d names imported, %d null; %d checks, %d failed\n", count, nulls, checks, failed);
    F(PsTerminateSystemThread, NTSTATUS (NTAPI *)(NTSTATUS))(STATUS_SUCCESS);
}

/* Nothing is ever attached: AddDevice lets the stack go on without it. */
static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo) { (void)driver; (void)pdo; return STATUS_SUCCESS; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    typedef NTSTATUS (NTAPI *CREATE)(PDRIVER_OBJECT, ULONG, PUNICODE_STRING, ULONG, ULONG, BOOLEAN, PDEVICE_OBJECT *);
    HANDLE thread;
    (void)registry;
    self = driver;
    driver->DriverExtension->AddDevice = addDevice;
    driver->DriverStartIo = startIo;
    if (!NT_SUCCESS(F(IoCreateDevice, CREATE)(driver, 8, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device))) device = NULL;
    print("WKW110: DriverEntry, device %s\n", device ? "made" : "not made");
    if (NT_SUCCESS(F(PsCreateSystemThread, CREATE_THREAD)(&thread, THREAD_ALL_ACCESS, NULL, NULL, NULL, worker, NULL)))
        F(ZwClose, CLOSE)(thread);
    else print("WKW110: no thread FAILED\n");
    return STATUS_SUCCESS;
}
