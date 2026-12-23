/* WKNPX.SYS: the guest driver of design record 0183, sections 3.5 and 4.4.
 * Hosted on NT 3.1 to 4.0, a system thread DriverEntry makes runs the
 * checks and prints each with DbgPrint:
 *
 *   WKNPX: <what> ok | FAILED
 *   WKNPX: <k> checks, <f> failed
 *
 * Floating point: save, x87 work across waits and restore at PASSIVE_LEVEL,
 * counting the saves restored on another processor; a timer DPC that saves,
 * works and restores at each tick, once over busy threads and once over the
 * idle thread, the first tick that fails printed; a restore that must be refused and the
 * valid one after it. Timer resolution: sets of 10000 and 20000 and two
 * releases from the system thread, at APC_LEVEL and inside a critical
 * region, each answer printed beside the mean of 50 waits of 1 ms.
 * \Device\WkNpx (\DosDevices\WkNpx) takes the same work in a user's thread:
 * IOCTL_WKNPX_FLOAT, IOCTL_WKNPX_TIMER (input: desired, set; output: the
 * answer) and IOCTL_WKNPX_OWNER, the previous owner's case (below). Each is
 * answered STATUS_DEVICE_NOT_READY until the thread's own checks are done,
 * which a request would disturb.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

#define IOCTL_WKNPX_FLOAT CTL_CODE(FILE_DEVICE_UNKNOWN, 0x930, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define IOCTL_WKNPX_TIMER CTL_CODE(FILE_DEVICE_UNKNOWN, 0x931, METHOD_BUFFERED, FILE_ANY_ACCESS)
/* Input: a WKNPX_OWNER_* request; output: for a sample, a WKNPX_SAMPLE_*. */
#define IOCTL_WKNPX_OWNER CTL_CODE(FILE_DEVICE_UNKNOWN, 0x932, METHOD_BUFFERED, FILE_ANY_ACCESS)
#define WKNPX_OWNER_SET 0           /* the calling thread is the previous owner */
#define WKNPX_OWNER_SAMPLE 1        /* a save and a restore in this thread, then the sample */
#define WKNPX_OWNER_SAMPLE_DPC 2    /* the same in a timer DPC that interrupts this thread */
#define WKNPX_SAMPLE_NOT_JUDGED 0
#define WKNPX_SAMPLE_PASSED 1
#define WKNPX_SAMPLE_FAILED 2

static ULONG checks, failed;
static VOID check(int ok, PCSTR what)
{
    ++checks;
    if (!ok) ++failed;
    DbgPrint("WKNPX: %s %s\n", what, ok ? "ok" : "FAILED");
}

/* x87 work: seed + 1 through the coprocessor's stack. */
static ULONG x87Work(ULONG seed)
{
    ULONG result;
    __asm {
        fild seed
        fld1
        faddp st(1), st
        fistp result
    }
    return result;
}

/* A value left on the x87 stack across calls, and taken back plus one. No C
 * code of this driver uses the coprocessor in between. */
static VOID x87Push(ULONG value)
{
    __asm fild value
}

static ULONG x87PopPlusOne(VOID)
{
    ULONG result;
    __asm {
        fld1
        faddp st(1), st
        fistp result
    }
    return result;
}

static ULONG build;
static BOOLEAN servicePack;

/* Where record 0183 serves the routines (a row of the release itself): a
 * refusal there is a failure, elsewhere a reading. */
static BOOLEAN floatExpected(VOID)
{
    return !servicePack && (build == 511 || build == 528 || build == 807 || build == 1057 || build == 1381);
}

static BOOLEAN timerExpected(VOID)
{
    return !servicePack && (build == 807 || build == 1057 || build == 1381);
}

/* NT 4.0's own floating point pair, which a hosted driver gets there, is
 * pageable and keeps no x87 stack (record 0183, section 3.1): it is used by
 * the checks' own thread at PASSIVE_LEVEL alone, never at DISPATCH_LEVEL and
 * never in a program's thread. */
