/* Stage 2 of the VMM backend (design record 0004): the platform interface
 * and the declarations the stage-2 services share.
 *
 * The services (vxd_sched.c, vxd_obj.c, vxd_hio.c, vxd_mem.c, vxd_pci.c,
 * vxd_dma.c, vxd_reg.c, vxd_irq.c, vxd_pnp.c) are written against the WDM
 * declarations and the WkPlat functions below only. The Windows 95 platform
 * (vxd_plat.asm, vxd_plat.c) supplies those from the VMM and its VxDs; each
 * host test in src/qa supplies the ones its module calls from plain C.
 *
 * A hosted driver's import "Foo" is the service WvFoo (or a static function
 * of the module), reached through the module's export table; the kit's own
 * control device keeps its stage-1 functions, so the two never share a
 * device list or a lock (record 0004, section 3.1).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_HOST_H
#define WINWDM_VXD_HOST_H
#include <stdarg.h>
#include <ntddk.h>
#include "wkcc.h"
#include "wdmrtl.h"
#include "wklog.h"
#include "wklogfile.h"
#include "wkhang.h"

#ifdef WK_HOST_TEST
#ifndef STATUS_ACCESS_DENIED
#define STATUS_ACCESS_DENIED ((NTSTATUS)0xc0000022L)
#endif
#ifndef SYNCHRONIZE
#define SYNCHRONIZE 0x00100000L
#endif
#endif

/* Stage 1's IoGetAttachedDevice (vxd_io.c), which MinGW-w64's ntddk.h
 * declares and the Windows 2000 DDK's ntddk.h does not. */
#ifdef _MSC_VER
PDEVICE_OBJECT NTAPI IoGetAttachedDevice(PDEVICE_OBJECT device);
#endif

/* One import a hosted image may take: its name and the service's address.
 * Each module ends its table with { NULL, NULL }. */
typedef struct {
    const char *Name;
    PVOID Address;
} WK_EXPORT;

/* ------------------------------------------------------------------ */
/* The platform                                                        */
/* ------------------------------------------------------------------ */

/* Time: milliseconds since the platform started, monotonic, wrapping at
 * 2^32 (about 49 days); the scheduler widens it. */
ULONG WkPlatMilliseconds(VOID);
ULONG WK_CDECL WkVmmThreadExecTime(ULONG_PTR thread);

/* The wall clock at start, in 100 ns units since 1 January 1601 (UTC as
 * the CMOS clock holds local time; record 0004, section 3.3). */
ULONGLONG WkPlatBootSystemTime(VOID);
ULONG WkPlatTimerIncrement95(VOID);
VOID WkVxd95InitExecutive(VOID);
VOID WkVxd95RefreshTimeBias(VOID);
LONGLONG WkVxd95BootBias(VOID);
VOID NTAPI WvKeQuerySystemTime(PLARGE_INTEGER time);

/* Ask for WkSchedPass to run soon. Callable from any context, the
 * hardware interrupt handler included; repeated requests before the pass
 * runs make one pass. */
VOID WkPlatRequestPass(VOID);

/* Ask for WkSchedPass after the given number of milliseconds, replacing an
 * earlier such request; 0 cancels it. */
VOID WkPlatArmTimer(ULONG milliseconds);

/* Mask interrupts on this processor; the token restores the state found. */
ULONG WkPlatDisable(VOID);
VOID WkPlatRestore(ULONG token);
#define WK_PLAT_INTERRUPT_FLAG 0x200
/* Trace sample of the VMM scheduler timeout and its delivery count. */
ULONG WkPlatTickCount(BOOLEAN *armed);
/* With interrupts still masked by WkPlatDisable. Returns with them masked.
 * On success, clockAdvanced reports VMM clock progress across the halt. */
BOOLEAN WkPlatHalt(ULONG token, BOOLEAN *clockAdvanced);

/* The debug port (QEMU's isa-debugcon on port E9h on the VMM platform).
 * A NULL argument to the paired writer omits that sink. */
VOID WkPlatDebug(PCSTR text);
#if defined(WK_HOST_TEST) && !defined(WK_QA_LOG_PORT)
/* Existing host models capture the ring form through WkPlatDebug. */
static __inline VOID WkPlatDebugPort(PCSTR text) { (void)text; }
static __inline VOID WkPlatDebugPair(PCSTR portText, PCSTR ringText)
{
    (void)portText;
    if (ringText) WkPlatDebug(ringText);
}
#else
VOID WkPlatDebugPort(PCSTR text);
VOID WkPlatDebugPair(PCSTR portText, PCSTR ringText);
#endif
/* The partial host models omit the diagnostic platform unless opted in. */
#if !defined(WK_HOST_TEST) || defined(WK_VMM_LOG_HOST_TEST)
#define WK_VMM_LOGGING
#define WK_VMM_TRACE_MASK WkLogTrace
#else
#define WK_VMM_TRACE_MASK 0UL
#endif

#ifdef WK_CM_TRACE
#define WK_VMM_PORT_TRACE 1
#else
#define WK_VMM_PORT_TRACE 0
#endif

VOID WkCmTraceLog(PCSTR format, ...);
#if defined(WK_HOST_TEST) && !defined(WK_CM_TRACE) && !defined(WK_QA_LOG_PORT)
#define WkCmTraceRing WkCmTraceLog
#define WkCmTracePort(...) ((void)0)
#define WkCmTracePair(port, ring, ...) do { if (ring) WkCmTraceLog(__VA_ARGS__); } while (0)
#else
VOID WkCmTracePort(PCSTR format, ...);
VOID WkCmTraceRing(PCSTR format, ...);
VOID WkCmTracePair(BOOLEAN port, BOOLEAN ring, PCSTR format, ...);
#endif
BOOLEAN WkCmTraceShutdownActive(VOID);
unsigned int WkCmTracePhysicalIf(VOID);

/* Locked memory, zeroed. NULL when none is left. */
PVOID WkPlatAllocate(ULONG bytes);
VOID WkPlatFree(PVOID address);
ULONG WkPlatPhysicalPages(VOID);
ULONGLONG WK_CDECL WkPlatPerformanceTicks(VOID);

/* Physically contiguous locked pages, zeroed, every page frame at or below
 * highestPage, the first aligned to alignPages (a power of two, 1 for any).
 * *handle frees them. */
PVOID WkPlatAllocatePages(ULONG pages, ULONG lowestPage, ULONG highestPage, ULONG alignPages, PULONG handle);
/* Fixed, zeroed system pages with a contiguous linear address range. */
PVOID WkPlatAllocateRegion(ULONG pages, PULONG handle);
VOID WkPlatFreePages(ULONG handle);
/* One locked page, zeroed, its frame from lowestPage to highestPage; its
 * frame in *frame, *handle frees it by WkPlatFreePages. NULL when none. */
PVOID WkPlatAllocatePage(ULONG lowestPage, ULONG highestPage, PULONG handle, PULONG frame);

/* Make the pages a range touches present and lock them (page granular);
 * FALSE, with nothing left locked, when any page cannot be. Unlock gives
 * back one such lock of the same range. */
BOOLEAN WkPlatLockPages(PVOID address, ULONG bytes, BOOLEAN dirty);
VOID WkPlatUnlockPages(PVOID address, ULONG bytes);
BOOLEAN WkPlatTryUnlockPages(PVOID address, ULONG bytes);

/* The page frame of a present, locked linear address. */
BOOLEAN WkPlatPageFrame(PVOID address, PULONG frame);

/* A linear address for a physical range below 4 GB, NULL when it cannot be
 * mapped. A mapping is never removed (Windows 95 has no service for it). */
PVOID WkPlatMapPhysical(ULONG physical, ULONG bytes);

