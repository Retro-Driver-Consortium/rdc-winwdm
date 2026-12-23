/* WKFP95.SYS and its variants: the guest drivers of design record 0184,
 * sections 7.4 and 7.5, on the VMM backend (Windows 95, and Windows 3.x with
 * the QA image). A legacy driver for QEMU's edu device in PCI slot 5; a
 * system thread DriverEntry makes runs the work and writes each line to the
 * debug port and DbgPrint:
 *
 *   WKFP95: <what> ok | FAILED
 *   WKFP95: <name> <value>          (the counters, every 10 s and at the end)
 *   WKFP95: <k> checks, <f> failed
 *
 * WKFP95 (no define): a 1 ms periodic timer's DPC saves, nests a second
 * save, loads its own x87 and MMX values, raises the edu interrupt and spins
 * with the pairs open until its ISR has run, checks its values, restores
 * both; for the record's ten minutes (the service key's DWORD Seconds
 * overrides). Counted: saves with TS set and clear (CR0 read before each
 * save), saves with ES set in the live status word (read only when TS is
 * clear), pairs an ISR ran inside, value mismatches; one pair in 1024 is
 * held open for 30 ms, and whether the 10 ms tick count advances meanwhile
 * is read, not judged. Also: a save at PASSIVE_LEVEL and one at DIRQL refused,
 * a restore of a refused save refused, and an MDL locked and mapped before
 * a save unlocked inside it.
 * WKTR95 (WK_FP95_TIMER; needs the WDM 1.20 opt-in on Windows 95): 200
 * samples each of a 2 ms KeSetTimer to its DPC and a 2 ms
 * KeDelayExecutionThread, before ExSetTimerResolution(10000, TRUE), after
 * it and after the release, the answers and the medians printed.
 * WKFPLOW (WK_FP95_STOP=1): lowers IRQL inside a pair and waits; the system
 * must stop with E7h, parameter 1 0x100. WKFPTS (WK_FP95_STOP=2): sets
 * CR0.TS inside a pair; the system must stop with E7h, 0x104, kind 3.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "../kernel/wkcc.h"

#define EDU_PCI_ID 0x11e81234UL
#define EDU_SLOT_SELECT 0x80002800UL
#define ILLEGAL_FLOAT ((NTSTATUS)0xc000014aL)

static ULONG checks, failed;
#if !defined(WK_FP95_TIMER)
static PULONG registers;
static PKINTERRUPT interrupt;
static volatile ULONG isrCount, inPair, isrInPair;
#endif

static VOID say(PCSTR text)
{
    while (*text) WkCcOutByte(0xe9, (UCHAR)*text++);
}

static VOID number(PCSTR name, ULONG value)
{
    char line[96];
    const char *digits = "0123456789";
    char text[12];
    int i = 11, n = 0;
    text[i] = 0;
    do { text[--i] = digits[value % 10]; value /= 10; } while (value);
    while (*name && n < 60) line[n++] = *name++;
    line[n++] = ' ';
    while (text[i]) line[n++] = text[i++];
    line[n++] = '\n';
    line[n] = 0;
    say("WKFP95: ");
    say(line);
    DbgPrint("WKFP95: %s", line);
}

static VOID check(int ok, PCSTR what)
{
    ++checks;
    if (!ok) ++failed;
    say("WKFP95: ");
    say(what);
    say(ok ? " ok\n" : " FAILED\n");
    DbgPrint("WKFP95: %s %s\n", what, ok ? "ok" : "FAILED");
}

/* CPUID leaf 1's EDX; the processors these systems are read on have CPUID. */
static ULONG cpuFeatures(VOID)
{
    ULONG value;
    __asm {
        push ebx
        mov eax, 1
        _emit 0x0f
        _emit 0xa2
        mov value, edx
        pop ebx
    }
    return value;
}

#if !defined(WK_FP95_TIMER)
static ULONG pciRegister(ULONG offset)
{
    ULONG flags, selector, value;
    flags = WkCcSaveDisable();
    selector = WkCcInDword(0xcf8);
    WkCcOutDword(0xcf8, EDU_SLOT_SELECT | offset);
    value = WkCcInDword(0xcfc);
    WkCcOutDword(0xcf8, selector);
    WkCcRestore(flags);
    return value;
}

