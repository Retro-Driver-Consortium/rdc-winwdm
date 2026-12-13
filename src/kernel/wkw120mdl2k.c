/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "wkcc.h"
#include "wdxpmdlcache.h"
#include "wkw120mdl2k.h"

typedef struct {
    LARGE_INTEGER Base, Length;
} WK_MDL2K_RAM;

typedef PVOID (NTAPI *WK_MDL2K_MAP)(PMDL, KPROCESSOR_MODE, MEMORY_CACHING_TYPE,
                                    PVOID, ULONG, MM_PAGE_PRIORITY);
typedef VOID (NTAPI *WK_MDL2K_FLUSH)(BOOLEAN, BOOLEAN);
typedef WK_MDL2K_RAM *(NTAPI *WK_MDL2K_RANGES)(VOID);

#define WK_PTE_VALID 0x01UL
#define WK_PTE_WRITE 0x02UL
#define WK_PTE_USER  0x04UL
#define WK_PTE_DIRTY 0x40UL
#define WK_PTE_COPY_ON_WRITE 0x200UL
#define WK_PTE_SOFTWARE_WRITE 0x800UL
#define WK_PDE_LARGE 0x80UL
#define WK_PTE_BASE  0xc0000000UL
#define WK_PTE_PAT 0x80UL
#define WK_PDE_PAT 0x1000UL
#define WK_MDL2K_WB 6
#define WK_MDL2K_UC 0
#define WK_MDL2K_WC 1

typedef enum {
    WkMdl2kWriteUnknown,
    WkMdl2kWriteUp,
    WkMdl2kWriteSplit
} WK_MDL2K_WRITE_LAYOUT;

static BOOLEAN active, pae, pse;
static WK_MDL2K_WRITE_LAYOUT writeLayout;
static const CCHAR *processorCount;
static ULONG_PTR systemStart, pteEnd, pdeBase;
static ULONG entrySize, directoryShift;
static ULONG pat[2];
static WK_MDL2K_MAP nativeMap;
static WK_MDL2K_FLUSH flushTb;
static WK_MDL2K_RAM *ram;
static KSPIN_LOCK protectLock;

static VOID classifyWriteLayout(VOID);

#if defined(_MSC_VER)
static volatile ULONG *entryAt(ULONG_PTR address)
{
    return (volatile ULONG *)address;
}

static ULONG readCr0(void)
{
    ULONG result;
    __asm { mov eax, cr0 }
    __asm { mov result, eax }
    return result;
}

static void readPat(ULONG *words)
{
    ULONG patLow, patHigh; /* LOW and HIGH are MASM operators */
    __asm { mov ecx, 277h }
    __asm { _emit 0x0f } __asm { _emit 0x32 } /* RDMSR IA32_PAT */
    __asm { mov patLow, eax }
    __asm { mov patHigh, edx }
    words[0] = patLow;
    words[1] = patHigh;
}

static void flushLocalCaches(void) { __asm { wbinvd } }
#elif defined(WKW120_TEST_HOOKS)
extern volatile ULONG *WkMdl2kTestEntry(ULONG_PTR address);
extern ULONG WkMdl2kTestCr0(void);
extern void WkMdl2kTestPat(ULONG *words);
extern void WkMdl2kTestCpu(ULONG *cr4, ULONG *features);
extern void WkMdl2kTestFlushCaches(void);
extern void WkMdl2kTestTouchAlias(PVOID address);
#define entryAt WkMdl2kTestEntry
#define readCr0 WkMdl2kTestCr0
#define readPat WkMdl2kTestPat
#define flushLocalCaches WkMdl2kTestFlushCaches
#else
static volatile ULONG *entryAt(ULONG_PTR address) { (void)address; return NULL; }
static ULONG readCr0(void) { return 0; }
static void readPat(ULONG *words) { (void)words; }
static void flushLocalCaches(void) { }
#endif

static PVOID find(WK_W120_SYSTEM_LOOKUP lookup, const WCHAR *text)
{
    UNICODE_STRING name;
    RtlInitUnicodeString(&name, text);
    return lookup(&name);
}

