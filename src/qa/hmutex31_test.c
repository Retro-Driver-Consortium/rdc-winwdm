/* Host test of hmutex31.h, a hosted driver's mutex on NT 3.1 (record 0200),
 * over a dispatcher that does what the NT 3.1 kernel does: the level check
 * and stop of its own mutex, and the owner, recursion and abandonment of its
 * Mutant object. One thread runs at a time; "self" is the calling one.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <setjmp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NTAPI
#define VOID void
#define TRUE 1
#define FALSE 0
#define STATUS_SUCCESS 0
#define STATUS_ALERTED 0x101
#define STATUS_USER_APC 0xc0
#define STATUS_TIMEOUT 0x102
#define STATUS_MUTANT_NOT_OWNED ((NTSTATUS)0xC0000046u)
#define STATUS_MUTANT_LIMIT_EXCEEDED ((NTSTATUS)0xC0000191u)
typedef void *PVOID;
typedef unsigned char BOOLEAN, UCHAR, KIRQL, *PUCHAR;
typedef uintptr_t ULONG_PTR;
#define DISPATCH_LEVEL 2
typedef uint16_t USHORT, *PUSHORT;
typedef uint32_t ULONG;
typedef int32_t LONG, NTSTATUS, KPRIORITY;
typedef char KPROCESSOR_MODE;
typedef struct { int64_t QuadPart; } LARGE_INTEGER, *PLARGE_INTEGER;
typedef enum { Executive } KWAIT_REASON;
typedef enum { WaitAll, WaitAny } WAIT_TYPE;
typedef struct { int Unused; } KWAIT_BLOCK, *PKWAIT_BLOCK;
/* The kernel's own layout: DISPATCHER_HEADER, list, owner, level or flag. */
typedef struct { USHORT Type, Size; LONG Signal; uint32_t List[4]; ULONG Owner; union { ULONG Level; BOOLEAN Abandoned; } u; }
    KMUTEX, *PRKMUTEX;
typedef char KMUTEX_IS_20H[sizeof(KMUTEX) == 0x20 ? 1 : -1];

/* An exception leaves through every caller up to the driver's handler. */
static jmp_buf *handler;
static NTSTATUS raised;
static void raise_(NTSTATUS status) { raised = status; if (!handler) { printf("FAIL raise %x with no handler\n", (unsigned)status); exit(1); } longjmp(*handler, 1); }

static unsigned checks, stops, self = 1, waits, order, enterAt, leaveAt, waitAt, releaseAt;
static const char *part = "";
static int depth[4], level[4], freed, alert, depthAtWait;
static ULONG lastBoost;
static BOOLEAN lastWait;
static jmp_buf stop;
static void check(int ok, const char *text) { ++checks; if (!ok) { printf("FAIL %s: %s\n", part, text); exit(1); } }
#define CHECK(test) check((test) != 0, #test)

/* Each thread's own bytes: the IRQL of its next wait at WAIT_IRQL. */
#define WAIT_IRQL 0x1d1
static UCHAR threads[4][0x200];
#define ID(n) ((ULONG)(uintptr_t)threads[n])
static KIRQL irql, irqlAtLeave, irqlAfterWait;
static BOOLEAN held;                                            /* from a release with Wait TRUE to the next wait */
static PUCHAR KeGetCurrentThread(void) { return threads[self]; }
static VOID KeRaiseIrql(KIRQL to, KIRQL *old) { check(to >= irql, "raise"); *old = irql; irql = to; }
static VOID enter(VOID) { ++depth[self]; enterAt = ++order; }
static VOID leave(VOID) { check(!held, "the leave takes the kernel's lock"); --depth[self]; irqlAtLeave = irql; leaveAt = ++order; }