/* System linear addresses for a list of page frames, in order, NULL when
 * none are left; WkPlatUnmapFrames gives the range back. */
PVOID WkPlatMapFrames(const ULONG *frames, ULONG count);
VOID WkPlatUnmapFrames(PVOID address, ULONG count);
/* The parts of WkPlatMapFrames, for the reserved mappings (design record
 * 0040, section 3.6): count pages of system address space reserved, NULL
 * when none (and on VMM 3.x); frames committed at its start, FALSE with
 * none left committed when one is refused; count pages taken out from its
 * start; the range given back. */
PVOID WkPlatReserve(ULONG count);
BOOLEAN WkPlatCommitFrames(PVOID base, const ULONG *frames, ULONG count);
VOID WkPlatDecommit(PVOID base, ULONG count);
VOID WkPlatRelease(PVOID base);
BOOLEAN WkPlatProtectFrames(PVOID base, ULONG count, BOOLEAN writable);

/* Port I/O of the given width in bytes (1, 2 or 4). */
ULONG WkPlatPortRead(USHORT port, ULONG width);
VOID WkPlatPortWrite(USHORT port, ULONG width, ULONG value);

/* Execution contexts for WINWDM threads (record 0004, section 3.2). A
 * context is the platform's: a stack and what a switch saves.
 * WkPlatNewContext(0, NULL) makes a context that stands for the caller's
 * own stack, to be switched away from and back to. A context with a stack
 * starts in entry, which never returns. WkPlatSwitch saves the running
 * context into from and resumes to. */
PVOID WkPlatNewContext(ULONG stackBytes, VOID (*entry)(VOID));
VOID WkPlatFreeContext(PVOID context);
VOID WkPlatSwitch(PVOID from, PVOID to);
VOID WkPlatContextLimits(PVOID context, ULONG_PTR *low, ULONG_PTR *high);
ULONG_PTR WkPlatCurrentThread(VOID);
ULONG WkSchedEntry(ULONG (*action)(PVOID), PVOID argument);
ULONG WkSchedEntryProcess(ULONG (*action)(PVOID), PVOID argument, ULONG_PTR process);
VOID WkSchedRetireProcess(ULONG_PTR native);
VOID WkSchedReapProcesses(BOOLEAN (*ending)(ULONG));
PVOID WkSchedCurrentProcess(VOID);
VOID WK_CDECL WkSchedDestroyThread(ULONG_PTR id);
VOID WkSchedShutdown(PVOID exempt);

/* The registry, in the shape of the VMM registry services: ANSI names,
 * Win32 error codes (0 is success), key handles of the platform's. */
typedef ULONG WK_HKEY;
#define WK_HKEY_CLASSES_ROOT   0x80000000UL
#define WK_HKEY_CURRENT_USER   0x80000001UL
#define WK_HKEY_LOCAL_MACHINE  0x80000002UL
#define WK_HKEY_USERS          0x80000003UL
#define WK_HKEY_CURRENT_CONFIG 0x80000005UL
#define WK_ERROR_SUCCESS        0L
#define WK_ERROR_FILE_NOT_FOUND 2L
#define WK_ERROR_PATH_NOT_FOUND 3L
#define WK_ERROR_GEN_FAILURE    31L  /* ERROR_GEN_FAILURE, WinError.h */
#define WK_ERROR_LOCK_FAILED    167L /* ERROR_LOCK_FAILED, WinError.h */
#define WK_ERROR_MORE_DATA      234L
#define WK_ERROR_NO_MORE_ITEMS  259L
LONG WkPlatRegOpenKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result);
LONG WkPlatRegCreateKey(WK_HKEY parent, PCSTR subkey, WK_HKEY *result);
LONG WkPlatRegCloseKey(WK_HKEY key);
LONG WkPlatRegFlushKey(WK_HKEY key);
/* Cm callbacks cover only registry calls through this backend. */
/* data may be NULL to ask for the size; *bytes is in and out. */
LONG WkPlatRegQueryValue(WK_HKEY key, PCSTR name, PULONG type, PVOID data, PULONG bytes);
LONG WkPlatRegSetValue(WK_HKEY key, PCSTR name, ULONG type, const VOID *data, ULONG bytes);
LONG WkPlatRegDeleteValue(WK_HKEY key, PCSTR name);
/* Takes the key's subkeys with it (Windows 95): a caller looks first. */
LONG WkPlatRegDeleteKey(WK_HKEY parent, PCSTR subkey);
LONG WkPlatRegEnumKey(WK_HKEY key, ULONG index, PSTR name, ULONG chars);
LONG WkPlatRegEnumValue(WK_HKEY key, ULONG index, PSTR name, PULONG nameChars,
    PULONG type, PVOID data, PULONG bytes);

/* IFSMgr's pageable ANSI conversion (Windows 95 DDK, IFS.H and IFSMGR.INC).
 * Returns the mapping flags in EDX. The caller supplies a padded input. */
ULONG WK_CDECL WkPlatBcsToUni(PWSTR target, PUCHAR source, ULONG bytes);
unsigned short WkFormatWideFromBcs(unsigned char c,
    ULONGLONG (WK_CDECL *convert)(PWSTR, PCSTR, ULONG, ULONG));

/* The file worker (design record 0008, section 3.2; record 0021): a thread
 * of the VMM's own that makes stage 2's IFSMgr file I/O calls.
 * WkPlatFileWorkerOffered, at Init_Complete, says whether the platform can
 * make it, calling nothing that makes it. WkPlatFileWorkerStart, at
 * Kernel32_Initialized, makes it, the worker calling serve once as it starts
 * and then each time it is woken; FALSE when the create is refused.
 * WkPlatFileWorkerWake neither blocks nor switches. WkPlatFileCall makes one
 * IFSMgr_Ring0_FileIO call with the registers call holds, writes back EAX and
 * ECX and returns the carry flag. Log saves also call it at task time. */
BOOLEAN WkPlatFileWorkerOffered(VOID);
BOOLEAN WkPlatFileWorkerStart(VOID (*serve)(VOID));
VOID WkPlatFileWorkerWake(VOID);
ULONG WK_CDECL WkPlatFileCall(WK_FILE_CALL *call);
/* One MS-DOS call through Exec_VxD_Int (VMM 0001:008Fh, int 21h), made
 * only by the file worker for the drive IOCTLs 4408h and 4409h and the free
 * space, 36h (design record 0186, section 4.4): EAX, EBX, ECX and EDX loaded
 * from call, DS and ES untouched; EAX, ECX and EDX written back; the carry
 * flag returned; the caller's flags, FS and every other register restored. */
typedef struct { ULONG Eax, Ebx, Ecx, Edx; } WK_DOS_CALL;
ULONG WK_CDECL WkPlatDosCall(WK_DOS_CALL *call);
/* IFSMgr's _VolFlush: volume from 0 for A, flags 0 to write out what is cached
 * and keep it; 0, or an error. It blocks as a file call does. */
ULONG WK_CDECL WkIfsVolFlush(ULONG volume, ULONG flags);
/* The Windows folder, ending in a backslash. */
PCSTR WkPlatWindowsDirectory(VOID);
int WkLogSaveNow(void);
int WkLogRetire(void);

/* The log that survives a hang (vxd_hang.c, design record 0198). Its thread is
 * made at Kernel32_Initialized, and only with the log on; it calls serve once
 * as it starts and then each time it is woken. The wake neither blocks nor
 * switches. */
BOOLEAN WkPlatHangThreadStart(VOID (*serve)(VOID));
VOID WkPlatHangThreadWake(VOID);
void WkHangVxdWake(void);
void WkHangVxdSettled(void);
int WkHangVxdFlush(const char *path);
VOID WkHangVxdReady(VOID);
VOID WkHangVxdKernel32(VOID);
VOID WkHangVxdKernel32Shutdown(VOID);
/* Before and after a call into a hosted driver: the line naming it on the
 * disk first, where a writer can be had. stack is the node's number or 0,
 * name the driver's or NULL. The host models that do not ask for them have
 * none. */