VOID WkW120Mdl2kInitialize(WK_W120_SYSTEM_LOOKUP lookup, ULONG cr4, ULONG features)
{
    static const WCHAR mapName[] = { 'M','m','M','a','p','L','o','c','k','e','d','P','a','g','e','s',
                                     'S','p','e','c','i','f','y','C','a','c','h','e',0 };
    static const WCHAR flushName[] = { 'K','e','F','l','u','s','h','E','n','t','i','r','e','T','b',0 };
    static const WCHAR rangesName[] = { 'M','m','G','e','t','P','h','y','s','i','c','a','l',
                                        'M','e','m','o','r','y','R','a','n','g','e','s',0 };
    static const WCHAR startName[] = { 'M','m','S','y','s','t','e','m','R','a','n','g','e','S','t','a','r','t',0 };
    static const WCHAR countName[] = { 'K','e','N','u','m','b','e','r','P','r','o','c','e','s','s','o','r','s',0 };
    WK_MDL2K_RANGES getRanges;
    PULONG_PTR start;

    active = (BOOLEAN)(lookup != NULL);
    writeLayout = WkMdl2kWriteUnknown;
    if (ram) {
        ExFreePool(ram);
        ram = NULL;
    }
    if (!active)
        return;
#ifdef WKW120_TEST_HOOKS
    WkMdl2kTestCpu(&cr4, &features);
#endif

    nativeMap = (WK_MDL2K_MAP)find(lookup, mapName);
    flushTb = (WK_MDL2K_FLUSH)find(lookup, flushName);
    processorCount = (const CCHAR *)find(lookup, countName);
    start = (PULONG_PTR)find(lookup, startName);
    systemStart = start && (*start == 0x80000000UL || *start == 0xc0000000UL) ? *start : 0;
    getRanges = (WK_MDL2K_RANGES)find(lookup, rangesName);
    /* RTM RVA 3483b returns a nonpaged copy. Take it at PASSIVE_LEVEL. */
    if (getRanges)
        ram = getRanges();

    pae = (BOOLEAN)((cr4 & 0x20) != 0);
    pse = (BOOLEAN)(pae || (cr4 & 0x10) != 0);
    entrySize = pae ? 8 : 4;
    directoryShift = pae ? 21 : 22;
    pdeBase = pae ? 0xc0600000UL : 0xc0300000UL;
    pteEnd = WK_PTE_BASE + ((ULONG_PTR)1 << 20) * entrySize;
    /* Legacy PWT/PCD use the same first four types as the reset PAT. */
    pat[0] = pat[1] = 0x00070406UL;
    if (features & 0x10000UL)
        readPat(pat);
    KeInitializeSpinLock(&protectLock);
    classifyWriteLayout();
}

BOOLEAN WkW120Mdl2kActive(void)
{
    return active;
}

static BOOLEAN inRam(PFN_NUMBER frame)
{
    const WK_MDL2K_RAM *range;
    WK_U64 address = (WK_U64)frame << 12;
    if (!ram)
        return FALSE;
    for (range = ram; range->Length.QuadPart; ++range) {
        WK_U64 base = (WK_U64)range->Base.QuadPart;
        if (address >= base && address - base < (WK_U64)range->Length.QuadPart)
            return TRUE;
    }
    return FALSE;
}

static volatile ULONG *directoryEntry(ULONG_PTR va)
{
    return entryAt(pdeBase + (va >> directoryShift) * entrySize);
}

static PFN_NUMBER largeBase(volatile ULONG *pde, ULONG low)
{
    if (pae)
        return ((low & 0xffe00000UL) >> 12) | ((pde[1] & 0xfffUL) << 20);
    /* PSE-36 stores physical address bits 39:32 in PDE bits 20:13. */
    return ((low & 0xffc00000UL) >> 12) | ((low & 0x001fe000UL) << 7);
}

/* XP SP3 47984 checks the PFN against its protected large-page ranges.
 * On 2000 include RAM frames covered by any system large page. The KSEG
 * identity map can cover more frames than the three XP boot allocations. */
