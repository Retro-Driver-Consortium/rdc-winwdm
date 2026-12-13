/* Structured exceptions for hosted drivers on the VMM backend (design
 * record 0007, section 4, step 6): the five names and the compiler's
 * handlers given to hosted images, over the chain in WINWDM's segment
 * (vxd_plat.c, vxd_seh.inc); the dispatcher's backend (wkseh_disp.h).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "vxd_plat31.h"
#include "wkseh.h"
#include "wkseh_disp.h"
#include "vxd_seh.h"
#include "vxd_fault.h"

static VOID say(char *line, ULONG size, PCSTR text, ...);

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

static BOOLEAN callerFrameValid(ULONG_PTR frame, ULONG_PTR low, ULONG_PTR high)
{
    return low && frame >= low && frame < high && high - frame >= 2 * sizeof(frame);
}

static VOID getCallerFrames(ULONG_PTR frame, ULONG_PTR low, ULONG_PTR high, PVOID *first, PVOID *second)
{
    ULONG_PTR parent, grandparent;
    PVOID caller = NULL, ancestor = NULL;
    if (callerFrameValid(frame, low, high)) {
        parent = *(const ULONG_PTR *)frame;
        if (parent > frame && callerFrameValid(parent, low, high)) {
            caller = (PVOID)((const ULONG_PTR *)parent)[1];
            grandparent = *(const ULONG_PTR *)parent;
            if (grandparent > parent && callerFrameValid(grandparent, low, high))
                ancestor = (PVOID)((const ULONG_PTR *)grandparent)[1];
        }
    }
    if (first) *first = caller;
    if (second) *second = ancestor;
}

#pragma optimize("y", off)
VOID NTAPI WkVxd95GetCallersAddress(PVOID *first, PVOID *second)
{
    ULONG_PTR frame, low, high;
    __asm mov frame, ebp
    WkSchedStackLimits(&low, &high);
    getCallerFrames(frame, low, high, first, second);
}
#pragma optimize("", on)

WK_U64 WK_CDECL WhUnsignedDivRem(WK_U64 n, WK_U64 d, WK_U64 *remainder);

static WK_U64 NTAPI divideUnsigned(WK_U64 dividend, WK_U64 divisor, WK_U64 *remainder)
{
    WK_U64 quotient, rest;
    if (!divisor) WkExRaiseStatus(0xc0000094UL); /* STATUS_INTEGER_DIVIDE_BY_ZERO */
    quotient = WhUnsignedDivRem(dividend, divisor, &rest);
    if (remainder) *remainder = rest;
    return quotient;
}

static WK_U64 NTAPI extendedDivideUnsigned(WK_U64 dividend, ULONG divisor, PULONG remainder)
{
    WK_U64 rest;
    WK_U64 quotient = divideUnsigned(dividend, divisor, &rest);
    if (remainder) *remainder = (ULONG)rest;
    return quotient;
}

PVOID WkVxd95DivideLookup(const char *name, int (*same)(const char *, const char *))
{
    if (!WkSehBlock || !WkSehSelector) return NULL;
    if (same(name, "RtlExtendedLargeIntegerDivide")) return (PVOID)extendedDivideUnsigned;
    if (same(name, "RtlLargeIntegerDivide")) return (PVOID)divideUnsigned;
    return NULL;
}

PVOID WkVxdXpRaiseLookup(const char *name, int (*same)(const char *, const char *))
{
    if (!WkSehBlock || !WkSehSelector) return NULL;
    if (same(name, "ExRaiseStatus")) return (PVOID)WkExRaiseStatus;
    if (same(name, "ExRaiseAccessViolation")) return (PVOID)WkExRaiseAccessViolation;
    if (same(name, "ExRaiseDatatypeMisalignment")) return (PVOID)WkExRaiseDatatypeMisalignment;
    return NULL;
}

typedef VOID (NTAPI *BUG_CHECK)(ULONG, ULONG_PTR, ULONG_PTR, ULONG_PTR, ULONG_PTR);

/* The object manager's own KeBugCheckEx; does not return. */
static void bugCheck(ULONG code, ULONG_PTR p1, ULONG_PTR p2, ULONG_PTR p3, ULONG_PTR p4)
{
    const WK_EXPORT *e;
    for (e = WkObjectExports; e->Name; ++e) {
        const char *a = e->Name, *b = "KeBugCheckEx";
        while (*a && *a == *b) ++a, ++b;
        if (!*a && !*b) {
            ((BUG_CHECK)e->Address)(code, p1, p2, p3, p4);
            break;
        }
    }
    for (;;) ;
}

