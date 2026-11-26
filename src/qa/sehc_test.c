/* WKSEHC.SYS and WKSEHF.SYS: a driver compiled with __try, __except and
 * __finally by MSVC 6.0, importing ntoskrnl.exe's _except_handler3 as the
 * Windows 98 and 2000 drivers of others do (design record 0007, sections 4,
 * steps 6 and 7, and 4a). Its DriverEntry runs each case and prints, one a
 * line, the order of what ran against the order the compiler's own handlers
 * give under the system's own dispatcher (src/qa/sehw32.c, sehcrt.exe), then
 * "WKSEHC: N checks, M failed". WKSEHC.SYS raises only (ExRaiseStatus and
 * RtlRaiseException), one raise at DISPATCH_LEVEL among them, and the
 * probes' own raises (ProbeForRead, no access made); WKSEHF.SYS
 * (WK_SEHC_FAULTS) adds faults: a write to address 0 in a routine's body, in
 * a callee and inside a handler (on NT a fault at DISPATCH_LEVEL is a bug
 * check, not an exception, so none is taken there). WKSEHV.SYS (WK_SEHC_VMM,
 * the VMM backend's, record 0007, section 4, step 7) adds a fault at
 * DISPATCH_LEVEL, whose IRQL is WINWDM's own there, and one inside WINWDM
 * (ProbeForWrite on a page not there); WKSEHU.SYS (WK_SEHC_UNHANDLED) ends
 * with a fault no handler takes, the system's end. On the VMM the faults are
 * writes to NOT_THERE, not to address 0: Windows 95's linear address 0 is
 * the interrupt vectors, written without a fault (record 0007, section 1).
 * Where the system's RtlRaiseException cannot raise a continuable exception
 * (the driver host's on NT 3.1, which has only ExRaiseStatus to raise with),
 * the continue case finds STATUS_NONCONTINUABLE_EXCEPTION instead, which an
 * outer handler here takes; the line says so and it is not counted.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "../kernel/wkddk.h"

#if defined(WK_SEHC_UNHANDLED)
#define NAME "WKSEHU"
#elif defined(WK_SEHC_VMM)
#define NAME "WKSEHV"
#elif defined(WK_SEHC_FAULTS)
#define NAME "WKSEHF"
#else
#define NAME "WKSEHC"
#endif

#define CODE_A ((NTSTATUS)0xE0000001L)
#define CODE_B ((NTSTATUS)0xE0000002L)
#define NESTED_CALL 0x10                /* EXCEPTION_NESTED_CALL */

/* Exported by every NT kernel and by WINWDM; the 2000 DDK does not declare it. */
NTSYSAPI VOID NTAPI RtlRaiseException(PEXCEPTION_RECORD record);

static int failed, checks;
static char trail[64];
static int trailAt;

static void step(int c)
{
    if (trailAt < (int)sizeof(trail) - 1) trail[trailAt++] = (char)c;
    trail[trailAt] = 0;
}

static int same(const char *a, const char *b)
{
    while (*a && *a == *b) ++a, ++b;
    return *a == *b;
}

static void expect(const char *name, const char *want)
{
    ++checks;
    if (!same(trail, want)) ++failed;
    DbgPrint(NAME ": %s %s: %s (expected %s)\n", same(trail, want) ? "ok  " : "FAIL", name, trail, want);
    trailAt = 0;
    trail[0] = 0;
}

static int filterOf(NTSTATUS code, NTSTATUS want, int answer, int mark)
{
    step(mark);
    return code == want ? answer : EXCEPTION_CONTINUE_SEARCH;
}

static void raiseContinuable(NTSTATUS code)
{
    EXCEPTION_RECORD record;
    RtlZeroMemory(&record, sizeof(record));
    record.ExceptionCode = code;
    RtlRaiseException(&record);
}

static void raised(void)
{
    __try {
        step('t');
        ExRaiseStatus(CODE_A);
        step('X');
    } __except (filterOf(GetExceptionCode(), CODE_A, EXCEPTION_EXECUTE_HANDLER, 'f')) {
        step('h');
    }
    step('e');
    expect("raise, execute handler", "tfhe");
}