static BOOLEAN hostServes(VOID) { return build < 1381; }

/* NT 4.0 DDK ntddk.h: KeGetCurrentProcessorNumber reads KPCR.Number, fs:[51h]. */
static ULONG processor(VOID)
{
    ULONG number;
    __asm {
        movzx eax, byte ptr fs:[51h]
        mov number, eax
    }
    return number;
}

/* Record 0183, section 3.1: PCR+0x124 and PCR+0x12C, the current and the
 * idle thread; PCR+4, the current thread's area, with Cr0NpxState at +0x6C. */
static PVOID currentThread(VOID)
{
    PVOID thread;
    __asm {
        mov eax, fs:[124h]
        mov thread, eax
    }
    return thread;
}

static PVOID idleThread(VOID)
{
    PVOID thread;
    __asm {
        mov eax, fs:[12ch]
        mov thread, eax
    }
    return thread;
}

static ULONG areaCr0(VOID)
{
    ULONG bits;
    __asm {
        mov eax, fs:[4]
        mov eax, [eax+6ch]
        mov bits, eax
    }
    return bits;
}

static ULONG processorCr0(VOID)
{
    ULONG value;
    __asm {
        mov eax, cr0
        mov value, eax
    }
    return value;
}

static VOID pause(LONG ms)
{
    LARGE_INTEGER delay;
    delay.QuadPart = -(LONGLONG)(10000 * ms);
    KeDelayExecutionThread(KernelMode, FALSE, &delay);
}

/* ------------------------------------------------------------ floating point */

static volatile BOOLEAN stopBusy;
static VOID NTAPI busy(PVOID context)
{
    ULONG v = 1000;
    (void)context;
    while (!stopBusy) v = x87Work(v) - 1;
    PsTerminateSystemThread(STATUS_SUCCESS);
}

#define DPC_TICKS 200
#define SECONDS(n) (-(LONGLONG)10000000 * (n))
static volatile LONG dpcRuns, dpcGood, dpcIdle;
/* The first tick that failed: its number, its step (0 none, 1 the save, 2 the
 * restore, 3 the value), and what it ran over, read before the save. */
static struct {
    LONG Tick, Step;
    NTSTATUS Status;
    ULONG Value, AreaCr0, Cr0;
    PVOID Thread, Idle;
} dpcBad;
static volatile BOOLEAN dpcStop;
static KTIMER tickTimer;
static KDPC tickDpc;
static KEVENT dpcDone;
static VOID tickWork(VOID)
{
    KFLOATING_SAVE save;
    PVOID thread = currentThread(), idle = idleThread();
    ULONG word = areaCr0(), cr0 = processorCr0(), v = 0;
    LONG step = 1;
    NTSTATUS status = KeSaveFloatingPointState(&save);
    if (thread == idle) ++dpcIdle;
    if (NT_SUCCESS(status)) {
        v = x87Work(41);
        status = KeRestoreFloatingPointState(&save);
        step = !NT_SUCCESS(status) ? 2 : v != 42 ? 3 : 0;
    }
    if (!step) ++dpcGood;
    else if (!dpcBad.Step) {
        dpcBad.Tick = dpcRuns;
        dpcBad.Step = step;
        dpcBad.Status = status;
        dpcBad.Value = v;
        dpcBad.AreaCr0 = word;
        dpcBad.Cr0 = cr0;
        dpcBad.Thread = thread;
        dpcBad.Idle = idle;
    }
}

static VOID NTAPI onTick(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    LARGE_INTEGER due;
    (void)dpc; (void)context; (void)a; (void)b;
    if (dpcStop) {                      /* stopped: no coprocessor work any more */
        KeSetEvent(&dpcDone, IO_NO_INCREMENT, FALSE);
        return;
    }
    ++dpcRuns;
    tickWork();
    if (dpcRuns >= DPC_TICKS) {
        KeSetEvent(&dpcDone, IO_NO_INCREMENT, FALSE);
        return;
    }
    due.QuadPart = -1;
    KeSetTimer(&tickTimer, due, &tickDpc);
}