static ULONG readCr0(VOID)
{
    ULONG value;
    __asm {
        mov eax, cr0
        mov value, eax
    }
    return value;
}

/* The live status word; only with TS clear, where FNSTSW cannot fault. */
static ULONG statusWord(VOID)
{
    USHORT value;
    __asm fnstsw value
    return value;
}

/* Values of the caller's own, loaded, then read back whole: two x87 ones for
 * an even seed, two MMX ones for an odd seed, never both, since the MMX
 * registers are the x87 ones. */
typedef struct {
    ULONG Seed;
    UCHAR Bytes[20];                    /* two of 10 bytes, or two of 8 */
} VALUES;

static VOID loadValues(VALUES *values, ULONG seed)
{
    PUCHAR bytes = values->Bytes;
    ULONG i;
    values->Seed = seed;
    if (seed & 1) {
        for (i = 0; i < 16; ++i) bytes[i] = (UCHAR)(seed * 37 + i * 101 + (seed >> 8));
        __asm {
            mov eax, bytes
            _emit 0x0f                  /* movq mm1, [eax] */
            _emit 0x6f
            _emit 0x08
            add eax, 8
            _emit 0x0f                  /* movq mm6, [eax] */
            _emit 0x6f
            _emit 0x30
        }
        return;
    }
    __asm {
        fninit
        mov eax, bytes
        fild seed
        fldpi
        fmulp st(1), st                 /* every bit of the significand used */
        fstp tbyte ptr [eax]
        fild seed
        fsqrt
        fstp tbyte ptr [eax+10]
        fld tbyte ptr [eax]
        fld tbyte ptr [eax+10]
    }
}

static int valuesKept(VALUES *values)
{
    UCHAR got[20];
    PUCHAR bytes = got;
    ULONG i, count = values->Seed & 1 ? 16 : 20;
    if (values->Seed & 1) {
        __asm {
            mov eax, bytes
            _emit 0x0f                  /* movq [eax], mm1 */
            _emit 0x7f
            _emit 0x08
            add eax, 8
            _emit 0x0f                  /* movq [eax], mm6 */
            _emit 0x7f
            _emit 0x30
            _emit 0x0f                  /* emms */
            _emit 0x77
        }
    } else {
        __asm {
            mov eax, bytes
            fstp tbyte ptr [eax+10]
            fstp tbyte ptr [eax]
        }
    }
    for (i = 0; i < count; ++i) if (got[i] != values->Bytes[i]) return 0;
    return 1;
}

static BOOLEAN NTAPI eduIsr(PKINTERRUPT object, PVOID context)
{
    ULONG cause = READ_REGISTER_ULONG(registers + 0x24 / 4) & 3;
    (void)object; (void)context;
    if (!cause) return FALSE;
    WRITE_REGISTER_ULONG(registers + 0x64 / 4, cause);
    ++isrCount;
    if (inPair) ++isrInPair;
    return TRUE;
}

static BOOLEAN connectEdu(VOID)
{
    ULONG line = pciRegister(0x3c) & 255, bar = pciRegister(0x10), space = 0, vector;
    PHYSICAL_ADDRESS bus, translated;
    KIRQL irql = 0;
    KAFFINITY affinity = 0;
    if (pciRegister(0) != EDU_PCI_ID || !bar || (bar & 15) || line < 3 || line >= 16) return FALSE;
    bus.QuadPart = bar;
    if (!HalTranslateBusAddress(PCIBus, 0, bus, &space, &translated) || space) return FALSE;
    registers = MmMapIoSpace(translated, PAGE_SIZE, MmNonCached);
    if (!registers) return FALSE;
    vector = HalGetInterruptVector(PCIBus, 0, line, line, &irql, &affinity);
    if (!vector) vector = HalGetInterruptVector(Isa, 0, line, line, &irql, &affinity);
    if (vector && NT_SUCCESS(IoConnectInterrupt(&interrupt, eduIsr, NULL, NULL, vector, irql, irql,
        LevelSensitive, TRUE, affinity, FALSE))) return TRUE;
    MmUnmapIoSpace(registers, PAGE_SIZE);
    return FALSE;
}
#endif

#if !defined(WK_FP95_TIMER)
/* ---------------------------------------------------- floating point */

