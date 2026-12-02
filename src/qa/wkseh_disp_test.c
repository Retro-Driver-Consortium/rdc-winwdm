/* Host test of kernel/wkseh_disp.c, the dispatcher and the unwinding of the
 * VMM backend (design record 0007, section 4, step 5): registrations and
 * handlers made here on this test's stack, wkseh.asm's part stubbed (the
 * head and the base variables; a raise that notes its record and comes back
 * here by longjmp). The run under compiled frames is src/qa/sehw32.c's.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/wkseh.h"
#include "../kernel/wkseh_disp.h"

/* Each case a frame of its own below main's, where the base is. */
#define NOINLINE __attribute__((noinline))

static int failures, checks;
static void check(int ok, const char *what)
{
    ++checks;
    if (!ok) { ++failures; printf("FAIL: %s\n", what); }
}

/* ------------------------------------------------- wkseh.asm, stubbed */

static WK_SEH_REG *head = WK_SEH_END;
static unsigned long base;
WK_SEH_REG *__cdecl WkSehHead(void) { return head; }
void __cdecl WkSehSetHead(WK_SEH_REG *h) { head = h; }
unsigned long __cdecl WkSehBase(void) { return base; }
int __cdecl WkSehCallHandler(void *h, void *record, void *frame, void *context, void *dispatcher)
{
    return ((int (__cdecl *)(void *, void *, void *, void *))h)(record, frame, context, dispatcher);
}

static jmp_buf raised;
static unsigned int raisedCode, raisedFlags;
static int raising;                    /* a raise from inside a handler dispatches for real */
void __stdcall WkRtlRaiseException(WK_SEH_RECORD *record)
{
    unsigned char context[WK_SEH_CONTEXT_BYTES];
    memset(context, 0, sizeof(context));
    if (raising) {
        --raising;
        WkSehRaiseCore(record, context);
        return;                        /* continued */
    }
    raisedCode = record->Code;
    raisedFlags = record->Flags;
    longjmp(raised, 1);
}
void __stdcall WkRtlUnwind(void *target, void *ip, WK_SEH_RECORD *record, void *value)
{
    unsigned char context[WK_SEH_CONTEXT_BYTES];
    (void)ip; (void)value;
    memset(context, 0, sizeof(context));
    WkSehUnwindCore((WK_SEH_REG *)target, record, context);
}

int WkSehActive(void) { return 1; }

static int unhandled;
void WkSehUnhandled(WK_SEH_RECORD *record)
{
    ++unhandled;
    raisedCode = record->Code;
    raisedFlags = record->Flags;
    longjmp(raised, 2);
}

/* ------------------------------------------------- handlers */

static char trail[64];
static void step(char c) { size_t n = strlen(trail); if (n < sizeof(trail) - 1) { trail[n] = c; trail[n + 1] = 0; } }

typedef struct { WK_SEH_REG Reg; char Mark; int Answer; unsigned int SeenFlags; int HeadAbove; } REG;

static int __cdecl handler(void *record, void *frame, void *context, void *dispatcher)
{
    REG *r = frame;
    (void)context; (void)dispatcher;
    r->SeenFlags = ((WK_SEH_RECORD *)record)->Flags;
    r->HeadAbove = head != &r->Reg && head->Next != 0;   /* the dispatcher's own registration on top */
    step(r->Mark);
    return r->Answer;
}

static void link3(REG *a, REG *b, REG *c)
{
    memset(a, 0, sizeof(*a)); memset(b, 0, sizeof(*b)); memset(c, 0, sizeof(*c));
    a->Reg.Next = &b->Reg; b->Reg.Next = &c->Reg; c->Reg.Next = WK_SEH_END;
    a->Reg.Handler = b->Reg.Handler = c->Reg.Handler = (void *)handler;
    a->Mark = 'a'; b->Mark = 'b'; c->Mark = 'c';
    a->Answer = b->Answer = c->Answer = WK_SEH_CONTINUE_SEARCH;
    head = &a->Reg;
    trail[0] = 0;
}