static void continuedInside(void)
{
    __try {
        raiseContinuable(CODE_A);
        step('c');
    } __except (filterOf(GetExceptionCode(), CODE_A, EXCEPTION_CONTINUE_EXECUTION, 'f')) {
        step('X');
    }
}

static void continued(void)
{
    __try {
        continuedInside();
    } __except (filterOf(GetExceptionCode(), STATUS_NONCONTINUABLE_EXCEPTION, EXCEPTION_EXECUTE_HANDLER, 'N')) {
    }
    if (same(trail, "ffN")) {
        DbgPrint(NAME ": note continue execution: the raise was not continuable on this system (ffN: the filter asked again for STATUS_NONCONTINUABLE_EXCEPTION, which it passes on); not counted\n");
        trailAt = 0;
        trail[0] = 0;
        return;
    }
    expect("continue execution", "fc");
}

static void levels(void)
{
    __try {
        __try {
            __try {
                ExRaiseStatus(CODE_B);
            } __finally {
                step(AbnormalTermination() ? 'F' : 'n');
            }
        } __except (filterOf(GetExceptionCode(), CODE_A, EXCEPTION_EXECUTE_HANDLER, 'i')) {
            step('X');
        }
    } __except (filterOf(GetExceptionCode(), CODE_B, EXCEPTION_EXECUTE_HANDLER, 'o')) {
        step('h');
    }
    expect("levels: inner search, finally, outer handler", "ioFh");
}

static void callee(void)
{
    __try {
        step('c');
        ExRaiseStatus(CODE_A);
    } __finally {
        step(AbnormalTermination() ? 'F' : 'n');
    }
}

static void caller(void)
{
    __try {
        callee();
    } __except (filterOf(GetExceptionCode(), CODE_A, EXCEPTION_EXECUTE_HANDLER, 'f')) {
        step('h');
    }
    expect("callee's finally by the global unwind", "cfFh");
}

static void normal(void)
{
    __try {
        step('t');
    } __finally {
        step(AbnormalTermination() ? 'F' : 'n');
    }
    expect("finally on the normal path", "tn");
}

static int returned(void)
{
    __try {
        step('t');
        return 7;
    } __finally {
        step(AbnormalTermination() ? 'F' : 'n');
    }
    return 0;
}

static int raised8;

static int raisingFilter(ULONG flags)
{
    if (raised8) {
        step(flags & NESTED_CALL ? 'n' : 'f');
        return EXCEPTION_CONTINUE_SEARCH;
    }
    raised8 = 1;
    step('f');
    ExRaiseStatus(CODE_B);
    return EXCEPTION_EXECUTE_HANDLER;
}

static void innerNested(void)
{
    __try {
        __try {
            ExRaiseStatus(CODE_A);
        } __finally {
            step(AbnormalTermination() ? 'F' : 'n');
        }
    } __except (raisingFilter(((EXCEPTION_POINTERS *)GetExceptionInformation())->ExceptionRecord->ExceptionFlags)) {
        step('X');
    }
}

static void nested(void)
{
    __try {
        innerNested();
    } __except (filterOf(GetExceptionCode(), CODE_B, EXCEPTION_EXECUTE_HANDLER, 'o')) {
        step('h');
    }
    expect("raise inside a filter", "fnoFh");
}

static void collidingCallee(void)
{
    __try {
        __try {
            ExRaiseStatus(CODE_A);
        } __finally {
            step('1');
            ExRaiseStatus(CODE_B);
        }
    } __finally {
        step('2');
    }
}

static void collided(void)
{
    __try {
        __try {
            collidingCallee();
        } __except (filterOf(GetExceptionCode(), CODE_A, EXCEPTION_EXECUTE_HANDLER, 'a')) {
            step('X');
        }
    } __except (filterOf(GetExceptionCode(), CODE_B, EXCEPTION_EXECUTE_HANDLER, 'b')) {
        step('h');
    }
    expect("raise inside a finally run by an unwind", "a1abh");
}

/* An exception taken inside a __finally that an unwind runs: the unwind
 * goes on, the routine's outer __finally runs too. */
/* The compiler takes no __except inside a __finally: the catch is a
 * routine of its own. */
