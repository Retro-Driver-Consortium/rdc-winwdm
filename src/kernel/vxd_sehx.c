/* Structured exceptions for hosted drivers on the VMM backend (design
 * record 0007, section 4, step 6): the five names and the compiler's
 * handlers given to hosted images, over the chain in WINWDM's segment
 * (vxd_plat.c, vxd_seh.inc); the dispatcher's backend (wkseh_disp.h).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "wkseh.h"
#include "wkseh_disp.h"


extern ULONG WkSehSelector;
extern volatile ULONG *WkSehBlock;

int __cdecl _except_handler3(void *record, WK_SEH3 *registration, void *context, void *dispatcher);
void __cdecl _local_unwind2(WK_SEH3 *registration, long stop);
void __cdecl _global_unwind2(void *registration);
int __cdecl _abnormal_termination(void);

/* The chain is WINWDM's only while its selector is in FS (the switch of
 * step 3); anywhere else FS:[0] is no chain to walk. */
int WkSehActive(void)
{
    ULONG value = 0;
    if (!WkSehBlock || !WkSehSelector) return 0;
    __asm {                            /* one block: no register is kept between blocks */
        xor eax, eax
        mov ax, fs
        mov value, eax
    }
    return value == WkSehSelector;
}

typedef VOID (NTAPI *BUG_CHECK)(ULONG, ULONG_PTR, ULONG_PTR, ULONG_PTR, ULONG_PTR);

/* No handler took it: KMODE_EXCEPTION_NOT_HANDLED, as the kernel's
 * documented behaviour, through the object manager's own KeBugCheckEx. */
void WkSehUnhandled(WK_SEH_RECORD *record)
{
    const WK_EXPORT *e;
    for (e = WkObjectExports; e->Name; ++e) {
        const char *a = e->Name, *b = "KeBugCheckEx";
        while (*a && *a == *b) ++a, ++b;
        if (!*a && !*b) {
            ((BUG_CHECK)e->Address)(0x1e, record->Code, (ULONG_PTR)record->Address, record->Information[0],
                record->Information[1]);
            break;
        }
    }
    for (;;) ;
}

const WK_EXPORT WkSehExports[] = {
    { "RtlRaiseException", (PVOID)WkRtlRaiseException },
    { "RtlUnwind", (PVOID)WkRtlUnwind },
    { "ExRaiseStatus", (PVOID)WkExRaiseStatus },
    { "ProbeForRead", (PVOID)WkProbeForRead },
    { "ProbeForWrite", (PVOID)WkProbeForWrite },
    { "_except_handler3", (PVOID)_except_handler3 },
    { "_local_unwind2", (PVOID)_local_unwind2 },
    { "_global_unwind2", (PVOID)_global_unwind2 },
    { "_abnormal_termination", (PVOID)_abnormal_termination },
    { NULL, NULL }
};