static ULONG firstLargeAlias(PPFN_NUMBER frames, ULONG count)
{
    ULONG i, j, first = count, directories = 1UL << (32 - directoryShift);
    ULONG framesPerPage = 1UL << (directoryShift - 12);
    if (!pse)
        return count;
    for (i = (ULONG)(systemStart >> directoryShift); i < directories && first; ++i) {
        volatile ULONG *pde = entryAt(pdeBase + i * entrySize);
        ULONG low = *pde;
        PFN_NUMBER base;
        if ((low & (WK_PTE_VALID | WK_PDE_LARGE)) != (WK_PTE_VALID | WK_PDE_LARGE))
            continue;
        base = largeBase(pde, low);
        for (j = 0; j < first; ++j) {
            if (frames[j] - base < framesPerPage && inRam(frames[j])) {
                first = j;
                break;
            }
        }
    }
    return first;
}

static ULONG cacheType(ULONG entry, ULONG patBit)
{
    ULONG index = ((entry >> 3) & 3) | ((entry & patBit) ? 4 : 0);
    return (pat[index >> 2] >> ((index & 3) * 8)) & 7;
}

static PFN_NUMBER pteFrame(volatile ULONG *pte, ULONG low)
{
    return (low >> 12) | (pae ? ((pte[1] & 0xfffUL) << 20) : 0);
}

/* The cache type of the source's own system mapping of a frame, or
 * WK_MDL2K_UNKNOWN when it cannot be read: a user address (its entries
 * belong to whatever process is current), an invalid entry or one that
 * maps another frame. */
#define WK_MDL2K_UNKNOWN 0xffUL
static ULONG backingType(ULONG_PTR va, PFN_NUMBER frame)
{
    volatile ULONG *pde, *pte;
    ULONG low, parent, framesPerPage;
    if (va < systemStart)
        return WK_MDL2K_UNKNOWN;
    pde = directoryEntry(va);
    parent = *pde;
    if (!(parent & WK_PTE_VALID))
        return WK_MDL2K_UNKNOWN;
    if (parent & WK_PDE_LARGE) {
        framesPerPage = 1UL << (directoryShift - 12);
        if (largeBase(pde, parent) + ((va >> 12) & (framesPerPage - 1)) == frame)
            return cacheType(parent, WK_PDE_PAT);
        return WK_MDL2K_UNKNOWN;
    }
    pte = entryAt(WK_PTE_BASE + (va >> 12) * entrySize);
    low = *pte;
    if ((low & WK_PTE_VALID) && pteFrame(pte, low) == frame)
        return cacheType(low, WK_PTE_PAT);
    return WK_MDL2K_UNKNOWN;
}

/* A system PTE mapping lies outside the recursive paging structures. It
 * also cannot be the source address or a leaf under a large system PDE. */
static BOOLEAN aliasSpan(PMDL mdl, ULONG count)
{
    ULONG_PTR address = (ULONG_PTR)mdl->MappedSystemVa, page = address & ~0xfffUL;
    ULONG_PTR last;
    PFN_NUMBER first = *MmGetMdlPfnArray(mdl);
    if (!systemStart || page < systemStart || page == (ULONG_PTR)mdl->StartVa ||
        (first < 0x20000UL && page == 0x80000000UL + ((ULONG_PTR)first << 12)) ||
        (address & 0xfffUL) != mdl->ByteOffset ||
        count - 1 > (0xffffffffUL - page) >> 12)
        return FALSE;
    last = page + (count - 1) * 4096UL;
    return last < WK_PTE_BASE || page >= pteEnd;
}

static volatile ULONG *aliasEntry(ULONG_PTR va)
{
    ULONG parent = *directoryEntry(va);
    if ((parent & (WK_PTE_VALID | WK_PTE_WRITE | WK_PTE_USER | WK_PDE_LARGE)) != (WK_PTE_VALID | WK_PTE_WRITE))
        return NULL;
    return entryAt(WK_PTE_BASE + (va >> 12) * entrySize);
}

