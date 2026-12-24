/* Stage 2 of the VMM backend (design record 0004): the Windows 95
 * platform. The platform interface of vxd_host.h and the services of
 * vxd_vmm.h over the thunks of vxd_plat.asm, and stage 2's entry points
 * from the control procedure (vxd.asm).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_host.h"
#include "vxd_vmm.h"
#include "vxd_plat31.h"
#include "vxd_tree31.h"
#include "vxd_seh.h"
#include "vxd_vdmad.h"
#include "vxd_crashdma.h"
#include "wdmrtl.h"
#include "vxd_fpu.h"

/* Values from the Windows 98 SE DDK's VMM.H. */
#define PG_SYS 1
#define PAGEZEROINIT 0x00000001UL
#define PAGEUSEALIGN 0x00000002UL
#define PAGECONTIG 0x00000004UL
#define PAGEFIXED 0x00000008UL
#define HEAPZEROINIT 0x00000001UL

PVOID WK_CDECL WkVmmHeapAllocate(ULONG bytes, ULONG flags);
ULONG WK_CDECL WkVmmHeapFree(PVOID address, ULONG flags);
PVOID WK_CDECL WkVmmPageAllocate(ULONG pages, ULONG type, ULONG vm, ULONG alignMask, ULONG minPhys,
    ULONG maxPhys, PULONG physical, ULONG flags, PULONG handle);
ULONG WK_CDECL WkVmmGetPhysPageInfo(ULONG first, ULONG count, ULONG flags);
ULONG WK_CDECL WkVmmPageFree(ULONG handle, ULONG flags);
ULONG WK_CDECL WkVmmCopyPageTable(ULONG page, ULONG count, PULONG buffer, ULONG flags);
ULONG WK_CDECL WkVmmMapPhysToLinear(ULONG physical, ULONG bytes, ULONG flags);
ULONG WK_CDECL WkVmmLinPageLock(ULONG page, ULONG count, ULONG flags);
ULONG WK_CDECL WkVmmLinPageUnLock(ULONG page, ULONG count, ULONG flags);
ULONG WK_CDECL WkVmmSystemTime(VOID);
ULONG WK_CDECL WkVmmReenterCount(VOID);
ULONG WK_CDECL WkVtdInterruptPeriod(VOID);
ULONG WK_CDECL WkVmmScheduleEvent(VOID);
VOID WK_CDECL WkVmmCancelEvent(ULONG handle);
ULONG WK_CDECL WkVmmSetTimeOut(ULONG milliseconds, ULONG which);
VOID WK_CDECL WkVmmCancelTimeOut(ULONG handle);
PCSTR WK_CDECL WkVmmConfigDirectory(VOID);
ULONG WK_CDECL WkVmmGetDdb(PCSTR name);
ULONG WK_CDECL WkVmmGetVersion(VOID);
LONG WK_CDECL WkVmmRegOpenKey(WK_HKEY key, PCSTR subkey, WK_HKEY *result);
ULONG WK_CDECL WkVmmCreateSemaphore(ULONG tokens);
VOID WK_CDECL WkVmmDestroySemaphore(ULONG handle);
VOID WK_CDECL WkVmmWaitSemaphore(ULONG handle, ULONG flags);
VOID WK_CDECL WkVmmSignalSemaphoreNoSwitch(ULONG handle);
ULONG WK_CDECL WkVwin32CreateRing0Thread(ULONG stack, VOID (WK_CDECL *start)(VOID), ULONG argument,
    VOID (WK_CDECL *failed)(VOID));
VOID WK_CDECL WkPlatFileWorkerThunk(VOID);
VOID WK_CDECL WkPlatFileWorkerLoop(VOID);
VOID WK_CDECL WkPlatHangThreadThunk(VOID);
VOID WK_CDECL WkPlatHangThreadLoop(VOID);
VOID WK_CDECL WkPlatHaltMasked(VOID);
VOID WK_CDECL WkPlatSwitchStacks(PULONG fromEsp, ULONG toEsp);

static volatile ULONG passEvent, passTimeOut, tickTimeOut;
static BOOLEAN started, stopping;
static volatile ULONG tickDelivered;
static BOOLEAN logReady;
static ULONGLONG bootTime;
static ULONG lastBiasRefresh;
static BOOLEAN biasRefreshDue, biasAppyPending;
VOID WK_CDECL WkBiasAppyThunk(unsigned long unused);
static volatile ULONG fileSemaphore;
#define WK_BIAS_REFRESH_MS 1000
static char windowsDirectory[128];

/* ------------------------------------------------------------ time */

ULONG WkPlatMilliseconds(VOID) { return WkVmmSystemTime(); }
ULONGLONG WkPlatBootSystemTime(VOID)
{
    return bootTime + (WkPlat31IsWindows95() ? WkVxd95BootBias() : 0);
}

/* VTD.H and BASEDEF.H return CMS (milliseconds). The 10 ms scheduler
 * increment is a virtual tick, independent of the actual IRQ0 period. */
ULONG WkPlatTimerIncrement95(VOID)
{
    return WkVtdInterruptPeriod() * 10000;
}

static ULONG cmos(ULONG index)
{
    WkPlatPortWrite(0x70, 1, index);
    return WkPlatPortRead(0x71, 1);
}

static ULONG fromBcd(ULONG value, BOOLEAN binary) { return binary ? value : (value >> 4) * 10 + (value & 15); }

/* The CMOS clock, read once with interrupts masked, as 100 ns units since
 * 1 January 1601. Days are counted in 32 bits; only the last step is a
 * 64-bit multiplication. */
static VOID readBootTime(VOID)
{
    static const USHORT before[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    ULONG token = WkPlatDisable(), spins = 0, status, second, minute, hour, day, month, year, century, days, y;
    BOOLEAN binary, pm;
    while ((cmos(0x0A) & 0x80) && spins++ < 100000) ;
    status = cmos(0x0B);
    second = cmos(0x00); minute = cmos(0x02); hour = cmos(0x04);
    day = cmos(0x07); month = cmos(0x08); year = cmos(0x09); century = cmos(0x32);
    WkPlatRestore(token);
    binary = (status & 4) != 0;
    pm = !(status & 2) && (hour & 0x80);
    second = fromBcd(second, binary);
    minute = fromBcd(minute, binary);
    hour = fromBcd(hour & 0x7f, binary);
    if (!(status & 2)) hour = (hour % 12) + (pm ? 12 : 0);
    day = fromBcd(day, binary);
    month = fromBcd(month, binary);
    year = fromBcd(year, binary);
    century = fromBcd(century, binary);
    year += (century >= 19 && century <= 21) ? century * 100 : (year < 80 ? 2000 : 1900);
    if (month < 1 || month > 12 || day < 1 || day > 31) { bootTime = 0; return; }
    /* Days from 1601-01-01 to the first of this year, then into the year. */
    y = year - 1601;
    days = y * 365 + y / 4 - y / 100 + y / 400 + before[month - 1] + day - 1;
    if (month > 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0)) ++days;
    bootTime = ((ULONGLONG)days * 86400 + hour * 3600 + minute * 60 + second) * WK_U64C(10000000);
    /* Get_System_Time counts from the VMM's start; take it off. */
    {
        ULONGLONG since = (ULONGLONG)WkVmmSystemTime() * 10000;
        bootTime = bootTime > since ? bootTime - since : 0;
    }
}

/* ------------------------------------------------- the pass and timers */