/* SET_OF_INVALID_CONTEXT: the continuation would lower the kernel ESP. */
void WkSehInvalidContext(unsigned int esp, unsigned int previous, void *context)
{
    bugCheck(0x30, esp, previous, (ULONG_PTR)context, 0);
}

/* No handler took it: KMODE_EXCEPTION_NOT_HANDLED, as the kernel's
 * documented behaviour. */
void WkSehUnhandled(WK_SEH_RECORD *record)
{
    bugCheck(0x1e, record->Code, (ULONG_PTR)record->Address, record->Information[0],
        record->Information[1]);
}

/* ------------------------------------------------ faults (step 7) */

/* One range of code whose faults the VMM gives WINWDM: an
 * Exception_Handler_Struc first, as Install_Exception_Handler keeps it by
 * address; its handler the stub below, which pushes the range and jumps to
 * WkSehFaultEntry (vxd_plat.asm), so that the fault's range is known. */
typedef struct WK_SEH_RANGE {
    ULONG Reserved, Start, Last, Handler;
    UCHAR Stub[12];
    struct WK_SEH_RANGE *Next;
    ULONG Handle, End;
    char Name[16];
} WK_SEH_RANGE;

VOID WK_CDECL WkSehFaultEntry(VOID);
DECLSPEC_NORETURN void __cdecl WkSehContinue(void *context);
ULONG WK_CDECL WkVmmInstallExceptionHandler(PVOID structure);
ULONG WK_CDECL WkVmmRemoveExceptionHandler(PVOID structure);

static WK_SEH_RANGE *ranges;
BOOLEAN WkSehOwnCovered = FALSE;       /* WINWDM's own range installed (vxd_plat.c) */

typedef VOID (WK_CDECL *WK_VMM_FAULT_HOOK)(VOID);
VOID WK_CDECL WkVmmFaultHook0(VOID);
VOID WK_CDECL WkVmmFaultHook1(VOID);
VOID WK_CDECL WkVmmFaultHook3(VOID);
VOID WK_CDECL WkVmmFaultHook4(VOID);
VOID WK_CDECL WkVmmFaultHook5(VOID);
VOID WK_CDECL WkVmmFaultHook6(VOID);
VOID WK_CDECL WkVmmFaultHook13(VOID);
VOID WK_CDECL WkVmmFaultHook14(VOID);
VOID WK_CDECL WkSehFaultReturn(VOID);
ULONG WK_CDECL WkVmmHookFault(ULONG vector, WK_VMM_FAULT_HOOK hook);
ULONG WK_CDECL WkVmmUnhookFault(ULONG vector, WK_VMM_FAULT_HOOK hook);
ULONG WK_CDECL WkVmmDebuggerPresent(VOID);
ULONG WK_CDECL WkVmmCopyPageTable(ULONG page, ULONG count, PULONG buffer, ULONG flags);

static const struct {
    ULONG Vector;
    WK_VMM_FAULT_HOOK Hook;
} faultHooks[] = {
    { 0, WkVmmFaultHook0 }, { 1, WkVmmFaultHook1 }, { 3, WkVmmFaultHook3 }, { 4, WkVmmFaultHook4 },
    { 5, WkVmmFaultHook5 }, { 6, WkVmmFaultHook6 }, { 13, WkVmmFaultHook13 }, { 14, WkVmmFaultHook14 }
};

static ULONG installed, refused;
static WK_FAULT_SLOT faultSlots[WK_FAULT_SLOTS];

/* KERNEL.DOC, Hook_VMM_Fault: after Sys_Critical_Init, ahead of the
 * VMM's handlers. The private frame was read only on VMM 4.00. Leave
 * #DB and #BP to an attached debugger. #MF and #XM need their own state
 * and status decoding. */
