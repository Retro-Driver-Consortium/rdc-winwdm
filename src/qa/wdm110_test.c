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
 * Its device's part (interfaces, notification, their registry key) runs when
 * AddDevice has given it a device; the structured exceptions are in
 * WKW110.SYS alone, since the VMM backend does not give their names.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "../kernel/wkcc.h"

#ifdef WK_VMM_NAMES
#define NAMES "wdm110v_names.h"        /* WKW110V.SYS: what the VMM backend supplies */
#else
#define NAMES "wdm110_names.h"
#endif

/* Each name's import slot, __imp__<name>. MSVC adds the underscore of a C
 * name, so its C name is _imp__<name>; GCC names it by an asm label. */
#ifdef _MSC_VER
#define IMP(n) _imp__##n
#define NAME(n) extern PVOID _imp__##n;
#define F(name, type) ((type)_imp__##name)
#else
#define IMP(n) imp_##n
#define NAME(n) extern PVOID imp_##n __asm__("__imp__" #n);
#define F(name, type) ((type)imp_##name)
#endif
#include NAMES
#undef NAME
static PVOID *const imports[] = {
/* Pasted in the macro itself, so that a name the DDK also defines as a
 * macro is not expanded first. */
#ifdef _MSC_VER
#define NAME(n) &_imp__##n,
#else
#define NAME(n) &imp_##n,
#endif
#include NAMES
#undef NAME
};

#define print ((ULONG (__cdecl *)(PCSTR, ...))IMP(DbgPrint))
static ULONG checks, failed;
static VOID check(int ok, PCSTR what)
{
    ++checks;
    if (!ok) ++failed;
    print("WKW110: %s %s\n", what, ok ? "ok" : "FAILED");
}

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
    int n = F(_snprintf, int (__cdecl *)(char *, SIZE_T, const char *, ...))(text, sizeof(text), "%05d|%-4s|%#x|%I64u", -42, "ab", 255, WK_U64C(1) << 40);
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
    check(F(RtlUlonglongByteSwap, ULONGLONG (FASTCALL *)(ULONGLONG))(WK_U64C(0x0102030405060708)) == WK_U64C(0x0807060504030201) &&
          F(RtlUshortByteSwap, USHORT (FASTCALL *)(USHORT))(0x1234) == 0x3412, "byte swaps");
    check(F(RtlExtendedLargeIntegerDivide, LONGLONG (NTAPI *)(LONGLONG, ULONG, PULONG))(WK_S64C(1000000000007), 10, &remainder) == WK_S64C(100000000000) && remainder == 7 &&
          F(RtlExtendedIntegerMultiply, LONGLONG (NTAPI *)(LONGLONG, LONG))(WK_S64C(0x100000001), -3) == -WK_S64C(0x300000003) &&
          F(RtlExtendedMagicDivide, LONGLONG (NTAPI *)(LONGLONG, ULONGLONG, CCHAR))(-WK_S64C(123456789012), WK_U64C(0xd1b71758e219652c), 13) == -12345678, "64-bit arithmetic");
    time.QuadPart = WK_S64C(116444736000000000);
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
    check(F(MmGetSystemRoutineAddress, PVOID (NTAPI *)(PUNICODE_STRING))(&name) == IMP(KeSetEvent), "MmGetSystemRoutineAddress");
    check(!*(PBOOLEAN)IMP(Mm64BitPhysicalAddress) && IMP(KeFlushWriteBuffer) != NULL, "data imports");
}

/* ------------------------------------------------- a thread's priority */

typedef KPRIORITY (NTAPI *SET_PRIORITY)(PVOID, KPRIORITY);
typedef KPRIORITY (NTAPI *QUERY_PRIORITY)(PVOID);
typedef NTSTATUS (NTAPI *BY_HANDLE)(HANDLE, ACCESS_MASK, PVOID, KPROCESSOR_MODE, PVOID *, PVOID);
static volatile LONG prioritySteps, priorityWrong;

/* Sets its own priority, time and again; each set gives back what the last
 * one set unless someone else set it meanwhile. */
static VOID NTAPI setter(PVOID context)
{
    PVOID me = F(KeGetCurrentThread, PVOID (NTAPI *)(VOID))();
    KPRIORITY last = 0;
    ULONG i;
    (void)context;
    for (i = 0; i < 200; ++i) {
        KPRIORITY next = 18 + (KPRIORITY)(i & 1), was = F(KeSetPriorityThread, SET_PRIORITY)(me, next);
        if (i && was != last) ++priorityWrong;
        last = next;
        ++prioritySteps;
        pause(10);
    }
    prioritySteps = -1;
    F(PsTerminateSystemThread, NTSTATUS (NTAPI *)(NTSTATUS))(STATUS_SUCCESS);
}

