/* Host test of WINWDM.386's side of the log that survives a hang
 * (kernel/vxd_hang.c, with wkhang.c, wklog.c and the real scheduler; design
 * record 0198, sections 4.1, 4.2 and 7): who writes for a call into a hosted
 * driver, what is waited for and what is not.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE
#include "vxd_host.h"
#include "wk_hang.h"
/* The scheduler test's platform, objects and contexts; its own main unused. */
#define WkPlatDebug schedDebug
#define main schedMain
#include "vmm_sched_test.c"
#undef main
#undef WkPlatDebug

/* The private timers' names, which these cases do not use. */
NTSTATUS WkNameForObject(POBJECT_ATTRIBUTES attributes, PUNICODE_STRING name, UCHAR *kind, PVOID *object)
{
    (void)attributes; (void)name; (void)kind; (void)object;
    return STATUS_INVALID_PARAMETER;
}
NTSTATUS WkNameInsert(PCUNICODE_STRING name, UCHAR kind, PVOID object)
{
    (void)name; (void)kind; (void)object;
    return STATUS_INVALID_PARAMETER;
}
BOOLEAN WkNameRemove(PCUNICODE_STRING name, UCHAR kind) { (void)name; (void)kind; return FALSE; }
NTSTATUS WkObjectSetSecurity(PVOID object, const void *descriptor)
{
    (void)object; (void)descriptor;
    return STATUS_INVALID_PARAMETER;
}

#define ID "0123456789ABCDEF"
#define PUMP 1                         /* the VMM thread of the cases */
#define LOG 50                         /* the log's own */

static unsigned char disk[WK_HANG_FILE_BYTES];
static int calls, writes, failWrites, mayWrite = 1, wakes, threadFails, threadStarts;
static ULONG_PTR writer;               /* the VMM thread of the last write */
static int writerInPass;
static void (*duringWrite)(void), (*duringMay)(void);
static VOID (*logServe)(VOID);

VOID WkPlatDebug(PCSTR text) { WkLogWrite(text); }
BOOLEAN WkPlatHangThreadStart(VOID (*serve)(VOID))
{
    ++threadStarts;
    if (threadFails) return FALSE;
    logServe = serve;
    return TRUE;
}
VOID WkPlatHangThreadWake(VOID) { ++wakes; }

static unsigned long ms(void) { return 1; }
static unsigned long disable(void) { return WkPlatDisable(); }
static void restore(unsigned long token) { WkPlatRestore((ULONG)token); }
/* As vxd_plat.c's hangMayWrite. */
static int may(void)
{
    void (*hook)(void) = duringMay;
    duringMay = NULL;
    if (hook) hook();
    return mayWrite && !masked && WkIrql == PASSIVE_LEVEL && !WkSchedPassHere();
}
static const char *dir(void) { return "C:\\"; }
static int fs(void) { return 1; }
static void say(const char *text) { WkPlatDebug(text); }
static unsigned long WK_CDECL file(WK_FILE_CALL *call)
{
    ++calls;
    CHECK(!masked && !WkSchedPassHere());
    if (call->Eax == 0xD800) call->Eax = sizeof(disk);
    else if (call->Eax == 0xD600) {
        memcpy((void *)call->Esi, disk + call->Edx, call->Ecx);
        call->Eax = call->Ecx;
    } else if (call->Eax == 0xD601) {
        void (*hook)(void) = duringWrite;
        ++writes;
        writer = vmmThread;
        writerInPass = WkSchedInPass();
        duringWrite = NULL;
        if (hook) hook();
        vmmThread = writer;
        if (failWrites) return 1;
        memcpy(disk + call->Edx, (void *)call->Esi, call->Ecx);
        call->Eax = call->Ecx;
    } else call->Eax = 1;
    return 0;
}

static int volumeFlushes, flushRefused;
static ULONG flushedVolume, flushFlags;
ULONG WK_CDECL WkIfsVolFlush(ULONG volume, ULONG flags)
{
    CHECK(!masked && !WkSchedPassHere() && WkIrql == PASSIVE_LEVEL && !WkFpuDepth);
    ++volumeFlushes;
    flushedVolume = volume;
    flushFlags = flags;
    return flushRefused ? 21 : 0;
}

