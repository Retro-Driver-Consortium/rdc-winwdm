/* PR98LIB.SYS, the probe library of reading R1 (design record 0113, section
 * 7). Test code only.
 *
 * It gives PR98.VXD a trace-only form of each of section 3.2's eleven kernel
 * names, written to that section's table, so that R1 can read in the guest
 * that a name registered by a table binds and keeps its contract. It also
 * holds a probe wrapper record, standing in for the host's join: the stub
 * probe attaches a driver object, the probe image registers a wrapper for it
 * through an "ndis.sys" name bound by pebind.c, and the stub withdraws and
 * releases it after a failed entry.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PR98_TRACE_BODY
#include "pr98.h"

#define TAG "LIB"

/* ------------------------------------------------ the eleven kernel names */

/* x86 data export, one byte (CCHAR), as NT's KeNumberProcessors. */
CCHAR Pr98KeNumberProcessors = 1;

ULONG NTAPI Pr98ExInterlockedAddUlong(PULONG addend, ULONG increment, PKSPIN_LOCK lock)
{
    ULONG flags = WkCcSaveDisable(), old;
    (void)lock;                         /* NT's uniprocessor kernel does not touch it */
    old = *addend;
    *addend = old + increment;
    WkCcRestore(flags);
    return old;
}

LARGE_INTEGER NTAPI Pr98ExInterlockedAddLargeInteger(PLARGE_INTEGER addend, LARGE_INTEGER increment,
                                                     PKSPIN_LOCK lock)
{
    ULONG flags = WkCcSaveDisable();
    LARGE_INTEGER old;
    (void)lock;
    old = *addend;
    addend->QuadPart = old.QuadPart + increment.QuadPart;
    WkCcRestore(flags);
    return old;
}

PLIST_ENTRY NTAPI Pr98ExInterlockedInsertHeadList(PLIST_ENTRY head, PLIST_ENTRY entry, PKSPIN_LOCK lock)
{
    ULONG flags = WkCcSaveDisable();
    PLIST_ENTRY first = head->Flink;
    (void)lock;
    entry->Flink = first;
    entry->Blink = head;
    first->Blink = entry;
    head->Flink = entry;
    WkCcRestore(flags);
    return first == head ? NULL : first;
}

PLIST_ENTRY NTAPI Pr98ExInterlockedInsertTailList(PLIST_ENTRY head, PLIST_ENTRY entry, PKSPIN_LOCK lock)
{
    ULONG flags = WkCcSaveDisable();
    PLIST_ENTRY last = head->Blink;
    (void)lock;
    entry->Flink = head;
    entry->Blink = last;
    last->Flink = entry;
    head->Blink = entry;
    WkCcRestore(flags);
    return last == head ? NULL : last;
}

PLIST_ENTRY NTAPI Pr98ExInterlockedRemoveHeadList(PLIST_ENTRY head, PKSPIN_LOCK lock)
{
    ULONG flags = WkCcSaveDisable();
    PLIST_ENTRY first = head->Flink;
    (void)lock;
    if (first == head) {
        first = NULL;
    } else {
        head->Flink = first->Flink;
        first->Flink->Blink = head;
    }
    WkCcRestore(flags);
    return first;
}

/* Section 3.2's row: PCI only, the prefix read with HalGetBusData. */
ULONG NTAPI Pr98HalGetBusDataByOffset(BUS_DATA_TYPE type, ULONG bus, ULONG slot, PVOID buffer,
                                      ULONG offset, ULONG length)
{
    UCHAR local[256];
    ULONG count, i;
    if (type != PCIConfiguration || !length || offset >= 256) return 0;
    if (length > 256 - offset) length = 256 - offset;
    count = HalGetBusData(type, bus, slot, local, offset + length);
    pr98Line(TAG, "HalGetBusData native count", count);
    if (count <= offset) return 0;
    count -= offset;
    if (count > length) count = length;
    for (i = 0; i < count; ++i) ((PUCHAR)buffer)[i] = local[offset + i];
    return count;
}

