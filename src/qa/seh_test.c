/* WKSEHT.SYS: a driver that puts a frame on the chain of exception handlers
 * at FS:[0] and takes it off again, as a compiler's __try does (design record
 * 0007). It raises nothing: what is read is whether the VMM backend loads
 * it, what its store reaches, and whether another selector put in FS is still
 * there after interrupts, after waiting and after the services WINWDM gives
 * through the VMM's.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>

static NTSTATUS NTAPI addDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo) { (void)driver; (void)pdo; return STATUS_SUCCESS; }

static ULONG getFs(void)
{
    ULONG fs;
    __asm__ volatile ("movl %%fs, %0" : "=r"(fs));
    return fs & 0xffff;
}
static void setFs(ULONG fs) { __asm__ volatile ("movw %w0, %%fs" : : "r"(fs)); }

/* The code segment's selector stands in for one of WINWDM's: flat as FS's
 * own is, so nothing that reads through it goes astray, and told from it. */
static void survival(void)
{
    LARGE_INTEGER start, now, wait;
    ULONG was = getFs(), other = 0, lost = 0, waits = 0, lostWaits = 0, last = 0, i;
    __asm__ volatile ("movl %%cs, %0" : "=r"(other));
    other &= 0xffff;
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

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    ULONG before, inside, after;
    (void)registry;
    driver->DriverExtension->AddDevice = addDevice;
    /* Interrupts off, so that nothing uses what the frame stands in. */
    __asm__ volatile (
        "pushfl\n cli\n"
        "movl %%fs:0, %0\n"
        "pushl $0\n pushl %%fs:0\n"
        "movl %%esp, %%fs:0\n"
        "movl %%fs:0, %1\n"
        "popl %%fs:0\n addl $4, %%esp\n"
        "movl %%fs:0, %2\n"
        "popfl\n" : "=&r"(before), "=&r"(inside), "=&r"(after) : : "memory", "cc");
    DbgPrint("WKSEHT: FS:[0] %x, with a frame %x, after %x\n", before, inside, after);
    survival();
    {
        ULONG cs;
        __asm__ volatile ("movl %%cs, %0" : "=r"(cs));
        services(getFs(), cs & 0xffff);
    }
    return STATUS_SUCCESS;
}
