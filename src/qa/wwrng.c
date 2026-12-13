/* WWRNG.SYS: guest reading of the XP range-list names as WINWDM supplies
 * them on Windows 95 (WINWDM.386) and NT 3.x/4.0 (WDMHOST.SYS).
 *
 * One WDM driver for both hosts. DriverEntry runs every check at
 * PASSIVE_LEVEL and reports through DbgPrint (95: WINWDM's debug console;
 * NT: the WDMHOST log that HOSTCTL dumps), one line per check:
 *   WWRNG: <Name> <test> PASS st=<status>
 *   WWRNG: <Name> <test> FAIL st=<status> want=<status> <detail>
 * and ends with "WWRNG: RESULT checks=<n> failures=<n>". The checks are
 * those of src/qa/wwe9rng.c (XP SP3 expectations) plus exact status values,
 * the conflict callback (stdcall under the DDK's /Gz) and a stack-balance
 * check around the calls that use it. The driver then attaches to its
 * devnode as a pass-through function driver so the host keeps running.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

/* WWRNG_TAG: the line prefix (the 98-family rig build, WWE9RNGX.SYS, uses "WWE9RNGX" so its rig
 * collects the lines and its judge reads the closing "<tag>: failures=<n>" line). */
#ifndef WWRNG_TAG
#define WWRNG_TAG "WWRNG"
#endif

#define LAST_BYTE (~(ULONGLONG)0)
#define ST_OK        ((NTSTATUS)0x00000000L)
#define ST_MISS      ((NTSTATUS)0xC0000001L)   /* STATUS_UNSUCCESSFUL */
#define ST_INVALID   ((NTSTATUS)0xC000000DL)   /* STATUS_INVALID_PARAMETER */
#define ST_NO_MORE   ((NTSTATUS)0x8000001AL)   /* STATUS_NO_MORE_ENTRIES */
#define ST_CLASH     ((NTSTATUS)0xC0000282L)   /* STATUS_RANGE_LIST_CONFLICT */
#define ST_NOT_FOUND ((NTSTATUS)0xC000028CL)   /* STATUS_RANGE_NOT_FOUND */
#define ANY_FAILURE  ((NTSTATUS)0xFFFFFFFFL)   /* any status NT_SUCCESS rejects */

static ULONG checks, failures;

static char *putStr(char *p, const char *s)
{
    while (*s)
        *p++ = *s++;
    return p;
}

static char *putHex(char *p, ULONG v)
{
    int shift;
    for (shift = 28; shift >= 0; shift -= 4)
        *p++ = "0123456789abcdef"[(v >> shift) & 15];
    return p;
}