static VOID classifyWriteLayout(VOID)
{
#if defined(_MSC_VER) || defined(WKW120_TEST_HOOKS)
    const ULONG required = WK_PTE_VALID | WK_PTE_WRITE;
    const ULONG mask = required | WK_PTE_USER | WK_PTE_COPY_ON_WRITE;
    PVOID page, alias;
    PMDL mdl;
    PFN_NUMBER frame;
    volatile ULONG *pte;
    ULONG low;
    const char *reason;

    if (!nativeMap || !systemStart || KeGetCurrentIrql() != PASSIVE_LEVEL) {
        reason = !nativeMap ? "native cache mapper unavailable" :
                 !systemStart ? "system address range unavailable" : "initialization above PASSIVE_LEVEL";
        goto unknown;
    }
    page = ExAllocatePoolWithTag(NonPagedPool, PAGE_SIZE, 0x32504b57UL);
    if (!page) {
        reason = "witness page allocation failed";
        goto unknown;
    }
    mdl = IoAllocateMdl(page, PAGE_SIZE, FALSE, FALSE, NULL);
    if (!mdl) {
        ExFreePool(page);
        reason = "witness MDL allocation failed";
        goto unknown;
    }
    reason = "witness page lock failed";
#ifdef _MSC_VER
    __try {
        MmProbeAndLockPages(mdl, KernelMode, IoModifyAccess);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        goto freeMdl;
    }
#else
    MmProbeAndLockPages(mdl, KernelMode, IoModifyAccess);
#endif
    if (!(mdl->MdlFlags & MDL_PAGES_LOCKED))
        goto freeMdl;
    frame = *MmGetMdlPfnArray(mdl);
    mdl->MdlFlags |= MDL_MAPPING_CAN_FAIL;
    /* As in MapCache, native type 3 uses the cached PTE template and
     * bypasses the single-page direct mapping shortcut. */
    alias = nativeMap(mdl, KernelMode, (MEMORY_CACHING_TYPE)3,
                      NULL, FALSE, NormalPagePriority);
    reason = "native witness mapping failed";
    if (alias) {
        reason = "unexpected witness PTE or PFN";
        if ((mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) && mdl->MappedSystemVa == alias &&
            aliasSpan(mdl, 1)) {
            pte = aliasEntry((ULONG_PTR)alias);
            low = pte ? *pte : 0;
            if ((low & mask) == required && pteFrame(pte, low) == frame) {
                /* Sample the writable template after a store through the
                 * alias. SP3 uses 0063h on UP and 0863h on MP (record 0042). */
#ifdef WKW120_TEST_HOOKS
                WkMdl2kTestTouchAlias(alias);
#else
                *(volatile UCHAR *)alias = 0;
#endif
                reason = "unexpected witness PTE or PFN after the store";
                low = *pte;
                if ((low & (mask | WK_PTE_DIRTY)) == (required | WK_PTE_DIRTY) &&
                    pteFrame(pte, low) == frame)
                    writeLayout = (low & WK_PTE_SOFTWARE_WRITE) ? WkMdl2kWriteSplit : WkMdl2kWriteUp;
            }
        }
        MmUnmapLockedPages(alias, mdl);
    }
    MmUnlockPages(mdl);
freeMdl:
    IoFreeMdl(mdl);
    ExFreePool(page);
    if (writeLayout != WkMdl2kWriteUnknown)
        return;
unknown:
    DbgPrint("WKW120: Windows 2000 MDL write layout unknown: %s\n", reason);
#else
    DbgPrint("WKW120: Windows 2000 MDL write layout unknown: classifier unavailable\n");
#endif
}

