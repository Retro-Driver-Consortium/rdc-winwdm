/* The driver host's WhStreamProbeAndLock (host/hstrlock.asm, design record
 * 0033, section 3.10, question 348) on the Windows build host, run by
 * installer/build_msvc.py's selftest group: the routine assembled with
 * WK_STRLOCK_POINTER, the kernel's MmProbeAndLockPages replaced by the fake
 * probe below and the kernel's RtlUnwind by the Win32 one (ntdll.dll's, the
 * same i386 handler chain at FS:[0] that the NT kernel keeps for a thread).
 * What is checked: a probe that returns leaves the MDL as it made it; one
 * that raises, by RaiseException, by a fault, non-continuable, or beneath
 * a __try of its own, returns with the MDL not locked and the failure said
 * once with its code; a __finally beneath it runs in the unwind and an
 * __except filter beneath it is asked; the chain at FS:[0], ESP and the
 * registers a caller keeps are as before; a call inside a call; the handler
 * passes on an exception it is unwound through or one flagged nested; two
 * threads in it at once. A reading in user mode on the build host, not
 * under the NT kernel; the guest reading on NT 4.0 is record 0033's step 6.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#define WhInterlockedAdd WK_ADD_FETCH
#define WhInterlockedCompareExchange WK_CMPXCHG
#define WhInterlockedFetchAdd WK_FETCH_ADD
#include "../host/hstrtrace.h"

#define LOCKED 0x0002                  /* MDL_PAGES_LOCKED, as ntddk.h has it */

typedef struct T_MDL {
    unsigned Flags;
    int Kind;
    int Mode, Operation;               /* what the probe was given */
    int Finally, Filter;
    int Failed;
    unsigned long Code;
    struct T_MDL *Inner;
} T_MDL;

enum { K_LOCK, K_RAISE, K_FAULT, K_NONCONT, K_FINALLY, K_FILTER, K_NESTED, K_YIELD_RAISE, K_MEET_RAISE };

void *WhStrLockProbeRoutine, *WhStrLockUnwindRoutine;
void __stdcall WhStreamProbeAndLock(void *mdl, int mode, int operation);
int __cdecl WhStrLockHandler(EXCEPTION_RECORD *record, void *frame, CONTEXT *context, void *dispatcher);

static volatile LONG failures, checks;
static WH_STREAM_LOCK_TRACE lockTrace;
static HANDLE traceReady, traceDone;
static long traceOwner, traceCount;

static void noPause(void) {}

static void tracePause(void)
{
    SetEvent(traceReady);
    WaitForSingleObject(traceDone, 5000);
}

static void check(int ok, const char *what)
{
    InterlockedIncrement((LONG *)&checks);
    if (!ok) {
        InterlockedIncrement((LONG *)&failures);
        printf("FAIL: %s\n", what);
    }
}

/* What the routine calls when the probe raised (host/hstrlockc.c's on NT). */
void __stdcall WhStreamLockFailed(void *mdl, long code)
{
    T_MDL *m = mdl;
    ++m->Failed;
    m->Code = (unsigned long)code;
    if (m->Kind == K_MEET_RAISE) {
        long count;
        long owner = WhStreamLockOverlap(&lockTrace, (long)GetCurrentThreadId(), tracePause, &count);
        if (owner) {
            traceOwner = owner;
            traceCount = count;
            SetEvent(traceDone);
        }
    }
}

static void *chainHead(void)
{
    void *head;
    __asm mov eax, fs:[0]
    __asm mov head, eax
    return head;
}

static int filterOnce(T_MDL *m)
{
    ++m->Filter;
    return EXCEPTION_CONTINUE_SEARCH;
}

static void __stdcall fakeProbe(void *mdl, int mode, int operation)
{
    T_MDL *m = mdl;
    m->Mode = mode;
    m->Operation = operation;
    switch (m->Kind) {
    case K_LOCK:
        m->Flags |= LOCKED;
        return;
    case K_MEET_RAISE:
    case K_RAISE:
        RaiseException(0xC0000005UL, 0, 0, NULL);
        break;
    case K_FAULT:
        *(volatile int *)(DWORD)16 = 1;
        break;
    case K_NONCONT:
        RaiseException(0xE0001234UL, EXCEPTION_NONCONTINUABLE, 0, NULL);
        break;
    case K_FINALLY:
        __try {
            RaiseException(0xC0000006UL, 0, 0, NULL);
        } __finally {
            ++m->Finally;
        }
        break;
    case K_FILTER:
        __try {
            RaiseException(0xC0000007UL, 0, 0, NULL);
        } __except (filterOnce(m)) {
            m->Flags |= 0x8000;        /* never: the filter passes it on */
        }
        break;
    case K_NESTED:
        /* A call of the routine inside the probe: the inner one catches its
         * own raise, then this probe locks. */
        WhStreamProbeAndLock(m->Inner, 0, 1);
        m->Flags |= LOCKED;
        return;
    case K_YIELD_RAISE:
        Sleep(0);
        RaiseException(0xC000009AUL, 0, 0, NULL);
        break;
    }
    m->Flags |= 0x4000;                /* never reached by a raise */
}