/* The file worker, as the caller that waits for the PnP thread sees it. */
static BOOLEAN workerOwes, callerYields, workerNative;
BOOLEAN WkFileCallerBlocks(VOID) { return workerOwes; }
BOOLEAN WkFileCallerYields(VOID) { return callerYields; }
BOOLEAN WkFileNativeBusy(VOID) { return workerNative; }

static const WK_LOG_ENV logEnv = { ms, disable, restore };
static const WK_HANG_ENV hangEnv = { disable, restore, may, dir, fs, say, file, WkHangVxdWake, WkHangVxdSettled, WkHangVxdFlush };

static void fresh(void)
{
    unsigned long i;
    wkHangMakeFirst(disk, ID);
    for (i = 1; i < WK_HANG_SECTORS; ++i) wkHangMakeSector(disk + i * WK_HANG_SECTOR, ID, 0, 0, 0);
    CHECK(wkHangIdValid(ID) && !wkHangSame(disk, disk + WK_HANG_SECTOR));
    WkLogInit(&logEnv);
    WkHangStart(&hangEnv, ID);
    WkHangVxdReady();
    calls = writes = failWrites = wakes = 0;
    duringWrite = NULL;
    workerOwes = callerYields = workerNative = FALSE;
    vmmThread = PUMP;
}

static int onDisk(const char *text)
{
    unsigned long i;
    for (i = 1; i < WK_HANG_SECTORS; ++i)
        if (memmem(disk + i * WK_HANG_SECTOR, WK_HANG_SECTOR, text, strlen(text))) return 1;
    return 0;
}

static int inRing(const char *text)
{
    static char ring[WK_LOG_RING_BYTES + 1];
    unsigned long total;
    ring[WkLogRead(0, ring, WK_LOG_RING_BYTES, &total)] = 0;
    return strstr(ring, text) != NULL;
}

#define BEFORE "stack 3: before START_DEVICE\r\n"
#define AFTER  "stack 3: after START_DEVICE 00000000\r\n"
#define NOT    "stack 3: START_DEVICE called, its line was not on the disk\r\n"

/* A hosted driver's start, as vxd_pnp.c makes it. */
static int entered, ended, saved;
static VOID NTAPI caller(PVOID context)
{
    (void)context;
    WkHangCallBegin("START_DEVICE", 3, NULL);
    ++entered;
    saved = onDisk(BEFORE);
    WkHangCallEnd("START_DEVICE", 3, NULL, STATUS_SUCCESS);
    ++ended;
}

static void start(void)
{
    PVOID thread;
    entered = ended = saved = 0;
    CHECK(NT_SUCCESS(WkSchedCreateThread(caller, NULL, &thread)));
    WkObjectDereference(thread);
}

static void event(void) { vmmThread = PUMP; WkSchedPassFromEvent(); }
static void logThread(void) { ULONG_PTR was = vmmThread; vmmThread = LOG; logServe(); vmmThread = was; }

static int prepared;
static PCSTR prepare(void) { ++prepared; return "HDA.SYS"; }

static void off(void)
{
    WkLogInit(&logEnv);
    WkHangVxdReady();
    WkHangVxdKernel32();
    CHECK(!WkSchedLogServe && !threadStarts);
    start();
    event();
    CHECK(ended == 1 && !calls && !inRing("START_DEVICE"));
    WkHangCallBegin("AddDevice", 1, prepare());
    WkHangCallEnd("AddDevice", 1, prepare(), STATUS_SUCCESS);
    WkHangPoint(prepare());
    CHECK(!prepared && !inRing("AddDevice"));
    {
        WK_SCHED_PUMP pump;
        WkSchedPumpEnter(&pump);
        CHECK(!pump.Thread && !WkSchedPumpHere());
        WkSchedPumpLeave(&pump);
    }
}

/* An event's pass before Kernel32_Initialized, or with no thread to be had. */
static void noThread(void)
{
    int round;
    for (round = 0; round < 2; ++round) {
        fresh();
        if (round) {
            threadFails = 1;
            WkHangVxdKernel32();
            threadFails = 0;
            CHECK(inRing("no thread of its own"));
        }
        start();
        event();
        CHECK(ended == 1 && !saved && !writes && !wakes);
        CHECK(inRing(BEFORE) && inRing(NOT) && inRing(AFTER));
        /* It reaches the file at the next write. */
        WkHangPoint("next\r\n");
        CHECK(writes == 1 && onDisk(BEFORE) && onDisk(NOT));
    }
}