#define WK_HANG_CALL_LINE 128
#if !defined(WK_HOST_TEST) || defined(WK_VMM_HANG_HOST_TEST)
VOID WkHangCallBeginOn(PCSTR request, ULONG stack, PCSTR name);
VOID WkHangCallEndOn(PCSTR request, ULONG stack, PCSTR name, NTSTATUS status);
#define WK_HANG_CALLS() (WkHangActive != 0)
/* The arguments are worked out only with the log on. */
#define WkHangCallBegin(request, stack, name) \
    do { if (WK_HANG_CALLS()) WkHangCallBeginOn(request, stack, name); } while (0)
#define WkHangCallEnd(request, stack, name, status) \
    do { if (WK_HANG_CALLS()) WkHangCallEndOn(request, stack, name, status); } while (0)
#else
#define WkHangCallBegin(request, stack, name) ((void)(request), (void)(stack), (void)(name))
#define WkHangCallEnd(request, stack, name, status) ((void)(request), (void)(stack), (void)(name), (void)(status))
#define WK_HANG_CALLS() 0
#endif

/* The gateway (design record 0029). A caller's range, in the memory
 * context of the Win32 thread that called: TRUE with its pages locked when
 * it lies in the Win32 arenas and every page is present and user-accessible
 * (and writable when write); FALSE with nothing locked otherwise. A
 * semaphore a Win32 thread blocks on: made with no token, Wait takes one,
 * Signal leaves one without blocking or switching. */
BOOLEAN WkPlatCallerLock(ULONG_PTR address, ULONG bytes, BOOLEAN write);
VOID WkPlatCallerUnlock(ULONG_PTR address, ULONG bytes);
/* The same checks with the lock taken under a global alias (_LinPageLock
 * with PAGEMAPGLOBAL, record 0029, section 3.12): the alias of address,
 * valid in every memory context, or 0 with nothing locked. The unlock takes
 * the alias and the byte count and may run in any context. */
ULONG_PTR WkPlatCallerLockGlobal(ULONG_PTR address, ULONG bytes, BOOLEAN write);
VOID WkPlatCallerUnlockGlobal(ULONG_PTR alias, ULONG bytes);
ULONG WkPlatSemaphoreCreate(VOID);
VOID WkPlatSemaphoreDestroy(ULONG semaphore);
VOID WkPlatSemaphoreWait(ULONG semaphore);
VOID WkPlatSemaphoreSignal(ULONG semaphore);
/* TRUE once the Win32 process that VWIN32's tagProcess names has begun to
 * end (record 0029, section 3.7): its exit code set. FALSE when that cannot
 * be told. Asked only while a thread of the process blocks in the gateway,
 * which keeps the process object in being. */
BOOLEAN WkPlatProcessEnding(ULONG process);
/* The test of KERNEL32's process object at process, apart from the platform
 * so that the host test reads it (vxd_gate.c): present(page) whether a
 * page is present, read(address) the doubleword there. */
BOOLEAN WkGateProcessObjectEnding(ULONG process, BOOLEAN (*present)(ULONG page), ULONG (*read)(ULONG address));

/* ------------------------------------------------------------------ */
/* The scheduler (vxd_sched.c)                                         */
/* ------------------------------------------------------------------ */

/* The emulated IRQL (record 0004, section 3.2). */
extern volatile KIRQL WkIrql;

/* NT's PC HAL gives an ISA or PCI IRQ the device IRQL 27 - IRQ
 * (PROFILE_LEVEL less the IRQ); drivers pass it back to IoConnectInterrupt
 * with the vector, which stage 2 makes the IRQ itself (record 0004, D7). */
#define WK_IRQL_OF(irq) ((KIRQL)(27 - (irq)))

BOOLEAN WkSchedInitialize(VOID);
/* One dispatch pass: timers, DPCs, ready threads. Called by the platform. */
/* TRUE if a pass ran and found no work. */
BOOLEAN WkSchedPass(VOID);
/* Record 0184, section 4.2: the depth of open floating-point pairs (vxd_sched.c
 * holds it, vxd_fpu.c changes it) and the stop vxd_fpu.c installs. While it
 * is not 0 no pass runs, no hosted switch happens, and the blocking services
 * are refused (WK_FPU_OPEN) or stop (vxd_seh.inc's FPGATE). */
extern volatile ULONG WkFpuDepth;
extern ULONG WkFpuPassRefusals;       /* passes asked for with a pair open */
extern VOID (*WkFpuStopHook)(ULONG kind, ULONG_PTR p2, ULONG_PTR p3);
#define WK_FPU_OPEN() (WkFpuDepth != 0)
/* Raised and lowered by WINWDM's hardware-interrupt, time-out and tick entries
 * (vxd_irq.c, vxd_plat.c): not 0 at interrupt time (record 0184, 5.3). */
extern volatile ULONG WkVxdInterruptDepth;
/* ExSetTimerResolution's VTD hold (vxd_approx.c, record 0184, section 5). */
VOID WkVxdTimerStart(VOID);
VOID WkVxdTimerExit(ULONG entryFlags);
ULONG NTAPI WkVxdSetTimerResolution(ULONG desired, BOOLEAN set);
/* The 10 ms tick: advances KeTickCount; asks for a pass when a timer is due. */
VOID WkSchedTick(VOID);
VOID WkWdmAdjustLookasides(ULONG now);
/* TRUE inside a WINWDM thread. */
BOOLEAN WkSchedInThread(VOID);
/* TRUE while a dispatch pass runs (a thread, a DPC): passes cannot be driven. */
BOOLEAN WkSchedInPass(VOID);
/* Whether the caller is the running hosted thread itself, not another VMM
 * thread that runs while a hosted thread is blocked in a VMM service, and
 * may wait: no floating-point pair open and no DPC drain's barrier. */
BOOLEAN WkSchedCallerHosted(VOID);
/* The pass of a VMM global event, and whether the caller is a hosted thread
 * in one. The
 * VMM runs events inside another thread's block, so that thread can hold
 * locks of VFAT, IFSMgr or the registry (record 0021, section 3.5). */
/* Called at PASSIVE_LEVEL before each pass that a caller pumps; NULL: none. */
extern VOID (*WkSchedCallerServe)(VOID);
/* The loops whose caller writes the log that survives a hang (record 0198,
 * section 4.1): runSync's and the shutdown's, no other. Entered and left round
 * the loop by the same VMM thread, the record on its stack. */
typedef struct WK_SCHED_PUMP {
    struct WK_SCHED_PUMP *Next;
    ULONG_PTR Thread;                  /* 0: the log is off, not linked */
} WK_SCHED_PUMP;
VOID WkSchedPumpLink(WK_SCHED_PUMP *pump);
VOID WkSchedPumpUnlink(WK_SCHED_PUMP *pump);
/* Called at PASSIVE_LEVEL in such a loop before each pass; NULL: none.
 * FALSE: no pass now, the caller looks at the worker again first. */
extern BOOLEAN (*WkSchedLogServe)(VOID);
#define WkSchedPumpEnter(pump) \
    do { (pump)->Thread = 0; if (WkSchedLogServe) WkSchedPumpLink(pump); } while (0)
#define WkSchedPumpLeave(pump) do { if ((pump)->Thread) WkSchedPumpUnlink(pump); } while (0)
/* The running hosted thread, in a pass, parked until the event is set or the
 * time (100 ns, not 0) is over. Unlike KeWaitForSingleObject it delivers no
 * timer APC, which is a driver's routine on this stack; one that comes due
 * stays queued for the thread's next own wait. */
