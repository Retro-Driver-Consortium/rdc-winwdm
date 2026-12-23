/* sehw32: kernel/wkseh.c's handlers under real compiled frames (design
 * record 0007, section 5). A Win32 console program built by MSVC 6.0 on the
 * build host (installer/build_msvc.py, group selftest), three times:
 * sehcrt.exe (WK_SEH_CRT) with the compiler's own handlers, and sehw32.exe with
 * kernel/wkseh.c's and kernel/wkseh.asm's _except_handler3, _local_unwind2,
 * _global_unwind2 and _abnormal_termination linked before the compiler's
 * library. Its routines are compiled with __try, __except and __finally by
 * the compiler itself; the system's own dispatcher delivers each exception
 * (RaiseException, and a fault) and the system's RtlUnwind unwinds; then,
 * in sehw32.exe, the same cases again with kernel/wkseh_disp.c's
 * RtlRaiseException and RtlUnwind over the same frames (record 0007,
 * section 4, step 5), the faults still the system's to deliver; and
 * sehhost.exe (WK_HOST), the same handlers and then the dispatcher as
 * WDMHOST.SYS builds and has it on NT 3.1 and 3.5 (record 0185, section 3.3):
 * entered by wkseh.asm's WkHostRaiseException, with the system's RtlUnwind.
 * Each case's order of what ran is checked against the same expected string in
 * every program, so that the compiler's handlers stand as the oracle. Exit
 * status: the number of failed checks. sehw32.exe and sehhost.exe link no C
 * library (the entry is sehEntry), so that none of the compiler's handlers is
 * in them; their output is written with wvsprintfA and WriteFile.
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
static int ownDispatcher;              /* this repository's raise: the VMM backend's, or with WK_HOST the driver host's */

/* wkseh.asm's WkHostRaiseException and what it asks the host. */
#ifdef WK_HOST
/* The host assembles no unwinding entry; the pointer form of wkseh.asm does. */
void __cdecl WkSehUnwindCore(WK_SEH_REG *target, WK_SEH_RECORD *given, void *context)
{
    (void)target;
    (void)given;
    (void)context;
    ExitProcess(97);
}
#endif
unsigned long WkSehHostReady = 1;
static DWORD level, fell, fellEax, fellEcx, fellEdx, fellFlags;
/* Out of a raise made inside a dispatch, which nothing continues: back to
 * where onDeepStack left its own stack. */
static DWORD escapes, fellCode, deepEsp, deepEbp, deepBack;
static __declspec(naked) void leaveDeep(void)
{
    __asm {
        mov esp, deepEsp
        mov ebp, deepEbp
        jmp deepBack
    }
}
static __declspec(naked) void levelRoutine(void)
{
    __asm {                            /* all it may change, changed */
        mov ecx, 0c0c0c0c0h
        mov edx, 0d0d0d0d0h
        xor eax, eax
        mov eax, level
        ret
    }
}
void (*WkSehIrqlRoutine)(void) = (void (*)(void))levelRoutine;
/* Entered as the driver's call was; it writes nothing on the stack but the
 * flags it reads. */
__declspec(naked) void __stdcall WkHostRaiseFallback(WK_SEH_RECORD *record)
{
    (void)record;
    __asm {
        mov fellEax, eax
        mov fellEcx, ecx
        mov fellEdx, edx
        pushfd
        pop fellFlags
        inc fell
        cmp escapes, 0
        jne deep
        ret 4
    deep:
        mov eax, [esp+4]
        mov eax, [eax]                 ; the record's code
        mov fellCode, eax
        jmp leaveDeep
    }
}
#endif

