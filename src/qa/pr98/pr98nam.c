/* PR98NAM.SYS, the kernel-name probe of reading R1 (design record 0113,
 * sections 3.2 and 7). Test code only.
 *
 * The WDM driver of a root probe node. It imports all eleven names of
 * section 2 directly, so its load itself shows that each binds, from the
 * system or from PR98.VXD's table. Its DriverEntry exercises each name's
 * contract in the guest (return values, the interrupt flag restored, the
 * one-byte KeNumberProcessors cell, the cache-type refusals, the native
 * count HalGetBusData gives for an absent slot), then loads the generated
 * companion PR98CMP.SYS with the system's loader and compares each of its
 * cells with the address this image was bound to for the same name.
 * Each check logs "check <what> pass" or "check <what> FAIL".
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PR98_TRACE_BODY
#include "pr98.h"
#include "pr98vmm.h"

#define TAG "NAM"

NTSYSAPI NTSTATUS NTAPI RtlUpcaseUnicodeString(PUNICODE_STRING, PCUNICODE_STRING, BOOLEAN);
__declspec(dllimport) ULONG NTAPI KeGetRecommendedSharedDataAlignment(VOID);

/* The 2000 DDK maps these four to the fastcall Exf forms on x86; the probe
 * imports the stdcall names WKNDIS.SYS imports. */
#undef ExInterlockedAddUlong
#undef ExInterlockedInsertHeadList
#undef ExInterlockedInsertTailList
#undef ExInterlockedRemoveHeadList
__declspec(dllimport) ULONG NTAPI ExInterlockedAddUlong(PULONG, ULONG, PKSPIN_LOCK);
__declspec(dllimport) PLIST_ENTRY NTAPI ExInterlockedInsertHeadList(PLIST_ENTRY, PLIST_ENTRY, PKSPIN_LOCK);
__declspec(dllimport) PLIST_ENTRY NTAPI ExInterlockedInsertTailList(PLIST_ENTRY, PLIST_ENTRY, PKSPIN_LOCK);
__declspec(dllimport) PLIST_ENTRY NTAPI ExInterlockedRemoveHeadList(PLIST_ENTRY, PKSPIN_LOCK);

static ULONG failures;

static void check(const char *what, int ok, ULONG value)
{
    pr98Put("PR98 " TAG " check ");
    pr98Put(what);
    pr98Put(ok ? " pass " : " FAIL ");
    pr98Hex(value);
    pr98Put("\r\n");
    if (!ok) ++failures;
}

static ULONG flagsNow(void)
{
    ULONG f;
    __asm {
        pushfd
        pop eax
        mov f, eax
    }
    return f;
}

static void lists(void)
{
    KSPIN_LOCK lock;
    LIST_ENTRY head, a, b, c;
    PLIST_ENTRY r;
    ULONG before = flagsNow() & 0x200;
    KeInitializeSpinLock(&lock);
    InitializeListHead(&head);
    r = ExInterlockedInsertHeadList(&head, &a, &lock);
    check("InsertHead on empty gives NULL", r == NULL, (ULONG)r);
    r = ExInterlockedInsertHeadList(&head, &b, &lock);
    check("InsertHead gives previous first", r == &a, (ULONG)r);
    r = ExInterlockedInsertTailList(&head, &c, &lock);
    check("InsertTail gives previous last", r == &a, (ULONG)r);
    r = ExInterlockedRemoveHeadList(&head, &lock);
    check("RemoveHead gives the removed entry", r == &b, (ULONG)r);
    ExInterlockedRemoveHeadList(&head, &lock);
    ExInterlockedRemoveHeadList(&head, &lock);
    r = ExInterlockedRemoveHeadList(&head, &lock);
    check("RemoveHead on empty gives NULL", r == NULL, (ULONG)r);
    check("list calls keep the interrupt flag", (flagsNow() & 0x200) == before, flagsNow());
}

