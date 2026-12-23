/* The chain's dispatcher and unwinding (wkseh_disp.c, wkseh.asm; design
 * record 0007, section 4, steps 5 and 6).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WKSEH_DISP_H
#define WINWDM_WKSEH_DISP_H

#if !defined(_MSC_VER) && !defined(__stdcall)
#define __stdcall                        /* the host tests' compiler */
#endif

/* An exception record in the layout of the DDK's EXCEPTION_RECORD. */
typedef struct WK_SEH_RECORD {
    unsigned int Code;
    unsigned int Flags;
    struct WK_SEH_RECORD *Record;
    void *Address;
    unsigned int NumberParameters;
    unsigned long Information[15];
} WK_SEH_RECORD;

/* The DDK's i386 CONTEXT: its size, and where Eip, Esp and Eax are. */
#define WK_SEH_CONTEXT_BYTES 0x2cc
#define WK_SEH_CONTEXT_EAX 0xb0
#define WK_SEH_CONTEXT_EIP 0xb8
#define WK_SEH_CONTEXT_ESP 0xc4
#define WkSehContextEip(c) (*(unsigned int *)((unsigned char *)(c) + WK_SEH_CONTEXT_EIP))

/* What of a continued context's EFLAGS is taken: the VMM backend as Windows
 * 2000's kernel does; the driver host, which raises itself on NT 3.1 and 3.5
 * alone, as NT 3.1's does (wkseh_disp.c, WkSehDispatchContinue). */
#ifdef WK_HOST
#define WK_SEH_FLAGS_MASK 0x00060fd7U
#else
#define WK_SEH_FLAGS_MASK 0x003e0fd7U
#endif

int WkSehDispatch(WK_SEH_RECORD *record, void *context);
int WkSehDispatchContinue(WK_SEH_RECORD *record, void *context);
void WkSehInvalidContext(unsigned int esp, unsigned int previous, void *context);
void WkSehRaiseRecord(WK_SEH_RECORD *record);
void __cdecl WkSehRaiseCore(WK_SEH_RECORD *record, void *context);
void __cdecl WkSehUnwindCore(WK_SEH_REG *target, WK_SEH_RECORD *record, void *context);
void __stdcall WkExRaiseStatus(unsigned long status);
void __stdcall WkExRaiseAccessViolation(void);
void __stdcall WkExRaiseDatatypeMisalignment(void);
void __stdcall WkProbeForRead(const void *address, unsigned long length, unsigned long alignment);
void __stdcall WkProbeForWrite(void *address, unsigned long length, unsigned long alignment);

/* wkseh.asm (or a host test's stand-in): the stack's base at FS:[4], the
 * raise that captures its caller's context, and the unwinding's entry. */
unsigned long __cdecl WkSehBase(void);
/* wkseh.asm: calls a handler on the chain, ESP and EBX, ESI, EDI, EBP put
 * back after it whether or not it popped its arguments. */
int __cdecl WkSehCallHandler(void *handler, void *record, void *frame, void *context, void *dispatcher);
void __stdcall WkRtlRaiseException(WK_SEH_RECORD *record);
#ifdef WK_HOST
/* The same behind the driver host's checks of the level, the stack's room and
 * the chain (WK_SEH_HOST_RAISE); without them, the status alone. */
void __stdcall WkHostRaiseException(WK_SEH_RECORD *record);
#endif
void __stdcall WkRtlUnwind(void *target, void *targetIp, WK_SEH_RECORD *record, void *returnValue);

/* The backend's: the end of an exception no handler took (KeBugCheckEx 1Eh
 * on the VMM backend); does not return. */
void WkSehUnhandled(WK_SEH_RECORD *record);

/* The backend's: whether FS holds a chain this code may walk (WINWDM's
 * segment on the VMM backend; the thread's own in a Win32 program). */
int WkSehActive(void);

static __inline void WkSehZero(void *p, unsigned long bytes)
{
    volatile unsigned char *b = (volatile unsigned char *)p;
    while (bytes--) *b++ = 0;
}
#endif
