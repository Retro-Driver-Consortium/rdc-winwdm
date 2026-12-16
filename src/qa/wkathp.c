/* Atheros kernel import probe for the guest loader.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "wkcc.h"
#include "wdmdpfilter.h"
#include "wkathp_imports.h"

#define CALL(name, signature) ((signature)_imp__##name)
#define CHECK(name, ok) check(#name, !!(ok))

static ULONG failures;

static VOID line(const char *text)
{
    const char *p;
    for (p = text; *p; ++p) WkCcOutByte(0xe9, (UCHAR)*p);
    WkCcOutByte(0xe9, '\n');
}

static char *append(char *out, const char *text)
{
    while (*text) *out++ = *text++;
    *out = 0;
    return out;
}

static char *decimal(char *out, ULONG number)
{
    char digits[10];
    unsigned i = 0;
    do {
        digits[i++] = (char)('0' + number % 10);
        number /= 10;
    } while (number);
    while (i) *out++ = digits[--i];
    *out = 0;
    return out;
}

static VOID check(const char *name, int ok)
{
    char text[64];
    if (!ok) ++failures;
    append(append(text, ok ? "WKATHP PASS " : "WKATHP FAIL "), name);
    line(text);
}

static VOID testMultiply(VOID)
{
    volatile __int64 signedLeft = -0x100000003i64;
    volatile __int64 signedRight = 0x10203i64;
    volatile unsigned __int64 unsignedLeft = 0x100000003ui64;
    volatile unsigned __int64 unsignedRight = 0x100000005ui64;
    __int64 signedProduct = signedLeft * signedRight;
    unsigned __int64 unsignedProduct = unsignedLeft * unsignedRight;

    /* The unsigned product is 0x1000000080000000f before truncation. */
    CHECK(_allmul, signedProduct == -283686885066249i64 &&
          unsignedProduct == 0x000000080000000fui64);
}

static VOID testDivision(VOID)
{
    volatile unsigned __int64 dividend = 0xfedcba9876543210ui64;
    volatile unsigned __int64 small = 0x10003ui64;
    volatile unsigned __int64 large = 0x100000003ui64;
    unsigned __int64 smallQuotient = dividend / small;
    unsigned __int64 largeQuotient = dividend / large;
    unsigned __int64 smallRemainder = dividend % small;
    unsigned __int64 largeRemainder = dividend % large;

    CHECK(_aulldiv, smallQuotient == 0xfed9be0b3c32ui64 &&
          largeQuotient == 0xfedcba95ui64);
    CHECK(_aullrem, smallRemainder == 0x7d7aui64 &&
          largeRemainder == 0x79be0251ui64);
}

static VOID testShifts(VOID)
{
    static const struct {
        unsigned Count;
        unsigned __int64 Left;
        unsigned __int64 LogicalRight;
        unsigned __int64 ArithmeticRight;
    } cases[] = {
        {  0, 0x923456789abcdef1ui64, 0x923456789abcdef1ui64, 0x923456789abcdef1ui64 },
        {  1, 0x2468acf13579bde2ui64, 0x491a2b3c4d5e6f78ui64, 0xc91a2b3c4d5e6f78ui64 },
        { 31, 0x4d5e6f7880000000ui64, 0x000000012468acf1ui64, 0xffffffff2468acf1ui64 },
        { 32, 0x9abcdef100000000ui64, 0x0000000092345678ui64, 0xffffffff92345678ui64 },
        { 33, 0x3579bde200000000ui64, 0x00000000491a2b3cui64, 0xffffffffc91a2b3cui64 },
        { 63, 0x8000000000000000ui64, 0x0000000000000001ui64, 0xffffffffffffffffui64 }
    };
    volatile unsigned __int64 bits = 0x923456789abcdef1ui64;
    volatile __int64 signedBits = -0x6dcba9876543210fi64;
    volatile unsigned count;
    BOOLEAN leftOk = TRUE, logicalOk = TRUE, arithmeticOk = TRUE;
    unsigned i;

    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        count = cases[i].Count;
        if ((bits << count) != cases[i].Left) leftOk = FALSE;
        if ((bits >> count) != cases[i].LogicalRight) logicalOk = FALSE;
        if ((unsigned __int64)(signedBits >> count) != cases[i].ArithmeticRight)
            arithmeticOk = FALSE;
    }
    CHECK(_allshl, leftOk);
    CHECK(_aullshr, logicalOk);
    CHECK(_allshr, arithmeticOk);
}

