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
#include "vxd_ini31.h"

/* The platform, chosen once at stage 2's start (record 0009, section 3.1). */
static ULONG platformKind = WK_PLATFORM_NONE;
ULONG WkPlatKind(VOID) { return platformKind; }
static BOOLEAN win3x(VOID) { return platformKind == WK_PLATFORM_3X; }

/* Values from the Windows 98 SE DDK's VMM.H. */
#define PG_SYS 1
#define PAGEZEROINIT 0x00000001UL
#define PAGEUSEALIGN 0x00000002UL
#define PAGECONTIG 0x00000004UL
#define PAGEFIXED 0x00000008UL
#define HEAPZEROINIT 0x00000001UL
#define PR_SYSTEM 0x80080000UL
#define PR_FIXED 0x00000008UL
#define PC_FIXED 0x00000008UL
#define PC_WRITEABLE 0x00020000UL

PVOID WkVmmHeapAllocate(ULONG bytes, ULONG flags);
ULONG WkVmmHeapFree(PVOID address, ULONG flags);
PVOID WkVmmPageAllocate(ULONG pages, ULONG type, ULONG vm, ULONG alignMask, ULONG minPhys,
    ULONG maxPhys, PULONG physical, ULONG flags, PULONG handle);
ULONG WkVmmPageFree(ULONG handle, ULONG flags);
ULONG WkVmmCopyPageTable(ULONG page, ULONG count, PULONG buffer, ULONG flags);
ULONG WkVmmMapPhysToLinear(ULONG physical, ULONG bytes, ULONG flags);
ULONG WkVmmLinPageLock(ULONG page, ULONG count, ULONG flags);
ULONG WkVmmLinPageUnLock(ULONG page, ULONG count, ULONG flags);
ULONG WkVmmPageReserve(ULONG page, ULONG count, ULONG flags);
ULONG WkVmmPageDecommit(ULONG page, ULONG count, ULONG flags);
ULONG WkVmmPageCommitPhys(ULONG page, ULONG count, ULONG physicalPage, ULONG flags);
LONG WkVmmRegOpenKey(WK_HKEY key, PCSTR subkey, WK_HKEY *result);
LONG WkVmmRegCreateKey(WK_HKEY key, PCSTR subkey, WK_HKEY *result);
LONG WkVmmRegCloseKey(WK_HKEY key);
LONG WkVmmRegEnumKey(WK_HKEY key, ULONG index, PSTR name, ULONG chars);
LONG WkVmmRegDeleteValue(WK_HKEY key, PCSTR name);
LONG WkVmmRegDeleteKey(WK_HKEY key, PCSTR subkey);
LONG WkVmmRegEnumValue(WK_HKEY key, ULONG index, PSTR name, PULONG nameChars, PULONG reserved,
    PULONG type, PVOID data, PULONG bytes);
LONG WkVmmRegQueryValueEx(WK_HKEY key, PCSTR name, PULONG reserved, PULONG type, PVOID data, PULONG bytes);
LONG WkVmmRegSetValueEx(WK_HKEY key, PCSTR name, ULONG reserved, ULONG type, const VOID *data, ULONG bytes);
ULONG WkVmmSystemTime(VOID);
ULONG WkVmmScheduleEvent(VOID);
VOID WkVmmCancelEvent(ULONG handle);
ULONG WkVmmSetTimeOut(ULONG milliseconds, ULONG which);
VOID WkVmmCancelTimeOut(ULONG handle);
PCSTR WkVmmConfigDirectory(VOID);
ULONG WkVmmGetDdb(PCSTR name);
ULONG WkVmmGetVersion(VOID);
ULONG WkVmmCreateSemaphore(ULONG tokens);
VOID WkVmmDestroySemaphore(ULONG handle);
VOID WkVmmWaitSemaphore(ULONG handle, ULONG flags);
VOID WkVmmSignalSemaphoreNoSwitch(ULONG handle);
ULONG WkVwin32CreateRing0Thread(ULONG stack, VOID (*start)(VOID), ULONG argument, VOID (*failed)(VOID));
VOID WkPlatFileWorkerThunk(VOID);
VOID WkPlatFileFailedThunk(VOID);
VOID WkPlatFileWorkerLoop(VOID);
VOID WkPlatFileFailed(VOID);
VOID WkPlatSwitchStacks(PULONG fromEsp, ULONG toEsp);

