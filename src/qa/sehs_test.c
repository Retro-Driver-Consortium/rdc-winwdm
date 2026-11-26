/* WKSEHS.SYS: what FS and the chain at FS:[0] are where hosted code runs on
 * the VMM backend (design record 0007, section 4, steps 3 and 4). Loaded by
 * LOADTEST.EXE (the test image's WK_IOCTL_LOAD), it reads FS and the head in
 * DriverEntry, after six services and a wait, in a system thread, a work
 * item, a DPC, a timer's DPC and, with QEMU's edu device in slot 6, an
 * interrupt routine; then two threads that each put a registration of their
 * own on the chain and wait in turn, each finding its own when it resumes
 * (step 4). Each line says "ok" or "FAIL"; the last "WKSEHS: N checks, M
 * failed", and the step-4 checks also counted apart. Nothing is raised: the
 * registrations' handler is never called.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "../kernel/wkddk.h"

static ULONG getFs(void)
{
    ULONG v;
    __asm { xor eax, eax }
    __asm { mov ax, fs }
    __asm { mov v, eax }
    return v;
}
static ULONG getDs(void)
{
    ULONG v;
    __asm { xor eax, eax }
    __asm { mov ax, ds }
    __asm { mov v, eax }
    return v;
}
static ULONG fsAt(ULONG at)
{
    ULONG v;
    __asm { mov ecx, at }
    __asm { mov eax, fs:[ecx] }
    __asm { mov v, eax }
    return v;
}
static void setHead(ULONG v) { __asm { mov eax, v } __asm { mov fs:[0], eax } }

static ULONG ours;                     /* the FS DriverEntry found */
/* Set when a callback or thread was not seen to end. DriverEntry makes a
 * device object before it starts any work and deletes it only when every
 * callback and thread was seen to end; otherwise the device stays, so that
 * the loader keeps the image, its code and its static objects, for what may
 * still run. */
static int keepImage;
static int checks, failed, checks4, failed4;

static void check(int ok, const char *what, ULONG fs, ULONG head)
{
    ++checks;
    if (!ok) ++failed;
    DbgPrint("WKSEHS: %s %s: FS %x, head %x\n", ok ? "ok  " : "FAIL", what, fs, head);
}
static void check4(int ok, const char *what, ULONG a, ULONG b)
{
    ++checks4;
    if (!ok) ++failed4;
    DbgPrint("WKSEHS: %s step 4: %s (%x, %x)\n", ok ? "ok  " : "FAIL", what, a, b);
}

/* FS WINWDM's and the head the end of a chain that holds nothing. */
static void here(const char *what)
{
    ULONG fs = getFs(), head = fs == ours ? fsAt(0) : 0;
    check(fs == ours && head == 0xffffffffUL, what, fs, head);
}

static KEVENT done;
static volatile ULONG seenFs, seenHead;

static void note(void)
{
    seenFs = getFs();
    seenHead = seenFs == ours ? fsAt(0) : 0;
}

static VOID NTAPI threadRoutine(PVOID context)
{
    LARGE_INTEGER wait;
    (void)context;
    here("in a system thread");
    wait.QuadPart = -200000;
    KeDelayExecutionThread(KernelMode, FALSE, &wait);
    here("in a system thread after a wait of 20 ms");
    KeSetEvent(&done, 0, FALSE);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID NTAPI workRoutine(PVOID context) { (void)context; note(); KeSetEvent(&done, 0, FALSE); }
static VOID NTAPI dpcRoutine(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    (void)dpc; (void)context; (void)a; (void)b;
    note();
    KeSetEvent(&done, 0, FALSE);
}

static void waitDone(const char *what)
{
    LARGE_INTEGER timeout;
    timeout.QuadPart = -50000000;
    if (KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, &timeout) != STATUS_SUCCESS) {
        ++checks; ++failed;
        keepImage = 1;
        DbgPrint("WKSEHS: FAIL %s: not run in 5 s\n", what);
        return;
    }
    check(seenFs == ours && seenHead == 0xffffffffUL, what, seenFs, seenHead);
}