static void adds(void)
{
    KSPIN_LOCK lock;
    ULONG x = 5, old;
    LARGE_INTEGER big, inc, prev;
    ULONG before = flagsNow() & 0x200;
    KeInitializeSpinLock(&lock);
    old = ExInterlockedAddUlong(&x, 3, &lock);
    check("AddUlong previous value", old == 5 && x == 8, x);
    big.QuadPart = 0x1FFFFFFFFi64;
    inc.QuadPart = 1;
    prev = ExInterlockedAddLargeInteger(&big, inc, &lock);
    check("AddLargeInteger previous value", prev.QuadPart == 0x1FFFFFFFFi64, prev.LowPart);
    check("AddLargeInteger carry", big.HighPart == 2 && big.LowPart == 0, big.HighPart);
    check("add calls keep the interrupt flag", (flagsNow() & 0x200) == before, flagsNow());
}

static void bus(void)
{
    UCHAR buffer[8];
    ULONG n, absent;
    UCHAR raw[4];
    n = HalGetBusDataByOffset(PCIConfiguration, 0, 6, buffer, 0, 4);
    check("ByOffset 0 length 4 count", n == 4, n);
    check("ByOffset 0 reads 1b36:0005", n == 4 && *(ULONG *)buffer == 0x00051b36UL, *(ULONG *)buffer);
    n = HalGetBusDataByOffset(PCIConfiguration, 0, 6, buffer, 2, 2);
    check("ByOffset 2 length 2 reads 0005", n == 2 && *(USHORT *)buffer == 5, *(USHORT *)buffer);
    n = HalGetBusDataByOffset(PCIConfiguration, 0, 6, buffer, 0, 0);
    check("ByOffset length 0 gives 0", n == 0, n);
    n = HalGetBusDataByOffset(PCIConfiguration, 0, 6, buffer, 256, 4);
    check("ByOffset at 256 gives 0", n == 0, n);
    n = HalGetBusDataByOffset(PCIConfiguration, 0, 6, buffer, 254, 8);
    check("ByOffset clamps to 256 - Offset", n == 2, n);
    raw[0] = raw[1] = raw[2] = raw[3] = 0x5a;
    absent = HalGetBusData(PCIConfiguration, 0, 20, raw, 4);
    pr98Line(TAG, "reading HalGetBusData absent slot count", absent);
    pr98Line(TAG, "reading HalGetBusData absent slot bytes", *(ULONG *)raw);
    n = HalGetBusDataByOffset(PCIConfiguration, 0, 20, buffer, 0, 4);
    pr98Line(TAG, "reading ByOffset absent slot count", n);
    n = HalGetBusDataByOffset(Cmos, 0, 0, buffer, 0, 4);
    check("ByOffset other bus gives 0", n == 0, n);
}

static void memory(void)
{
    PVOID pool = ExAllocatePool(NonPagedPool, PAGE_SIZE);
    PMDL mdl = pool ? IoAllocateMdl(pool, PAGE_SIZE, FALSE, FALSE, NULL) : NULL;
    PVOID va;
    if (!mdl) {
        check("pool and MDL", 0, 0);
        if (pool) ExFreePool(pool);
        return;
    }
    MmBuildMdlForNonPagedPool(mdl);
    va = MmMapLockedPagesSpecifyCache(mdl, KernelMode, MmCached, NULL, FALSE, NormalPagePriority);
    check("SpecifyCache cached kernel mapping", va != NULL, (ULONG)va);
    if (va) {
        *(volatile ULONG *)pool = 0x98a5a5a5UL;
        check("SpecifyCache mapping aliases the pages", *(volatile ULONG *)va == 0x98a5a5a5UL, *(ULONG *)va);
        MmUnmapLockedPages(va, mdl);
    }
    va = MmMapLockedPagesSpecifyCache(mdl, KernelMode, MmNonCached, NULL, FALSE, NormalPagePriority);
    check("SpecifyCache non-cached refused", va == NULL, (ULONG)va);
    va = MmMapLockedPagesSpecifyCache(mdl, UserMode, MmCached, NULL, FALSE, NormalPagePriority);
    check("SpecifyCache user mode refused", va == NULL, (ULONG)va);
    IoFreeMdl(mdl);
    ExFreePool(pool);
}

