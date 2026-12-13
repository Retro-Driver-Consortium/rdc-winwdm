/* sehw32: kernel/wkseh.c's handlers under real compiled frames (design
 * record 0007, section 5). A Win32 console program built by MSVC 6.0 on the
 * build host (installer/build_msvc.py, group selftest), twice: sehcrt.exe
 * (WK_SEH_CRT) with the compiler's own handlers, and sehw32.exe with
 * kernel/wkseh.c's and kernel/wkseh.asm's _except_handler3, _local_unwind2,
 * _global_unwind2 and _abnormal_termination linked before the compiler's
 * library. Its routines are compiled with __try, __except and __finally by
 * the compiler itself; the system's own dispatcher delivers each exception
 * (RaiseException, and a fault) and the system's RtlUnwind unwinds; then,
 * in sehw32.exe, the same cases again with kernel/wkseh_disp.c's
 * RtlRaiseException and RtlUnwind over the same frames (record 0007,
 * section 4, step 5), the faults still the system's to deliver. Each
 * case's order of what ran is checked against the same expected string in
 * both programs, so that the compiler's handlers stand as the oracle. Exit
 * status: the number of failed checks. sehw32.exe links no C library
 * (its entry is sehEntry), so that none of the compiler's handlers is in it;
 * its output is written with wvsprintfA and WriteFile.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "../kernel/wkseh.h"

#ifndef WK_SEH_CRT
#include "../kernel/wkseh_disp.h"
int __cdecl _except_handler3(void *record, WK_SEH3 *registration, void *context, void *dispatcher);

/* What wkseh.asm's _global_unwind2 calls (WK_SEH_POINTER). */
void (__stdcall *WkSehUnwindRoutine)(void *, void *, void *, void *);

/* wkseh_disp.c's backend here: the thread's own chain; an exception no
 * handler took ends the program. */
int WkSehActive(void) { return 1; }
void WkSehUnhandled(WK_SEH_RECORD *record)
{
    char line[80];
    DWORD written;
    int n = wsprintfA(line, "FAIL an exception no handler took: %08lx\n", (unsigned long)record->Code);
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, (DWORD)n, &written, NULL);
    ExitProcess(99);
}
void WkSehInvalidContext(unsigned int esp, unsigned int previous, void *context)
{
    (void)esp;
    (void)previous;
    (void)context;
    ExitProcess(98);
}
static int ownDispatcher;
#endif

/* A continuable raise: the system's, or in the second pass this repository's. */
static void raiseIt(DWORD code)
{
#ifndef WK_SEH_CRT
    if (ownDispatcher) {
        WK_SEH_RECORD record;
        WkSehZero(&record, sizeof(record));
        record.Code = code;
        WkRtlRaiseException(&record);
        return;
    }
#endif
    RaiseException(code, 0, 0, NULL);
}
int __cdecl _abnormal_termination(void);

static int failed, checks;

static void say(const char *format, ...)
{
    char line[400];
    DWORD written;
    va_list arguments;
    int n;
    va_start(arguments, format);
    n = wvsprintfA(line, format, arguments);
    va_end(arguments);
    if (n > 0) WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), line, (DWORD)n, &written, NULL);
}
static char trail[256];
static int trailAt;

static void step(int c)
{
    if (trailAt < (int)sizeof(trail) - 1) trail[trailAt++] = (char)c;
    trail[trailAt] = 0;
}

static void expect(const char *name, const char *want)
{
    ++checks;
    if (lstrcmpA(trail, want)) {
        ++failed;
        say("FAIL %s: %s, expected %s\n", name, trail, want);
    } else {
        say("ok   %s: %s\n", name, trail);
    }
    trailAt = 0;
    trail[0] = 0;
}

static void check(const char *name, int ok)
{
    ++checks;
    if (!ok) ++failed;
    say("%s %s\n", ok ? "ok  " : "FAIL", name);
}

#define CODE_A 0xE0000001
#define CODE_B 0xE0000002

static DWORD lastCode;
static int seenAbnormal;

static int filterOf(DWORD code, DWORD want, int answer, char mark)
{
    step(mark);
    lastCode = code;
    return code == want ? answer : EXCEPTION_CONTINUE_SEARCH;
}

