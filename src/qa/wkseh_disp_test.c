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
#ifdef WK_HOST
#include "wkseh_disp.c"                 /* the driver host's build of it, its own registration read too */
#endif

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
static int guarded;                    /* raises by the driver host's entry, with its checks */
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
#ifdef WK_HOST
void __stdcall WkHostRaiseException(WK_SEH_RECORD *record)
{
    ++guarded;
    WkRtlRaiseException(record);
}
#else
void __stdcall WkRtlUnwind(void *target, void *ip, WK_SEH_RECORD *record, void *value)
{
    unsigned char context[WK_SEH_CONTEXT_BYTES];
    (void)ip; (void)value;
    memset(context, 0, sizeof(context));
    WkSehUnwindCore((WK_SEH_REG *)target, record, context);
}
#endif

static int sehActive = 1;
int WkSehActive(void) { return sehActive; }

static int unhandled;
static unsigned int invalidEsp, previousEsp;
static void *invalidContext;
void WkSehInvalidContext(unsigned int esp, unsigned int previous, void *context)
{
    invalidEsp = esp;
    previousEsp = previous;
    invalidContext = context;
    longjmp(raised, 3);
}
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
    guarded = 0;
    if (!setjmp(raised)) WkSehDispatch(&r, context);
    check(raisedCode == 0xC0000025u && (raisedFlags & WK_SEH_NONCONTINUABLE), "dispatch: continuing a non-continuable record raises STATUS_NONCONTINUABLE_EXCEPTION");
#ifdef WK_HOST
    check(guarded == 1, "dispatch: that raise goes by the host's entry");
#endif
}