static KTIMER timer;
static KDPC dpc;
static volatile LONG running;
static ULONG pairs, tsSet, tsClear, esSet, tickOverlap, longPairs, mismatches, refusedInDpc, mdlDone;
static PMDL lockedMdl;

static BOOLEAN NTAPI atDirql(PVOID context)
{
    KFLOATING_SAVE save;
    *(NTSTATUS *)context = KeSaveFloatingPointState(&save);
    return TRUE;
}

static VOID NTAPI pairDpc(PKDPC object, PVOID context, PVOID a1, PVOID a2)
{
    KFLOATING_SAVE outer, inner;
    VALUES outerValues, innerValues;
    LARGE_INTEGER tick, now, start, frequency;
    ULONG cr0 = readCr0(), seed = pairs + 3, isrs;
    (void)object; (void)context; (void)a1; (void)a2;
    if (!running) return;
    if (cr0 & 8) ++tsSet;
    else {
        ++tsClear;
        if (statusWord() & 0x80) ++esSet;
    }
    if (!NT_SUCCESS(KeSaveFloatingPointState(&outer))) { ++refusedInDpc; return; }
    loadValues(&outerValues, seed);                   /* the outer pair's own, kept over the inner one */
    if (!NT_SUCCESS(KeSaveFloatingPointState(&inner))) {
        ++refusedInDpc;
        KeRestoreFloatingPointState(&outer);
        return;
    }
    loadValues(&innerValues, seed + 1);
    KeQueryTickCount(&tick);
    isrs = isrCount;
    inPair = 1;
    WRITE_REGISTER_ULONG(registers + 0x60 / 4, 1);
    start = KeQueryPerformanceCounter(&frequency);
    do now = KeQueryPerformanceCounter(NULL);
    while (isrCount == isrs && now.QuadPart - start.QuadPart < frequency.QuadPart / 10);
    if (!(pairs % 1024)) {              /* long enough for three ticks */
        ++longPairs;
        do now = KeQueryPerformanceCounter(NULL);
        while (now.QuadPart - start.QuadPart < frequency.QuadPart * 3 / 100);
    }
    inPair = 0;
    if (lockedMdl && !mdlDone) {        /* an MDL locked and mapped before, unlocked inside */
        MmUnlockPages(lockedMdl);
        mdlDone = 1;
    }
    if (!valuesKept(&innerValues)) ++mismatches;
    KeQueryTickCount(&now);
    if (now.QuadPart != tick.QuadPart) ++tickOverlap;
    if (!NT_SUCCESS(KeRestoreFloatingPointState(&inner)) || !valuesKept(&outerValues)) ++mismatches;
    if (!NT_SUCCESS(KeRestoreFloatingPointState(&outer))) ++mismatches;
    ++pairs;
}

static VOID counters(VOID)
{
    number("pairs", pairs);
    number("saves with TS set", tsSet);
    number("saves with TS clear", tsClear);
    number("saves with ES set", esSet);
    number("pairs an ISR ran inside", isrInPair);
    number("pairs held for 30 ms", longPairs);
    number("pairs the tick advanced inside", tickOverlap);
    number("value mismatches", mismatches);
    number("saves refused in the DPC", refusedInDpc);
}

static ULONG seconds = 600;