static void strings(void)
{
    static const WCHAR in[] = { 'a', 'b', 'z', 0xe0, 0xf7, 0xfe, 'Q' };
    static const WCHAR out[] = { 'A', 'B', 'Z', 0xc0, 0xf7, 0xde, 'Q' };
    UNICODE_STRING s, d;
    WCHAR small[2];
    NTSTATUS status;
    ULONG i, same = 1;
    s.Buffer = (PWSTR)in;
    s.Length = s.MaximumLength = sizeof(in);
    status = RtlUpcaseUnicodeString(&d, &s, TRUE);
    check("Upcase allocating", NT_SUCCESS(status) && d.Length == sizeof(in), (ULONG)status);
    if (NT_SUCCESS(status)) {
        for (i = 0; i < 7; ++i) if (d.Buffer[i] != out[i]) same = 0;
        check("Upcase mapping", same, d.Buffer[3]);
        RtlFreeUnicodeString(&d);
    }
    d.Buffer = small;
    d.Length = 0;
    d.MaximumLength = sizeof(small);
    status = RtlUpcaseUnicodeString(&d, &s, FALSE);
    check("Upcase short destination overflows", status == STATUS_BUFFER_OVERFLOW, (ULONG)status);
}

static void misc(void)
{
    LUID luid;
    ULONG align = KeGetRecommendedSharedDataAlignment();
    PUCHAR cell = (PUCHAR)KeNumberProcessors;
    check("alignment is a power of two", align && !(align & (align - 1)), align);
    check("KeNumberProcessors byte is 1", cell && cell[0] == 1, cell ? cell[0] : 0xffffffffUL);
    pr98Line(TAG, "KeNumberProcessors cell", (ULONG)cell);
    luid.LowPart = 20;                  /* SE_DEBUG_PRIVILEGE */
    luid.HighPart = 0;
    check("SeSinglePrivilegeCheck kernel mode", SeSinglePrivilegeCheck(luid, KernelMode) == TRUE, 0);
    check("SeSinglePrivilegeCheck user mode", SeSinglePrivilegeCheck(luid, UserMode) == FALSE, 0);
}

/* The companion's cells, in pr98gen.py's order. */
static void companion(void)
{
    static const char *const cells[] = { "Cell0", "Cell1", "Cell2", "Cell3", "Cell4", "Cell5" };
    void *mine[6];
    ULONG module = 0, i;
    long rc = loadModule(&module, "C:\\WINDOWS\\SYSTEM\\PR98\\PR98CMP.SYS");
    mine[0] = (void *)IoAllocateMdl;
    mine[1] = (void *)ExInterlockedAddUlong;
    mine[2] = (void *)KeNumberProcessors;
    mine[3] = NULL;                     /* ExfInterlockedInsertHeadList: not imported here */
    mine[4] = (void *)HalGetBusData;
    mine[5] = (void *)HalGetBusDataByOffset;
    check("companion loads", rc == 0 && module, (ULONG)rc);
    if (rc != 0 || !module) return;
    for (i = 0; i < 6; ++i) {
        void **cell = (void **)procAddress(module, cells[i]);
        void *value = cell ? *cell : NULL;
        pr98Line(TAG, cells[i], (ULONG)value);
        if (mine[i]) check("companion cell equals own import", value == mine[i], (ULONG)mine[i]);
        else check("companion cell is bound", value != NULL, (ULONG)value);
    }
    freeModule(module);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path)
{
    PR98_STATE *vxd = findVxd();
    (void)driver;
    (void)path;
    pr98Line(TAG, "DriverEntry, VxD phase", vxd ? vxd->Phase : 0xffffffffUL);
    lists();
    adds();
    bus();
    memory();
    strings();
    misc();
    companion();
    pr98Line(TAG, "failures", failures);
    /* Nothing to serve: the node stays with its entry's answer logged. */
    return STATUS_UNSUCCESSFUL;
}