static void eventPass(void)
{
    fresh();
    start();
    event();
    CHECK(!entered && !writes && wakes == 1);
    event();
    CHECK(!entered);
    logThread();
    CHECK(writes == 1 && writer == LOG && !writerInPass && onDisk(BEFORE));
    CHECK(!entered);                   /* only in a pass again */
    event();
    CHECK(entered == 1 && saved && !ended && wakes == 2);
    logThread();
    event();
    CHECK(ended == 1 && onDisk(AFTER) && !inRing("not on the disk"));
    logThread();
    CHECK(writes == 2);                /* nothing asked for: nothing written */
}

/* A pass of the caller's: one that wrote first runs no thread, so once more
 * (record 0198, section 4.2). */
static void passOn(void)
{
    int before = writes;
    WkSchedPass();
    if (writes != before) WkSchedPass();
}

static void pumpedByWriter(void)
{
    WK_SCHED_PUMP pump, older;
    fresh();
    start();
    WkSchedPumpEnter(&pump);
    CHECK(WkSchedPumpHere());
    passOn();
    CHECK(!entered && !writes);
    passOn();
    CHECK(writes == 1 && writer == PUMP && !writerInPass && entered == 1 && saved);
    passOn();
    CHECK(ended == 1 && writes == 2 && onDisk(AFTER) && !inRing("not on the disk"));
    /* Not above PASSIVE_LEVEL. */
    mayWrite = 0;
    WkHangPoint("asked for\r\n");
    mayWrite = 1;
    WkIrql = APC_LEVEL;
    passOn();
    WkIrql = PASSIVE_LEVEL;
    CHECK(writes == 2);
    passOn();
    CHECK(writes == 3);
    fresh();
    /* Another VMM thread is no writer, and leaves in any order. */
    vmmThread = 7;
    CHECK(!WkSchedPumpHere());
    WkSchedPumpEnter(&older);
    vmmThread = PUMP;
    WkSchedPumpLeave(&pump);
    CHECK(!WkSchedPumpHere());
    vmmThread = 7;
    CHECK(WkSchedPumpHere());
    WkSchedPumpLeave(&older);
    CHECK(!WkSchedPumpHere());
    vmmThread = PUMP;
}

/* The gateway's loop, or a wait made outside a hosted thread. */
static void pumpedByOther(void)
{
    ULONG at = clockMs;
    fresh();
    start();
    passOn();
    CHECK(ended == 1 && !saved && !writes && clockMs == at);
    CHECK(inRing(BEFORE) && inRing(NOT) && inRing(AFTER));
    passOn();                     /* asked for by now: still no writer */
    CHECK(!writes);
}

static void twoSeconds(void)
{
    fresh();
    start();
    event();
    clockMs += 1990;
    event();
    CHECK(!entered);
    clockMs += 20;
    event();
    CHECK(entered == 1 && !saved && inRing(NOT) && !writes);
    clockMs += 2010;
    event();
    CHECK(ended == 1);
}

static void whileWriting(void)
{
    clockMs += 10000;
    event();
    CHECK(!entered);
    clockMs += 10000;
    event();
    CHECK(!entered && !inRing(NOT));
}

static void writerAtWork(void)
{
    fresh();
    start();
    event();
    duringWrite = whileWriting;
    logThread();
    event();
    CHECK(entered == 1 && saved && !inRing(NOT));
    logThread();
    event();
    CHECK(ended == 1);
}

static void failsAndStops(void)
{
    ULONG at = clockMs;
    fresh();
    failWrites = 1;
    start();
    event();
    logThread();
    event();
    CHECK(entered == 1 && !saved && inRing(NOT) && clockMs == at);
    failWrites = 0;
    logThread();
    event();
    CHECK(ended == 1);

    fresh();
    start();
    event();
    WkHangStop();
    event();
    CHECK(ended == 1 && !saved && inRing(NOT) && !writes && clockMs == at);
}