static ULONG cpuidLeaf1(ULONG *ebx, ULONG *edx)
{
    ULONG flags, a = 0, b = 0, d = 0, has;
    /* CPUID exists when EFLAGS.ID (bit 21) can be toggled. */
    __asm {
        pushfd
        pop eax
        mov ecx, eax
        xor eax, 200000h
        push eax
        popfd
        pushfd
        pop eax
        xor eax, ecx
        mov flags, eax
        push ecx
        popfd
    }
    has = (flags & 0x200000) != 0;
    if (has) {
        __asm {
            push ebx
            mov eax, 1
            cpuid
            mov a, eax
            mov b, ebx
            mov d, edx
            pop ebx
        }
    }
    *ebx = b;
    *edx = d;
    (void)a;
    return has;
}

ULONG NTAPI Pr98KeGetRecommendedSharedDataAlignment(void)
{
    ULONG b, d;
    if (!cpuidLeaf1(&b, &d)) return 16;
    if (d & (1UL << 19)) return ((b >> 8) & 0xff) * 8;   /* CLFLUSH line size, 8-byte units */
    return 32;
}

PVOID NTAPI Pr98MmMapLockedPagesSpecifyCache(PMDL mdl, KPROCESSOR_MODE mode, ULONG cacheType,
                                             PVOID base, ULONG bugCheck, ULONG priority)
{
    (void)base;
    (void)priority;
    if (mode != KernelMode || cacheType != 1 /* MmCached */) {
        pr98Line(TAG, "MmMapLockedPagesSpecifyCache refused cache type", cacheType);
        if (bugCheck) KeBugCheckEx(0x7a, 0x9813, cacheType, mode, 0);
        return NULL;
    }
    return MmMapLockedPages(mdl, KernelMode);
}

static WCHAR upcase(WCHAR c)
{
    if (c >= 'a' && c <= 'z') return (WCHAR)(c - 32);
    if (c >= 0xe0 && c <= 0xfe && c != 0xf7) return (WCHAR)(c - 32);
    return c;
}

NTSTATUS NTAPI Pr98RtlUpcaseUnicodeString(PUNICODE_STRING destination, PCUNICODE_STRING source,
                                          BOOLEAN allocate)
{
    USHORT n = source->Length / sizeof(WCHAR), i;
    if (allocate) {
        destination->Buffer = ExAllocatePoolWithTag(PagedPool, source->Length ? source->Length : 2, 'u89r');
        if (!destination->Buffer) return STATUS_NO_MEMORY;
        destination->MaximumLength = source->Length ? source->Length : 2;
    } else if (destination->MaximumLength < source->Length) {
        return STATUS_BUFFER_OVERFLOW;
    }
    for (i = 0; i < n; ++i) destination->Buffer[i] = upcase(source->Buffer[i]);
    destination->Length = source->Length;
    return STATUS_SUCCESS;
}

BOOLEAN NTAPI Pr98SeSinglePrivilegeCheck(LUID privilege, KPROCESSOR_MODE mode)
{
    (void)privilege;
    return mode == KernelMode;
}

/* ------------------------------------------------ the probe wrapper record */

static PVOID attached;
static ULONG wrappers;
static ULONG mode;

void NTAPI Pr98Attach(PVOID driver) { attached = driver; pr98Line(TAG, "attach", (ULONG)driver); }

void NTAPI Pr98Withdraw(PVOID driver)
{
    if (driver == attached && wrappers) {
        pr98Line(TAG, "withdraw deregisters wrappers", wrappers);
        wrappers = 0;
    } else {
        pr98Line(TAG, "withdraw, no wrapper for", (ULONG)driver);
    }
}

void NTAPI Pr98Release(PVOID driver)
{
    if (driver == attached) attached = NULL;
    pr98Line(TAG, "release", (ULONG)driver);
}

ULONG NTAPI Pr98Wrappers(void) { return wrappers; }
void NTAPI Pr98SetMode(ULONG value) { mode = value; }
ULONG NTAPI Pr98Mode(void) { return mode; }

/* Bound to the probe image as ndis.sys!NdisInitializeWrapper. */
void NTAPI Pr98InitializeWrapper(PVOID *handle, PVOID driver, PVOID path, PVOID unused)
{
    (void)path;
    (void)unused;
    if (driver != attached) {
        pr98Line(TAG, "wrapper refused for unattached driver", (ULONG)driver);
        *handle = NULL;
        return;
    }
    ++wrappers;
    *handle = driver;
    pr98Line(TAG, "wrapper registered, count", wrappers);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    (void)driver;
    (void)path;
    return STATUS_SUCCESS;
}