/* Static, so that a callback that comes after its wait has timed out finds
 * its object still there. */
static WORK_QUEUE_ITEM item;
static KDPC dpc;
static KTIMER timer;

static void contexts(void)
{
    HANDLE thread;
    LARGE_INTEGER due;
    KeInitializeEvent(&done, SynchronizationEvent, FALSE);
    if (NT_SUCCESS(PsCreateSystemThread(&thread, 0, NULL, NULL, NULL, threadRoutine, NULL))) {
        LARGE_INTEGER timeout;
        timeout.QuadPart = -50000000;
        if (KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, &timeout) != STATUS_SUCCESS) {
            ++checks; ++failed;
            keepImage = 1;
            DbgPrint("WKSEHS: FAIL the system thread did not end in 5 s\n");
        }
        ZwClose(thread);
    } else {
        /* A failure may still leave a thread that runs (the backend can
         * queue it before its handle fails): the image is kept. */
        ++checks; ++failed;
        keepImage = 1;
        DbgPrint("WKSEHS: FAIL the system thread not made\n");
    }
    ExInitializeWorkItem(&item, workRoutine, NULL);
    ExQueueWorkItem(&item, DelayedWorkQueue);
    waitDone("in a work item");
    KeInitializeDpc(&dpc, dpcRoutine, NULL);
    KeInsertQueueDpc(&dpc, NULL, NULL);
    waitDone("in a DPC");
    KeInitializeTimer(&timer);
    due.QuadPart = -100000;
    KeSetTimer(&timer, due, &dpc);
    waitDone("in a timer's DPC");
    KeCancelTimer(&timer);
    KeRemoveQueueDpc(&dpc);
}

static void services(void)
{
    PVOID p;
    PHYSICAL_ADDRESS bios;
    LARGE_INTEGER time, wait;
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    p = ExAllocatePool(NonPagedPool, 64);
    here("after ExAllocatePool");
    if (p) { ExFreePool(p); here("after ExFreePool"); }
    bios.QuadPart = 0xf0000;
    p = MmMapIoSpace(bios, 4096, MmNonCached);
    here("after MmMapIoSpace");
    if (p) { MmUnmapIoSpace(p, 4096); here("after MmUnmapIoSpace"); }
    RtlInitUnicodeString(&name, L"\\Registry\\Machine\\System");
    InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&key, KEY_READ, &attributes))) {
        here("after ZwOpenKey");
        ZwClose(key);
        here("after ZwClose");
    }
    KeQuerySystemTime(&time);
    here("after KeQuerySystemTime");
    wait.QuadPart = -200000;
    KeDelayExecutionThread(KernelMode, FALSE, &wait);
    here("after a wait of 20 ms in DriverEntry");
}

/* Interrupts: QEMU's edu device in slot 6 raises its line when told; the
 * routine notes FS and the head it runs with. */
#define EDU_SLOT 6
#define EDU_RAISES 5
typedef struct { PULONG Registers; volatile ULONG Handled, Bad, LastFs, LastHead; } EDU;

static BOOLEAN NTAPI eduIsr(PKINTERRUPT interrupt, PVOID context)
{
    EDU *edu = context;
    ULONG cause = READ_REGISTER_ULONG(edu->Registers + 0x24 / 4), fs = getFs(), head;
    (void)interrupt;
    if (!cause) return FALSE;
    WRITE_REGISTER_ULONG(edu->Registers + 0x64 / 4, cause);
    head = fs == ours ? fsAt(0) : 0;
    if (fs != ours || head != 0xffffffffUL) ++edu->Bad;
    edu->LastFs = fs;
    edu->LastHead = head;
    ++edu->Handled;
    return TRUE;
}