static volatile ULONG passEvent, passTimeOut, tickTimeOut;
static BOOLEAN started, stopping;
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
    bootTime = ((ULONGLONG)days * 86400 + hour * 3600 + minute * 60 + second) * 10000000ULL;
    /* Get_System_Time counts from the VMM's start; take it off. */
    {
        ULONGLONG since = (ULONGLONG)WkVmmSystemTime() * 10000;
        bootTime = bootTime > since ? bootTime - since : 0;
    }
}

/* ------------------------------------------------- the pass and timers */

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
static VOID format(char *line, ULONG size, PCSTR text, ...)
{
    va_list arguments;
    va_start(arguments, text);
    WkFormat(line, size, text, arguments);
    va_end(arguments);
}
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

VOID WkPlatOnEvent(VOID)
{
    passEvent = 0;
    tellFs();
    WkSchedPass();
}

VOID WkPlatArmTimer(ULONG milliseconds)
{
    ULONG token = WkPlatDisable();
    if (passTimeOut) WkVmmCancelTimeOut(passTimeOut);
    passTimeOut = milliseconds && !stopping ? WkVmmSetTimeOut(milliseconds, 0) : 0;
    WkPlatRestore(token);
}

VOID WkPlatOnTimeOut(VOID)
{
    passTimeOut = 0;
    WkPlatRequestPass();
}

/* The 10 ms tick, re-armed from its own callback while stage 2 runs. */
VOID WkPlatOnTick(VOID)
{
    tickTimeOut = stopping ? 0 : WkVmmSetTimeOut(10, 1);
    WkSchedTick();
}

/* ------------------------------------------------ masking, debug, ports */

ULONG WkPlatDisable(VOID)
{
    ULONG flags;
    __asm__ volatile ("pushfl; cli; popl %0" : "=r"(flags) : : "memory");
    return flags;
}

VOID WkPlatRestore(ULONG token)
{
    if (token & 0x200) __asm__ volatile ("sti" : : : "memory");
}

VOID WkPlatDebug(PCSTR text)
{
    while (*text) WkPlatPortWrite(0xe9, 1, (UCHAR)*text++);
}

ULONG WkPlatPortRead(USHORT port, ULONG width)
{
    ULONG value = 0;
    if (width == 1) { UCHAR v; __asm__ volatile ("inb %w1,%0" : "=a"(v) : "Nd"(port)); value = v; }
    else if (width == 2) { USHORT v; __asm__ volatile ("inw %w1,%0" : "=a"(v) : "Nd"(port)); value = v; }
    else __asm__ volatile ("inl %w1,%0" : "=a"(value) : "Nd"(port));
    return value;
}

VOID WkPlatPortWrite(USHORT port, ULONG width, ULONG value)
{
    if (width == 1) __asm__ volatile ("outb %b0,%w1" : : "a"(value), "Nd"(port));
    else if (width == 2) __asm__ volatile ("outw %w0,%w1" : : "a"(value), "Nd"(port));
    else __asm__ volatile ("outl %0,%w1" : : "a"(value), "Nd"(port));
}

/* ------------------------------------------------------------- memory */

/* The VMM heap without HEAPSWAP is locked. */
PVOID WkPlatAllocate(ULONG bytes) { return bytes ? WkVmmHeapAllocate(bytes, HEAPZEROINIT) : NULL; }
VOID WkPlatFree(PVOID address) { if (address) WkVmmHeapFree(address, 0); }

PVOID WkPlatAllocatePages(ULONG pages, ULONG highestPage, ULONG alignPages, PULONG handle)
{
    ULONG physical = 0;
    PVOID linear;
    *handle = 0;
    if (!pages) return NULL;
    linear = WkVmmPageAllocate(pages, PG_SYS, 0, alignPages ? alignPages - 1 : 0, 0, highestPage,
        &physical, PAGEZEROINIT | PAGEUSEALIGN | PAGECONTIG | PAGEFIXED, handle);
    if (!linear) *handle = 0;
    return linear;
}

VOID WkPlatFreePages(ULONG handle) { if (handle) WkVmmPageFree(handle, 0); }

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

/* Scattered frames: one commit per frame, since PC_INCR only serves a
 * physically consecutive run. */