static VOID priorities(VOID)
{
    HANDLE handle;
    PVOID thread;
    ULONG queries = 0, strange = 0;
    if (!NT_SUCCESS(F(PsCreateSystemThread, CREATE_THREAD)(&handle, THREAD_ALL_ACCESS, NULL, NULL, NULL, setter, NULL))) {
        check(FALSE, "the setter's thread");
        return;
    }
    if (!NT_SUCCESS(F(ObReferenceObjectByHandle, BY_HANDLE)(handle, 0, NULL, KernelMode, &thread, NULL))) thread = NULL;
    F(ZwClose, CLOSE)(handle);
    check(thread != NULL, "the setter's thread object");
    if (!thread) return;
    while (!prioritySteps) pause(10);
    /* On a second processor the thread runs while it is asked about. */
    while (prioritySteps > 0) {
        ULONG i;
        for (i = 0; i < 2000 && prioritySteps > 0; ++i, ++queries) {
            KPRIORITY p = F(KeQueryPriorityThread, QUERY_PRIORITY)(thread);
            if (p != 18 && p != 19) ++strange;
        }
        pause(1);
    }
    print("WKW110: %d priority queries, %d other than the two set; the thread saw %d changes not its own\n", queries, strange, priorityWrong);
    check(queries && !strange && !priorityWrong, "KeQueryPriorityThread changes nothing");
    F(ObfDereferenceObject, VOID (FASTCALL *)(PVOID))(thread);
}

/* ------------------------------------- keys, directories, sections, MDLs */

typedef NTSTATUS (NTAPI *CREATE_KEY)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, ULONG, PUNICODE_STRING, ULONG, PULONG);
typedef NTSTATUS (NTAPI *OPEN_KEY)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES);
typedef NTSTATUS (NTAPI *QUERY_KEY)(HANDLE, ULONG, PVOID, ULONG, PULONG);
typedef NTSTATUS (NTAPI *SET_VALUE)(HANDLE, PUNICODE_STRING, ULONG, ULONG, PVOID, ULONG);
typedef NTSTATUS (NTAPI *QUERY_VALUE)(HANDLE, PUNICODE_STRING, ULONG, PVOID, ULONG, PULONG);

static VOID attributes(POBJECT_ATTRIBUTES oa, PUNICODE_STRING name, HANDLE root, PCWSTR text)
{
    F(RtlInitUnicodeString, INIT_STRING)(name, text);
    oa->Length = sizeof(*oa);
    oa->RootDirectory = root;
    oa->ObjectName = name;
    oa->Attributes = OBJ_CASE_INSENSITIVE;
    oa->SecurityDescriptor = oa->SecurityQualityOfService = NULL;
}