static void reset(T_MDL *m, int kind)
{
    memset(m, 0, sizeof(*m));
    m->Kind = kind;
}

/* One call with the caller's registers set and compared after, ESP with
 * them. */
static int callKept(T_MDL *m, int mode, int operation)
{
    int ok;
    __asm {
        push ebx
        push esi
        push edi
        mov ebx, 0x11111111
        mov esi, 0x22222222
        mov edi, 0x33333333
        mov ecx, esp
        push ecx
        push operation
        push mode
        push m
        call WhStreamProbeAndLock
        pop ecx
        xor eax, eax
        cmp ecx, esp
        jne bad
        cmp ebx, 0x11111111
        jne bad
        cmp esi, 0x22222222
        jne bad
        cmp edi, 0x33333333
        jne bad
        inc eax
    bad:
        pop edi
        pop esi
        pop ebx
        mov ok, eax
    }
    return ok;
}

static void one(int kind, unsigned long code, const char *what)
{
    T_MDL m;
    void *head = chainHead();
    char line[160];
    reset(&m, kind);
    m.Flags = 0x0001;                  /* a flag the probe does not own, kept */
    sprintf(line, "%s: registers and ESP kept", what);
    check(callKept(&m, 1, 2), line);
    sprintf(line, "%s: FS:[0] as before", what);
    check(chainHead() == head, line);
    sprintf(line, "%s: the probe given the mode and the operation", what);
    check(m.Mode == 1 && m.Operation == 2, line);
    if (kind == K_LOCK) {
        sprintf(line, "%s: locked, no failure said", what);
        check(m.Flags == (0x0001 | LOCKED) && !m.Failed, line);
    } else {
        sprintf(line, "%s: not locked, the probe's rest not run, the failure said once with its code", what);
        check(m.Flags == 0x0001 && m.Failed == 1 && m.Code == code, line);
    }
    if (kind == K_FINALLY) check(m.Finally == 1, "a __finally beneath the routine runs once in its unwind");
    if (kind == K_FILTER) check(m.Filter == 1, "an __except filter beneath the routine is asked once");
}

static void nested(void)
{
    T_MDL outer, inner;
    void *head = chainHead();
    reset(&outer, K_NESTED);
    reset(&inner, K_RAISE);
    outer.Inner = &inner;
    WhStreamProbeAndLock(&outer, 0, 0);
    check(inner.Failed == 1 && inner.Code == 0xC0000005UL && !(inner.Flags & LOCKED), "a call inside a call: the inner raise caught by the inner frame");
    check(!outer.Failed && (outer.Flags & LOCKED), "a call inside a call: the outer probe goes on and locks");
    check(chainHead() == head, "a call inside a call: FS:[0] as before");
}

/* The handler alone, with a record flagged for each case it passes on: it
 * answers ExceptionContinueSearch and leaves the registration untouched. */
static void passOn(void)
{
    static const DWORD flags[] = { 2 /* EXCEPTION_UNWINDING */, 4 /* EXCEPTION_EXIT_UNWIND */, 6, 0x10 /* EXCEPTION_NESTED_CALL */, 0x11 };
    unsigned i;
    for (i = 0; i < sizeof(flags) / sizeof(flags[0]); ++i) {
        EXCEPTION_RECORD r;
        DWORD frame[5] = { 0xAAAAAAAA, 0xBBBBBBBB, 0xCCCCCCCC, 0, 0 };
        char line[120];
        memset(&r, 0, sizeof(r));
        r.ExceptionCode = 0xC0000005UL;
        r.ExceptionFlags = flags[i];
        sprintf(line, "flags %lx: passed on, the registration untouched", (unsigned long)flags[i]);
        check(WhStrLockHandler(&r, frame, NULL, NULL) == 1 /* ExceptionContinueSearch */ &&
              frame[0] == 0xAAAAAAAA && frame[1] == 0xBBBBBBBB && frame[2] == 0xCCCCCCCC && !frame[3] && !frame[4], line);
    }
}

#define ROUNDS 3000
static volatile LONG started;

