/* Structured exceptions: the compiler's handlers and, on the VMM backend, the
 * chain's dispatcher and unwinding (wkseh.c, wkseh.asm; design record 0007,
 * sections 4 and 4a).
 *
 * The frame of a routine compiled with __try, as Microsoft's C compilers lay
 * it out for _except_handler3 (record 0007, section 2): the registration sits
 * 16 bytes below the routine's EBP; below it the routine's saved ESP and the
 * place for the exception's pointers.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKSEH_H
#define WINWDM_WKSEH_H

#if !defined(_MSC_VER) && !defined(__cdecl)
#define __cdecl                          /* the host tests' compiler */
#endif

/* The record's flags (the DDK's EXCEPTION_* values). */
#define WK_SEH_NONCONTINUABLE  0x01
#define WK_SEH_UNWINDING       0x02
#define WK_SEH_EXIT_UNWIND     0x04
#define WK_SEH_NESTED_CALL     0x10
#define WK_SEH_TARGET_UNWIND   0x20
#define WK_SEH_COLLIDED_UNWIND 0x40
#define WK_SEH_UNWIND_FLAGS    (WK_SEH_UNWINDING | WK_SEH_EXIT_UNWIND)

/* A handler's answers (EXCEPTION_DISPOSITION). */
#define WK_SEH_CONTINUE_EXECUTION 0
#define WK_SEH_CONTINUE_SEARCH    1
#define WK_SEH_NESTED             2
#define WK_SEH_COLLIDED           3

/* One registration on the chain at FS:[0]; the chain ends at -1. */
typedef struct WK_SEH_REG {
    struct WK_SEH_REG *Next;
    void *Handler;
} WK_SEH_REG;
#define WK_SEH_END ((WK_SEH_REG *)~(unsigned long)0)

/* A scope table's entry: the enclosing level, the filter (none for a
 * __finally) and the handler (the __except block, or the __finally block). */
typedef struct {
    long Previous;
    void *Filter;
    void *Handler;
} WK_SEH_SCOPE;

/* The registration of a routine compiled for _except_handler3. */
typedef struct {
    WK_SEH_REG Reg;
    WK_SEH_SCOPE *Scope;
    long Level;
} WK_SEH3;

/* The routine's EBP, and the place below the registration where its filter
 * finds the exception's pointers (GetExceptionInformation). */
#define WK_SEH3_EBP(r) ((unsigned long)(r) + 16)
#define WK_SEH3_POINTERS(r) (((void **)(r))[-1])

/* The registration _local_unwind2 keeps on the chain while it runs
 * termination handlers: _abnormal_termination looks for it, and an unwind
 * that collides with it goes on from the routine being unwound. */
typedef struct {
    WK_SEH_REG Reg;
    WK_SEH3 *Unwound;
} WK_SEH_LOCAL;

/* wkseh.asm: what needs a register. */
long __cdecl WkSehCallFrame(void *routine, unsigned long ebp);
void __cdecl WkSehJumpFrame(void *routine, unsigned long ebp);
WK_SEH_REG *__cdecl WkSehHead(void);
void __cdecl WkSehSetHead(WK_SEH_REG *head);

/* wkseh.c: the compiler's handlers. */
int __cdecl WkSehLocalUnwindHandler(void *record, void *frame, void *context, void *dispatcher);
#endif
