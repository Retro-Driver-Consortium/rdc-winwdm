/* WKSEHT.SYS: a driver that puts a frame on the chain of exception handlers
 * at FS:[0] and takes it off again, as a compiler's __try does (design record
 * 0007). It raises nothing: what is read is whether the VMM backend loads
 * it, what its store reaches, and whether another selector put in FS is still
 * there after interrupts, after waiting and after the services WINWDM gives
 * through the VMM's, and, with QEMU's edu device in slot 6, what FS a
 * hardware interrupt's handlers have when it is taken with that selector.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
/* The 2000 DDK's pool tagging taken off (wkddk.h): ExAllocatePool imported, as by the GCC image. */
#include "../kernel/wkddk.h"

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo) { (void)driver; (void)pdo; return STATUS_SUCCESS; }

#ifdef _MSC_VER
static ULONG getFs(void)
{
    ULONG v;
    __asm { xor eax, eax }
    __asm { mov ax, fs }
    __asm { mov v, eax }
    return v;
}
static void setFs(ULONG v) { __asm { mov eax, v } __asm { mov fs, ax } }
static ULONG getCs(void)
{
    ULONG v;
    __asm { xor eax, eax }
    __asm { mov ax, cs }
    __asm { mov v, eax }
    return v;
}
#else
static ULONG getFs(void)
{
    ULONG fs;
    __asm__ volatile ("movl %%fs, %0" : "=r"(fs));
    return fs & 0xffff;
}
static void setFs(ULONG fs) { __asm__ volatile ("movw %w0, %%fs" : : "r"(fs)); }
static ULONG getCs(void)
{
    ULONG cs;
    __asm__ volatile ("movl %%cs, %0" : "=r"(cs));
    return cs;
}
#endif

/* The code segment's selector stands in for one of WINWDM's: flat as FS's
 * own is, so nothing that reads through it goes astray, and told from it. */
static void survival(void)
{
    LARGE_INTEGER start, now, wait;
    ULONG was = getFs(), other = 0, lost = 0, waits = 0, lostWaits = 0, last = 0, i;
    other = getCs() & 0xffff;
    KeQuerySystemTime(&start);
    setFs(other);
    do {
        for (i = 0; i < 100000; ++i)
            if (getFs() != other) { last = getFs(); ++lost; setFs(other); }
        KeQuerySystemTime(&now);
    } while (now.QuadPart - start.QuadPart < 20000000);
    setFs(was);
    wait.QuadPart = -200000;
    for (i = 0; i < 50; ++i) {
        setFs(other);
        KeDelayExecutionThread(KernelMode, FALSE, &wait);
        ++waits;
        if (getFs() != other) { last = getFs(); ++lostWaits; }
        setFs(was);
    }
    DbgPrint("WKSEHT: FS %x; %x put in it: lost %u times in two seconds with interrupts, %u of %u waits, then %x\n",
        was, other, lost, lostWaits, waits, last);
}

/* Each service called with the other selector in FS: FS after the first call
 * and after the second (the one that undoes it), and whether each ran. A
 * second call that did not run because the first failed is told so. */
struct kept { ULONG after, last; int first, second; };