static void catchB(void)
{
    __try {
        ExRaiseStatus(CODE_B);
    } __except (filterOf(GetExceptionCode(), CODE_B, EXCEPTION_EXECUTE_HANDLER, 'i')) {
        step('j');
    }
}

static void caughtInFinallyCallee(void)
{
    __try {
        __try {
            ExRaiseStatus(CODE_A);
        } __finally {
            step('1');
            catchB();
        }
    } __finally {
        step('2');
    }
}

static void caughtInFinally(void)
{
    __try {
        caughtInFinallyCallee();
    } __except (filterOf(GetExceptionCode(), CODE_A, EXCEPTION_EXECUTE_HANDLER, 'a')) {
        step('h');
    }
    expect("an exception taken inside a finally run by an unwind", "a1ij2h");
}

/* A user address with no page behind it in the system's context. */
#define NOT_THERE ((PVOID)0x7ff00000UL)

#if defined(WK_SEHC_VMM) || defined(WK_SEHC_UNHANDLED)
static volatile LONG *volatile nowhere = (volatile LONG *)NOT_THERE;
#elif defined(WK_SEHC_FAULTS)
static volatile LONG *volatile nowhere;
#endif
#if defined(WK_SEHC_FAULTS) || defined(WK_SEHC_VMM) || defined(WK_SEHC_UNHANDLED)

static void faulted(void)
{
    __try {
        step('t');
        *nowhere = 1;
        step('X');
    } __except (filterOf(GetExceptionCode(), STATUS_ACCESS_VIOLATION, EXCEPTION_EXECUTE_HANDLER, 'f')) {
        step('h');
    }
    expect("fault in the body", "tfh");
}

static void faultingCallee(void)
{
    __try {
        step('c');
        *nowhere = 2;
    } __finally {
        step(AbnormalTermination() ? 'F' : 'n');
    }
}

static void faultInCallee(void)
{
    __try {
        faultingCallee();
    } __except (filterOf(GetExceptionCode(), STATUS_ACCESS_VIOLATION, EXCEPTION_EXECUTE_HANDLER, 'f')) {
        step('h');
    }
    expect("fault in a callee", "cfFh");
}

static void faultInHandler(void)
{
    __try {
        __try {
            ExRaiseStatus(CODE_A);
        } __except (filterOf(GetExceptionCode(), CODE_A, EXCEPTION_EXECUTE_HANDLER, 'f')) {
            step('h');
            *nowhere = 3;
        }
    } __except (filterOf(GetExceptionCode(), STATUS_ACCESS_VIOLATION, EXCEPTION_EXECUTE_HANDLER, 'o')) {
        step('g');
    }
    expect("fault inside a handler", "fhog");
}

#endif

static void raiseAtDispatch(void)
{
    KIRQL old, seen = PASSIVE_LEVEL;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    __try {
        step('t');
        ExRaiseStatus(CODE_A);
    } __except (filterOf(GetExceptionCode(), CODE_A, EXCEPTION_EXECUTE_HANDLER, 'f')) {
        seen = KeGetCurrentIrql();
        step('h');
    }
    KeLowerIrql(old);
    expect("raise at DISPATCH_LEVEL", "tfh");
    ++checks;
    if (seen != DISPATCH_LEVEL) ++failed;
    DbgPrint(NAME ": %s the handler ran at IRQL %u\n", seen == DISPATCH_LEVEL ? "ok  " : "FAIL", (unsigned)seen);
}

/* The probes' own raises, with no access made: a length of zero passes
 * whatever the address, an address not aligned raises
 * STATUS_DATATYPE_MISALIGNMENT, and a range at C0000000h (above every
 * user address on NT, the system arena on Windows 95) raises
 * STATUS_ACCESS_VIOLATION; a user range passes ProbeForRead. */
static void probeOne(const char *name, PVOID address, ULONG length, ULONG alignment, NTSTATUS want)
{
    NTSTATUS got = STATUS_SUCCESS;
    __try {
        ProbeForRead(address, length, alignment);
    } __except (got = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
    }
    ++checks;
    if (got != want) ++failed;
    DbgPrint(NAME ": %s ProbeForRead %s: %x (expected %x)\n", got == want ? "ok  " : "FAIL", name, got, want);
}