VOID WkSehHookFaults(VOID)
{
    ULONG i, debug;
    char line[96];
    if (!WkFaultHooksSupported(WkPlatKind() == WK_PLATFORM_95, WkPlat31VmmVersion())) {
        WkPlatDebug("WINWDM: structured exceptions: fault hooks require VMM 4.00\r\n");
        return;
    }
    debug = WkVmmDebuggerPresent();
    for (i = 0; i < sizeof(faultHooks) / sizeof(faultHooks[0]); ++i) {
        ULONG vector = faultHooks[i].Vector, bit = 1UL << vector;
        if ((installed & bit) || (debug && (vector == 1 || vector == 3))) continue;
        if (WkVmmHookFault(vector, faultHooks[i].Hook)) installed |= bit;
        else if (!(refused & bit)) {
            refused |= bit;
            say(line, sizeof(line), "WINWDM: structured exceptions: Hook_VMM_Fault refused vector %lx\r\n", vector);
            WkPlatDebug(line);
        }
    }
}

VOID WkSehUnhookFaults(VOID)
{
    ULONG i;
    char line[96];
    for (i = 0; i < sizeof(faultHooks) / sizeof(faultHooks[0]); ++i) {
        ULONG vector = faultHooks[i].Vector, bit = 1UL << vector;
        if (!(installed & bit)) continue;
        if (WkVmmUnhookFault(vector, faultHooks[i].Hook)) installed &= ~bit;
        else {
            say(line, sizeof(line), "WINWDM: structured exceptions: Unhook_VMM_Fault refused vector %lx\r\n", vector);
            WkPlatDebug(line);
        }
    }
    /* Called masked on exit or failed start. A refused unhook must still
     * chain through the resident image. Pending returns keep their target. */
    for (i = 0; i < WK_FAULT_SLOTS; ++i) faultSlots[i].Ready = 0;
}

/* Called masked on one processor. Each outstanding call has its own
 * return word on the VMM stack. A nested fault can run through another
 * record while the outer handler is still in the chain. Direct traps
 * require the retail call depth and the hook's current CS before taking
 * a slot or editing the frame. Leave #DB and #BP to a debugger even if
 * it attached after installation (KERNEL.DOC, Test_Debug_Installed). */
int __cdecl WkSehFaultObserve(unsigned int *frame, PULONG ret, ULONG vector, ULONG cr2,
    ULONG cs, ULONG dr6)
{
    WK_SEH_RANGE *range, *stepEnd = NULL;
    WK_FAULT_SLOT *slot = NULL;
    WK_FAULT fault;
    ULONG i, ip, frameAddress = (ULONG)frame, key = (ULONG)ret;
    int direct = vector == 1 || vector == 3 || vector == 4;
    int singleStep = (dr6 & 0xe00f) == 0x4000;
    /* In the debug VMM the reentrant ring-0 hook call is about 20h below
     * EBP (locked object +0579h to +05d1h). Only inspect a nearby frame
     * on this stack, with room for the saved fields. */
    if (!WkSehBlock || frameAddress < key || frameAddress - key > 128 ||
        frameAddress > 0xffffffffUL - WK_FAULT_ESP_BYTES) return 0;
    if ((vector == 1 || vector == 3) && WkVmmDebuggerPresent()) return 0;
    ip = frame[WK_FAULT_EIP];
    for (range = ranges; range; range = range->Next) {
        if (!WkFaultInRange(vector, ip, range->Start, range->End)) continue;
        /* An adjacent range owns its start. With no such range, DR6.BS
         * admits a step out only with B0-B3, BD and BT clear (Intel SDM
         * Vol. 3, Debug Status Register). An instruction breakpoint at End is
         * outside unless an adjacent range actually owns that byte. */
        if (vector != 1 || ip != range->End) break;
        if (singleStep && !stepEnd) stepEnd = range;
    }
    if (!range) range = stepEnd;
    if (!range || ip == range->Handler) return 0;
    fault.Vector = vector;
    fault.Eip = ip;
    fault.Cs = frame[WK_FAULT_CS];
    fault.Error = vector == 13 || vector == 14 ? frame[WK_FAULT_ERROR] : 0;
    fault.Flags = frame[WK_FAULT_FLAGS];
    fault.Esp = frameAddress + WK_FAULT_ESP_BYTES;
    fault.Cr2 = cr2;
    fault.Target = range->Handler;
    if (direct && !WkFaultCanRedirect(&fault, cs, key, range->Start, range->End)) return 0;
    for (i = 0; i < WK_FAULT_SLOTS; ++i) {
        WK_FAULT_SLOT *at = &faultSlots[i];
        if (at->Ready && at->Fault.Esp == fault.Esp) at->Ready = 0;
        if (at->Key == key) slot = at;   /* a stack word reused after a nonreturning hook */
        else if (!slot && !at->Key && !at->Ready) slot = at;
    }
    if (!slot) return 0;
    slot->Ready = 0;
    slot->Fault = fault;
    if (direct) {
        WkFaultRedirectTrap(slot, frame);
        return 1;
    }
    slot->Key = key;
    slot->Frame = frameAddress;
    slot->Return = *ret;
    *ret = (ULONG)WkSehFaultReturn;
    return 0;
}