PVOID WkPlatMapFrames(const ULONG *frames, ULONG count)
{
    ULONG linear, page, i;
    /* Refused on VMM 3.x, which has no _PageReserve (record 0009, question 71). */
    if (!count || win3x()) return NULL;
    linear = WkVmmPageReserve(PR_SYSTEM, count, PR_FIXED);
    if (linear == 0xffffffffUL || !linear) return NULL;
    page = linear >> 12;
    for (i = 0; i < count; ++i)
        if (!WkVmmPageCommitPhys(page + i, 1, frames[i], PC_FIXED | PC_WRITEABLE)) {
            if (i) WkVmmPageDecommit(page, i, 0);
            WkVmmPageFree(linear, 0);
            return NULL;
        }
    return (PVOID)linear;
}

VOID WkPlatUnmapFrames(PVOID address, ULONG count)
{
    if (!address) return;
    WkVmmPageDecommit((ULONG)address >> 12, count, 0);
    WkVmmPageFree((ULONG)address, 0);
}

/* ----------------------------------------------------------- registry */

LONG WkPlatRegOpenKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result)
{
    if (win3x()) return WkIni31RegOpenKey(parent, subkey, result);
    return WkVmmRegOpenKey(parent, subkey, result);
}
LONG WkPlatRegCreateKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result)
{
    if (win3x()) return WkIni31RegCreateKey(parent, subkey, result);
    return WkVmmRegCreateKey(parent, subkey, result);
}
LONG WkPlatRegCloseKey(WK_HKEY key) { return win3x() ? WkIni31RegCloseKey(key) : WkVmmRegCloseKey(key); }
LONG WkPlatRegQueryValue(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes)
{
    if (win3x()) return WkIni31RegQueryValue(key, name, type, data, bytes);
    return WkVmmRegQueryValueEx(key, name, NULL, type, data, bytes);
}
LONG WkPlatRegSetValue(WK_HKEY key, PCSTR name, ULONG type, const VOID *data, ULONG bytes)
{
    if (win3x()) return WkIni31RegSetValue(key, name, type, data, bytes);
    return WkVmmRegSetValueEx(key, name, 0, type, data, bytes);
}
LONG WkPlatRegDeleteValue(WK_HKEY key, PCSTR name) { return win3x() ? WkIni31RegDeleteValue(key, name) : WkVmmRegDeleteValue(key, name); }
LONG WkPlatRegDeleteKey(WK_HKEY parent, PCSTR subkey) { return win3x() ? WkIni31RegDeleteKey(parent, subkey) : WkVmmRegDeleteKey(parent, subkey); }
LONG WkPlatRegEnumKey(WK_HKEY key, ULONG index, PSTR name, ULONG chars)
{
    if (win3x()) return WkIni31RegEnumKey(key, index, name, chars);
    return WkVmmRegEnumKey(key, index, name, chars);
}
LONG WkPlatRegEnumValue(WK_HKEY key, ULONG index, PSTR name, PULONG nameChars, PULONG type, PVOID data, PULONG bytes)
{
    if (win3x()) return WkIni31RegEnumValue(key, index, name, nameChars, type, data, bytes);
    return WkVmmRegEnumValue(key, index, name, nameChars, NULL, type, data, bytes);
}

/* ----------------------------------------------------------- contexts */

typedef struct {
    ULONG Esp;
    PVOID Stack;
    ULONG Bytes;
} WK_CONTEXT;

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

VOID WkPlatFreeContext(PVOID context)
{
    WK_CONTEXT *c = context;
    if (!c) return;
    WkPlatFree(c->Stack);
    WkPlatFree(c);
}