static WK_SEH_RECORD recordOf(unsigned int code, unsigned int flags)
{
    WK_SEH_RECORD r;
    memset(&r, 0, sizeof(r));
    r.Code = code;
    r.Flags = flags;
    return r;
}

static NOINLINE void testContinue(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    WK_SEH_RECORD r = recordOf(0xE0000001u, 0);
    unsigned char context[16];
    link3(&s[0], &s[1], &s[2]);
    s[1].Answer = WK_SEH_CONTINUE_EXECUTION;
    check(WkSehDispatch(&r, context) == 1, "dispatch: continue execution answered");
    check(!strcmp(trail, "ab"), "dispatch: handlers in chain order, stopping at the one that continues");
    check(s[0].HeadAbove && s[1].HeadAbove, "dispatch: each handler called under a registration of the dispatcher's own");
    check(head == &s[0].Reg, "dispatch: the head given back");
}

static NOINLINE void testNoHandler(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    WK_SEH_RECORD r = recordOf(0xE0000001u, 0);
    unsigned char context[16];
    link3(&s[0], &s[1], &s[2]);
    check(WkSehDispatch(&r, context) == 0 && !strcmp(trail, "abc"), "dispatch: every handler asked, none takes it");
}

static NOINLINE void testNoncontinuable(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    WK_SEH_RECORD r = recordOf(0xE0000001u, WK_SEH_NONCONTINUABLE);
    unsigned char context[16];
    link3(&s[0], &s[1], &s[2]);
    s[0].Answer = WK_SEH_CONTINUE_EXECUTION;
    raisedCode = 0;
    if (!setjmp(raised)) WkSehDispatch(&r, context);
    check(raisedCode == 0xC0000025u && (raisedFlags & WK_SEH_NONCONTINUABLE), "dispatch: continuing a non-continuable record raises STATUS_NONCONTINUABLE_EXCEPTION");
}

static NOINLINE void testBadAnswer(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    WK_SEH_RECORD r = recordOf(0xE0000001u, 0);
    unsigned char context[16];
    link3(&s[0], &s[1], &s[2]);
    s[0].Answer = 7;
    raisedCode = 0;
    if (!setjmp(raised)) WkSehDispatch(&r, context);
    check(raisedCode == 0xC0000026u, "dispatch: an answer of none of the four raises STATUS_INVALID_DISPOSITION");
}

static NOINLINE void testBounds(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    WK_SEH_RECORD r = recordOf(0xE0000001u, 0);
    unsigned char context[16];
    unsigned long keep = base;
    link3(&s[0], &s[1], &s[2]);
    s[1].Reg.Next = (WK_SEH_REG *)((unsigned char *)&s[2].Reg + 1);
    check(WkSehDispatch(&r, context) == 0 && !strcmp(trail, "ab") && (r.Flags & 0x08), "dispatch: a registration not aligned stops the walk, the stack marked invalid");
    link3(&s[0], &s[1], &s[2]);
    r = recordOf(0xE0000001u, 0);
    base = (unsigned long)&s[1];          /* c lies above the base */
    check(WkSehDispatch(&r, context) == 0 && strchr(trail, 'c') == NULL && (r.Flags & 0x08), "dispatch: a registration above the base stops the walk");
    base = keep;
}

/* Each registration is to lie above the one before it: a link to itself,
 * back, or round a cycle stops the walk with the stack marked invalid (the
 * dispatch) or raises STATUS_BAD_STACK (the unwinding). */