/* A line asked for while a write is refused: a newer asking, tried once. */
static void startInside(void)
{
    start();
    event();
    CHECK(!entered && wakes == 2);
}
static void refusedMeanwhile(void)
{
    int i;
    fresh();
    failWrites = 1;
    WkHangPoint("point\r\n");
    CHECK(writes == 1 && wakes == 1);
    for (i = 0; i < 4; ++i) logThread();
    CHECK(writes == 1);                /* the point's own wake: nothing newer */

    fresh();
    failWrites = 1;
    duringWrite = startInside;
    WkHangPoint("point\r\n");
    CHECK(writes == 1 && wakes == 3);  /* the thread told again of the newer line */
    failWrites = 0;
    logThread();
    CHECK(writes == 2 && onDisk(BEFORE));
    event();
    logThread();
    event();
    CHECK(entered == 1 && ended == 1);
}

/* The log's thread inside a write that cannot end while a caller pumps: the
 * loop waits for the very call that would wait for the writer. */
static WK_HANG_WAIT asked;
static void pumpedAsk(void)
{
    WK_SCHED_PUMP pump;
    ULONG at = clockMs;
    vmmThread = PUMP;
    start();
    WkSchedPumpEnter(&pump);
    passOn();
    CHECK(ended == 1 && !saved && inRing(NOT) && clockMs == at && writes == 1);
    WkSchedPumpLeave(&pump);
}
/* The call asked before the writer or the loop began. */
static void pumpedLater(void)
{
    WK_SCHED_PUMP pump;
    vmmThread = PUMP;
    WkSchedPumpEnter(&pump);
    passOn();
    CHECK(!entered);
    clockMs += 2010;
    passOn();
    CHECK(ended == 1 && !saved && inRing(NOT) && writes == 1);
    WkSchedPumpLeave(&pump);
}
/* An event's pass before the loop's own at the time-out; no writer's loop. */
static void eventBetween(void)
{
    vmmThread = PUMP;
    passOn();
    CHECK(!entered);
    clockMs += 2010;
    event();
    CHECK(entered == 1 && !saved && inRing(NOT));
    passOn();                     /* the answer's line: an asking of its own */
    clockMs += 2010;
    event();
    CHECK(ended == 1 && writes == 1);
}
/* The loop's caller blocked in its own write: an event's pass still waits. */
static void ownWrite(void)
{
    clockMs += 5000;
    event();
    CHECK(!entered && !inRing(NOT));
}
static void heldClaim(void)
{
    WK_SCHED_PUMP pump;

    fresh();
    WkHangAskFor(&asked, "asked\r\n");
    duringWrite = pumpedAsk;
    logThread();
    CHECK(ended == 1);
    WkHangForget(&asked);

    fresh();
    start();
    event();
    duringWrite = pumpedLater;
    logThread();
    CHECK(ended == 1);

    /* The claim taken while the loop's pass was blocked in the VMM. */
    fresh();
    start();
    WkSchedPumpEnter(&pump);
    passOn();
    CHECK(!entered && !writes);
    duringWrite = pumpedLater;
    logThread();
    WkSchedPumpLeave(&pump);
    CHECK(ended == 1);

    fresh();
    start();
    event();
    duringWrite = eventBetween;
    logThread();
    CHECK(ended == 1);

    fresh();
    start();
    WkSchedPumpEnter(&pump);
    passOn();
    mayWrite = 0;                      /* woken once in the loop, with no writer */
    WkHangVxdSettled();
    passOn();
    mayWrite = 1;
    CHECK(!entered);
    duringWrite = ownWrite;
    passOn();
    CHECK(writes == 1 && entered == 1 && saved && !inRing(NOT));
    passOn();
    WkSchedPumpLeave(&pump);
    CHECK(ended == 1);
}

/* A caller that blocks for the file worker (record 0021, section 3.5): the
 * log's thread writes meanwhile, not the caller, and a worker that never
 * answers costs the call its 2 seconds. */