/* Keep the prologue separate so it probes a frame spanning more than
 * two pages and must preserve both fastcall arguments. */
#pragma auto_inline(off)
#pragma check_stack(on)
#pragma warning(push)
#pragma warning(disable: 4124) /* Exercise fastcall with stack checking. */
static UCHAR __fastcall stackFrame(ULONG a, ULONG b)
{
    volatile UCHAR frame[0x2200];
    volatile ULONG_PTR first = (ULONG_PTR)&frame[0];
    volatile ULONG_PTR middle = (ULONG_PTR)&frame[0x1100];
    volatile ULONG_PTR last = (ULONG_PTR)&frame[0x21ff];
    ULONG_PTR stack;

    __asm { mov stack, esp }
    /* Verify that the prologue reserved the frame before touching it. */
    if (first < stack || middle - first != 0x1100 || last - middle != 0x10ff)
        return FALSE;
    if (!((a == 0x1234abcdUL && b == 0xa5a5a5a5UL) ||
          (a == 0x5a5a5a5aUL && b == 0x5678ef90UL)))
        return FALSE;
    frame[0] = 0x36;
    frame[0x1100] = 0x59;
    frame[0x21ff] = 0xa7;
    if (frame[0] != 0x36 || frame[0x1100] != 0x59 || frame[0x21ff] != 0xa7)
        return 0;
    return a == 0x1234abcdUL ? 1 : 2;
}
#pragma warning(pop)
#pragma check_stack()
#pragma auto_inline(on)

static BOOLEAN testStack(VOID)
{
    UCHAR first, second;

    /* The prologue takes its size in EAX. Vary ECX and EDX on entry. */
    __asm {
        mov ecx, 1234abcdh
        mov edx, 0a5a5a5a5h
        call stackFrame
        mov first, al
        mov ecx, 05a5a5a5ah
        mov edx, 5678ef90h
        call stackFrame
        mov second, al
    }
    return first == 1 && second == 2;
}

/* Windows 2000 DDK ntddk.h signatures, as used by WKTHWAIT.SYS. */
typedef NTSTATUS (NTAPI *CREATE_THREAD)(PHANDLE, ULONG, POBJECT_ATTRIBUTES, HANDLE, PCLIENT_ID,
                                        PKSTART_ROUTINE, PVOID);
typedef NTSTATUS (NTAPI *TERMINATE_THREAD)(NTSTATUS);
typedef VOID (NTAPI *INIT_EVENT)(PKEVENT, EVENT_TYPE, BOOLEAN);
typedef LONG (NTAPI *SET_EVENT)(PKEVENT, KPRIORITY, BOOLEAN);
typedef NTSTATUS (NTAPI *WAIT_ONE)(PVOID, KWAIT_REASON, KPROCESSOR_MODE, BOOLEAN, PLARGE_INTEGER);
typedef NTSTATUS (NTAPI *WAIT_HANDLE)(HANDLE, BOOLEAN, PLARGE_INTEGER);
typedef NTSTATUS (NTAPI *CLOSE)(HANDLE);

typedef struct {
    KEVENT Done;
    BOOLEAN Passed;
} STACK_TEST;

static VOID NTAPI stackWorker(PVOID context)
{
    STACK_TEST *test = context;
    test->Passed = testStack();
    CALL(KeSetEvent, SET_EVENT)(&test->Done, 0, FALSE);
    CALL(PsTerminateSystemThread, TERMINATE_THREAD)(STATUS_SUCCESS);
}