static VOID format(char *line, ULONG size, PCSTR text, ...)
{
    va_list arguments;
    va_start(arguments, text);
    WkFormat(line, size, text, arguments);
    va_end(arguments);
}


VOID WkPlatRequestPass(VOID)
{
    ULONG token = WkPlatDisable();
    if (!passEvent && started) passEvent = WkVmmScheduleEvent();
    WkPlatRestore(token);
}

#ifdef WK_FS_COUNT
/* Built only with WK_FS_COUNT (the Makefile's fsdiag target; never in a release image).
 * What FS the VMM's calls brought (vxd_plat.asm), told when it has changed;
 * a hardware interrupt's also when its entries have, so that no line for it
 * means that it was not entered. Each line is read with interrupts masked. */
extern volatile ULONG WkFsEntries[4], WkFsOther[4], WkFsLast[4];
static ULONG fsToldOther[4], fsToldEntries[4];
static VOID tellFs(VOID)
{
    static const char *const names[4] = { "event", "time-out", "tick", "interrupt" };
    ULONG i;
    for (i = 0; i < 4; ++i) {
        ULONG token = WkPlatDisable(), entries = WkFsEntries[i], other = WkFsOther[i], last = WkFsLast[i];
        WkPlatRestore(token);
        if (other != fsToldOther[i] || (i == 3 && entries != fsToldEntries[i])) {
            char line[120];
            fsToldOther[i] = other;
            fsToldEntries[i] = entries;
            format(line, sizeof(line), "WINWDM: FS at the VMM's %s: %lu of %lu entries another selector, last %lx\r\n",
                names[i], other, entries, last);
            WkPlatDebugPort(line);
        }
    }
}
#else
#define tellFs() ((void)0)
#endif

static VOID refreshBiasIfDue(VOID)
{
    ULONG flags = WkPlatDisable();
    BOOLEAN due = biasRefreshDue;
    biasRefreshDue = FALSE;
    WkPlatRestore(flags);
    if (due && !stopping) WkVxd95RefreshTimeBias();
}

VOID WK_CDECL WkBiasAppyRefresh(unsigned long unused)
{
    (void)unused;
    refreshBiasIfDue();
    biasAppyPending = FALSE;
}

VOID WK_CDECL WkPlatOnEvent(VOID)
{
    passEvent = 0;
    tellFs();
    WkSchedPassFromEvent();
    WkPnpSubmitNative();
    /* CONFIGMG appy time supplies a native context even on a VWIN32
     * without the ring-zero file-thread service. */
    if (biasRefreshDue && !fileSemaphore && !biasAppyPending && !stopping && !WkSchedInPass() &&
        !WkFileCallerWaiting() && WkTree && WkTree->CallAtAppyTime) {
        biasAppyPending = TRUE;
        if (WkTree->CallAtAppyTime(WkBiasAppyThunk, 0, 0) != WK_CR_SUCCESS)
            biasAppyPending = FALSE;
    }
}

VOID WkPlatArmTimer(ULONG milliseconds)
{
    ULONG token = WkPlatDisable();
    if (passTimeOut) WkVmmCancelTimeOut(passTimeOut);
    passTimeOut = milliseconds && !stopping ? WkVmmSetTimeOut(milliseconds, 0) : 0;
    WkPlatRestore(token);
}

VOID WK_CDECL WkPlatOnTimeOut(VOID)
{
    ++WkVxdInterruptDepth;
    passTimeOut = 0;
    WkPlatRequestPass();
    --WkVxdInterruptDepth;
}

/* The 10 ms tick, re-armed from its own callback while stage 2 runs. */
VOID WK_CDECL WkPlatOnTick(VOID)
{
    ++WkVxdInterruptDepth;
    tickTimeOut = stopping ? 0 : WkVmmSetTimeOut(10, 1);
    /* Trace reports the callback delta even if its mask changes mid-wait. */
    ++tickDelivered;
    WkSchedTick();
    WkFileTick();
    if (WkPlat31IsWindows95()) {
        ULONG now = WkPlatMilliseconds();
        WkWdmAdjustLookasides(now);
        if (!stopping && (ULONG)(now - lastBiasRefresh) >= WK_BIAS_REFRESH_MS) {
            BOOLEAN wake = !biasRefreshDue;
            lastBiasRefresh = now;
            biasRefreshDue = TRUE;
            if (!fileSemaphore) WkPlatRequestPass();
            else if (wake) WkPlatFileWorkerWake();
        }
    }
    --WkVxdInterruptDepth;
}

/* ------------------------------------------------ masking, debug, ports */

ULONG WkPlatDisable(VOID)
{
    return WkCcSaveDisable();
}

VOID WkPlatRestore(ULONG token)
{
    if (token & WK_PLAT_INTERRUPT_FLAG) WkCcEnable();
}

ULONG WkPlatTickCount(BOOLEAN *armed)
{
    ULONG token = WkPlatDisable();
    ULONG delivered = tickDelivered;
    *armed = (BOOLEAN)(tickTimeOut != 0);
    WkPlatRestore(token);
    return delivered;
}

#if defined(WK_NO_HALT) && !defined(WK_CM_TRACE)
#error WK_NO_HALT requires WK_CM_TRACE
#endif

BOOLEAN WkPlatHalt(ULONG token, BOOLEAN *clockAdvanced)
{
#ifdef WK_NO_HALT
    (void)token;
    (void)clockAdvanced;
    return FALSE;
#else
    ULONG status, before;
    if (!(token & WK_PLAT_INTERRUPT_FLAG) || !started || stopping ||
        !tickTimeOut || (WkPlatPortRead(0x21, 1) & 1))
        return FALSE;

    /* Check for a loaded, periodic channel 0 (8254 status readback).
     * Advancing VMM time does not by itself establish a wake source. */
    WkPlatPortWrite(0x43, 1, 0xe2);
    status = WkPlatPortRead(0x40, 1);
    if ((status & 0x40) || !(status & 0x30) ||
        ((status & 0x06) != 0x04 && (status & 0x06) != 0x06))
        return FALSE;
    /* An unmasked IRQ0 can still be waiting for EOI (8259A OCW3). */
    WkPlatPortWrite(0x20, 1, 0x0b);
    status = WkPlatPortRead(0x20, 1);
    /* Leave subsequent reads of the master PIC directed to the IRR. */
    WkPlatPortWrite(0x20, 1, 0x0a);
    if (status & 1)
        return FALSE;

    before = WkPlatMilliseconds();
    WkPlatHaltMasked();
    *clockAdvanced = (BOOLEAN)(WkPlatMilliseconds() != before);
    return TRUE;
#endif
}

VOID WkPlatDebugPort(PCSTR text)
{
    if (!text) return;
    while (*text) WkPlatPortWrite(0xe9, 1, (UCHAR)*text++);
}

VOID WkPlatDebugPair(PCSTR portText, PCSTR ringText)
{
    if (ringText && logReady) WkLogWrite(ringText);
    if (portText) WkPlatDebugPort(portText);
}

VOID WkPlatDebug(PCSTR text)
{
    WkPlatDebugPair(text, text);
}

ULONG WkPlatPortRead(USHORT port, ULONG width)
{
    ULONG value = 0;
    if (width == 1) value = WkCcInByte(port);
    else if (width == 2) value = WkCcInWord(port);
    else value = WkCcInDword(port);
    return value;
}

VOID WkPlatPortWrite(USHORT port, ULONG width, ULONG value)
{
    if (width == 1) WkCcOutByte(port, (UCHAR)value);
    else if (width == 2) WkCcOutWord(port, (USHORT)value);
    else WkCcOutDword(port, value);
}