static VOID objects(VOID)
{
    OBJECT_ATTRIBUTES oa;
    UNICODE_STRING name;
    HANDLE key = NULL, sub = NULL, again = NULL, section = NULL;
    union { LARGE_INTEGER align; UCHAR bytes[256]; KEY_BASIC_INFORMATION basic; KEY_FULL_INFORMATION full; } b;
    ULONG got = 0, value = 0x1234, i;
    NTSTATUS status, deleted;
    PVOID base = NULL;
    PUCHAR mapped;
    LARGE_INTEGER offset;
    PHYSICAL_ADDRESS physical;
    SIZE_T size = 0x2000;
    BOOLEAN ok;
    PMDL mdl;
    PVOID block;
    /* Left behind only where the test fails. */
    attributes(&oa, &name, NULL, L"\\Registry\\Machine\\Software\\Wkw110");
    status = F(ZwCreateKey, CREATE_KEY)(&key, KEY_ALL_ACCESS, &oa, 0, NULL, 0, NULL);
    check(NT_SUCCESS(status), "ZwCreateKey");
    if (NT_SUCCESS(status)) {
        attributes(&oa, &name, key, L"Below");
        status = F(ZwCreateKey, CREATE_KEY)(&sub, KEY_ALL_ACCESS, &oa, 0, NULL, 0, NULL);
        F(RtlInitUnicodeString, INIT_STRING)(&name, L"Number");
        if (NT_SUCCESS(status)) status = F(ZwSetValueKey, SET_VALUE)(key, &name, 0, REG_DWORD, &value, sizeof(value));
        check(NT_SUCCESS(status) && F(ZwQueryKey, QUERY_KEY)(key, KeyBasicInformation, &b, sizeof(b), &got) == STATUS_SUCCESS &&
              b.basic.NameLength == 12 && b.basic.Name[0] == 'W' && b.basic.Name[5] == '0', "ZwQueryKey, the name");
        status = F(ZwQueryKey, QUERY_KEY)(key, KeyFullInformation, &b, sizeof(b), &got);
        print("WKW110: %d subkeys (%d), %d values (%d, %d)\n", b.full.SubKeys, b.full.MaxNameLen, b.full.Values,
            b.full.MaxValueNameLen, b.full.MaxValueDataLen);
        check(NT_SUCCESS(status) && b.full.SubKeys == 1 && b.full.Values == 1 && b.full.MaxNameLen == 10 &&
              b.full.MaxValueNameLen == 12 && b.full.MaxValueDataLen == 4, "ZwQueryKey, the counts");
        deleted = F(ZwDeleteKey, CLOSE)(key);
        check(!NT_SUCCESS(deleted), "ZwDeleteKey refuses a key with a subkey");
        if (sub) deleted = F(ZwDeleteKey, CLOSE)(sub);
        if (sub) F(ZwClose, CLOSE)(sub);
        status = F(ZwDeleteKey, CLOSE)(key);
        F(ZwClose, CLOSE)(key);
        attributes(&oa, &name, NULL, L"\\Registry\\Machine\\Software\\Wkw110");
        check(NT_SUCCESS(deleted) && NT_SUCCESS(status) &&
              F(ZwOpenKey, OPEN_KEY)(&key, KEY_READ, &oa) == STATUS_OBJECT_NAME_NOT_FOUND, "ZwDeleteKey");
    }
    attributes(&oa, &name, NULL, L"\\Wkw110Directory");
    status = F(ZwCreateDirectoryObject, OPEN_KEY)(&key, DIRECTORY_ALL_ACCESS, &oa);
    check(NT_SUCCESS(status) && F(ZwCreateDirectoryObject, OPEN_KEY)(&again, DIRECTORY_ALL_ACCESS, &oa) == STATUS_OBJECT_NAME_COLLISION &&
          NT_SUCCESS(F(ZwMakeTemporaryObject, CLOSE)(key)), "a directory object, and its name taken");
    if (NT_SUCCESS(status)) {
        F(ZwClose, CLOSE)(key);
        status = F(ZwCreateDirectoryObject, OPEN_KEY)(&key, DIRECTORY_ALL_ACCESS, &oa);
        check(NT_SUCCESS(status), "its name free again");
        if (NT_SUCCESS(status)) F(ZwClose, CLOSE)(key);
    }
    /* The end of the BIOS, through a view and through MmMapIoSpace. */
    attributes(&oa, &name, NULL, L"\\Device\\PhysicalMemory");
    status = F(ZwOpenSection, OPEN_KEY)(&section, SECTION_MAP_READ, &oa);
    check(NT_SUCCESS(status), "ZwOpenSection");
    if (NT_SUCCESS(status)) {
        offset.QuadPart = 0xfe000;
        status = F(ZwMapViewOfSection, NTSTATUS (NTAPI *)(HANDLE, HANDLE, PVOID *, ULONG, ULONG, PLARGE_INTEGER, PSIZE_T, ULONG, ULONG, ULONG))
            (section, (HANDLE)-1, &base, 0, 0x2000, &offset, &size, 2 /* ViewUnmap */, 0, PAGE_READONLY);
        print("WKW110: ZwMapViewOfSection %x, base %x, offset %x, size %x\n", status, base, offset.LowPart, size);
        physical.QuadPart = 0xfe000;
        mapped = F(MmMapIoSpace, PVOID (NTAPI *)(PHYSICAL_ADDRESS, SIZE_T, ULONG))(physical, 0x2000, 0);
        /* The offset may come back lower, by at most NT's 64 KB unit: a
         * driver goes on from what it asked less what it got. NT 4.0 gives
         * this section's back as it was. */
        ok = NT_SUCCESS(status) && mapped && offset.LowPart >= 0xf0000 && offset.LowPart <= 0xfe000 &&
            size >= 0xfe000 - offset.LowPart + 0x2000;
        for (i = 0; ok && i < 0x2000; ++i) ok = ((PUCHAR)base)[0xfe000 - offset.LowPart + i] == mapped[i];
        check(ok, "a view of physical memory");
        if (mapped) F(MmUnmapIoSpace, VOID (NTAPI *)(PVOID, SIZE_T))(mapped, 0x2000);
        check(NT_SUCCESS(status) && NT_SUCCESS(F(ZwUnmapViewOfSection, NTSTATUS (NTAPI *)(HANDLE, PVOID))((HANDLE)-1, base)), "ZwUnmapViewOfSection");
        F(ZwClose, CLOSE)(section);
    }
    block = F(ExAllocatePoolWithTag, PVOID (NTAPI *)(ULONG, SIZE_T, ULONG))(NonPagedPool, 0x1800, 0x31314457);
    mdl = block ? F(IoAllocateMdl, PMDL (NTAPI *)(PVOID, ULONG, BOOLEAN, BOOLEAN, PIRP))(block, 0x1800, FALSE, FALSE, NULL) : NULL;
    if (mdl) {
        F(MmProbeAndLockProcessPages, VOID (NTAPI *)(PMDL, PVOID, KPROCESSOR_MODE, ULONG))
            (mdl, F(IoGetCurrentProcess, PVOID (NTAPI *)(VOID))(), KernelMode, IoWriteAccess);
        ok = (mdl->MdlFlags & MDL_PAGES_LOCKED) != 0 && ((PULONG)(mdl + 1))[0] && ((PULONG)(mdl + 1))[1];
        F(MmUnlockPages, VOID (NTAPI *)(PMDL))(mdl);
        check(ok && !(mdl->MdlFlags & MDL_PAGES_LOCKED), "MmProbeAndLockProcessPages");
        F(IoFreeMdl, VOID (NTAPI *)(PMDL))(mdl);
    } else check(FALSE, "an MDL");
    if (block) F(ExFreePool, VOID (NTAPI *)(PVOID))(block);
}