static NOINLINE void testBadAnswer(void)
{
    REG s[3];                          /* s[0] below s[1] below s[2] */
    WK_SEH_RECORD r = recordOf(0xE0000001u, 0);
    unsigned char context[16];
    link3(&s[0], &s[1], &s[2]);
    s[0].Answer = 7;
    raisedCode = 0;
    guarded = 0;
    if (!setjmp(raised)) WkSehDispatch(&r, context);
    check(raisedCode == 0xC0000026u, "dispatch: an answer of none of the four raises STATUS_INVALID_DISPOSITION");
#ifdef WK_HOST
    check(guarded == 1, "dispatch: that one too goes by the host's entry");
#endif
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
#ifndef WK_HOST
    link3(&s[0], &s[1], &s[2]);
    s[1].Reg.Next = &s[1].Reg;
    raisedCode = 0;
    if (!setjmp(raised)) WkRtlUnwind(WK_SEH_END, 0, 0, 0);
    check(raisedCode == 0xC0000028u && !strcmp(trail, "ab"), "unwind: a registration linked to itself raises STATUS_BAD_STACK");
#endif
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

/* Test CONTEXT edits through the same raise core used by the assembly. */
enum {
    GS = 0x8c / 4, DS = 0x98 / 4, EDI = 0x9c / 4, EAX = 0xb0 / 4,
    EBP = 0xb4 / 4, EIP = 0xb8 / 4, CS = 0xbc / 4, FLAGS = 0xc0 / 4,
    ESP = 0xc4 / 4, SS = 0xc8 / 4
};
static unsigned int continued[WK_SEH_CONTEXT_BYTES / 4], requested, targetEsp;

static int __cdecl editContext(void *record, void *frame, void *context, void *dispatcher)
{
    unsigned int *c = context, i;
    (void)record; (void)frame; (void)dispatcher;
    for (i = GS; i <= SS; ++i) c[i] = 0x2000 + i;
    c[0] = requested;
    c[FLAGS] = 0x003fffff;
    c[ESP] = targetEsp;
    return WK_SEH_CONTINUE_EXECUTION;
}

static NOINLINE int raiseWithEdit(unsigned int groups, unsigned int esp)
{
    REG s[3];
    WK_SEH_RECORD r = recordOf(0xe0000001u, 0);
    unsigned int i;
    int outcome;
    link3(&s[0], &s[1], &s[2]);
    s[0].Reg.Handler = (void *)editContext;
    for (i = GS; i <= SS; ++i) continued[i] = 0x1000 + i;
    continued[0] = 0x10007;
    continued[ESP] = 0x8000;
    continued[FLAGS] = 0x202;
    requested = groups;
    targetEsp = esp;
    outcome = setjmp(raised);
    if (!outcome) WkSehRaiseCore(&r, continued);
    head = WK_SEH_END;
    return outcome;
}

static void testRaiseContext(void)
{
    unsigned int i;
    int segments = 1, integers = 1;
    check(!raiseWithEdit(0x10007, 0x8010) && continued[EBP] == 0x2000 + EBP &&
        continued[EIP] == 0x2000 + EIP && continued[ESP] == 0x8010, "raise: use requested control");
#ifdef WK_HOST
    check((continued[FLAGS] & ~0x00020000U) == 0x00040fd7, "raise: NT 3.1's mask of the flags");
#else
    check((continued[FLAGS] & ~0x00020000U) == 0x003c0fd7,
        "raise: mask flags, keep TF IF DF and AC, clear NT IOPL and RF");
#endif
    check(!(continued[FLAGS] & 0x00020000U), "raise: clear VM for a three-word IRETD");
    for (i = GS; i <= DS; ++i) segments &= continued[i] == 0x1000 + i;
    check(segments && continued[CS] == 0x1000 + CS && continued[SS] == 0x1000 + SS,
        "raise: retain all six selectors even with CONTEXT_SEGMENTS");
    for (i = EDI; i <= EAX; ++i) integers &= continued[i] == 0x2000 + i;
    check(integers, "raise: use requested integer registers");

    check(!raiseWithEdit(0x10006, 0x7ffc), "raise: no bug check without CONTEXT_CONTROL");
    check(continued[EBP] == 0x1000 + EBP && continued[EIP] == 0x1000 + EIP &&
        continued[FLAGS] == 0x202 && continued[ESP] == 0x8000, "raise: retain original control");

    check(!raiseWithEdit(0x10001, 0x8000), "raise: continue without CONTEXT_INTEGER");
    integers = 1;
    for (i = EDI; i <= EAX; ++i) integers &= continued[i] == 0x1000 + i;
    check(integers, "raise: retain original integer registers");

    check(!raiseWithEdit(7, 0x7ffc) && continued[ESP] == 0x8000 && continued[EAX] == 0x1000 + EAX,
        "raise: CONTEXT groups require the i386 flag");
    check(raiseWithEdit(0x10001, 0x7ffc) == 3 && invalidEsp == 0x7ffc &&
        previousEsp == 0x8000 && invalidContext == continued, "raise: reject a lower ESP with CONTEXT_CONTROL");
#ifdef WK_HOST
    /* The return frame is written below the new ESP, in this stack. */
    invalidEsp = 0;
    check(!raiseWithEdit(0x10001, (unsigned int)base - 0x20) && continued[ESP] == (unsigned int)base - 0x20 && !invalidEsp,
        "raise: an ESP with room below the stack's base");
    check(raiseWithEdit(0x10001, (unsigned int)base - 0x1f) == 3 && invalidEsp == (unsigned int)base - 0x1f &&
        previousEsp == 0x8000, "raise: reject an ESP at the stack's base");
#endif
}

#ifdef WK_HOST
/* The record as the driver gave it, to a handler that reads its parameters
 * (the driver host's raise on NT 3.1 and 3.5; design record 0185). */
static WK_SEH_RECORD seenRecord;
static int __cdecl readingHandler(void *record, void *frame, void *context, void *dispatcher)
{
    (void)frame; (void)context; (void)dispatcher;
    seenRecord = *(WK_SEH_RECORD *)record;
    return WK_SEH_CONTINUE_EXECUTION;
}
static NOINLINE void testHostRecord(void)
{
    REG s[3];
    WK_SEH_RECORD r = recordOf(0xE0000001u, 0), chained = recordOf(0xE0000009u, 0);
    link3(&s[0], &s[1], &s[2]);
    s[1].Reg.Handler = (void *)readingHandler;
    r.NumberParameters = 2;
    r.Information[0] = 0x11;
    r.Information[1] = 0x22;
    r.Record = &chained;
    raising = 1;
    unhandled = 0;
    if (!setjmp(raised)) WkRtlRaiseException(&r);
    check(!unhandled && seenRecord.Code == 0xE0000001u && seenRecord.Flags == 0 && seenRecord.NumberParameters == 2 &&
        seenRecord.Information[0] == 0x11 && seenRecord.Information[1] == 0x22 && seenRecord.Record == &chained,
        "host raise: the whole record reaches the handler, and is continued");
    /* None takes it: once round the chain, then the backend's end with the same record. */
    link3(&s[0], &s[1], &s[2]);
    raising = 1;
    if (!setjmp(raised)) WkRtlRaiseException(&r);
    check(unhandled == 1 && raisedCode == 0xE0000001u && !strcmp(trail, "abc"), "host raise: not taken, the status alone after it");
    /* The kernel's own unwind meets the dispatcher's registration. */
    {
        WK_SEH_WRAP w;
        void *out = (void *)5;
        WK_SEH_RECORD unwinding = recordOf(0xC0000027u, WK_SEH_UNWINDING);
        memset(&w, 0, sizeof(w));
        check(dispatchWrap(&unwinding, &w, 0, &out) == WK_SEH_CONTINUE_SEARCH && out == (void *)5,
            "host raise: an unwind passes the dispatcher's own registration");
    }
    sehActive = 0;
    link3(&s[0], &s[1], &s[2]);
    raising = 1;
    if (!setjmp(raised)) WkRtlRaiseException(&r);
    check(unhandled == 2 && !trail[0], "host raise: no chain to walk");
    sehActive = 1;
}
#else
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
    sehActive = 0;
    raising = 1;
    if (!setjmp(raised)) WkExRaiseStatus(0xC0000047u);
    check(unhandled == 1 && raisedCode == 0xC0000047u && raisedFlags == WK_SEH_NONCONTINUABLE,
          "ExRaiseStatus: inactive SEH sends the exact status to the unhandled path");
    check(trail[0] == 0, "ExRaiseStatus: inactive SEH does not search the chain");
    sehActive = 1;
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
#endif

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
#ifdef WK_HOST
    testHostRecord();
    testRaiseContext();
#else
    testUnwindToTarget();
    testUnwindToEnd();
    testExitUnwind();
    testTargetBelow();
    testBadStack();
    testGivenRecord();
    testCollided();
    testRaiseStatus();
    testRaiseContext();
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
#endif
    printf("wkseh_disp_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