/* ------------------------------------------------------------- memory */

/* The VMM heap without HEAPSWAP is locked. */
/* Record 0184, section 4.2, item 4: the allocations and locks below fail
 * inside a floating-point pair without calling the VMM. */
PVOID WkPlatAllocate(ULONG bytes)
{
    return bytes && !WK_FPU_OPEN() ? WkVmmHeapAllocate(bytes, HEAPZEROINIT) : NULL;
}
VOID WkPlatFree(PVOID address) { if (address) WkVmmHeapFree(address, 0); }

/* _GetSysPageCount is undefined on Windows 95. Count populated RAM
 * during Init_Complete, before the pageable VMM service is needed at run time. */
static ULONG physicalPages;
ULONG WkPlatPhysicalPages(VOID) { return physicalPages; }

static ULONG countPhysicalPages(ULONG first, ULONG count, ULONG limit)
{
    ULONG state = WkVmmGetPhysPageInfo(first, count, 0), lower;
    if (state == 2) return count < limit ? count : limit;  /* PHYSINFO_ALL */
    if (state != 1 || count == 1) return 0;               /* PHYSINFO_SOME */
    count >>= 1;
    lower = countPhysicalPages(first, count, limit);
    if (lower == limit) return lower;
    return lower + countPhysicalPages(first + count, count, limit - lower);
}

PVOID WkPlatAllocatePages(ULONG pages, ULONG lowestPage, ULONG highestPage, ULONG alignPages, PULONG handle)
{
    ULONG physical = 0;
    PVOID linear;
    *handle = 0;
    if (!pages || WK_FPU_OPEN()) return NULL;
    linear = WkVmmPageAllocate(pages, PG_SYS, 0, alignPages ? alignPages - 1 : 0, lowestPage, highestPage,
        &physical, PAGEZEROINIT | PAGEUSEALIGN | PAGECONTIG | PAGEFIXED, handle);
    if (!linear) *handle = 0;
    return linear;
}

PVOID WkPlatAllocateRegion(ULONG pages, PULONG handle)
{
    ULONG physical = 0;
    PVOID linear;

    *handle = 0;
    if (!pages || WK_FPU_OPEN()) return NULL;
    linear = WkVmmPageAllocate(pages, PG_SYS, 0, 0, 0, 0, &physical,
        PAGEFIXED | PAGEZEROINIT, handle);
    if (!linear) *handle = 0;
    return linear;
}

VOID WkPlatFreePages(ULONG handle) { if (handle) WkVmmPageFree(handle, 0); }

/* One page, not contiguous with any other: _PageAllocate (VMM.H, 1362)
 * with PAGEFIXED, PAGEUSEALIGN and PAGEZEROINIT (1395 to 1398), the range
 * as the minimum and maximum page, as WkPlatAllocatePages passes them
 * (design record 0040, section 3.6, question 436). */
PVOID WkPlatAllocatePage(ULONG lowestPage, ULONG highestPage, PULONG handle, PULONG frame)
{
    ULONG physical = 0;
    PVOID linear;
    *handle = 0;
    if (WK_FPU_OPEN()) return NULL;
    linear = WkVmmPageAllocate(1, PG_SYS, 0, 0, lowestPage, highestPage, &physical,
        PAGEZEROINIT | PAGEUSEALIGN | PAGEFIXED, handle);
    if (!linear) { *handle = 0; return NULL; }
    /* The frame as the page table holds it, as for every page handed out. */
    if (!WkPlatPageFrame(linear, frame)) {
        WkVmmPageFree(*handle, 0);
        *handle = 0;
        return NULL;
    }
    return linear;
}

BOOLEAN WkPlatPageFrame(PVOID address, PULONG frame)
{
    ULONG entry = 0;
    if (!WkVmmCopyPageTable((ULONG)address >> 12, 1, &entry, 0) || !(entry & 1)) return FALSE;
    *frame = entry >> 12;
    return TRUE;
}

/* _LinPageLock pages a range in and locks it; its result is nonzero on
 * success. A range that fails to lock is unlocked page by page as far as it
 * was locked, so that nothing stays held. */
static ULONG spanOf(PVOID address, ULONG bytes, PULONG first)
{
    ULONG start = (ULONG)address >> 12;
    *first = start;
    return bytes ? (((ULONG)address + bytes - 1) >> 12) - start + 1 : 0;
}

/* PAGEMARKDIRTY (VMM.H) for pages a device writes into, so that the
 * memory manager keeps what the DMA wrote. */
#define WK_PAGEMARKDIRTY 0x80000000UL

BOOLEAN WkPlatLockPages(PVOID address, ULONG bytes, BOOLEAN dirty)
{
    ULONG first, count = spanOf(address, bytes, &first), i;
    if (WK_FPU_OPEN()) return FALSE;
    for (i = 0; i < count; ++i)
        if (!WkVmmLinPageLock(first + i, 1, dirty ? WK_PAGEMARKDIRTY : 0)) {
            while (i--) WkVmmLinPageUnLock(first + i, 1, 0);
            return FALSE;
        }
    return TRUE;
}

BOOLEAN WkPlatTryUnlockPages(PVOID address, ULONG bytes)
{
    ULONG first, count = spanOf(address, bytes, &first);
    return (BOOLEAN)(!count || WkVmmLinPageUnLock(first, count, 0));
}

VOID WkPlatUnlockPages(PVOID address, ULONG bytes)
{
    (void)WkPlatTryUnlockPages(address, bytes);
}

PVOID WkPlatMapPhysical(ULONG physical, ULONG bytes)
{
    ULONG linear = WkVmmMapPhysToLinear(physical, bytes, 0);
    return linear == 0xffffffffUL ? NULL : (PVOID)linear;
}

/* WkPlatMapFrames, WkPlatUnmapFrames and the WkPlatReg* functions are in
 * vxd_plat31.c, routed by the platform (record 0009, sections 3.2 and 3.4). */

/* ----------------------------------------------------------- contexts */

/* Head and Base: the chain's head and the stack's base this context had in
 * WINWDM's segment when it was left, put back when it is resumed (design
 * record 0007, section 4, step 4). */
typedef struct {
    ULONG Esp;
    PVOID Stack;
    ULONG Bytes;
    ULONG Head;
    ULONG Base;
} WK_CONTEXT;

extern volatile ULONG *WkSehBlock;

/* An entry routine that returns would run off its stack: stop instead. */
static VOID contextGuard(VOID)
{
    WkPlatDebug("WINWDM: a thread's entry returned\r\n");
    for (;;) ;
}

PVOID WkPlatNewContext(ULONG stackBytes, VOID (*entry)(VOID))
{
    WK_CONTEXT *context = WkPlatAllocate(sizeof(*context));
    PULONG top;
    if (context) context->Head = 0xffffffffUL;   /* a thread starts with the end of a chain */
    if (!context || !stackBytes) return context;
    context->Bytes = (stackBytes + 15) & ~15UL;
    context->Stack = WkPlatAllocate(context->Bytes);
    if (!context->Stack) {
        WkPlatFree(context);
        return NULL;
    }
    /* What WkPlatSwitchStacks pops: EFLAGS (interrupts enabled), EDI,
     * ESI, EBX, EBP, then the return into entry, then the guard. */
    top = (PULONG)((PUCHAR)context->Stack + context->Bytes);
    context->Base = (ULONG)top;        /* its frames lie below its stack's top */
    *--top = 0;
    *--top = (ULONG)contextGuard;
    *--top = (ULONG)entry;
    *--top = 0;                        /* EBP */
    *--top = 0;                        /* EBX */
    *--top = 0;                        /* ESI */
    *--top = 0;                        /* EDI */
    *--top = 0x202;                    /* EFLAGS */
    context->Esp = (ULONG)top;
    return context;
}

