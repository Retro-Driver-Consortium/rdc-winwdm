/* Host test of kernel/wkseh.c, the compiler's handlers (design record 0007,
 * section 5): _except_handler3 and _local_unwind2 over registrations, scope
 * tables, filters and handlers made here; wkseh.asm's part stubbed: the
 * chain's head a variable, a filter or termination handler called with the
 * routine's EBP as its argument, the jump into an __except block a longjmp
 * back here, _global_unwind2 noted. Their run under compiled frames is
 * src/qa/sehw32.c's, on the Windows build host.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/wkseh.h"

int __cdecl _except_handler3(void *record, WK_SEH3 *registration, void *context, void *dispatcher);
void __cdecl _local_unwind2(WK_SEH3 *registration, long stop);

static int failures, checks;
static void check(int ok, const char *what)
{
    ++checks;
    if (!ok) { ++failures; printf("FAIL: %s\n", what); }
}

/* ---------------------------------------------------- wkseh.asm, stubbed */

static WK_SEH_REG *head = WK_SEH_END;
static int headChanges;
WK_SEH_REG *__cdecl WkSehHead(void) { return head; }
void __cdecl WkSehSetHead(WK_SEH_REG *h) { head = h; ++headChanges; }

static char trail[64];
static unsigned long lastEbp;
static void step(char c) { size_t n = strlen(trail); if (n < sizeof(trail) - 1) { trail[n] = c; trail[n + 1] = 0; } }

typedef long (*FRAME_ROUTINE)(unsigned long ebp);
long __cdecl WkSehCallFrame(void *routine, unsigned long ebp)
{
    lastEbp = ebp;
    return ((FRAME_ROUTINE)routine)(ebp);
}

static jmp_buf handlerJump;
static void *jumpedTo;
static unsigned long jumpedEbp;
void __cdecl WkSehJumpFrame(void *routine, unsigned long ebp)
{
    jumpedTo = routine;
    jumpedEbp = ebp;
    longjmp(handlerJump, 1);
}

static void *globalUnwound;
static WK_SEH_REG *headAtGlobal;
void __cdecl _global_unwind2(void *registration)
{
    globalUnwound = registration;
    headAtGlobal = head;
    step('G');
}

/* ------------------------------------------------- filters and handlers */

static WK_SEH3 *current;
static long filterAnswer[4];
static long f0(unsigned long ebp) { (void)ebp; step('0'); return filterAnswer[0]; }
static long f2(unsigned long ebp) { (void)ebp; step('2'); return filterAnswer[2]; }
static long fin1(unsigned long ebp) { (void)ebp; step('b'); return 0; }
static long levelInFin3;
static long fin3(unsigned long ebp) { (void)ebp; levelInFin3 = current->Level; step('d'); return 0; }
/* An __except block is entered by the jump, never called: a call shows. */
static long except0(unsigned long ebp) { (void)ebp; step('X'); return 0; }
static long except1(unsigned long ebp) { (void)ebp; step('X'); return 0; }
static long except2(unsigned long ebp) { (void)ebp; step('X'); return 0; }

/* A filter that reads the pointers its routine's frame holds. */
static void *seenRecord, *seenContext;
static long readPointers(unsigned long ebp)
{
    void **pointers = (void **)WK_SEH3_POINTERS((WK_SEH3 *)(ebp - 16));
    seenRecord = pointers[0];
    seenContext = pointers[1];
    step('p');
    return 1;
}

/* The frame below the registration: the pointers' place, then the
 * registration, as wkseh.h lays it out. */
typedef struct {
    void *Pointers;
    WK_SEH3 Reg;
} FRAME;

typedef struct { unsigned int Code, Flags; } RECORD;

static void setUp(FRAME *f, WK_SEH_SCOPE *scope, long level)
{
    memset(f, 0, sizeof(*f));
    f->Reg.Reg.Next = WK_SEH_END;
    f->Reg.Reg.Handler = (void *)_except_handler3;
    f->Reg.Scope = scope;
    f->Reg.Level = level;
    current = &f->Reg;
    trail[0] = 0;
    head = &f->Reg.Reg;
    headChanges = 0;
    globalUnwound = NULL;
    jumpedTo = NULL;
    memset(filterAnswer, 0, sizeof(filterAnswer));
}