/* -------------------------------------------- interfaces and notification */

static PDEVICE_OBJECT volatile physicalDevice;
static volatile LONG arrivals, departures;
/* An interface enabled before its device has started (in AddDevice) is told
 * when it has: earlySeen is what had been told at AddDevice's end. */
static const GUID earlyGuid = { 0x57444d31, 0x3130, 0x0003, { 1, 2, 3, 4, 5, 6, 7, 8 } };
static volatile LONG early, earlySeen = -1;
static NTSTATUS NTAPI earlyNoticed(PVOID structure, PVOID context)
{
    (void)context;
    if (((GUID *)((PUCHAR)structure + 4))->Data1 == 0xcb3a4004) ++early;
    return STATUS_SUCCESS;
}
static VOID earlyInterface(PDEVICE_OBJECT pdo)
{
    UNICODE_STRING link;
    if (!NT_SUCCESS(F(IoRegisterDeviceInterface, NTSTATUS (NTAPI *)(PDEVICE_OBJECT, const GUID *, PUNICODE_STRING, PUNICODE_STRING))
            (pdo, &earlyGuid, NULL, &link))) return;
    F(IoSetDeviceInterfaceState, NTSTATUS (NTAPI *)(PUNICODE_STRING, BOOLEAN))(&link, TRUE);
    F(RtlFreeUnicodeString, VOID (NTAPI *)(PUNICODE_STRING))(&link);
    pause(500);
    earlySeen = early;
}

static NTSTATUS NTAPI noticed(PVOID structure, PVOID context)
{
    (void)context;
    if (((GUID *)((PUCHAR)structure + 4))->Data1 == 0xcb3a4004) ++arrivals;
    if (((GUID *)((PUCHAR)structure + 4))->Data1 == 0xcb3a4005) ++departures;
    return STATUS_SUCCESS;
}