PVOID NTAPI WkW120Mdl2kMapCache(PMDL mdl, KPROCESSOR_MODE mode, MEMORY_CACHING_TYPE cache,
    PVOID base, ULONG bugcheck, MM_PAGE_PRIORITY priority)
{
    /* XP SP3 7a6a8 has the same six entries for RAM and MDL_IO_SPACE. */
    static const ULONG types[] = { WK_MDL2K_UC, WK_MDL2K_WB, WK_MDL2K_WC,
                                    WK_MDL2K_WB, WK_MDL2K_UC, WK_MDL2K_WC };
    ULONG count, i, translated, requested, effective, chosen, expectedBits, low;
    MEMORY_CACHING_TYPE nativeType;
    PPFN_NUMBER frames;
    ULONG_PTR va, start;
    PVOID mapped, previous;
    volatile ULONG *pte;

    if (!active || !nativeMap)
        return NULL;
    if (mode != KernelMode)
        return nativeMap(mdl, mode, cache, base, bugcheck, priority);
    if (!mdl || !systemStart || KeGetCurrentIrql() > DISPATCH_LEVEL ||
        (ULONG)cache >= sizeof(types) / sizeof(types[0]) ||
        (mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) ||
        !(mdl->MdlFlags & (MDL_PAGES_LOCKED | MDL_PARTIAL | MDL_SOURCE_IS_NONPAGED_POOL)))
        return NULL;
    /* XP SP3 1780b never tests MDL_SOURCE_IS_NONPAGED_POOL: a pool MDL
     * (MmBuildMdlForNonPagedPool) gets a fresh system-PTE alias too. */
    count = WkXpMdlFrameCount(mdl);
    start = (ULONG_PTR)mdl->StartVa;
    if (!count || (start & 0xfffUL) || start > 0xffffffffUL - (count - 1) * 4096UL)
        return NULL;
    frames = MmGetMdlPfnArray(mdl);
    requested = types[cache];
    translated = requested == WK_MDL2K_WB ? 1 : requested == WK_MDL2K_WC ? 2 : 0;
    if (!ram && (requested != WK_MDL2K_WB || (mdl->MdlFlags & MDL_IO_SPACE)))
        return NULL;
    for (i = 0; i < count; ++i)
        if (frames[i] == (PFN_NUMBER)-1 || (!pae && frames[i] > 0xfffffUL))
            return NULL;
    if (translated != 1) {
        i = firstLargeAlias(frames, count);
        if (i != count) {
            if (bugcheck && !(mdl->MdlFlags & MDL_MAPPING_CAN_FAIL))
                KeBugCheckEx(0x1a, 0x1000, (ULONG_PTR)mdl, frames[i], translated);
            return NULL;
        }
    }

    chosen = requested;
    for (i = 0, va = start; i < count; ++i, va += 4096UL) {
        effective = requested;
        /* RAM keeps the type of its own mapping (Microsoft's
         * MEMORY_CACHING_TYPE page: no differently cached aliases). Where
         * that type cannot be read, a cached request is what the native
         * mapper itself would make; any other is refused for a RAM frame
         * before an alias exists. Frames outside RAM take the caller's type.
         * Without the RAM list (only cached requests of RAM reach here) a
         * page not marked I/O counts as RAM. */
        if (ram ? inRam(frames[i]) : !(mdl->MdlFlags & MDL_IO_SPACE)) {
            effective = backingType(va, frames[i]);
            if (effective == WK_MDL2K_UNKNOWN) {
                if (requested != WK_MDL2K_WB)
                    return NULL;
                effective = requested;
            }
        }
        if (i && chosen != effective)
            return NULL; /* RTM accepts one cache template for the whole MDL. */
        chosen = effective;
    }
    switch (chosen) {
    case WK_MDL2K_UC: nativeType = MmNonCached; expectedBits = 0x18; break;
    case WK_MDL2K_WC: nativeType = MmWriteCombined; expectedBits = 0x08; break;
    case WK_MDL2K_WB: nativeType = (MEMORY_CACHING_TYPE)3; expectedBits = 0; break;
    default: return NULL;
    }
    if (cacheType(expectedBits, WK_PTE_PAT) != chosen)
        return NULL;
    if (requested != WK_MDL2K_WB) {
        if (!flushTb)
            return NULL;
        flushTb(FALSE, TRUE);
        /* XP SP3 47a11 flushes TB and caches before installing these
         * aliases. 2000 exposes a TB broadcast but no cache broadcast. */
        if (processorCount && *processorCount == 1)
            flushLocalCaches();
    }

    /* RTM 36ba5 only shortcuts value 1. Value 3 selects the cached PTE
     * template without that shortcut. The native allocator applies priority
     * before its exhaustion policy and honors MDL_MAPPING_CAN_FAIL. */
    previous = mdl->MappedSystemVa;
    mapped = nativeMap(mdl, mode, nativeType,
                       base, (ULONG)(bugcheck && !(mdl->MdlFlags & MDL_MAPPING_CAN_FAIL)), priority);
    if (!mapped)
        return NULL;
    if ((mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA) && mdl->MappedSystemVa == mapped &&
        aliasSpan(mdl, count)) {
        va = (ULONG_PTR)mapped & ~0xfffUL;
        for (i = 0; i < count; ++i, va += 4096UL) {
            pte = aliasEntry(va);
            low = pte ? *pte : 0;
            if ((low & (WK_PTE_VALID | WK_PTE_USER)) != WK_PTE_VALID ||
                pteFrame(pte, low) != frames[i] || cacheType(low, WK_PTE_PAT) != chosen)
                break;
        }
        if (i == count)
            return mapped;
    }
    /* RTM 36edd also owns the shortcut case and clears its MDL flags. */
    MmUnmapLockedPages(mapped, mdl);
    mdl->MappedSystemVa = previous;
    return NULL;
}