VOID WkPlatContextLimits(PVOID context, ULONG_PTR *low, ULONG_PTR *high)
{
    WK_CONTEXT *c = context;
    *low = c ? (ULONG_PTR)c->Stack : 0;
    *high = c ? (ULONG_PTR)c->Stack + c->Bytes : 0;
}

VOID WkPlatFreeContext(PVOID context)
{
    WK_CONTEXT *c = context;
    if (!c) return;
    WkPlatFree(c->Stack);
    WkPlatFree(c);
}

/* The chain goes with the stack: what the context left had is kept with it,
 * what the context resumed had is put back. */
VOID WkPlatSwitch(PVOID from, PVOID to)
{
    WK_CONTEXT *f = from, *t = to;
    volatile ULONG *block = WkSehBlock;
    if (block) {
        f->Head = block[0];
        f->Base = block[1];
        block[0] = t->Head;
        block[1] = t->Base;
    }
    WkPlatSwitchStacks(&f->Esp, t->Esp);
}

/* ------------------------------------------------- files and the system */

const char *WkWindowsDirectory(void) { return windowsDirectory; }

/* Get_DDB (10146h) is not in VMM 3.x's table: VMM.INC lists it after its
 * WIN40SERVICES line, and with WIN31COMPAT the table ends at
 * Get_Crit_Status_No_Block (100F1h). A call to it on Windows 3.x would be a
 * dynamic link to a service that VMM lacks, so it is made on VMM 4.0 and later
 * only, and below that no VxD is found by name. */
static ULONG ddbOf(PCSTR padded)
{
    return WkVmmGetVersion() >= 0x0400 ? WkVmmGetDdb(padded) : 0;
}

int WkVxdLoaded(const char *name)
{
    char padded[8];
    ULONG i;
    for (i = 0; i < 8; ++i) padded[i] = ' ';
    for (i = 0; i < 8 && name[i]; ++i) padded[i] = name[i] >= 'a' && name[i] <= 'z' ? (char)(name[i] - 32) : name[i];
    return ddbOf(padded) != 0;
}

/* Get_Config_Directory is an initialisation service: kept while it can be
 * called. */
static VOID keepWindowsDirectory(VOID)
{
    PCSTR path = WkVmmConfigDirectory();
    ULONG i = 0;
    if (path)
        for (; path[i] && i < sizeof(windowsDirectory) - 2; ++i) windowsDirectory[i] = path[i];
    if (i && windowsDirectory[i - 1] != '\\') windowsDirectory[i++] = '\\';
    windowsDirectory[i] = 0;
}

/* ------------------------------------------- the gateway (record 0029) */

#define BLOCK_SVC_INTS    0x01UL       /* VMM.H */
#define BLOCK_THREAD_IDLE 0x10UL

/* A caller's range is touched only inside the Win32 arenas, from 400000h to
 * the system arena at C0000000h, with every page locked present and its
 * entry saying present and user (and writable, for a range written): the
 * lock alone says nothing of what the caller may touch (section 3.4). */
#define WK_ARENA_LOW  0x00400000UL
#define WK_ARENA_HIGH 0xC0000000UL
#define WK_PTE_PRESENT 0x001UL         /* VMM.H P_PRES, P_WRITE, P_USER */
#define WK_PTE_WRITE   0x002UL
#define WK_PTE_USER    0x004UL

BOOLEAN WkPlatCallerLock(ULONG_PTR address, ULONG bytes, BOOLEAN write)
{
    ULONG first, count, i, entry, need = WK_PTE_PRESENT | WK_PTE_USER | (write ? WK_PTE_WRITE : 0);
    if (WK_FPU_OPEN()) return FALSE;
    if (!bytes) return TRUE;
    if (address < WK_ARENA_LOW || bytes > WK_ARENA_HIGH || address > WK_ARENA_HIGH - bytes) return FALSE;
    if (!WkPlatLockPages((PVOID)address, bytes, write)) return FALSE;
    count = spanOf((PVOID)address, bytes, &first);
    for (i = 0; i < count; ++i) {
        entry = 0;
        if (!WkVmmCopyPageTable(first + i, 1, &entry, 0) || (entry & need) != need) {
            WkPlatUnlockPages((PVOID)address, bytes);
            return FALSE;
        }
    }
    return TRUE;
}

ULONG WK_CDECL WkVmmPageCheckLinRange(ULONG page, ULONG count, ULONG flags);

BOOLEAN WkPlatAudioCallerLock(ULONG_PTR address, ULONG bytes, BOOLEAN write)
{
    ULONG first, count;
    if (WK_FPU_OPEN() || !bytes || address < WK_ARENA_LOW || bytes > WK_ARENA_HIGH ||
        address > WK_ARENA_HIGH - bytes) return FALSE;
    count = spanOf((PVOID)address, bytes, &first);
    return WkVmmPageCheckLinRange(first, count, 0) == count && WkPlatCallerLock(address, bytes, write);
}

VOID WkPlatCallerUnlock(ULONG_PTR address, ULONG bytes)
{
    if (bytes) WkPlatUnlockPages((PVOID)address, bytes);
}

/* _LinPageLock with PAGEMAPGLOBAL answers the linear address of a global
 * alias of the pages, valid in every memory context, 0 on failure; the
 * pages are then checked as WkPlatCallerLock checks them. The unlock names
 * the alias's page with PAGEMAPGLOBAL, as the Windows 98 DDK's asyncw32 sample
 * unlocks a global lock (record 0029, section 3.12). */
#define WK_PAGEMAPGLOBAL 0x40000000UL

ULONG_PTR WkPlatCallerLockGlobal(ULONG_PTR address, ULONG bytes, BOOLEAN write)
{
    ULONG first, count, i, entry, alias, need = WK_PTE_PRESENT | WK_PTE_USER | (write ? WK_PTE_WRITE : 0);
    if (WK_FPU_OPEN() || !bytes || address < WK_ARENA_LOW || bytes > WK_ARENA_HIGH || address > WK_ARENA_HIGH - bytes) return 0;
    count = spanOf((PVOID)address, bytes, &first);
    alias = WkVmmLinPageLock(first, count, WK_PAGEMAPGLOBAL | (write ? WK_PAGEMARKDIRTY : 0));
    if (!alias) return 0;
    for (i = 0; i < count; ++i) {
        entry = 0;
        if (!WkVmmCopyPageTable(first + i, 1, &entry, 0) || (entry & need) != need) {
            WkVmmLinPageUnLock(alias >> 12, count, WK_PAGEMAPGLOBAL);
            return 0;
        }
    }
    return alias + (address & 0xfffUL);
}

VOID WkPlatCallerUnlockGlobal(ULONG_PTR alias, ULONG bytes)
{
    ULONG first, count;
    if (!alias || !bytes) return;
    count = spanOf((PVOID)alias, bytes, &first);
    WkVmmLinPageUnLock(first, count, WK_PAGEMAPGLOBAL);
}

/* A semaphore made with no token: a token left before the wait is not
 * lost. The wait services interrupts and lets the scheduler run others,
 * the file worker's flags (record 0029, section 3.1). */