static void nativeBegins(void) { workerNative = TRUE; }
static void behindWorker(void)
{
    WK_SCHED_PUMP pump;
    ULONG passes;
    int round;

    fresh();
    workerOwes = callerYields = TRUE;
    start();
    WkSchedPumpEnter(&pump);
    passOn();
    passOn();
    CHECK(!entered && !writes && wakes == 1);
    logThread();
    passOn();
    CHECK(entered == 1 && saved && writes == 1 && writer == LOG);
    workerOwes = FALSE;
    passOn();
    CHECK(ended == 1 && writes == 2 && writer == PUMP && !inRing(NOT));

    workerOwes = TRUE;
    start();
    passOn();
    clockMs += 2010;
    passOn();
    CHECK(entered == 1 && inRing(NOT) && writes == 2);
    clockMs += 2010;
    passOn();
    CHECK(ended == 1);
    WkSchedPumpLeave(&pump);

    /* The worker in a registry call once the caller's write returns: no pass
     * after a write, whatever kind of caller. */
    for (round = 0; round < 2; ++round) {
        fresh();
        callerYields = (BOOLEAN)!round;
        start();
        WkSchedPumpEnter(&pump);
        passOn();
        passes = WkSchedCallerPasses();
        duringWrite = nativeBegins;
        CHECK(!WkSchedPass());
        CHECK(writes == 1 && !entered && WkSchedCallerPasses() == passes);
        workerNative = FALSE;
        passOn();
        passOn();
        WkSchedPumpLeave(&pump);
        CHECK(ended == 1 && !inRing(NOT));
    }
}

/* The caller goes on while the hosted thread waits for its write (it is left
 * after 10 or 30 seconds, or its request is withdrawn): the log's thread
 * writes; when that is closed too, the 2 seconds end the wait. */
static void callerLeft(void)
{
    WK_SCHED_PUMP pump;
    int round;
    for (round = 0; round < 2; ++round) {
        fresh();
        start();
        WkSchedPumpEnter(&pump);
        passOn();
        WkSchedPumpLeave(&pump);
        CHECK(!entered && !writes && wakes == 1);
        if (!round) {
            logThread();
            event();
            CHECK(entered == 1 && saved && writer == LOG);
            logThread();
        } else {
            WkHangVxdKernel32Shutdown();
            event();
            CHECK(!entered);
            clockMs += 2010;
        }
        event();
        CHECK(ended == 1 && inRing(NOT) == round);
    }
}

/* Another VMM thread that runs while the hosted one is blocked in the VMM,
 * on Windows 95 and on 98, whose scheduler does not tell the two apart. */
static VOID NTAPI foreignCaller(PVOID context)
{
    (void)context;
    vmmThread = 7;
    WkHangCallBegin("START_DEVICE", 3, NULL);
    ++entered;
    vmmThread = PUMP;
}
static void foreign(void)
{
    int round;
    for (round = 0; round < 2; ++round) {
        PVOID thread;
        vmmVersion = round ? 0x040A : 0x0400;
        fresh();
        entered = 0;
        CHECK(NT_SUCCESS(WkSchedCreateThread(foreignCaller, NULL, &thread)));
        WkObjectDereference(thread);
        event();
        CHECK(entered == 1 && inRing(NOT) && !writes);
    }
    vmmVersion = 0x0400;
}

/* The flush: the log's own volume, its cache kept; an error refuses the write. */
static void flushCalls(void)
{
    fresh();
    volumeFlushes = 0;
    start();
    event();
    logThread();
    event();
    CHECK(writes == 1 && volumeFlushes == 1 && flushedVolume == 2 && !flushFlags && entered == 1 && saved && !inRing(NOT));
    flushRefused = 1;
    logThread();
    event();
    CHECK(writes == 2 && ended == 1);
    start();
    event();
    logThread();
    event();
    CHECK(entered == 1 && inRing(NOT));
    flushRefused = 0;
    logThread();
    event();
    CHECK(ended == 1);
    CHECK(WkHangVxdFlush("d:\\WIN95\\WINWDM.HNG") && flushedVolume == 3);
}

/* Woken again and again with nothing settled: one deadline for all of it. */
static void oneDeadline(void)
{
    int i;
    fresh();
    start();
    event();
    for (i = 0; i < 3; ++i) {
        clockMs += 600;
        WkHangVxdSettled();
        event();
        CHECK(!entered);
    }
    clockMs += 300;
    event();
    CHECK(entered == 1 && inRing(NOT) && !writes);
    clockMs += 2010;
    event();
    CHECK(ended == 1);
}

/* A driver's timer routine that comes due in the log's wait is not run on
 * the caller's stack there, and is not lost. */