/* Levels: 0 __except (f0), 1 __finally (fin1) inside 0, 2 __except (f2)
 * inside 1, 3 __finally (fin3) inside 2. */
static WK_SEH_SCOPE scope4[4];
static void makeScope4(void)
{
    scope4[0].Previous = -1; scope4[0].Filter = (void *)f0; scope4[0].Handler = (void *)except0;
    scope4[1].Previous = 0;  scope4[1].Filter = NULL;       scope4[1].Handler = (void *)fin1;
    scope4[2].Previous = 1;  scope4[2].Filter = (void *)f2; scope4[2].Handler = (void *)except2;
    scope4[3].Previous = 2;  scope4[3].Filter = NULL;       scope4[3].Handler = (void *)fin3;
}

static int dispatch(FRAME *f, unsigned int flags, int *jumped, int *answer)
{
    RECORD record = { 0xE0000001u, flags };
    int context = 0;
    void *dispatcher = NULL;
    *jumped = 0;
    if (setjmp(handlerJump)) {
        *jumped = 1;
        return 0;
    }
    *answer = _except_handler3(&record, &f->Reg, &context, &dispatcher);
    return 0;
}

static void testExecuteOuter(void)
{
    FRAME f;
    int jumped, answer = -99;
    setUp(&f, scope4, 3);
    filterAnswer[0] = 1;                    /* f2 searches on (0), f0 takes it */
    dispatch(&f, 0, &jumped, &answer);
    check(jumped, "execute: the handler is entered");
    check(!strcmp(trail, "20Gdb"), "execute: filters inner to outer, global unwind, inner finallys out to the level, in order");
    check(globalUnwound == &f.Reg, "execute: _global_unwind2 given the routine's registration");
    check(jumpedTo == (void *)except0, "execute: level 0's handler entered");
    check(jumpedEbp == (unsigned long)&f.Reg + 16, "execute: entered with the routine's EBP");
    check(f.Reg.Level == -1, "execute: the level set to the one enclosing the taken one");
    check(head == &f.Reg.Reg, "execute: the head given back after the local unwind");
}

static void testExecuteInner(void)
{
    FRAME f;
    int jumped, answer;
    setUp(&f, scope4, 3);
    filterAnswer[2] = 1;
    dispatch(&f, 0, &jumped, &answer);
    check(jumped && jumpedTo == (void *)except2, "inner execute: level 2's handler");
    check(!strcmp(trail, "2Gd"), "inner execute: only the finally inside it runs");
    check(f.Reg.Level == 1, "inner execute: the level set to 1");
}

static void testSearch(void)
{
    FRAME f;
    int jumped, answer = -99;
    setUp(&f, scope4, 3);
    dispatch(&f, 0, &jumped, &answer);
    check(!jumped && answer == WK_SEH_CONTINUE_SEARCH, "search: no filter takes it");
    check(!strcmp(trail, "20"), "search: each filter asked once, no finally run");
    check(f.Reg.Level == 3 && !globalUnwound, "search: nothing unwound");
}

static void testContinue(void)
{
    FRAME f;
    int jumped, answer = -99;
    setUp(&f, scope4, 3);
    filterAnswer[2] = -1;
    dispatch(&f, 0, &jumped, &answer);
    check(!jumped && answer == WK_SEH_CONTINUE_EXECUTION, "continue: a filter's -1 continues execution");
    check(!strcmp(trail, "2") && f.Reg.Level == 3, "continue: nothing else asked or run");
}

static void testOtherAnswer(void)
{
    FRAME f;
    int jumped, answer = -99;
    setUp(&f, scope4, 3);
    filterAnswer[2] = 5;                    /* above zero is "execute", as the compiler's own */
    dispatch(&f, 0, &jumped, &answer);
    check(jumped && jumpedTo == (void *)except2, "an answer above one executes the handler");
}

static void testUnwinding(unsigned int flags, const char *what)
{
    FRAME f;
    int jumped, answer = -99;
    setUp(&f, scope4, 3);
    dispatch(&f, flags, &jumped, &answer);
    check(!jumped && answer == WK_SEH_CONTINUE_SEARCH, what);
    check(!strcmp(trail, "db"), "unwinding: every finally of the routine, inner first, no filter");
    check(f.Reg.Level == -1, "unwinding: the routine left at -1");
    check(head == &f.Reg.Reg && headChanges == 2, "unwinding: the local unwind's registration pushed and taken off");
}