static BOOLEAN runStackTest(VOID)
{
    STACK_TEST test;
    HANDLE thread;
    NTSTATUS done, joined, closed;

    /* The VMM backend gives system threads a 16 KB stack (record 0040).
     * The stack available to DriverEntry depends on its caller. */
    test.Passed = FALSE;
    CALL(KeInitializeEvent, INIT_EVENT)(&test.Done, NotificationEvent, FALSE);
    if (!NT_SUCCESS(CALL(PsCreateSystemThread, CREATE_THREAD)(
                    &thread, SYNCHRONIZE, NULL, NULL, NULL, stackWorker, &test)))
        return FALSE;
    done = CALL(KeWaitForSingleObject, WAIT_ONE)(&test.Done, Executive, KernelMode, FALSE, NULL);
    /* A signal can wake us before the worker has left the image. */
    joined = CALL(ZwWaitForSingleObject, WAIT_HANDLE)(thread, FALSE, NULL);
    closed = CALL(ZwClose, CLOSE)(thread);
    return done == STATUS_SUCCESS && joined == STATUS_SUCCESS && NT_SUCCESS(closed) && test.Passed;
}

/* WDK 7.1 wdm.h, x86 FASTCALL with a 32-byte KGUARDED_MUTEX. */
typedef VOID (FASTCALL *MUTEX_OP)(ULONG *);
typedef BOOLEAN (FASTCALL *MUTEX_TRY)(ULONG *);
typedef KIRQL (NTAPI *GET_IRQL)(VOID);

static VOID testMutex(VOID)
{
    ULONG mutex[8];
    volatile LONG *count = (volatile LONG *)&mutex[0];
    GET_IRQL irql = CALL(KeGetCurrentIrql, GET_IRQL);
    MUTEX_OP release = CALL(KeReleaseGuardedMutex, MUTEX_OP);
    MUTEX_TRY tryAcquire = CALL(KeTryToAcquireGuardedMutex, MUTEX_TRY);
    KIRQL initialIrql = irql();
    BOOLEAN initOk, acquireOk, releaseOk, tryHeld, tryFree, tryOwned;
    KIRQL acquiredIrql, releasedIrql;

    CALL(KeInitializeGuardedMutex, MUTEX_OP)(mutex);
    initOk = *count == 1;
    CALL(KeAcquireGuardedMutex, MUTEX_OP)(mutex);
    /* Count is 1 when free, 0 when owned and negative with waiters.
     * This probe acquires without waiters, so check for 0 while owned. */
    acquireOk = *count == 0;
    acquiredIrql = irql();
    tryHeld = tryAcquire(mutex);
    release(mutex);
    releaseOk = *count == 1;
    releasedIrql = irql();
    tryFree = tryAcquire(mutex);
    tryOwned = *count == 0;
    if (tryFree) release(mutex);

    CHECK(KeInitializeGuardedMutex, initOk);
    CHECK(KeAcquireGuardedMutex, acquireOk && acquiredIrql == initialIrql);
    CHECK(KeReleaseGuardedMutex, releaseOk && *count == 1 && releasedIrql == initialIrql);
    CHECK(KeGetCurrentIrql, acquiredIrql == initialIrql && releasedIrql == initialIrql);
    CHECK(KeTryToAcquireGuardedMutex, !tryHeld && tryFree && tryOwned);
}

/* WDK 7.1 wdm.h FASTCALL slots, with the 2000 DDK x86 SLIST_HEADER layout. */
typedef PSINGLE_LIST_ENTRY (FASTCALL *SLIST_PUSH)(PSLIST_HEADER, PSINGLE_LIST_ENTRY);
typedef PSINGLE_LIST_ENTRY (FASTCALL *SLIST_POP)(PSLIST_HEADER);