static void keptBy(ULONG was, ULONG other, int which, struct kept *k)
{
    PHYSICAL_ADDRESS bios;
    PVOID p;
    KEVENT event;
    LARGE_INTEGER time;
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES attributes;
    HANDLE key;
    k->first = 1;
    k->second = 0;
    setFs(other);
    switch (which) {
    case 0: p = ExAllocatePool(NonPagedPool, 64); k->after = getFs(); k->first = p != NULL; setFs(other); if (p) { ExFreePool(p); k->second = 1; } break;
    case 1: bios.QuadPart = 0xf0000; p = MmMapIoSpace(bios, 4096, MmNonCached); k->after = getFs(); k->first = p != NULL; setFs(other); if (p) { MmUnmapIoSpace(p, 4096); k->second = 1; } break;
    case 2:
        RtlInitUnicodeString(&name, L"\\Registry\\Machine\\System");
        InitializeObjectAttributes(&attributes, &name, OBJ_CASE_INSENSITIVE, NULL, NULL);
        k->first = NT_SUCCESS(ZwOpenKey(&key, KEY_READ, &attributes));
        k->after = getFs();
        setFs(other);
        if (k->first) { ZwClose(key); k->second = 1; }
        break;
    case 3: KeInitializeEvent(&event, NotificationEvent, FALSE); KeSetEvent(&event, 0, FALSE); k->after = getFs(); k->second = -1; break;
    case 4: { KTIMER timer; LARGE_INTEGER due; due.QuadPart = -10000000; KeInitializeTimer(&timer); KeSetTimer(&timer, due, NULL); k->after = getFs(); setFs(other); KeCancelTimer(&timer); k->second = 1; } break;
    default: KeQuerySystemTime(&time); k->after = getFs(); k->second = -1; break;
    }
    k->last = getFs();
    setFs(was);
}

static void services(ULONG was, ULONG other)
{
    static const char *const names[] = { "ExAllocatePool and ExFreePool", "MmMapIoSpace and MmUnmapIoSpace",
        "ZwOpenKey and ZwClose", "KeSetEvent", "KeSetTimer and KeCancelTimer", "KeQuerySystemTime" };
    int i;
    for (i = 0; i < 6; ++i) {
        struct kept k;
        keptBy(was, other, i, &k);
        DbgPrint("WKSEHT: %s with %x in FS: first %s, FS %x (%s); second %s, FS %x (%s)\n", names[i], other,
            k.first ? "ran" : "failed", k.after, k.after == other ? "kept" : "lost",
            k.second > 0 ? "ran" : k.second < 0 ? "none" : "not called", k.last, k.last == other ? "kept" : "lost");
    }
}

/* Interrupts taken while the other selector is in FS: QEMU's edu device in
 * slot 6, when it is there, raises its line when told, and this code waits
 * for the handler with the selector in FS and interrupts on, without a wait
 * (a wait loads FS again). What FS the VMM's handler is entered with is
 * counted by WINWDM's thunk; the hosted handler notes what it has itself. */
#define EDU_SLOT 6
#define EDU_RAISES 20

typedef struct {
    PULONG Registers;
    volatile ULONG Handled, Other, Last;
    ULONG Expected;
} EDU;

static BOOLEAN NTAPI eduIsr(PKINTERRUPT interrupt, PVOID context)
{
    EDU *edu = context;
    ULONG cause = READ_REGISTER_ULONG(edu->Registers + 0x24 / 4), fs = getFs();
    (void)interrupt;
    if (!cause) return FALSE;
    WRITE_REGISTER_ULONG(edu->Registers + 0x64 / 4, cause);
    if (fs != edu->Expected) ++edu->Other;
    edu->Last = fs;
    ++edu->Handled;
    return TRUE;
}