#ifndef WK_SEH_CRT
/* 1. Our handler is the one on the chain. */
static void whoseHandler(void)
{
    void *handler = NULL;
    __try {
        WK_SEH_REG *head = WkSehHead();
        handler = head->Handler;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    check("the frame's handler is wkseh.c's _except_handler3", handler == (void *)_except_handler3);
}
#endif

/* 2. A raise taken by the filter's answer 1. */
static void raised(void)
{
    __try {
        step('t');
        raiseIt(CODE_A);
        step('X');
    } __except (filterOf(GetExceptionCode(), CODE_A, EXCEPTION_EXECUTE_HANDLER, 'f')) {
        step('h');
    }
    step('e');
    expect("raise, execute handler", "tfhe");
}

/* 3. A fault taken. */
static void faulted(void)
{
    volatile int *nothing = NULL;
    __try {
        step('t');
        *nothing = 1;
        step('X');
    } __except (filterOf(GetExceptionCode(), EXCEPTION_ACCESS_VIOLATION, EXCEPTION_EXECUTE_HANDLER, 'f')) {
        step('h');
    }
    expect("fault, execute handler", "tfh");
}

/* 4. Continue execution from a filter. */
static void continued(void)
{
    __try {
        raiseIt(CODE_A);
        step('c');
    } __except (filterOf(GetExceptionCode(), CODE_A, EXCEPTION_CONTINUE_EXECUTION, 'f')) {
        step('X');
    }
    expect("continue execution", "fc");
}

/* 5. Nested levels in one routine: the inner filter searches on, the inner
 * __finally runs before the outer handler, abnormally. */
static void levels(void)
{
    __try {
        __try {
            __try {
                raiseIt(CODE_B);
            } __finally {
                step(_abnormal_termination() ? 'F' : 'n');
            }
        } __except (filterOf(GetExceptionCode(), CODE_A, EXCEPTION_EXECUTE_HANDLER, 'i')) {
            step('X');
        }
    } __except (filterOf(GetExceptionCode(), CODE_B, EXCEPTION_EXECUTE_HANDLER, 'o')) {
        step('h');
    }
    expect("levels: inner search, finally, outer handler", "ioFh");
}

/* 6. A callee's __finally run by the global unwind. */
static void callee(void)
{
    __try {
        step('c');
        raiseIt(CODE_A);
    } __finally {
        step(_abnormal_termination() ? 'F' : 'n');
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

/* 7. A __finally on the normal path, and on a return out of the __try. */
static void normal(void)
{
    __try {
        step('t');
    } __finally {
        step(_abnormal_termination() ? 'F' : 'n');
    }
    expect("finally on the normal path", "tn");
}

static int returned(void)
{
    __try {
        step('t');
        return 7;
    } __finally {
        step(_abnormal_termination() ? 'F' : 'n');
    }
    return 0;
}

/* 8. A raise inside a filter: the filter is asked again for the nested
 * exception, marked nested ('n'), and searches on; an outer routine's
 * handler takes it, the inner routine's __finally run. */
static int raised8;

static int raisingFilter(DWORD flags)
{
    if (raised8) {
        step(flags & WK_SEH_NESTED_CALL ? 'n' : 'f');
        return EXCEPTION_CONTINUE_SEARCH;
    }
    raised8 = 1;
    step('f');
    raiseIt(CODE_B);
    return EXCEPTION_EXECUTE_HANDLER;
}

static void innerNested(void)
{
    __try {
        __try {
            raiseIt(CODE_A);
        } __finally {
            step(_abnormal_termination() ? 'F' : 'n');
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

/* 9. A raise inside a __finally that an unwind runs: the second exception
 * is taken outside; the routine's outer __finally still runs once. */
static void collidingCallee(void)
{
    __try {
        __try {
            raiseIt(CODE_A);
        } __finally {
            step('1');
            raiseIt(CODE_B);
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

/* 9b. An exception taken inside a __finally that an unwind runs: the
 * unwind goes on, the routine's outer __finally runs too. */
/* The compiler takes no __except inside a __finally: the catch is a
 * routine of its own. */
static void catchB(void)
{
    __try {
        raiseIt(CODE_B);
    } __except (filterOf(GetExceptionCode(), CODE_B, EXCEPTION_EXECUTE_HANDLER, 'i')) {
        step('j');
    }
}

static void caughtInFinallyCallee(void)
{
    __try {
        __try {
            raiseIt(CODE_A);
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

/* 10. GetExceptionInformation: the record and the context. */
static void information(void)
{
    DWORD argument = 0x1234;
    DWORD code = 0, count = 0;
    DWORD seen = 0;
    __try {
        RaiseException(CODE_A, 0, 1, &argument);
    } __except (code = ((EXCEPTION_POINTERS *)GetExceptionInformation())->ExceptionRecord->ExceptionCode,
                count = ((EXCEPTION_POINTERS *)GetExceptionInformation())->ExceptionRecord->NumberParameters,
                seen = ((EXCEPTION_POINTERS *)GetExceptionInformation())->ExceptionRecord->ExceptionInformation[0],
                ((EXCEPTION_POINTERS *)GetExceptionInformation())->ContextRecord != NULL) {
    }
    check("GetExceptionInformation gives the record and a context", code == CODE_A && count == 1 && seen == 0x1234);
}

#ifndef WK_SEH_CRT
/* 11. This repository's RtlRaiseException and RtlUnwind, their context:
 * the caller's flags and segment registers captured and, on continuing,
 * given back; the return value in the context the unwind handlers see; a
 * handler that pops its arguments (stdcall, as the system's own on this
 * thread's chain do) called as well as one that does not. Registrations of
 * this routine's own, as a driver's handler would be. */
#define STATUS_FLAGS 0x8d5UL           /* CF PF AF ZF SF OF */
static DWORD seenFlags, seenDs, seenEs, seenFs, seenGs, seenEax;

static int __cdecl contextHandler(void *record, void *frame, void *context, void *dispatcher)
{
    CONTEXT *c = (CONTEXT *)context;
    (void)frame; (void)dispatcher;
    if (((WK_SEH_RECORD *)record)->Flags & WK_SEH_UNWIND_FLAGS) {
        seenEax = c->Eax;
        return 1;                      /* ExceptionContinueSearch */
    }
    seenFlags = c->EFlags;
    seenDs = c->SegDs; seenEs = c->SegEs; seenFs = c->SegFs; seenGs = c->SegGs;
    return 0;                          /* ExceptionContinueExecution */
}

static int popped;
static int __stdcall poppingHandler(void *record, void *frame, void *context, void *dispatcher)
{
    (void)record; (void)frame; (void)context; (void)dispatcher;
    ++popped;
    return 1;                          /* ExceptionContinueSearch */
}

static void contexts(void)
{
    WK_SEH_REG reg, two[2];            /* two[0] below two[1] */
    DWORD kept = 0x600dc0de;
    WK_SEH_RECORD record;
    DWORD before = 0, after = 0, sDs = 0, sEs = 0, sFs = 0, sGs = 0;
    WK_SEH_RECORD *pointer = &record;
    WkSehZero(&record, sizeof(record));
    record.Code = CODE_A;
    reg.Next = WkSehHead();
    reg.Handler = (void *)contextHandler;
    WkSehSetHead(&reg);
    __asm {
        push pointer
        xor eax, eax
        dec eax
        add eax, 1                     ; CF, ZF, PF and AF set
        pushfd
        pop ecx
        mov before, ecx
        call WkRtlRaiseException
        pushfd
        pop ecx
        mov after, ecx
    }
    WkSehSetHead(reg.Next);
    check("raise: the context has the caller's flags", (seenFlags & STATUS_FLAGS) == (before & STATUS_FLAGS) && (before & 0x41) == 0x41);
    check("raise: continued with the caller's flags", (after & STATUS_FLAGS) == (before & STATUS_FLAGS));
    __asm {
        xor eax, eax
        mov ax, ds
        mov sDs, eax
        mov ax, es
        mov sEs, eax
        mov ax, fs
        mov sFs, eax
        mov ax, gs
        mov sGs, eax
    }
    check("raise: the context has the segment registers", seenDs == sDs && seenEs == sEs && seenFs == sFs && seenGs == sGs);
    two[1].Next = WkSehHead();
    two[1].Handler = (void *)poppingHandler;
    two[0].Next = &two[1];
    two[0].Handler = (void *)contextHandler;
    WkSehSetHead(&two[0]);
    seenEax = 0;
    popped = 0;
    WkRtlUnwind(two[1].Next, 0, NULL, (void *)0x5a5a1234);
    check("unwind: the handlers' context has the return value in EAX", seenEax == 0x5a5a1234UL);
    check("unwind: a handler that pops its arguments called once, the walk going on after it", popped == 1 && kept == 0x600dc0de);
    check("unwind: the head left at the target", WkSehHead() == two[1].Next);
    WkSehSetHead(two[1].Next);
}
#endif

static void cases(void)
{
    raised();
    faulted();
    continued();
    levels();
    caller();
    normal();
    check("return out of a __try runs the __finally abnormally", returned() == 7 && !lstrcmpA(trail, "tF"));
    trailAt = 0;
    trail[0] = 0;
    nested();
    collided();
    caughtInFinally();
    information();
}

int __cdecl main(void)
{
#ifndef WK_SEH_CRT
    HMODULE kernel = GetModuleHandleA("kernel32.dll");
    WkSehUnwindRoutine = (void (__stdcall *)(void *, void *, void *, void *))GetProcAddress(kernel, "RtlUnwind");
    check("kernel32 exports RtlUnwind", WkSehUnwindRoutine != NULL);
    if (!WkSehUnwindRoutine) return 1;
    whoseHandler();
#else
    say("sehcrt: the compiler's own handlers\n");
#endif
    cases();
#ifndef WK_SEH_CRT
    say("sehw32: the same with this repository's RtlRaiseException and RtlUnwind\n");
    ownDispatcher = 1;
    raised8 = 0;
    WkSehUnwindRoutine = (void (__stdcall *)(void *, void *, void *, void *))WkRtlUnwind;
    cases();
    contexts();
#endif
    (void)seenAbnormal;
    (void)lastCode;
    say("sehw32: %d checks, %d failed\n", checks, failed);
    return failed;
}

#ifndef WK_SEH_CRT
void __cdecl sehEntry(void)
{
    ExitProcess((UINT)main());
}
#endif