static void testPointers(void)
{
    static WK_SEH_SCOPE one[1];
    FRAME f;
    RECORD record = { 0xC0000005u, 0 };
    int context = 0, jumped = 0;
    void *dispatcher = NULL;
    one[0].Previous = -1; one[0].Filter = (void *)readPointers; one[0].Handler = (void *)except1;
    setUp(&f, one, 0);
    if (!setjmp(handlerJump)) _except_handler3(&record, &f.Reg, &context, &dispatcher);
    else jumped = 1;
    check(jumped && seenRecord == &record && seenContext == &context, "the filter finds the record and the context below the registration");
    check(lastEbp == (unsigned long)&f.Reg + 16, "the filter called with the routine's EBP");
}

static void testLocalStop(void)
{
    FRAME f;
    setUp(&f, scope4, 3);
    levelInFin3 = 99;
    _local_unwind2(&f.Reg, 1);
    check(!strcmp(trail, "d"), "local unwind to level 1: the finally of level 3 only");
    check(levelInFin3 == 2, "local unwind: a level left before its finally runs");
    check(f.Reg.Level == 1, "local unwind to level 1: stops at 1");
    _local_unwind2(&f.Reg, -1);
    check(!strcmp(trail, "db") && f.Reg.Level == -1, "local unwind to -1: the rest");
    _local_unwind2(&f.Reg, -1);
    check(!strcmp(trail, "db"), "local unwind at -1: nothing more");
}

/* A termination handler that looks at the chain while it runs, the local
 * unwind's registration live: what it finds is kept here and checked after. */
static FRAME *lookFrame;
static int liveShape, liveSearch, liveUnwind, liveExit;
static long finLook(unsigned long ebp)
{
    WK_SEH_LOCAL *local = (WK_SEH_LOCAL *)head;
    RECORD search = { 1, 0 }, unwinding = { 1, WK_SEH_UNWINDING }, exiting = { 1, WK_SEH_EXIT_UNWIND };
    void *dispatcher = NULL;
    (void)ebp;
    liveShape = local != NULL && local->Reg.Handler == (void *)WkSehLocalUnwindHandler && local->Unwound == &lookFrame->Reg &&
                local->Reg.Next == &lookFrame->Reg.Reg;
    liveSearch = WkSehLocalUnwindHandler(&search, local, NULL, &dispatcher) == WK_SEH_CONTINUE_SEARCH && dispatcher == NULL;
    liveUnwind = WkSehLocalUnwindHandler(&unwinding, local, NULL, &dispatcher) == WK_SEH_COLLIDED && dispatcher == local;
    dispatcher = NULL;
    liveExit = WkSehLocalUnwindHandler(&exiting, local, NULL, &dispatcher) == WK_SEH_COLLIDED && dispatcher == local;
    step('L');
    return 0;
}

static void testLocalFrame(void)
{
    static WK_SEH_SCOPE one[1];
    FRAME f;
    one[0].Previous = -1; one[0].Filter = NULL; one[0].Handler = (void *)finLook;
    setUp(&f, one, 0);
    lookFrame = &f;
    liveShape = liveSearch = liveUnwind = liveExit = 0;
    _local_unwind2(&f.Reg, -1);
    check(!strcmp(trail, "L"), "the finally ran");
    check(liveShape, "a finally run by the local unwind sees its registration at the head, naming the routine");
    check(liveSearch, "the local unwind's registration: a dispatch searches on");
    check(liveUnwind, "the local unwind's registration: an unwind collides, given that registration");
    check(liveExit, "the local unwind's registration: an exit unwind collides too");
}

int main(void)
{
    makeScope4();
    testExecuteOuter();
    testExecuteInner();
    testSearch();
    testContinue();
    testOtherAnswer();
    testUnwinding(WK_SEH_UNWINDING, "unwinding: searches on");
    testUnwinding(WK_SEH_EXIT_UNWIND, "exit unwinding: searches on");
    testPointers();
    testLocalStop();
    testLocalFrame();
    printf("wkseh_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