PVOID NTAPI WkW120Mdl2kMap(PMDL mdl, KPROCESSOR_MODE mode)
{
    return WkW120Mdl2kMapCache(mdl, mode, MmCached, NULL, TRUE, (MM_PAGE_PRIORITY)0x20);
}

NTSTATUS NTAPI WkW120Mdl2kProtect(PMDL mdl, ULONG protect)
{
    ULONG count, i, bits, before, after, observed;
    ULONG_PTR va, first;
    volatile ULONG *pte;
    PPFN_NUMBER frames;
    KIRQL old;
    NTSTATUS status = (NTSTATUS)0xc0000019L; /* STATUS_NOT_MAPPED_VIEW */

    /* XP SP3 5f85e checks the mapping before the protection mask. */
    if (!mdl || !(mdl->MdlFlags & MDL_MAPPED_TO_SYSTEM_VA))
        return status;
    switch (protect) {
    case 0x02: /* PAGE_READONLY */
    case 0x10: /* PAGE_EXECUTE */
    case 0x20: /* PAGE_EXECUTE_READ */
        bits = 0;
        break;
    case 0x04: /* PAGE_READWRITE */
    case 0x40: /* PAGE_EXECUTE_READWRITE */
        bits = WK_PTE_WRITE | WK_PTE_DIRTY;
        break;
    case 0x01: /* PAGE_NOACCESS needs the XP protected-PTE fault/unmap paths. */
        bits = 0;
        break;
    default:
        return (NTSTATUS)0xc0000045L; /* STATUS_INVALID_PAGE_PROTECTION */
    }
    if (KeGetCurrentIrql() > DISPATCH_LEVEL)
        return STATUS_INVALID_PARAMETER;
    if (protect == 0x01 || !flushTb || !(readCr0() & 0x10000UL))
        return STATUS_NOT_SUPPORTED;
    if (!bits && writeLayout != WkMdl2kWriteUp)
        return STATUS_NOT_SUPPORTED;
    if (bits && writeLayout == WkMdl2kWriteSplit)
        bits |= WK_PTE_SOFTWARE_WRITE;
    count = WkXpMdlFrameCount(mdl);
    /* A pool MDL mapped here has a fresh alias; aliasSpan refuses its
     * source VA (StartVa) and large or shortcut addresses. */
    if (!count || !aliasSpan(mdl, count))
        return status;
    frames = MmGetMdlPfnArray(mdl);
    first = (ULONG_PTR)mdl->MappedSystemVa & ~0xfffUL;
    old = KfAcquireSpinLock(&protectLock);
    /* The owner must keep the MDL mapped for the call. Check the whole
     * span first so a refusal never leaves part of an alias protected. */
    for (i = 0, va = first; i < count; ++i, va += 4096UL) {
        pte = aliasEntry(va);
        if (!pte)
            goto done;
        before = *pte;
        if (!(before & WK_PTE_VALID)) {
            KeBugCheckEx(0x1a, 0x1235, (ULONG_PTR)mdl,
                         WK_PTE_BASE + (va >> 12) * entrySize, before);
            goto done;
        }
        if ((before & WK_PTE_USER) || pteFrame(pte, before) != frames[i])
            goto done;
    }
    for (i = 0, va = first; i < count; ++i, va += 4096UL) {
        pte = entryAt(WK_PTE_BASE + (va >> 12) * entrySize);
        before = *pte;
        do {
            /* Hardware can set Accessed/Dirty concurrently. Only low
             * dword protection changes, leaving PAE's high PFN and NX. */
            after = (before & ~WK_PTE_WRITE) | bits;
            observed = (ULONG)WK_CMPXCHG(pte, (LONG)after, (LONG)before);
            if (observed == before)
                break;
            before = observed;
        } while (TRUE);
    }
    flushTb(TRUE, TRUE);
    status = STATUS_SUCCESS;
done:
    KfReleaseSpinLock(&protectLock, old);
    return status;
}