ULONG WkPlatSemaphoreCreate(VOID) { return WkVmmCreateSemaphore(0); }
VOID WkPlatSemaphoreDestroy(ULONG semaphore) { if (semaphore) WkVmmDestroySemaphore(semaphore); }
VOID WkPlatSemaphoreWait(ULONG semaphore) { WkVmmWaitSemaphore(semaphore, BLOCK_SVC_INTS | BLOCK_THREAD_IDLE); }
VOID WkPlatSemaphoreSignal(ULONG semaphore) { WkVmmSignalSemaphoreNoSwitch(semaphore); }

/* Windows 95 tells no VxD of a process's end while one of its threads
 * blocks in ring 0: no control message comes, VWIN32 sends
 * DIOC_CLOSEHANDLE only once that thread has returned, and the thread's
 * TCB and _GetThreadTerminationStatus do not change (record 0029, section
 * 3.7, the readings that showed it). KERNEL32's process object does, which
 * the gateway's WkGateProcessObjectEnding reads. Its layout is undocumented
 * and was read on VMM 4.00 only (Windows 95 retail and OSR2), so no other
 * VMM is asked: Windows 98, 98 SE and Me keep the 30-second cancel. */
static BOOLEAN pagePresent(ULONG page)
{
    ULONG entry = 0;
    return WkVmmCopyPageTable(page, 1, &entry, 0) && (entry & WK_PTE_PRESENT);
}
static ULONG readShared(ULONG address) { return *(const volatile ULONG *)(ULONG_PTR)address; }

/* The descriptor validators' page check (wdmrtl.c) where WINWDM's own frame
 * cannot take a fault: a page present (_CopyPageTable's P_PRES, as
 * MmIsAddressValid reads it) or committed (_PageCheckLinRange, Windows 98
 * DDK VMM.H), which the VMM pages in when it is read, as NT's validator
 * would page it in. Both take the linear page number. */
static int descriptorPageReadable(unsigned long page)
{
    return pagePresent(page) || WkVmmPageCheckLinRange(page, 1, 0) == 1;
}
BOOLEAN WkPlatProcessEnding(ULONG process)
{
    if (WkPlatKind() != WK_PLATFORM_95 || !WkPlat31IsWindows95()) return FALSE;
    return WkGateProcessObjectEnding(process, pagePresent, readShared);
}

VOID WK_CDECL WkVxdDestroyThread(ULONG_PTR thread)
{
    WkSchedReapProcesses(WkPlatProcessEnding);
    WkSchedDestroyThread(thread);
}

/* ------------------------------------------ the file worker (0008, 3.2) */

#define DDB_SERVICE_TABLE_SIZE 0x34    /* VxD_Desc_Block's DDB_Service_Table_Size */

BOOLEAN WkVxdHasService(PCSTR paddedName, ULONG index)
{
    PUCHAR ddb = (PUCHAR)(ULONG_PTR)ddbOf(paddedName);
    return ddb && *(PULONG)(ddb + DDB_SERVICE_TABLE_SIZE) > index;
}
#define VWIN32_CREATE_RING0_THREAD 0x13 /* _VWIN32_CreateRing0Thread's index (VWIN32.H) */

static VOID (*fileServe)(VOID);

PCSTR WkPlatWindowsDirectory(VOID) { return windowsDirectory; }

/* The worker's thread: it serves once as it starts, so that stage 2 knows it
 * runs (record 0021, section 3.3), then each time the semaphore wakes it. */
VOID WK_CDECL WkPlatFileWorkerLoop(VOID)
{
    /* The bias is in the registry: these too are calls that a blocked caller
     * must see (record 0021, section 3.5). */
    if (WkPlat31IsWindows95()) WkFileOwnNative(WkVxd95RefreshTimeBias);
    for (;;) {
        if (WkPlat31IsWindows95()) WkFileOwnNative(refreshBiasIfDue);
        fileServe();
        WkVmmWaitSemaphore(fileSemaphore, BLOCK_SVC_INTS | BLOCK_THREAD_IDLE);
    }
}

/* VWIN32's service only where its DDB counts it: that Windows 95's VWIN32
 * serves it is not read (record 0008, section 2). Asked at Init_Complete;
 * nothing of VWIN32's is called there (record 0021, section 3.1). */
BOOLEAN WkPlatFileWorkerOffered(VOID)
{
    if (!WkVxdHasService("VWIN32  ", VWIN32_CREATE_RING0_THREAD)) {
        WkPlatDebug("WINWDM: VWIN32 has no _VWIN32_CreateRing0Thread\r\n");
        return FALSE;
    }
    return TRUE;
}

/* At Kernel32_Initialized, once the Win32 kernel the service makes a thread
 * of is up: a synchronous create, so that EAX 0 is the refusal and no
 * failure procedure is called later (record 0021, section 3.2). */
BOOLEAN WkPlatFileWorkerStart(VOID (*serve)(VOID))
{
    ULONG semaphore = WkVmmCreateSemaphore(0);
    if (!semaphore) return FALSE;
    fileServe = serve;
    fileSemaphore = semaphore;
    if (!WkVwin32CreateRing0Thread(4096, WkPlatFileWorkerThunk, 0, NULL)) {
        WkPlatDebug("WINWDM: _VWIN32_CreateRing0Thread refused\r\n");
        fileSemaphore = 0;
        WkVmmDestroySemaphore(semaphore);
        return FALSE;
    }
    WkPlatDebug("WINWDM: the file worker made\r\n");
    return TRUE;
}

VOID WkPlatFileWorkerWake(VOID)
{
    if (fileSemaphore) WkVmmSignalSemaphoreNoSwitch(fileSemaphore);
}

/* ----------------------- the hang log's thread (record 0198, section 4.2) */

/* Not the file worker, which serves hosted drivers and may be what hangs. */
static volatile ULONG hangSemaphore;
static VOID (*hangServe)(VOID);

VOID WK_CDECL WkPlatHangThreadLoop(VOID)
{
    for (;;) {
        hangServe();
        WkVmmWaitSemaphore(hangSemaphore, BLOCK_SVC_INTS | BLOCK_THREAD_IDLE);
    }
}

BOOLEAN WkPlatHangThreadStart(VOID (*serve)(VOID))
{
    ULONG semaphore;
    if (!WkVxdHasService("VWIN32  ", VWIN32_CREATE_RING0_THREAD)) return FALSE;
    semaphore = WkVmmCreateSemaphore(0);
    if (!semaphore) return FALSE;
    hangServe = serve;
    hangSemaphore = semaphore;
    if (WkVwin32CreateRing0Thread(4096, WkPlatHangThreadThunk, 0, NULL)) return TRUE;
    hangSemaphore = 0;
    WkVmmDestroySemaphore(semaphore);
    return FALSE;
}

VOID WkPlatHangThreadWake(VOID)
{
    if (hangSemaphore) WkVmmSignalSemaphoreNoSwitch(hangSemaphore);
}

/* ------------------------------ the segment of the chain (record 0007) */

ULONG WK_CDECL WkVmmAllocateGdtSelector(ULONG high, ULONG low, ULONG flags);
ULONG WK_CDECL WkVmmFreeGdtSelector(ULONG selector, ULONG flags);
ULONG WK_CDECL WkSehDescribe(ULONG selector, PULONG limit, PULONG access, PULONG head);

/* The selector WINWDM puts in FS while its and hosted code runs, and the
 * locked page it maps: the chain's head, the stack's base and its lower
 * limit, NT's TIB's first three doublewords (design record 0007, section 4,
 * step 2). Zero where no segment is made: on VMM 3.x, or when a service
 * refuses; the steps that use it are idle then. Read by vxd_plat.asm. */