static int ready(PRKMUTEX m)
{
    if (m->Type == 3) {
        /* MUTEX_LEVEL_NUMBER_VIOLATION: at or below the thread's level. */
        if ((int)m->u.Level <= level[self] && m->Owner != ID(self)) { ++stops; longjmp(stop, 1); }
        return m->Signal > 0 || m->Owner == ID(self);
    }
    if (m->Type == 2) {
        if (m->Signal == INT32_MIN && m->Owner == ID(self)) raise_(STATUS_MUTANT_LIMIT_EXCEEDED);
        return m->Signal > 0 || m->Owner == ID(self);
    }
    return m->Signal > 0;
}
static ULONG take(PRKMUTEX m)
{
    ULONG status = 0;
    if (m->Type == 0) return 0;                                 /* a notification event */
    if (m->Type == 1) { m->Signal = 0; return 0; }
    if (--m->Signal == 0) {
        m->Owner = ID(self);
        if (m->Type == 3) level[self] = (int)m->u.Level;
        else if (m->u.Abandoned) { m->u.Abandoned = FALSE; status = 0x80; }
    }
    return status;
}
static NTSTATUS KeWaitForMultipleObjects(ULONG count, PVOID objects[], WAIT_TYPE type, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout, PKWAIT_BLOCK blocks)
{
    ULONG i, status = 0;
    (void)reason; (void)mode; (void)timeout;
    ++waits;
    waitAt = ++order;
    if (held) { held = FALSE; irql = threads[self][WAIT_IRQL]; }  /* the wait gives the caller's level back */
    irqlAfterWait = irql;
    check(count <= 3 || blocks != NULL, "wait blocks for more than three");
    check(depth[self] == depthAtWait, "kernel APCs free during the wait");
    if (alert && alertable) return alert == 2 ? STATUS_USER_APC : STATUS_ALERTED;
    if (type == WaitAny) {
        for (i = 0; i < count; ++i) if (ready(objects[i])) {
            status = i | take(objects[i]);
            if (freed) memset(objects[i], 0xff, sizeof(KMUTEX)); /* its owner may free it at once */
            return (NTSTATUS)status;
        }
        return STATUS_TIMEOUT;
    }
    for (i = 0; i < count; ++i) if (!ready(objects[i])) return STATUS_TIMEOUT;
    for (i = 0; i < count; ++i) status |= take(objects[i]);
    return (NTSTATUS)(status | (count - 1));                    /* the last one signalled ended it */
}
static NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason, KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    return KeWaitForMultipleObjects(1, &object, WaitAny, reason, mode, alertable, timeout, NULL);
}
static VOID KeInitializeMutex(PRKMUTEX m, ULONG l)
{
    memset(m, 0, sizeof(*m));
    m->Type = 3; m->Size = 0x20; m->Signal = 1; m->u.Level = l;
}
static LONG KeReleaseMutex(PRKMUTEX m, BOOLEAN wait)
{
    LONG was = m->Signal;
    lastWait = wait;
    if (++m->Signal == 1) { m->Owner = 0; level[self] = 0; }
    return was;
}
static VOID initMutant(PRKMUTEX m, BOOLEAN owned)
{
    m->Type = 2; m->Size = 0x20; m->Signal = !owned; m->Owner = owned ? ID(self) : 0; m->u.Abandoned = FALSE;
}
static LONG releaseMutant(PRKMUTEX m, KPRIORITY boost, BOOLEAN abandoned, BOOLEAN wait)
{
    LONG was = m->Signal;
    lastBoost = (ULONG)boost;
    lastWait = wait;
    releaseAt = ++order;
    if (abandoned) { m->Signal = 1; m->u.Abandoned = TRUE; }
    else {
        if (m->Owner != ID(self)) raise_(STATUS_MUTANT_NOT_OWNED);
        ++m->Signal;
    }
    if (m->Signal == 1) m->Owner = 0;
    if (wait) { held = TRUE; threads[self][WAIT_IRQL] = irql; irql = DISPATCH_LEVEL; }
    return was;
}

#include "hmutex31_under_test.h"

static KMUTEX a, b, event;
static LARGE_INTEGER now;
static void fresh(const char *name)
{
    part = name;
    memset(depth, 0, sizeof(depth)); memset(level, 0, sizeof(level));
    memset(&a, 0xcc, sizeof(a)); memset(&b, 0xcc, sizeof(b)); memset(&event, 0, sizeof(event));
    self = 1; order = freed = alert = 0; lastWait = 0; handler = NULL;
    mutantInit = initMutant; mutantRelease = releaseMutant; mutexEnter = enter; mutexLeave = leave;
    mutexWaitIrql = WAIT_IRQL; irql = 0; held = FALSE;
    mutexInitialize(&a, 0); mutexInitialize(&b, 0);
}
static NTSTATUS one(PVOID object) { depthAtWait = depth[self]; return mutexWaitOne(object, Executive, 0, TRUE, &now); }
static NTSTATUS many(ULONG n, PVOID *objects, WAIT_TYPE type) { static KWAIT_BLOCK blocks[64]; depthAtWait = depth[self]; return mutexWaitMany(n, objects, type, Executive, 0, TRUE, &now, n > 3 ? blocks : NULL); }