VOID WkSchedPark(PRKEVENT event, ULONG ticks);
/* The caller's VMM thread is in such a loop; it runs the open pass; the open
 * pass is run by such a loop. */
BOOLEAN WkSchedPumpHere(VOID);
BOOLEAN WkSchedPassHere(VOID);
VOID WkSchedSpinRest(VOID);
BOOLEAN WkSchedPassPumped(VOID);
/* The passes that callers have pumped, in any loop, with the hang log on: one
 * more since the last look is a caller that spins, or has just done so. */
ULONG WkSchedCallerPasses(VOID);
BOOLEAN WkSchedPassFromEvent(VOID);
BOOLEAN WkSchedInEventPass(VOID);
/* The running WINWDM thread (as WkSchedCreateThread returned it), or NULL. */
PVOID WkSchedCurrentThread(VOID);
/* The same, but NULL on another VMM thread that runs while that thread is
 * blocked in a VMM service. */
PVOID WkSchedCallerThread(VOID);
/* What KeGetCurrentThread and PsGetCurrentThread give the caller: the running
 * WINWDM thread, or one thread object for every caller outside the threads. */
PVOID WkSchedSelf(VOID);
/* A built request's thread, referenced unless it is the static system
 * record; the per-thread hard-error mode and device to verify (record 0090,
 * section 3.9). */
/* The required out parameter tells the IRP owner whether it must release
 * the returned thread with WkObjectDereference. */
PVOID WkSchedReferenceIrpThread(BOOLEAN *referenced);
BOOLEAN WkSchedHardErrorsDisabled(PVOID thread);
BOOLEAN NTAPI WvIoSetThreadHardErrorMode(BOOLEAN enable);
PDEVICE_OBJECT NTAPI WvIoGetDeviceToVerify(PVOID thread);
VOID WkSchedSetDeviceToVerify(PVOID thread, PDEVICE_OBJECT device);
/* A WINWDM thread for stage 2's own work; *thread is referenced. */
NTSTATUS WkSchedCreateThread(PKSTART_ROUTINE routine, PVOID context, PVOID *thread);
/* Drive passes from a context that may not return to the VMM until *done
 * is nonzero or the milliseconds pass; TRUE if *done was seen. */
BOOLEAN WkSchedRunUntil(volatile LONG *done, ULONG milliseconds);
BOOLEAN WkSchedRunUntilIdle(volatile LONG *done, ULONG milliseconds);
/* What ZwWaitForSingleObject waits on for an object that is no dispatcher
 * object of its own: set by vxd_file.c for a file object (its Event, record
 * 0008, section 3.4). NULL, or a NULL answer, waits on the object itself;
 * *refusal set to an error refuses the wait. The handle's object is
 * referenced for the wait's length. */
extern PVOID (*WkSchedWaitObject)(PVOID object);
/* The interrupt time in 100 ns units. */
#define WK_SYSTEM_PROCESS_ID 4UL
ULONGLONG WkSchedInterruptTime(VOID);
VOID WkSchedSuspendClock(BOOLEAN suspended);

VOID NTAPI WvKeInitializeEvent(PRKEVENT event, EVENT_TYPE type, BOOLEAN state);
LONG NTAPI WvKeSetEvent(PRKEVENT event, KPRIORITY increment, BOOLEAN wait);
VOID NTAPI WvKeClearEvent(PRKEVENT event);
NTSTATUS NTAPI WvKeWaitForSingleObject(PVOID object, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout);
struct _KTIMER;
VOID NTAPI WvKeInitializeTimer(struct _KTIMER *timer);
BOOLEAN NTAPI WvKeSetTimer(struct _KTIMER *timer, LARGE_INTEGER due, PRKDPC dpc);
BOOLEAN NTAPI WvKeCancelTimer(struct _KTIMER *timer);
BOOLEAN NTAPI WvKeRemoveQueueDpc(PRKDPC dpc);
VOID NTAPI WvKeInitializeDpc(PRKDPC dpc, PKDEFERRED_ROUTINE routine, PVOID context);
BOOLEAN NTAPI WvKeInsertQueueDpc(PRKDPC dpc, PVOID argument1, PVOID argument2);
VOID NTAPI WvExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type);
KIRQL FASTCALL WvKfRaiseIrql(KIRQL irql);
VOID FASTCALL WvKfLowerIrql(KIRQL irql);
/* The backend's own fast mutex, for the portable code that needs a lock
 * that blocks (the security descriptor cache, kernel/wdmsd.c). */
struct _FAST_MUTEX;
VOID WvExAcquireFastMutex(struct _FAST_MUTEX *mutex);
VOID WvExReleaseFastMutex(struct _FAST_MUTEX *mutex);

/* ------------------------------------------------------------------ */
/* Objects, handles, names (vxd_obj.c)                                 */
/* ------------------------------------------------------------------ */

#define WK_OBJECT_DEVICE   1
#define WK_OBJECT_FILE     2
#define WK_OBJECT_THREAD   3
#define WK_OBJECT_CALLBACK 4
#define WK_OBJECT_ADAPTER  5
#define WK_OBJECT_DRIVER   6
#define WK_OBJECT_OTHER    7
#define WK_OBJECT_DIRECTORY 8
#define WK_OBJECT_EVENT    9                  /* an event made by handle (vxd_sync.c) */
#define WK_OBJECT_LINK     10                 /* a symbolic link opened by name (vxd_obj.c) */
#define WK_OBJECT_KEY      11
#define WK_OBJECT_PROCESS  12
#define WK_OBJECT_IO_EVENT 13                 /* named IoCreate*Event (vxd_wdm.c) */
#define WK_OBJECT_TIMER    14                 /* an XP timer made by handle (vxd_xptimers.h) */
#define WK_OBJECT_SECTION  15                 /* anonymous section (vxd_section.c) */

/* An object stage 2 makes: body zeroed, one reference held by the caller.
 * remove runs when the last reference goes, before the memory is freed. */
PVOID WkObjectCreate(ULONG bytes, UCHAR kind, VOID (*remove)(PVOID body));
BOOLEAN WkObjectIs(PVOID body, UCHAR kind);   /* kind 0: any */
VOID WkObjectReference(PVOID body);
VOID WkObjectDereference(PVOID body);
NTSTATUS WkObjectSetSecurity(PVOID body, const void *descriptor);
PVOID NTAPI WkGetCurrentProcess(VOID);

#define WK_HANDLE_OBJECT 1                    /* value: a referenced object */
#define WK_HANDLE_KEY    2                    /* value: vxd_reg.c's record of an open key */
#define WK_HANDLE_RESERVED 0xFF               /* taken, not yet published: seen by no lookup */
HANDLE WkHandleReserve(VOID);
VOID WkHandlePublish(HANDLE handle, UCHAR kind, ULONG_PTR value, ULONG access);
VOID WkHandleCancel(HANDLE handle);
HANDLE WkHandleCreate(UCHAR kind, ULONG_PTR value);
HANDLE WkHandleCreateAccess(UCHAR kind, ULONG_PTR value, ULONG access);
NTSTATUS WkHandleReferenceObject(HANDLE handle, UCHAR kind, ULONG access, PVOID *object, PULONG granted);
#ifdef WK_HOST_TEST
typedef struct {
    ULONG HandleAttributes;
    ULONG GrantedAccess;
} OBJECT_HANDLE_INFORMATION, *POBJECT_HANDLE_INFORMATION;
#endif
BOOLEAN WkHandleLookup(HANDLE handle, UCHAR kind, ULONG_PTR *value);
/* Removes the entry; the caller releases what it held. */
BOOLEAN WkHandleRemove(HANDLE handle, UCHAR *kind, ULONG_PTR *value);