ULONG WkSehSelector = 0;
volatile ULONG *WkSehBlock = 0;     /* declared above too, for WkPlatSwitch */
static ULONG sehPage;
/* WINWDM's own code range installed (step 7); vxd_sehx.c's. */
extern BOOLEAN WkSehOwnCovered;
VOID WkSehHookFaults(VOID);
VOID WkSehUnhookFaults(VOID);
BOOLEAN WkSehCover(ULONG start, ULONG bytes, ULONG handle, const char *name);
extern UCHAR WkCodeStart[], WkCodeEnd[];


static VOID sehStart(VOID)
{
    ULONG handle = 0, physical = 0, selector, limit = 0, access = 0, head = 0;
    char line[128];
    volatile ULONG *block = WkVmmPageAllocate(1, PG_SYS, 0, 0, 0, 0, &physical, PAGEFIXED | PAGEZEROINIT, &handle);
    if (!block) {
        WkPlatDebug("WINWDM: structured exceptions: no page for the segment\r\n");
        return;
    }
    block[0] = 0xffffffffUL;           /* the chain's end */
    block[1] = 0;                      /* the stack's base: set at each entry (step 3) */
    block[2] = 0;                      /* its lower limit: none readable */
    selector = WkVmmAllocateGdtSelector(WkSehDescriptorHigh((ULONG)block), WkSehDescriptorLow((ULONG)block), 0) & 0xffffUL;
    if (!selector) {
        WkPlatDebug("WINWDM: structured exceptions: _Allocate_GDT_Selector refused\r\n");
        WkVmmPageFree(handle, 0);
        return;
    }
    sehPage = handle;
    WkSehBlock = block;
    WkSehSelector = selector;
    if (WkSehDescribe(selector, &limit, &access, &head)) {
        format(line, sizeof(line), "WINWDM: structured exceptions: limit %lx, access %lx, chain %s\r\n",
            limit, (access >> 8) & 0xffffUL, head == ~0UL ? "empty" : "nonempty");
        WkPlatDebugPair(NULL, line);
        format(line, sizeof(line), "WINWDM: structured exceptions: selector %lx, base %lx, limit %lx, access %lx, head %lx\r\n",
            selector, (ULONG)block, limit, (access >> 8) & 0xffffUL, head);
        WkPlatDebugPort(line);
    } else {
        format(line, sizeof(line), "WINWDM: structured exceptions: selector %lx not readable\r\n", selector);
        WkPlatDebugPair(line, "WINWDM: structured exceptions: selector not readable\r\n");
    }
    /* WINWDM's own code, whose faults (a hosted routine's __try round a
     * call of WINWDM's) the VMM is to give the chain (step 7). */
    if (!WkSehOwnCovered)
        WkSehOwnCovered = WkSehCover((ULONG)WkCodeStart, (ULONG)WkCodeEnd - (ULONG)WkCodeStart, 0, "WINWDM");
    WkSehHookFaults();
    format(line, sizeof(line), "WINWDM: structured exceptions: WINWDM's code %lu bytes %s\r\n",
        (ULONG)WkCodeEnd - (ULONG)WkCodeStart, WkSehOwnCovered ? "covered" : "not covered: Install_Exception_Handler refused");
    WkPlatDebugPair(NULL, line);
    format(line, sizeof(line), "WINWDM: structured exceptions: WINWDM's code %lx-%lx %s\r\n", (ULONG)WkCodeStart,
        (ULONG)WkCodeEnd, WkSehOwnCovered ? "covered" : "not covered: Install_Exception_Handler refused");
    WkPlatDebugPort(line);
}

VOID WK_CDECL WkSehFlatFs(VOID);

/* At System_Exit, inside the control procedure's entry, which has WINWDM's
 * selector in FS: the selector and the block are taken out of use first and
 * FS made the flat selector, so that no switch puts the freed selector back
 * or writes into the freed page; the entry then gives back the caller's. */
static VOID sehStop(VOID)
{
    ULONG selector = WkSehSelector, page = sehPage, token = WkPlatDisable();
    WkSehUnhookFaults();
    WkSehSelector = 0;
    WkSehBlock = NULL;
    sehPage = 0;
    if (selector) WkSehFlatFs();
    WkPlatRestore(token);
    if (selector) WkVmmFreeGdtSelector(selector, 0);
    if (page) WkVmmPageFree(page, 0);
    if (selector) WkPlatDebug("WINWDM: structured exceptions: the segment freed\r\n");
}

/* --------------------------------------------- stage 2's entry points */

void WK_CDECL WkPlatLogInit(void)
{
    static const WK_LOG_ENV env = { WkPlatMilliseconds, WkPlatDisable, WkPlatRestore };

    if (logReady) return;
    WkLogInit(&env);
#ifdef WK_CM_TRACE
    WkLogSetTrace(WK_TRACE_ALL);
#endif
    logReady = TRUE;
}

/* Record 0198, section 4: the log that survives a hang is written only with
 * interrupts on, the VMM not reentered and IRQL PASSIVE_LEVEL, and never by
 * the thread that runs a pass, which may hold VFAT's lock under an event. A
 * pass left open by another thread, blocked in a service, does not count: the
 * log's own thread writes meanwhile. */
static int hangMayWrite(void)
{
    ULONG token = WkPlatDisable();
    WkPlatRestore(token);
    return (token & WK_PLAT_INTERRUPT_FLAG) && WkIrql == PASSIVE_LEVEL && !WK_FPU_OPEN() &&
        !WkSchedPassHere() && !WkVmmReenterCount();
}

static const char *hangDirectory(void) { return WkPlatWindowsDirectory(); }
static int hangFileSystem(void) { return WkVxdLoaded("IFSMGR"); }
static void hangLine(const char *text) { WkPlatDebug(text); }

/* HangLog and, only when it is 1, HangLogId (record 0198, section 5). */
static VOID readHangLog(WK_HKEY key)
{
    static const WK_HANG_ENV env = { WkPlatDisable, WkPlatRestore, hangMayWrite, hangDirectory,
                                     hangFileSystem, hangLine, WkPlatFileCall,
                                     WkHangVxdWake, WkHangVxdSettled, WkHangVxdFlush };
    ULONG value = 0, type = 0, bytes = sizeof(value);
    char id[20];

    if (WkPlatRegQueryValue(key, "HangLog", &type, &value, &bytes) != WK_ERROR_SUCCESS ||
        !WkHangParse(value, type, bytes)) return;
    bytes = sizeof(id) - 1;
    if (WkPlatRegQueryValue(key, "HangLogId", &type, id, &bytes) != WK_ERROR_SUCCESS ||
        type != 1 /* REG_SZ */ || bytes >= sizeof(id)) bytes = 0;
    id[bytes] = 0;
    WkHangStart(&env, id);
}