VOID WkPlatSwitch(PVOID from, PVOID to)
{
    WkPlatSwitchStacks(&((WK_CONTEXT *)from)->Esp, ((WK_CONTEXT *)to)->Esp);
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

/* ------------------------------------------ the file worker (0008, 3.2) */

#define BLOCK_SVC_INTS    0x01UL       /* VMM.H */
#define BLOCK_THREAD_IDLE 0x10UL
#define DDB_SERVICE_TABLE_SIZE 0x34    /* VxD_Desc_Block's DDB_Service_Table_Size */
#define VWIN32_CREATE_RING0_THREAD 0x13 /* _VWIN32_CreateRing0Thread's index (VWIN32.H) */

static volatile ULONG fileSemaphore;
static VOID (*fileServe)(VOID);

PCSTR WkPlatWindowsDirectory(VOID) { return windowsDirectory; }

/* The worker's thread: woken by the semaphore, it serves what is queued. */
VOID WkPlatFileWorkerLoop(VOID)
{
    for (;;) {
        WkVmmWaitSemaphore(fileSemaphore, BLOCK_SVC_INTS | BLOCK_THREAD_IDLE);
        fileServe();
    }
}

/* VWIN32's, if the asynchronous create fails: the semaphore given back,
 * then what waits answered as refused. */
VOID WkPlatFileFailed(VOID)
{
    ULONG semaphore = fileSemaphore;
    fileSemaphore = 0;
    if (semaphore) WkVmmDestroySemaphore(semaphore);
    WkFileWorkerFailed();
}

/* VWIN32's service only where its DDB counts it: that Windows 95's VWIN32
 * serves it is not read (record 0008, section 2). */
BOOLEAN WkPlatFileWorkerStart(VOID (*serve)(VOID))
{
    char name[8] = { 'V', 'W', 'I', 'N', '3', '2', ' ', ' ' };
    PUCHAR ddb = (PUCHAR)(ULONG_PTR)ddbOf(name);
    ULONG semaphore;
    if (!ddb || *(PULONG)(ddb + DDB_SERVICE_TABLE_SIZE) <= VWIN32_CREATE_RING0_THREAD) {
        WkPlatDebug("WINWDM: VWIN32 has no _VWIN32_CreateRing0Thread\r\n");
        return FALSE;
    }
    semaphore = WkVmmCreateSemaphore(0);
    if (!semaphore) return FALSE;
    fileServe = serve;
    fileSemaphore = semaphore;
    if (!WkVwin32CreateRing0Thread(4096, WkPlatFileWorkerThunk, 0, WkPlatFileFailedThunk)) {
        WkPlatDebug("WINWDM: _VWIN32_CreateRing0Thread refused\r\n");
        fileSemaphore = 0;
        WkVmmDestroySemaphore(semaphore);
        return FALSE;
    }
    WkPlatDebug("WINWDM: the file worker asked for\r\n");
    return TRUE;
}

VOID WkPlatFileWorkerWake(VOID)
{
    if (fileSemaphore) WkVmmSignalSemaphoreNoSwitch(fileSemaphore);
}

/* --------------------------------------------- stage 2's entry points */

int WkStage2Init(void)
{
    ULONG refused;
    if (started) return 1;
    /* Get_VMM_Version first: nothing outside VMM 3.0's table is called
     * before the platform is chosen (record 0009, section 3.1). */
    if (platformKind == WK_PLATFORM_NONE) {
        platformKind = WkPlat31Choose(WkVmmGetVersion());
        if (platformKind == WK_PLATFORM_NONE) {
            WkPlatDebug("WINWDM: stage 2 not started: the VMM is not 3.x or 4.x\r\n");
            return 0;
        }
        if (win3x()) {
            WkPlat31ReadSettings(WkVmm31ProfileFirst, WkVmm31ProfileNext, &refused);
            WkPlatDebug("WINWDM: the Windows 3.x platform, settings from [WINWDM]\r\n");
        }
    }
    keepWindowsDirectory();
    readBootTime();
    started = TRUE;
    WkSchedInitialize();
    WkObjectCallbacks();
    tickTimeOut = WkVmmSetTimeOut(10, 1);
    WkPnpInitialize();
    WkPlatDebug("WINWDM: stage 2 started\r\n");
    return 1;
}

WK_CONFIGRET WkStage2NewDevnode(WK_DEVNODE devnode, unsigned long loadType)
{
    /* No platform, no stage 2: the devnode is left to the system. */
    if (!WkStage2Init()) return WK_CR_DEFAULT;
    return WkPnpNewDevnode(devnode, loadType);
}

void WkStage2InitComplete(void)
{
    if (!WkStage2Init()) return;
    WkFileStart();                     /* before the images are read (record 0008, 3.9) */
    WkPnpInitComplete();
}

void WkStage2Exit(void)
{
    ULONG token;
    if (!started) return;
    WkPnpShutdown();
    stopping = TRUE;
    token = WkPlatDisable();
    if (tickTimeOut) WkVmmCancelTimeOut(tickTimeOut);
    if (passTimeOut) WkVmmCancelTimeOut(passTimeOut);
    if (passEvent) WkVmmCancelEvent(passEvent);
    tickTimeOut = passTimeOut = passEvent = 0;
    started = FALSE;
    if (win3x()) WkIni31Reset();
    WkPlatRestore(token);
}