static VOID testSList(VOID)
{
    /* Leave room to align the header and both entries to eight bytes. */
    ULONG storage[7];
    ULONG_PTR aligned = ((ULONG_PTR)storage + 7) & ~(ULONG_PTR)7;
    PSLIST_HEADER head = (PSLIST_HEADER)aligned;
    PSINGLE_LIST_ENTRY first = (PSINGLE_LIST_ENTRY)(aligned + 8);
    PSINGLE_LIST_ENTRY second = (PSINGLE_LIST_ENTRY)(aligned + 16);
    SLIST_PUSH push = CALL(InterlockedPushEntrySList, SLIST_PUSH);
    SLIST_POP pop = CALL(InterlockedPopEntrySList, SLIST_POP);
    BOOLEAN firstPush, secondPush, firstPop, secondPop, emptyPop;

    head->Alignment = 0;
    firstPush = push(head, first) == NULL && head->Depth == 1;
    secondPush = push(head, second) == first && head->Depth == 2;
    firstPop = pop(head) == second && head->Depth == 1;
    secondPop = pop(head) == first && head->Depth == 0;
    emptyPop = pop(head) == NULL && head->Depth == 0;
    CHECK(InterlockedPushEntrySList, firstPush && secondPush);
    CHECK(InterlockedPopEntrySList, firstPop && secondPop && emptyPop);
}

typedef ULONG (__cdecl *DEBUG_PRINT_EX)(ULONG, ULONG, PCSTR, ...);
typedef NTSTATUS (NTAPI *DEBUG_FILTER_QUERY)(ULONG, ULONG);
typedef NTSTATUS (NTAPI *DEBUG_FILTER_SET)(ULONG, ULONG, BOOLEAN);

static VOID testDebugPrint(VOID)
{
    DEBUG_FILTER_QUERY query = CALL(DbgQueryDebugFilterState, DEBUG_FILTER_QUERY);
    DEBUG_FILTER_SET set = CALL(DbgSetDebugFilterState, DEBUG_FILTER_SET);
    DEBUG_PRINT_EX print = CALL(DbgPrintEx, DEBUG_PRINT_EX);
    const ULONG level = 31;
    NTSTATUS global, component;
    NTSTATUS enable, disable, restoreComponent, restoreGlobal;
    ULONG printed, suppressed;

    /* The global mask is ORed with every component's mask. Save and
     * clear its bit before reading and exercising the component bit. */
    global = query(WK_DP_WIN2000, level);
    if (!NT_SUCCESS(global)) {
        CHECK(DbgQueryDebugFilterState, FALSE);
        return;
    }
    if (!NT_SUCCESS(set(WK_DP_WIN2000, level, FALSE))) {
        CHECK(DbgSetDebugFilterState, FALSE);
        return;
    }
    component = query(WK_DP_IHVDRIVER, level);
    CHECK(DbgQueryDebugFilterState, NT_SUCCESS(component));
    if (!NT_SUCCESS(component)) {
        CHECK(DbgSetDebugFilterState, NT_SUCCESS(set(WK_DP_WIN2000, level, (BOOLEAN)(global != 0))));
        return;
    }
    enable = set(WK_DP_IHVDRIVER, level, TRUE);
    printed = print(WK_DP_IHVDRIVER, level, "WKATHP debugprintex\n");
    disable = set(WK_DP_IHVDRIVER, level, FALSE);
    suppressed = print(WK_DP_IHVDRIVER, level, "WKATHP suppressed debugprintex\n");
    restoreComponent = set(WK_DP_IHVDRIVER, level, (BOOLEAN)(component != 0));
    restoreGlobal = set(WK_DP_WIN2000, level, (BOOLEAN)(global != 0));
    CHECK(DbgSetDebugFilterState, NT_SUCCESS(enable) && NT_SUCCESS(disable) &&
          NT_SUCCESS(restoreComponent) && NT_SUCCESS(restoreGlobal));
    CHECK(DbgPrintEx, printed != 0 && suppressed == 0);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    char text[48];
    UNREFERENCED_PARAMETER(driver);
    UNREFERENCED_PARAMETER(registry);
    testMultiply();
    testDivision();
    testShifts();
    CHECK(_chkstk, runStackTest());
    testMutex();
    testSList();
    testDebugPrint();
    decimal(append(text, "WKATHP DONE failures="), failures);
    line(text);
    return STATUS_UNSUCCESSFUL;
}