/* The saves in a timer DPC. A run that is late is stopped and waited out,
 * so that nothing counts any more when the counters are read, and fails. A
 * run that never met the thread it is for shows nothing and fails as well.
 * FALSE: a DPC of it may be left, and no other run may follow. */
static BOOLEAN dpcRun(BOOLEAN overIdle)
{
    LARGE_INTEGER due;
    BOOLEAN late;
    dpcRuns = dpcGood = dpcIdle = 0;
    dpcBad.Step = 0;
    dpcStop = FALSE;
    KeInitializeEvent(&dpcDone, NotificationEvent, FALSE);
    KeInitializeTimer(&tickTimer);
    KeInitializeDpc(&tickDpc, onTick, NULL);
    due.QuadPart = -1;
    KeSetTimer(&tickTimer, due, &tickDpc);
    due.QuadPart = SECONDS(10);
    late = (BOOLEAN)(KeWaitForSingleObject(&dpcDone, Executive, KernelMode, FALSE, &due) != STATUS_SUCCESS);
    if (late) {
        dpcStop = TRUE;
        /* Not in the queue: a DPC is queued or running. It, or the one its
         * timer still brings, sees the stop and ends the run. */
        if (!KeCancelTimer(&tickTimer) &&
            KeWaitForSingleObject(&dpcDone, Executive, KernelMode, FALSE, &due) != STATUS_SUCCESS) {
            check(FALSE, "the timer DPC ends when it is stopped");
            return FALSE;
        }
    }
    DbgPrint("WKNPX: DPC saves %ld of %ld, %ld ticks over the idle thread\n", dpcGood, dpcRuns, dpcIdle);
    if (dpcBad.Step)
        DbgPrint("WKNPX: tick %ld failed at the %s: status %lx, value %lu; thread %lx, idle thread %lx, area CR0 word %lx, CR0 %lx\n",
                 dpcBad.Tick, dpcBad.Step == 1 ? "save" : dpcBad.Step == 2 ? "restore" : "value", dpcBad.Status,
                 dpcBad.Value, dpcBad.Thread, dpcBad.Idle, dpcBad.AreaCr0, dpcBad.Cr0);
    check(!late && dpcRuns == DPC_TICKS && dpcGood == DPC_TICKS,
          overIdle ? "save, work and restore in a timer DPC with the idle thread free to run, 200 ticks" :
                     "save, work and restore in a timer DPC with busy threads, 200 ticks");
    if (overIdle) check(dpcIdle > 0, "ticks over the idle thread");
    else check(dpcIdle < dpcRuns, "ticks over a busy thread");
    return TRUE;
}

static NTSTATUS floatOnce(VOID)
{
    KFLOATING_SAVE save;
    NTSTATUS status = KeSaveFloatingPointState(&save);
    ULONG v;
    if (!NT_SUCCESS(status)) return status;
    v = x87Work(6);
    status = KeRestoreFloatingPointState(&save);
    return NT_SUCCESS(status) && v != 7 ? STATUS_UNSUCCESSFUL : status;
}

/* A save inside a save. The outer one is restored whatever the inner does:
 * left, it would take the caller's x87 state with it. */
static VOID nested(VOID)
{
    KFLOATING_SAVE save, inner;
    if (!NT_SUCCESS(KeSaveFloatingPointState(&save))) {
        check(FALSE, "the outer save");
        return;
    }
    if (!NT_SUCCESS(KeSaveFloatingPointState(&inner))) {
        check(FALSE, "the inner save");
        check(NT_SUCCESS(KeRestoreFloatingPointState(&save)), "the outer save restored without the inner");
        return;
    }
    /* NT 4.0's own pair checks no order (record 0183, section 3.1): what
     * must be refused is asked only of the host's. */
    if (hostServes())
        check(!NT_SUCCESS(KeRestoreFloatingPointState(&save)), "an older save restored before a newer one is refused");
    check(NT_SUCCESS(KeRestoreFloatingPointState(&inner)), "the newer one restores");
    check(NT_SUCCESS(KeRestoreFloatingPointState(&save)), "then the older one");
    if (hostServes()) check(!NT_SUCCESS(KeRestoreFloatingPointState(&save)), "a second restore is refused");
}