static NOINLINE void testProgress(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    WK_SEH_RECORD r = recordOf(0xE0000001u, 0);
    unsigned char context[16];
    link3(&s[0], &s[1], &s[2]);
    s[1].Reg.Next = &s[1].Reg;
    check(WkSehDispatch(&r, context) == 0 && !strcmp(trail, "ab") && (r.Flags & 0x08), "dispatch: a registration linked to itself stops the walk, the stack marked invalid");
    link3(&s[0], &s[1], &s[2]);
    r = recordOf(0xE0000001u, 0);
    s[2].Reg.Next = &s[0].Reg;         /* back to the first: a cycle */
    check(WkSehDispatch(&r, context) == 0 && !strcmp(trail, "abc") && (r.Flags & 0x08), "dispatch: a link back round a cycle stops the walk, each handler asked once");
    link3(&s[0], &s[1], &s[2]);
    r = recordOf(0xE0000001u, 0);
    s[1].Reg.Next = &s[0].Reg;         /* back, below itself */
    check(WkSehDispatch(&r, context) == 0 && !strcmp(trail, "ab") && (r.Flags & 0x08), "dispatch: a link back to a lower registration stops the walk");
    link3(&s[0], &s[1], &s[2]);
    s[1].Reg.Next = &s[1].Reg;
    raisedCode = 0;
    if (!setjmp(raised)) WkRtlUnwind(WK_SEH_END, 0, 0, 0);
    check(raisedCode == 0xC0000028u && !strcmp(trail, "ab"), "unwind: a registration linked to itself raises STATUS_BAD_STACK");
}

static int __cdecl invalidHandler(void *record, void *frame, void *context, void *dispatcher)
{
    (void)frame; (void)context; (void)dispatcher;
    step('i');
    ((WK_SEH_RECORD *)record)->Flags |= 0x08;
    return WK_SEH_CONTINUE_SEARCH;
}

static NOINLINE void testHandlerFindsStackBad(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    WK_SEH_RECORD r = recordOf(0xE0000001u, 0);
    unsigned char context[16];
    link3(&s[0], &s[1], &s[2]);
    s[1].Reg.Handler = (void *)invalidHandler;
    check(WkSehDispatch(&r, context) == 0 && !strcmp(trail, "ai"), "dispatch: a handler that searches on with the stack marked invalid ends the walk, no outer handler called");
}

/* Nested: the handler of b raises again while the dispatch of the first
 * exception is calling it; the second walk meets the dispatcher's own
 * registration, marks the record nested until b's handler has been asked
 * again, and c is asked after with the mark off. */
static REG *nb;
static unsigned int flagsB2, flagsC2;
static int __cdecl raisingHandler(void *record, void *frame, void *context, void *dispatcher)
{
    REG *r = frame;
    WK_SEH_RECORD second;
    (void)context; (void)dispatcher;
    if (((WK_SEH_RECORD *)record)->Code == 0xE0000002u) {
        flagsB2 = ((WK_SEH_RECORD *)record)->Flags;
        step('B');
        return WK_SEH_CONTINUE_SEARCH;
    }
    step('b');
    second = recordOf(0xE0000002u, 0);
    (void)r;
    raising = 1;
    WkRtlRaiseException(&second);      /* c continues it */
    return WK_SEH_CONTINUE_SEARCH;
}
static int __cdecl lastHandler(void *record, void *frame, void *context, void *dispatcher)
{
    (void)frame; (void)context; (void)dispatcher;
    if (((WK_SEH_RECORD *)record)->Code == 0xE0000002u) {
        flagsC2 = ((WK_SEH_RECORD *)record)->Flags;
        step('C');
        return WK_SEH_CONTINUE_EXECUTION;
    }
    step('c');
    return WK_SEH_CONTINUE_EXECUTION;
}

static NOINLINE void testNested(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    WK_SEH_RECORD r = recordOf(0xE0000001u, 0);
    unsigned char context[16];
    link3(&s[0], &s[1], &s[2]);
    s[1].Reg.Handler = (void *)raisingHandler;
    s[2].Reg.Handler = (void *)lastHandler;
    nb = &s[1];
    flagsB2 = flagsC2 = 0;
    check(WkSehDispatch(&r, context) == 1, "nested: the first exception continued");
    check(!strcmp(trail, "abaBCc"), "nested: the second walk passes the dispatcher's registration, asks a, b and c, then the first goes on to c");
    check((flagsB2 & WK_SEH_NESTED_CALL) && !(flagsC2 & WK_SEH_NESTED_CALL), "nested: marked nested up to b, the mark off for c");
}

