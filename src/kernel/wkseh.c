/* The compiler's handlers for routines compiled with __try (design record
 * 0007, sections 4, step 6, and 4a): _except_handler3 and _local_unwind2,
 * with _global_unwind2 and _abnormal_termination in wkseh.asm.
 *
 * Built into WDMHOST.SYS, where the kernel keeps the chain and RtlUnwind is
 * the kernel's, into WINWDM.386, and into the build host's Win32 test
 * (src/qa/sehw32.c). Written from the frame's layout (wkseh.h) and the
 * documented order of a dispatch: a filter's answer below zero continues
 * the faulting code, zero searches on, above zero runs that level's handler
 * once every frame below this one and every inner level of this routine
 * has been unwound.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkseh.h"

/* Termination handlers run by an unwind see this frame on the chain. An
 * unwind that meets it while one of them runs (a raise inside a __finally
 * that an outer handler takes) collides with the unwind that ran it: the
 * dispatcher's place is given this frame, from which the later unwind goes
 * on, as the compiler's own library does. */
int __cdecl WkSehLocalUnwindHandler(void *record, void *frame, void *context, void *dispatcher)
{
    unsigned int flags = ((const unsigned int *)record)[1];   /* ExceptionFlags */
    (void)context;
    if (!(flags & WK_SEH_UNWIND_FLAGS)) return WK_SEH_CONTINUE_SEARCH;
    *(void **)dispatcher = frame;
    return WK_SEH_COLLIDED;
}

/* Runs the termination handlers of the routine's levels from its current
 * one out to stop (not included; -1 for every one), each with the routine's
 * EBP, each level left before its handler runs. */
void __cdecl _local_unwind2(WK_SEH3 *registration, long stop)
{
    WK_SEH_LOCAL local;
    local.Reg.Next = WkSehHead();
    local.Reg.Handler = (void *)WkSehLocalUnwindHandler;
    local.Unwound = registration;
    WkSehSetHead(&local.Reg);
    for (;;) {
        long level = registration->Level;
        WK_SEH_SCOPE *scope;
        if (level == -1 || level == stop) break;
        scope = &registration->Scope[level];
        registration->Level = scope->Previous;
        if (!scope->Filter) WkSehCallFrame(scope->Handler, WK_SEH3_EBP(registration));
    }
    WkSehSetHead(local.Reg.Next);
}

void __cdecl _global_unwind2(void *registration);

/* The record's and the context's addresses, as GetExceptionInformation
 * gives them to a filter. */
typedef struct {
    void *Record;
    void *Context;
} WK_SEH_POINTERS;

int __cdecl _except_handler3(void *record, WK_SEH3 *registration, void *context, void *dispatcher)
{
    unsigned int flags = ((const unsigned int *)record)[1];   /* ExceptionFlags */
    WK_SEH_POINTERS pointers;
    long level;
    (void)dispatcher;
    if (flags & WK_SEH_UNWIND_FLAGS) {
        _local_unwind2(registration, -1);
        return WK_SEH_CONTINUE_SEARCH;
    }
    pointers.Record = record;
    pointers.Context = context;
    /* Read by the filters below while this frame lives, and left there as
     * the compiler's own handler leaves them; the host tests' compiler
     * would take it for a pointer left to dangle. */
#if defined(__GNUC__) && __GNUC__ >= 12
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdangling-pointer"
#endif
    WK_SEH3_POINTERS(registration) = &pointers;
#if defined(__GNUC__) && __GNUC__ >= 12
#pragma GCC diagnostic pop
#endif
    for (level = registration->Level; level != -1; level = registration->Scope[level].Previous) {
        WK_SEH_SCOPE *scope = &registration->Scope[level];
        long answer;
        if (!scope->Filter) continue;
        answer = WkSehCallFrame(scope->Filter, WK_SEH3_EBP(registration));
        if (answer < 0) return WK_SEH_CONTINUE_EXECUTION;
        if (answer > 0) {
            _global_unwind2(registration);
            _local_unwind2(registration, level);
            registration->Level = scope->Previous;
            WkSehJumpFrame(scope->Handler, WK_SEH3_EBP(registration));
            /* not reached: the handler's code takes its ESP from the frame */
        }
    }
    return WK_SEH_CONTINUE_SEARCH;
}