/* A previous handler can resolve the exception, including a pageable
 * access, and return normally. Only the change to this range's stub
 * proves that a range entry is due. A hardware interrupt may delay that
 * entry and use other stack slots. Match the restored ESP and range
 * again at consumption, before logging, reading operands or dispatch. */
ULONG __cdecl WkSehFaultChained(PULONG ret)
{
    ULONG i;
    for (i = 0; i < WK_FAULT_SLOTS; ++i) {
        WK_FAULT_SLOT *slot = &faultSlots[i];
        if (slot->Key == (ULONG)ret) {
            const unsigned int *frame = (const unsigned int *)slot->Frame;
            slot->Key = 0;
            if (WkSehBlock) WkFaultReady(slot, frame[WK_FAULT_EIP]);
            return slot->Return;
        }
    }
    /* Each trampoline is installed only after its return word is saved.
     * A missing word leaves no VMM continuation to use. */
    for (;;) ;
}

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
    if (!WkSehBlock || !bytes || start + bytes < start) return FALSE;
    r = WkPlatAllocate(sizeof(*r));
    if (!r) return FALSE;
    r->Reserved = 0;
    r->Start = start;
    /* The debug VMM's range check at locked object +4dd7h is inclusive.
     * This structure is kept by address. Store the exclusive end after
     * its VMM fields, for validation and for the diagnostics below. */
    r->Last = start + bytes - 1;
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

typedef struct WK_FAULT_MEMORY {
    const ULONG *Context;
    ULONG StackBase;
} WK_FAULT_MEMORY;

/* vxd_plat.asm captures the DDK's i386 CONTEXT. Only re-read operands
 * in a registered image, the active stack above fault ESP, or WINWDM's
 * three TIB words. A present mapping alone cannot identify RAM or rule
 * out a device read. KERNEL.DOC, _CopyPageTable, describes the residency
 * check. The check and read run with interrupts masked on this CPU. */
static int faultRead(void *opaque, unsigned int segment, unsigned int address,
    unsigned int bytes, unsigned int *value)
{
    static const UCHAR offsets[] = { 0x94, 0xbc, 0xc8, 0x98, 0x90, 0x8c };
    const WK_FAULT_MEMORY *memory = (const WK_FAULT_MEMORY *)opaque;
    const ULONG *c = memory->Context;
    ULONG selector = c[offsets[segment] / 4], i, end, result = 0, pte, page, last;
    if (selector == c[0xc8 / 4] || selector == c[0xbc / 4]) {
        WK_SEH_RANGE *r;
        end = address + bytes;
        if (end < address) return 0;
        if (address < c[0xc4 / 4] || end > memory->StackBase) {
            for (r = ranges; r; r = r->Next)
                if (address >= r->Start && end <= r->End) break;
            if (!r) return 0;
        }
    } else if (selector && selector == WkSehSelector && address <= 12 - bytes) {
        address += (ULONG)WkSehBlock;
        end = address + bytes;
    } else return 0;
    page = address >> 12;
    last = (end - 1) >> 12;
    for (; page <= last; ++page)
        if (!WkVmmCopyPageTable(page, 1, &pte, 0) || !(pte & 1)) return 0;
    for (i = 0; i < bytes; ++i)
        result |= (ULONG)*(const volatile UCHAR *)(address + i) << (i * 8);
    *value = result;
    return 1;
}

/* The VMM has already IRETed to the range stub (KERNEL.DOC). Set up
 * the exception and its original context before the same dispatch and
 * continuation checks as RtlRaiseException. */