static VOID NTAPI worker(PVOID context)
{
    KFLOATING_SAVE save;
    NTSTATUS status = 0;
    KIRQL old;
    (void)context;
    check((cpuFeatures() >> 23) & 1, "a processor with MMX");
    check(KeSaveFloatingPointState(&save) == ILLEGAL_FLOAT, "a save at PASSIVE_LEVEL refused");
    check(KeRestoreFloatingPointState(&save) == ILLEGAL_FLOAT, "a restore of a refused save refused");
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    check(KeRestoreFloatingPointState(&save) == ILLEGAL_FLOAT, "that restore refused at DISPATCH_LEVEL");
    KeLowerIrql(old);
    KeSynchronizeExecution(interrupt, atDirql, &status);
    check(status == ILLEGAL_FLOAT, "a save at DIRQL refused");
#if WK_FP95_STOP
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    check(NT_SUCCESS(KeSaveFloatingPointState(&save)), "a save at DISPATCH_LEVEL");
#if WK_FP95_STOP == 1
    {
        LARGE_INTEGER ten;
        say("WKFP95: lowering inside the pair and waiting; E7h 0x100 expected\n");
        KeLowerIrql(PASSIVE_LEVEL);
        ten.QuadPart = -100000;
        KeDelayExecutionThread(KernelMode, FALSE, &ten);
    }
#else
    say("WKFP95: setting TS inside the pair; E7h 0x104 kind 3 expected\n");
    __asm {
        mov eax, cr0
        or eax, 8
        mov cr0, eax
    }
    KeRestoreFloatingPointState(&save);
#endif
    check(0, "the system stopped");
#else
  {
    LARGE_INTEGER due, ten;
    ULONG elapsed;
    PVOID page = ExAllocatePool(NonPagedPool, PAGE_SIZE);
    lockedMdl = page ? IoAllocateMdl(page, PAGE_SIZE, FALSE, FALSE, NULL) : NULL;
    if (lockedMdl) {
        MmProbeAndLockPages(lockedMdl, KernelMode, IoWriteAccess);
        check(MmGetSystemAddressForMdl(lockedMdl) != NULL, "an MDL locked and mapped before the pairs");
    }
    running = 1;
    due.QuadPart = -10000;
    KeSetTimerEx(&timer, due, 1, &dpc);
    ten.QuadPart = -100000000;          /* 10 s */
    for (elapsed = 0; elapsed < seconds; elapsed += 10) {
        KeDelayExecutionThread(KernelMode, FALSE, &ten);
        counters();
    }
    running = 0;
    KeCancelTimer(&timer);
    ten.QuadPart = -1000000;
    KeDelayExecutionThread(KernelMode, FALSE, &ten);
    counters();
    check(mdlDone == 1, "the MDL unlocked inside a pair");
    if (lockedMdl) IoFreeMdl(lockedMdl);
    if (page) ExFreePool(page);
    check(pairs >= 100 && !mismatches && !refusedInDpc, "the pairs kept the caller's values");
    check(tsSet >= 100 && tsClear >= 100, "saves with TS set and with TS clear");
    check(esSet >= 100, "saves with a pending exception in the live image");
    check(isrInPair >= 100 && longPairs >= 10, "interrupts inside the pairs");
  }
#endif
    number("checks", checks);
    number("failed", failed);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID readSeconds(PUNICODE_STRING path)
{
    RTL_QUERY_REGISTRY_TABLE table[2];
    ULONG value = seconds;
    RtlZeroMemory(table, sizeof(table));
    table[0].Flags = RTL_QUERY_REGISTRY_DIRECT;
    table[0].Name = L"Seconds";
    table[0].EntryContext = &value;
    table[0].DefaultType = REG_DWORD;
    table[0].DefaultData = &value;
    table[0].DefaultLength = sizeof(value);
    if (NT_SUCCESS(RtlQueryRegistryValues(RTL_REGISTRY_ABSOLUTE, path->Buffer, table, NULL, NULL)) &&
        value >= 10)
        seconds = value;
}
#else
/* ------------------------------------------------- timer resolution */

static KTIMER sampleTimer;
static KDPC sampleDpc;
static KEVENT sampled;
static volatile LONGLONG fired;
static ULONG ticksPerMs;

/* The processor's counter: KeQueryPerformanceCounter is the scheduler's own
 * clock on Windows 3.x, which the timers under test run on. */
static LONGLONG stamp(VOID)
{
    LARGE_INTEGER value;
    ULONG bits;
    LONG top;
    __asm {
        _emit 0x0f                      /* rdtsc */
        _emit 0x31
        mov bits, eax
        mov top, edx
    }
    value.LowPart = bits;
    value.HighPart = top;
    return value.QuadPart;
}

/* The counter against the system's clock over one second. */
static VOID calibrate(VOID)
{
    LARGE_INTEGER frequency, start, end, second;
    LONGLONG first;
    second.QuadPart = -10000000;
    start = KeQueryPerformanceCounter(&frequency);
    first = stamp();
    KeDelayExecutionThread(KernelMode, FALSE, &second);
    end = KeQueryPerformanceCounter(NULL);
    first = stamp() - first;
    ticksPerMs = (ULONG)(first / ((end.QuadPart - start.QuadPart) * 1000 / frequency.QuadPart));
}

static ULONG microseconds(LONGLONG from, LONGLONG to) { return (ULONG)((to - from) * 1000 / ticksPerMs); }

static VOID NTAPI sampleFired(PKDPC object, PVOID context, PVOID a1, PVOID a2)
{
    (void)object; (void)context; (void)a1; (void)a2;
    fired = stamp();
    KeSetEvent(&sampled, 0, FALSE);
}

static ULONG median(ULONG *values, ULONG count)
{
    ULONG i, j, t;
    for (i = 1; i < count; ++i)
        for (j = i; j && values[j - 1] > values[j]; --j) {
            t = values[j]; values[j] = values[j - 1]; values[j - 1] = t;
        }
    return values[count / 2];
}

static ULONG timerSamples[200], delaySamples[200];

/* The medians, in microseconds. */
static ULONG timerMedian, delayMedian;

static VOID sampleSet(PCSTR name)
{
    LARGE_INTEGER due;
    LONGLONG start;
    ULONG i;
    char label[64];
    ULONG n = 0;
    for (i = 0; i < 200; ++i) {
        KeClearEvent(&sampled);
        due.QuadPart = -20000;
        start = stamp();
        KeSetTimer(&sampleTimer, due, &sampleDpc);
        KeWaitForSingleObject(&sampled, Executive, KernelMode, FALSE, NULL);
        timerSamples[i] = microseconds(start, fired);
        start = stamp();
        KeDelayExecutionThread(KernelMode, FALSE, &due);
        delaySamples[i] = microseconds(start, stamp());
    }
    while (*name && n < 40) label[n++] = *name++;
    label[n] = 0;
    say("WKFP95: set ");
    say(label);
    say("\n");
    timerMedian = median(timerSamples, 200);
    delayMedian = median(delaySamples, 200);
    number("median KeSetTimer 2 ms to its DPC, us", timerMedian);
    number("median KeDelayExecutionThread 2 ms, us", delayMedian);
}

static VOID NTAPI worker(PVOID context)
{
    ULONG before, after, released;
    (void)context;
    KeInitializeEvent(&sampled, NotificationEvent, FALSE);
    KeInitializeTimer(&sampleTimer);
    KeInitializeDpc(&sampleDpc, sampleFired, NULL);
    check((cpuFeatures() >> 4) & 1, "a processor with a time-stamp counter");
    calibrate();
    number("counter ticks a millisecond", ticksPerMs);
    if (!ticksPerMs) PsTerminateSystemThread(STATUS_UNSUCCESSFUL);
    before = ExSetTimerResolution(0, FALSE);
    number("answer before", before);
    sampleSet("before");
    after = ExSetTimerResolution(10000, TRUE);
    number("answer after TRUE", after);
    sampleSet("after TRUE");
    /* 2 ms asked, the period, 1 ms of rounding, 3 ms to the pass. */
    check(timerMedian <= 6000 + after / 10 && delayMedian <= 6000 + after / 10, "the delivery after TRUE");
    released = ExSetTimerResolution(0, FALSE);
    number("answer after the release", released);
    sampleSet("after the release");
    check(after <= 10000 && after <= before, "the period after TRUE");
    check(released == before || released <= 10000, "the period after the release");
    (void)ExSetTimerResolution(10000, TRUE);
    say("WKFP95: one request left held for the shutdown run\n");
    number("checks", checks);
    number("failed", failed);
    PsTerminateSystemThread(STATUS_SUCCESS);
}
#endif

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    HANDLE handle;
    (void)driver; (void)path;               /* no unload: the work goes on to the end */
#if !defined(WK_FP95_TIMER)
    if (!connectEdu()) {
        say("WKFP95: no edu device in slot 5\n");
        return STATUS_NO_SUCH_DEVICE;
    }
    readSeconds(path);
    KeInitializeTimer(&timer);
    KeInitializeDpc(&dpc, pairDpc, NULL);
#endif
    if (!NT_SUCCESS(PsCreateSystemThread(&handle, THREAD_ALL_ACCESS, NULL, NULL, NULL, worker, NULL))) {
#if !defined(WK_FP95_TIMER)
        IoDisconnectInterrupt(interrupt);
        MmUnmapIoSpace(registers, PAGE_SIZE);
#endif
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    ZwClose(handle);
    return STATUS_SUCCESS;
}