/* ------------------------------------------------- the unwinding */

static NOINLINE void testUnwindToTarget(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    link3(&s[0], &s[1], &s[2]);
    WkRtlUnwind(&s[2].Reg, 0, 0, 0);
    if (strcmp(trail, "ab")) printf("trail %s raised %x\n", trail, raisedCode);
    check(!strcmp(trail, "ab"), "unwind: the registrations above the target called, not the target");
    check((s[0].SeenFlags & WK_SEH_UNWINDING) && !(s[0].SeenFlags & WK_SEH_EXIT_UNWIND), "unwind: called with EXCEPTION_UNWINDING");
    check(head == &s[2].Reg, "unwind: the head left at the target");
}

static NOINLINE void testUnwindToEnd(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    link3(&s[0], &s[1], &s[2]);
    WkRtlUnwind(WK_SEH_END, 0, 0, 0);
    check(!strcmp(trail, "abc") && head == WK_SEH_END, "unwind to the chain's end: every registration, then the call returns");
}

static NOINLINE void testExitUnwind(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    link3(&s[0], &s[1], &s[2]);
    raisedCode = 0;
    if (!setjmp(raised)) WkRtlUnwind(0, 0, 0, 0);
    check(!strcmp(trail, "abc") && (s[2].SeenFlags & WK_SEH_EXIT_UNWIND), "exit unwind: every registration, with EXCEPTION_EXIT_UNWIND");
    check(raisedCode == 0x80000027u && (raisedFlags & WK_SEH_NONCONTINUABLE), "exit unwind: then its own STATUS_UNWIND record raised, not continuable");
}

static NOINLINE void testTargetBelow(void)
{
    struct { WK_SEH_REG Low; REG S[3]; } f;   /* Low below the three */
    link3(&f.S[0], &f.S[1], &f.S[2]);
    raisedCode = 0;
    if (!setjmp(raised)) WkRtlUnwind(&f.Low, 0, 0, 0);
    check(raisedCode == 0xC0000029u && trail[0] == 0, "unwind: a target below the first registration raises STATUS_INVALID_UNWIND_TARGET, no handler called");
}

static NOINLINE void testBadStack(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    link3(&s[0], &s[1], &s[2]);
    s[1].Reg.Next = (WK_SEH_REG *)((unsigned char *)&s[2].Reg + 2);
    raisedCode = 0;
    if (!setjmp(raised)) WkRtlUnwind(WK_SEH_END, 0, 0, 0);
    check(raisedCode == 0xC0000028u && !strcmp(trail, "ab"), "unwind: a registration not aligned raises STATUS_BAD_STACK");
}

static NOINLINE void testGivenRecord(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    WK_SEH_RECORD r = recordOf(0xE0000005u, 0);
    link3(&s[0], &s[1], &s[2]);
    WkRtlUnwind(&s[1].Reg, 0, &r, 0);
    check(!strcmp(trail, "a") && (r.Flags & WK_SEH_UNWINDING) && r.Code == 0xE0000005u, "unwind: a record given is the one the handlers see, marked unwinding");
}

/* Collided: while the first unwind runs b's handler, b's handler starts a
 * second unwind to c, which meets the first's own registration round b and
 * goes on as from b: c is reached without b being called again. */
static int collidedOnce;
static int __cdecl collidingHandler(void *record, void *frame, void *context, void *dispatcher)
{
    REG *r = frame;
    (void)context; (void)dispatcher;
    step(r->Mark);
    if (!collidedOnce && (((WK_SEH_RECORD *)record)->Flags & WK_SEH_UNWINDING)) {
        collidedOnce = 1;
        WkRtlUnwind(r->Reg.Next, 0, 0, 0);   /* to c */
        step('2');
    }
    return WK_SEH_CONTINUE_SEARCH;
}