static VOID interfaces(VOID)
{
    typedef NTSTATUS (NTAPI *REGISTER)(PDEVICE_OBJECT, const GUID *, PUNICODE_STRING, PUNICODE_STRING);
    typedef NTSTATUS (NTAPI *SET_STATE)(PUNICODE_STRING, BOOLEAN);
    typedef NTSTATUS (NTAPI *ALIAS)(PUNICODE_STRING, const GUID *, PUNICODE_STRING);
    typedef NTSTATUS (NTAPI *LIST)(const GUID *, PDEVICE_OBJECT, ULONG, PWSTR *);
    typedef NTSTATUS (NTAPI *KEY)(PUNICODE_STRING, ACCESS_MASK, PHANDLE);
    typedef NTSTATUS (NTAPI *NOTIFY)(ULONG, ULONG, PVOID, PDRIVER_OBJECT, PVOID, PVOID, PVOID *);
    static const GUID one = { 0x57444d31, 0x3130, 0x0001, { 1, 2, 3, 4, 5, 6, 7, 8 } };
    static const GUID two = { 0x57444d31, 0x3130, 0x0002, { 1, 2, 3, 4, 5, 6, 7, 8 } };
    UNICODE_STRING first, second, alias, name;
    union { LARGE_INTEGER align; KEY_VALUE_PARTIAL_INFORMATION value; UCHAR bytes[64]; } b;
    ULONG number = 0x110, got = 0, waited;
    PWSTR list = NULL;
    HANDLE key = NULL;
    PVOID entry = NULL;
    NTSTATUS status;
    for (waited = 0; !physicalDevice && waited < 100; ++waited) pause(100);
    if (!physicalDevice) {
        print("WKW110: no device was added; its interfaces are not checked\n");
        return;
    }
    for (waited = 0; !early && waited < 100; ++waited) pause(100);
    print("WKW110: %d told before the device's start, %d after\n", earlySeen, early);
    check(earlySeen == 0 && early == 1, "an arrival waits for its device's start");
    status = F(IoRegisterDeviceInterface, REGISTER)(physicalDevice, &one, NULL, &first);
    check(NT_SUCCESS(status) && NT_SUCCESS(F(IoRegisterDeviceInterface, REGISTER)(physicalDevice, &two, NULL, &second)), "IoRegisterDeviceInterface");
    if (!NT_SUCCESS(status)) return;
    status = F(IoGetDeviceInterfaceAlias, ALIAS)(&first, &two, &alias);
    check(NT_SUCCESS(status) && alias.Length == second.Length && !F(wcscmp, int (__cdecl *)(PCWSTR, PCWSTR))(alias.Buffer, second.Buffer), "IoGetDeviceInterfaceAlias");
    check(NT_SUCCESS(F(IoGetDeviceInterfaces, LIST)(&one, NULL, 0, &list)) && list && !list[0], "IoGetDeviceInterfaces, none enabled");
    if (list) F(ExFreePool, VOID (NTAPI *)(PVOID))(list);
    status = F(IoRegisterPlugPlayNotification, NOTIFY)(2, 0, (PVOID)&one, self, (PVOID)noticed, NULL, &entry);
    check(NT_SUCCESS(status) && NT_SUCCESS(F(IoSetDeviceInterfaceState, SET_STATE)(&first, TRUE)), "enabled, with a registration");
    for (waited = 0; !arrivals && waited < 30; ++waited) pause(100);
    list = NULL;
    check(arrivals == 1 && NT_SUCCESS(F(IoGetDeviceInterfaces, LIST)(&one, NULL, 0, &list)) && list &&
          !F(wcscmp, int (__cdecl *)(PCWSTR, PCWSTR))(list, first.Buffer), "told of it, and listed");
    if (list) F(ExFreePool, VOID (NTAPI *)(PVOID))(list);
    F(IoSetDeviceInterfaceState, SET_STATE)(&first, FALSE);
    for (waited = 0; !departures && waited < 30; ++waited) pause(100);
    check(departures == 1 && NT_SUCCESS(F(IoUnregisterPlugPlayNotification, CLOSE)(entry)), "told of its end; unregistered");
    F(IoSetDeviceInterfaceState, SET_STATE)(&first, TRUE);
    F(IoSetDeviceInterfaceState, SET_STATE)(&first, FALSE);
    pause(300);
    check(arrivals == 1 && departures == 1, "and told no more");
    status = F(IoOpenDeviceInterfaceRegistryKey, KEY)(&first, KEY_ALL_ACCESS, &key);
    F(RtlInitUnicodeString, INIT_STRING)(&name, L"Number");
    if (NT_SUCCESS(status)) {
        status = F(ZwSetValueKey, SET_VALUE)(key, &name, 0, REG_DWORD, &number, sizeof(number));
        F(ZwClose, CLOSE)(key);
    }
    check(NT_SUCCESS(status) && NT_SUCCESS(F(IoOpenDeviceInterfaceRegistryKey, KEY)(&first, KEY_READ, &key)), "IoOpenDeviceInterfaceRegistryKey");
    if (NT_SUCCESS(status)) {
        status = F(ZwQueryValueKey, QUERY_VALUE)(key, &name, KeyValuePartialInformation, &b, sizeof(b), &got);
        check(NT_SUCCESS(status) && *(PULONG)b.value.Data == 0x110, "its value read back");
        F(ZwClose, CLOSE)(key);
    }
    F(RtlInitUnicodeString, INIT_STRING)(&name, L"\\DosDevices\\NOTALINK0");
    check(!NT_SUCCESS(F(IoOpenDeviceInterfaceRegistryKey, KEY)(&name, KEY_READ, &key)), "no key for another name");
    F(RtlFreeUnicodeString, VOID (NTAPI *)(PUNICODE_STRING))(&first);
    F(RtlFreeUnicodeString, VOID (NTAPI *)(PUNICODE_STRING))(&second);
    if (alias.Buffer) F(RtlFreeUnicodeString, VOID (NTAPI *)(PUNICODE_STRING))(&alias);
}

