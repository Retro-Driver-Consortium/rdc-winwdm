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
ULONG WK_CDECL WkVmmPageFree(ULONG handle, ULONG flags);
ULONG WK_CDECL WkVmmCopyPageTable(ULONG page, ULONG count, PULONG buffer, ULONG flags);
ULONG WK_CDECL WkVmmMapPhysToLinear(ULONG physical, ULONG bytes, ULONG flags);
ULONG WK_CDECL WkVmmLinPageLock(ULONG page, ULONG count, ULONG flags);
ULONG WK_CDECL WkVmmLinPageUnLock(ULONG page, ULONG count, ULONG flags);
ULONG WK_CDECL WkVmmSystemTime(VOID);
ULONG WK_CDECL WkVmmScheduleEvent(VOID);
VOID WK_CDECL WkVmmCancelEvent(ULONG handle);
ULONG WK_CDECL WkVmmSetTimeOut(ULONG milliseconds, ULONG which);
VOID WK_CDECL WkVmmCancelTimeOut(ULONG handle);
PCSTR WK_CDECL WkVmmConfigDirectory(VOID);
ULONG WK_CDECL WkVmmGetDdb(PCSTR name);
ULONG WK_CDECL WkVmmGetVersion(VOID);
ULONG WK_CDECL WkVmmCreateSemaphore(ULONG tokens);
VOID WK_CDECL WkVmmDestroySemaphore(ULONG handle);
VOID WK_CDECL WkVmmWaitSemaphore(ULONG handle, ULONG flags);
VOID WK_CDECL WkVmmSignalSemaphoreNoSwitch(ULONG handle);
ULONG WK_CDECL WkVwin32CreateRing0Thread(ULONG stack, VOID (WK_CDECL *start)(VOID), ULONG argument,
    VOID (WK_CDECL *failed)(VOID));
VOID WK_CDECL WkPlatFileWorkerThunk(VOID);
VOID WK_CDECL WkPlatFileWorkerLoop(VOID);
VOID WK_CDECL WkPlatHaltMasked(VOID);
VOID WK_CDECL WkPlatSwitchStacks(PULONG fromEsp, ULONG toEsp);

static volatile ULONG passEvent, passTimeOut, tickTimeOut;
static BOOLEAN started, stopping;
#ifdef WK_CM_TRACE
static volatile ULONG tickDelivered;
#endif
static ULONGLONG bootTime;
static char windowsDirectory[128];

/* ------------------------------------------------------------ time */

ULONG WkPlatMilliseconds(VOID) { return WkVmmSystemTime(); }
ULONGLONG WkPlatBootSystemTime(VOID) { return bootTime; }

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
            WkPlatDebug(line);
        }
    }
}
#else
#define tellFs() ((void)0)
#endif

VOID WK_CDECL WkPlatOnEvent(VOID)
{
    passEvent = 0;
    tellFs();
    WkSchedPass();
    WkPnpSubmitNative();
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
    passTimeOut = 0;
    WkPlatRequestPass();
}