/* The name space: \Device\... names (WK_NAME_DEVICE, value a device object)
 * and links (WK_NAME_LINK, value the target's counted name, copied). Names
 * compare without case. */
#define WK_NAME_DEVICE 1
#define WK_NAME_LINK   2
#define WK_NAME_TIMER  6
#define WK_NAME_EVENT  5                      /* value an event object (vxd_sync.c) */
NTSTATUS WkNameInsert(PCUNICODE_STRING name, UCHAR kind, PVOID value);
BOOLEAN WkNameRemove(PCUNICODE_STRING name, UCHAR kind);
/* Resolves links (up to eight deep) to a device object, or NULL. */
PDEVICE_OBJECT WkNameResolve(PCUNICODE_STRING name);
/* The name an object made or opened with attributes has, made absolute as
 * ZwCreateDirectoryObject makes it, in pool for the caller to free (Buffer
 * NULL when the attributes give none); *kind and *value the entry of that
 * name (kind 0 when there is none). A name with no entry whose parent is
 * neither the root nor a directory there is STATUS_OBJECT_PATH_NOT_FOUND
 * (design record 0025, section 3.2). */
NTSTATUS WkNameForObject(POBJECT_ATTRIBUTES attributes, PUNICODE_STRING full, UCHAR *kind, PVOID *value);
/* Called by ZwClose for an object handle's object (not a directory) before
 * the handle's reference goes; set by vxd_sync.c, so that a named event's
 * name goes with its last handle, as a temporary object's name does on NT
 * (design record 0025, section 3.2). NULL: nothing to do. */
extern VOID (*WkObjectHandleClosed)(PVOID body);

/* \Callback\PowerState (made, with \Callback\SetSystemTime, at the first
 * call) and a notification of its registrations. */
PCALLBACK_OBJECT WkObjectCallbacks(VOID);
VOID WkObjectNotifyPowerState(PVOID argument1, PVOID argument2);

/* DbgPrint's formatting into a buffer of size bytes, terminated; returns
 * the characters written. */
VOID WkVxdLoadDebugFilters(void *key, void (*read)(void *, const char *, volatile ULONG *));
VOID WkVxdInitDebugFilters(VOID);
ULONG WkFormat(char *buffer, ULONG size, PCSTR format, va_list arguments);


/* ------------------------------------------------------------------ */
/* The registry and strings (vxd_reg.c)                                */
/* ------------------------------------------------------------------ */

/* Counted Unicode to a NUL-terminated ANSI string and back. Windows 95
 * keeps registry strings in the ANSI code page: characters U+0000 to
 * U+00FF pass as the byte of the same value, others become '?'. FALSE when
 * the result does not fit; lengthBytes, when given, receives the Unicode
 * length in bytes without the terminator. */
BOOLEAN WkUnicodeToAnsi(PCUNICODE_STRING source, PSTR target, ULONG bytes);
BOOLEAN WkAnsiToUnicode(PCSTR source, PWSTR target, ULONG bytes, PUSHORT lengthBytes);

/* A registry handle for root\subkey (subkey ANSI, under a platform root
 * such as WK_HKEY_LOCAL_MACHINE), created when create is TRUE. */
NTSTATUS WkRegOpenAnsi(WK_HKEY root, PCSTR subkey, BOOLEAN create, ULONG access, PHANDLE handle);
BOOLEAN WkRegReadString(HANDLE handle, PCSTR name, PCHAR out, ULONG bytes);
NTSTATUS WkRegReadInstanceString(WK_HKEY, PCSTR, ULONG, PVOID, PULONG);
/* What a WK_HANDLE_KEY handle held, given back (ZwClose). */
VOID WkRegCloseKey(ULONG_PTR value);

/* ------------------------------------------------------------------ */
/* Memory (vxd_mem.c)                                                  */
/* ------------------------------------------------------------------ */

NTSTATUS WkLoaderQueryModules(PVOID buffer, ULONG size, PULONG returned);
PVOID WkPoolAllocate(SIZE_T bytes);           /* zeroed, NULL when none */
VOID WkPoolFree(PVOID address);
/* Before memory is freed: the mutexes in it are no longer recorded as held. */
VOID WkSchedForgetMutants(PVOID start, SIZE_T bytes);
/* A block followed to its free, by whoever frees it (IoFreeMdl, ExFreePool):
 * a later allocation at the same address is another block.  WkPoolDisown
 * ends the watch and says whether the block is still allocated. */
typedef struct _WK_POOL_OWNED { PVOID Block; struct _WK_POOL_OWNED *Next; } WK_POOL_OWNED;
VOID WkPoolOwn(WK_POOL_OWNED *owned, PVOID block);
BOOLEAN WkPoolDisown(WK_POOL_OWNED *owned);
/* Contiguous memory below highest (inclusive), page aligned; *physical
 * receives the first byte's physical address. */
PVOID WkContiguousAllocate(SIZE_T bytes, ULONG highest, PULONG physical);
VOID WkContiguousFree(PVOID address);
PVOID WkContiguousAllocateBoundary(SIZE_T bytes, ULONG highest, ULONG boundary, PULONG physical);
PVOID WkMapLockedMdl(PMDL mdl);
PVOID WkDmaDetachDevice(PDEVICE_OBJECT pdo, BOOLEAN removal);
VOID WkDmaReleaseDetached(PVOID detached);
VOID WkDmaRetireDevice(PDEVICE_OBJECT pdo, BOOLEAN removal);
VOID WkPnpSetDmaRetire(VOID (*retire)(PDEVICE_OBJECT, BOOLEAN));
ULONG WkPnpDmaBusType(PDEVICE_OBJECT pdo);
BOOLEAN WkPnpOwnsDmaChannel(PDEVICE_OBJECT pdo, ULONG channel);
VOID WkSetCrashDmaEntry(VOID (*enter)(VOID));

/* An MDL whose pages MmProbeAndLockPages could not lock: its frames are
 * not to be used. Callers that map an MDL or give its frames to a device
 * refuse it (MmMapLockedPages, MapTransfer, GetScatterGatherList). The bit
 * is one the DDK reserves for the memory manager's own use (MDL_INTERNAL). */
#define WK_MDL_LOCK_FAILED 0x8000

/* A program's range locked by the gateway in the program's thread under a
 * global alias (record 0029, section 3.12). While a WINWDM thread calls a
 * driver for that request, the request's ranges are the thread's user
 * window: MmProbeAndLockPages with UserMode of an address below the system
 * arena succeeds only inside one of them (with write access where the
 * operation writes) and takes the frames from the alias. WkMemUserWindow
 * sets the window of a thread (count 0 clears it); FALSE when all
 * WK_MEM_USER_WINDOWS are taken. */
typedef struct {
    ULONG_PTR User;
    ULONG Bytes;
    ULONG_PTR Alias;
    BOOLEAN Write;
} WK_USER_RANGE;
#define WK_MEM_USER_WINDOWS 8
BOOLEAN WkMemUserWindow(PVOID thread, const WK_USER_RANGE *ranges, ULONG count);

PMDL NTAPI WvIoAllocateMdl(PVOID address, ULONG length, BOOLEAN secondary,
    BOOLEAN charge, PIRP irp);
VOID NTAPI WvIoFreeMdl(PMDL mdl);
VOID NTAPI wkMmUnlockPages(PMDL mdl);
VOID NTAPI WvMmBuildMdlForNonPagedPool(PMDL mdl);
BOOLEAN WkMmLockMdl(PMDL mdl, BOOLEAN write);
PHYSICAL_ADDRESS NTAPI WvMmGetPhysicalAddress(PVOID address);

/* ------------------------------------------------------------------ */
/* PCI configuration (vxd_pci.c)                                       */
/* ------------------------------------------------------------------ */

BOOLEAN WkPciRoot(VOID);