/* -------------------------------------------------- structured exceptions */

#ifndef WK_VMM_NAMES
/* ULONG wkGuard(fn, argument): fn called under a frame of the thread's
 * exception list, as a driver's __try is; the code of the exception its
 * handler took, or 0. The handler unwinds with RtlUnwind, by its import, and
 * goes on after the call, as a driver's compiler has it. One caller at a
 * time: the frame and the code are kept in the two variables. */
#ifdef _MSC_VER
/* The same code as naked routines. The handler ends as the guard does,
 * so it repeats the guard's last seven instructions. */
static ULONG wkFrame, wkCode;
static __declspec(naked) void wkUnwound(void)
{
    __asm {
        mov esp, wkFrame
        mov ebp, [esp + 8]
        mov eax, wkCode
        pop dword ptr fs:[0]
        add esp, 8
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret
    }
}
static __declspec(naked) void wkHandler(void)       /* cdecl: record, frame, context, dispatcher */
{
    __asm {
        mov eax, [esp + 4]
        test dword ptr [eax + 4], 6                    /* unwinding: go on */
        jnz search
        mov ecx, [esp + 8]
        mov wkFrame, ecx
        mov edx, [eax]
        mov wkCode, edx
        push 0
        push eax
        push offset wkUnwound
        push ecx
        call dword ptr [_imp__RtlUnwind]
        jmp wkUnwound
    search:
        mov eax, 1                                     /* ExceptionContinueSearch */
        ret
    }
}
__declspec(naked) ULONG __cdecl wkGuard(VOID (__cdecl *fn)(PVOID), PVOID argument)
{
    (void)fn; (void)argument;
    __asm {
        push ebp
        mov ebp, esp
        push ebx
        push esi
        push edi
        push ebp                                       /* the frame: its chain, its handler, EBP */
        push offset wkHandler
        push dword ptr fs:[0]
        mov fs:[0], esp
        push dword ptr [ebp + 12]
        call dword ptr [ebp + 8]
        add esp, 4
        xor eax, eax
        pop dword ptr fs:[0]
        add esp, 8
        pop edi
        pop esi
        pop ebx
        pop ebp
        ret
    }
}
#else
ULONG __cdecl wkGuard(VOID (__cdecl *fn)(PVOID), PVOID argument);
__asm__(
    ".text\n"
    ".globl _wkGuard\n"
    "_wkGuard:\n"
    "    pushl %ebp\n"
    "    movl %esp, %ebp\n"
    "    pushl %ebx\n"
    "    pushl %esi\n"
    "    pushl %edi\n"
    "    pushl %ebp\n"                  /* the frame: its chain, its handler, EBP */
    "    pushl $wkHandler\n"
    "    pushl %fs:0\n"
    "    movl %esp, %fs:0\n"
    "    pushl 12(%ebp)\n"
    "    call *8(%ebp)\n"
    "    addl $4, %esp\n"
    "    xorl %eax, %eax\n"
    "wkGone:\n"
    "    popl %fs:0\n"
    "    addl $8, %esp\n"
    "    popl %edi\n"
    "    popl %esi\n"
    "    popl %ebx\n"
    "    popl %ebp\n"
    "    ret\n"
    "wkHandler:\n"                      /* cdecl: record, frame, context, dispatcher */
    "    movl 4(%esp), %eax\n"
    "    testl $6, 4(%eax)\n"           /* unwinding: go on */
    "    jnz wkSearch\n"
    "    movl 8(%esp), %ecx\n"
    "    movl %ecx, wkFrame\n"
    "    movl (%eax), %edx\n"
    "    movl %edx, wkCode\n"
    "    pushl $0\n"
    "    pushl %eax\n"
    "    pushl $wkUnwound\n"
    "    pushl %ecx\n"
    "    call *__imp__RtlUnwind\n"
    "wkUnwound:\n"
    "    movl wkFrame, %esp\n"
    "    movl 8(%esp), %ebp\n"
    "    movl wkCode, %eax\n"
    "    jmp wkGone\n"
    "wkSearch:\n"
    "    movl $1, %eax\n"               /* ExceptionContinueSearch */
    "    ret\n"
    ".data\n"
    "wkFrame: .long 0\n"
    "wkCode: .long 0\n"
    ".text\n");