static DWORD WINAPI worker(void *parameter)
{
    int n, bad = 0, id = (int)(DWORD)parameter;
    void *head = chainHead();
    InterlockedIncrement((LONG *)&started);
    while (started < 2) Sleep(0);
    for (n = 0; n < ROUNDS; ++n) {
        T_MDL m;
        int kind = (n + id) % 3 == 0 ? K_LOCK : (n % 2 ? K_YIELD_RAISE : K_FAULT);
        reset(&m, kind);
        m.Inner = (T_MDL *)(DWORD)id;
        WhStreamProbeAndLock(&m, id, n & 1);
        if (m.Mode != id || m.Operation != (n & 1) || m.Inner != (T_MDL *)(DWORD)id) ++bad;
        else if (kind == K_LOCK && (m.Flags != LOCKED || m.Failed)) ++bad;
        else if (kind != K_LOCK && (m.Flags || m.Failed != 1 ||
                 m.Code != (kind == K_FAULT ? 0xC0000005UL : 0xC000009AUL))) ++bad;
        if (chainHead() != head) ++bad;
    }
    check(!bad, id ? "two threads at once: the second's every call" : "two threads at once: the first's every call");
    return 0;
}

static DWORD WINAPI traceWorker(void *unused)
{
    T_MDL m;
    void *head = chainHead();
    (void)unused;
    reset(&m, K_MEET_RAISE);
    WhStreamProbeAndLock(&m, 0, 1);
    check(m.Failed == 1 && m.Code == 0xC0000005UL && !m.Flags && chainHead() == head,
          "overlap: the failed probe returned with its own frame unwound");
    return 0;
}

static void traceOverlap(void)
{
    HANDLE first = NULL, second = NULL;
    DWORD firstId, secondId;
    long count;
    check(!WhStreamLockOverlap(&lockTrace, 1, noPause, &count) &&
          count == 1 && lockTrace.Active == 0 && lockTrace.Thread == 0,
          "trace: a lone call leaves no witness");
    lockTrace.Active = 1;
    lockTrace.Thread = 1;
    check(!WhStreamLockOverlap(&lockTrace, 1, noPause, &count) &&
          count == 2 && lockTrace.Active == 1 && lockTrace.Thread == 1,
          "trace: a call on the same thread is not overlap");
    lockTrace.Active = 0;
    lockTrace.Thread = 0;
    traceReady = CreateEvent(NULL, TRUE, FALSE, NULL);
    traceDone = CreateEvent(NULL, TRUE, FALSE, NULL);
    if (traceReady && traceDone)
        first = CreateThread(NULL, 0, traceWorker, NULL, 0, &firstId);
    if (first && WaitForSingleObject(traceReady, 5000) == WAIT_OBJECT_0)
        second = CreateThread(NULL, 0, traceWorker, NULL, 0, &secondId);
    if (second) {
        WaitForSingleObject(second, INFINITE);
        CloseHandle(second);
    }
    if (first) {
        WaitForSingleObject(first, INFINITE);
        CloseHandle(first);
    }
    check(second && firstId != secondId && traceOwner == (long)firstId && traceCount == 2 &&
          lockTrace.Active == 0 && lockTrace.Thread == -1,
          "trace: two threads in the failed-probe return and neither left active");
    if (traceReady) CloseHandle(traceReady);
    if (traceDone) CloseHandle(traceDone);
}

int __cdecl main(void)
{
    HANDLE threads[2];
    int i;
    WhStrLockProbeRoutine = (void *)fakeProbe;
    WhStrLockUnwindRoutine = (void *)GetProcAddress(GetModuleHandleA("ntdll.dll"), "RtlUnwind");
    if (!WhStrLockUnwindRoutine) {
        printf("FAIL: no RtlUnwind in ntdll.dll\n");
        return 1;
    }
    one(K_LOCK, 0, "a probe that locks");
    one(K_RAISE, 0xC0000005UL, "a raise");
    one(K_FAULT, 0xC0000005UL, "a fault");
    one(K_NONCONT, 0xE0001234UL, "a non-continuable raise");
    one(K_FINALLY, 0xC0000006UL, "a raise under a __finally");
    one(K_FILTER, 0xC0000007UL, "a raise under an __except that passes it on");
    nested();
    passOn();
    traceOverlap();
    for (i = 0; i < 2; ++i) {
        threads[i] = CreateThread(NULL, 0, worker, (void *)(DWORD)i, 0, NULL);
        check(threads[i] != NULL, "a thread started");
    }
    WaitForMultipleObjects(2, threads, TRUE, INFINITE);
    for (i = 0; i < 2; ++i) CloseHandle(threads[i]);
    if (failures) {
        printf("%ld of %ld checks failed\n", (long)failures, (long)checks);
        return 1;
    }
    printf("PASS: %ld checks of the driver host's WhStreamProbeAndLock: a lock, raises, a fault, a non-continuable raise, a __finally and a filter beneath it, a call inside a call, the handler passing on, two threads at once.\n", (long)checks);
    return 0;
}