static char *putDec(char *p, ULONG v)
{
    char digits[10];
    int n = 0;
    do {
        digits[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n)
        *p++ = digits[--n];
    return p;
}

static void emit(char *line, char *end)
{
    *end++ = '\n';
    *end = 0;
    DbgPrint("%s", line);
#ifdef WWRNG_E9
    /* XP comparison build: the lines also go to port 0xE9 (QEMU isa-debugcon). */
    {
        char *c;
        for (c = line; *c; ++c)
            WRITE_PORT_UCHAR((PUCHAR)0xE9, (UCHAR)*c);
    }
#endif
}

/* want ANY_FAILURE: any failing status passes (wwe9rng's own test). */
static void check(const char *name, const char *test, NTSTATUS got, NTSTATUS want,
    BOOLEAN outputOk, const char *detail)
{
    char line[200];
    char *p = line;
    BOOLEAN statusOk = want == ANY_FAILURE ? !NT_SUCCESS(got) : got == want;
    ++checks;
    p = putStr(p, WWRNG_TAG ": ");
    p = putStr(p, name);
    *p++ = ' ';
    p = putStr(p, test);
    if (statusOk && outputOk) {
        p = putStr(p, " PASS st=");
        p = putHex(p, (ULONG)got);
    } else {
        ++failures;
        p = putStr(p, " FAIL st=");
        p = putHex(p, (ULONG)got);
        p = putStr(p, " want=");
        p = putHex(p, (ULONG)want);
        if (!statusOk)
            p = putStr(p, " status");
        if (!outputOk) {
            p = putStr(p, " output:");
            p = putStr(p, detail);
        }
    }
    emit(line, p);
}

static void note(const char *text, ULONG value)
{
    char line[160];
    char *p = putStr(line, WWRNG_TAG ": note ");
    p = putStr(p, text);
    *p++ = '=';
    p = putHex(p, value);
    emit(line, p);
}

/* A failed endpoint or iterator check must never dereference the result. */
static BOOLEAN atRange(PRTL_RANGE range, ULONGLONG start, ULONGLONG end, PVOID owner)
{
    return (BOOLEAN)(range && range->Start == start && range->End == end && range->Owner == owner);
}

static BOOLEAN emptyList(PRTL_RANGE_LIST list)
{
    return (BOOLEAN)(!list->Count && list->ListHead.Flink == &list->ListHead &&
        list->ListHead.Blink == &list->ListHead);
}

/* Conflict callbacks. The DDK declares PRTL_CONFLICT_RANGE_CALLBACK with no
 * calling convention, so under /Gz (every DDK x86 build) it is stdcall;
 * NTAPI says so explicitly. */
typedef struct {
    ULONG Calls;
    ULONG BadArgs;
    BOOLEAN Accept;
    PVOID WantOwner;
    ULONGLONG WantStart, WantEnd;
} CALLBACK_STATE;

static CALLBACK_STATE cbState;

static BOOLEAN NTAPI acceptOwner(PVOID context, PRTL_RANGE range)
{
    ++cbState.Calls;
    return (BOOLEAN)(range && context == range->Owner);
}

static BOOLEAN NTAPI decide(PVOID context, PRTL_RANGE range)
{
    CALLBACK_STATE *state = context;
    if (state != &cbState || !range || range->Start != state->WantStart ||
        range->End != state->WantEnd || range->Owner != state->WantOwner)
        ++cbState.BadArgs;
    ++cbState.Calls;
    return cbState.Accept;
}

static ULONG espBefore, espAfter;

static NTSTATUS availableBalanced(PRTL_RANGE_LIST list, ULONGLONG start, ULONGLONG end,
    PVOID context, PRTL_CONFLICT_RANGE_CALLBACK callback, PBOOLEAN available)
{
    NTSTATUS status;
    __asm mov espBefore, esp
    status = RtlIsRangeAvailable(list, start, end, 0, 0, context, callback, available);
    __asm mov espAfter, esp
    return status;
}

static NTSTATUS findBalanced(PRTL_RANGE_LIST list, ULONGLONG minimum, ULONGLONG maximum,
    ULONG length, ULONG alignment, PVOID context, PRTL_CONFLICT_RANGE_CALLBACK callback,
    PULONGLONG start)
{
    NTSTATUS status;
    __asm mov espBefore, esp
    status = RtlFindRange(list, minimum, maximum, length, alignment, 0, 0, context, callback, start);
    __asm mov espAfter, esp
    return status;
}

static void probeCallbacks(void)
{
    RTL_RANGE_LIST list;
    ULONGLONG start = 0;
    BOOLEAN available = TRUE;
    NTSTATUS status;
    static int owner;

    RtlInitializeRangeList(&list);
    status = RtlAddRange(&list, 8, 11, 0, 0, NULL, &owner);
    check("RtlAddRange", "cb-setup", status, ST_OK, (BOOLEAN)(list.Count == 1), "count");
    cbState.Calls = cbState.BadArgs = 0;
    cbState.WantOwner = &owner;
    cbState.WantStart = 8;
    cbState.WantEnd = 11;

    cbState.Accept = FALSE;
    available = TRUE;
    status = availableBalanced(&list, 8, 11, &cbState, decide, &available);
    check("RtlIsRangeAvailable", "callback-reject", status, ST_OK,
        (BOOLEAN)(!available && cbState.Calls == 1 && !cbState.BadArgs && espBefore == espAfter),
        "available/calls/args/esp");
    status = findBalanced(&list, 8, 11, 4, 4, &cbState, decide, &start);
    check("RtlFindRange", "callback-reject", status, ST_MISS,
        (BOOLEAN)(cbState.Calls == 2 && !cbState.BadArgs && espBefore == espAfter), "calls/args/esp");

    cbState.Accept = TRUE;
    available = FALSE;
    status = availableBalanced(&list, 8, 11, &cbState, decide, &available);
    check("RtlIsRangeAvailable", "callback-accept", status, ST_OK,
        (BOOLEAN)(available && cbState.Calls == 3 && !cbState.BadArgs && espBefore == espAfter),
        "available/calls/args/esp");
    start = 0;
    status = findBalanced(&list, 8, 11, 4, 4, &cbState, decide, &start);
    check("RtlFindRange", "callback-accept", status, ST_OK,
        (BOOLEAN)(start == 8 && cbState.Calls == 4 && !cbState.BadArgs && espBefore == espAfter),
        "start/calls/args/esp");
    note("callback calls", cbState.Calls);

    RtlFreeRangeList(&list);
    check("RtlFreeRangeList", "cb-list", ST_OK, ST_OK, emptyList(&list), "not empty");
}

static void probeConflictFlags(void)
{
    RTL_RANGE_LIST list;
    RTL_RANGE_LIST_ITERATOR iter;
    PRTL_RANGE range = NULL, second = NULL;
    NTSTATUS status;
    static int a, b, c;

    RtlInitializeRangeList(&list);
    RtlAddRange(&list, 0x100, 0x1ff, 0, RTL_RANGE_LIST_ADD_SHARED, NULL, &a);
    status = RtlAddRange(&list, 0x180, 0x27f, 0, RTL_RANGE_LIST_ADD_SHARED, NULL, &b);
    check("RtlAddRange", "shared-overlap", status, ST_OK, (BOOLEAN)(list.Count == 2), "count");
    status = RtlAddRange(&list, 0x200, 0x200, 0, RTL_RANGE_LIST_ADD_IF_CONFLICT, NULL, &c);
    check("RtlAddRange", "if-conflict", status, ST_OK, (BOOLEAN)(list.Count == 3), "count");
    status = RtlGetFirstRange(&list, &iter, &range);
    if (NT_SUCCESS(status) && range)
        RtlGetNextRange(&iter, &second, TRUE);
    check("RtlGetFirstRange", "shared-order", status, ST_OK,
        (BOOLEAN)(range && range->Owner == &a && second && second->Owner == &b), "order");
    /* Flags are logged, not judged: wwe9rng has no XP reading of them. */
    note("shared range a flags", range ? range->Flags : 0xff);
    note("shared range b flags (after if-conflict add)", second ? second->Flags : 0xff);
    status = RtlDeleteRange(&list, 0x200, 0x200, &c);
    check("RtlDeleteRange", "if-conflict-range", status, ST_OK, (BOOLEAN)(list.Count == 2), "count");
    if (NT_SUCCESS(RtlGetFirstRange(&list, &iter, &range)) &&
        NT_SUCCESS(RtlGetNextRange(&iter, &range, TRUE)) && range)
        note("shared range b flags (after delete)", range->Flags);
    RtlFreeRangeList(&list);
    check("RtlFreeRangeList", "shared-list", ST_OK, ST_OK, emptyList(&list), "not empty");
}

#ifdef WWRNG_MERGE
static void probeMerge(void)
{
    RTL_RANGE_LIST one, two, merged;
    NTSTATUS status;
    static int a, b;

    RtlInitializeRangeList(&one);
    RtlInitializeRangeList(&two);
    RtlInitializeRangeList(&merged);
    RtlAddRange(&one, 0, 1, 0, 0, NULL, &a);
    RtlAddRange(&two, 4, 5, 0, 0, NULL, &b);
    status = RtlMergeRangeLists(&merged, &one, &two, 0);
    check("RtlMergeRangeLists", "disjoint", status, ST_OK,
        (BOOLEAN)(merged.Count == 2 && one.Count == 1 && two.Count == 1), "counts");
    RtlFreeRangeList(&merged);
    RtlInitializeRangeList(&merged);
    RtlAddRange(&two, 1, 2, 0, 0, NULL, &b);
    status = RtlMergeRangeLists(&merged, &one, &two, 0);
    check("RtlMergeRangeLists", "conflict", status, ANY_FAILURE, TRUE, "");
    note("merge conflict status", (ULONG)status);
    RtlFreeRangeList(&merged);
    RtlFreeRangeList(&one);
    RtlFreeRangeList(&two);
}
#endif

static void probeRanges(void)
{
    RTL_RANGE_LIST list, copy, inverted, empty;
    RTL_RANGE_LIST_ITERATOR iter;
    PRTL_RANGE range = NULL;
    ULONGLONG found = 0;
    BOOLEAN available = FALSE;
    NTSTATUS status;
    PVOID owner = &list;

    /* wwe9rng step 1 */
    list.Count = 7;
    list.Flags = 7;
    list.Stamp = 7;
    RtlInitializeRangeList(&list);
    check("RtlInitializeRangeList", "empty", ST_OK, ST_OK,
        (BOOLEAN)(emptyList(&list) && !list.Flags && !list.Stamp), "count/links/flags/stamp");

    /* steps 2-4 */
    status = RtlAddRange(&list, 0, 1, 1, 0, NULL, owner);
    check("RtlAddRange", "first", status, ST_OK, (BOOLEAN)(list.Count == 1), "count");
    status = RtlAddRange(&list, LAST_BYTE, LAST_BYTE, 2, 0, NULL, owner);
    check("RtlAddRange", "last-byte", status, ST_OK, (BOOLEAN)(list.Count == 2), "count");
    status = RtlAddRange(&list, 1, 2, 0, 0, NULL, &copy);
    check("RtlAddRange", "conflict", status, ST_CLASH, (BOOLEAN)(list.Count == 2), "count");
    status = RtlAddRange(&list, 5, 4, 0, 0, NULL, owner);
    check("RtlAddRange", "start-after-end", status, ST_INVALID, (BOOLEAN)(list.Count == 2), "count");

    /* step 5 */
    range = NULL;
    status = RtlGetFirstRange(&list, &iter, &range);
    check("RtlGetFirstRange", "first", status, ST_OK,
        (BOOLEAN)(atRange(range, 0, 1, owner) && range->Attributes == 1 && !range->UserData), "range");
    status = RtlGetNextRange(&iter, &range, TRUE);
    check("RtlGetNextRange", "forward", status, ST_OK,
        (BOOLEAN)(atRange(range, LAST_BYTE, LAST_BYTE, owner) && range->Attributes == 2), "range");
    status = RtlGetNextRange(&iter, &range, FALSE);
    check("RtlGetNextRange", "backward", status, ST_OK, atRange(range, 0, 1, owner), "range");
    status = RtlGetNextRange(&iter, &range, TRUE);
    check("RtlGetNextRange", "forward-again", status, ST_OK,
        atRange(range, LAST_BYTE, LAST_BYTE, owner), "range");
    status = RtlGetNextRange(&iter, &range, TRUE);
    check("RtlGetNextRange", "past-end", status, ST_NO_MORE, (BOOLEAN)(range == NULL), "range not NULL");
    RtlInitializeRangeList(&empty);
    range = (PRTL_RANGE)&list;
    status = RtlGetFirstRange(&empty, &iter, &range);
    check("RtlGetFirstRange", "empty-list", status, ST_NO_MORE, (BOOLEAN)(range == NULL), "range not NULL");

    /* steps 6-7 */
    available = TRUE;
    status = RtlIsRangeAvailable(&list, 1, 1, 0, 0, NULL, NULL, &available);
    check("RtlIsRangeAvailable", "taken", status, ST_OK, (BOOLEAN)!available, "available");
    cbState.Calls = 0;
    available = FALSE;
    status = RtlIsRangeAvailable(&list, 1, 1, 0, 0, owner, acceptOwner, &available);
    check("RtlIsRangeAvailable", "owner-callback", status, ST_OK,
        (BOOLEAN)(available && cbState.Calls >= 1), "available/calls");
    available = FALSE;
    status = RtlIsRangeAvailable(&list, 2, 3, 0, 0, NULL, NULL, &available);
    check("RtlIsRangeAvailable", "gap", status, ST_OK, available, "available");
    available = FALSE;
    status = RtlIsRangeAvailable(&list, 1, 1, 0, 1, NULL, NULL, &available);
    check("RtlIsRangeAvailable", "attribute-mask", status, ST_OK, available, "available");

    /* steps 8-9 */
    found = 0;
    status = RtlFindRange(&list, 8, 11, 4, 8, 0, 0, NULL, NULL, &found);
    check("RtlFindRange", "aligned", status, ST_OK, (BOOLEAN)(found == 8), "found");
    status = RtlFindRange(&list, LAST_BYTE - 1, LAST_BYTE, 2, 1, 0, 0, NULL, NULL, &found);
    check("RtlFindRange", "blocked-top", status, ANY_FAILURE, TRUE, "");
    note("RtlFindRange blocked-top status", (ULONG)status);

    /* step 10 */
    RtlInitializeRangeList(&copy);
    status = RtlCopyRangeList(&copy, &list);
    range = NULL;
    check("RtlCopyRangeList", "copy", status, ST_OK,
        (BOOLEAN)(copy.Count == 2 && NT_SUCCESS(RtlGetFirstRange(&copy, &iter, &range)) &&
                  atRange(range, 0, 1, owner) && list.Count == 2), "count/range");
    status = RtlCopyRangeList(&copy, &list);
    check("RtlCopyRangeList", "into-nonempty", status, ANY_FAILURE, (BOOLEAN)(copy.Count == 2), "count");
    note("RtlCopyRangeList into-nonempty status", (ULONG)status);

    /* step 11 */
    RtlInitializeRangeList(&inverted);
    status = RtlInvertRangeList(&inverted, &list);
    range = NULL;
    check("RtlInvertRangeList", "gap", status, ST_OK,
        (BOOLEAN)(inverted.Count == 1 && NT_SUCCESS(RtlGetFirstRange(&inverted, &iter, &range)) &&
                  range && range->Start == 2 && range->End == LAST_BYTE - 1 && !range->Owner),
        "count/range");
    RtlFreeRangeList(&inverted);
    check("RtlFreeRangeList", "inverted", ST_OK, ST_OK, emptyList(&inverted), "not empty");

    status = RtlInvertRangeList(&inverted, &empty);
    check("RtlInvertRangeList", "empty-source", status, ST_OK, emptyList(&inverted), "count/links");
    RtlFreeRangeList(&inverted);

    /* step 12 */
    status = RtlDeleteRange(&list, 0, 1, &copy);
    check("RtlDeleteRange", "wrong-owner", status, ST_NOT_FOUND, (BOOLEAN)(list.Count == 2), "count");

    /* step 13: deleting invalidates the iterator */
    range = NULL;
    status = RtlGetFirstRange(&list, &iter, &range);
    check("RtlGetFirstRange", "before-delete", status, ST_OK, (BOOLEAN)(range != NULL), "range");
    status = RtlDeleteRange(&list, 0, 1, owner);
    check("RtlDeleteRange", "owner", status, ST_OK, (BOOLEAN)(list.Count == 1), "count");
    status = RtlGetNextRange(&iter, &range, TRUE);
    check("RtlGetNextRange", "stale-iterator", status, ANY_FAILURE, TRUE, "");
    note("RtlGetNextRange stale-iterator status", (ULONG)status);

    /* step 14 */
    status = RtlDeleteOwnersRanges(&list, owner);
    check("RtlDeleteOwnersRanges", "owner", status, ST_OK,
        (BOOLEAN)(emptyList(&list) && copy.Count == 2), "counts");
    status = RtlDeleteOwnersRanges(&copy, &copy);
    check("RtlDeleteOwnersRanges", "no-match", status, ST_OK, (BOOLEAN)(copy.Count == 2), "count");

    /* step 15 */
    RtlFreeRangeList(&copy);
    RtlFreeRangeList(&list);
    check("RtlFreeRangeList", "lists", ST_OK, ST_OK, (BOOLEAN)(emptyList(&copy) && emptyList(&list)),
        "not empty");
}

/* Pass-through function driver, so both hosts keep the devnode running. */
typedef struct {
    PDEVICE_OBJECT Lower;
} PASS_EXT;

static NTSTATUS NTAPI passPnp(PDEVICE_OBJECT device, PIRP irp)
{
    PASS_EXT *e = device->DeviceExtension;
    PDEVICE_OBJECT lower = e->Lower;
    NTSTATUS status;
    if (IoGetCurrentIrpStackLocation(irp)->MinorFunction == IRP_MN_REMOVE_DEVICE) {
        IoSkipCurrentIrpStackLocation(irp);
        status = IoCallDriver(lower, irp);
        IoDetachDevice(lower);
        IoDeleteDevice(device);
        return status;
    }
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(lower, irp);
}

static NTSTATUS NTAPI passPower(PDEVICE_OBJECT device, PIRP irp)
{
    PASS_EXT *e = device->DeviceExtension;
    PoStartNextPowerIrp(irp);
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(e->Lower, irp);
}

static NTSTATUS NTAPI passOther(PDEVICE_OBJECT device, PIRP irp)
{
    PASS_EXT *e = device->DeviceExtension;
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(e->Lower, irp);
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT device;
    PASS_EXT *e;
    NTSTATUS status = IoCreateDevice(driver, sizeof(*e), NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status))
        return status;
    e = device->DeviceExtension;
    e->Lower = IoAttachDeviceToDeviceStack(device, pdo);
    if (!e->Lower) {
        IoDeleteDevice(device);
        return STATUS_NO_SUCH_DEVICE;
    }
    device->Flags |= e->Lower->Flags & (DO_POWER_PAGABLE | DO_BUFFERED_IO | DO_DIRECT_IO);
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    DbgPrint("WWRNG: AddDevice\n");
    return STATUS_SUCCESS;
}

static VOID NTAPI unload(PDRIVER_OBJECT driver)
{
    (void)driver;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    char line[80];
    char *p;
    ULONG i;
    (void)registry;
    DbgPrint("WWRNG: begin\n");
    probeRanges();
    probeCallbacks();
    probeConflictFlags();
#ifdef WWRNG_MERGE
    probeMerge();
#endif
    p = putStr(line, WWRNG_TAG ": RESULT checks=");
    p = putDec(p, checks);
    p = putStr(p, " failures=");
    p = putDec(p, failures);
    emit(line, p);
#ifdef WWRNG_FAILURES_LINE
    p = putStr(line, WWRNG_TAG ": failures=");
    p = putDec(p, failures);
    emit(line, p);
#endif

    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
        driver->MajorFunction[i] = passOther;
    driver->MajorFunction[IRP_MJ_PNP] = passPnp;
    driver->MajorFunction[IRP_MJ_POWER] = passPower;
    driver->DriverExtension->AddDevice = addDevice;
    driver->DriverUnload = unload;
    return STATUS_SUCCESS;
}