#endif

typedef VOID (NTAPI *PROBE)(PVOID, ULONG, ULONG);
static VOID __cdecl raiseStatus(PVOID context) { F(ExRaiseStatus, VOID (NTAPI *)(NTSTATUS))((NTSTATUS)(ULONG_PTR)context); }
static VOID __cdecl raiseRecord(PVOID context)
{
    EXCEPTION_RECORD record;
    (void)context;
    record.ExceptionCode = (NTSTATUS)0xe0001101;
    record.ExceptionFlags = 1;          /* EXCEPTION_NONCONTINUABLE */
    record.ExceptionRecord = NULL;
    record.ExceptionAddress = NULL;
    record.NumberParameters = 0;
    F(RtlRaiseException, VOID (NTAPI *)(PEXCEPTION_RECORD))(&record);
}
static VOID __cdecl probeRead(PVOID context) { F(ProbeForRead, PROBE)(context, 4, 4); }
static VOID __cdecl probeWrite(PVOID context) { F(ProbeForWrite, PROBE)(context, 4, 4); }
static VOID __cdecl nothing(PVOID context) { (void)context; }
static VOID __cdecl nested(PVOID context)
{
    /* The inner frame takes its own; the outer sees the one after it. */
    ULONG frame = wkGuard(raiseStatus, (PVOID)(ULONG_PTR)0xc0000111);
    (void)context;
    raiseStatus((PVOID)(ULONG_PTR)(frame == 0xc0000111 ? 0xc0000222 : 0xc0000333));
}
static VOID __cdecl lockPages(PVOID mdl) { F(MmProbeAndLockPages, VOID (NTAPI *)(PMDL, KPROCESSOR_MODE, ULONG))(mdl, UserMode, IoReadAccess); }
static VOID __cdecl lockProcess(PVOID mdl)
{
    F(MmProbeAndLockProcessPages, VOID (NTAPI *)(PMDL, PVOID, KPROCESSOR_MODE, ULONG))
        (mdl, (PUCHAR)F(IoGetCurrentProcess, PVOID (NTAPI *)(VOID))() + 8, UserMode, IoReadAccess);
}

static VOID exceptions(VOID)
{
    PMDL mdl;
    ULONG code, lockCode, record;
    check(!wkGuard(nothing, NULL), "no exception");
    check(wkGuard(raiseStatus, (PVOID)(ULONG_PTR)0xc0000123) == 0xc0000123, "ExRaiseStatus, taken");
    record = wkGuard(raiseRecord, NULL);
    print("WKW110: RtlRaiseException gave %x\n", record);
    check(record == 0xe0001101, "RtlRaiseException, taken");
    check(wkGuard(nested, NULL) == 0xc0000222, "an exception inside another's frame");
    check(wkGuard(probeRead, (PVOID)(ULONG_PTR)0x10001) == 0x80000002, "ProbeForRead, a misaligned address");
    code = wkGuard(probeRead, (PVOID)(ULONG_PTR)0xfffffffc);
    print("WKW110: ProbeForRead of a system address %x\n", code);
    check(code == 0xc0000005, "ProbeForRead, a system address");
    code = wkGuard(probeWrite, (PVOID)(ULONG_PTR)0xfffffffc);
    check(code == 0xc0000005, "ProbeForWrite, a system address");
    mdl = F(IoAllocateMdl, PMDL (NTAPI *)(PVOID, ULONG, BOOLEAN, BOOLEAN, PIRP))((PVOID)(ULONG_PTR)0x10000000, 64, FALSE, FALSE, NULL);
    if (mdl) {
        lockCode = wkGuard(lockPages, mdl);
        check(lockCode == 0xc0000005 && !(mdl->MdlFlags & MDL_PAGES_LOCKED), "MmProbeAndLockPages, an address not there");
        /* The host's, which no release of the scope exports: compared, never
         * looked into. */
        check(wkGuard(lockProcess, mdl) == 0xc00000bb, "MmProbeAndLockProcessPages, another process refused");
        F(IoFreeMdl, VOID (NTAPI *)(PMDL))(mdl);
    }
}
#else
/* What the chain of a hosted image's handlers would stand on: FS in this
 * thread, the segment it names and the first doubleword there (record 0005,
 * section 3.6). */