static VOID startBusy(PCSTR what)
{
    HANDLE handle;
    NTSTATUS status = PsCreateSystemThread(&handle, THREAD_ALL_ACCESS, NULL, NULL, NULL, busy, NULL);
    check(NT_SUCCESS(status), what);
    if (NT_SUCCESS(status)) ZwClose(handle);
}

static VOID floatingPoint(VOID)
{
    KFLOATING_SAVE save;
    NTSTATUS status;
    ULONG i, moved = 0, good = 0, own;
    status = KeSaveFloatingPointState(&save);
    DbgPrint("WKNPX: KeSaveFloatingPointState %x\n", status);
    if (!NT_SUCCESS(status)) {
        check(!floatExpected() && status == (NTSTATUS)0xc000014aL, "refused only where no row of the release serves it");
        return;
    }
    check(NT_SUCCESS(KeRestoreFloatingPointState(&save)), "first round trip");
    x87Push(99);                        /* the caller's own state across everything below */
    stopBusy = FALSE;
    startBusy("a thread that keeps the other processor busy");
    for (i = 0; i < 1000; ++i) {
        ULONG at, v;
        if (!NT_SUCCESS(KeSaveFloatingPointState(&save))) break;
        at = processor();
        x87Push(i);                     /* live on the x87 stack across the wait */
        pause(1);
        v = x87PopPlusOne();
        v = x87Work(v);
        if (processor() != at) ++moved;
        if (NT_SUCCESS(KeRestoreFloatingPointState(&save)) && v == i + 2) ++good;
    }
    check(good == 1000, "1000 saves with work across waits at PASSIVE_LEVEL");
    DbgPrint("WKNPX: saves restored on another processor: %lu\n", moved);
    nested();
    if (hostServes()) {
        BOOLEAN ended;
        startBusy("a second one, so that no processor of two is idle");
        ended = dpcRun(FALSE);
        stopBusy = TRUE;
        if (ended) dpcRun(TRUE);
    } else DbgPrint("WKNPX: no saves in a DPC: the kernel's own pair is pageable\n");
    stopBusy = TRUE;
    own = x87PopPlusOne();
    /* NT 4.0's own routines keep only the control, status and error words
     * (record 0183, section 3.1): a reading there, a check where the host serves. */
    if (hostServes()) check(own == 100, "the caller's own x87 stack kept across every save and restore");
    else DbgPrint("WKNPX: the caller's own x87 stack after the kernel's own routines: %lu\n", own);
}

/* ------------------------------------------------------------ the previous owner */

/* Record 0183, section 3.5. The offsets are the record's, section 3.1: the
 * current thread, the current thread's area and PRCB.NpxThread. */
static PVOID ownerThread, sampleThread;
static volatile LONG sampleResult;
static KTIMER sampleTimer;
static KDPC sampleDpc;
static KEVENT sampleGate, sampleDone;   /* one request at a time; the DPC has ended */
#define SAMPLE_PENDING (-1)

/* At DISPATCH_LEVEL, so that no switch comes between the restore and the
 * sample: what a program's own fwait would meet is judged here, since the
 * guarantee ends with the thread's next switch (section 3.2). Judged only
 * where the other thread still owns the live registers and this thread has
 * no exception of its own pending. CR0 is judged before the fwait runs, so
 * a wrong one is a failed sample and no exception in the kernel. */