typedef NTSTATUS (*MAKE_TIMER)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, TIMER_TYPE);
typedef NTSTATUS (*ARM_TIMER)(HANDLE, PLARGE_INTEGER, VOID (*)(PVOID, ULONG, LONG), PVOID, BOOLEAN, LONG, PBOOLEAN);
static int timerRuns, runsInCall;
static PVOID timerExport(const char *name)
{
    const WK_EXPORT *e;
    for (e = WkPrivateTimerExports; e->Name && strcmp(e->Name, name); ++e) ;
    return e->Address;
}
static VOID timerRoutine(PVOID context, ULONG low, LONG high)
{
    (void)context; (void)low; (void)high;
    ++timerRuns;
}
static VOID NTAPI timerCaller(PVOID context)
{
    HANDLE timer;
    LARGE_INTEGER due;
    KEVENT never;
    (void)context;
    CHECK(NT_SUCCESS(((MAKE_TIMER)timerExport("ZwCreateTimer"))(&timer, 0x1F0003, NULL, NotificationTimer)));
    due.QuadPart = -100000;            /* 10 ms */
    CHECK(NT_SUCCESS(((ARM_TIMER)timerExport("ZwSetTimer"))(timer, &due, timerRoutine, NULL, FALSE, 0, NULL)));
    WkHangCallBegin("START_DEVICE", 3, NULL);
    ++entered;
    WkHangCallEnd("START_DEVICE", 3, NULL, STATUS_SUCCESS);
    runsInCall = timerRuns;
    ++ended;
    WvKeInitializeEvent(&never, NotificationEvent, FALSE);
    due.QuadPart = -10000;
    WvKeWaitForSingleObject(&never, Executive, KernelMode, FALSE, &due);
}
static void timerInWait(void)
{
    PVOID thread;
    int i;
    fresh();
    entered = ended = 0;
    CHECK(NT_SUCCESS(WkSchedCreateThread(timerCaller, NULL, &thread)));
    WkObjectDereference(thread);
    event();
    clockMs += 20;
    event();
    CHECK(!entered && !timerRuns);
    for (i = 0; i < 2; ++i) { logThread(); event(); }
    CHECK(ended == 1 && !runsInCall && timerRuns == 1);
    clockMs += 10;
    event();
}

static void clearNow(void) { WkLogClear(); }
static void startThenClear(void)
{
    start();
    event();                           /* asks while the write is under way */
    CHECK(!entered);
    WkLogClear();
}

static void lostLines(void)
{
    /* Cleared before the writer copies. */
    fresh();
    start();
    event();
    clearNow();
    WkLogWrite("later\r\n");
    logThread();
    event();
    CHECK(entered == 1 && !saved && inRing(NOT) && onDisk("bytes of the log lost here"));
    logThread();
    event();
    CHECK(ended == 1);

    /* Asked during a write, then cleared: a later write that succeeds does
     * not make it saved. */
    fresh();
    WkLogWrite("first\r\n");
    duringWrite = startThenClear;
    wakes = 0;
    WkHangPoint("point\r\n");
    CHECK(writes == 1 && wakes == 3);  /* the point, the call, and again since it was asked while the write ran */
    event();
    CHECK(!entered);
    logThread();
    event();
    CHECK(writes == 2 && entered == 1 && !saved && inRing(NOT));
    logThread();
    event();
    CHECK(ended == 1);
}

/* A thread that may not switch: the line at once, no wait. */
static VOID NTAPI cannotSwitch(PVOID context)
{
    if (context) WkIrql = APC_LEVEL;
    else ++WkFpuDepth;
    WkHangCallBegin("START_DEVICE", 3, NULL);
    ++entered;
    if (context) WkIrql = PASSIVE_LEVEL;
    else --WkFpuDepth;
}

static void maySwitch(void)
{
    int kind;
    for (kind = 0; kind < 2; ++kind) {
        PVOID thread;
        fresh();
        entered = 0;
        CHECK(NT_SUCCESS(WkSchedCreateThread(cannotSwitch, kind ? &kind : NULL, &thread)));
        WkObjectDereference(thread);
        event();
        CHECK(entered == 1 && inRing(NOT));
    }
}

/* The shutdown's requests with no thread of their own: the pumping caller
 * itself, outside a pass, writes. Any other caller outside one does not. */