static NOINLINE void testCollided(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    link3(&s[0], &s[1], &s[2]);
    s[1].Reg.Handler = (void *)collidingHandler;
    collidedOnce = 0;
    WkRtlUnwind(&s[2].Reg, 0, 0, 0);
    check(!strcmp(trail, "ab2"), "collided: the second unwind goes on from b without calling b again; the first then ends");
    check(head == &s[2].Reg, "collided: the head left at the target");
}

/* ------------------------------------------------- raises and probes */

static NOINLINE void testRaiseStatus(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    link3(&s[0], &s[1], &s[2]);
    unhandled = 0;
    if (!setjmp(raised)) WkExRaiseStatus(0xC0000017u);
    check(raisedCode == 0xC0000017u && (raisedFlags & WK_SEH_NONCONTINUABLE), "ExRaiseStatus: a non-continuable record of that status");
}

static unsigned int probed(void (*probe)(void), int *raisedOut)
{
    raisedCode = 0;
    *raisedOut = 0;
    if (!setjmp(raised)) probe();
    else *raisedOut = 1;
    return raisedCode;
}
static unsigned char buffer[8192];
static void pZero(void) { WkProbeForRead((void *)3, 0, 4); WkProbeForWrite((void *)3, 0, 4); }
static void pAlign(void) { WkProbeForRead((void *)0x1002, 4, 4); }
static void pWrap(void) { WkProbeForRead((void *)0xfffffff0UL, 0x20, 1); }
static void pEdge(void) { WkProbeForRead((void *)0xBFFFFFF0UL, 0x10, 1); }
static void pSystem(void) { WkProbeForRead((void *)0xBFFFFFF0UL, 0x11, 1); }
unsigned long WkProbeLimit = 0xC0000000UL;
/* The buffer lies above C0000000h in a 64-bit test: the limit lifted for it. */
static void pWrite(void) { buffer[0] = 7; buffer[5000] = 9; WkProbeLimit = ~0UL; WkProbeForWrite(buffer, sizeof(buffer), 1); WkProbeLimit = 0xC0000000UL; }

static NOINLINE void testProbes(void)
{
    int r;
    unsigned int code;
    code = probed(pZero, &r);
    check(!r, "probes: a length of zero is not checked");
    code = probed(pAlign, &r);
    check(r && code == 0x80000002u, "probes: an address not aligned raises STATUS_DATATYPE_MISALIGNMENT");
    code = probed(pWrap, &r);
    check(r && code == 0xC0000005u, "probes: a range that wraps raises STATUS_ACCESS_VIOLATION");
    {
        code = probed(pEdge, &r);
        check(!r, "probes: a range ending at BFFFFFFFh passes");
        code = probed(pSystem, &r);
        check(r && code == 0xC0000005u, "probes: a range reaching C0000000h raises STATUS_ACCESS_VIOLATION");
    }
    code = probed(pWrite, &r);
    check(!r && buffer[0] == 7 && buffer[5000] == 9, "probes: ProbeForWrite writes each page back as read");
    (void)code;
}

int main(void)
{
    int top;
    base = (unsigned long)&top;
    testContinue();
    testNoHandler();
    testNoncontinuable();
    testBadAnswer();
    testBounds();
    testProgress();
    testHandlerFindsStackBad();
    testNested();
    testUnwindToTarget();
    testUnwindToEnd();
    testExitUnwind();
    testTargetBelow();
    testBadStack();
    testGivenRecord();
    testCollided();
    testRaiseStatus();
    {
        int caught;
        unsigned int code = probed(WkExRaiseAccessViolation, &caught);
        check(caught && code == 0xc0000005u, "XP access violation raises without returning");
        check(raisedFlags == WK_SEH_NONCONTINUABLE, "XP access violation is noncontinuable");
        code = probed(WkExRaiseDatatypeMisalignment, &caught);
        check(caught && code == 0x80000002u, "XP datatype misalignment raises without returning");
        check(raisedFlags == WK_SEH_NONCONTINUABLE, "XP datatype misalignment is noncontinuable");
    }
    testProbes();
    printf("wkseh_disp_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
