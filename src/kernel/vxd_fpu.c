/* KeSaveFloatingPointState and KeRestoreFloatingPointState on the VMM
 * backend (design record 0184, section 4): a pair is served at exactly
 * DISPATCH_LEVEL; the image VMCPD left live is saved into a block of a
 * fixed pool, the caller gets a fresh FPU, and the restore puts the image
 * and CR0's TS and NE back. The trusted stack below decides every restore;
 * the caller's buffer only carries a tag and a sequence number.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "vxd_plat31.h"
#include "vxd_vmm.h"
#include "wdmcpu.h"
#include "vxd_fpu.h"

#define WK_CR4_OSFXSR_BIT 0x200UL   /* CR4 bit 9 */

#define WK_ILLEGAL_FLOAT_CONTEXT ((NTSTATUS)0xc000014aL)
VOID NTAPI WkVxdBugCheckEx(ULONG code, ULONG_PTR p1, ULONG_PTR p2, ULONG_PTR p3, ULONG_PTR p4);
VOID WK_CDECL WkPlatCpuInfo(WK_CPU_INFO *info);   /* vxd_plat.asm */

typedef struct {
    PULONG Buffer;
    PUCHAR Block;
    KIRQL Irql;
    PVOID Thread;                      /* the hosted thread, or NULL */
    ULONG_PTR Native;                  /* the VMM thread (4.x), 1 on 3.x */
    ULONG_PTR Vm;
    ULONG Kept;                        /* CR0's TS and NE as found */
    ULONG Sequence;
} WK_FPU_ENTRY;

volatile ULONG WkFpuSwitches[4] = { 0 };       /* vxd_plat.asm's switch counters */
volatile ULONG WkFpuNoSwitch = 0;

static PUCHAR pool;
static BOOLEAN started, usable, poolFailed, cr4Exists, logged[8];
static WK_FPU_ENTRY stack[WK_FPU_SLOTS];
static ULONG sequence;
static ULONG freeMask;                 /* bit i: block i is free */

static VOID tell(PCSTR text, ...)
{
    char line[96];
    va_list arguments;
    va_start(arguments, text);
    WkFormat(line, sizeof(line), text, arguments);
    va_end(arguments);
    WkPlatDebug(line);
}

static VOID logOnce(ULONG index, PCSTR text)
{
    if (index < sizeof(logged) && !logged[index]) {
        logged[index] = TRUE;
        WkPlatDebug(text);
    }
}

static VOID fpuStop(ULONG kind, ULONG_PTR p2, ULONG_PTR p3)
{
    WkVxdBugCheckEx(WK_INVALID_FLOATING_POINT_STATE, kind, p2, p3, 0);
}

/* What was kept at the save is not what is there at the restore. */
static VOID changed(ULONG what, ULONG_PTR kept, ULONG_PTR now)
{
    WkVxdBugCheckEx(WK_INVALID_FLOATING_POINT_STATE, WK_FPU_STOP_CHANGED, what, kept, now);
}

VOID WK_CDECL WkFpuGateStop(ULONG service)
{
    fpuStop(WK_FPU_STOP_SERVICE, service, 0);
}

VOID WK_CDECL WkFpuReturnStop(VOID)
{
    WK_FPU_ENTRY *e = &stack[WkFpuDepth - 1];
    fpuStop(WK_FPU_STOP_RETURN, e->Thread ? (ULONG_PTR)e->Thread : e->Native, WkFpuDepth);
}

BOOLEAN WkFpuRefuseService(PCSTR what)
{
    if (!WkFpuDepth) return FALSE;
    (void)what;
    logOnce(0, "WINWDM: a blocking service was refused inside a floating-point pair\r\n");
    return TRUE;
}

/* Stage-2 start (section 4.2, item 7; section 4.5): with no pair open and
 * before any hosted driver is started. */