static VOID readLogTrace(VOID)
{
    static const char path[] =
        "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit\\Diagnostics";
    static BOOLEAN read;
    WK_HKEY key;
    ULONG value = 0, type = 0, bytes = sizeof(value), mask = 0;
    LONG error, autoError;
    int autoSave = 0;

    if (read) return;
    read = TRUE;
    /* Device_Init runs in VMM context. Report this probe through the
     * logging setting's own messages, without the legacy open diagnostic. */
    error = WkVmmRegOpenKey(WK_HKEY_LOCAL_MACHINE, path, &key);
    if (error == WK_ERROR_SUCCESS) {
        error = WkPlatRegQueryValue(key, "Trace", &type, &value, &bytes);
        {
            /* Record 0093, section 4: the automatic save is off unless this is 1. */
            ULONG autoValue = 0, autoType = 0, autoBytes = sizeof(autoValue);
            autoError = WkPlatRegQueryValue(key, "AutoSave", &autoType, &autoValue, &autoBytes);
            if (autoError == WK_ERROR_MORE_DATA ||
                (autoError == WK_ERROR_SUCCESS &&
                 !WkLogParseAutoSave(autoValue, autoType, autoBytes, &autoSave)))
                WkPlatDebug("WINWDM: Diagnostics\\AutoSave is not a DWORD of 0 or 1, ignored\r\n");
            WkLogSetAutoSave(autoSave);
        }
        readHangLog(key);
        WkPlatRegCloseKey(key);
        if (error == WK_ERROR_FILE_NOT_FOUND)
            WkPlatDebug("WINWDM: Diagnostics\\Trace is missing\r\n");
        else if (error == WK_ERROR_MORE_DATA ||
            (error == WK_ERROR_SUCCESS && !WkLogParseTrace(value, type, bytes, &mask))) {
            WkPlatDebug("WINWDM: Diagnostics\\Trace is not a DWORD of the defined bits, ignored\r\n");
            error = WK_ERROR_SUCCESS;
        }
    }
    if (error != WK_ERROR_SUCCESS && error != WK_ERROR_FILE_NOT_FOUND &&
        error != WK_ERROR_PATH_NOT_FOUND)
        WkPlatDebug("WINWDM: the registry was not readable for Diagnostics\\Trace\r\n");
#ifdef WK_CM_TRACE
    mask |= WK_TRACE_ALL;
#endif
    WkLogSetTrace(mask);
}

static int stage2Init(BOOLEAN deviceInit)
{
    WkPlatLogInit();
    if (started && !deviceInit) return 1;
    /* The platform first: nothing outside VMM 3.0's table is called
     * before it is chosen (record 0009, section 3.1). */
    if (WkPlat31Start() == WK_PLATFORM_NONE) return 0;
    if (deviceInit && WkPlatKind() == WK_PLATFORM_95) readLogTrace();
    if (started) return 1;
    WkIoSetReportedLevel(WkPlat31WdmLevel(), WkPlat31WdmImplemented(WkPlat31WdmOptedIn()));
    keepWindowsDirectory();
    WkVxdKmdfStart();
    readBootTime();
    /* _PageCheckLinRange is not in VMM 3.0's table: Windows 3.x keeps the
     * direct read. */
    if (WkPlatKind() != WK_PLATFORM_3X) WkRtlSetDescriptorPageCheck(descriptorPageReadable);
    started = TRUE;
    /* Windows 95 only: on VMM 3.x the steps of record 0007 stay idle. */
    if (WkPlatKind() != WK_PLATFORM_3X) sehStart();
    if (!WkSchedInitialize()) {
        /* No dispatch stack: leave stage 2 down, undoing what this attempt
         * set up, so a later entry can retry from the start. */
        started = FALSE;
        if (WkPlatKind() != WK_PLATFORM_3X) sehStop();
        return 0;
    }
    if (WkPlatKind() != WK_PLATFORM_3X) WkVxdInitDebugFilters();
    /* Record 0184: before any hosted driver is started, with no pair open. */
    WkFpuStart();
    WkVxdTimerStart();
    if (WkPlat31VmmVersion() == 0x0400) {
        WkDmaReserveStart();
        WkSetCrashDmaEntry(WkDmaBeginCrash);
        WkPnpSetDmaRetire(WkDmaRetireDevice);
    }
    if (WkPlat31IsWindows95()) {
        WkVxd95UuidInitialize();
        WkVxd95BadPointerReserve();
    }
    WkObjectCallbacks();
    tickTimeOut = WkVmmSetTimeOut(10, 1);
    WkPnpInitialize();
    WkPlatDebug("WINWDM: stage 2 started\r\n");
    return 1;
}

int WK_CDECL WkStage2DeviceInit(void) { return stage2Init(TRUE); }
int WK_CDECL WkStage2Init(void) { return stage2Init(FALSE); }

/* W32_DEVICEIOCONTROL, DIOC_OPEN and DIOC_CLOSEHANDLE included, offered
 * to the gateway first; without stage 2 everything is the kit's. Called
 * from vxd.asm. */
ULONG_PTR WK_CDECL WkVmmCurrentThread(VOID);
ULONG_PTR WkPlatCurrentThread(VOID)
{
    /* VMM 3.x has no threads of its own. */
    return WkPlatKind() == WK_PLATFORM_3X ? 1 : WkVmmCurrentThread();
}

static ULONG gatewayControl(PVOID p) { return WkGateControl((WK_DIOC *)p); }

ULONG WK_CDECL WkStage2Control(WK_DIOC *p)
{
    ULONG_PTR process = WkPlat31VmmVersion() >= 0x0400 ? p->Process : 0;
    ULONG result = started ? WkSchedEntryProcess(gatewayControl, p, process) : WK_GATE_PASS;
    return result == (ULONG)STATUS_INSUFFICIENT_RESOURCES ? 8 : result; /* ERROR_NOT_ENOUGH_MEMORY */
}

WK_CONFIGRET WK_CDECL WkStage2NewDevnode(WK_DEVNODE devnode, unsigned long loadType)
{
    WK_CONFIGRET result;
    /* No platform, no stage 2: the devnode is left to the system. */
    if (!WkStage2Init()) return WK_CR_DEFAULT;
    WkHangPoint("WINWDM: hang log point: new devnode\r\n");
    result = WkPnpNewDevnode(devnode, loadType);
    WkHangPoint("WINWDM: hang log point: new devnode done\r\n");
    return result;
}

void WK_CDECL WkStage2InitComplete(void)
{
    BOOLEAN ring = (WkLogTrace & WK_TRACE_SETUP) != 0;
    WkHangVxdReady();
    WkHangPoint("WINWDM: hang log point: Init_Complete\r\n");
    if (WK_VMM_PORT_TRACE || ring) {
        char line[80];
        format(line, sizeof(line), "WINWDM: Init_Complete, VMM clock %08lx\r\n", WkPlatMilliseconds());
        WkPlatDebugPair(WK_VMM_PORT_TRACE ? line : NULL, ring ? line : NULL);
    }
    if (!WkStage2Init()) return;
    if (WkPlat31IsWindows95()) {
        physicalPages = countPhysicalPages(0, 0x100000UL, 0x2000UL);
        WkVxd95InitExecutive();
        WkVxd95AnsiInit();
        WkVxd95VersionInit();
        lastBiasRefresh = WkPlatMilliseconds();
    }
    WkFileStart();                     /* before the images are read (record 0008, 3.9) */
    /* VMM 3.x: the tree walked and every image read now (record 0009, 3.5). */
    if (WkPlatKind() == WK_PLATFORM_3X) WkTree31Start(WkPlat31ReadFile);
    WkPnpInitComplete();
}

/* Kernel32_Initialized: the Win32 kernel is up, so the file worker, a Win32
 * thread at ring 0, can be made (record 0021, section 3.2). */