static void outside(void)
{
    WK_SCHED_PUMP pump;
    fresh();
    WkSchedPumpEnter(&pump);
    WkHangCallBegin("START_DEVICE", 3, NULL);
    CHECK(writes == 1 && onDisk(BEFORE) && !inRing(NOT));
    WkSchedPumpLeave(&pump);
    WkHangCallBegin("AddDevice", 12, "HDA.SYS");
    CHECK(writes == 1 && inRing("WINWDM: stack 12: before AddDevice HDA.SYS\r\n"));
    WkHangCallEnd("DriverEntry", 0, "HDA.SYS", STATUS_INSUFFICIENT_RESOURCES);
    CHECK(inRing("WINWDM: HDA.SYS: after DriverEntry c000009a\r\n"));
    WkHangCallBegin("WAIT_WAKE", 0, NULL);
    CHECK(inRing("WINWDM: a driver: before WAIT_WAKE\r\n"));
    {
        char name[300];
        memset(name, 'n', sizeof(name) - 1);
        name[sizeof(name) - 1] = 0;
        WkHangCallEnd("AddDevice", 4294967295U, name, STATUS_SUCCESS);
        CHECK(inRing("stack 4294967295: after AddDevice nnnn"));
    }
}

/* Kernel32_Shutdown while a call waits: with the log's thread inside a write
 * that does not return, before it has begun one, just before its claim, and
 * with the pumping caller inside one. */
static ULONG closedAt;
static void closeWhileWriting(void)
{
    WK_SCHED_PUMP pump;
    closedAt = clockMs;
    WkHangVxdKernel32Shutdown();
    event();
    CHECK(ended == 1 && !saved && inRing(NOT) && clockMs == closedAt);
    /* A new call in the shutdown's own loop does not wait for it either. */
    start();
    vmmThread = PUMP;
    WkSchedPumpEnter(&pump);
    passOn();
    WkSchedPumpLeave(&pump);
    CHECK(ended == 1 && clockMs == closedAt && writes == 1);
}
static void closeNow(void) { WkHangVxdKernel32Shutdown(); }
static void closeOverCaller(void)
{
    WkHangVxdKernel32Shutdown();
    clockMs += 5000;
    event();
    CHECK(!entered && !inRing(NOT));
}
static void closing(void)
{
    ULONG at;
    fresh();
    start();
    event();
    duringWrite = closeWhileWriting;
    logThread();
    CHECK(writes == 1);
    WkHangPoint("after it\r\n");
    CHECK(writes == 2 && onDisk("after it"));

    fresh();
    start();
    event();
    at = clockMs;
    WkHangVxdKernel32Shutdown();
    event();
    CHECK(ended == 1 && !saved && inRing(NOT) && clockMs == at && !writes);

    fresh();
    start();
    event();
    duringMay = closeNow;
    logThread();
    CHECK(!writes);
    event();
    CHECK(ended == 1);

    fresh();
    start();
    event();
    duringWrite = closeOverCaller;
    WkHangPoint("point\r\n");
    event();
    CHECK(entered == 1 && saved);
}

/* Kernel32_Shutdown: the thread is not woken or waited for; the shutdown's
 * own loop still writes. */
static void afterShutdown(void)
{
    WK_SCHED_PUMP pump;
    fresh();
    WkHangVxdKernel32Shutdown();
    start();
    event();
    CHECK(ended == 1 && !saved && !wakes && inRing(NOT));
    logThread();
    CHECK(!writes);
    start();
    WkSchedPumpEnter(&pump);
    passOn();
    passOn();
    passOn();
    WkSchedPumpLeave(&pump);
    CHECK(ended == 1 && saved);
}

int main(void)
{
    (void)schedMain;
    CHECK(WkSchedInitialize());
    off();
    noThread();
    WkHangVxdKernel32();
    CHECK(threadStarts == 2 && logServe != NULL);
    WkHangVxdKernel32();
    CHECK(threadStarts == 2);
    eventPass();
    pumpedByWriter();
    pumpedByOther();
    twoSeconds();
    writerAtWork();
    failsAndStops();
    refusedMeanwhile();
    heldClaim();
    behindWorker();
    callerLeft();
    foreign();
    flushCalls();
    oneDeadline();
    timerInWait();
    lostLines();
    maySwitch();
    outside();
    closing();
    afterShutdown();
    printf("vmm_hang_test: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