static void interrupts(void)
{
    PCI_COMMON_CONFIG pci;
    PHYSICAL_ADDRESS bar;
    PKINTERRUPT object = NULL;
    EDU edu;
    ULONG i, line;
    LARGE_INTEGER start, now;
    USHORT command;
    if (HalGetBusData(PCIConfiguration, 0, EDU_SLOT, &pci, PCI_COMMON_HDR_LENGTH) != PCI_COMMON_HDR_LENGTH ||
        pci.VendorID != 0x1234 || pci.DeviceID != 0x11e8) {
        DbgPrint("WKSEHS: no edu device in slot %u; interrupts not read\n", EDU_SLOT);
        return;
    }
    line = pci.u.type0.InterruptLine;
    command = pci.Command | PCI_ENABLE_MEMORY_SPACE;
    if (line < 3 || line > 15 || !pci.u.type0.InterruptPin) return;
    if (command != pci.Command) HalSetBusDataByOffset(PCIConfiguration, 0, EDU_SLOT, &command, 4, sizeof(command));
    bar.QuadPart = pci.u.type0.BaseAddresses[0] & ~0xful;
    edu.Registers = MmMapIoSpace(bar, 4096, MmNonCached);
    if (!edu.Registers) return;
    edu.Handled = edu.Bad = edu.LastFs = edu.LastHead = 0;
    if (!NT_SUCCESS(IoConnectInterrupt(&object, eduIsr, &edu, NULL, line, (KIRQL)(27 - line), (KIRQL)(27 - line),
            LevelSensitive, TRUE, 1, FALSE))) {
        DbgPrint("WKSEHS: edu: IoConnectInterrupt failed\n");
        MmUnmapIoSpace(edu.Registers, 4096);
        return;
    }
    for (i = 0; i < EDU_RAISES; ++i) {
        ULONG expected = edu.Handled + 1;
        WRITE_REGISTER_ULONG(edu.Registers + 0x60 / 4, 1);
        KeQuerySystemTime(&start);
        do KeQuerySystemTime(&now);
        while (edu.Handled < expected && now.QuadPart - start.QuadPart < 10000000);
    }
    WRITE_REGISTER_ULONG(edu.Registers + 0x64 / 4, READ_REGISTER_ULONG(edu.Registers + 0x24 / 4));
    IoDisconnectInterrupt(object);
    MmUnmapIoSpace(edu.Registers, 4096);
    ++checks;
    if (edu.Handled != EDU_RAISES || edu.Bad) ++failed;
    DbgPrint("WKSEHS: %s in an interrupt routine: %u of %u handled, %u with another FS or head; last FS %x, head %x\n",
        edu.Handled == EDU_RAISES && !edu.Bad ? "ok  " : "FAIL", edu.Handled, EDU_RAISES, edu.Bad, edu.LastFs, edu.LastHead);
}

/* Step 4: two threads, each with a registration of its own on the chain,
 * waiting in turn. A registration whose handler is never called. */
typedef struct { ULONG Next, Handler; } REG;
static KEVENT turnA, turnB, endA, endB;
static LARGE_INTEGER bound;            /* every wait of the two threads: 5 s */
static volatile ULONG aSaw, bSaw, aBack, bBack, bStart;