int main(void)
{
    PVOID list[65];
    KMUTEX native, program;
    ULONG i;

    part = "fault";
    /* The fault: the kernel's own mutex of level 0 stops at the first wait,
     * and one of level 1 at the second one held. */
    KeInitializeMutex(&native, 0);
    if (!setjmp(stop)) { KeWaitForSingleObject(&native, Executive, 0, FALSE, NULL); }
    CHECK(stops == 1);
    KeInitializeMutex(&native, 1); KeInitializeMutex(&a, 1);
    if (!setjmp(stop)) { CHECK(KeWaitForSingleObject(&native, Executive, 0, FALSE, NULL) == 0); KeWaitForSingleObject(&a, Executive, 0, FALSE, NULL); }
    CHECK(stops == 2);
    if (setjmp(stop)) { printf("FAIL %s: stop 0x0D\n", part); return 1; }

    fresh("two held");
    CHECK(a.Signal == 1 && one(&a) == 0 && one(&b) == 0 && depth[1] == 2 && a.Owner == ID(1) && b.Owner == ID(1));
    CHECK(mutexRelease(&a, FALSE) == 0 && depth[1] == 1 && mutexRelease(&b, FALSE) == 0 && !depth[1]);
    CHECK(a.Signal == 1 && b.Signal == 1 && stops == 2);

    fresh("recursion");
    CHECK(one(&a) == 0 && one(&a) == 0 && a.Signal == -1 && depth[1] == 2);
    self = 2; CHECK(one(&a) == STATUS_TIMEOUT && !depth[2]);
    self = 1; CHECK(mutexRelease(&a, FALSE) == -1 && depth[1] == 1);
    self = 2; CHECK(one(&a) == STATUS_TIMEOUT);
    self = 1; CHECK(mutexRelease(&a, FALSE) == 0 && !depth[1]);
    self = 2; CHECK(one(&a) == 0 && depth[2] == 1 && a.Owner == ID(2));

    fresh("order");
    CHECK(one(&a) == 0 && enterAt == waitAt + 1);
    CHECK(mutexRelease(&a, FALSE) == 0 && releaseAt < leaveAt && !lastWait && lastBoost == 1);
    /* Wait TRUE: the kernel is held from the release to the next wait, and
     * no APC can come from the leave to the release. */
    CHECK(one(&a) == 0 && one(&a) == 0 && mutexRelease(&a, TRUE) == -1 && lastWait && leaveAt + 1 == releaseAt && depth[1] == 1 &&
        irqlAtLeave == DISPATCH_LEVEL && irql == DISPATCH_LEVEL);
    CHECK(one(&event) == STATUS_TIMEOUT && irqlAfterWait == 0 && irql == 0);
    CHECK(mutexRelease(&a, TRUE) == 0 && lastWait && leaveAt + 1 == releaseAt && lastBoost == 1 && !depth[1]);
    CHECK(one(&b) == 0 && waitAt == releaseAt + 1 && depth[1] == 1 && irqlAfterWait == 0);
    irql = 1;
    CHECK(mutexRelease(&b, TRUE) == 0 && one(&event) == STATUS_TIMEOUT && irqlAfterWait == 1);
    irql = 0; mutexWaitIrql = 0;                                /* the place not known */
    CHECK(one(&b) == 0 && mutexRelease(&b, TRUE) == 0 && !lastWait && releaseAt < leaveAt && !irql && !depth[1]);

    fresh("place");
    {
        /* The start and the end of KeReleaseMutant in build 528, and the end twice. */
        static const UCHAR code[] = { 0x55, 0x64, 0xa1, 0x24, 0x01, 0, 0, 0x8b, 0xe8, 0x80, 0xfb, 0x01, 0x75, 0x0c, 0x8a, 0x44, 0x24, 0x13, 0x88, 0x85, 0xd1, 0x01, 0, 0, 0xeb, 0x0a,
            0x8a, 0x44, 0x24, 0x13, 0x50, 0xe8, 0, 0, 0, 0 };
        UCHAR twice[2 * sizeof(code)], other[sizeof(code)];
        memcpy(twice, code, sizeof(code)); memcpy(twice + sizeof(code), code, sizeof(code)); memcpy(other, code, sizeof(code));
        CHECK(mutexFindWaitIrql(code, sizeof(code)) == 0x1d1 && mutexFindWaitIrql(code, 24) == 0 && mutexFindWaitIrql(code, 25) == 0x1d1);
        CHECK(!mutexFindWaitIrql(twice, sizeof(twice)));
        other[21] = 0x11; CHECK(!mutexFindWaitIrql(other, sizeof(other)));
        other[21] = 0x01; other[24] = 0x90; CHECK(!mutexFindWaitIrql(other, sizeof(other)));
        other[24] = 0xeb; other[8] = 0xf0; CHECK(!mutexFindWaitIrql(other, sizeof(other)));    /* another register */
        other[8] = 0xe8; other[1] = 0x90; CHECK(!mutexFindWaitIrql(other, sizeof(other)));
    }

    fresh("not taken");
    self = 2; one(&a); self = 1;
    CHECK(one(&a) == STATUS_TIMEOUT && !depth[1]);
    alert = 1;
    CHECK(one(&a) == STATUS_ALERTED && !depth[1]);
    list[0] = &a; list[1] = &b;
    CHECK(many(2, list, WaitAny) == STATUS_ALERTED && !depth[1] && many(2, list, WaitAll) == STATUS_ALERTED && !depth[1]);
    alert = 2;
    CHECK(one(&a) == STATUS_USER_APC && many(2, list, WaitAny) == STATUS_USER_APC && many(2, list, WaitAll) == STATUS_USER_APC && !depth[1]);
    alert = 0;
    CHECK(many(2, list, WaitAll) == STATUS_TIMEOUT && !depth[1] && b.Signal == 1);

    fresh("other objects");
    enterAt = 0;
    CHECK(one(&event) == STATUS_TIMEOUT && !enterAt);
    initMutant(&program, FALSE);                                /* a program's own Mutant object */
    enterAt = 0;
    CHECK(one(&program) == 0 && !enterAt && !depth[1]);
    KeInitializeMutex(&native, 7);
    CHECK(one(&native) == 0 && !enterAt);
    CHECK(mutexRelease(&native, TRUE) == 0 && lastWait && !depth[1]);

    fresh("abandoned");
    a.u.Abandoned = TRUE;
    CHECK(one(&a) == 0x80 && depth[1] == 1);
    mutexRelease(&a, FALSE);
    a.u.Abandoned = TRUE;
    list[0] = &event; list[1] = &a;
    CHECK(many(2, list, WaitAny) == 0x81 && depth[1] == 1);
    mutexRelease(&a, FALSE);
    a.u.Abandoned = TRUE; list[0] = &b;
    CHECK(many(2, list, WaitAll) == 0x81 && depth[1] == 2);

    fresh("any");
    event.Signal = 1;
    list[0] = &event; list[1] = &a; list[2] = &b;
    CHECK(many(3, list, WaitAny) == 0 && !depth[1] && a.Signal == 1);
    event.Signal = 0;
    CHECK(many(3, list, WaitAny) == 1 && depth[1] == 1 && b.Signal == 1);
    freed = 1; list[1] = &event;
    CHECK(many(3, list, WaitAny) == 2 && depth[1] == 2);        /* b is gone by now */

    fresh("all");
    event.Signal = 1;
    list[0] = &a; list[1] = &event; list[2] = &b;
    CHECK(many(3, list, WaitAll) == 2 && depth[1] == 2);        /* the index names b alone */
    list[0] = list[2] = &event;
    CHECK(many(3, list, WaitAll) == 2 && depth[1] == 2);

    fresh("index");
    for (i = 0; i < 64; ++i) list[i] = &event;
    list[40] = &a; list[63] = &b;
    CHECK(many(64, list, WaitAny) == 40 && depth[1] == 1);
    self = 2; CHECK(many(64, list, WaitAny) == 63 && depth[2] == 1);
    list[64] = &a; waits = 0; enterAt = 0;
    self = 3; (void)many(65, list, WaitAny); CHECK(waits == 1 && !enterAt);

    fresh("raise");
    {
        jmp_buf outer;
        a.Signal = INT32_MIN; a.Owner = ID(1); list[0] = &a; list[1] = &b;
        if (!setjmp(outer)) { handler = &outer; one(&a); CHECK(!"the wait raises"); }
        CHECK(raised == STATUS_MUTANT_LIMIT_EXCEEDED && !depth[1]);
        if (!setjmp(outer)) { handler = &outer; many(2, list, WaitAll); CHECK(!"the wait for two raises"); }
        CHECK(!depth[1]);
        list[0] = &b; list[1] = &a;
        if (!setjmp(outer)) { handler = &outer; many(2, list, WaitAll); CHECK(!"the wait raises at the second"); }
        CHECK(!depth[1] && b.Signal == 1);
        a.Owner = ID(2); a.Signal = 0; raised = 0;
        if (!setjmp(outer)) { handler = &outer; mutexRelease(&a, FALSE); CHECK(!"the release raises"); }
        CHECK(raised == STATUS_MUTANT_NOT_OWNED && !depth[1] && a.Owner == ID(2));
        raised = 0;
        if (!setjmp(outer)) { handler = &outer; mutexRelease(&a, TRUE); CHECK(!"the release with a wait raises"); }
        CHECK(raised == STATUS_MUTANT_NOT_OWNED && !depth[1] && !lastWait && !irql);
        handler = NULL;
    }
    printf("hmutex31_test: %u checks passed\n", checks);
    return 0;
}