void __cdecl WkSehFaultCore(void *context, WK_SEH_RANGE *range)
{
    WK_SEH_RECORD record;
    PULONG c = (PULONG)context, top;
    WK_FAULT fault;
    WK_FAULT_INFO info;
    WK_FAULT_MEMORY memory;
    unsigned int fatalTrap;
    ULONG base, words, i, token = WkPlatDisable();
    int valid = 0, overflow = 0;
    char line[320];
    WkSehZero(&fault, sizeof(fault));
    fault.Vector = WK_FAULT_UNKNOWN;
    memory.Context = c;
    memory.StackBase = 0;
    if (WkFaultTake(faultSlots, range->Handler, c[0xc4 / 4], &fault)) {
        valid = WkFaultValid(&fault, c[0xbc / 4], c[0xc4 / 4], range->Start, range->End);
        if (valid) {
            /* As with CAPTURE's PUSHFD, the dispatched flags omit RF
             * (Intel SDM Vol. 2, PUSHF/PUSHFD). */
            c[0xc0 / 4] = fault.Flags & ~0x10000U;
            /* KiTrap01Handler clears TF before dispatch. */
            if (fault.Vector == 1) c[0xc0 / 4] &= ~WK_FAULT_TF;
            if (fault.Vector == 0 || fault.Vector == 13)
                memory.StackBase = WkSehActive() ? WkSehBlock[1] : 0;
            if (fault.Vector == 0) {
                unsigned int reg[8];
                reg[0] = c[0xb0 / 4]; reg[1] = c[0xac / 4]; reg[2] = c[0xa8 / 4]; reg[3] = c[0xa4 / 4];
                reg[4] = c[0xc4 / 4]; reg[5] = c[0xb4 / 4]; reg[6] = c[0xa0 / 4]; reg[7] = c[0x9c / 4];
                overflow = WkFaultDivideOverflow(fault.Eip, reg, faultRead, &memory);
            }
        }
    }
    fatalTrap = WkFaultBugCheck(&fault, valid, faultRead, &memory);
    WkPlatRestore(token);
    /* The ring keeps no address: the faulting EIP as an offset in its range. */
    if (fault.Eip >= range->Start && fault.Eip < range->End)
        say(line, sizeof(line), "WINWDM: fault vector %lx at %s+%lx error %lx valid %lu\r\n",
            (ULONG)fault.Vector, range->Name, (ULONG)(fault.Eip - range->Start), (ULONG)fault.Error, (ULONG)valid);
    else
        say(line, sizeof(line), "WINWDM: fault vector %lx outside %s error %lx valid %lu\r\n",
            (ULONG)fault.Vector, range->Name, (ULONG)fault.Error, (ULONG)valid);
    WkPlatDebugPair(NULL, line);
    say(line, sizeof(line), "WINWDM: fault vector %lx frame EIP %lx error %lx valid %lu\r\n",
        (ULONG)fault.Vector, (ULONG)fault.Eip, (ULONG)fault.Error, (ULONG)valid);
    WkPlatDebugPort(line);
    if (fatalTrap) bugCheck(0x7f, fatalTrap, 0, 0, 0);
    WkFaultInfo(&fault, valid, overflow, &info);
    WkSehContextEip(context) = info.ContextEip;
    WkSehZero(&record, sizeof(record));
    record.Code = info.Code;
    record.Address = (PVOID)info.Address;
    record.NumberParameters = info.Count;
    for (i = 0; i < info.Count; ++i) record.Information[i] = info.Parameter[i];
    if (!valid) record.Flags = WK_SEH_NONCONTINUABLE;
    if (WkSehActive() && WkSehHead() != WK_SEH_END && WkSehDispatchContinue(&record, context)) {
        WkSehContinue(context);
    }
    say(line, sizeof(line), "WINWDM: a fault in %s (%lu bytes) no handler took\r\n",
        range->Name, range->End - range->Start);
    WkPlatDebugPair(NULL, line);
    top = (PULONG)c[0xc4 / 4];
    say(line, sizeof(line), "WINWDM: a fault in %s %lx-%lx no handler took: eax %lx ebx %lx ecx %lx edx %lx esi %lx edi %lx "
        "ebp %lx esp %lx\r\n", range ? range->Name : "?", range ? range->Start : 0,
        range ? range->End : 0, c[0xb0 / 4], c[0xa4 / 4], c[0xac / 4], c[0xa8 / 4], c[0xa0 / 4], c[0x9c / 4],
        c[0xb4 / 4], c[0xc4 / 4]);
    WkPlatDebugPort(line);
    base = WkSehActive() ? WkSehBlock[1] : 0;
    words = WkSehFaultStackWords((ULONG)top, base);
    for (i = 0; i < words; ++i) {
        say(line, sizeof(line), "WINWDM: fault stack +%lx %lx\r\n", i * sizeof(*top), top[i]);
        WkPlatDebugPort(line);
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
