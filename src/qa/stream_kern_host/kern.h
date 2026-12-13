/* The test kernel's own interface (src/qa/stream_kern.c), beyond the DDK's
 * names of ntddk.h: threads that are coroutines, the virtual clock, the
 * knobs that make a kernel call fail, preemption at a chosen point, and the
 * counts of what the image has not given back.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_STREAM_KERN_H
#define WINWDM_QA_STREAM_KERN_H

typedef struct _KTHREAD KT;

/* Something the kernel's rules forbid was done: counted, printed, and a failure of the run. */
extern unsigned K_Violations;
/* Require passive teardown even for primitives that also support resident
 * arguments at DISPATCH_LEVEL. The pageable test page faults on direct access. */
extern int K_PassiveTeardown;
void K_RequireIrql(const char *call, KIRQL maximum);
PVOID K_NewPageablePage(void);
void K_FreePageablePage(void);
void K_Violation(const char *format, ...);

/* A fresh kernel: the clock at zero, no threads but the work item thread, no objects, counts at zero. */
void K_Init(void);
void K_Shutdown(void);

KT *K_Spawn(const char *name, void (*routine)(void *), void *argument);
int K_Ended(KT *thread);
const char *K_ThreadName(KT *thread);
void K_Yield(void);
/* Runs what can run, with the clock still, until nothing can: returns the steps taken. */
int K_Settle(void);
/* The clock moved on, its timers fired and their DPCs run, with a settle after. */
void K_Advance(ULONG microseconds);
/* The clock moved on and its timers fired, their DPCs queued and not run: the next settle runs them. */
void K_AdvanceHold(ULONG microseconds);
/* Called as a DPC is about to run, after it left the queue, at DISPATCH_LEVEL: another processor's moment. */
extern void (*K_BeforeDpc)(PKDPC dpc);
/* KeRemoveQueueDpc as NT 5 can answer it on more than one processor: TRUE for a queued DPC that is not taken
 * off, because another processor is taking it off to run it; the DPC runs at the next pump. */
extern int K_RemoveQueueDpcRaces;
/* Pumps threads, DPCs and the clock until the condition holds; a state in which nothing can run ends the run. */
void K_WaitFor(int (*condition)(void *), void *argument, const char *what);
ULONGLONG K_Now(void);

/* The test's own work item thread, which runs every IoQueueWorkItem routine, one at a time. */
KT *K_WorkThread(void);
KT *K_ThreadCurrent(void);
KT *K_LastSystemThread(void);

/* Knobs: each counts calls from now and fails the Nth (1-based), once; 0 is off. */
extern int K_FailAllocAt, K_FailCreateDeviceAt, K_FailAttach, K_FailWorkItemAt, K_FailLockAt, K_FailRegisterInterfaceAt;
extern int K_FailDisableInterfaceAt;
extern int K_RejectLevelZeroMutex;     /* NT 3.1's zero floor with no mutex held */
extern int K_FailThread;                /* 1: no thread made; 2: a thread made and the call fails (WINWDM.386's) */
extern int K_MapAtPageStart;            /* MmMapLockedPages answers as before NT 4.0 SP4 */
extern int K_LegacyMapCalls, K_FailMapAt;
extern int K_FailExtensionAlloc;
extern SIZE_T K_FailAllocBytes;         /* the first pool allocation of this many bytes fails, once; 0 is off */
/* Preemption: at the Nth point (a spin lock let go to PASSIVE_LEVEL, an interlocked operation, an exchange of a
 * cancel routine, an event set) the running thread gives way once. K_PreemptSeen counts every point. */
extern long K_PreemptAt, K_PreemptSeen, K_PreemptTaken;   /* points that could give way; those at which one did */
/* With K_PreemptSuspend the thread that gives way is kept from running until the test resumes it (K_Suspended
 * is that thread, while it is kept): the rest of the test runs as far as it can in the meantime. */
extern int K_PreemptSuspend;
extern KT *K_Suspended;
/* When set, only this thread's points count and give way. */
extern KT *K_PreemptThread;
void K_Resume(KT *thread);

/* Drivers, devices and IRPs. */
PDRIVER_OBJECT K_NewDriver(void);
void K_DestroyDriver(PDRIVER_OBJECT driver);
PDEVICE_OBJECT K_NewPdo(PDRIVER_OBJECT driver);
void K_FreeDevices(void);
PIRP K_NewIrp(void);
void K_FreeIrp(PIRP irp);
/* The caller's side of a send: the next location has been filled in by the caller. */
NTSTATUS K_Send(PDEVICE_OBJECT device, PIRP irp);
/* The I/O manager's cancel of an IRP: Cancel set, the cancel routine taken and called with the cancel lock held. */
void K_CancelIrp(PIRP irp);
extern void (*K_OnTopComplete)(PIRP irp);
/* Power: the calls of PoStartNextPowerIrp and PoSetPowerState, and the thread of the last PoSetPowerState. */
extern int K_PoStartNext, K_PoSetState;
extern KT *K_PoSetStateBy;
/* A sequence shared by the kernel and the test, so that events can be put in order: K_Seq is taken by ++K_Seq,
 * and K_PoSetStateSeq is its value at the last PoSetPowerState. */
extern long K_Seq, K_PoSetStateSeq;

/* What the image has not given back. */
long K_PoolLive(void);
ULONG K_PoolTag(PVOID allocation);
void K_PoolDump(void);
long K_MdlLive(void), K_MdlLocked(void), K_MdlMapped(void), K_WorkItemsLive(void), K_InterfacesOn(void), K_InterfacesLive(void);
extern int K_DbgPrints;
extern char K_DbgLast[200];
long K_SpinLocksHeld(void);

#endif