static void probes(void)
{
    probeOne("of no bytes", (PVOID)0xC0000001UL, 0, 4, STATUS_SUCCESS);
    probeOne("not aligned", (PVOID)0x00010002UL, 4, 4, STATUS_DATATYPE_MISALIGNMENT);
    probeOne("at C0000000h", (PVOID)0xC0000000UL, 4, 1, STATUS_ACCESS_VIOLATION);
    probeOne("of a user range", (PVOID)0x00010000UL, 16, 4, STATUS_SUCCESS);
}

#if defined(WK_SEHC_VMM) || defined(WK_SEHC_UNHANDLED)
static void faultAtDispatchVmm(void)
{
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    __try {
        step('t');
        *nowhere = 5;
    } __except (filterOf(GetExceptionCode(), STATUS_ACCESS_VIOLATION, EXCEPTION_EXECUTE_HANDLER, 'f')) {
        step('h');
    }
    KeLowerIrql(old);
    expect("fault at DISPATCH_LEVEL", "tfh");
}

static void faultInWinwdm(void)
{
    __try {
        step('t');
        ProbeForWrite(NOT_THERE, 16, 4);
        step('X');
    } __except (filterOf(GetExceptionCode(), STATUS_ACCESS_VIOLATION, EXCEPTION_EXECUTE_HANDLER, 'f')) {
        step('h');
    }
    expect("fault inside WINWDM's ProbeForWrite", "tfh");
}

#ifdef WK_SEHC_VMM
/* WKLIBT.SYS's: a store where it is told, in an image with no structured
 * exceptions of its own; its fault is taken by its own range and reaches
 * this routine's __try. */
__declspec(dllimport) VOID __cdecl WkltPoke(volatile LONG *at, LONG value);
static void faultInLibrary(void)
{
    __try {
        step('t');
        WkltPoke(nowhere, 9);
        step('X');
    } __except (filterOf(GetExceptionCode(), STATUS_ACCESS_VIOLATION, EXCEPTION_EXECUTE_HANDLER, 'f')) {
        step('h');
    }
    expect("fault in another hosted image", "tfh");
}
#endif

static void faultWithFlags(void)
{
    ULONG flags = 0;
    __try {
        *nowhere = 6;
    } __except (flags = ((EXCEPTION_POINTERS *)GetExceptionInformation())->ExceptionRecord->ExceptionFlags,
                EXCEPTION_EXECUTE_HANDLER) {
    }
    ++checks;
    if (!(flags & 1)) ++failed;
    DbgPrint(NAME ": %s a fault's record is not continuable (flags %x)\n", flags & 1 ? "ok  " : "FAIL", flags);
}
#endif

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo) { (void)driver; (void)pdo; return STATUS_SUCCESS; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    (void)registry;
    driver->DriverExtension->AddDevice = addDevice;
    DbgPrint(NAME ": __try compiled by the compiler, _except_handler3 imported\n");
    raised();
    continued();
    levels();
    caller();
    normal();
    ++checks;
    if (returned() != 7 || !same(trail, "tF")) ++failed;
    DbgPrint(NAME ": %s return out of a __try: %s (expected tF)\n", same(trail, "tF") ? "ok  " : "FAIL", trail);
    trailAt = 0;
    trail[0] = 0;
    nested();
    collided();
    caughtInFinally();
    raiseAtDispatch();
    probes();
#if defined(WK_SEHC_FAULTS) || defined(WK_SEHC_VMM) || defined(WK_SEHC_UNHANDLED)
    faulted();
    faultInCallee();
    faultInHandler();
#endif
#if defined(WK_SEHC_VMM) || defined(WK_SEHC_UNHANDLED)
    faultAtDispatchVmm();
    faultInWinwdm();
    faultWithFlags();
#endif
#ifdef WK_SEHC_VMM
    faultInLibrary();
#endif
    DbgPrint(NAME ": %d checks, %d failed\n", checks, failed);
#ifdef WK_SEHC_UNHANDLED
    DbgPrint(NAME ": a fault no handler takes\n");
    *nowhere = 7;
#endif
    return STATUS_SUCCESS;
}