static LONG ownerSample(VOID)
{
    KFLOATING_SAVE save;
    PVOID owner, after;
    ULONG state, flags;
    PUCHAR area;
    LONG result = WKNPX_SAMPLE_NOT_JUDGED;
    if (!ownerThread || !hostServes() || !NT_SUCCESS(KeSaveFloatingPointState(&save))) return result;
    if (!NT_SUCCESS(KeRestoreFloatingPointState(&save))) return WKNPX_SAMPLE_FAILED;
    __asm {
        pushfd
        pop eax
        mov flags, eax
        cli
        mov eax, fs:[2dch]
        mov owner, eax
        mov eax, fs:[4]
        mov area, eax
        mov eax, cr0
        mov state, eax
    }
    if (owner == ownerThread && owner != currentThread() && !(area[4] & 0x80)) {
        if ((state & 0x0e) != 0x0a) result = WKNPX_SAMPLE_FAILED;      /* TS and MP, not EM */
        else {
            __asm {
                fwait
                mov eax, fs:[2dch]
                mov after, eax
            }
            /* Trap 07 has put the other thread's state in its own area. */
            result = after != ownerThread ? WKNPX_SAMPLE_PASSED : WKNPX_SAMPLE_FAILED;
        }
    }
    __asm {
        mov eax, flags
        push eax
        popfd
    }
    return result;
}

static VOID NTAPI onSample(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    (void)dpc; (void)context; (void)a; (void)b;
    sampleResult = currentThread() == sampleThread ? ownerSample() : WKNPX_SAMPLE_NOT_JUDGED;
    KeSetEvent(&sampleDone, IO_NO_INCREMENT, FALSE);    /* nothing of the request after this */
}

/* The sample in a DPC. ended: no DPC of it is left. */
static NTSTATUS sampleInDpc(PLONG result, PBOOLEAN ended)
{
    LARGE_INTEGER due, start, now;
    BOOLEAN late;
    *ended = TRUE;
    KeInitializeEvent(&sampleDone, NotificationEvent, FALSE);
    sampleResult = SAMPLE_PENDING;
    sampleThread = currentThread();
    due.QuadPart = -1;
    KeQuerySystemTime(&start);
    KeSetTimer(&sampleTimer, due, &sampleDpc);
    /* This thread runs until the DPC has: a wait would give it another
     * thread to interrupt. A clock set back ends it as a second does. */
    do KeQuerySystemTime(&now);
    while (sampleResult == SAMPLE_PENDING && now.QuadPart >= start.QuadPart && now.QuadPart - start.QuadPart < -SECONDS(1));
    /* A result there when the wait ends is taken (record 0183, section 3.5). */
    late = (BOOLEAN)(sampleResult == SAMPLE_PENDING);
    if (late && KeCancelTimer(&sampleTimer)) return STATUS_IO_TIMEOUT;
    due.QuadPart = SECONDS(5);
    if (KeWaitForSingleObject(&sampleDone, Executive, KernelMode, FALSE, &due) != STATUS_SUCCESS) {
        *ended = FALSE;
        return STATUS_IO_TIMEOUT;
    }
    if (late) return STATUS_IO_TIMEOUT;     /* its DPC came, but after the wait */
    *result = sampleResult;
    return STATUS_SUCCESS;
}

/* One request at a time. After one whose DPC never ended the gate stays
 * shut, so that a late DPC finds no other request. */
static NTSTATUS ownerRequest(ULONG request, PLONG result)
{
    KIRQL old;
    LARGE_INTEGER wait;
    BOOLEAN ended = TRUE;
    NTSTATUS status = STATUS_SUCCESS;
    *result = WKNPX_SAMPLE_NOT_JUDGED;
    if (!hostServes()) return STATUS_SUCCESS;
    wait.QuadPart = SECONDS(2);
    if (KeWaitForSingleObject(&sampleGate, Executive, KernelMode, FALSE, &wait) != STATUS_SUCCESS) return STATUS_DEVICE_BUSY;
    if (request == WKNPX_OWNER_SET) ownerThread = currentThread();
    else if (request == WKNPX_OWNER_SAMPLE) {
        KeRaiseIrql(DISPATCH_LEVEL, &old);
        *result = ownerSample();
        KeLowerIrql(old);
    } else status = sampleInDpc(result, &ended);
    if (ended) KeSetEvent(&sampleGate, IO_NO_INCREMENT, FALSE);
    return status;
}