static VOID NTAPI threadA(PVOID context)
{
    REG reg;
    (void)context;
    reg.Next = fsAt(0);
    reg.Handler = 0;
    setHead((ULONG)&reg);
    KeSetEvent(&turnB, 0, FALSE);
    KeWaitForSingleObject(&turnA, Executive, KernelMode, FALSE, &bound);
    aBack = fsAt(0);
    aSaw = (ULONG)&reg;
    setHead(reg.Next);
    KeSetEvent(&turnB, 0, FALSE);
    KeSetEvent(&endA, 0, FALSE);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static VOID NTAPI threadB(PVOID context)
{
    REG reg;
    (void)context;
    KeWaitForSingleObject(&turnB, Executive, KernelMode, FALSE, &bound);
    bStart = fsAt(0);
    reg.Next = bStart;
    reg.Handler = 0;
    setHead((ULONG)&reg);
    KeSetEvent(&turnA, 0, FALSE);
    KeWaitForSingleObject(&turnB, Executive, KernelMode, FALSE, &bound);
    bBack = fsAt(0);
    bSaw = (ULONG)&reg;
    setHead(reg.Next);
    KeSetEvent(&endB, 0, FALSE);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static void perThread(void)
{
    HANDLE a, b;
    LARGE_INTEGER timeout;
    PVOID both[2];
    KeInitializeEvent(&turnA, SynchronizationEvent, FALSE);
    KeInitializeEvent(&turnB, SynchronizationEvent, FALSE);
    KeInitializeEvent(&endA, NotificationEvent, FALSE);
    KeInitializeEvent(&endB, NotificationEvent, FALSE);
    bound.QuadPart = -50000000;
    if (!NT_SUCCESS(PsCreateSystemThread(&b, 0, NULL, NULL, NULL, threadB, NULL))) {
        check4(0, "the second thread not made", 0, 0);
        keepImage = 1;                 /* it may run all the same, as above */
        return;
    }
    if (!NT_SUCCESS(PsCreateSystemThread(&a, 0, NULL, NULL, NULL, threadA, NULL))) {
        check4(0, "the first thread not made", 0, 0);
        KeSetEvent(&turnB, 0, FALSE);   /* the second runs out its bounded waits */
        timeout.QuadPart = -200000000;
        KeWaitForSingleObject(&endB, Executive, KernelMode, FALSE, &timeout);
        keepImage = 1;                 /* the first may run all the same */
        ZwClose(b);
        return;
    }
    both[0] = &endA;
    both[1] = &endB;
    timeout.QuadPart = -200000000;      /* longer than the threads' own bounded waits */
    if (KeWaitForMultipleObjects(2, both, WaitAll, Executive, KernelMode, FALSE, &timeout, NULL) != STATUS_SUCCESS) {
        check4(0, "the two threads did not end in 20 s", 0, 0);
        keepImage = 1;
        ZwClose(a);
        ZwClose(b);
        return;
    }
    check4(bStart == 0xffffffffUL, "a thread starts with the end of the chain, not another thread's registration", bStart, 0xffffffffUL);
    check4(aBack == aSaw, "the first thread finds its own registration after the second ran", aBack, aSaw);
    check4(bBack == bSaw, "the second thread finds its own registration after the first ran", bBack, bSaw);
    here("in DriverEntry after the two threads");
    ZwClose(a);
    ZwClose(b);
}

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo) { (void)driver; (void)pdo; return STATUS_SUCCESS; }

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG here = (ULONG)&driver, ok;
    PDEVICE_OBJECT keeper;
    (void)registry;
    driver->DriverExtension->AddDevice = addDevice;
    if (!NT_SUCCESS(IoCreateDevice(driver, 0, NULL, FILE_DEVICE_UNKNOWN, 0, FALSE, &keeper))) {
        DbgPrint("WKSEHS: FAIL no device object to keep the image: nothing started\n");
        return STATUS_UNSUCCESSFUL;
    }
    ours = getFs();
    DbgPrint("WKSEHS: FS %x (DS %x), FS:[0] %x, FS:[4] %x, FS:[8] %x, DriverEntry's ESP about %x\n", ours, getDs(),
        fsAt(0), fsAt(4), fsAt(8), here);
    /* The base is the ESP the entry came with: above this routine's frame,
     * and within the stack (64 KB). */
    ok = ours != getDs() && fsAt(0) == 0xffffffffUL && fsAt(4) > here && fsAt(4) - here < 0x10000UL;
    ++checks;
    if (!ok) ++failed;
    DbgPrint("WKSEHS: %s DriverEntry has a selector of its own, the end of a chain and a base above its frame\n",
        ok ? "ok  " : "FAIL");
    services();
    contexts();
    interrupts();
    perThread();
    DbgPrint("WKSEHS: %d checks, %d failed; step 4: %d checks, %d failed\n", checks, failed, checks4, failed4);
    if (keepImage)
        DbgPrint("WKSEHS: work not seen to end: the image kept by a device object\n");
    else
        IoDeleteDevice(keeper);
    return STATUS_SUCCESS;
}