void WK_CDECL WkStage2Kernel32Initialized(void)
{
    BOOLEAN ring = (WkLogTrace & WK_TRACE_SETUP) != 0;
    WkHangPoint("WINWDM: hang log point: Kernel32_Initialized\r\n");
    if (WK_VMM_PORT_TRACE || ring) {
        char line[80];
        format(line, sizeof(line), "WINWDM: Kernel32_Initialized, VMM clock %08lx\r\n", WkPlatMilliseconds());
        WkPlatDebugPair(WK_VMM_PORT_TRACE ? line : NULL, ring ? line : NULL);
    }
    if (!started) return;
    WkHangVxdKernel32();
    WkFileKernel32();
}

/* Kernel32_Shutdown: the worker, a Win32 thread, may not run again. */
void WK_CDECL WkStage2Kernel32Shutdown(void)
{
    WkHangVxdKernel32Shutdown();       /* first: the point below is this thread's own write */
    WkHangPoint("WINWDM: hang log point: Kernel32_Shutdown\r\n");
    if (started) WkFileKernel32Shutdown();
}

/* Sys_VM_Terminate: only a point of the log that survives a hang (record
 * 0198, section 4.1). */
void WK_CDECL WkStage2SysVmTerminate(void)
{
    WkHangPoint("WINWDM: hang log point: Sys_VM_Terminate\r\n");
}

BOOLEAN WkAudioAvailable(VOID)
{
    return started && WkPlatKind() == WK_PLATFORM_95;
}

VOID WK_CDECL WkFileQueueLogSave(VOID);

/* Device_Reboot_Notify: the automatic save's one line, then a point of its
 * own, which that line's once per run does not hold back. */
void WK_CDECL WkStage2Reboot(void)
{
    WkFileQueueLogSave();
    WkHangPoint("WINWDM: hang log point: Device_Reboot_Notify\r\n");
}

void WK_CDECL WkStage2Exit(void)
{
    ULONG token;
    PVOID detachedDma;
    WkHangPoint("WINWDM: hang log point: System_Exit\r\n");
    if (!started) {
        WkHangStop();
        WkFileQueueLogSave();
        return;
    }
    WkAudioShutdown();
    WkPnpShutdown();
    /* The last text the file gets: what is logged from here on, with
     * interrupts masked, is in the ring only (record 0198, section 4.1). */
    WkHangPoint("WINWDM: hang log point: System_Exit, devices shut down\r\n");
    WkHangStop();
    /* Record 0038, section 3.3: masked, the gate closed, then the
     * containment, with no pass between. */
    token = WkPlatDisable();
    WkIrqStop();
    {
        BOOLEAN ring = (WkLogTrace & WK_TRACE_SETUP) != 0;
        if (WK_VMM_PORT_TRACE || ring) {
            CHAR line[80];
            format(line, sizeof(line), "WINWDM: interrupt gate closed, clock %lu\r\n", WkPlatMilliseconds());
            WkPlatDebugPair(WK_VMM_PORT_TRACE ? line : NULL, ring ? line : NULL);
        }
    }
    WkPnpContain();
    detachedDma = WkDmaDetachDevice(NULL, TRUE);
    WkPnpSetDmaRetire(NULL);
    WkSetCrashDmaEntry(NULL);
    WkDmaReserveStop();
    WkPlatDebugPair(WK_VMM_PORT_TRACE ? "WINWDM: containment finished\r\n" : NULL,
        (WkLogTrace & WK_TRACE_SETUP) ? "WINWDM: containment finished\r\n" : NULL);
    stopping = TRUE;
    WkFpuExit();
    if (tickTimeOut) WkVmmCancelTimeOut(tickTimeOut);
    if (passTimeOut) WkVmmCancelTimeOut(passTimeOut);
    if (passEvent) WkVmmCancelEvent(passEvent);
    tickTimeOut = passTimeOut = passEvent = 0;
    WkFileExit();
    started = FALSE;
    if (WkPlatKind() == WK_PLATFORM_3X) WkTree31Reset();
    /* One line on the automatic save (none on Windows 95), before platform teardown. */
    WkFileQueueLogSave();
    sehStop();
    WkPlat31Exit();
    WkPlatRestore(token);
    /* Record 0184, section 5.3: the timer hold, with the entry's flags. */
    WkVxdTimerExit(token);
    WkDmaReleaseDetached(detachedDma);
}

/* Windows 95 DDK CONFIGMG.H, DMA_ARB and Query_Arbitrator_Free_Data.
 * Virtualize_Channel alone does not reject a channel already assigned by
 * CONFIGMG to another devnode. */
WK_CONFIGRET WK_CDECL WkCmQueryFreeDma(PVOID data, ULONG length, WK_DEVNODE root, ULONG type, ULONG flags);
ULONG WK_CDECL WkVdmadVersion(VOID);
ULONG WK_CDECL WkVdmadClaim(ULONG channel);
VOID WK_CDECL WkVdmadRelease(ULONG handle);
VOID WK_CDECL WkVdmadProgram(ULONG handle, PVOID linear, ULONG physical, ULONG bytes, ULONG mode);
ULONG WK_CDECL WkVdmadCount(ULONG handle, ULONG mask);

static BOOLEAN freeDmaChannel(WK_DEVNODE root, ULONG channel)
{
    USHORT freeChannels = 0;
    return WkCmQueryFreeDma(&freeChannels, sizeof(freeChannels), root, 3 /* ResType_DMA */, 0) ==
        WK_CR_SUCCESS && (freeChannels & (1U << channel)) != 0;
}

VOID WkPlatDmaRelease(ULONG handle)
{
    WkVdmadRelease(handle);
}

ULONG WkPlatDmaMaskAndCount(ULONG handle) { return WkVdmadCount(handle, 1); }

/* A rejected claim never reaches WkSlaveDmaDetach. */
VOID WkPlatDmaDiscardClaim(ULONG handle)
{
    ULONG token = WkPlatDisable();
    WkPlatDmaMaskAndCount(handle);
    WkPlatRestore(token);
    WkPlatDmaRelease(handle);
}

ULONG WkPlatDmaClaim(PDEVICE_OBJECT pdo, ULONG channel)
{
    WK_DEVNODE root = 0;
    ULONG token, handle;
    BOOLEAN allowed;
    if (channel > 7 || stopping || WkPlat31VmmVersion() != 0x0400 ||
        !WkVxdLoaded("VDMAD") || WkVdmadVersion() < 0x0400)
        return 0;
    if (!pdo && (WkCmLocateDevNode(&root, NULL, 0) != WK_CR_SUCCESS || !root ||
                 !freeDmaChannel(root, channel)))
        return 0;
    token = WkPlatDisable();
    allowed = !stopping && (!pdo || WkPnpOwnsDmaChannel(pdo, channel));
    WkPlatRestore(token);
    if (!allowed) return 0;

    handle = WkVdmadClaim(channel);
    if (!handle) return 0;
    WkVdmadCount(handle, 1);
    /* CONFIGMG and VDMAD may have yielded. Check ownership again before
     * handing the driver a channel. CONFIGMG's free mask is independent
     * of the VDMAD handle, and its query must also run unmasked. */
    allowed = pdo || freeDmaChannel(root, channel);
    token = WkPlatDisable();
    allowed = allowed && !stopping && (!pdo || WkPnpOwnsDmaChannel(pdo, channel));
    WkPlatRestore(token);
    if (allowed) return handle;
    WkPlatDmaDiscardClaim(handle);
    return 0;
}

VOID WkPlatDmaProgram(ULONG handle, PVOID linear, ULONG physical, ULONG bytes, ULONG mode)
{
    WkVdmadProgram(handle, linear, physical, bytes, mode);
}

ULONG WkPlatDmaCount(ULONG handle) { return WkVdmadCount(handle, 0); }