static void interrupts(ULONG was, ULONG other)
{
    PCI_COMMON_CONFIG pci;
    PHYSICAL_ADDRESS bar;
    PKINTERRUPT object = NULL;
    EDU edu;
    LARGE_INTEGER start, now;
    ULONG raised = 0, timedOut = 0, lost = 0, i, line;
    USHORT command;
    NTSTATUS status;
    if (HalGetBusData(PCIConfiguration, 0, EDU_SLOT, &pci, PCI_COMMON_HDR_LENGTH) != PCI_COMMON_HDR_LENGTH ||
        pci.VendorID != 0x1234 || pci.DeviceID != 0x11e8) {
        DbgPrint("WKSEHT: no edu device in slot %u; interrupts not read\n", EDU_SLOT);
        return;
    }
    line = pci.u.type0.InterruptLine;
    command = pci.Command | PCI_ENABLE_MEMORY_SPACE;
    DbgPrint("WKSEHT: edu: BAR0 %x, IRQ %u, pin %u, command %x\n", pci.u.type0.BaseAddresses[0], line,
        pci.u.type0.InterruptPin, pci.Command);
    if (line < 3 || line > 15 || !pci.u.type0.InterruptPin) return;
    if (command != pci.Command &&
        HalSetBusDataByOffset(PCIConfiguration, 0, EDU_SLOT, &command, 4, sizeof(command)) != sizeof(command)) {
        DbgPrint("WKSEHT: edu: memory decoding not enabled; interrupts not read\n");
        return;
    }
    bar.QuadPart = pci.u.type0.BaseAddresses[0] & ~0xful;
    edu.Registers = MmMapIoSpace(bar, 4096, MmNonCached);
    if (!edu.Registers || (READ_REGISTER_ULONG(edu.Registers) & 0xffff) != 0xed) {
        DbgPrint("WKSEHT: edu: registers not read\n");
        goto unmap;
    }
    edu.Handled = edu.Other = edu.Last = 0;
    edu.Expected = other;
    status = IoConnectInterrupt(&object, eduIsr, &edu, NULL, line, (KIRQL)(27 - line), (KIRQL)(27 - line),
        LevelSensitive, TRUE, 1, FALSE);
    if (!NT_SUCCESS(status)) {
        DbgPrint("WKSEHT: edu: IoConnectInterrupt %x\n", status);
        goto unmap;
    }
    for (i = 0; i < EDU_RAISES; ++i) {
        ULONG expected = edu.Handled + 1;
        setFs(other);
        WRITE_REGISTER_ULONG(edu.Registers + 0x60 / 4, 1);
        ++raised;
        KeQuerySystemTime(&start);
        do KeQuerySystemTime(&now);
        while (edu.Handled < expected && now.QuadPart - start.QuadPart < 10000000);
        if (edu.Handled < expected) ++timedOut;
        if (getFs() != other) ++lost;
        setFs(was);
    }
    /* The line lowered before its handler goes. */
    WRITE_REGISTER_ULONG(edu.Registers + 0x64 / 4, READ_REGISTER_ULONG(edu.Registers + 0x24 / 4));
    IoDisconnectInterrupt(object);
    DbgPrint("WKSEHT: edu: %u raised with %x in FS, %u handled, %u timed out; the hosted handler saw another FS %u times, "
        "last %x; FS after the handler other than %x %u times\n",
        raised, other, edu.Handled, timedOut, edu.Other, edu.Last, other, lost);
unmap:
    if (edu.Registers) MmUnmapIoSpace(edu.Registers, 4096);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG before, inside, after;
    (void)registry;
    driver->DriverExtension->AddDevice = addDevice;
    /* Interrupts off, so that nothing uses what the frame stands in. */
#ifdef _MSC_VER
    __asm { pushfd }
    __asm { cli }
    __asm { mov eax, fs:[0] }
    __asm { mov before, eax }
    __asm { push 0 }
    __asm { push dword ptr fs:[0] }
    __asm { mov fs:[0], esp }
    __asm { mov eax, fs:[0] }
    __asm { mov inside, eax }
    __asm { pop dword ptr fs:[0] }
    __asm { add esp, 4 }
    __asm { mov eax, fs:[0] }
    __asm { mov after, eax }
    __asm { popfd }
#else
    __asm__ volatile (
        "pushfl\n cli\n"
        "movl %%fs:0, %0\n"
        "pushl $0\n pushl %%fs:0\n"
        "movl %%esp, %%fs:0\n"
        "movl %%fs:0, %1\n"
        "popl %%fs:0\n addl $4, %%esp\n"
        "movl %%fs:0, %2\n"
        "popfl\n" : "=&r"(before), "=&r"(inside), "=&r"(after) : : "memory", "cc");
#endif
    DbgPrint("WKSEHT: FS:[0] %x, with a frame %x, after %x\n", before, inside, after);
    survival();
    services(getFs(), getCs() & 0xffff);
    interrupts(getFs(), getCs() & 0xffff);
    return STATUS_SUCCESS;
}