/* ------------------------------------------------------------ timer resolution */

static ULONG meanWait(VOID)
{
    LARGE_INTEGER before, after;
    ULONG i;
    KeQuerySystemTime(&before);
    for (i = 0; i < 50; ++i) pause(1);
    KeQuerySystemTime(&after);
    return (ULONG)(after.LowPart - before.LowPart) / 50;
}

static ULONG resolution(ULONG desired, BOOLEAN set, PCSTR how)
{
    ULONG answer = ExSetTimerResolution(desired, set);
    DbgPrint("WKNPX: ExSetTimerResolution(%lu, %d) %s: %lu, mean wait of 1 ms %lu\n", desired, set, how, answer,
             meanWait());
    return answer;
}

typedef VOID (NTAPI *REGION)(VOID);
typedef PVOID (NTAPI *ROUTINE_ADDRESS)(PUNICODE_STRING);

static VOID timerResolution(VOID)
{
    ULONG period = KeQueryTimeIncrement(), a, b, c, d;
    KIRQL old;
    UNICODE_STRING name;
    REGION enter, leave;
    DbgPrint("WKNPX: clock period %lu, mean wait of 1 ms %lu\n", period, meanWait());
    a = resolution(10000, TRUE, "thread");
    if (timerExpected()) check(a < period, "a set of 1 ms makes the clock finer");
    else DbgPrint("WKNPX: the clock's period is the answer here: %s\n", a == period ? "yes" : "no");
    b = resolution(20000, TRUE, "thread");
    check(b == a, "a coarser set keeps the finer answer");
    c = resolution(0, FALSE, "thread");
    check(c == a, "nothing raised while a request stays");
    d = resolution(0, FALSE, "thread");
    check(d >= a, "the last release");
    KeRaiseIrql(APC_LEVEL, &old);
    a = ExSetTimerResolution(10000, TRUE);
    KeLowerIrql(old);
    if (timerExpected()) check(a < period, "a set at APC_LEVEL makes the clock finer");
    KeRaiseIrql(APC_LEVEL, &old);
    b = ExSetTimerResolution(0, FALSE);
    KeLowerIrql(old);
    DbgPrint("WKNPX: at APC_LEVEL: %lu then %lu\n", a, b);
    check(b == d, "the same end state after APC_LEVEL");
    /* NT 3.1 exports no KeEnterCriticalRegion: looked up, not imported. */
    RtlInitUnicodeString(&name, L"KeEnterCriticalRegion");
    enter = (REGION)MmGetSystemRoutineAddress(&name);
    RtlInitUnicodeString(&name, L"KeLeaveCriticalRegion");
    leave = (REGION)MmGetSystemRoutineAddress(&name);
    if (enter && leave) {
        enter();
        a = ExSetTimerResolution(10000, TRUE);
        leave();
        if (timerExpected()) check(a < period, "a set inside a critical region makes the clock finer");
        enter();
        b = ExSetTimerResolution(0, FALSE);
        leave();
        DbgPrint("WKNPX: in a critical region: %lu then %lu\n", a, b);
        check(b == d, "the same end state after a critical region");
    } else check(build < 807, "no critical region only on NT 3.1");
}

/* ------------------------------------------------------------ the device */