/* Configuration space of bus/device/function through mechanism 1; the
 * bytes moved (0 when there is no function there, offset and length kept
 * within 256). */
ULONG WkPciRead(ULONG bus, ULONG device, ULONG function, ULONG offset, PVOID buffer, ULONG length);
BOOLEAN WkPciBusWindow(ULONG bus, ULONG space, ULONG address);
BOOLEAN WkResPciIrq(ULONG bus, ULONG irq);
ULONG WkPciWrite(ULONG bus, ULONG device, ULONG function, ULONG offset, const VOID *buffer, ULONG length);

/* ------------------------------------------------------------------ */
/* The hosted I/O manager (vxd_hio.c)                                  */
/* ------------------------------------------------------------------ */

NTSTATUS FASTCALL WvIofCallDriver(PDEVICE_OBJECT device, PIRP irp);
VOID FASTCALL WvIofCompleteRequest(PIRP irp, CCHAR boost);
PIRP NTAPI WvIoAllocateIrp(CCHAR stackSize, BOOLEAN charge);
VOID NTAPI WvIoFreeIrp(PIRP irp);
PDEVICE_OBJECT NTAPI WvIoGetAttachedDevice(PDEVICE_OBJECT device);
NTSTATUS NTAPI WvIoCreateDevice(PDRIVER_OBJECT driver, ULONG extension,
    PUNICODE_STRING name, DEVICE_TYPE type, ULONG characteristics,
    BOOLEAN exclusive, PDEVICE_OBJECT *device);
VOID NTAPI WvIoDeleteDevice(PDEVICE_OBJECT device);
extern VOID (NTAPI *WkIoDeleteTimerHook)(PDEVICE_OBJECT device);
PDEVICE_OBJECT NTAPI WvIoAttachDeviceToDeviceStack(PDEVICE_OBJECT source, PDEVICE_OBJECT target);

/* Send an IRP to the top of device's stack and wait for it (in a WINWDM
 * thread, or by driving passes outside one); the IRP stays the caller's:
 * a completion routine stops it before IofCompleteRequest would free or
 * copy anything, and the caller frees it. Returns IoStatus.Status. */
NTSTATUS WkIoSendAndWait(PDEVICE_OBJECT device, PIRP irp);
/* Round a request of the Plug and Play manager, in pairs: a device deleted
 * between the two keeps its memory until the outermost pair has ended. */
VOID WkIoHoldDeletes(VOID);
VOID WkIoReleaseDeletes(VOID);
/* The same with a bound (design record 0038, section 3.6), the IRP
 * dispatched from a thread made for the send. *givenUp says who owns the
 * IRP: FALSE, answered in time, refused by the driver without completing,
 * or refused before anything was sent, and the IRP stays the caller's as
 * above; TRUE, not answered in the given time (STATUS_IO_TIMEOUT), and the
 * IRP is no longer the caller's: it is freed when the stack lets it go, and
 * lateDone(lateContext, its status), if given, is called then, from where
 * that ran. */
typedef VOID (*WK_LATE_DONE)(PVOID context, NTSTATUS status);
NTSTATUS WkIoSendAndWaitTimed(PDEVICE_OBJECT device, PIRP irp, ULONG milliseconds,
    WK_LATE_DONE lateDone, PVOID lateContext, BOOLEAN *givenUp);
#ifndef STATUS_IO_TIMEOUT
#define STATUS_IO_TIMEOUT ((NTSTATUS)0xC00000B5L)   /* the DDK's ntstatus.h; not in every host test's header */
#endif
/* What each stack is given at the shutdown and at an APM transition. */
#define WK_SHUTDOWN_WAIT_MS 10000UL

/* What stage 2 keeps beside each device object it makes: the
 * DEVICE_OBJECT's DeviceObjectExtension points here. Its first fields are
 * the DDK's DEVOBJ_EXTENSION's (Type, Size, DeviceObject). */
typedef struct {
    CSHORT Type;
    USHORT Size;
    PDEVICE_OBJECT DeviceObject;
    PDEVICE_OBJECT Lower;              /* what it is attached to, or NULL */
    PVOID PnpNode;                     /* the Plug and Play manager's node, on a PDO */
    ULONG DevicePowerState;            /* PoSetPowerState's record */
    ULONG SystemPowerState;
    BOOLEAN Deleted;
    BOOLEAN ShutdownNotify;
    UCHAR StartIoFlags;                /* IoSetStartIoAttributes's, and a deferred start's (devqueue.c) */
    LONG StartIoCount;                 /* packet operations and starts running (devqueue.c) */
    ULONG StartIoKey;                  /* the key of a deferred start */
} WK_DEVICE_EXTRA;
WK_DEVICE_EXTRA *WkIoExtra(PDEVICE_OBJECT device);   /* NULL when stage 2 did not make it */
PDEVICE_OBJECT WkIoBottom(PDEVICE_OBJECT device);    /* the bottom of device's stack */

/* A driver object for an image or for stage 2's own devices: named
 * name (\Driver\...), with its DRIVER_EXTENSION, referenced. */
PDRIVER_OBJECT WkIoCreateDriver(PCWSTR name);
VOID WkXpBeginStartup(VOID);
VOID WkXpBeforeStartFor(PDRIVER_OBJECT const *drivers, unsigned driverCount);
VOID WkXpEndStartupFor(PDRIVER_OBJECT const *drivers, unsigned driverCount);
VOID WkXpDropReinit(PDRIVER_OBJECT driver);
NTSTATUS WkXpRunTestEntry(NTSTATUS (NTAPI *entry)(PDRIVER_OBJECT, PUNICODE_STRING),
    PDRIVER_OBJECT driver, PUNICODE_STRING path);
NTSTATUS WkXpRunDriverEntry(NTSTATUS (NTAPI *entry)(PDRIVER_OBJECT, PUNICODE_STRING),
    PDRIVER_OBJECT driver, PUNICODE_STRING path);
/* IRP_MJ_SHUTDOWN to every device registered for it, last registered first,
 * each waited for up to WK_SHUTDOWN_WAIT_MS; a device leave (if not NULL)
 * names is taken off and sent nothing. Returns how many were given up on;
 * lateDone(context, status), if given, is called as each comes back.
 * WkIoShutdownCount: how many are registered. */
ULONG WkIoShutdown(BOOLEAN (*leave)(PDEVICE_OBJECT device), WK_LATE_DONE lateDone, PVOID context);
ULONG WkIoLastChanceShutdown(BOOLEAN (*leave)(PDEVICE_OBJECT device), WK_LATE_DONE lateDone, PVOID context);
ULONG WkIoShutdownCount(VOID);

/* The WDM level IoIsWdmVersionAvailable answers: WK_WDM_IMPLEMENTED, Windows
 * 98's 1.0 (record 0006, section 8), lowered by the maximum reported level
 * of SYSTEM.INI (section 13). A level above WK_WDM_IMPLEMENTED is taken as
 * it: a level is reported only once implemented. */
#define WK_WDM_IMPLEMENTED 0x100u
/* What is implemented with the [WINWDM] WdmApproximate opt-in (record 0042,
 * section 3.2): 1.20, the level the opt-in reports, held by the readiness
 * gate of section 3.5 (levelcheck) once every row is exact or option. */
#define WK_WDM_IMPLEMENTED_OPTED 0x120u
#define WK_WDM_IMPLEMENTED_600 0x600u
VOID WkIoSetReportedLevel(ULONG level, ULONG implemented);
ULONG WkIoReportedLevel(VOID);
ULONG WkIoImageLevel(ULONG value, ULONG reported);
PVOID WkIoWdmVersionRoutine(ULONG level);
VOID WkLoaderSetImageLevel(ULONG level);