VOID WkFpuStart(VOID)
{
    WK_CPU_INFO info;
    ULONG flags, i;
    if (started) return;
    started = TRUE;
    {
        PUCHAR p = (PUCHAR)&info;
        for (i = 0; i < sizeof(info); ++i) p[i] = 0;
    }
    flags = WkPlatDisable();
    WkPlatCpuInfo(&info);
    WkPlatRestore(flags);
    cr4Exists = (info.Features & 0x4EUL) != 0;
    usable = (info.Features & 1UL) != 0;        /* CPUID, and an x87 on the chip */
    if (usable && cr4Exists && (info.Cr4 & WK_CR4_OSFXSR_BIT)) usable = FALSE;
    if (WkPlat31VmmVersion() >= 0x0400) {
        ULONG coprocessor = 0, version = 0;
        if (!WkVxdLoaded("VMCPD")) usable = FALSE;
        else {
            version = WkVmcpdVersion(&coprocessor);
            tell("WINWDM: VMCPD %lu.%02lu, coprocessor %lu\r\n",
                (version >> 8) & 0xffUL, version & 0xffUL, coprocessor);
            if (!coprocessor || ((version >> 8) & 0xffUL) != 4) usable = FALSE;
        }
        WkFpuNoSwitch = 1;
    }
    WkFpuStopHook = fpuStop;
    WkPlatInstallSwitchCounters(WkPlat31VmmVersion() >= 0x0400);
    pool = WkPlatAllocate(WK_FPU_SLOTS * WK_FPU_IMAGE + 16);
    if (!pool) {
        poolFailed = TRUE;
        WkPlatDebug("WINWDM: no floating-point save pool\r\n");
    } else {
        pool = (PUCHAR)(((ULONG_PTR)pool + 15) & ~(ULONG_PTR)15);
        for (i = 0; i < WK_FPU_SLOTS; ++i) freeMask |= 1UL << i;
    }
}

/* System_Exit, after the interrupt gate is closed (section 4.3). The pool
 * stays: a static VxD's heap goes with the system. */
VOID WkFpuExit(VOID)
{
    if (WkFpuDepth) WkPlatDebug("WINWDM: a floating-point pair was open at System_Exit\r\n");
}

BOOLEAN WkFpuUsable(VOID) { return usable; }

#ifdef WK_FPU_COUNT
/* The QA image's counters (record 0184, section 7.4), written with no pair
 * open. */
static ULONG restores, deepest;
static VOID report(VOID)
{
    tell("WINWDM: FPU restores %lu deepest %lu passes %lu\r\n", restores, deepest, WkFpuPassRefusals);
    tell("WINWDM: FPU VM switches %lu inside %lu\r\n", WkFpuSwitches[0], WkFpuSwitches[1]);
    tell("WINWDM: FPU thread switches %lu inside %lu\r\n", WkFpuSwitches[2], WkFpuSwitches[3]);
}
#endif

static ULONG findEntry(PULONG buffer)
{
    ULONG i;
    for (i = WkFpuDepth; i--;)
        if (stack[i].Buffer == buffer) return i;
    return 0xffffffffUL;
}

