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
#include "vxd_seh.h"

struct WK_SEH_RANGE;
static VOID say(char *line, ULONG size, PCSTR text, ...);
static VOID WkFormatLine(char *line, ULONG size, const struct WK_SEH_RANGE *range, PULONG c);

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

PVOID WkVxdXpRaiseLookup(const char *name, int (*same)(const char *, const char *))
{
    if (!WkSehBlock || !WkSehSelector) return NULL;
    if (same(name, "ExRaiseAccessViolation")) return (PVOID)WkExRaiseAccessViolation;
    if (same(name, "ExRaiseDatatypeMisalignment")) return (PVOID)WkExRaiseDatatypeMisalignment;
    return NULL;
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

/* ------------------------------------------------ faults (step 7) */

/* One range of code whose faults the VMM gives WINWDM: an
 * Exception_Handler_Struc first, as Install_Exception_Handler keeps it by
 * address; its handler the stub below, which pushes the range and jumps to
 * WkSehFaultEntry (vxd_plat.asm), so that the fault's range is known. */
typedef struct WK_SEH_RANGE {
    ULONG Reserved, Start, End, Handler;
    UCHAR Stub[12];
    struct WK_SEH_RANGE *Next;
    ULONG Handle;
    char Name[16];
} WK_SEH_RANGE;

VOID WK_CDECL WkSehFaultEntry(VOID);
ULONG WK_CDECL WkVmmInstallExceptionHandler(PVOID structure);
ULONG WK_CDECL WkVmmRemoveExceptionHandler(PVOID structure);

static WK_SEH_RANGE *ranges;
BOOLEAN WkSehOwnCovered = FALSE;       /* WINWDM's own range installed (vxd_plat.c) */

static VOID copyName(char *to, const char *from, ULONG size)
{
    ULONG i;
    for (i = 0; i + 1 < size && from && from[i]; ++i) to[i] = from[i];
    to[i] = 0;
}

/* Covers [start, start + bytes) for the image of page handle handle (0 for
 * WINWDM's own code); FALSE when there is no segment or the VMM refuses. */
BOOLEAN WkSehCover(ULONG start, ULONG bytes, ULONG handle, const char *name)
{
    WK_SEH_RANGE *r;
    ULONG token;
    if (!WkSehBlock || !bytes) return FALSE;
    r = WkPlatAllocate(sizeof(*r));
    if (!r) return FALSE;
    r->Reserved = 0;
    r->Start = start;
    r->End = start + bytes;
    r->Handler = (ULONG)r->Stub;
    r->Stub[0] = 0x68;                 /* push imm32: the range */
    *(ULONG *)(r->Stub + 1) = (ULONG)r;
    r->Stub[5] = 0xe9;                 /* jmp rel32 */
    *(ULONG *)(r->Stub + 6) = (ULONG)WkSehFaultEntry - ((ULONG)r->Stub + 10);
    r->Handle = handle;
    copyName(r->Name, name, sizeof(r->Name));
    if (!WkVmmInstallExceptionHandler(r)) {
        WkPlatFree(r);
        WkPlatDebug("WINWDM: structured exceptions: Install_Exception_Handler refused a range\r\n");
        return FALSE;
    }
    token = WkPlatDisable();
    r->Next = ranges;
    ranges = r;
    WkPlatRestore(token);
    return TRUE;
}

/* Before an image's pages are freed: its range taken back. TRUE when no
 * range is installed for it any more; FALSE when the VMM refused the
 * removal, the range then kept in the list and its structure kept, since
 * the VMM still holds it, and the image's pages are not to be freed. */
BOOLEAN WkSehUncover(ULONG handle)
{
    WK_SEH_RANGE *r;
    ULONG token = WkPlatDisable();
    for (r = ranges; r; r = r->Next)
        if (r->Handle == handle && handle) break;
    WkPlatRestore(token);
    if (!r) return TRUE;
    if (!WkVmmRemoveExceptionHandler(r)) {
        WkPlatDebug("WINWDM: structured exceptions: Remove_Exception_Handler refused a range; its image is kept\r\n");
        return FALSE;
    }
    {
        WK_SEH_RANGE **at;
        token = WkPlatDisable();
        for (at = &ranges; *at; at = &(*at)->Next)
            if (*at == r) {
                *at = r->Next;
                break;
            }
        WkPlatRestore(token);
    }
    WkPlatFree(r);
    return TRUE;
}

/* A fault in a covered range, the context made by WkSehFaultEntry: with
 * WINWDM's chain in FS holding a registration, dispatched as the degraded
 * record of record 0007, section 4, step 7; a handler that takes it does
 * not come back here. Otherwise, or with none taking it, the bug check,
 * after a line naming the range, the registers and the top of the stack. */
void __cdecl WkSehFaultCore(void *context, WK_SEH_RANGE *range)
{
    WK_SEH_RECORD record;
    PULONG c = (PULONG)context, top;
    ULONG base, words, i;
    char line[320];
    WkSehZero(&record, sizeof(record));
    record.Code = 0xC0000005UL;        /* STATUS_ACCESS_VIOLATION */
    record.Flags = WK_SEH_NONCONTINUABLE;
    if (WkSehActive() && WkSehHead() != WK_SEH_END) WkSehDispatch(&record, context);
    top = (PULONG)c[0xc4 / 4];
    WkFormatLine(line, sizeof(line), range, c);
    WkPlatDebug(line);
    base = WkSehActive() ? WkSehBlock[1] : 0;
    words = WkSehFaultStackWords((ULONG)top, base);
    for (i = 0; i < words; ++i) {
        say(line, sizeof(line), "WINWDM: fault stack +%lx %lx\r\n", i * sizeof(*top), top[i]);
        WkPlatDebug(line);
    }
    WkSehUnhandled(&record);
}

/* Step 8: the check narrowed while the segment is made and WINWDM's own
 * range installed; an image's own range installed (vxd_seh.h). */
int WkSehNarrowed(void)
{
    return WkSehBlock && WkSehSelector && WkSehOwnCovered;
}

int WkSehIsCovered(unsigned long pages)
{
    WK_SEH_RANGE *r;
    int found = 0;
    ULONG token = WkPlatDisable();
    for (r = ranges; r; r = r->Next)
        if (r->Handle == pages && pages) {
            found = 1;
            break;
        }
    WkPlatRestore(token);
    return found;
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

static VOID say(char *line, ULONG size, PCSTR text, ...)
{
    va_list arguments;
    va_start(arguments, text);
    WkFormat(line, size, text, arguments);
    va_end(arguments);
}

static VOID WkFormatLine(char *line, ULONG size, const struct WK_SEH_RANGE *range, PULONG c)
{
    say(line, size, "WINWDM: a fault in %s %lx-%lx no handler took: eax %lx ebx %lx ecx %lx edx %lx esi %lx edi %lx "
        "ebp %lx esp %lx\r\n", range ? range->Name : "?", range ? range->Start : 0,
        range ? range->End : 0, c[0xb0 / 4], c[0xa4 / 4], c[0xac / 4], c[0xa8 / 4], c[0xa0 / 4], c[0x9c / 4],
        c[0xb4 / 4], c[0xc4 / 4]);
}