/* ------------------------------------------------------------------ */
/* Files (vxd_file.c, design record 0008)                              */
/* ------------------------------------------------------------------ */

/* At Init_Complete: the file worker asked for, where the platform offers it;
 * requests for files of the system's queue from then on. */
VOID WkFileStart(VOID);
/* At Kernel32_Initialized: the file worker made (record 0021). */
VOID WkFileKernel32(VOID);
/* At Kernel32_Shutdown: no native call is given to the worker from here on,
 * and those it has not begun are made now (record 0021, section 3.5). */
VOID WkFileKernel32Shutdown(VOID);
/* When the worker's create is refused after it was asked for: what waits
 * for it is answered as refused. */
VOID WkFileWorkerFailed(VOID);
typedef enum { WK_FILE_WORKER_ABSENT, WK_FILE_WORKER_PENDING, WK_FILE_WORKER_READY } WK_FILE_WORKER_STATUS;
WK_FILE_WORKER_STATUS WkFileWorkerStatus(VOID);
VOID WkPnpFileWorkerChanged(VOID);
/* Repeat a service on the running native worker from a hosted thread at
 * PASSIVE_LEVEL. The callback and its storage remain valid until it returns. */
BOOLEAN WkFileCallNative(LONG (*routine)(PVOID), PVOID context, PLONG result);
/* As WkFileCallNative, for a service that can wait on the registry's mutex:
 * only in an event's pass, or in one of a caller that can block, and before
 * shutdown. FALSE: not called, and the
 * caller calls it directly (record 0021, section 3.5). */
BOOLEAN WkFileCallFromEvent(LONG (*routine)(PVOID), PVOID context, PLONG result);
/* The worker is inside such a call. Another VMM thread that spins cannot see
 * it end, so it does not wait for the hosted thread behind it. */
BOOLEAN WkFileNativeBusy(VOID);
/* The same for a caller that blocks and so lets it end: it has not for a
 * second. */
BOOLEAN WkFileNativeHeld(VOID);
/* The worker's thread: a registry call of its own, seen by those two. */
VOID WkFileOwnNative(VOID (*routine)(VOID));
/* For a caller of WINWDM that waits for the PnP thread, between two of its
 * passes. While the worker has a request, or another VMM thread's
 * pass is blocked in a VMM service, passes of the caller's bring nothing:
 * the caller blocks in the VMM until the next 10 ms tick, so that those
 * threads run. FALSE: *done is set or there is nothing to block for
 * (record 0021, section 3.5). */
BOOLEAN WkFileBlockCaller(volatile LONG *done);
/* Around such a wait. Events are served in it while CONFIGMG's call of
 * WINWDM is still open, so an event asks CONFIGMG for nothing meanwhile. */
BOOLEAN WkFileCallerBegins(VOID);
VOID WkFileCallerEnds(BOOLEAN able);
BOOLEAN WkFileCallerWaiting(VOID);
/* Whether the waiting caller can give the worker its processor. */
BOOLEAN WkFileCallerYields(VOID);
/* Whether it blocks for the worker, which has a request, after its next pass:
 * it then writes no file itself, which could wait for the worker's own (record
 * 0198, section 4.2). */
BOOLEAN WkFileCallerBlocks(VOID);
VOID WkFileTick(VOID);
/* Whether such a caller goes on with its request unfinished: 10 s after
 * Kernel32_Shutdown, since when the worker may never run again; when one
 * registry call of the worker's has lasted 10 s or one file request 30 s,
 * for it then waits for a lock that the caller's thread holds, and so does the caller for it; or once
 * WINWDM stops (WkFileExit), when no tick would wake it. */
typedef enum { WK_FILE_STAY, WK_FILE_LEAVE_CLOSED, WK_FILE_LEAVE_LOCKED } WK_FILE_LEAVE;
WK_FILE_LEAVE WkFileLeaveCaller(VOID);
VOID WkFileExit(VOID);
BOOLEAN WkPnpShutdownBegun(VOID);
/* Stage 2's reads of driver images (record 0008, section 3.9; record 0021,
 * section 3.3): through the worker once it runs, directly before that and
 * where there is none. Open gives 0 when the file cannot be opened; Read
 * gives the bytes read. Called in a WINWDM thread. */
ULONG WkImageFileOpen(PCSTR path);
/* Also gives the IFSMgr open error when error is supplied. */
ULONG WkImageFileOpenStatus(PCSTR path, PULONG error);
ULONG WkImageFileSize(ULONG handle);
ULONG WkImageFileRead(ULONG handle, ULONG position, PVOID buffer, ULONG bytes);
VOID WkImageFileClose(ULONG handle);

/* ------------------------------------------------------------------ */
/* The Plug and Play manager (vxd_pnp.c)                               */
/* ------------------------------------------------------------------ */

VOID WkPnpInvalidateRelations(PDEVICE_OBJECT pdo, DEVICE_RELATION_TYPE type);

/* For the gateway (record 0029, sections 3.2, 3.5, 3.6). Resolve: an
 * enabled interface whose link without its \??\ is name (ANSI, compared
 * without case) gives its PDO, referenced, and its reference string ("" for
 * none, the entry's own, valid while the PDO's reference is held);
 * STATUS_OBJECT_NAME_NOT_FOUND otherwise. Interfaces: the links of class's
 * interfaces without \??\, as ANSI strings each ended by a NUL and the list
 * by a second; *needed the bytes of the whole list, written only when it
 * fits. Nodes: up to count records of the nodes stage 2 hosts and has not
 * removed (list NULL to count); returns how many there are. Remove: the
 * node of that device id removed through CONFIGMG's query and removal;
 * *configRet CONFIGMG's answer. */
NTSTATUS WkPnpGateResolve(PCSTR name, const VOID *category, PDEVICE_OBJECT *pdo, PCSTR *reference);
NTSTATUS WkPnpGateInterfaces(const VOID *guid, ULONG flags, PCHAR list, ULONG bytes, PULONG needed);
ULONG WkPnpGateNodes(PVOID list, ULONG count);
NTSTATUS WkPnpGateRemove(PCSTR deviceId, PULONG configRet);

/* ------------------------------------------------------------------ */
/* The gateway (vxd_gate.c, design record 0029)                        */
/* ------------------------------------------------------------------ */

/* DIOCParams (the 98 SE DDK's VWIN32.H): twelve doublewords. The addresses
 * are the caller's, in the caller's memory context. */
typedef struct {
    ULONG Internal1, VMHandle, Internal2, Code;
    ULONG_PTR In; ULONG InBytes;
    ULONG_PTR Out; ULONG OutBytes;
    ULONG_PTR Returned, Overlapped;
    ULONG Device, Process;             /* hDevice, tagProcess */
} WK_DIOC;
#define WK_DIOC_OPEN  0UL               /* DIOC_OPEN, DIOC_CLOSEHANDLE (VMM.H) */
#define WK_DIOC_CLOSE 0xFFFFFFFFUL
/* WkGateControl's answer when the call is the kit's, not the gateway's. */
#define WK_GATE_PASS 0xFFFFFFFFUL
/* A W32_DEVICEIOCONTROL call: a Win32 error (0 for success) or WK_GATE_PASS.
 * DIOC_OPEN and DIOC_CLOSEHANDLE are seen and always passed on. */
ULONG WkGateControl(WK_DIOC *p);
BOOLEAN WkAudioAvailable(VOID);
ULONG WkAudioInventory(PDEVICE_OBJECT pdo, ULONG direction, PVOID pins, ULONG capacity, PULONG count);
BOOLEAN WkAudioHasStreams(ULONG devnode);
VOID WkPnpAudioChanged(VOID);
VOID WkAudioShutdown(VOID);
VOID WkAudioRemove(PDEVICE_OBJECT pdo);
BOOLEAN WkPlatAudioCallerLock(ULONG_PTR address, ULONG bytes, BOOLEAN write);
ULONG WK_CDECL WkAudioPm(ULONG operation, ULONG selector, ULONG offset, ULONG vm);
ULONG WK_CDECL WkStage2Control(WK_DIOC *p);   /* called from vxd.asm */