NTSTATUS NTAPI WkVxdKeSaveFloatingPointState(PVOID save)
{
    PULONG buffer = save;
    WK_FPU_ENTRY *e;
    ULONG flags, block, kept;
    if (WkIrql != DISPATCH_LEVEL || !usable || !buffer) return WK_ILLEGAL_FLOAT_CONTEXT;
    if (poolFailed || !pool) return STATUS_INSUFFICIENT_RESOURCES;
    flags = WkPlatDisable();
    if (findEntry(buffer) != 0xffffffffUL) {
        WkPlatRestore(flags);
        fpuStop(0, buffer[2], 1);
        return WK_ILLEGAL_FLOAT_CONTEXT;
    }
    if (WkFpuDepth >= WK_FPU_SLOTS || !freeMask) {
        WkPlatRestore(flags);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    for (block = 0; !(freeMask & (1UL << block)); ++block) ;
    kept = WkPlatFpuTake(pool + block * WK_FPU_IMAGE, cr4Exists);
    if (kept & WK_FPU_REFUSED) {
        WkPlatRestore(flags);
        return WK_ILLEGAL_FLOAT_CONTEXT;
    }
    freeMask &= ~(1UL << block);
    e = &stack[WkFpuDepth];
    e->Buffer = buffer;
    e->Block = pool + block * WK_FPU_IMAGE;
    e->Irql = WkIrql;
    e->Thread = WkSchedCurrentThread();
    e->Native = WkPlatCurrentThread();
    e->Vm = WkPlatCurrentVm();
    e->Kept = kept;
    e->Sequence = ++sequence;
    buffer[0] = WK_FPU_TAG_OPEN;
    buffer[1] = e->Sequence;
    buffer[2] = WK_FPU_VALID;
    buffer[3] = buffer[4] = buffer[5] = buffer[6] = buffer[7] = 0;
    ++WkFpuDepth;
#ifdef WK_FPU_COUNT
    if (WkFpuDepth > deepest) deepest = WkFpuDepth;
#endif
    WkPlatRestore(flags);
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI WkVxdKeRestoreFloatingPointState(PVOID save)
{
    PULONG buffer = save;
    WK_FPU_ENTRY *e;
    ULONG flags, index;
    ULONG_PTR now;
    if (!buffer) return WK_ILLEGAL_FLOAT_CONTEXT;
    flags = WkPlatDisable();
    index = findEntry(buffer);
    /* Section 4.3, the restore's order: the trusted entries decide. */
    if (index == 0xffffffffUL) {
        WkPlatRestore(flags);
        return WK_ILLEGAL_FLOAT_CONTEXT;
    }
    e = &stack[index];
    if (index != WkFpuDepth - 1 || buffer[0] != WK_FPU_TAG_OPEN || buffer[1] != e->Sequence ||
        buffer[2] != WK_FPU_VALID) {
        WkPlatRestore(flags);
        fpuStop(0, buffer[2], 0);
        return WK_ILLEGAL_FLOAT_CONTEXT;
    }
    if (e->Irql != WkIrql) {
        WkPlatRestore(flags);
        fpuStop(1, e->Irql, WkIrql);
        return WK_ILLEGAL_FLOAT_CONTEXT;
    }
    /* The owner: the hosted thread, or for a native context the VMM thread. */
    if (e->Thread != WkSchedCurrentThread() || (!e->Thread && e->Native != WkPlatCurrentThread())) {
        WkPlatRestore(flags);
        fpuStop(2, e->Thread ? (ULONG_PTR)e->Thread : e->Native,
            WkSchedCurrentThread() ? (ULONG_PTR)WkSchedCurrentThread() : WkPlatCurrentThread());
        return WK_ILLEGAL_FLOAT_CONTEXT;
    }
    /* Section 4.2, item 6: the VM, the VMM thread under a hosted owner, then TS. */
    now = WkPlatCurrentVm();
    if (e->Vm != now) {
        WkPlatRestore(flags);
        changed(1, e->Vm, now);
        return WK_ILLEGAL_FLOAT_CONTEXT;
    }
    now = WkPlatCurrentThread();
    if (e->Native != now) {
        WkPlatRestore(flags);
        changed(2, e->Native, now);
        return WK_ILLEGAL_FLOAT_CONTEXT;
    }
    if (WkPlatFpuTsSet()) {
        WkPlatRestore(flags);
        changed(3, 0, WK_CR0_TS);
        return WK_ILLEGAL_FLOAT_CONTEXT;
    }
    WkPlatFpuGive(e->Block, e->Kept);
    freeMask |= 1UL << (ULONG)((e->Block - pool) / WK_FPU_IMAGE);
    buffer[0] = WK_FPU_TAG_DONE;
    e->Buffer = NULL;
    --WkFpuDepth;
    WkPlatRestore(flags);
#ifdef WK_FPU_COUNT
    if (!(++restores % 5000) && !WkFpuDepth) report();
#endif
    return STATUS_SUCCESS;
}