static volatile BOOLEAN checksDone;     /* set by the checks' thread at its end */

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    NTSTATUS status = STATUS_SUCCESS;
    (void)device;
    irp->IoStatus.Information = 0;
    if (s->MajorFunction == IRP_MJ_DEVICE_CONTROL && !checksDone) status = STATUS_DEVICE_NOT_READY;
    else if (s->MajorFunction == IRP_MJ_DEVICE_CONTROL) {
        LONG result;
        PULONG buffer = irp->AssociatedIrp.SystemBuffer;
        switch (s->Parameters.DeviceIoControl.IoControlCode) {
        case IOCTL_WKNPX_FLOAT:
            status = hostServes() ? floatOnce() : STATUS_NOT_SUPPORTED;
            break;
        case IOCTL_WKNPX_TIMER:
            if (s->Parameters.DeviceIoControl.InputBufferLength < 8 ||
                s->Parameters.DeviceIoControl.OutputBufferLength < 4) {
                status = STATUS_INVALID_PARAMETER;
                break;
            }
            buffer[0] = ExSetTimerResolution(buffer[0], (BOOLEAN)(buffer[1] != 0));
            irp->IoStatus.Information = 4;
            break;
        case IOCTL_WKNPX_OWNER:
            if (s->Parameters.DeviceIoControl.InputBufferLength < 4 ||
                s->Parameters.DeviceIoControl.OutputBufferLength < 4 || buffer[0] > WKNPX_OWNER_SAMPLE_DPC) {
                status = STATUS_INVALID_PARAMETER;
                break;
            }
            status = ownerRequest(buffer[0], &result);
            if (!NT_SUCCESS(status)) break;
            buffer[0] = (ULONG)result;
            irp->IoStatus.Information = 4;
            break;
        default:
            status = STATUS_INVALID_DEVICE_REQUEST;
        }
    }
    irp->IoStatus.Status = status;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static VOID readVersion(VOID)
{
    ULONG major, minor;
    WCHAR text[64];
    UNICODE_STRING csd;
    csd.Buffer = text;
    csd.Length = 0;
    csd.MaximumLength = sizeof(text);
    PsGetVersion(&major, &minor, &build, &csd);
    servicePack = csd.Length != 0;
    DbgPrint("WKNPX: NT %lu.%lu build %lu%s\n", major, minor, build, servicePack ? ", a service pack" : "");
}

static VOID NTAPI worker(PVOID context)
{
    (void)context;
    floatingPoint();
    timerResolution();
    DbgPrint("WKNPX: %lu checks, %lu failed\n", checks, failed);
    checksDone = TRUE;
    PsTerminateSystemThread(STATUS_SUCCESS);
}

/* The checks need the device and the thread: without either the load fails
 * and nothing of it stays. The thread is made last, since nothing can take
 * a running one back. */
NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    UNICODE_STRING name, link;
    PDEVICE_OBJECT device;
    HANDLE handle;
    NTSTATUS status;
    ULONG i;
    (void)registry;
    readVersion();
    KeInitializeEvent(&sampleGate, SynchronizationEvent, TRUE);
    KeInitializeTimer(&sampleTimer);
    KeInitializeDpc(&sampleDpc, onSample, NULL);
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) driver->MajorFunction[i] = dispatch;
    RtlInitUnicodeString(&name, L"\\Device\\WkNpx");
    RtlInitUnicodeString(&link, L"\\DosDevices\\WkNpx");
    status = IoCreateDevice(driver, 0, &name, FILE_DEVICE_UNKNOWN, 0, FALSE, &device);
    if (!NT_SUCCESS(status)) {
        DbgPrint("WKNPX: no device (%x)\n", status);
        return status;
    }
    status = IoCreateSymbolicLink(&link, &name);
    if (!NT_SUCCESS(status)) {
        DbgPrint("WKNPX: no link (%x)\n", status);
        IoDeleteDevice(device);
        return status;
    }
    status = PsCreateSystemThread(&handle, THREAD_ALL_ACCESS, NULL, NULL, NULL, worker, NULL);
    if (!NT_SUCCESS(status)) {
        DbgPrint("WKNPX: no thread (%x)\n", status);
        IoDeleteSymbolicLink(&link);
        IoDeleteDevice(device);
        return status;
    }
    ZwClose(handle);
    /* The host calls this routine itself, so no I/O manager clears the flag
     * after it, and until it is clear the device cannot be opened. */
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}