/* For the gateway (vxd_file.c, vxd_hio.c). OpenDevice: a file object for
 * the top of device's stack and IRP_MJ_CREATE as a program's CreateFile
 * makes it (access mapped, SYNCHRONIZE added, FILE_OPEN, synchronous,
 * sharing read and write, UserMode) with that file name (NULL for none),
 * waited for, in a WINWDM thread; its CLEANUP and CLOSE reserved; closed
 * told once CLOSE has been sent; *granted the mask the CREATE carried.
 * CleanupDevice: IRP_MJ_CLEANUP for it, once, waited for; IRP_MJ_CLOSE
 * follows at its last reference. */
NTSTATUS WkFileOpenDevice(PDEVICE_OBJECT device, PCUNICODE_STRING fileName, ULONG access,
    VOID (*closed)(PVOID context), PVOID context, PVOID *file, PULONG granted);
struct _FILE_OBJECT;
NTSTATUS WkFileOpenPin(struct _FILE_OBJECT *filter, PCUNICODE_STRING name, struct _FILE_OBJECT **pin);
NTSTATUS WkFileOpenVideo(PDEVICE_OBJECT device, struct _FILE_OBJECT *parent, PCUNICODE_STRING name,
    ULONG access, VOID (*closed)(PVOID), PVOID context, struct _FILE_OBJECT **result);
VOID WkFileCleanupDevice(PVOID file);   /* a FILE_OBJECT WkFileOpenDevice gave */
BOOLEAN NTAPI WvIoCancelIrp(PIRP irp);

/* ------------------------------------------------------------------ */
/* The export tables                                                   */
/* ------------------------------------------------------------------ */

extern const WK_EXPORT WkSchedExports[];
VOID NTAPI WkVxdBugCheck(ULONG code);
extern const WK_EXPORT WkObjectExports[];
extern const WK_EXPORT WkSectionExports[];
extern const WK_EXPORT WkPrivateTimerExports[];
BOOLEAN WkVxdIsPrivateTimerHandle(HANDLE handle);
NTSTATUS WkVxdClosePrivateTimer(HANDLE handle);
NTSTATUS WkVxdReferencePrivateTimer(HANDLE handle, ACCESS_MASK access, PVOID type,
    KPROCESSOR_MODE mode, PVOID *object, PVOID information);
extern const WK_EXPORT WkSehExports[];     /* vxd_sehx.c: structured exceptions (record 0007) */
extern const WK_EXPORT WkApproximateExports[]; /* vxd_approx.c: the opt-in's approximations (record 0042) */
BOOLEAN WkVxd95ExecutiveOverride(const char *name, PVOID *address);
BOOLEAN WkVxd95ExecutiveDefault(const char *name);
BOOLEAN WkVxd95HasTsc(VOID);
VOID WkVxd95UuidInitialize(VOID);
NTSTATUS NTAPI WkVxd95UuidCreate(PVOID uuid);  /* vxd_uuid.c (record 0090): a GUID * */
PVOID WkApproximateLookup(BOOLEAN optedIn, const char *name);
PVOID WkVxdXpDpcLookup(BOOLEAN halModule, BOOLEAN optedIn,
                      const char *name, int (*same)(const char *, const char *));
PVOID WkVxdXpLockLookup(BOOLEAN halModule, const char *name,
                       int (*same)(const char *, const char *));
/* vxd_lookup.c: the stage-2 tables, then the approximations with the option. */
PVOID WkLoaderLookupTables(const WK_EXPORT *const *tables, BOOLEAN optedIn, const char *name);
PVOID WkLoaderLookupWdm(const WK_EXPORT *const *base, const WK_RTL_EXPORT *tier600,
    BOOLEAN halModule, BOOLEAN optedIn, ULONG level, const char *name);
PVOID WkLoaderLookupVersions(const WK_RTL_EXPORT *table, BOOLEAN halModule,
    BOOLEAN optedIn, const char *name);
VOID WkVxdKmdfStart(VOID);
PVOID WkLoaderLookup600(const WK_RTL_EXPORT *table, BOOLEAN halModule,
    ULONG level, const char *name);
struct _WK_LIBRARY;
PVOID WkLoaderLookupUsbd(const struct _WK_LIBRARY *search, const char *name);
PVOID WkVxdXpCompareExchange64(VOID);
PVOID WkVxdXpMemoryLookup(BOOLEAN halModule, BOOLEAN optedIn, const char *name);
extern const WK_EXPORT WkIoExports[];
extern const WK_EXPORT WkResExports[];
VOID WkResRelease(PDRIVER_OBJECT driver);
extern const WK_EXPORT WkMemoryExports[];
extern const WK_EXPORT WkMemoryApproximateExports[];
extern const WK_EXPORT WkPciExports[];
extern const WK_EXPORT WkDmaExports[];
extern const WK_EXPORT WkRegistryExports[];
extern const WK_EXPORT WkInterruptExports[];
extern const WK_EXPORT WkPnpExports[];
extern const WK_EXPORT WkBeepExports[];
extern const WK_EXPORT WkControllerExports[];
extern const WK_EXPORT WkWdmExports[];
extern const WK_EXPORT WkFileExports[];
PVOID WkVxdXpOpenFile(VOID);
VOID WkVxdDebugPrintV(PCSTR prefix, PCSTR format, va_list arguments);
PVOID WkVxdXpDebugLookup(const char *name, int (*same)(const char *, const char *));
VOID WkSchedStackLimits(ULONG_PTR *low, ULONG_PTR *high);
VOID NTAPI WkVxd95GetCallersAddress(PVOID *first, PVOID *second);
VOID WkVxd95VersionInit(VOID);
PVOID WkVxd95VersionLookup(const char *name, int (*same)(const char *, const char *));
PVOID WkVxd95Prefetch(VOID);
ULONG NTAPI WkVxd95SharedAlignment(VOID);
ULONG NTAPI WkVxd95RandomEx(PULONG seed);
VOID WkVxd95BadPointerReserve(VOID);
PVOID WkVxd95BadPointerAddress(VOID);
NTSTATUS NTAPI WkVxdUnregisterPlugPlayNotificationEx(PVOID entry);
VOID NTAPI WkVxdDereferenceObjectDeferDelete(PVOID object);
USHORT NTAPI WkVxd95CaptureStackBackTrace(ULONG skip, ULONG count, PVOID *frames, PULONG hash);
VOID WkVxd95AnsiInit(VOID);
extern BOOLEAN WkVxd95MultiByte;    /* the system's code page is a double-byte one */
BOOLEAN WkVxd95AnsiOverride(const char *name, int (*same)(const char *, const char *), PVOID *address);
PVOID WkVxd95RangeLookup(const char *name, int (*same)(const char *, const char *));
PVOID WkVxd95DivideLookup(const char *name, int (*same)(const char *, const char *));
PVOID WkVxdXpRaiseLookup(const char *name, int (*same)(const char *, const char *));
VOID NTAPI WkVxdXpCallersAddress(PVOID *caller, PVOID *callersCaller);
ULONG NTAPI WkVxdXpWalkFrameChain(PVOID *callers, ULONG count, ULONG flags);
extern const WK_EXPORT WkSyncExports[];

/* The address a hosted image's import links to (vxd_loader.c): every table
 * above, the portable routines (wdmrtl.h, wdmsvc.h), then stage 1's. */
extern const CCHAR WkVxdNumberProcessors;
PVOID WkLoaderLookup(const char *module, const char *name);

#endif