/* A continuable raise: the system's, or in the later passes this repository's. */
static void raiseIt(DWORD code)
{
#ifndef WK_SEH_CRT
    if (ownDispatcher) {
        WK_SEH_RECORD record;
        WkSehZero(&record, sizeof(record));
        record.Code = code;
#ifdef WK_HOST
        WkHostRaiseException(&record);
#else
        WkRtlRaiseException(&record);
#endif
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

#if !defined(WK_SEH_CRT) && !defined(WK_HOST)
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

#ifdef WK_HOST
/* 12. The host's entry alone: what it hands on, and when it does not. */
static CONTEXT seenContext;
static DWORD handled, newEax, raiseEsp, site, back[7], entryEsp;
static WK_SEH_RECORD hostRecord;
static int __cdecl hostHandler(void *record, void *frame, void *context, void *dispatcher)
{
    CONTEXT *c = (CONTEXT *)context;
    (void)record; (void)frame; (void)dispatcher;
    ++handled;
    seenContext = *c;
    if (newEax) c->Eax = newEax;
    c->Esp += raiseEsp;
    return 0;                          /* ExceptionContinueExecution */
}

/* The call as a driver makes it, every register known, carry and zero set. */
#pragma warning(disable:4731)              /* EBP is given back */
static void hostCall(void)
{
    __asm {
        push ebp
        push ebx
        push esi
        push edi
        sub esp, 64                    ; room for a raised ESP and what is written below it
        lea eax, landed
        mov site, eax
        mov entryEsp, esp
        push offset hostRecord
        mov ecx, 0c1c2c3c4h
        mov edx, 0d1d2d3d4h
        mov ebx, 0b1b2b3b4h
        mov esi, 051525354h
        mov edi, 0d5d6d7d8h
        mov ebp, 0e1e2e3e4h
        mov eax, 0a1a2a3a4h
        cmp eax, eax
        stc
        call WkHostRaiseException
    landed:
        pushfd
        pop back[24]
        mov back[0], eax
        mov back[4], ecx
        mov back[8], edx
        mov back[12], ebx
        mov back[16], esp
        mov back[20], ebp
        mov esp, entryEsp
        add esp, 64
        pop edi
        pop esi
        pop ebx
        pop ebp
    }
}
#pragma warning(default:4731)

static DWORD smallStack[0x1400 / 4];
static void onSmallStack(DWORD room)
{
    static DWORD oldEsp, oldLimit, oldBase, oldHead, smallAt, smallFrom, smallTo;
    smallFrom = (DWORD)smallStack;
    smallTo = smallFrom + sizeof(smallStack);
    smallAt = smallFrom + room;
    __asm {
        mov eax, fs:[0]
        mov oldHead, eax
        mov eax, fs:[4]
        mov oldBase, eax
        mov eax, fs:[8]
        mov oldLimit, eax
        mov oldEsp, esp
        mov eax, smallFrom
        mov fs:[8], eax
        mov eax, smallTo
        mov fs:[4], eax
        mov eax, -1
        mov fs:[0], eax
        mov esp, smallAt
        push offset hostRecord
        call WkHostRaiseException
        mov esp, oldEsp
        mov eax, oldHead
        mov fs:[0], eax
        mov eax, oldBase
        mov fs:[4], eax
        mov eax, oldLimit
        mov fs:[8], eax
    }
}

/* 13. The raises the dispatcher makes itself: hostRecord raised with room
 * bytes above the stack's limit, a handler near its base. */
static DWORD deepStack[0x4000 / 4];
static int deepAnswer, deepHandled;
static WK_SEH_RECORD deepSeen;
static int __cdecl deepHandler(void *record, void *frame, void *context, void *dispatcher)
{
    (void)frame; (void)context; (void)dispatcher;
    if (++deepHandled == 1) return deepAnswer;
    deepSeen = *(WK_SEH_RECORD *)record;
    leaveDeep();
    return 1;
}

static void onDeepStack(DWORD room, int answer)
{
    static DWORD oldLimit, oldBase, oldHead, deepAt, deepFrom, deepTo;
    WK_SEH_REG *reg = (WK_SEH_REG *)(deepStack + sizeof(deepStack) / 4 - 4);
    WkSehZero(&hostRecord, sizeof(hostRecord));
    hostRecord.Code = CODE_A;
    hostRecord.Flags = WK_SEH_NONCONTINUABLE;
    WkSehZero(&deepSeen, sizeof(deepSeen));
    reg->Next = WK_SEH_END;
    reg->Handler = (void *)deepHandler;
    deepAnswer = answer;
    deepHandled = 0;
    fell = fellCode = 0;
    escapes = 1;
    deepFrom = (DWORD)deepStack;
    deepTo = deepFrom + sizeof(deepStack);
    deepAt = deepFrom + room;
    __asm {
        push ebx
        push esi
        push edi
        mov eax, fs:[0]
        mov oldHead, eax
        mov eax, fs:[4]
        mov oldBase, eax
        mov eax, fs:[8]
        mov oldLimit, eax
        mov deepEsp, esp
        mov deepEbp, ebp
        lea eax, cameBack
        mov deepBack, eax
        mov eax, deepFrom
        mov fs:[8], eax
        mov eax, deepTo
        mov fs:[4], eax
        mov eax, reg
        mov fs:[0], eax
        mov esp, deepAt
        push offset hostRecord
        call WkHostRaiseException
        mov esp, deepEsp
    cameBack:
        mov eax, oldHead
        mov fs:[0], eax
        mov eax, oldBase
        mov fs:[4], eax
        mov eax, oldLimit
        mov fs:[8], eax
        pop edi
        pop esi
        pop ebx
    }
    escapes = 0;
}

static void ownRaises(void)
{
    level = 0;
    onDeepStack(0x3000, 0);
    check("dispatcher's raise: with room, dispatched with the first record chained",
          deepHandled == 2 && !fell && deepSeen.Code == 0xc0000025 && deepSeen.Record == &hostRecord);
    onDeepStack(0x3000, 7);
    check("dispatcher's raise: an invalid disposition the same",
          deepHandled == 2 && !fell && deepSeen.Code == 0xc0000026 && deepSeen.Record == &hostRecord);
    /* Room for the first raise and not for one inside it. */
    onDeepStack(0x1100, 0);
    check("dispatcher's raise: too little room left, the status alone", deepHandled == 1 && fell == 1 && fellCode == 0xc0000025);
    onDeepStack(0x1100, 7);
    check("dispatcher's raise: too little room for the invalid disposition's",
          deepHandled == 1 && fell == 1 && fellCode == 0xc0000026);
}

static void hostEntry(void)
{
    WK_SEH_REG reg;
    WK_SEH_REG *keep = WkSehHead();
    int i, clean = 1, written = 0;
    reg.Next = keep;
    reg.Handler = (void *)hostHandler;
    WkSehZero(&hostRecord, sizeof(hostRecord));
    hostRecord.Code = CODE_A;
    WkSehSetHead(&reg);
    level = 0;
    hostCall();
    check("host entry: dispatched, not the fallback", handled == 1 && !fell);
    check("host entry: the context has the caller's registers",
          seenContext.Eax == 0xa1a2a3a4 && seenContext.Ecx == 0xc1c2c3c4 && seenContext.Edx == 0xd1d2d3d4 &&
          seenContext.Ebx == 0xb1b2b3b4 && seenContext.Esi == 0x51525354 && seenContext.Edi == 0xd5d6d7d8 &&
          seenContext.Ebp == 0xe1e2e3e4);
    check("host entry: and the caller's flags", (seenContext.EFlags & 0x441) == 0x41);
    check("host entry: the address is the caller's call site",
          (DWORD)hostRecord.Address == site && seenContext.Eip == site && seenContext.Esp == entryEsp);
    check("host entry: continued with every register", back[0] == 0xa1a2a3a4 && back[1] == 0xc1c2c3c4 && back[2] == 0xd1d2d3d4 &&
          back[3] == 0xb1b2b3b4 && back[4] == entryEsp && back[5] == 0xe1e2e3e4 && (back[6] & 0x441) == 0x41);
    newEax = 0x12345678;
    raiseEsp = 8;
    level = 1;
    hostCall();
    check("host entry: APC_LEVEL dispatched, a changed EAX and a raised ESP given back",
          handled == 2 && !fell && back[0] == 0x12345678 && back[4] == entryEsp + 8);
    newEax = raiseEsp = 0;

    /* The fallback, entered as the caller called. */
    level = 2;
    hostCall();
    check("host entry: DISPATCH_LEVEL falls back", handled == 2 && fell == 1);
    check("host entry: the fallback has the caller's registers and flags",
          fellEax == 0xa1a2a3a4 && fellEcx == 0xc1c2c3c4 && fellEdx == 0xd1d2d3d4 && (fellFlags & 0x441) == 0x41 &&
          back[4] == entryEsp && back[3] == 0xb1b2b3b4);
    level = 31;
    hostCall();
    check("host entry: above it too", handled == 2 && fell == 2);
    level = 0;
    WkSehHostReady = 0;
    hostCall();
    WkSehHostReady = 1;
    check("host entry: the start's check failed", handled == 2 && fell == 3);
    WkSehSetHead((WK_SEH_REG *)smallStack);
    hostCall();
    WkSehSetHead(&reg);
    check("host entry: a chain off the stack", handled == 2 && fell == 4);
    for (i = 0; i < (int)(sizeof(smallStack) / 4); ++i) smallStack[i] = 0x5a5a5a5a;
    onSmallStack(0xc00);
    check("host entry: too little room", handled == 2 && fell == 5);
    for (i = 0; i < 0xc00 / 4; ++i) {
        if (smallStack[i] == 0x5a5a5a5a) continue;
        ++written;
        if (i < 0xc00 / 4 - 6) clean = 0;      /* argument, return address, and the four words saved */
    }
    check("host entry: nothing written past the four words", clean && written == 6);
    WkSehSetHead(keep);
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
#if !defined(WK_SEH_CRT) && !defined(WK_HOST)
    say("sehw32: the same with this repository's RtlRaiseException and RtlUnwind\n");
    ownDispatcher = 1;
    raised8 = 0;
    WkSehUnwindRoutine = (void (__stdcall *)(void *, void *, void *, void *))WkRtlUnwind;
    cases();
    contexts();
#elif defined(WK_HOST)
    say("sehhost: the driver host's pair: this RtlRaiseException by its own entry, the system's RtlUnwind\n");
    ownDispatcher = 1;
    raised8 = 0;
    cases();
    hostEntry();
    ownRaises();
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