/* The 10 ms tick, re-armed from its own callback while stage 2 runs. */
VOID WK_CDECL WkPlatOnTick(VOID)
{
    tickTimeOut = stopping ? 0 : WkVmmSetTimeOut(10, 1);
#ifdef WK_CM_TRACE
    ++tickDelivered;
#endif
    WkSchedTick();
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

#ifdef WK_CM_TRACE
ULONG WkPlatTickCount(BOOLEAN *armed)
{
    ULONG token = WkPlatDisable();
    ULONG delivered = tickDelivered;
    *armed = (BOOLEAN)(tickTimeOut != 0);
    WkPlatRestore(token);
    return delivered;
}
#endif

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

VOID WkPlatDebug(PCSTR text)
{
    while (*text) WkPlatPortWrite(0xe9, 1, (UCHAR)*text++);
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
PVOID WkPlatAllocate(ULONG bytes) { return bytes ? WkVmmHeapAllocate(bytes, HEAPZEROINIT) : NULL; }
VOID WkPlatFree(PVOID address) { if (address) WkVmmHeapFree(address, 0); }

PVOID WkPlatAllocatePages(ULONG pages, ULONG lowestPage, ULONG highestPage, ULONG alignPages, PULONG handle)
{
    ULONG physical = 0;
    PVOID linear;
    *handle = 0;
    if (!pages) return NULL;
    linear = WkVmmPageAllocate(pages, PG_SYS, 0, alignPages ? alignPages - 1 : 0, lowestPage, highestPage,
        &physical, PAGEZEROINIT | PAGEUSEALIGN | PAGECONTIG | PAGEFIXED, handle);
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
    for (i = 0; i < count; ++i)
        if (!WkVmmLinPageLock(first + i, 1, dirty ? WK_PAGEMARKDIRTY : 0)) {
            while (i--) WkVmmLinPageUnLock(first + i, 1, 0);
            return FALSE;
        }
    return TRUE;
}

VOID WkPlatUnlockPages(PVOID address, ULONG bytes)
{
    ULONG first, count = spanOf(address, bytes, &first);
    if (count) WkVmmLinPageUnLock(first, count, 0);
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
    if (!bytes || address < WK_ARENA_LOW || bytes > WK_ARENA_HIGH ||
        address > WK_ARENA_HIGH - bytes) return FALSE;
    count = spanOf((PVOID)address, bytes, &first);
    return WkVmmPageCheckLinRange(first, count, 0) == count && WkPlatCallerLock(address, bytes, write);
}

VOID WkPlatCallerUnlock(ULONG_PTR address, ULONG bytes)
{
    if (bytes) WkPlatUnlockPages((PVOID)address, bytes);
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
BOOLEAN WkPlatProcessEnding(ULONG process)
{
    if (WkPlatKind() != WK_PLATFORM_95 || WkPlat31VmmVersion() != 0x0400) return FALSE;
    return WkGateProcessObjectEnding(process, pagePresent, readShared);
}

/* ------------------------------------------ the file worker (0008, 3.2) */

#define DDB_SERVICE_TABLE_SIZE 0x34    /* VxD_Desc_Block's DDB_Service_Table_Size */

BOOLEAN WkVxdHasService(PCSTR paddedName, ULONG index)
{
    PUCHAR ddb = (PUCHAR)(ULONG_PTR)ddbOf(paddedName);
    return ddb && *(PULONG)(ddb + DDB_SERVICE_TABLE_SIZE) > index;
}
#define VWIN32_CREATE_RING0_THREAD 0x13 /* _VWIN32_CreateRing0Thread's index (VWIN32.H) */

static volatile ULONG fileSemaphore;
static VOID (*fileServe)(VOID);

PCSTR WkPlatWindowsDirectory(VOID) { return windowsDirectory; }

/* The worker's thread: it serves once as it starts, so that stage 2 knows it
 * runs (record 0021, section 3.3), then each time the semaphore wakes it. */
VOID WK_CDECL WkPlatFileWorkerLoop(VOID)
{
    for (;;) {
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
    if (WkSehDescribe(selector, &limit, &access, &head))
        format(line, sizeof(line), "WINWDM: structured exceptions: selector %lx, base %lx, limit %lx, access %lx, head %lx\r\n",
            selector, (ULONG)block, limit, (access >> 8) & 0xffffUL, head);
    else
        format(line, sizeof(line), "WINWDM: structured exceptions: selector %lx not readable\r\n", selector);
    WkPlatDebug(line);
    /* WINWDM's own code, whose faults (a hosted routine's __try round a
     * call of WINWDM's) the VMM is to give the chain (step 7). */
    WkSehOwnCovered = WkSehCover((ULONG)WkCodeStart, (ULONG)WkCodeEnd - (ULONG)WkCodeStart, 0, "WINWDM");
    format(line, sizeof(line), "WINWDM: structured exceptions: WINWDM's code %lx-%lx %s\r\n", (ULONG)WkCodeStart,
        (ULONG)WkCodeEnd, WkSehOwnCovered ? "covered" : "not covered: Install_Exception_Handler refused");
    WkPlatDebug(line);
}

VOID WK_CDECL WkSehFlatFs(VOID);

/* At System_Exit, inside the control procedure's entry, which has WINWDM's
 * selector in FS: the selector and the block are taken out of use first and
 * FS made the flat selector, so that no switch puts the freed selector back
 * or writes into the freed page; the entry then gives back the caller's. */
static VOID sehStop(VOID)
{
    ULONG selector = WkSehSelector, page = sehPage, token = WkPlatDisable();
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

int WK_CDECL WkStage2Init(void)
{
    if (started) return 1;
    /* The platform first: nothing outside VMM 3.0's table is called
     * before it is chosen (record 0009, section 3.1). */
    if (WkPlat31Start() == WK_PLATFORM_NONE) return 0;
    WkIoSetReportedLevel(WkPlat31WdmLevel(), WkPlat31WdmImplemented(WkPlat31WdmOptedIn()));
    keepWindowsDirectory();
    readBootTime();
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
    WkObjectCallbacks();
    tickTimeOut = WkVmmSetTimeOut(10, 1);
    WkPnpInitialize();
    WkPlatDebug("WINWDM: stage 2 started\r\n");
    return 1;
}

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
    ULONG result = started ? WkSchedEntry(gatewayControl, p) : WK_GATE_PASS;
    return result == (ULONG)STATUS_INSUFFICIENT_RESOURCES ? 8 : result; /* ERROR_NOT_ENOUGH_MEMORY */
}

WK_CONFIGRET WK_CDECL WkStage2NewDevnode(WK_DEVNODE devnode, unsigned long loadType)
{
    /* No platform, no stage 2: the devnode is left to the system. */
    if (!WkStage2Init()) return WK_CR_DEFAULT;
    WkPlat31PublishCaps();
    return WkPnpNewDevnode(devnode, loadType);
}

void WK_CDECL WkStage2InitComplete(void)
{
#ifdef WK_CM_TRACE
    char line[80];
    format(line, sizeof(line), "WINWDM: Init_Complete, VMM clock %08lx\r\n", WkPlatMilliseconds());
    WkPlatDebug(line);
#endif
    if (!WkStage2Init()) return;
    WkPlat31PublishCaps();
    WkFileStart();                     /* before the images are read (record 0008, 3.9) */
    /* VMM 3.x: the tree walked and every image read now (record 0009, 3.5). */
    if (WkPlatKind() == WK_PLATFORM_3X) WkTree31Start(WkPlat31ReadFile);
    WkPnpInitComplete();
}

/* Kernel32_Initialized: the Win32 kernel is up, so the file worker, a Win32
 * thread at ring 0, can be made (record 0021, section 3.2). */
void WK_CDECL WkStage2Kernel32Initialized(void)
{
#ifdef WK_CM_TRACE
    char line[80];
    format(line, sizeof(line), "WINWDM: Kernel32_Initialized, VMM clock %08lx\r\n", WkPlatMilliseconds());
    WkPlatDebug(line);
#endif
    if (!started) return;
    WkFileKernel32();
}

BOOLEAN WkAudioAvailable(VOID)
{
    return started && WkPlatKind() == WK_PLATFORM_95;
}

void WK_CDECL WkStage2Exit(void)
{
    ULONG token;
    if (!started) return;
    WkAudioShutdown();
    WkPnpShutdown();
    /* Record 0038, section 3.3: masked, the gate closed, then the
     * containment, with no pass between. */
    token = WkPlatDisable();
    WkIrqStop();
#ifdef WK_CM_TRACE
    {
        CHAR line[80];
        format(line, sizeof(line), "WINWDM: interrupt gate closed, clock %lu\r\n", WkPlatMilliseconds());
        WkPlatDebug(line);
    }
#endif
    WkPnpContain();
#ifdef WK_CM_TRACE
    WkPlatDebug("WINWDM: containment finished\r\n");
#endif
    stopping = TRUE;
    if (tickTimeOut) WkVmmCancelTimeOut(tickTimeOut);
    if (passTimeOut) WkVmmCancelTimeOut(passTimeOut);
    if (passEvent) WkVmmCancelEvent(passEvent);
    tickTimeOut = passTimeOut = passEvent = 0;
    started = FALSE;
    if (WkPlatKind() == WK_PLATFORM_3X) WkTree31Reset();
    sehStop();
    WkPlat31Exit();
    WkPlatRestore(token);
}