#ifdef _MSC_VER
#pragma pack(push, 1)
#endif
typedef struct { USHORT Limit; ULONG Base; }
#ifndef _MSC_VER
__attribute__((packed))
#endif
WK_GDTR;
#ifdef _MSC_VER
#pragma pack(pop)
#endif
static VOID exceptions(VOID)
{
    USHORT sel = 0;
    ULONG limit = 0, head = 0;
    UCHAR valid = 0;
    WK_GDTR gdt;
#ifdef _MSC_VER
    __asm { mov ax, fs }
    __asm { mov sel, ax }
    __asm { sgdt fword ptr gdt }
    __asm { movzx ecx, sel }
    __asm { mov eax, limit }
    __asm { lsl eax, ecx }
    __asm { setz valid }
    __asm { mov limit, eax }
#else
    __asm__ volatile ("movw %%fs, %0" : "=r"(sel));
    __asm__ volatile ("sgdt %0" : "=m"(gdt));
    __asm__ volatile ("lsll %2, %0; setz %1" : "+r"(limit), "=q"(valid) : "r"((ULONG)sel) : "cc");
#endif
    if (valid && sel & ~3 && sel < gdt.Limit) {
        PUCHAR d = (PUCHAR)gdt.Base + (sel & ~7);
        ULONG base = d[2] | (d[3] << 8) | (d[4] << 16) | ((ULONG)d[7] << 24);
        if (limit >= 3) {
#ifdef _MSC_VER
            __asm { mov eax, fs:[0] }
            __asm { mov head, eax }
#else
            __asm__ volatile ("movl %%fs:0, %0" : "=r"(head));
#endif
        }
        print("WKW110: FS %x, base %x, limit %x, access %x, first doubleword %x\n", sel, base, limit, d[5], head);
    } else print("WKW110: FS %x, not a segment of the GDT\n", sel);
}
#endif

static VOID NTAPI worker(PVOID context)
{
    ULONG i, nulls = 0, count = sizeof(imports) / sizeof(imports[0]);
    (void)context;
    for (i = 0; i < count; ++i) if (!*imports[i]) ++nulls;
    runtime();
    locks();
    devices();
    others();
    priorities();
    objects();
    interfaces();
    exceptions();
    print("WKW110: %d names imported, %d null; %d checks, %d failed\n", count, nulls, checks, failed);
    F(PsTerminateSystemThread, NTSTATUS (NTAPI *)(NTSTATUS))(STATUS_SUCCESS);
}

/* Nothing is ever attached: AddDevice lets the stack go on without it. */
static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    (void)driver;
    earlyInterface(pdo);
    physicalDevice = pdo;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    typedef NTSTATUS (NTAPI *CREATE)(PDRIVER_OBJECT, ULONG, PUNICODE_STRING, ULONG, ULONG, BOOLEAN, PDEVICE_OBJECT *);
    HANDLE thread;
    PVOID entry;
    (void)registry;
    self = driver;
    driver->DriverExtension->AddDevice = addDevice;
    driver->DriverStartIo = startIo;
    if (!NT_SUCCESS(F(IoCreateDevice, CREATE)(driver, 8, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device))) device = NULL;
    F(IoRegisterPlugPlayNotification, NTSTATUS (NTAPI *)(ULONG, ULONG, PVOID, PDRIVER_OBJECT, PVOID, PVOID, PVOID *))
        (2, 0, (PVOID)&earlyGuid, driver, (PVOID)earlyNoticed, NULL, &entry);
    print("WKW110: DriverEntry, device %s\n", device ? "made" : "not made");
    if (NT_SUCCESS(F(PsCreateSystemThread, CREATE_THREAD)(&thread, THREAD_ALL_ACCESS, NULL, NULL, NULL, worker, NULL)))
        F(ZwClose, CLOSE)(thread);
    else print("WKW110: no thread FAILED\n");
    return STATUS_SUCCESS;
}
