/* WKN6R.SYS glue tests: route B on the 98 family over NDIS.VXD's NDIS 5.0
 * (design record 0119, sections 4.6 to 4.9), on the route C test's fakes.
 * NDIS.VXD is modelled as the record has it: its registration sets the
 * dispatch entries and (in the first runs) no AddDevice and no unload entry,
 * it makes the adapter's FDO itself and initializes the miniport inside the
 * start IRP; its buffers are its own NDIS_BUFFERs.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#if defined(__GNUC__)
/* The route C test's helpers this suite does not use. */
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#endif
#include <stdlib.h>
/* Let the shared pool fake return a deliberately offset backing address. */
static void *route9xMalloc(size_t bytes);
static void route9xFree(void *memory);
#define malloc route9xMalloc
#define free route9xFree
#define WKN6_TRACE
#define ASSERT assert
static int nativeRwLock = 1;
#include "wkn6sys_test.c"
#undef malloc
#undef free

#ifndef WKN6_ROUTE_9X
#error "build with -DWKN6_ROUTE_9X"
#endif

static int offsetNextPool;
static unsigned char *offsetPool;

static void *route9xMalloc(size_t bytes)
{
    if (!offsetNextPool) return malloc(bytes);
    offsetNextPool = 0;
    CHECK(!offsetPool);
    offsetPool = malloc(bytes + 4);
    CHECK(offsetPool && !((ULONG_PTR)offsetPool & 7));
    return offsetPool + 4;
}

static void route9xFree(void *memory)
{
    if (offsetPool && memory == offsetPool + 4) {
        memory = offsetPool;
        offsetPool = NULL;
    }
    free(memory);
}

static ULONG vmmVersion = 0x045a;
static const char *vmmVersionNumber = "4.90.3000";
static unsigned versionProbes, versionOpens, versionReads, versionCloses;
static ULONG vmmPageLimit = SYS9X_PAGE_CAP / SYS9X_PAGE;
static ULONG vmmLastPages, vmmAllocations, vmmReleases, vmmPteReads;
static ULONG vmmBadPteAt, vmmBadPteFlags;
static unsigned vmmFailures, vmmReleaseFailures, vmmMisaligned, vmmReserveAllocations;
/* A page whose entry another owner has taken (me0e/DIAG.md), and its entry. */
static ULONG vmmSwapPage, vmmSwapPte;
static int vmmProbeCap;
static struct {
    void *Raw;
    PVOID Base;
    ULONG Pages;
} vmmBlocks[4];
static enum { NO_REUSE, ROUTED_REUSE, NATIVE_REUSE } vmmReuse;
static void *reuseRaw;
static PVOID reuseBase;

static void exerciseReleaseReuse(PVOID base, ULONG releasingHandle);

ULONG WK_CDECL WkN6RVmmVersion(void)
{
    CHECK(currentIrql == PASSIVE_LEVEL);
    ++versionProbes;
    return vmmVersion;
}

long WK_CDECL WkN6RVmmRegOpen(unsigned long root, const char *name, unsigned long *key)
{
    CHECK(root == 0x80000002UL && !strcmp(name, "Software\\Microsoft\\Windows\\CurrentVersion"));
    CHECK(currentIrql == PASSIVE_LEVEL);
    ++versionOpens;
    if (!vmmVersionNumber) return 2;
    *key = 7;
    return 0;
}

long WK_CDECL WkN6RVmmRegRead(unsigned long key, const char *name, unsigned long *reserved,
    unsigned long *type, void *buffer, unsigned long *length)
{
    size_t bytes = strlen(vmmVersionNumber) + 1;
    CHECK(key == 7 && !strcmp(name, "VersionNumber") && !reserved && *length >= bytes);
    ++versionReads;
    memcpy(buffer, vmmVersionNumber, bytes);
    *length = bytes;
    *type = 1;
    return 0;
}

long WK_CDECL WkN6RVmmRegClose(unsigned long key)
{
    CHECK(key == 7);
    ++versionCloses;
    return 0;
}

/* VMM's _GetFreePageCount: EDX the lockable pages (1 GiB unless a test
 * lowers it), EAX the free ones. */
static ULONG vmmLockablePages = 0x40000UL;
ULONGLONG WK_CDECL WkN6RVmmFreePageCounts(ULONG flags)
{
    CHECK(!flags && currentIrql == PASSIVE_LEVEL);
    return ((ULONGLONG)vmmLockablePages << 32) | vmmLockablePages;
}

ULONG WK_CDECL WkN6RVmmPageAllocate(ULONG pages, PVOID *base)
{
    unsigned i;
    CHECK(currentIrql == PASSIVE_LEVEL && pages);
    CHECK(sys9xPageCharge >= pages * SYS9X_PAGE);
    ++vmmAllocations;
    if (sys9xReserveState == SYS9X_RESERVE_CREATING) ++vmmReserveAllocations;
    vmmLastPages = pages;
    /* The cap block itself (the reserve's blocks stand outside the cap). */
    if (vmmProbeCap && pages == SYS9X_PAGE_CAP / SYS9X_PAGE) {
        CHECK(sys9xPageAcquiring && !sys9xPagesStop());
        CHECK(sys9xPageCharge - sys9xPageExempt == SYS9X_PAGE_CAP);
        CHECK(!NdisAllocateMemoryWithTagPriority(NULL, SYS9X_PAGE, 9, 0));
    }
    if (pages > vmmPageLimit || vmmFailures) {
        if (vmmFailures) --vmmFailures;
        *base = (PVOID)(ULONG_PTR)1;   /* EDX is undefined on failure. */
        return 0;
    }
    for (i = 0; i < sizeof(vmmBlocks) / sizeof(vmmBlocks[0]); ++i) {
        if (!vmmBlocks[i].Raw) {
            vmmBlocks[i].Raw = reuseRaw ? reuseRaw : malloc(pages * SYS9X_PAGE + SYS9X_PAGE);
            reuseRaw = NULL;
            CHECK(vmmBlocks[i].Raw);
            vmmBlocks[i].Base = (PVOID)(((ULONG_PTR)vmmBlocks[i].Raw + SYS9X_PAGE_MASK) &
                ~(ULONG_PTR)SYS9X_PAGE_MASK);
            vmmBlocks[i].Pages = pages;
            *base = (PUCHAR)vmmBlocks[i].Base + vmmMisaligned;
            return i + 1;
        }
    }
    CHECK(0);
    return 0;
}

ULONG WK_CDECL WkN6RVmmPageFree(ULONG handle, ULONG flags)
{
    CHECK(currentIrql == PASSIVE_LEVEL && !flags);
    CHECK(handle > 0 && handle <= sizeof(vmmBlocks) / sizeof(vmmBlocks[0]));
    CHECK(vmmBlocks[handle - 1].Raw && sys9xPageCharge >= vmmBlocks[handle - 1].Pages * SYS9X_PAGE);
    ++vmmReleases;
    /* The cap block (the reserve may be released after it at the stop). */
    if (vmmProbeCap && sys9xPageCharge - sys9xPageExempt == SYS9X_PAGE_CAP) {
        CHECK(!NdisAllocateMemoryWithTagPriority(NULL, SYS9X_PAGE, 9, 0));
    }
    if (vmmReleaseFailures) {
        --vmmReleaseFailures;
        return 0;
    }
    if (vmmReuse != NO_REUSE) {
        CHECK(!reuseRaw && !reuseBase && vmmBlocks[handle - 1].Pages == 1);
        reuseRaw = vmmBlocks[handle - 1].Raw;
        /* Keep this handle occupied until the release returns. */
        vmmBlocks[handle - 1].Pages = 0;
        exerciseReleaseReuse(vmmBlocks[handle - 1].Base, handle);
        CHECK(!reuseRaw && !reuseBase);
        vmmBlocks[handle - 1].Raw = NULL;
    } else {
        free(vmmBlocks[handle - 1].Raw);
        vmmBlocks[handle - 1].Raw = NULL;
    }
    return 1;
}

ULONG WK_CDECL WkN6RVmmCopyPtes(ULONG page, ULONG count, PULONG pte, ULONG flags)
{
    unsigned i;
#ifdef WKN6_PAGEWATCH
    /* Only the watch reads again at the layer's entries, DISPATCH_LEVEL among them. */
    CHECK((currentIrql == PASSIVE_LEVEL || (sys9xWatching && currentIrql <= DISPATCH_LEVEL)) &&
        count == 1 && !flags);
#else
    CHECK(currentIrql == PASSIVE_LEVEL && count == 1 && !flags);
#endif
    for (i = 0; i < sizeof(vmmBlocks) / sizeof(vmmBlocks[0]); ++i) {
        ULONG first = (ULONG)((ULONG_PTR)vmmBlocks[i].Base >> 12);
        if (vmmBlocks[i].Raw && page - first < vmmBlocks[i].Pages) {
            ++vmmPteReads;
            *pte = ((0x200UL + 2 * (page - first)) << 12) | 0x267UL;
            if (vmmSwapPage && page == vmmSwapPage) *pte = vmmSwapPte;
            if (vmmPteReads == vmmBadPteAt) {
                *pte ^= vmmBadPteFlags;
                return vmmBadPteFlags != 0;
            }
            return 1;
        }
    }
    CHECK(0);
    return 0;
}

static const char *levelSetting;
static char e9[1 << 22];
static size_t e9Length;
static int bufferPoolToken, failBuffer, failIrp;
static unsigned bufferPools, buffersOut, bufferQueries, bufferAddressQueries, maps, irpsOut;
static PVOID mapAnswer;

const char *WkN6Sys9xLevelText(void) { return levelSetting; }

static const char *driverDescription;
static PCWSTR driverInstanceName;
PCWSTR WkN6Sys9xDriverInstanceName(void) { return driverInstanceName; }
const char *WkN6Sys9xDriverDescription(void) { return driverDescription; }

static void checkVendorDescription(const char *expected)
{
    char answer[127];
    unsigned used = 0, needed = 0, completed = queryDone;

    memset(answer, 'x', sizeof(answer));
    CHECK(native.QueryInformationHandler(nativeContext, WKN6_OID_GEN_VENDOR_DESCRIPTION,
        answer, sizeof(answer), &used, &needed) == WKN6_STATUS_PENDING);
    IMAGE_FROM_WORKER();
    CHECK(queryDone == completed + 1 && !pendingOid);
    CHECK(used == strlen(expected) + 1 && !memcmp(answer, expected, used));
}

/* WKN51.VXD's side of record 0119, section 4.7: the devnode of the PDO and
 * the removal listener it calls before NDIS.VXD's configuration handler. */
#define TEST_DEVNODE 0x00c0de00UL
static WKN6_9X_REMOVAL removalListener;
static unsigned listenCalls;
static int listenerBusy;
ULONG WkN6Sys9xDevNode(PDEVICE_OBJECT device) { return device ? TEST_DEVNODE : 0; }
#include "../kernel/wkw120vxd.h"

static int qualified, seMode, seReady, seLive, seSecondQualified, seSlotsFull;
static DEVICE_OBJECT seSecondPdo, seSecondFdo;
static WKN6_9X_SE_REMOVAL seListener[2];

int WkN6Sys9xNativeRwLock(void) { return nativeRwLock; }
int WkN6Sys9xSeRegistration(void) { return seMode ? 1 + seReady : 0; }

ULONG WkN6Sys9xRouteSeDevNode(PDEVICE_OBJECT device, WKN6_9X_SE_REMOVAL listener)
{
    if (seSlotsFull) return 0;
    if (device == &seSecondPdo) {
        CHECK(!seSecondQualified);
        seSecondQualified = 1;
        seListener[1] = listener;
        return TEST_DEVNODE + 1;
    }
    seListener[0] = listener;
    return WkN6Sys9xRouteDevNode(device);
}

ULONG WkN6Sys9xRouteDevNode(PDEVICE_OBJECT device)
{
    CHECK(device && !qualified);
    qualified = 1;
    return TEST_DEVNODE;
}

void WkN6Sys9xDropDevNode(ULONG node)
{
    if (node == TEST_DEVNODE + 1) {
        CHECK(seSecondQualified);
        seSecondQualified = 0;
        seListener[1] = NULL;
    } else {
        CHECK(qualified && node == TEST_DEVNODE);
        qualified = 0;
        seListener[0] = NULL;
    }
}

int WkN6Sys9xListenRemoval(WKN6_9X_REMOVAL listener, ULONG node)
{
    if (!listener) {
        CHECK(!node);
        removalListener = NULL;
        return !listenerBusy;
    }
    CHECK(qualified && node == TEST_DEVNODE);
    ++listenCalls;
    removalListener = listener;
    return 1;
}

void WkN6Sys9xTracePair(const char *first, ULONG one, const char *second, ULONG two)
{
    int n = snprintf(e9 + e9Length, sizeof(e9) - e9Length, "%s%08lx%s%08lx\n", first, one & 0xffffffffUL,
        second, two & 0xffffffffUL);
    assert(n > 0 && (size_t)n < sizeof(e9) - e9Length);
    e9Length += (size_t)n;
}

void WkN6Sys9xTrace(const char *label, ULONG value)
{
    int n = snprintf(e9 + e9Length, sizeof(e9) - e9Length, "%s%08lx\n", label, value & 0xffffffffUL);
    assert(n > 0 && (size_t)n < sizeof(e9) - e9Length);
    e9Length += (size_t)n;
}

VOID NdisAllocateBufferPool(PNDIS_STATUS status, PNDIS_HANDLE pool, UINT count)
{
    CHECK(count == SYS_PACKETS && !bufferPools);
    ++bufferPools;
    *pool = &bufferPoolToken;
    *status = NDIS_STATUS_SUCCESS;
}

VOID NdisFreeBufferPool(NDIS_HANDLE pool)
{
    CHECK(pool == &bufferPoolToken && bufferPools == 1 && !buffersOut);
    --bufferPools;
}

/* NDIS.VXD's buffer: modelled as an MDL that leads with the link. */
VOID NdisAllocateBuffer(PNDIS_STATUS status, PNDIS_BUFFER *buffer, NDIS_HANDLE pool, PVOID address, UINT length)
{
    CHECK(pool == &bufferPoolToken && address && length);
    if (failBuffer) {
        failBuffer = 0;
        *buffer = NULL;
        *status = SYS_NDIS_FAILURE;
        return;
    }
    *buffer = ExAllocatePoolWithTag(NonPagedPool, sizeof(MDL), 0);
    memset(*buffer, 0, sizeof(MDL));
    (*buffer)->StartVa = (*buffer)->MappedSystemVa = address;
    (*buffer)->ByteCount = length;
    ++buffersOut;
    *status = NDIS_STATUS_SUCCESS;
}

VOID NdisFreeBuffer(PNDIS_BUFFER buffer)
{
    CHECK(buffersOut && buffer);
    --buffersOut;
    ExFreePool(buffer);
}

VOID NdisQueryBuffer(PNDIS_BUFFER buffer, PVOID *address, PUINT length)
{
    ++bufferQueries;
    if (address) {
        ++bufferAddressQueries;
        *address = buffer->MappedSystemVa;
    }
    *length = buffer->ByteCount;
}

PVOID MmMapLockedPages(PMDL mdl, KPROCESSOR_MODE mode)
{
    (void)mdl;
    CHECK(mode == KernelMode);
    ++maps;
    return mapAnswer;
}

PIRP IoAllocateIrp(CCHAR size, BOOLEAN charge)
{
    PIRP irp;
    CHECK(size == 1 && !charge && currentIrql == PASSIVE_LEVEL);
    if (failIrp) {
        failIrp = 0;
        return NULL;
    }
    irp = ExAllocatePoolWithTag(NonPagedPool, sizeof(*irp), 0);
    memset(irp, 0, sizeof(*irp));
    irp->StackCount = size;
    irp->CurrentLocation = (CCHAR)(size + 1);
    irp->Current = &irp->Stack[(int)size];
    ++irpsOut;
    return irp;
}

VOID IoFreeIrp(PIRP irp)
{
    CHECK(irpsOut);
    --irpsOut;
    ExFreePool(irp);
}

static int traced(const char *line)
{
    return strstr(e9, line) != NULL;
}

/* NDIS.VXD's own FDO above the bus stack (it calls no AddDevice of ours). */
static VOID nativeFdo(void)
{
    CHECK(!lowerFilter.AttachedDevice);
    CHECK(IoAttachDeviceToDeviceStack(&fdo, &pdo) == &lowerFilter && fdo.StackSize == 3);
}

static VOID runExecutiveItem(void)
{
    PWORK_QUEUE_ITEM item = queuedWorkItem;
    CHECK(item && currentIrql == PASSIVE_LEVEL && !queuedWork);
    queuedWorkItem = NULL;
    item->WorkerRoutine(item->Parameter);
}

/* NDIS.VXD's memory calls under the route's own string form, and the
 * processor stall under its stall form (record 0119, section 4.3). */
static unsigned stringBlocks, stringAllocCalls, stalls;
static ULONG lastStall;
static int failStringMemory;
static UINT lastStringLength;

NDIS_STATUS NdisAllocateMemoryWithTag(PVOID *address, UINT length, ULONG tag)
{
    CHECK(address && length && tag == SYS9X_STRING_TAG);
    ++stringAllocCalls;
    lastStringLength = length;
    if (failStringMemory) {
        failStringMemory = 0;
        /* Native refusal may leave the caller's output untouched. */
        return SYS_NDIS_FAILURE;
    }
    *address = reuseBase ? reuseBase : malloc(length);
    CHECK(*address != NULL);
    memset(*address, 0xcc, length);
    ++stringBlocks;
    return NDIS_STATUS_SUCCESS;
}

VOID NdisFreeMemory(PVOID address, UINT length, UINT flags)
{
    CHECK(address && length && stringBlocks);
    --stringBlocks;
    if (address == reuseBase) {
        CHECK(length == SYS9X_PAGE - 1 && flags == 0x20);
        free(reuseRaw);
        reuseRaw = reuseBase = NULL;
    } else {
        CHECK(!flags);
        free(address);
    }
}

static void exerciseReleaseReuse(PVOID base, ULONG releasingHandle)
{
    SYS9X_PAGES *releasing;
    PVOID reused;
    ULONG badFrees = sys9xBadPageFrees;
    int routed = vmmReuse == ROUTED_REUSE;

    vmmReuse = NO_REUSE;
    for (releasing = sys9xPages; releasing; releasing = releasing->Next)
        if (releasing->Handle == releasingHandle) break;
    CHECK(releasing && releasing != sys9xPages);
    CHECK(releasing->State == SYS9X_PAGE_RELEASING && !releasing->Base);
    CHECK(sys9xPageCharge == 2 * SYS9X_PAGE);
    if (routed) {
        reused = sysAllocate(SYS9X_PAGE, 9);
        CHECK(reused == base && sys9xPageCharge == 3 * SYS9X_PAGE);
        CHECK(sys9xPages->Base == (ULONG_PTR)reused && sys9xPages->Handle != releasingHandle);
        sysFree(reused);
        CHECK(sys9xPages->State == SYS9X_PAGE_PENDING);
    } else {
        reuseBase = base;
        CHECK(NdisAllocateMemoryWithTag(&reused, SYS9X_PAGE - 1, SYS9X_STRING_TAG) ==
            NDIS_STATUS_SUCCESS);
        CHECK(reused == base && stringBlocks == 1);
        /* Recorded as the route's own native allocations are (wkn6rlive.h). */
        WkN6Sys9xLiveAdd(reused, 0);
        sys9xFreeMemory(reused, SYS9X_PAGE - 1, 0x20);
        CHECK(!stringBlocks);
    }
    CHECK(sys9xBadPageFrees == badFrees);
}

VOID KeStallExecutionProcessor(ULONG microseconds)
{
    ++stalls;
    lastStall = microseconds;
}

/* The loader's stall form (wkn6load9x.c), which NdisStallExecution takes on
 * the 98 family (record 0119, amendment "Stall polls at PASSIVE_LEVEL"). */
static unsigned formStalls;
void WkN6Sys9xStall(ULONG microseconds)
{
    ++formStalls;
    lastStall = microseconds;
}

/* The three names the 98 family's NDIS.VXD lacks resolve to the route's
 * forms even with a native resolver that would answer them. */
static PVOID nativeAnswer(PVOID context, const char *module, const char *name, unsigned ordinal)
{
    (void)context; (void)module; (void)name; (void)ordinal;
    return (PVOID)nativeAnswer;
}

static VOID exerciseStrings(void)
{
    typedef VOID (__stdcall *INIT_STRING)(PNDIS_STRING, PUCHAR);
    typedef VOID (__stdcall *FREE_STRING)(NDIS_STRING);
    typedef VOID (__stdcall *STALL)(UINT);
    const char *modern[] = { "NdisMRegisterMiniportDriver" };
    WKPB_RESOLVER native, route;
    INIT_STRING init;
    FREE_STRING release;
    STALL stall;
    NDIS_STRING s;
    char longText[0x8001];
    UCHAR high[] = { 'a', 0xe9, 'z', 0 };
    memset(&native, 0, sizeof(native));
    native.Callback = nativeAnswer;
    CHECK(WkN6SysSelectResolver(modern, 1, &native, &route));
    init = (INIT_STRING)route.Callback(route.Context, "ndis.sys", "NdisInitializeString", 0);
    release = (FREE_STRING)route.Callback(route.Context, "NDIS.SYS", "NdisFreeString", 0);
    stall = (STALL)route.Callback(route.Context, "ndis.sys", "NdisStallExecution", 0);
    CHECK(init == sys9xInitializeString && release == sys9xFreeString && stall == sys9xStallExecution);
    CHECK(route.Callback(route.Context, "ndis.sys", "NdisInitAnsiString", 0) == (PVOID)nativeAnswer);

    init(&s, (PUCHAR)"Realtek");
    CHECK(stringBlocks == 1 && s.Length == 14 && s.MaximumLength == 16);
    CHECK(s.Buffer[0] == L'R' && s.Buffer[6] == L'k' && s.Buffer[7] == 0);
    release(s);
    CHECK(!stringBlocks);
    init(&s, high);                      /* each byte widened as it stands */
    CHECK(s.Length == 6 && s.Buffer[1] == 0xe9 && s.Buffer[3] == 0);
    release(s);
    init(&s, (PUCHAR)"");
    CHECK(stringBlocks == 1 && !s.Length && s.MaximumLength == 2 && s.Buffer && !s.Buffer[0]);
    release(s);
    s.Length = s.MaximumLength = 9;
    s.Buffer = (PWSTR)longText;
    init(&s, NULL);
    CHECK(!s.Length && !s.MaximumLength && !s.Buffer && !stringBlocks);
    release(s);                          /* nothing to free */
    failStringMemory = 1;
    init(&s, (PUCHAR)"x");
    CHECK(!failStringMemory && !s.Length && !s.MaximumLength && !s.Buffer && !stringBlocks);
    init(NULL, (PUCHAR)"x");
    CHECK(!stringBlocks);
    memset(longText, 'q', sizeof(longText) - 1);
    longText[sizeof(longText) - 1] = 0;
    init(&s, (PUCHAR)longText);          /* held to what a USHORT length can say */
    CHECK(s.Length == 0x7ffe * 2 && s.MaximumLength == 0xfffe && s.Buffer[0x7ffe] == 0);
    release(s);
    CHECK(!stringBlocks);

    stall(25);
    CHECK(formStalls == 1 && !stalls && lastStall == 25);
}

/* The NDIS 5 timers (record 0119, section 4.10): every name is the layer's,
 * even with a native resolver that would answer it, so a miniport timer an
 * image sets through NdisSetTimer (the DDKs' NdisMSetTimer macro) is the
 * kernel timer NdisMCancelTimer cancels, never one of NDIS.VXD's that would
 * outlive the image's halt. */
static unsigned timerRuns;
static PVOID timerContextSeen;

static VOID ndisTimerFunction(PVOID first, PVOID context, PVOID second, PVOID third)
{
    (void)first; (void)second; (void)third;
    CHECK(currentIrql == DISPATCH_LEVEL);
    ++timerRuns;
    timerContextSeen = context;
}

/* NDIS.VXD's timer under the event-time queue (record 0119, section 4.12).
 * Its function runs at event time, below DISPATCH_LEVEL; here at once when
 * it is set, unless the test holds event time back to look at the queue. */
static PNDIS_TIMER laterTimer;
static PNDIS_TIMER_FUNCTION laterFunction;
static unsigned laterArms;
static int laterHold, laterPending, laterCancelFails;

static VOID eventTime(void)
{
    KIRQL saved = currentIrql;
    laterPending = 0;
    currentIrql = PASSIVE_LEVEL;
    laterFunction(NULL, NULL, NULL, NULL);
    CHECK(currentIrql == PASSIVE_LEVEL);
    currentIrql = saved;
}

VOID NdisInitializeTimer(PNDIS_TIMER timer, PNDIS_TIMER_FUNCTION function, PVOID context)
{
    CHECK(timer && function && !context && currentIrql == PASSIVE_LEVEL);
    laterTimer = timer;
    laterFunction = function;
}

VOID NdisSetTimer(PNDIS_TIMER timer, UINT milliseconds)
{
    CHECK(timer == laterTimer && !milliseconds && !laterPending);
    ++laterArms;
    if (laterHold) laterPending = 1;
    else eventTime();
}

VOID NdisCancelTimer(PNDIS_TIMER timer, PBOOLEAN cancelled)
{
    BOOLEAN didCancel = laterPending && !laterCancelFails;
    CHECK(timer == laterTimer);
    if (cancelled) *cancelled = didCancel;
    if (didCancel) laterPending = 0;
}

static VOID fireArmedTimer(void)
{
    PKDPC dpc = armedTimer->Dpc;
    armedTimer = NULL;
    currentIrql = DISPATCH_LEVEL;
    dpc->DeferredRoutine(dpc, dpc->DeferredContext, NULL, NULL);
    currentIrql = PASSIVE_LEVEL;
}

static PVOID sleepTimer;
static unsigned sleepTimerCalls, nativeSleeps, otherRuns;
static WK6_LATER otherEvent;

static VOID WK6_API unrelatedEvent(WK6_LATER *later)
{
    CHECK(later == &otherEvent && currentIrql == DISPATCH_LEVEL);
    ++otherRuns;
}

static VOID __stdcall nativeSleep(ULONG microseconds)
{
    LARGE_INTEGER due;
    CHECK(microseconds == 1000 && currentIrql == PASSIVE_LEVEL);
    CHECK(timerCalls == sleepTimerCalls + 1 && !otherRuns);
    ++nativeSleeps;
    due.QuadPart = -10000;
    CHECK(!NdisSetTimerObject(sleepTimer, due, 0, NULL) && armedTimer);
    ticks += 10000;
    fireArmedTimer();
    CHECK(timerCalls == sleepTimerCalls + 1);
}

static VOID imageHaltAtEventTime(PVOID context, WKN6_U32 reason)
{
    static const WKPB_ENTRY entry = { "NdisMSleep", (PVOID)nativeSleep };
    WKPB_RESOLVER native = { NULL, &entry, 1, NULL, NULL };
    WK6_TIMER_CHARACTERISTICS chars;
    LARGE_INTEGER due;
    VOID (__stdcall *sleep)(ULONG);
    if (laterHold) {
        sleepTimerCalls = timerCalls;
        chars.Header = makeHeader(0x97, 1, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext));
        chars.AllocationTag = SYS_TAG;
        chars.TimerFunction = timerCallback;
        chars.FunctionContext = &vendorContext;
        CHECK(NdisAllocateTimerObject(adapterHandle, &chars, &sleepTimer) == WKN6_STATUS_SUCCESS);
        CHECK(sys9xLater(&otherEvent, unrelatedEvent));
        due.QuadPart = -10000;
        CHECK(!NdisSetTimerObject(sleepTimer, due, 0, NULL) && armedTimer);
        ticks += 10000;
        fireArmedTimer();
        CHECK(laterPending && timerCalls == sleepTimerCalls);
        sleep = (VOID (__stdcall *)(ULONG))sysResolveImport(&native, "ndis.sys", "NdisMSleep", 0);
        CHECK(sleep != NULL);
        sleep(1000);
        CHECK(timerCalls == sleepTimerCalls + 2 && nativeSleeps == 1 && !otherRuns && laterPending);
        CHECK(sys9xLaterHead == &otherEvent && otherEvent.Next == &sys9xLaterEnd);
        NdisFreeTimerObject(sleepTimer);
    }
    imageHalt(context, reason);
}

static VOID exerciseNdisTimers(void)
{
    typedef VOID (__stdcall *M_INIT)(PNDIS_MINIPORT_TIMER, PVOID, PNDIS_TIMER_FUNCTION, PVOID);
    typedef VOID (__stdcall *INIT)(PNDIS_TIMER, PNDIS_TIMER_FUNCTION, PVOID);
    typedef VOID (__stdcall *SET)(PVOID, UINT);
    typedef VOID (__stdcall *CANCEL)(PVOID, PBOOLEAN);
    static const char *const names[] = {
        "NdisMInitializeTimer", "NdisMSetTimer", "NdisMSetPeriodicTimer", "NdisMCancelTimer",
        "NdisInitializeTimer", "NdisSetTimer", "NdisCancelTimer"
    };
    const char *modern[] = { "NdisMRegisterMiniportDriver" };
    WKPB_RESOLVER native, route;
    PVOID found[7];
    M_INIT mInit;
    INIT init;
    SET set, mSet, periodic;
    CANCEL cancel, mCancel;
    NDIS_MINIPORT_TIMER m;
    NDIS_TIMER t;
    BOOLEAN cancelled;
    unsigned i;
    memset(&native, 0, sizeof(native));
    native.Callback = nativeAnswer;
    CHECK(WkN6SysSelectResolver(modern, 1, &native, &route));
    for (i = 0; i < 7; ++i) {
        found[i] = route.Callback(route.Context, "ndis.sys", names[i], 0);
        CHECK(found[i] && found[i] != (PVOID)nativeAnswer);
    }
    mInit = (M_INIT)found[0];
    mSet = (SET)found[1];
    periodic = (SET)found[2];
    mCancel = (CANCEL)found[3];
    init = (INIT)found[4];
    set = (SET)found[5];
    cancel = (CANCEL)found[6];
    CHECK(set == mSet && cancel == mCancel);

    /* A miniport timer set through NdisSetTimer is the one NdisMCancelTimer
     * takes back. */
    memset(&m, 0xcc, sizeof(m));
    mInit(&m, adapterHandle, ndisTimerFunction, &vendorContext);
    CHECK(!armedTimer);
    set(&m, 50);
    CHECK(armedTimer == &m.Timer && m.Timer.Dpc == &m.Dpc);
    cancelled = FALSE;
    mCancel(&m, &cancelled);
    CHECK(cancelled && !armedTimer && !timerRuns);
    set(&m, 20);
    fireArmedTimer();
    CHECK(timerRuns == 1 && timerContextSeen == &vendorContext);
    periodic(&m, 100);
    CHECK(armedTimer == &m.Timer && armedPeriod == 100);
    cancel(&m, &cancelled);
    CHECK(cancelled && !armedTimer);
    mSet(&m, 5);
    CHECK(armedTimer == &m.Timer);
    mCancel(&m, NULL);
    CHECK(!armedTimer);

    /* An NDIS_TIMER: its function is the DPC's routine with its context. */
    memset(&t, 0xcc, sizeof(t));
    init(&t, ndisTimerFunction, &t);
    set(&t, 10);
    CHECK(armedTimer == &t.Timer && t.Timer.Dpc == &t.Dpc);
    fireArmedTimer();
    CHECK(timerRuns == 2 && timerContextSeen == &t);
    cancel(&t, &cancelled);
    CHECK(!cancelled && !armedTimer);
    CHECK(timerRuns == 2);

    /* Section 4.12: the kernel's DPC does not run a miniport timer's
     * function; the run waits for event time. A timer that fires again
     * while its run waits is taken in by it, and the queue's timer is armed
     * once for all that waits. */
    {
        NDIS_MINIPORT_TIMER second;
        unsigned runs = timerRuns, arms = laterArms;
        int secondContext;
        laterHold = 1;
        set(&m, 20);
        fireArmedTimer();
        CHECK(timerRuns == runs && laterPending && laterArms == arms + 1);
        set(&m, 20);
        fireArmedTimer();
        CHECK(timerRuns == runs && laterArms == arms + 1);
        eventTime();
        CHECK(timerRuns == runs + 1 && timerContextSeen == &vendorContext);
        /* Nothing waits: event time alone runs nothing. */
        eventTime();
        CHECK(timerRuns == runs + 1);
        /* A waiting run is cancelled as an armed timer is: the function has
         * not started and does not run. */
        set(&m, 20);
        fireArmedTimer();
        cancelled = FALSE;
        mCancel(&m, &cancelled);
        CHECK(cancelled && timerRuns == runs + 1);
        eventTime();
        CHECK(timerRuns == runs + 1);
        mCancel(&m, &cancelled);
        CHECK(!cancelled);
        /* Storage initialized again while its run waits: the run comes off. */
        set(&m, 20);
        fireArmedTimer();
        mInit(&m, adapterHandle, ndisTimerFunction, &vendorContext);
        eventTime();
        CHECK(timerRuns == runs + 1);
        /* Two timers run in the order their DPCs ran; the first one taken
         * off leaves the second and the queue's end whole. */
        memset(&second, 0xcc, sizeof(second));
        mInit(&second, adapterHandle, ndisTimerFunction, &secondContext);
        set(&m, 20);
        fireArmedTimer();
        set(&second, 20);
        fireArmedTimer();
        eventTime();
        CHECK(timerRuns == runs + 3 && timerContextSeen == &secondContext);
        set(&m, 20);
        fireArmedTimer();
        set(&second, 20);
        fireArmedTimer();
        mCancel(&second, &cancelled);
        CHECK(cancelled);
        set(&second, 20);
        fireArmedTimer();
        mCancel(&m, &cancelled);
        CHECK(cancelled);
        eventTime();
        CHECK(timerRuns == runs + 4 && timerContextSeen == &secondContext);
        laterHold = 0;
    }
    /* The NDIS 6 timer objects wait the same way; the run keeps the arm's
     * reference, and a waiting run is cancelled like an armed timer. */
    {
        WK6_TIMER_CHARACTERISTICS chars;
        LARGE_INTEGER due;
        PVOID object;
        PKDPC dpc;
        unsigned calls = timerCalls, before = allocations;
        chars.Header = makeHeader(0x97, 1, WKN6_THROUGH(WK6_TIMER_CHARACTERISTICS, FunctionContext));
        chars.AllocationTag = SYS_TAG;
        chars.TimerFunction = timerCallback;
        chars.FunctionContext = &vendorContext;
        CHECK(NdisAllocateTimerObject(adapterHandle, &chars, &object) == WKN6_STATUS_SUCCESS);
        due.QuadPart = -10000;
        laterHold = 1;
        NdisSetTimerObject(object, due, 0, NULL);
        ticks += 10000;
        dpc = armedTimer->Dpc;
        armedTimer = NULL;
        currentIrql = DISPATCH_LEVEL;
        dpc->DeferredRoutine(dpc, dpc->DeferredContext, NULL, NULL);
        currentIrql = PASSIVE_LEVEL;
        CHECK(timerCalls == calls && laterPending);
        eventTime();
        CHECK(timerCalls == calls + 1);
        NdisSetTimerObject(object, due, 0, NULL);
        ticks += 10000;
        dpc = armedTimer->Dpc;
        armedTimer = NULL;
        currentIrql = DISPATCH_LEVEL;
        dpc->DeferredRoutine(dpc, dpc->DeferredContext, NULL, NULL);
        currentIrql = PASSIVE_LEVEL;
        CHECK(NdisCancelTimerObject(object));
        eventTime();
        CHECK(timerCalls == calls + 1);
        laterHold = 0;
        NdisFreeTimerObject(object);
        CHECK(allocations == before);
    }
}

#define TEST_RESERVE_BYTES 0x400000UL
#define TEST_CHUNK_BYTES 0x80000UL

static int offsetReservePool(SIZE_T bytes, ULONG tag)
{
    (void)bytes;
    if (tag == SYS9X_RESERVE_TAG) offsetNextPool = 1;
    return 0;
}

static void exerciseNativePagePath(ULONG version, const char *number, unsigned reads)
{
    PVOID p = NULL;
    ULONG tried = vmmAllocations;
    unsigned native = stringAllocCalls, probes = versionProbes, opens = versionOpens;
    unsigned read = versionReads, closed = versionCloses;

    vmmVersion = version;
    vmmVersionNumber = number;
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    CHECK(!WkN6Sys9xSePages() && versionReads == read + reads && versionCloses == closed + reads);
    p = NdisAllocateMemoryWithTagPriority(NULL, SYS9X_PAGE, 9, 0);
    CHECK(p && vmmAllocations == tried);
    sysFree(p);
    CHECK(sys9xAllocateMemoryWithTag(&p, SYS9X_PAGE, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS);
    CHECK(p && sys9xReserve && sys9xReserveBytes == SYS9X_RESERVE_MAX);
    CHECK(vmmAllocations == tried && stringAllocCalls == native + 1);
    sys9xFreeMemory(p, SYS9X_PAGE, 0);
    CHECK(WkN6SysStop() && !sys9xReserve);
    CHECK(versionProbes == probes + 1 && versionOpens == opens + (version == 0x040a));
    CHECK(versionReads == read + reads && versionCloses == closed + reads);
}

static void exerciseStopWithBusyListener(void)
{
    PVOID page, reserve, block;
    NDIS_HANDLE packets, buffers;
    PNDIS_PACKET packet;
    PNDIS_BUFFER buffer;
    NDIS_STATUS status;
    PSYS_ITEM work;
    unsigned poolCount = allocations;

    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    packets = sysPacketPool;
    buffers = sysBufferPool;
    CHECK(packets && buffers && bufferPools == 1);
    sys9xReserveMake();
    reserve = sys9xReservePool;
    CHECK(reserve && sys9xReserveVmm);
    listenerBusy = 1;
    CHECK(!WkN6SysStop());
    CHECK(sysPacketPool == packets && sysBufferPool == buffers && bufferPools == 1);
    CHECK(sysWorkDevice == &vendorDevice && sys9xReservePool == reserve);
    page = sysAllocate(SYS9X_PAGE, 9);
    CHECK(page && !sys9xPageStopped && sys9xPageCharge == SYS9X_RESERVE_MAX + SYS9X_PAGE);
    NdisAllocatePacket(&status, &packet, sysPacketPool);
    CHECK(status == NDIS_STATUS_SUCCESS && packet);
    NdisAllocateBuffer(&status, &buffer, sysBufferPool, page, SYS9X_PAGE);
    CHECK(status == NDIS_STATUS_SUCCESS && buffer);
    work = sysItemAllocate(sysWorkDevice);
    CHECK(work);
    block = sys9xReserveTakeHeld(8);
    CHECK(block && sys9xReserveGive(block));
    sysItemFree(work);
    NdisFreeBuffer(buffer);
    NdisFreePacket(packet);
    sysFree(page);
    listenerBusy = 0;
    CHECK(WkN6SysStop());
    CHECK(!sysBufferPool && !bufferPools && !sysPacketPool && !sysWorkDevice);
    CHECK(!sys9xReservePool && !sys9xPages && !sys9xPageCharge && allocations == poolCount);
    CHECK(sys9xPageStopped && !sysAllocate(SYS9X_PAGE, 9));
}

static void exerciseStopWithFailedReserveRelease(void)
{
    PVOID reserve, block, page;
    unsigned poolCount = allocations, nativeCalls = stringAllocCalls;
    ULONG released = vmmReleases;

    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    sys9xReserveMake();
    reserve = sys9xReservePool;
    CHECK(reserve && sys9xReserveVmm);
    vmmReleaseFailures = 1;
    CHECK(!WkN6SysStop() && vmmReleases == released + 1);
    CHECK(!sys9xReservePool && sys9xReserveState == SYS9X_RESERVE_UNTRIED);
    CHECK(!sys9xPageStopped && sysWorkDevice == &vendorDevice && sysPacketPool && sysBufferPool);
    CHECK(sys9xPages->State == SYS9X_PAGE_PENDING && sys9xPages->Base == (ULONG_PTR)reserve);
    CHECK(sys9xPageCharge == SYS9X_RESERVE_MAX);

    CHECK(sys9xAllocateMemoryWithTag(&block, 8, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS);
    CHECK(block && !sys9xReserveOut && stringAllocCalls == nativeCalls + 1);
    CHECK(vmmReleases == released + 2 && sys9xReservePool && sys9xReserveVmm);
    sys9xFreeMemory(block, 8, 0);
    failStringMemory = 1;
    CHECK(sys9xAllocateMemoryWithTag(&block, 8, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS);
    CHECK(!failStringMemory && block && sys9xReserveOut == 1 && stringAllocCalls == nativeCalls + 2);
    sys9xFreeMemory(block, 8, 0);
    page = NdisAllocateMemoryWithTagPriority(NULL, SYS9X_PAGE, 9, 0);
    CHECK(page && sys9xPageCharge == SYS9X_RESERVE_MAX + SYS9X_PAGE);
    CHECK(!WkN6SysStop() && !sys9xPageStopped && sys9xPageCharge == SYS9X_PAGE);
    CHECK(sysWorkDevice == &vendorDevice && sysPacketPool && sysBufferPool);
    sys9xFreeMemory(page, SYS9X_PAGE, 0);
    CHECK(WkN6SysStop() && sys9xPageStopped && !sys9xPageCharge && allocations == poolCount);
}

static void exerciseReserveBacking(void)
{
    SYS9X_PAGES *missing;
    PVOID live;
    unsigned poolCount = allocations;
    ULONG released = vmmReleases;

    /* A pre-start reserve is native, even if SE qualifies before stop. */
    sys9xSePages = 0;
    sys9xReserveMake();
    CHECK(sys9xReservePool && !sys9xReserveVmm && allocations == poolCount + 1);
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS && WkN6Sys9xSePages());
    CHECK(WkN6SysStop() && allocations == poolCount && vmmReleases == released);
    CHECK(!sys9xReservePool && !sys9xBadPageFrees);

    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    live = sysAllocate(SYS9X_PAGE, 9);
    CHECK(live);
    sys9xReserveMake();
    missing = sys9xPages;
    CHECK(sys9xReserveVmm && missing->Base == (ULONG_PTR)sys9xReservePool);
    CHECK(sys9xPageCharge == SYS9X_RESERVE_MAX + SYS9X_PAGE);
    sys9xPagesStart();
    CHECK(sys9xPageCharge == SYS9X_RESERVE_MAX + SYS9X_PAGE && sys9xPages == missing);

    /* Hide the record while its backing is still allocated. */
    sys9xPages = missing->Next;
    CHECK(!WkN6SysStop() && !sys9xReservePool && sys9xBadPageFrees == 1);
    CHECK(!WkN6SysStop() && !sys9xPageStopped && sys9xBadPageFrees == 1);
    CHECK(sys9xPageCharge == SYS9X_RESERVE_MAX + SYS9X_PAGE);
    sysFree(live);
    CHECK(!sys9xPages && sys9xPageCharge == SYS9X_RESERVE_MAX);
    sys9xPagesStart();
    CHECK(!sys9xPageStopped && sys9xBadPageFrees == 1 && sys9xPageCharge == SYS9X_RESERVE_MAX);
    live = sysAllocate(SYS9X_PAGE, 9);
    CHECK(live);
    sysFree(live);
    /* The hidden reserve stays charged, outside the cap. */
    CHECK(sys9xPageExempt == SYS9X_RESERVE_MAX && !sysAllocate(SYS9X_PAGE_CAP + 1, 9));
    CHECK(!WkN6SysStop() && !sys9xPageStopped);

    /* Restore the fixture's record so we can release the backing. */
    missing->Next = NULL;
    sys9xPages = missing;
    sysFree((PVOID)missing->Base);
    CHECK(WkN6SysStop() && !sys9xPageCharge && allocations == poolCount);
    CHECK(sys9xBadPageFrees == 1 && vmmReleases == released + 3);
    sys9xPagesStart();
    CHECK(!sys9xBadPageFrees && !sys9xPageStopped);
}

/* The route's record of the blocks it gives out (wkn6rlive.h). The real
 * Archer T2UB miniport on 98 SE freed a 0x143000-byte block twice after a
 * failed initialize; the second free reached VMM's HeapFreeEx and faulted. */
static int refuseLiveSlab(SIZE_T bytes, ULONG tag)
{
    (void)bytes;
    return tag == SYS9X_LIVE_TAG;
}

/* A held free whose making frees a later held block a second time. */
static PVOID heldSecond;
static VOID heldThenSecondFree(PVOID address, ULONG_PTR one, ULONG_PTR two)
{
    sysFreeHeld(address, one, two);
    sysFree(heldSecond);
}

/* Leave the replacement live so a repeated give during HoldEnd is visible. */
static PVOID heldReplacement;
static VOID heldThenAllocate(PVOID address, ULONG_PTR one, ULONG_PTR two)
{
    KIRQL old;
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    heldReplacement = NdisAllocateMemoryWithTagPriority(NULL, (ULONG)one, 9, 0);
    CHECK(heldReplacement && sys9xHeldEarly == 1 && sys9xReserveOut == 2);
    KeLowerIrql(old);
    sysFreeHeld(address, one, two);
}

static int refusePriorityTag(SIZE_T bytes, ULONG tag)
{
    (void)bytes;
    return tag == 9;
}

static int refuseLayerTags(SIZE_T bytes, ULONG tag)
{
    (void)bytes;
    return tag == 9 || tag == SYS_TAG;
}

static void exerciseLiveRecord(ULONG version, const char *number)
{
    static PVOID blocks[8192];
    static UCHAR pageArea[3 * 0x1000];
    PVOID page, block, foreign, aligned;
    ULONG released, zeroRequests;
    unsigned pool = allocations, start = allocations, refused, passed, i, strings;
    char line[96];

    vmmVersion = version;
    vmmVersionNumber = number;
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    CHECK(!sys9xLiveCount && !liveSlabs && !sys9xRefusedFrees && !sys9xPassedFrees);

    /* Before the lower initialize fills the spares, an allocation at
     * DISPATCH_LEVEL goes unrecorded (no slab is taken there); filled at
     * PASSIVE_LEVEL, as the lower initialize does, the same allocation is
     * recorded. */
    currentIrql = DISPATCH_LEVEL;
    block = NdisAllocateMemoryWithTagPriority(NULL, 0x20, 9, 0);
    CHECK(block && !sys9xLiveCount && !sys9xLiveSpareCount && !liveSlabs);
    currentIrql = PASSIVE_LEVEL;
    sysFree(block);
    CHECK(allocations == pool);
    WkN6Sys9xLivePrepare();
    CHECK(sys9xLiveSpareCount >= SYS9X_LIVE_LOW && liveSlabs);
    currentIrql = DISPATCH_LEVEL;
    block = NdisAllocateMemoryWithTagPriority(NULL, 0x20, 9, 0);
    CHECK(block && sys9xLiveCount == 1);
    sysFree(block);
    currentIrql = PASSIVE_LEVEL;
    CHECK(!sys9xLiveCount && allocations == pool);

    /* A large block freed twice through NdisFreeMemory, as the T2UB image
     * did: the first free is passed on (on 98 SE to VMM, released by
     * handle), the second refused as a second free and traced; NDIS.VXD's
     * fake would fail the check on any free that reached it. */
    released = vmmReleases;
    page = NdisAllocateMemoryWithTagPriority(NULL, 0x143000, 9, 0);
    CHECK(page && sys9xLiveCount == 1 && liveSlabs >= 1);
    pool = allocations;
    if (WkN6Sys9xSePages()) {
        CHECK(sys9xPageCharge == 0x143000);
        sys9xFreeMemory(page, 0x143000, 0);
        CHECK(vmmReleases == released + 1 && !sys9xPageCharge && !sys9xLiveCount);
        refused = sys9xRefusedFrees;
        sys9xFreeMemory(page, 0x143000, 0);
        CHECK(sys9xRefusedFrees == refused + 1 && vmmReleases == released + 1);
    } else {
        /* Me and First Edition: the pool's block; the layer frees it once. */
        sysFree(page);
        CHECK(allocations == pool - 1 && !sys9xLiveCount);
        refused = sys9xRefusedFrees;
        sysFree(page);
        CHECK(sys9xRefusedFrees == refused + 1 && allocations == pool - 1);
    }
    CHECK(traced("WKN6R: free refused, a second free="));
    pool = allocations;

    /* The same with more frees between the two than the recent frees hold
     * (98se-30 hung in VMM there): a large block stays among the freed
     * large blocks, and its second free is refused. */
    released = vmmReleases;
    page = NdisAllocateMemoryWithTagPriority(NULL, 0x143000, 9, 0);
    CHECK(page && sys9xLiveCount == 1);
    sysFree(page);
    CHECK(!sys9xLiveCount && sys9xLiveGoneCount >= 1);
    for (i = 0; i < 2 * SYS9X_LIVE_FREED; ++i) {
        block = NdisAllocateMemoryWithTagPriority(NULL, 0x20, 9, 0);
        CHECK(block);
        sysFree(block);
    }
    refused = sys9xRefusedFrees;
    sys9xFreeMemory(page, 0x143000, 0);
    sysFree(page);
    CHECK(sys9xRefusedFrees == refused + 2 && allocations == pool && !sys9xLiveCount);
    if (WkN6Sys9xSePages()) CHECK(vmmReleases == released + 1);

    /* A page-aligned address the route never gave out (another allocator's
     * page, or a block given out unrecorded and freed twice) is refused and
     * counted apart, through each free entry; the system sees no free. */
    aligned = (PVOID)(((ULONG_PTR)pageArea + 0xfff) & ~(ULONG_PTR)0xfff);
    refused = sys9xRefusedFrees;
    passed = sys9xPassedFrees;
    sysFree(aligned);
    sys9xFreeMemory(aligned, 0x1000, 0);
    CHECK(sys9xRefusedPageFrees == 2 && sys9xRefusedFrees == refused && sys9xPassedFrees == passed);
    CHECK(traced("WKN6R: free refused, an unknown page=") && allocations == pool);
    e9Length = 0;
    e9[0] = 0;
    WkN6Sys9xZeroReport();
    CHECK(traced("WKN6R: refused unknown page frees=00000002"));
    e9Length = 0;
    e9[0] = 0;
    WkN6Sys9xZeroReport();
    CHECK(!traced("WKN6R: refused unknown page frees="));
    /* Given out again by the route, the large block's address is a live
     * block once more: its free is passed on. */
    block = NdisAllocateMemoryWithTagPriority(NULL, 0x143000, 9, 0);
    CHECK(block && sys9xLiveCount == 1);
    if (block == page) CHECK(!sys9xLiveGone[sys9xLiveBucket((ULONG_PTR)page)] ||
        sys9xLiveGone[sys9xLiveBucket((ULONG_PTR)page)]->Address != (ULONG_PTR)page);
    sysFree(block);
    CHECK(allocations == pool && !sys9xLiveCount);

    /* NDIS.VXD's block through the vendor's NdisFreeMemory, on 98 SE and on
     * Me: passed on once, then refused. A block another allocator gave the
     * image (NDIS.VXD's or the pool's directly, as USBD's configuration
     * request or an Rtl string buffer) is passed on, counted and traced,
     * and its second free refused; NULL is dropped. */
    strings = stringBlocks;
    /* Taken first, so that the host's allocator cannot hand it the address
     * of the route block freed below (a foreign block at a recently freed
     * address would be refused: a leak, as the record says). */
    CHECK(NdisAllocateMemoryWithTag(&foreign, 0x40, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS);
    ++strings;
    CHECK(sys9xAllocateMemoryWithTag(&block, 0x40, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS);
    CHECK(stringBlocks == strings + 1 && sys9xLiveCount == 1);
    pool = allocations;                  /* Me's reserve comes from the pool */
    sys9xFreeMemory(block, 0x40, 0);
    CHECK(stringBlocks == strings && !sys9xLiveCount);
    refused = sys9xRefusedFrees;
    passed = sys9xPassedFrees;
    sys9xFreeMemory(block, 0x40, 0);
    CHECK(sys9xRefusedFrees == refused + 1 && stringBlocks == strings);
    sys9xFreeMemory(foreign, 0x40, 0);
    --strings;
    CHECK(stringBlocks == strings && sys9xPassedFrees == passed + 1);
    CHECK(traced("WKN6R: free passed, not a block of the route="));
    foreign = ExAllocatePoolWithTag(NonPagedPool, 0x30, 7);
    /* An unknown page-aligned address is refused (above): where the host's
     * allocator hands one out here, take the next block. */
    if (!((ULONG_PTR)foreign & 0xfff)) {
        PVOID skipped = foreign;
        foreign = ExAllocatePoolWithTag(NonPagedPool, 0x30, 7);
        ExFreePool(skipped);
    }
    CHECK(foreign && allocations == pool + 1);
    sysFree(foreign);
    CHECK(allocations == pool && sys9xPassedFrees == passed + 2);
    sysFree(foreign);
    sys9xFreeMemory(NULL, 0x40, 0);
    CHECK(sys9xRefusedFrees == refused + 2 && sys9xPassedFrees == passed + 2 && allocations == pool);

    /* No regression: a burst of allocations at DISPATCH_LEVEL within the
     * spares kept at PASSIVE_LEVEL all succeed recorded, with no pool
     * allocation of the record's there, and every block is freed once. */
    currentIrql = DISPATCH_LEVEL;
    refusePoolAllocation = refuseLiveSlab;
    for (i = 0; i < 700; ++i) {
        blocks[i] = NdisAllocateMemoryWithTagPriority(NULL, 0x20, 9, 0);
        CHECK(blocks[i]);
    }
    CHECK(allocations == pool + i && sys9xLiveCount == i);
    while (i) sysFree(blocks[--i]);
    CHECK(allocations == pool && !sys9xLiveCount);

    /* Spares used up at DISPATCH_LEVEL: no slab is taken there, the
     * allocation still succeeds and goes unrecorded; its free is passed on
     * as an unknown address and its second free refused. A recorded block
     * freed twice meanwhile is refused as well. */
    /* (A spare can come back when the host reuses a freed large block's
     * address: allocate until one goes unrecorded.) */
    for (i = 0;; ++i) {
        ULONG before = sys9xLiveCount;
        blocks[i] = NdisAllocateMemoryWithTagPriority(NULL, 0x20, 9, 0);
        CHECK(blocks[i] && i < sizeof(blocks) / sizeof(blocks[0]) - 1);
        if (sys9xLiveCount == before) break;
    }
    block = blocks[i];
    CHECK(block && sys9xLiveCount == i && allocations == pool + i + 1);
    refusePoolAllocation = NULL;
    refused = sys9xRefusedFrees;
    passed = sys9xPassedFrees;
    sysFree(blocks[0]);
    sysFree(blocks[0]);
    CHECK(sys9xRefusedFrees == refused + 1 && allocations == pool + i);
    sysFree(block);
    CHECK(sys9xPassedFrees == passed + 1 && allocations == pool + i - 1);
    sysFree(block);
    CHECK(sys9xRefusedFrees == refused + 2 && allocations == pool + i - 1);
    while (--i) sysFree(blocks[i]);
    CHECK(allocations == pool && !sys9xLiveCount);
    currentIrql = PASSIVE_LEVEL;

    /* What the pool refuses at DISPATCH_LEVEL through the layer's allocator
     * (NdisAllocateMemoryWithTagPriority), as the T2UB image's 16-byte and
     * 0x7800-byte requests were, comes from the reserve made at PASSIVE_LEVEL
     * (at the lower initialize), and its frees go back there; at
     * PASSIVE_LEVEL a refusal stands. */
    WkN6Sys9xReservePrepare();
    CHECK(sys9xReserve && !sys9xReserveOut);
    pool = allocations;
    refusePoolAllocation = refusePriorityTag;
    CHECK(!NdisAllocateMemoryWithTagPriority(NULL, 0x10, 9, 0) && !sys9xReserveOut);
    currentIrql = DISPATCH_LEVEL;
    for (i = 0; i < 200; ++i) {
        blocks[i] = NdisAllocateMemoryWithTagPriority(NULL, 0x10, 9, 0);
        CHECK(blocks[i] && (PUCHAR)blocks[i] >= sys9xReserve &&
            (PUCHAR)blocks[i] < sys9xReserve + sys9xReserveBytes);
    }
    block = NdisAllocateMemoryWithTagPriority(NULL, 0x7800, 9, 0);
    CHECK(block && sys9xReserveOut == 201 && sys9xLiveCount == 201 && allocations == pool);
    /* A work item at DISPATCH_LEVEL (a timer object's finalizer) as well. */
    {
        PSYS_ITEM item;
        refusePoolAllocation = refuseLayerTags;
        item = sysItemAllocate(NULL);
        refusePoolAllocation = refusePriorityTag;
        CHECK(item && (PUCHAR)item >= sys9xReserve && sys9xReserveOut == 202);
        sysItemFree(item);
        CHECK(sys9xReserveOut == 201);
    }
    memset(block, 0x5a, 0x7800);
    refusePoolAllocation = NULL;
    sys9xFreeMemory(block, 0x7800, 0);
    while (i) sysFree(blocks[--i]);
    CHECK(!sys9xReserveOut && !sys9xLiveCount && allocations == pool);
    refused = sys9xRefusedFrees;
    sysFree(blocks[0]);
    CHECK(sys9xRefusedFrees == refused + 1 && !sys9xReserveOut);
    /* The first block's address given out again with no spare record left:
     * a second free of the old block, through each free entry, is refused
     * and leaves the new owner's block out and reaching no system free. */
    {
        SYS9X_LIVE *spare = sys9xLiveSpare;
        ULONG spares = sys9xLiveSpareCount, live = sys9xLiveCount;
        sys9xLiveSpare = NULL;
        sys9xLiveSpareCount = 0;
        refusePoolAllocation = refusePriorityTag;
        block = NdisAllocateMemoryWithTagPriority(NULL, 0x10, 9, 0);
        refusePoolAllocation = NULL;
        CHECK(block == blocks[0] && sys9xReserveOut == 1 && sys9xLiveCount == live);
        sysFree(block);
        sys9xFreeMemory(block, 0x10, 0);
        CHECK(sys9xReserveOut == 1 && sys9xRefusedFrees == refused + 3 && allocations == pool);
        sys9xLiveSpare = spare;
        sys9xLiveSpareCount = spares;
        CHECK(sys9xReserveGive(block) && !sys9xReserveOut);
    }
    currentIrql = PASSIVE_LEVEL;

    /* Frees while MiniportInitializeEx runs are held until it returns: the
     * T2UB image's second teardown pass reads and writes the blocks its
     * first pass freed. Its second frees are refused at once all the same,
     * and the held frees are made in order, and counted, at the end. */
    released = vmmReleases;
    pool = allocations;
    sys9xHoldBegin();
    page = NdisAllocateMemoryWithTagPriority(NULL, 0x143000, 9, 0);
    block = NdisAllocateMemoryWithTagPriority(NULL, 0x40, 9, 0);
    CHECK(page && block && sys9xLiveCount == 2);
    /* On Me the layer's block is the pool's: its own free, as the layer's */
    if (WkN6Sys9xSePages()) sys9xFreeMemory(page, 0x143000, 0);
    else sysFree(page);
    sysFree(block);
    CHECK(sys9xHeldCount == 2 && !sys9xLiveCount && vmmReleases == released);
    CHECK(allocations == pool + 3);       /* the page record or block, the block, the held list */
    memset(page, 0x5a, 0x100);           /* still the vendor's to touch */
    refused = sys9xRefusedFrees;
    if (WkN6Sys9xSePages()) sys9xFreeMemory(page, 0x143000, 0);
    else sysFree(page);
    sysFree(block);
    CHECK(sys9xRefusedFrees == refused + 2 && sys9xHeldCount == 2);
    e9Length = 0;
    e9[0] = 0;
    sys9xHoldEnd();
    CHECK(!sys9xHeldCount && !sys9xHolding && allocations == pool + 1);   /* the held list stays */
    if (WkN6Sys9xSePages()) CHECK(vmmReleases == released + 1);
    CHECK(traced("WKN6R: frees held during initialize=00000002 made at once=00000000\n"));
    /* While the held frees are made, a later held block's second free
     * (from the making of an earlier one) still reaches nothing. */
    sys9xHoldBegin();
    page = NdisAllocateMemoryWithTagPriority(NULL, 0x40, 9, 0);
    heldSecond = NdisAllocateMemoryWithTagPriority(NULL, 0x2000, 9, 0);   /* 98 SE: a page block */
    CHECK(page && heldSecond);
    CHECK(WkN6Sys9xLiveTake(page) && WkN6Sys9xHoldFree(heldThenSecondFree, page, 0, 0));
    sysFree(heldSecond);
    refused = sys9xRefusedFrees;
    sys9xHoldEnd();
    CHECK(sys9xRefusedFrees == refused + 1 && allocations == pool + 1);
    /* Outside an initialize nothing is held. */
    block = NdisAllocateMemoryWithTagPriority(NULL, 0x40, 9, 0);
    CHECK(block && !WkN6Sys9xHoldFree(sysFreeHeld, block, 0, 0));
    sysFree(block);
    CHECK(allocations == pool + 1);
    pool = allocations;

    /* A reserve that held frees would leave dry (the 4965 image's
     * DISPATCH_LEVEL blocks through a long initialize on 98 SE): a failed
     * take gives back the oldest held reserve block and takes again; the
     * early ones are counted at the end. */
    {
        PVOID held[3];
        ULONG size;
        WkN6Sys9xReservePrepare();
        CHECK(sys9xReserve && !sys9xReserveOut);
        size = sys9xReserveBytes / 3 - 16;
        sys9xHoldBegin();
        currentIrql = DISPATCH_LEVEL;
        refusePoolAllocation = refusePriorityTag;
        for (i = 0; i < 3; ++i) {
            held[i] = NdisAllocateMemoryWithTagPriority(NULL, size, 9, 0);
            CHECK(held[i] && (PUCHAR)held[i] >= sys9xReserve);
        }
        for (i = 0; i < 3; ++i) sysFree(held[i]);
        CHECK(sys9xHeldCount == 3 && sys9xReserveOut == 3 && WkN6Sys9xHeld(held[0]));
        CHECK(!sys9xReserveTakeHeld(0) && !sys9xReserveTakeHeld(0xfffffff1UL) &&
            !sys9xHeldEarly);
        CHECK(!NdisAllocateMemoryWithTagPriority(NULL, sys9xReserveBytes + 0x1000, 9, 0) &&
            !sys9xHeldEarly);
        block = held[0];
        failStringMemory = 1;
        CHECK(sys9xAllocateMemoryWithTag(&block, sys9xReserveBytes + 0x1000, SYS9X_STRING_TAG) ==
            SYS_NDIS_FAILURE && !block && !failStringMemory && !sys9xHeldEarly);
        CHECK(sys9xHeldCount == 3 && sys9xReserveOut == 3);
        for (i = 0; i < 3; ++i) CHECK(WkN6Sys9xHeld(held[i]));
        block = NdisAllocateMemoryWithTagPriority(NULL, size, 9, 0);
        CHECK(block == held[0] && sys9xHeldEarly == 1 && sys9xReserveOut == 3);
        CHECK(!WkN6Sys9xHeld(held[0]) && WkN6Sys9xHeld(held[1]));
        sysFree(block);
        refusePoolAllocation = NULL;
        currentIrql = PASSIVE_LEVEL;
        e9Length = 0;
        e9[0] = 0;
        sys9xHoldEnd();
        CHECK(!sys9xReserveOut && !sys9xHeldEarly && !sys9xLiveCount);
        CHECK(traced("WKN6R: held reserve frees given back early=00000001 of=00000004\n"));
    }

    /* A live block between two held blocks prevents a fit even though
     * the held blocks together have enough space. */
    {
        ULONG size = sys9xReserveBytes / 3 - 16;
        sys9xHoldBegin();
        currentIrql = DISPATCH_LEVEL;
        refusePoolAllocation = refusePriorityTag;
        for (i = 0; i < 3; ++i) {
            blocks[i] = NdisAllocateMemoryWithTagPriority(NULL, size, 9, 0);
            CHECK(blocks[i]);
        }
        sysFree(blocks[0]);
        sysFree(blocks[2]);
        CHECK(!NdisAllocateMemoryWithTagPriority(NULL, 2 * size, 9, 0));
        CHECK(!sys9xHeldEarly && sys9xReserveOut == 3 && sys9xHeldCount == 2);
        CHECK(WkN6Sys9xHeld(blocks[0]) && WkN6Sys9xHeld(blocks[2]));
        currentIrql = PASSIVE_LEVEL;
        sys9xHoldEnd();
        CHECK(sys9xReserveOut == 1);
        sysFree(blocks[1]);
        CHECK(!sys9xReserveOut && !sys9xLiveCount);
        refusePoolAllocation = NULL;
    }

    /* Two adjacent blocks have to be given back for one take. */
    {
        ULONG size = sys9xReserveBytes / 3 - 16;
        sys9xHoldBegin();
        currentIrql = DISPATCH_LEVEL;
        refusePoolAllocation = refusePriorityTag;
        for (i = 0; i < 3; ++i) {
            blocks[i] = NdisAllocateMemoryWithTagPriority(NULL, size, 9, 0);
            CHECK(blocks[i]);
        }
        for (i = 0; i < 3; ++i) sysFree(blocks[i]);
        block = NdisAllocateMemoryWithTagPriority(NULL, 2 * size, 9, 0);
        CHECK(block == blocks[0] && sys9xHeldEarly == 2 && sys9xReserveOut == 2);
        CHECK(!WkN6Sys9xHeld(blocks[0]) && !WkN6Sys9xHeld(blocks[1]) && WkN6Sys9xHeld(blocks[2]));
        refusePoolAllocation = NULL;
        currentIrql = PASSIVE_LEVEL;
        sys9xHoldEnd();
        CHECK(sys9xReserveOut == 1 && sys9xLiveCount == 1);
        /* Accepted trade: after reuse a stale second free gives back the
         * new owner's block. */
        sysFree(blocks[0]);
        CHECK(!sys9xReserveOut && !sys9xLiveCount);
    }

    /* While making the first free, an allocation gives back the later
     * held reserve block. HoldEnd must skip that slot even after reuse. */
    {
        ULONG size = sys9xReserveBytes / 2 - 16;
        sys9xHoldBegin();
        currentIrql = DISPATCH_LEVEL;
        refusePoolAllocation = refusePriorityTag;
        page = NdisAllocateMemoryWithTagPriority(NULL, size, 9, 0);
        block = NdisAllocateMemoryWithTagPriority(NULL, size, 9, 0);
        CHECK(page && block && sys9xReserveOut == 2);
        CHECK(WkN6Sys9xLiveTake(page) && WkN6Sys9xHoldFree(heldThenAllocate, page, size, 0));
        sysFree(block);
        CHECK(sys9xHeldCount == 2 && !sys9xHeldEarly);
        currentIrql = PASSIVE_LEVEL;
        e9Length = 0;
        e9[0] = 0;
        sys9xHoldEnd();
        CHECK(heldReplacement == block && sys9xReserveOut == 1 && sys9xLiveCount == 1);
        CHECK(traced("WKN6R: held reserve frees given back early=00000001 of=00000002\n"));
        sysFree(heldReplacement);
        heldReplacement = NULL;
        CHECK(!sys9xReserveOut && !sys9xLiveCount);
        refusePoolAllocation = NULL;
    }

    /* A request of 0 bytes, which VMM's heap faults on (the real T2UB
     * image's on 98 SE over xHCI), asks the pool for 1 byte, as Windows'
     * pool serves it; NDIS.VXD's entry the same. */
    lastPoolBytes = 0;
    zeroRequests = sys9xZeroRequests;
    block = NdisAllocateMemoryWithTagPriority(NULL, 0, 9, 0);
    CHECK(block && lastPoolBytes == 1 && sys9xLiveCount == 1);
    CHECK(sys9xZeroRequests == zeroRequests + 1 && sys9xZeroLive == 1);
    /* Counted at the next halt, failed start or stop, once per change; the
     * route frees none of these blocks itself. The free counts follow on
     * their own line, also once per change. */
    e9Length = 0;
    e9[0] = 0;
    WkN6Sys9xZeroReport();
    sprintf(line, "WKN6R: zero-size requests=%08lx live-at-halt=00000001\n", (unsigned long)sys9xZeroRequests);
    CHECK(traced(line) && sys9xZeroLive == 1);
    sprintf(line, "WKN6R: refused frees=%08lx passed unknown frees=%08lx\n",
        (unsigned long)sys9xRefusedFrees, (unsigned long)sys9xPassedFrees);
    CHECK(traced(line));
    e9Length = 0;
    e9[0] = 0;
    WkN6Sys9xZeroReport();
    CHECK(!e9Length);
    sysFree(block);
    CHECK(!sys9xZeroLive);
    WkN6Sys9xZeroReport();
    sprintf(line, "WKN6R: zero-size requests=%08lx live-at-halt=00000000\n", (unsigned long)sys9xZeroRequests);
    CHECK(traced(line) && !traced("WKN6R: refused frees="));
    strings = stringAllocCalls;
    CHECK(sys9xAllocateMemoryWithTag(&block, 0, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS && block);
    CHECK(stringAllocCalls == strings + 1 && lastStringLength == 1 && sys9xLiveCount == 1);
    sys9xFreeMemory(block, 0, 0);
    CHECK(!sys9xLiveCount && allocations == pool);

    /* A freed large address recorded again (as the route gives it out
     * again) leaves the freed large blocks; at its next free it is kept
     * there once more. */
    block = NdisAllocateMemoryWithTagPriority(NULL, 0x2000, 9, 0);
    CHECK(block);
    sysFree(block);
    released = sys9xLiveGoneCount;
    WkN6Sys9xLiveAdd(block, SYS9X_LIVE_LARGE);
    CHECK(sys9xLiveGoneCount == released - 1 && sys9xLiveCount == 1);
    CHECK(WkN6Sys9xLiveTake(block) && sys9xLiveGoneCount == released && !sys9xLiveCount);
    CHECK(!WkN6Sys9xLiveTake(block));
    /* With the spares below a quarter of the low mark (used up at
     * DISPATCH_LEVEL, where none are taken), a freed large block is not
     * kept among the freed large blocks. */
    released = sys9xLiveGoneCount;
    currentIrql = DISPATCH_LEVEL;
    for (i = 0; sys9xLiveSpareCount >= SYS9X_LIVE_LOW / 4; ++i)
        WkN6Sys9xLiveAdd((PVOID)(ULONG_PTR)(0x50000008UL + i * 0x10UL), 0);
    WkN6Sys9xLiveAdd((PVOID)(ULONG_PTR)0x3ff00000UL, SYS9X_LIVE_LARGE);
    CHECK(WkN6Sys9xLiveTake((PVOID)(ULONG_PTR)0x3ff00000UL) && sys9xLiveGoneCount == released);
    while (i--) CHECK(WkN6Sys9xLiveTake((PVOID)(ULONG_PTR)(0x50000008UL + i * 0x10UL)));
    currentIrql = PASSIVE_LEVEL;
    CHECK(!sys9xLiveCount);

    /* The freed large blocks stop at 4096 (no memory behind these
     * addresses: the record holds addresses only); a further one is kept
     * among the recent frees, its second free refused there. */
    for (i = 0; sys9xLiveGoneCount < SYS9X_LIVE_GONE_MAX; ++i) {
        WkN6Sys9xLiveAdd((PVOID)(ULONG_PTR)(0x40000000UL + i * 0x1000UL), SYS9X_LIVE_LARGE);
        CHECK(WkN6Sys9xLiveTake((PVOID)(ULONG_PTR)(0x40000000UL + i * 0x1000UL)));
        CHECK(i < 2 * SYS9X_LIVE_GONE_MAX);
    }
    aligned = (PVOID)(ULONG_PTR)(0x40000000UL + i * 0x1000UL);
    WkN6Sys9xLiveAdd(aligned, SYS9X_LIVE_LARGE);
    CHECK(WkN6Sys9xLiveTake(aligned) && sys9xLiveGoneCount == SYS9X_LIVE_GONE_MAX);
    refused = sys9xRefusedFrees;
    CHECK(!WkN6Sys9xLiveTake(aligned) && sys9xRefusedFrees == refused + 1);
    CHECK(!WkN6Sys9xLiveTake((PVOID)(ULONG_PTR)0x40000000UL) && sys9xRefusedFrees == refused + 2);
    /* At PASSIVE_LEVEL the spares are topped up ahead of need. */
    block = NdisAllocateMemoryWithTagPriority(NULL, 0x20, 9, 0);
    CHECK(block && sys9xLiveSpareCount >= SYS9X_LIVE_LOW - 1);
    sysFree(block);

    /* A completed stop gives the slabs back and starts the free counts and
     * the recent frees again. */
    CHECK(WkN6SysStop() && !liveSlabs && !sys9xLiveSlabs && !sys9xLiveSpareCount && allocations == start);
    CHECK(!sys9xRefusedFrees && !sys9xPassedFrees && !sys9xLiveFreedAt);
    CHECK(!sys9xRefusedPageFrees && !sys9xLiveGoneCount);
    vmmVersion = 0x045a;
    vmmVersionNumber = "4.90.3000";
}

static void exerciseSePages(void)
{
    const char *modern[] = { "NdisMRegisterMiniportDriver" };
    const WKPB_RESOLVER native = { NULL, NULL, 0, nativeAnswer, NULL };
    WKPB_RESOLVER route;
    typedef NDIS_STATUS (__stdcall *ALLOCATE)(PVOID *, UINT, ULONG);
    typedef VOID (__stdcall *RELEASE)(PVOID, UINT, UINT);
    ALLOCATE allocate;
    RELEASE release;
    PVOID p, nativeBlock, live;
    ULONG tried, released, ptes, pte;
    unsigned poolCount = allocations, nativeCalls, reserveAttempts, i;

    exerciseNativePagePath(0x040a, "4.10.1998", 1);
    exerciseNativePagePath(0x045a, "4.90.3000", 0);
    exerciseNativePagePath(0x040a, NULL, 0);
    exerciseNativePagePath(0x040a, "4.10.22x2", 1);
    CHECK(WkN6SysSelectResolver(modern, 1, &native, &route));
    allocate = (ALLOCATE)route.Callback(route.Context, "ndis.sys", "NdisAllocateMemoryWithTag", 0);
    release = (RELEASE)route.Callback(route.Context, "ndis.sys", "NdisFreeMemory", 0);
    CHECK(allocate && release);

    vmmVersion = 0x040a;
    vmmVersionNumber = "4.10.2222";
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS && WkN6Sys9xSePages());
    tried = vmmAllocations;
    p = NdisAllocateMemoryWithTagPriority(NULL, SYS9X_PAGE - 1, 9, 0);
    CHECK(p && vmmAllocations == tried);
    sysFree(p);
    for (i = 0; i < 10; ++i) {
        /* Windows 2000 DDK wdm.h POOL_TYPE values and the first out-of-range types. */
        static const int routed[] = { 1, 0, 1, 0, 1, 0, 1, 0, 0, 0 };
        p = &vendorDevice;
        tried = vmmAllocations;
        CHECK(WkN6Sys9xTryPool((POOL_TYPE)i, SYS9X_PAGE, &p) == routed[i]);
        if (routed[i]) {
            CHECK(p && sys9xPageCharge == SYS9X_PAGE && vmmAllocations == tried + 1);
            sysFree(p);
        } else CHECK(p == &vendorDevice && vmmAllocations == tried);
    }
    tried = vmmAllocations;
    currentIrql = DISPATCH_LEVEL;
    p = NdisAllocateMemoryWithTagPriority(NULL, SYS9X_PAGE, 9, 0);
    CHECK(p && vmmAllocations == tried);
    sysFree(p);
    nativeCalls = stringAllocCalls;
    reserveAttempts = vmmReserveAllocations;
    CHECK(allocate(&nativeBlock, SYS9X_PAGE, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS);
    CHECK(stringAllocCalls == nativeCalls + 1 && !sys9xReserve && vmmAllocations == tried);
    CHECK(vmmReserveAllocations == reserveAttempts && currentIrql == DISPATCH_LEVEL);
    release(nativeBlock, SYS9X_PAGE, 0);
    currentIrql = PASSIVE_LEVEL;

    ptes = vmmPteReads;
    p = NdisAllocateMemoryWithTagPriority(NULL, SYS9X_PAGE + 1, 123, 0);
    CHECK(p && !((ULONG_PTR)p & SYS9X_PAGE_MASK) && vmmPteReads == ptes + 2);
    CHECK(WkN6RVmmCopyPtes((ULONG)((ULONG_PTR)p >> 12), 1, &pte, 0));
    CHECK((pte & SYS9X_PAGE_MASK) == 0x267UL);
    CHECK(sys9xPageCharge == 2 * SYS9X_PAGE && vmmAllocations == tried + 1);
    released = vmmReleases;
    CHECK(!WkN6SysStop());   /* A live record holds the image and its pools. */
    CHECK(sysWorkDevice == &vendorDevice && sysPacketPool && sysBufferPool && vmmReleases == released);
    CHECK(!sys9xPageStopped);
    currentIrql = DISPATCH_LEVEL;
    ((PUCHAR)p)[SYS9X_PAGE] = 77;
    CHECK(((PUCHAR)p)[SYS9X_PAGE] == 77);
    release((PUCHAR)p + 1, SYS9X_PAGE, 0);
    release((PUCHAR)p + 1, SYS9X_PAGE, 0);
    CHECK(sys9xBadPageFrees == 1 && vmmReleases == released);
    release(p, SYS9X_PAGE + 1, 0);
    CHECK(sys9xPages->State == SYS9X_PAGE_PENDING && sys9xBadPageFrees == 1);
    release(p, SYS9X_PAGE + 1, 0);
    CHECK(vmmReleases == released && sys9xBadPageFrees == 2);
    release(p, SYS9X_PAGE + 1, 0);
    CHECK(sys9xBadPageFrees == 2);
    currentIrql = PASSIVE_LEVEL;
    sys9xPagesStart();
    CHECK(sys9xBadPageFrees == 2 && !sys9xPageStopped && sys9xPageCharge == 2 * SYS9X_PAGE);
    sys9xDrainPages();
    CHECK(vmmReleases == released + 1 && !sys9xPageCharge);
    for (i = ROUTED_REUSE; i <= NATIVE_REUSE; ++i) {
        p = sysAllocate(SYS9X_PAGE, 9);
        /* Put a live record ahead of the one the drain will release. */
        live = sysAllocate(SYS9X_PAGE, 9);
        CHECK(p && live && p != live);
        released = vmmReleases;
        vmmReuse = i;
        sysFree(p);
        CHECK(vmmReuse == NO_REUSE && vmmReleases == released + (i == ROUTED_REUSE ? 2 : 1));
        CHECK(sys9xPages && sys9xPages->Base == (ULONG_PTR)live && sys9xPageCharge == SYS9X_PAGE);
        sysFree(live);
        CHECK(!sys9xPages && !sys9xPageCharge && sys9xBadPageFrees == 2);
    }
    p = sysAllocate(SYS9X_PAGE, 9);
    CHECK(p);
    released = vmmReleases;
    currentIrql = DISPATCH_LEVEL;
    sysFree(p);
    currentIrql = PASSIVE_LEVEL;
    CHECK(vmmReleases == released);
    CHECK(WkN6SysStop() && vmmReleases == released + 1 && allocations == poolCount);

    /* Cap is charged before entering VMM, after rounding, and until a
     * successful release returns. A blocked request reaches neither allocator. */
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    vmmProbeCap = 1;
    tried = vmmAllocations;
    p = sysAllocate(SYS9X_PAGE_CAP - 1, 9);
    CHECK(p && sys9xPageCharge == SYS9X_PAGE_CAP && vmmAllocations == tried + 1);
    CHECK(!sysAllocate(SYS9X_PAGE, 9) && !sysAllocate(SYS9X_PAGE_CAP + 1, 9));
    nativeCalls = stringAllocCalls;
    CHECK(allocate(&nativeBlock, SYS9X_PAGE, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS);
    /* The reserve stands outside the cap: made from VMM pages even now. */
    CHECK(nativeBlock && sys9xReserve && sys9xReserveVmm && stringAllocCalls == nativeCalls + 1);
    CHECK(sys9xPageExempt == sys9xReserveBytes);
    release(nativeBlock, SYS9X_PAGE, 0);
    vmmReleaseFailures = 1;
    released = vmmReleases;
    sysFree(p);
    CHECK(vmmReleases == released + 1 && sys9xPageCharge - sys9xPageExempt == SYS9X_PAGE_CAP);
    {
        SYS9X_PAGES *record = sys9xPages;
        while (record && record->Base != (ULONG_PTR)p) record = record->Next;
        CHECK(record && record->State == SYS9X_PAGE_PENDING && record->Handle && !record->Exempt);
    }
    currentIrql = DISPATCH_LEVEL;
    CHECK(WkN6Sys9xTryFree((PUCHAR)p + 1) && sys9xBadPageFrees == 1);
    currentIrql = PASSIVE_LEVEL;
    CHECK(WkN6Sys9xTryFree(p) && sys9xBadPageFrees == 2);
    /* The pending block, and the reserve. */
    CHECK(WkN6SysStop() && vmmReleases == released + 3 && !sys9xPageCharge && !sys9xPageExempt);
    /* The cap block and the reserve. */
    CHECK(vmmAllocations == tried + 2 && allocations == poolCount);
    vmmProbeCap = 0;

    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    tried = vmmAllocations;
    failAllocationTag = SYS_TAG;
    CHECK(!sysAllocate(SYS9X_PAGE, 9) && !failAllocationTag && !sys9xPageCharge && tried == vmmAllocations);
    vmmFailures = 1;
    CHECK(!sysAllocate(SYS9X_PAGE, 9) && !vmmFailures && !sys9xPageCharge && vmmAllocations == tried + 1);
    vmmMisaligned = 1;
    released = vmmReleases;
    CHECK(!sysAllocate(SYS9X_PAGE, 9) && vmmReleases == released + 1 && !sys9xPageCharge);
    vmmMisaligned = 0;
    for (i = 0; i < 6; ++i) {
        /* Failed PTE read, missing P or RW, then PWT, PCD and PAT. */
        static const ULONG badFlags[] = { 0, 1, 2, 8, 0x10, 0x80 };
        released = vmmReleases;
        vmmBadPteAt = vmmPteReads + 2;
        vmmBadPteFlags = badFlags[i];
        CHECK(!sysAllocate(SYS9X_PAGE + 1, 9) && vmmReleases == released + 1 && !sys9xPageCharge);
    }
    vmmBadPteAt = vmmPteReads + 1;
    vmmBadPteFlags = 0xe64;    /* U/S, accessed, dirty and available bits are ignored. */
    p = sysAllocate(SYS9X_PAGE, 9);
    CHECK(p);
    sysFree(p);
    vmmBadPteAt = vmmPteReads + 1;
    vmmBadPteFlags = 0x80;
    vmmReleaseFailures = 2;
    CHECK(!sysAllocate(SYS9X_PAGE, 9) && sys9xPageCharge == SYS9X_PAGE);
    CHECK(!WkN6SysStop() && sys9xPageCharge == SYS9X_PAGE);
    CHECK(WkN6SysStop() && !sys9xPageCharge && allocations == poolCount);

    for (i = 0; i < 4; ++i) {
        ULONG capacity = i < 3 ? SYS9X_RESERVE_MAX >> i : 0;
        vmmPageLimit = capacity / SYS9X_PAGE;
        CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
        tried = vmmAllocations;
        reserveAttempts = vmmReserveAllocations;
        failStringMemory = 1;
        p = NULL;
        if (capacity) {
            CHECK(allocate(&p, 8, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS);
            CHECK(p && sys9xReserveOut == 1 && sys9xReserveBytes == capacity && sys9xPageCharge == capacity);
            CHECK(currentIrql == PASSIVE_LEVEL && vmmReserveAllocations == reserveAttempts + i + 1);
            CHECK(!WkN6SysStop());
            release(p, 8, 0);
            nativeCalls = stringAllocCalls;
            CHECK(allocate(&p, SYS9X_PAGE, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS);
            CHECK(p && stringAllocCalls == nativeCalls + 1 && stringBlocks == 1 && !sys9xReserveOut);
            CHECK(vmmAllocations == tried + i + 1 && sys9xPageCharge == capacity);
            release(p, SYS9X_PAGE, 0);
            CHECK(!stringBlocks);
            failStringMemory = 1;
            CHECK(allocate(&p, SYS9X_PAGE, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS);
            CHECK(p && stringAllocCalls == nativeCalls + 2 && sys9xReserveOut == 1);
            CHECK(vmmAllocations == tried + i + 1 && sys9xPageCharge == capacity);
            release(p, SYS9X_PAGE, 0);
            CHECK(!sys9xReserveOut);
        } else {
            CHECK(allocate(&p, 8, SYS9X_STRING_TAG) == SYS_NDIS_FAILURE && !p && !sys9xReserve);
            CHECK(vmmAllocations == tried + 3 && !sys9xPageCharge);
        }
        CHECK(!failStringMemory && WkN6SysStop());
        CHECK(!sys9xReserve && !sys9xPageCharge && allocations == poolCount);
    }
    vmmPageLimit = SYS9X_PAGE_CAP / SYS9X_PAGE;
    exerciseStopWithBusyListener();
    exerciseStopWithFailedReserveRelease();
    exerciseReserveBacking();

    /* The machine decides below the cap: a block that would leave fewer
     * lockable pages than the floor (a quarter of those lockable at the
     * route's first start, 16 MiB at least) is refused before VMM, and the
     * first refusal of a start is traced with what was asked and left. */
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    sys9xLockableStart = 0x10000;        /* 256 MiB lockable: a 64 MiB floor */
    CHECK(sys9xPageFloor() == 0x4000);
    vmmLockablePages = 0x4000 + 2;
    tried = vmmAllocations;
    e9Length = 0;
    e9[0] = 0;
    p = sysAllocate(2 * SYS9X_PAGE, 9);
    CHECK(p && vmmAllocations == tried + 1);
    CHECK(!sysAllocate(3 * SYS9X_PAGE, 9) && vmmAllocations == tried + 1);
    CHECK(traced("WKN6R: page route refused bytes=00003000 charge=00002000\n"));
    CHECK(traced("WKN6R: page route lockable pages=00004002 floor=00004000\n"));
    e9Length = 0;
    e9[0] = 0;
    vmmLockablePages = 0x3fff;           /* below the floor: nothing more */
    CHECK(!sysAllocate(SYS9X_PAGE, 9) && vmmAllocations == tried + 1);
    CHECK(!traced("WKN6R: page route refused"));
    sysFree(p);
    sys9xLockableStart = 0x2000;         /* 32 MiB lockable: the 16 MiB floor */
    CHECK(sys9xPageFloor() == SYS9X_PAGE_FLOOR_MIN);
    vmmLockablePages = SYS9X_PAGE_FLOOR_MIN + 1;
    p = sysAllocate(SYS9X_PAGE, 9);
    CHECK(p && vmmAllocations == tried + 2);
    sysFree(p);
    CHECK(WkN6SysStop() && !sys9xPageCharge && allocations == poolCount);
    vmmLockablePages = 0x40000;
    sys9xLockableStart = 0;
    vmmVersion = 0x045a;
    vmmVersionNumber = "4.90.3000";
}

#ifdef WKN6_PAGEWATCH
/* The diagnostic watch: a page of a live block mapped to another frame is
 * traced once, with the entry, its caller and the recent decisions; a
 * native free of a page-aligned address is traced as it is made. */
static int watchTraced(const char *line)
{
    return strstr(traceLog, line) != NULL;
}

static void exercisePageWatch(void)
{
    PUCHAR p;
    ULONG first;
    unsigned poolCount = allocations, i;

    vmmVersion = 0x040a;
    vmmVersionNumber = "4.10.2222";
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS && WkN6Sys9xSePages());
    p = sysAllocate(40 * SYS9X_PAGE, 9);
    CHECK(p && sys9xPages && (PVOID)sys9xPages->Base == p && sys9xPages->Ptes && sys9xPages->Pages == 40);
    CHECK(sys9xPages->Ptes[0] == 0x00200267UL && sys9xPages->Ptes[39] == 0x0024e267UL);
    first = (ULONG)((ULONG_PTR)p >> 12);
    traceLength = 0;
    traceLog[0] = 0;
    WkN6Sys9xPageWatch("test", NULL);
    currentIrql = DISPATCH_LEVEL;
    WkN6Sys9xPageWatch("test", NULL);
    currentIrql = PASSIVE_LEVEL;
    CHECK(!watchTraced("page owner changed"));

    WkN6Sys9xWatchNote("pool free", (PVOID)(ULONG_PTR)0x5000, (PVOID)(ULONG_PTR)0x1234, 'N');
    CHECK(watchTraced("WKN6R: native free page-aligned api=pool free va=00005000 pc=00001234\n"));
    WkN6Sys9xWatchNote("pool free", (PVOID)(ULONG_PTR)0x5010, (PVOID)(ULONG_PTR)0x1234, 'N');
    WkN6Sys9xWatchNote("layer free", (PVOID)(ULONG_PTR)0x6000, (PVOID)(ULONG_PTR)0x1234, 'P');
    CHECK(!watchTraced("va=00005010 pc=") && !watchTraced("va=00006000 pc="));

    /* A page inside the block is found by the window that walks it. */
    vmmSwapPage = first + 20;
    vmmSwapPte = 0x0c63a267UL;
    /* At most three entries walk the 40 pages. */
    for (i = 0; i < 3 && !watchTraced("page owner changed"); ++i)
        WkN6Sys9xPageWatch("usb done", (PVOID)(ULONG_PTR)0xabc);
    CHECK(watchTraced(" page=00000014 old=00228267 new=0c63a267 at=usb done pc=00000abc\n"));
    CHECK(watchTraced(" decision=0000004e what=pool free va=00005000 pc=00001234\n"));
    CHECK(watchTraced(" decision=00000050 what=layer free va=00006000 pc=00001234\n"));
    /* Once per block. */
    traceLength = 0;
    traceLog[0] = 0;
    WkN6Sys9xPageWatch("usb done", NULL);
    CHECK(!watchTraced("page owner changed"));
    vmmSwapPage = 0;

    /* The first page of a new block is read at every entry. */
    sysFree(p);
    p = sysAllocate(2 * SYS9X_PAGE, 9);
    CHECK(p && sys9xPages->Ptes && !sys9xPages->WatchReported);
    vmmSwapPage = (ULONG)((ULONG_PTR)p >> 12);
    vmmSwapPte = 0;                      /* not present */
    traceLength = 0;
    traceLog[0] = 0;
    WkN6Sys9xPageWatch("timer", NULL);
    CHECK(watchTraced(" page=00000000 old=00200267 new=00000000 at=timer pc=00000000\n"));
    vmmSwapPage = 0;
    sysFree(p);
    CHECK(WkN6SysStop() && !sys9xPageCharge && !sys9xPages && allocations == poolCount);
    vmmVersion = 0x045a;
    vmmVersionNumber = "4.90.3000";
}
#endif

static VOID exerciseReserve(void)
{
    typedef NDIS_STATUS (__stdcall *ALLOCATE)(PVOID *, UINT, ULONG);
    typedef VOID (__stdcall *RELEASE)(PVOID, UINT, UINT);
    const char *modern[] = { "NdisMRegisterMiniportDriver" };
    WKPB_RESOLVER native, route;
    ALLOCATE allocate;
    RELEASE release;
    PVOID a = NULL, b = NULL, c = NULL, big = NULL, whole = NULL;
    PVOID chunks[4] = { NULL };
    unsigned before = allocations;
    unsigned i;
    memset(&native, 0, sizeof(native));
    native.Callback = nativeAnswer;
    CHECK(WkN6SysSelectResolver(modern, 1, &native, &route));
    allocate = (ALLOCATE)route.Callback(route.Context, "ndis.sys", "NdisAllocateMemoryWithTag", 0);
    release = (RELEASE)route.Callback(route.Context, "NDIS.SYS", "NdisFreeMemory", 0);
    CHECK(allocate == sys9xAllocateMemoryWithTag && release == sysFreeMemory);
    /* NDIS.VXD's own entry, behind the route's record (wkn6rlive.h). */
    CHECK(route.Callback(route.Context, "ndis.sys", "NdisAllocateMemory", 0) == (PVOID)sys9xAllocateMemory &&
          (PVOID)sys9xNativeAllocate == (PVOID)nativeAnswer);
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);

    /* Refused before any reserve exists, at DISPATCH_LEVEL: no reserve is
     * made there and the refusal stands. */
    currentIrql = DISPATCH_LEVEL;
    failStringMemory = 1;
    CHECK(allocate(&a, 0xe00, SYS9X_STRING_TAG) == SYS_NDIS_FAILURE && !a && !sys9xReserve && allocations == before);
    currentIrql = PASSIVE_LEVEL;

    /* NDIS.VXD's own block passes through; the reserve is made beside it. */
    refusePoolAllocation = offsetReservePool;
    CHECK(allocate(&a, 0x40, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS && a && stringBlocks == 1);
    refusePoolAllocation = NULL;
    CHECK(offsetPool && !offsetNextPool);
    CHECK(sys9xReserve && allocations == before + 1 && !sys9xReserveOut);
    CHECK((ULONG_PTR)a < (ULONG_PTR)sys9xReserve ||
          (ULONG_PTR)a - (ULONG_PTR)sys9xReserve >= TEST_RESERVE_BYTES);
    release(a, 0x40, 0);
    CHECK(!stringBlocks);

    /* Refused at DISPATCH_LEVEL: from the reserve, aligned, apart, writable. */
    currentIrql = DISPATCH_LEVEL;
    failStringMemory = 1;
    CHECK(allocate(&a, 0xe00, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS && !failStringMemory && !stringBlocks);
    failStringMemory = 1;
    CHECK(allocate(&b, 0x2000, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS && !stringBlocks);
    failStringMemory = 1;
    CHECK(allocate(&c, 1, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS && sys9xReserveOut == 3);
    CHECK((PUCHAR)a >= sys9xReserve && (PUCHAR)c < sys9xReserve + TEST_RESERVE_BYTES);
    CHECK(!((ULONG_PTR)a & 7) && !((ULONG_PTR)b & 7) && !((ULONG_PTR)c & 7));
    CHECK((PUCHAR)b >= (PUCHAR)a + 0xe00 && (PUCHAR)c >= (PUCHAR)b + 0x2000);
    memset(a, 0x11, 0xe00);
    memset(b, 0x22, 0x2000);
    memset(c, 0x33, 1);
    CHECK(((PUCHAR)a)[0xdff] == 0x11 && ((PUCHAR)b)[0] == 0x22 && ((PUCHAR)b)[0x1fff] == 0x22);
    /* More than is left, and more than the reserve: refused, as NDIS.VXD did. */
    big = &vendorDevice;
    failStringMemory = 1;
    CHECK(allocate(&big, TEST_RESERVE_BYTES, SYS9X_STRING_TAG) == SYS_NDIS_FAILURE && !big);
    failStringMemory = 1;
    CHECK(allocate(&big, TEST_RESERVE_BYTES - 0x1000, SYS9X_STRING_TAG) == SYS_NDIS_FAILURE && !big);
    /* Freed here, never in NDIS.VXD (its fake would count below zero), in
     * any order and twice; an address inside that is no block is ignored. */
    release(b, 0x2000, 0);
    release(b, 0x2000, 0);
    release((PUCHAR)a + 16, 1, 0);
    CHECK(sys9xReserveOut == 2 && !stringBlocks);
    release(a, 0xe00, 0);

    /* The scan needs multiple chunks live alongside small allocations. */
    for (i = 0; i < sizeof(chunks) / sizeof(chunks[0]); ++i) {
        failStringMemory = 1;
        CHECK(allocate(&chunks[i], TEST_CHUNK_BYTES, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS);
        CHECK(chunks[i] && sys9xReserveOut == i + 2 && !stringBlocks);
        CHECK(i ? (PUCHAR)chunks[i] >= (PUCHAR)chunks[i - 1] + TEST_CHUNK_BYTES
                : (PUCHAR)chunks[i] > (PUCHAR)c);
        memset(chunks[i], i + 1, TEST_CHUNK_BYTES);
    }
    CHECK(*(PUCHAR)c == 0x33);
    for (i = 0; i < sizeof(chunks) / sizeof(chunks[0]); ++i)
        CHECK(((PUCHAR)chunks[i])[TEST_CHUNK_BYTES - 1] == i + 1);

    release(chunks[1], TEST_CHUNK_BYTES, 0);
    failStringMemory = 1;
    CHECK(allocate(&b, TEST_CHUNK_BYTES, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS && b == chunks[1]);
    for (i = 0; i < sizeof(chunks) / sizeof(chunks[0]); ++i)
        release(chunks[i], TEST_CHUNK_BYTES, 0);
    release(c, 1, 0);
    CHECK(!sys9xReserveOut && !stringBlocks && allocations == before + 1);

    /* The freed neighbours join: the whole reserve is one block again. */
    failStringMemory = 1;
    CHECK(allocate(&whole, TEST_RESERVE_BYTES - SYS9X_RESERVE_HEAD, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS);
    CHECK(whole == (PVOID)(sys9xReserve + SYS9X_RESERVE_HEAD) && sys9xReserveOut == 1);
    currentIrql = PASSIVE_LEVEL;
    CHECK(!WkN6SysStop() && sys9xReserveOut == 1 && allocations == before + 1);
    CHECK(sysPacketPool && sysBufferPool && sysWorkDevice == &vendorDevice && offsetPool);
    release(whole, TEST_RESERVE_BYTES - SYS9X_RESERVE_HEAD, 0);
    CHECK(WkN6SysStop() && !sys9xReserve && !offsetPool && allocations == before);
    CHECK(!sysPacketPool && !sysBufferPool && !sysWorkDevice);
}

static ULONG reserveFloor;
static unsigned reserveAttempts;

static int refuseLargerReserve(SIZE_T bytes, ULONG tag)
{
    if (tag != SYS9X_RESERVE_TAG) return 0;
    CHECK(currentIrql == PASSIVE_LEVEL && reserveAttempts < 3);
    CHECK(bytes == (TEST_RESERVE_BYTES >> reserveAttempts) + 7);
    ++reserveAttempts;
    return bytes - 7 > reserveFloor;
}

static VOID exerciseReserveFallback(ULONG capacity, unsigned attempts)
{
    PVOID block = NULL;
    ULONG payload;
    unsigned before = allocations;

    CHECK(!sys9xReserve && currentIrql == PASSIVE_LEVEL);
    reserveFloor = capacity;
    reserveAttempts = 0;
    refusePoolAllocation = refuseLargerReserve;
    if (capacity) {
        failStringMemory = 1;
        CHECK(sys9xAllocateMemoryWithTag(&block, 1, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS);
        CHECK(sys9xReserveOut == 1 && allocations == before + 1 && !stringBlocks);
        CHECK(sys9xReserveBytes == capacity);
        sys9xFreeMemory(block, 1, 0);

        currentIrql = DISPATCH_LEVEL;
        failStringMemory = 1;
        CHECK(sys9xAllocateMemoryWithTag(&block, capacity, SYS9X_STRING_TAG) == SYS_NDIS_FAILURE && !block);
        payload = capacity - SYS9X_RESERVE_HEAD;
        failStringMemory = 1;
        CHECK(sys9xAllocateMemoryWithTag(&block, payload, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS);
        CHECK(block == sys9xReserve + SYS9X_RESERVE_HEAD && sys9xReserveOut == 1);
        ((PUCHAR)block)[payload - 1] = 0x5a;
        CHECK(!sys9xReserveGive(sys9xReserve + capacity));
        sys9xFreeMemory(block, payload, 0);
        currentIrql = PASSIVE_LEVEL;
    } else {
        CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
        failStringMemory = 1;
        CHECK(sys9xAllocateMemoryWithTag(&block, 1, SYS9X_STRING_TAG) == SYS_NDIS_FAILURE && !block);
        failStringMemory = 1;
        CHECK(sys9xAllocateMemoryWithTag(&block, 1, SYS9X_STRING_TAG) == SYS_NDIS_FAILURE && !block);
        CHECK(!sys9xReserve && allocations == before);
    }
    CHECK(reserveAttempts == attempts && !sys9xReserveOut && !stringBlocks);
    refusePoolAllocation = NULL;
    CHECK(WkN6SysStop() && !sys9xReserve && allocations == before);
    if (!capacity) {
        CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
        failStringMemory = 1;
        CHECK(sys9xAllocateMemoryWithTag(&block, 1, SYS9X_STRING_TAG) == NDIS_STATUS_SUCCESS);
        sys9xFreeMemory(block, 1, 0);
        CHECK(WkN6SysStop() && !sys9xReserve && allocations == before);
    }
}

/* Work items: the route's record on the executive queue, the routine given
 * no device, freed inside its own callback (record 0119, section 4.6). */
static VOID exerciseWork(void)
{
    PVOID work;
    unsigned before = allocations, calls = workCalls;
    work = NdisAllocateIoWorkItem(adapterHandle);
    CHECK(work != NULL);
    NdisQueueIoWorkItem(work, workCallback, &vendorContext);
    CHECK(queuedWorkItem && !queuedWork);
    runExecutiveItem();
    CHECK(workCalls == calls + 1 && queuedWorkItem && allocations > before);
    runExecutiveItem();
    CHECK(allocations == before);
    failAllocationTag = SYS_TAG;
    CHECK(!sysItemAllocate(&vendorDevice) && !failAllocationTag);
}

/* The packet pieces of the 98 family (record 0119, section 4.9). */
static VOID exerciseReceiveTrace(void)
{
    WK6_ADAPTER *adapter = Wk6ReferenceAdapter(adapterHandle);
    NDIS_PACKET nativePacket;
    WKN_PACKET *packet = (WKN_PACKET *)&nativePacket;
    WK6_RX_ITEM loan = {0}, received = {0};
    MDL head;
    size_t start;

    CHECK(adapter && !adapter->ReceivePackets);
    CHECK(rxTrace.Frames == 1 && rxTrace.Bytes == sizeof(frame) &&
        rxTrace.MaxLength == sizeof(frame) && rxTrace.Returns == 1 && !rxTrace.Outstanding);
    memset(&nativePacket, 0, sizeof(nativePacket));
    nativePacket.Private.Head = &head;
    nativePacket.Private.TotalLength = 1514;
    nativePacket.Private.ValidCounts = 1;
    rxTrace.Frames = WK6_RX_TRACE_INTERVAL - 2;
    traceReceiveIndication(adapter, &received, packet, 1514, 1);
    CHECK(!strstr(traceLog, "WKN6T: rx frames=") && !rxTrace.Mismatch && !rxTrace.Short);
    traceReceiveIndication(adapter, &received, packet, 1514, 1);
    CHECK(strstr(traceLog, "WKN6T: rx frames=00000100") && rxTrace.MaxLength == 1514);
    CHECK(strstr(traceLog, " wrap=32\n") && rxTrace.Returns == 1 && !rxTrace.Outstanding);

    nativePacket.Private.TotalLength = 1513;
    traceReceiveIndication(adapter, &received, packet, 1514, 1);
    CHECK(rxTrace.Mismatch == 1 && strstr(traceLog, "WKN6T: rx frames=00000101"));
    nativePacket.Private.ValidCounts = 0;
    traceReceiveIndication(adapter, &received, packet, 1514, 1);
    CHECK(rxTrace.Mismatch == 1);

    loan.TraceBuffer = &head;
    adapter->ReceivePackets = &loan;
    traceReceiveIndication(adapter, &received, packet, 10, 1);
    CHECK(rxTrace.Reused == 1 && rxTrace.Short == 1);
    loan.TraceBuffer = NULL;
    loan.Packet = packet;
    nativePacket.Private.Head = NULL;
    traceReceiveIndication(adapter, &received, packet, 1514, 1);
    CHECK(rxTrace.Reused == 2 && rxTrace.Short == 2 && rxTrace.Mismatch == 1);
    adapter->ReceivePackets = NULL;
    start = traceLength;
    sysTraceBusy = 1;
    Wk6ReturnPacket(adapter, packet);
    CHECK(sysTraceBusy == 1 && currentIrql == PASSIVE_LEVEL && traceLength == start);
    sysTraceBusy = 0;
    Wk6ReturnPacket(adapter, packet);
    CHECK(rxTrace.Returns == 3 && !rxTrace.Outstanding && strstr(traceLog + start, "WKN6T: rx unmatched return="));
    Wk6ReleaseAdapter(adapter);
}

static PNDIS_PACKET pendingReceive;

static VOID WK6_API holdReceive(PVOID lower, WKN_PACKET **packets, unsigned count)
{
    PNDIS_PACKET packet = (PNDIS_PACKET)packets[0];
    CHECK(lower == &lowerAdapter && count == 1 && !pendingReceive);
    if (packet->Status == (NDIS_STATUS)WKN6_STATUS_RESOURCES) {
        CHECK(!rxTrace.Outstanding);
    } else {
        CHECK(packet->Status == WKN6_STATUS_SUCCESS && rxTrace.Outstanding == 1);
        packet->Status = (NDIS_STATUS)WKN6_STATUS_PENDING;
        pendingReceive = packet;
    }
}

static VOID exerciseReceiveLoan(void)
{
    WK6_ADAPTER *adapter = Wk6ReferenceAdapter(adapterHandle);
    const WK6_BENEATH *original = adapter->Driver->Beneath;
    WK6_BENEATH beneath = *original;
    WKN6_NET_BUFFER_LIST_POOL_PARAMETERS parameters;
    WKN6_NET_BUFFER_LIST *list;
    PVOID mdl, pool;
    ULONG returns = rxTrace.Returns, frames = rxTrace.Frames;
    unsigned imageReturns = returnCalls, buffers = buffersOut;

    memset(&parameters, 0, sizeof(parameters));
    parameters.Header = makeHeader(0x80, 1, WKN6_SIZE_NBL_POOL_PARAMETERS_1);
    parameters.AllocateNetBuffer = TRUE;
    mdl = NdisAllocateMdl(adapterHandle, frame, sizeof(frame));
    pool = NdisAllocateNetBufferListPool(adapterHandle, &parameters);
    CHECK(mdl && pool);
    list = NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, mdl, 0, sizeof(frame));
    CHECK(list);
    beneath.IndicateReceivePacket = holdReceive;
    adapter->Driver->Beneath = &beneath;

    NdisMIndicateReceiveNetBufferLists(adapterHandle, list, 0, 1, 0);
    CHECK(pendingReceive && rxTrace.Frames == frames + 1 && rxTrace.Outstanding == 1 &&
        rxTrace.Returns == returns && returnCalls == imageReturns && buffersOut == buffers + 1);
    native.ReturnPacketHandler(nativeContext, pendingReceive);
    pendingReceive = NULL;
    CHECK(!rxTrace.Outstanding && rxTrace.Returns == returns + 1 &&
        returnCalls == imageReturns + 1 && buffersOut == buffers);

    NdisMIndicateReceiveNetBufferLists(adapterHandle, list, 0, 1, WKN6_RECEIVE_RESOURCES);
    CHECK(!pendingReceive && rxTrace.Frames == frames + 2 && !rxTrace.Outstanding &&
        rxTrace.Returns == returns + 1 && returnCalls == imageReturns + 1 && buffersOut == buffers);
    adapter->Driver->Beneath = original;
    NdisFreeNetBufferList(list);
    NdisFreeNetBufferListPool(pool);
    NdisFreeMdl(mdl);
    Wk6ReleaseAdapter(adapter);
}

static unsigned deferredSeen;
static WK6_ADAPTER *pauseDuringReceive;
static VOID WK6_API observeDeferredReceive(PVOID lower, WKN_PACKET **packets, unsigned count)
{
    PNDIS_PACKET packet = (PNDIS_PACKET)packets[0];
    PMDL buffer = packet->Private.Head;
    const UCHAR *bytes = buffer->MappedSystemVa;

    CHECK(lower == &lowerAdapter && count == 1 && currentIrql == DISPATCH_LEVEL);
    CHECK(buffer->ByteCount == sizeof(frame) && bytes[0] == ++deferredSeen);
    if (deferredSeen == 1) {
        CHECK(packet->Status == (NDIS_STATUS)WKN6_STATUS_RESOURCES);
    } else {
        CHECK(packet->Status == NDIS_STATUS_SUCCESS);
        native.ReturnPacketHandler(nativeContext, packet);
    }
    if (pauseDuringReceive) {
        WK6_ADAPTER *a = pauseDuringReceive;
        WKN6_ADAPTER_STATE halt = a->State;
        WKN6_U32 action;
        CHECK(!a->DeferredReceives && a->State.Receives == 1);
        CHECK(WkN6Halt(&halt, WKN6_STOP_SURPRISE, &action) && !WkN6HaltDrained(&halt));
        CHECK(WkN6PauseBegin(&a->State) && WkN6PauseComplete(&a->State));
        CHECK(a->State.State == WKN6_PAUSING);
        pauseDuringReceive = NULL;
    }
}

static VOID exerciseDeferredReceives(void)
{
    WK6_ADAPTER *adapter = Wk6ReferenceAdapter(adapterHandle);
    const WK6_BENEATH *original = adapter->Driver->Beneath;
    WK6_BENEATH beneath = *original;
    WKN6_NET_BUFFER_LIST_POOL_PARAMETERS parameters;
    WKN6_NET_BUFFER_LIST *borrowed, *loan;
    WK6_RX *first, *last;
    UCHAR data[sizeof(frame)] = {0};
    PVOID mdl, pool;
    unsigned returns = returnCalls, buffers = buffersOut, slots = adapter->RxPackets;

    memset(&parameters, 0, sizeof(parameters));
    parameters.Header = makeHeader(0x80, 1, WKN6_SIZE_NBL_POOL_PARAMETERS_1);
    parameters.AllocateNetBuffer = TRUE;
    mdl = NdisAllocateMdl(adapterHandle, data, sizeof(data));
    pool = NdisAllocateNetBufferListPool(adapterHandle, &parameters);
    CHECK(mdl && pool);
    borrowed = NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, mdl, 0, sizeof(data));
    loan = NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, mdl, 0, sizeof(data));
    CHECK(borrowed && loan);
    beneath.IndicateReceivePacket = observeDeferredReceive;
    adapter->Driver->Beneath = &beneath;

    laterHold = 1;
    currentIrql = DISPATCH_LEVEL;
    data[0] = 1;
    NdisMIndicateReceiveNetBufferLists(adapterHandle, borrowed, 0, 1, WKN6_RECEIVE_RESOURCES);
    currentIrql = PASSIVE_LEVEL;
    NdisFreeNetBufferList(borrowed);
    data[0] = 2;
    NdisMIndicateReceiveNetBufferLists(adapterHandle, loan, 0, 1, 0);
    data[0] = 3;
    CHECK(laterPending && !deferredSeen && returnCalls == returns &&
        buffersOut == buffers && adapter->RxPackets == slots + 2);
    eventTime();
    CHECK(deferredSeen == 2 && returnCalls == returns + 1 && buffersOut == buffers &&
        adapter->RxPackets == slots && !adapter->DeferredReceives && !adapter->DeferredReceiveTail);

    currentIrql = DISPATCH_LEVEL;
    NdisMIndicateReceiveNetBufferLists(adapterHandle, loan, 0, 1, 0);
    currentIrql = PASSIVE_LEVEL;
    CHECK(laterPending && adapter->DeferredReceives);
    Wk6Pause(adapterHandle);
    CHECK(adapter->State.State == WKN6_PAUSED && !adapter->DeferredReceives &&
        adapter->RxPackets == slots && returnCalls == returns + 2);
    eventTime();
    CHECK(deferredSeen == 2 && Wk6Restart(adapterHandle) == WKN6_STATUS_SUCCESS);

    /* Dispatch the tail first and leave the head for the real timer. */
    borrowed = NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, mdl, 0, sizeof(data));
    CHECK(borrowed);
    currentIrql = DISPATCH_LEVEL;
    data[0] = 4;
    NdisMIndicateReceiveNetBufferLists(adapterHandle, loan, 0, 1, 0);
    data[0] = 3;
    NdisMIndicateReceiveNetBufferLists(adapterHandle, borrowed, 0, 1, 0);
    first = adapter->DeferredReceives;
    last = adapter->DeferredReceiveTail;
    CHECK(first && last && first != last && first->Next == last);
    CHECK(sys9xLaterCancel(&last->Later));
    last->Later.Run(&last->Later);
    CHECK(adapter->DeferredReceives == first && adapter->DeferredReceiveTail == first && !first->Next);
    currentIrql = PASSIVE_LEVEL;
    pauseDuringReceive = adapter;
    eventTime();
    CHECK(!pauseDuringReceive && adapter->State.State == WKN6_PAUSED && !adapter->State.Receives);
    CHECK(deferredSeen == 4 && returnCalls == returns + 4 && buffersOut == buffers);
    CHECK(Wk6Restart(adapterHandle) == WKN6_STATUS_SUCCESS);

    /* Exercise the native enqueue refusal for an entry already linked there. */
    currentIrql = DISPATCH_LEVEL;
    NdisMIndicateReceiveNetBufferLists(adapterHandle, loan, 0, 1, 0);
    first = adapter->DeferredReceives;
    CHECK(first && unlinkDeferredReceive(adapter, first));
    CHECK(!deferReceive(adapter, first) && !adapter->DeferredReceives &&
        !adapter->DeferredReceiveTail && !first->Later.Next);
    discardReceive(first);
    CHECK(returnCalls == returns + 5 && !adapter->State.Receives);
    data[0] = 5;
    NdisMIndicateReceiveNetBufferLists(adapterHandle, loan, 0, 1, 0);
    eventTime();
    CHECK(deferredSeen == 5 && returnCalls == returns + 6);

    /* The timer has claimed the first RX. Pause must still cancel the
     * second, and the claimed callback keeps its ownership until it runs. */
    NdisMIndicateReceiveNetBufferLists(adapterHandle, loan, 0, 1, 0);
    first = adapter->DeferredReceives;
    CHECK(first && sys9xLaterUnlink(&sys9xLaterHead) == &first->Later);
    NdisMIndicateReceiveNetBufferLists(adapterHandle, borrowed, 0, 1, WKN6_RECEIVE_RESOURCES);
    last = adapter->DeferredReceiveTail;
    CHECK(last != first && last->List.PacketCount == 1 && !last->List.List);
    /* Like a window consumed by wifiReceive, an already retired window
     * must make both discard and FinishReceive idempotent for that window. */
    CHECK(WkN6ReturnPacket(&last->Windows[0], returnFlags()));
    CHECK(!last->Windows[0].Live && last->List.References == 1);
    NdisFreeNetBufferList(borrowed);
    CHECK(WkN6PauseBegin(&adapter->State));
    Wk6CancelDeferredReceives(adapter);
    CHECK(adapter->DeferredReceives == first && adapter->DeferredReceiveTail == first &&
        !first->Next && adapter->State.Receives == 1 && returnCalls == returns + 6);
    Wk6CancelDeferredReceives(adapter);
    CHECK(WkN6PauseComplete(&adapter->State) && adapter->State.State == WKN6_PAUSING);
    borrowed = NdisAllocateNetBufferAndNetBufferList(pool, 0, 0, mdl, 0, sizeof(data));
    CHECK(borrowed);
    NdisMIndicateReceiveNetBufferLists(adapterHandle, borrowed, 0, 1, 0);
    CHECK(adapter->DeferredReceiveTail == first && adapter->State.Receives == 1 &&
        returnCalls == returns + 7);
    NdisFreeNetBufferList(borrowed);
    first->Later.Run(&first->Later);
    CHECK(adapter->State.State == WKN6_PAUSED && adapter->RxPackets == slots &&
        !adapter->DeferredReceives && !adapter->DeferredReceiveTail && returnCalls == returns + 8);
    currentIrql = PASSIVE_LEVEL;
    eventTime();
    CHECK(deferredSeen == 5 && buffersOut == buffers && Wk6Restart(adapterHandle) == WKN6_STATUS_SUCCESS);
    laterHold = 0;

    adapter->Driver->Beneath = original;
    NdisFreeNetBufferList(loan);
    NdisFreeNetBufferListPool(pool);
    NdisFreeMdl(mdl);
    Wk6ReleaseAdapter(adapter);
}

static VOID exerciseBuffers(void)
{
    MDL first, second, locked;
    PVOID next;
    const WKN6_U8 *data;
    WKN6_U32 bytes;
    unsigned before = allocations, beforeQueries = bufferQueries, beforeAddresses = bufferAddressQueries;
    memset(&first, 0, sizeof(first));
    memset(&second, 0, sizeof(second));
    first.MappedSystemVa = frame;
    first.ByteCount = 10;
    first.Next = &second;
    second.MappedSystemVa = frame + 10;
    second.ByteCount = 20;
    /* A send buffer is read with NDIS.VXD's query, the chain by its leading link. */
    CHECK(sys9xDescribeBuffer(&first, &next, &data, &bytes) && next == &second && data == frame && bytes == 10);
    CHECK(sys9xDescribeBuffer(&second, &next, &data, &bytes) && !next && data == frame + 10 && bytes == 20);
    CHECK(bufferQueries == beforeQueries + 2 && bufferAddressQueries == beforeAddresses + 2);
    /* A metadata read still asks NDIS.VXD for the address: its export is not known to accept NULL. */
    CHECK(sys9xDescribeBuffer(&first, &next, NULL, &bytes) && next == &second && bytes == 10);
    CHECK(bufferQueries == beforeQueries + 3 && bufferAddressQueries == beforeAddresses + 3);
    /* A locked MDL with no system mapping is mapped with MmMapLockedPages;
     * a mapping that fails is a null mapping, refused where bytes are needed. */
    memset(&locked, 0, sizeof(locked));
    locked.ByteCount = sizeof(frame);
    locked.MdlFlags = MDL_PAGES_LOCKED;
    mapAnswer = NULL;
    CHECK(sysDescribeMdl(&locked, &next, &data, &bytes) && !data && bytes == sizeof(frame) && maps == 1);
    CHECK(!sysAllocateReceive(&lowerAdapter, &locked, sizeof(frame), WKN6_STATUS_SUCCESS));
    mapAnswer = frame;
    CHECK(sysDescribeMdl(&locked, &next, &data, &bytes) && data == frame && maps == 3);
    {
        UCHAR target[4] = { 0 };
        MDL skipped = { 0 }, empty = { 0 }, output = { 0 };
        WKN6_NET_BUFFER source = { 0 }, destination = { 0 };
        WKN6_U32 copied;
        unsigned beforeMaps = maps;
        skipped.MdlFlags = MDL_PARTIAL;
        skipped.ByteCount = 2;
        skipped.Next = &empty;
        empty.MdlFlags = MDL_PAGES_LOCKED;
        empty.Next = &locked;
        output.MdlFlags = MDL_SOURCE_IS_NONPAGED_POOL;
        output.MappedSystemVa = target;
        output.ByteCount = sizeof(target);
        source.CurrentMdl = &skipped;
        source.DataLength = 2 + sizeof(target);
        destination.CurrentMdl = &output;
        destination.DataLength = sizeof(target);
        CHECK(sysDescribeMdl(&skipped, &next, NULL, &bytes) && next == &empty && bytes == 2);
        CHECK(NdisCopyFromNetBufferToNetBuffer(&destination, 0, sizeof(target), &source, 2, &copied) ==
            WKN6_STATUS_SUCCESS && copied == sizeof(target));
        CHECK(maps == beforeMaps + 1 && !memcmp(target, frame, sizeof(target)));
    }
    /* A receive copy shorter than the frame, a refused buffer: nothing kept. */
    locked.ByteCount = 20;
    CHECK(!sysAllocateReceive(&lowerAdapter, &locked, sizeof(frame), WKN6_STATUS_SUCCESS));
    locked.ByteCount = sizeof(frame);
    failBuffer = 1;
    CHECK(!sysAllocateReceive(&lowerAdapter, &locked, sizeof(frame), WKN6_STATUS_SUCCESS));
    CHECK(!failBuffer && !buffersOut && allocations == before);
    {
        WKN_PACKET *packet = sysAllocateReceive(&lowerAdapter, &locked, sizeof(frame), WKN6_STATUS_SUCCESS);
        PNDIS_PACKET native = (PNDIS_PACKET)packet;
        CHECK(packet && buffersOut == 1 && native->HeaderSize == WKN6_ETHERNET_HEADER);
        CHECK(native->Private.Head != (PVOID)&locked && ((PMDL)native->Private.Head)->MappedSystemVa == frame);
        sysFreeReceive(packet);
        CHECK(!buffersOut && allocations == before);
    }
    mapAnswer = NULL;
}

static VOID NTAPI seOuterUnload(PDRIVER_OBJECT driver)
{
    sysUnload(driver);
}

static NTSTATUS NTAPI seNativeDispatch(PDEVICE_OBJECT device, PIRP irp)
{
    if (device != &seSecondFdo) {
        if (irp->Current->MajorFunction == IRP_MJ_PNP &&
            irp->Current->MinorFunction == IRP_MN_START_DEVICE) CHECK(seLive);
        return nativeDispatch(device, irp);
    }
    CHECK(irp->Current->MinorFunction == IRP_MN_REMOVE_DEVICE);
    seSecondPdo.AttachedDevice = NULL;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI seNativeAdd(PDRIVER_OBJECT driver, PDEVICE_OBJECT device)
{
    unsigned i;
    CHECK(currentIrql == PASSIVE_LEVEL);
    CHECK(extension.AddDevice == sysAddDevice && object.DriverUnload == seOuterUnload);
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) CHECK(object.MajorFunction[i] == sysDispatch);
    if (!seLive) return STATUS_UNSUCCESSFUL;
    if (device == &seSecondPdo) {
        CHECK(!seSecondPdo.AttachedDevice);
        device->AttachedDevice = &seSecondFdo;
        seSecondFdo.StackSize = (CCHAR)(device->StackSize + 1);
        return STATUS_SUCCESS;
    }
    return nativeAdd(driver, device);
}

static void seNativeRegistration(const NDIS_MINIPORT_CHARACTERISTICS *c)
{
    static NDIS_MINIPORT_CHARACTERISTICS first;
    static unsigned seRegistrations;
    if (!seMode) return;
    CHECK(!seLive && currentIrql == PASSIVE_LEVEL && !*initializedSpin);
    if (seRegistrations++) CHECK(!memcmp(&first, c, sizeof(first)));
    else first = *c;
    extension.AddDevice = seNativeAdd;
    object.MajorFunction[IRP_MJ_PNP] = seNativeDispatch;
    if (!failRegistration) seLive = 1;
}

static void seRemove(unsigned index, ULONG sub, int accepted)
{
    WKN6_9X_SE_REMOVAL listener = seListener[index];
    ULONG node = TEST_DEVNODE + index;
    int report = 0;
    if (listener) {
        surpriseRouteCalls = sub ? 1 : 2;
        report = listener(node, 4, sub);
        surpriseRouteCalls = 1;
        CHECK(report == !sub);
    } else {
        /* The unfixed route asks for the legacy listener at initialize. */
        CHECK(!index && removalListener);
        removalListener(node, 4, sub);
    }
    if (accepted) {
        dispatchIrp(index ? &seSecondFdo : &fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
        if (seReady && !sub && !seSecondPdo.AttachedDevice && !lowerFilter.AttachedDevice) seLive = 0;
    }
    if (report) listener(node, WK51_CONFIG_REMOVE_RESULT, accepted ? 0 : 0x13);
}

static unsigned seInitializes;

static WKN6_STATUS seInitialize(PVOID handle, PVOID context, WK6_INIT_PARAMETERS *parameters)
{
    ++seInitializes;
    return imageInitialize(handle, context, parameters);
}

static void exerciseSe(WKN6_MINIPORT_DRIVER_CHARACTERISTICS c)
{
    unsigned registered = registerCalls, attempt, before;
    PVOID vendorEntryHandle;
    seMode = 1;
    nativeKeepsEntries = 1;              /* SE has no native unload entry */
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    c.InitializeHandlerEx = seInitialize;
    CHECK(NdisMRegisterMiniportDriver(&object, &registryPath, &vendorContext, &c, &driverHandle) ==
        WKN6_STATUS_SUCCESS);
    vendorEntryHandle = driverHandle;
    WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
    object.DriverUnload = seOuterUnload;
    CHECK(extension.AddDevice(&object, &pdo) == STATUS_SUCCESS);
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE);

    /* An early remove leaves the boot reference until INIT_COMPLETE. */
    seRemove(0, 0, 1);
    CHECK(extension.AddDevice(&object, &pdo) == STATUS_SUCCESS && registerCalls == registered + 1);
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE);
    seReady = 1;
    seRemove(0, 0, 1);
    CHECK(!seLive);
    CHECK(extension.AddDevice(&object, &pdo) == STATUS_SUCCESS);  /* baseline fails here */
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE);
    CHECK(registerCalls == registered + 2 && seInitializes == 3 && nativeContext &&
        driverHandle == vendorEntryHandle);

    /* STOP, shutdown and a refused dynamic removal leave the registration. */
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_STOP_DEVICE);
    seRemove(0, 1, 0);
    seRemove(0, 0, 0);
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE);
    CHECK(registerCalls == registered + 2 && seLive);

    /* The second PDO never initializes, but retains the native record. */
    seSecondPdo.StackSize = 1;
    seSecondPdo.DriverObject = &object;
    seSecondFdo.DriverObject = &object;
    sysDrivers->Vendor.AddDevice = NULL; /* the shared fake only accepts the first PDO */

    /* Even with a live registration, every SE PDO needs its own listener. */
    CHECK(!sysDrivers->NativeEmpty);
    before = allocations;
    seSlotsFull = 1;
    CHECK(extension.AddDevice(&object, &seSecondPdo) == STATUS_DEVICE_NOT_READY);
    CHECK(!seSecondPdo.AttachedDevice && !seSecondQualified && !seListener[1]);
    CHECK(seLive && seListener[0] && !sysDrivers->NativeAdding &&
        registerCalls == registered + 2 && allocations == before);
    seSlotsFull = 0;
    CHECK(extension.AddDevice(&object, &seSecondPdo) == STATUS_SUCCESS);
    seRemove(0, 0, 1);
    CHECK(seLive && extension.AddDevice(&object, &pdo) == STATUS_SUCCESS &&
        registerCalls == registered + 2);
    seRemove(0, 0, 1);                   /* this add never initialized either */
    seRemove(1, 0, 1);
    CHECK(!seLive);

    failRegistration = 1;
    CHECK(extension.AddDevice(&object, &pdo) == STATUS_UNSUCCESSFUL && registerCalls == registered + 3);
    CHECK(object.DriverUnload == seOuterUnload && object.MajorFunction[IRP_MJ_PNP] == sysDispatch);
    CHECK(!qualified && !seListener[0] && !sysDrivers->Adapters && !seLive);
    failRegistration = 0;
    failNativeAdd = 1;
    for (attempt = 0; attempt < 2; ++attempt) {
        CHECK(extension.AddDevice(&object, &pdo) == STATUS_UNSUCCESSFUL && registerCalls == registered + 4);
        CHECK(!qualified && !seListener[0] && !sysDrivers->Adapters);
        CHECK(seLive && !lowerFilter.AttachedDevice);
    }
    failNativeAdd = 0;
    CHECK(extension.AddDevice(&object, &pdo) == STATUS_SUCCESS && registerCalls == registered + 4);
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE);
    seRemove(0, 1, 1);                   /* shutdown does not expire the record */
    CHECK(seLive && seInitializes == 5 && registerCalls == registered + 4);
    object.DriverUnload(&object);
    CHECK(WkN6SysStop() && !sysDrivers && !allocations && !bufferPools && configOpens == configCloses);
    seMode = 0;
}

static VOID exerciseStopWithNativeTimer(void)
{
    NDIS_MINIPORT_TIMER timer;
    BOOLEAN cancelled;
    unsigned runs = timerRuns;

    /* Cancelling the last waiting run leaves the native event armed. */
    memset(&timer, 0, sizeof(timer));
    sysInitializeTimer(&timer, NULL, ndisTimerFunction, &timer);
    laterHold = 1;
    sysSetNdis5Timer((PNDIS_TIMER)&timer, 20);
    fireArmedTimer();
    sysCancelNdis5Timer((PNDIS_TIMER)&timer, &cancelled);
    CHECK(cancelled && laterPending && sys9xLaterArmed && sys9xLaterHead == &sys9xLaterEnd);
    CHECK(!sysDrivers && !drivers && !sysKeepImages);
    /* Bypass the shared fixture's stop macro to keep the retention state. */
    laterCancelFails = 1;
    CHECK(!(WkN6SysStop)());
    CHECK(laterPending && sys9xLaterArmed && timerRuns == runs);
    laterCancelFails = 0;
    CHECK((WkN6SysStop)());
    CHECK(!laterPending && !sys9xLaterArmed && timerRuns == runs);
    laterHold = 0;
}

static NTSTATUS NTAPI bulkTraceLower(PDEVICE_OBJECT device, PIRP irp)
{
    (void)device;
    IoMarkIrpPending(irp);
    return STATUS_PENDING;
}

static NTSTATUS NTAPI bulkTraceUpperDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    unsigned *completions = context;
    (void)device;
    CHECK(irp->PendingReturned);
    ++*completions;
    return STATUS_SUCCESS;
}

static void checkUsbBulkTrace(void)
{
    static const struct {
        unsigned Pipe, Requested, Actual, In, Logged;
        ULONG NtStatus, UsbdStatus;
    } requests[] = {
        { 0x1234, 4096, 4096, 0, 1, STATUS_SUCCESS, 0 },
        { 0x5678, 4096, 128, 1, 1, STATUS_INVALID_PARAMETER, 0x80000300UL },
        { 0x1234, 4096, 4096, 0, 0, STATUS_SUCCESS, 0 },
        { 0x1234, 2048, 2048, 0, 0, STATUS_SUCCESS, 0 },
        { 0x1234, 8200, 8200, 0, 1, STATUS_SUCCESS, 0 }
    };
    DRIVER_OBJECT lowerDriverObject = {0};
    DEVICE_OBJECT lower = {0};
    SYS_DRIVER route = {0};
    SYS_ADAPTER adapter = {0};
    PDRIVER_DISPATCH saved = object.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL];
    PDEVICE_OBJECT tap;
    unsigned i, completions = 0, before = allocations;

    CHECK(!sysDrivers && !sysTaps);
    lowerDriverObject.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = bulkTraceLower;
    lower.DriverObject = &lowerDriverObject;
    lower.StackSize = 1;
    object.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = sysDispatch;
    route.Object = &object;
    route.Adapters = &adapter;
    adapter.Pdo = &pdo;
    sysDrivers = &route;
    tap = sysTapFor(&pdo, &fdo, &lower);
    CHECK(tap != &lower && lower.References == 1);

    for (i = 0; i < sizeof(requests) / sizeof(requests[0]); ++i) {
        SYS_URB_TRANSFER urb = {0};
        IRP irp = {0};
        PIO_STACK_LOCATION stack;
        char line[128];
        size_t start = traceLength;
        unsigned irpId = (ULONG)(ULONG_PTR)&irp;

        urb.Hdr.Length = sizeof(urb);
        urb.Hdr.Function = SYS_URB_BULK;
        urb.PipeHandle = (PVOID)(ULONG_PTR)requests[i].Pipe;
        urb.TransferFlags = requests[i].In ? SYS_URB_IN : 0;
        urb.TransferBufferLength = requests[i].Requested;
        irp.StackCount = 2;
        irp.CurrentLocation = 3;
        irp.Current = &irp.Stack[2];
        stack = IoGetNextIrpStackLocation(&irp);
        stack->MajorFunction = IRP_MJ_INTERNAL_DEVICE_CONTROL;
        stack->Parameters.DeviceIoControl.IoControlCode = SYS_URB_SUBMIT;
        stack->Parameters.Others.Argument1 = &urb;
        IoSetCompletionRoutine(&irp, bulkTraceUpperDone, &completions, TRUE, TRUE, TRUE);
        CHECK(IoCallDriver(tap, &irp) == STATUS_PENDING && completions == i);
        if (requests[i].Logged) {
            snprintf(line, sizeof(line), "WKN6T: usb transfer issue irp=%08x pipe=%08x requested=%08x in=%08x\n",
                irpId, requests[i].Pipe, requests[i].Requested, requests[i].In);
            CHECK(strstr(traceLog + start, line));
        }
        CHECK(!strstr(traceLog + start, "WKN6T: usb transfer done"));

        /* The final completion still has to unwind after its pipe list is freed. */
        if (i + 1 == sizeof(requests) / sizeof(requests[0])) {
            sysTapRemove(&pdo);
            CHECK(!sysTaps && allocations == before + 1 && lower.References == 1);
        }
        urb.TransferBufferLength = requests[i].Actual;
        urb.Hdr.Status = (LONG)requests[i].UsbdStatus;
        irp.IoStatus.Status = (NTSTATUS)requests[i].NtStatus;
        IoCompleteRequest(&irp, IO_NO_INCREMENT);
        CHECK(completions == i + 1);
        if (requests[i].Logged) {
            snprintf(line, sizeof(line),
                "WKN6T: usb transfer done irp=%08x pipe=%08x actual=%08x ntstatus=%08x usbdstatus=%08x\n",
                irpId, requests[i].Pipe, requests[i].Actual,
                (unsigned)requests[i].NtStatus, (unsigned)requests[i].UsbdStatus);
            CHECK(strstr(traceLog + start, line));
        } else {
            CHECK(!strstr(traceLog + start, "WKN6T: usb transfer "));
        }
    }
    CHECK(allocations == before && !lower.References && !object.DeviceObject);
    sysDrivers = NULL;
    object.MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = saved;
}

/* Record 0119, processor-counts amendment */
static PVOID nativeCountsResolver(PVOID context, const char *module,
    const char *name, unsigned ordinal)
{
    unsigned *lookups = context;
    (void)module;
    (void)name;
    (void)ordinal;
    ++*lookups;
    return NULL;
}

static void checkProcessorCounts(void)
{
    static const char name[] = "NdisGetCurrentProcessorCounts";
    const char *imports[] = { "NdisMRegisterMiniportDriver", name };
    unsigned lookups = 0;
    WKPB_RESOLVER native = { NULL, NULL, 0, nativeCountsResolver, &lookups }, route;
    WK6_PROCESSOR_COUNTS counts;
    ULONGLONG savedTicks = ticks;
    KIRQL savedIrql = currentIrql;
    ULONG idle = 0, total = 0, index = 1;

    CHECK(WkN6SysSelectResolver(imports, 2, &native, &route));
    CHECK(!route.Callback(route.Context, "ntoskrnl.exe", name, 0));
    counts = (WK6_PROCESSOR_COUNTS)route.Callback(route.Context, "ndis.sys", name, 0);
    CHECK(counts != NULL && !lookups);

    ticks = 156250 * (ULONGLONG)20 + 10;
    currentIrql = DISPATCH_LEVEL;
    counts(&idle, &total, &index);
    CHECK(idle == 20 && total == 20 && index == 0);

    idle = total = 0;
    index = 1;
    counts(&idle, NULL, NULL);
    counts(NULL, &total, NULL);
    counts(NULL, NULL, &index);
    counts(NULL, NULL, NULL);
    CHECK(idle == 20 && total == 20 && index == 0);
    CHECK(!lookups);

    currentIrql = savedIrql;
    ticks = savedTicks;
}

static PNDIS_CONFIGURATION_PARAMETER checkNativeString(PVOID opened, PUNICODE_STRING keyword,
    const WCHAR *expected, unsigned bytes)
{
    PNDIS_CONFIGURATION_PARAMETER parameter = NULL;
    NDIS_STATUS status;
    sysReadConfiguration(&status, &parameter, opened, keyword, NdisParameterString);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter && parameter->ParameterType == NdisParameterString);
    CHECK(parameter->ParameterData.StringData.Length == bytes - sizeof(WCHAR));
    CHECK(!memcmp(parameter->ParameterData.StringData.Buffer, expected, bytes));
    return parameter;
}

static PVOID openNativeStringConfig(SYS_CONFIGURATION *root)
{
    SYS_CONFIGURATION *lower = sysNewConfiguration();
    PVOID opened;
    CHECK(lower);
    InterlockedIncrement(SYS_INTERLOCKED_TARGET(root->References));
    lower->Root = root;
    CHECK(Wk6AdoptConfiguration(&sysBeneath, lower, &opened) == WKN6_STATUS_SUCCESS);
    return opened;
}

static SIZE_T refusedStringBytes;

static int refuseStringAllocation(SIZE_T bytes, ULONG tag)
{
    if (tag != SYS_TAG || bytes != refusedStringBytes) return 0;
    refusedStringBytes = 0;
    return 1;
}

static VOID exerciseNativeStringConfiguration(int late)
{
    static const char instance[] = "12aB!9";
    static const WCHAR wideInstance[] = L"12aB!9";
    SYS_CONFIGURATION *root;
    PVOID native, first, second;
    UNICODE_STRING empty, name, missing;
    NDIS_CONFIGURATION_PARAMETER value;
    PNDIS_CONFIGURATION_PARAMETER parameter = NULL, kept;
    NDIS_STATUS status;
    unsigned before = allocations, closes = configCloses, binary, numbers, live;

    testNativeStrings = nativeInitializing = 1;
    nativeStrings[0].Reads = nativeStrings[1].Reads = 0;
    setNativeString(&nativeStrings[0], "");
    setNativeString(&nativeStrings[1], instance);
    NdisOpenConfiguration(&status, &native, &configuration);
    CHECK(status == NDIS_STATUS_SUCCESS);
    root = sysAdoptConfiguration(native);
    CHECK(root);
    root->Adapter = 1;
    first = openNativeStringConfig(root);

    RtlInitUnicodeString(&empty, L"DefaultKey0");
    live = allocations;
    failAllocationTag = SYS_TAG;
    sysReadConfiguration(&status, &parameter, first, &empty, NdisParameterString);
    CHECK(status == (NDIS_STATUS)WKN6_STATUS_RESOURCES && !parameter && !failAllocationTag);
    CHECK(!nativeStrings[0].Reads && !root->NativeStrings && allocations == live);
    CHECK(traced("WKN6R: native string cache refused chars=0000000b\n"));

    RtlInitUnicodeString(&missing, L"Missing");
    sysReadConfiguration(&status, &parameter, first, &missing, NdisParameterString);
    CHECK(status == SYS_NDIS_FAILURE && !parameter && !root->NativeStrings && allocations == live);

    checkNativeString(first, &empty, L"", sizeof(L""));
    RtlInitUnicodeString(&name, L"NetCfgInstanceId");
    parameter = checkNativeString(first, &name, wideInstance, sizeof(wideInstance));
    parameter->ParameterData.StringData.Buffer[0] = 'X';
    Wk6CloseConfiguration(first);

    second = openNativeStringConfig(root);
    checkNativeString(second, &empty, L"", sizeof(L""));
    RtlInitUnicodeString(&name, L"netcfginstanceid");
    checkNativeString(second, &name, wideInstance, sizeof(wideInstance));
    CHECK(nativeStrings[0].Reads == 1 && nativeStrings[1].Reads == 1);
    CHECK(traced("WKN6R: native string reread served chars=00000000\n"));

    NdisReadConfiguration(&status, &parameter, native, &name, NdisParameterInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterData.IntegerData == 1);
    binary = nativeBinaryReads;
    numbers = nativeNumericReads;
    sysReadConfiguration(&status, &parameter, second, &name, NdisParameterInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterType == NdisParameterInteger &&
        parameter->ParameterData.IntegerData == 12);
    sysReadConfiguration(&status, &parameter, second, &name, NdisParameterHexInteger);
    CHECK(status == NDIS_STATUS_SUCCESS && parameter->ParameterType == NdisParameterHexInteger &&
        parameter->ParameterData.IntegerData == 0x12ab);
    CHECK(nativeBinaryReads == binary && nativeNumericReads == numbers);

    value.ParameterType = NdisParameterInteger;
    value.ParameterData.IntegerData = 8;
    live = allocations;
    sysWriteConfiguration(&status, second, &name, &value);
    CHECK(status == NDIS_STATUS_SUCCESS && allocations == live - 2);

    refusePoolAllocation = refuseStringAllocation;
    refusedStringBytes = sizeof(WCHAR);
    parameter = kept = checkNativeString(second, &name, L"8", sizeof(L"8"));
    CHECK(!refusedStringBytes && nativeStrings[1].Reads == 2);
    CHECK(traced("WKN6R: native string cache refused chars=00000001\n"));
    sysReadConfiguration(&status, &parameter, second, &name, NdisParameterString);
    CHECK(status == (NDIS_STATUS)WKN6_STATUS_RESOURCES && parameter == kept && nativeStrings[1].Reads == 2);
    sysReadConfiguration(&status, &parameter, second, &name, NdisParameterInteger);
    CHECK(status == (NDIS_STATUS)WKN6_STATUS_RESOURCES && parameter == kept);
    CHECK(nativeBinaryReads == binary && nativeNumericReads == numbers);

    live = allocations;
    sysWriteConfiguration(&status, second, &name, &value);
    CHECK(status == NDIS_STATUS_SUCCESS && allocations == live - 1);
    refusedStringBytes = sizeof(SYS_PARAMETER) + sizeof(L"8");
    sysReadConfiguration(&status, &parameter, second, &name, NdisParameterString);
    CHECK(status == (NDIS_STATUS)WKN6_STATUS_RESOURCES && parameter == kept && !refusedStringBytes);
    CHECK(nativeStrings[1].Reads == 3);
    refusePoolAllocation = NULL;

    parameter = checkNativeString(second, &name, L"8", sizeof(L"8"));
    checkNativeString(second, &empty, L"", sizeof(L""));
    CHECK(nativeStrings[0].Reads == 1 && nativeStrings[1].Reads == 3);

    if (late) {
        live = allocations;
        sysConfigurationLate(root, NULL);
        CHECK(root->Late && !root->Native && allocations == live - 3 && configCloses == closes + 1);
        CHECK(!memcmp(parameter->ParameterData.StringData.Buffer, L"8", sizeof(L"8")));
    }
    Wk6CloseConfiguration(second);
    sysReleaseConfiguration(root);
    CHECK(allocations == before && configCloses == closes + 1);
    testNativeStrings = nativeInitializing = 0;
}

static void check9xInstanceName(const WKPB_RESOLVER *route)
{
    static const WCHAR description[] = { 'P', 'C', 'I', ' ', 0x00e9, 0 };
    typedef VOID (__stdcall *RELEASE)(PVOID, UINT, UINT);
    QUERY_INSTANCE_NAME query = (QUERY_INSTANCE_NAME)
        route->Callback(route->Context, "ndis.sys", "NdisMQueryAdapterInstanceName", 0);
    const WKPB_RESOLVER native = { "ndis.sys", NULL, 0, NULL, NULL };
    RELEASE release = (RELEASE)sysResolveImport((PVOID)&native, "ndis.sys", "NdisFreeMemory", 0);
    UNICODE_STRING name;
    unsigned blocks = stringBlocks, calls = stringAllocCalls;

    CHECK(query && release);
    driverInstanceName = description;
    CHECK(query(&name, adapterHandle) == NDIS_STATUS_SUCCESS && stringBlocks == blocks + 1);
    CHECK(name.Length == sizeof(description) - sizeof(WCHAR) && name.MaximumLength == sizeof(description));
    CHECK(name.Buffer && name.Buffer != description && !memcmp(name.Buffer, description, sizeof(description)));
    release(name.Buffer, name.MaximumLength, 0);
    CHECK(stringBlocks == blocks);

    failStringMemory = 1;
    CHECK(query(&name, adapterHandle) == (NDIS_STATUS)WKN6_STATUS_RESOURCES);
    CHECK(!name.Buffer && !name.Length && !name.MaximumLength && !failStringMemory);
    driverInstanceName = NULL;
    RtlInitUnicodeString(&name, description);
    CHECK(query(&name, adapterHandle) == SYS_NDIS_FAILURE);
    CHECK(!name.Buffer && !name.Length && !name.MaximumLength);
    CHECK(stringAllocCalls == calls + 2 && stringBlocks == blocks);
}

static VOID WK6_API nativeCpuUsage(PULONG usage)
{
    *usage = 37;
}

static void checkRouteCpuUsage(void)
{
    typedef VOID (WK6_API *CPU_USAGE)(PULONG);
    static const char name[] = "NdisGetCurrentProcessorCpuUsage";
    const char *imports[] = { "NdisMRegisterMiniportDriver", name };
    const WKPB_ENTRY entries[] = { { name, (PVOID)nativeCpuUsage } };
    WKPB_RESOLVER native = { NULL, entries, 1, NULL, NULL }, route;
    CPU_USAGE cpuUsage;
    ULONG usage = 101;

    CHECK(WkN6SysSelectResolver(imports, 2, &native, &route));
    cpuUsage = (CPU_USAGE)route.Callback(route.Context, "ndis.sys", name, 0);
    CHECK(cpuUsage == nativeCpuUsage);
    cpuUsage(&usage);
    CHECK(usage == 37);

    native.Count = 0;
    CHECK(!route.Callback(route.Context, "ndis.sys", name, 0));
}

static unsigned compareUnicodeCalls;

LONG RtlCompareUnicodeString(PUNICODE_STRING a, PUNICODE_STRING b, BOOLEAN insensitive)
{
    ++compareUnicodeCalls;
    CHECK(a->Length == b->Length && a->Buffer[1] == 0 && b->Buffer[1] == 0);
    return insensitive ? 0 : a->Buffer[2] - b->Buffer[2];
}

static void checkCoverageStrings(const WKPB_RESOLVER *route)
{
    typedef LONG (WK6_API *COMPARE_ANSI)(PANSI_STRING, PANSI_STRING, BOOLEAN);
    typedef LONG (WK6_API *COMPARE_UNICODE)(PUNICODE_STRING, PUNICODE_STRING, BOOLEAN);
    typedef NDIS_STATUS (WK6_API *UPCASE)(PUNICODE_STRING, PUNICODE_STRING);
    COMPARE_ANSI compareAnsi = (COMPARE_ANSI)route->Callback(route->Context, "ndis.sys",
        "NdisCompareAnsiString", 0);
    COMPARE_UNICODE compareUnicode = (COMPARE_UNICODE)route->Callback(route->Context, "ndis.sys",
        "NdisCompareUnicodeString", 0);
    UPCASE upcase = (UPCASE)route->Callback(route->Context, "ndis.sys", "NdisUpcaseUnicodeString", 0);
    char mixed[] = {'a', 0, 'b'}, upper[] = {'A', 0, 'B'};
    ANSI_STRING a = {sizeof(mixed), sizeof(mixed), mixed};
    ANSI_STRING b = {sizeof(upper), sizeof(upper), upper};
    WCHAR wide[] = {'a', 0, 0x03c9}, capital[] = {'A', 0, 0x03a9};
    WCHAR storage[] = {1, 2, 3, 4};
    UNICODE_STRING source = {sizeof(wide), sizeof(wide), wide};
    UNICODE_STRING expected = {sizeof(capital), sizeof(capital), capital};
    UNICODE_STRING destination = {2, sizeof(wide) - sizeof(WCHAR), storage};

    CHECK(compareAnsi && compareUnicode && upcase);
    CHECK(compareAnsi(&a, &b, FALSE) > 0 && compareAnsi(&a, &b, TRUE) == 0);
    b.Length = 2;
    CHECK(compareAnsi(&b, &a, TRUE) < 0);
    b.Length = 3;
    upper[2] = 'C';
    CHECK(compareAnsi(&a, &b, TRUE) < 0);

    CHECK(compareUnicode(&source, &expected, FALSE) == 0x20);
    CHECK(compareUnicode(&source, &expected, TRUE) == 0 && compareUnicodeCalls == 2);

    CHECK(upcase(&destination, &source) == STATUS_BUFFER_OVERFLOW &&
        destination.Length == 2 && storage[0] == 1);
    destination.MaximumLength = sizeof(storage);
    CHECK(upcase(&destination, &source) == STATUS_SUCCESS);
    CHECK(destination.Length == sizeof(capital) && destination.MaximumLength == sizeof(storage) &&
        destination.Buffer == storage);
    CHECK(!memcmp(storage, capital, sizeof(capital)) && storage[3] == 4);
    CHECK(upcase(&source, &source) == STATUS_SUCCESS && !memcmp(wide, capital, sizeof(capital)));
}

int main(void)
{
    checkLibraryImports();
    typedef WKN6_STATUS (*REGISTER)(PDRIVER_OBJECT, PUNICODE_STRING, PVOID,
        const WKN6_MINIPORT_DRIVER_CHARACTERISTICS *, PVOID *);
    typedef WKN6_U32 (*VERSION)(void);
    WKN6_MINIPORT_DRIVER_CHARACTERISTICS c = imageCharacteristics();
    const char *modern[] = { "NdisGetVersion", "NdisMRegisterMiniportDriver" };
    WKPB_RESOLVER route;
    REGISTER reg;
    VERSION version;
    unsigned i, before;
    c.HaltHandlerEx = imageHaltAtEventTime;
    RtlInitUnicodeString(&registryPath, L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\Class\\Net\\0001");
    object.DriverExtension = &extension;
    extension.AddDevice = vendorAdd;
    object.DriverUnload = vendorUnload;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) object.MajorFunction[i] = vendorDispatch;
    fdo.DriverObject = vendorDevice.DriverObject = controlDevice.DriverObject = &object;
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i) lowerDriver.MajorFunction[i] = lowerFilterDispatch;
    lowerFilter.DriverObject = &lowerDriver;
    pdo.StackSize = 1;
    lowerFilter.StackSize = 2;
    pdo.AttachedDevice = &lowerFilter;
    nativeKeepsEntries = 1;
#ifdef WKN6_PAGEWATCH
    /* The watch build reads page entries at every entry: its own run. */
    exercisePageWatch();
    printf("wkn6sys9x_watch_test: %u checks passed\n", checks);
    return 0;
#endif

    /* The pools: a packet pool and a buffer pool for the receive copies. */
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    CHECK(sysPacketPool && sysBufferPool == &bufferPoolToken && bufferPools == 1);
    checkProcessorCounts();
    checkRouteCpuUsage();
    checkUsbBulkTrace();
    exerciseNativeStringConfiguration(1);
    exerciseNativeStringConfiguration(0);
    CHECK(WkN6SysSelectResolver(modern, 2, NULL, &route));
    reg = (REGISTER)route.Callback(route.Context, "NDIS.SYS", modern[1], 0);
    version = (VERSION)route.Callback(route.Context, "ndis.sys", modern[0], 0);
    CHECK(reg && version);
    easyNameChecks(&route);
    lockDpcChecks(&route);
    checkCoverageStrings(&route);
    derivedNameChecks(&route);

    /* The reported level from SYSTEM.INI's text, read at PASSIVE_LEVEL
     * (record 0119, section 4.8): no setting and invalid text give 6.20. */
    CHECK(version() == 0x00060014);
    levelSetting = "6.0";
    CHECK(version() == 0x00060000);
    levelSetting = "6.1";
    CHECK(version() == 0x00060001);
    levelSetting = "7.0";
    CHECK(version() == 0x00060014);
    levelSetting = "6.20";
    CHECK(version() == 0x00060014);
    levelSetting = "6.0";
    WkN6SysReadSetup();
    levelSetting = NULL;
    currentIrql = DISPATCH_LEVEL;
    CHECK(version() == 0x00060000);      /* no refresh above PASSIVE_LEVEL */
    currentIrql = PASSIVE_LEVEL;
    CHECK(version() == 0x00060014);

    /* NDIS.VXD's registration sets the dispatch entries only: the route
     * takes them, sets no AddDevice of its own and keeps an unload entry. */
    CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
    WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
    CHECK(traced("WKN6R: native registration set add.unload.pnp=00000004\n"));
    CHECK(extension.AddDevice == vendorAdd && object.DriverUnload == sysUnload);
    CHECK(!sysDrivers->Native.AddDevice && !sysDrivers->Native.Unload);
    for (i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
        CHECK(object.MajorFunction[i] == sysDispatch && sysDrivers->Native.Dispatch[i] == nativeDispatch);

    driverDescription = "Test USB Adapter";
    /* The start IRP reaches NDIS.VXD's FDO before the route knows it: it goes
     * to the native entry, and the lower initialize inside it makes the
     * device record (the vendor's MiniportAddDevice), calls the start
     * callback with an IRP of the route's own, then MiniportInitializeEx. */
    nativeFdo();
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE);
    CHECK(nativeIrps == 1 && addCalls == 1 && startDeviceCalls == 1 && nativeContext && !irpsOut);
    driverDescription = NULL;
    CHECK(sysDrivers->Adapters && sysDrivers->Adapters->RouteMade && sysDrivers->Adapters->Fdo == &fdo &&
        sysDrivers->Adapters->Pdo == &pdo && !sysDrivers->Filters && fdo.AttachedDevice == NULL);
    CHECK(traced("WKN6R: initialize pdo="));
    CHECK(traced("WKN6R: device record made by initialize, add=00000000\n"));
    CHECK(traced("WKN6R: start callback at initialize=00000000\n"));
    CHECK(traced("WKN6R: lower initialize=00000000\n"));
    {
        PVOID opened = openLate(adapterHandle), child = NULL;
        UNICODE_STRING subName;
        NDIS_STATUS status;
        CHECK(opened);
        check9xIntegerConfiguration(opened, 1);
        check9xDefaultTtl(opened, &driverKey);
        RtlInitUnicodeString(&subName, L"Sub");
        sysOpenKeyByName(&status, opened, &subName, &child);
        CHECK(status == NDIS_STATUS_SUCCESS && child);
        check9xDefaultTtl(child, &subKey);
        Wk6CloseConfiguration(child);
        Wk6CloseConfiguration(opened);
    }
    listHelperChecks(adapterHandle);
    exercisePacketsAndOids();            /* copies both ways: the send, then the receive in a native buffer */
    checkVendorDescription("Test USB Adapter");
    CHECK(bufferQueries && !buffersOut);
    exerciseReceiveTrace();
    exerciseReceiveLoan();
    exerciseDeferredReceives();
    exerciseBuffers();
    exerciseTimerReference();
    exerciseNdisTimers();
    exerciseWork();
    exerciseStrings();
    checkNdis51Names();
    check9xInstanceName(&route);

    /* Shutdown is always a power-off (record 0119, section 4.7). */
    inShutdown = 1;
    CHECK(nativeShutdown && shutdownContext == nativeContext);
    nativeShutdown(shutdownContext);
    currentIrql = DISPATCH_LEVEL;
    nativeShutdown(shutdownContext);
    currentIrql = DISPATCH_LEVEL + 1;
    nativeShutdown(shutdownContext);
    currentIrql = PASSIVE_LEVEL;
    inShutdown = 0;
    CHECK(shutdownCalls == 3);

    /* An unannounced removal of a live adapter is a surprise removal: the
     * image hears it before the halt, the halt is the surprise-removed one,
     * and the record goes with the removal (MiniportRemoveDevice). */
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
    CHECK(surpriseCalls == 1 && haltCalls == 1 && lastHalt == WKN6_HALT_SURPRISE_REMOVED);
    CHECK(removeCalls == 1 && !sysDrivers->Adapters && !adapters && !nativeContext);
    CHECK(traced("WKN6R: removal taken as surprise, minor=00000002\n"));

    /* An orderly removal (query-remove, a cancel, query-remove, removal) is
     * an ordinary halt. With no held key, Initialize reads through NDIS. */
    nativeFdo();
    failDriverKey = 1;
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE);
    failDriverKey = 0;
    CHECK(addCalls == 2 && startDeviceCalls == 2 && nativeContext);
    checkVendorDescription("");
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_QUERY_REMOVE_DEVICE);
    CHECK(sysDrivers->Adapters->Orderly);
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_CANCEL_REMOVE_DEVICE);
    CHECK(!sysDrivers->Adapters->Orderly);
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_QUERY_REMOVE_DEVICE);
    {   /* the image is paused before NDIS.VXD sees the removal (it closes
         * the bindings first, and a close waits for the open's sends) */
        unsigned pausesBefore = pauseCalls, irpsBefore = nativeIrps;
        dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
        CHECK(pauseCalls == pausesBefore + 1 && pauseAtNativeIrps == irpsBefore && nativeIrps == irpsBefore + 1);
        CHECK(traced("WKN6R: pause (none after a surprise notice) before the native removal, minor=00000002\n"));
    }
    CHECK(surpriseCalls == 1 && haltCalls == 2 && lastHalt == WKN6_HALT_DEINITIALIZED);
    CHECK(removeCalls == 2 && !sysDrivers->Adapters && !adapters);

    /* A failed lower initialize ends the start cycle and removes the record
     * the route made: an image refusal, a start callback refusal (the image's
     * initialize is not called) and no IRP for the start callback. */
    nativeFdo();
    {
        unsigned timersBefore = timerCalls, workBefore = workCalls, haltsBefore = haltCalls;
        unsigned beforeWork;
        SYS_TIMER *timer;
        failAsyncInitialize = 1;
        beforeFailedStartDpc = fireArmedTimer;
        laterHold = 1;
        CHECK(initializeNative() == WKN6_STATUS_FAILURE);
        failAsyncInitialize = 0;
        beforeFailedStartDpc = NULL;
        CHECK(haltCalls == haltsBefore && !adapters && !nativeContext);
        CHECK(laterPending && sys9xLaterHead == &sys9xLaterEnd);
        eventTime();                /* the event-time arm was cancelled during rundown */
        CHECK(timerCalls == timersBefore && queuedWorkItem && drivers->Refs == 2);
        beforeWork = allocations;
        runExecutiveItem();
        CHECK(workCalls == workBefore && queuedWorkItem && allocations == beforeWork);
        runExecutiveItem();
        CHECK(!queuedWorkItem && drivers->Refs == 1);
        timer = failedStartDpc->DeferredContext;
        CHECK(timer->References == 2);
        beforeWork = allocations;
        runFailedStartDpc();        /* DPC passes the arm to the NDIS.VXD event */
        CHECK(laterPending && !queuedWorkItem && timer->References == 2);
        eventTime();
        CHECK(timerCalls == timersBefore && queuedWorkItem && timer->References == 1 &&
            allocations == beforeWork && drivers->Refs == 1);
        runExecutiveItem();
        CHECK(!drivers->Refs && !asyncRetiring && !asyncHandles);
        laterHold = 0;
    }
    CHECK(addCalls == 3 && startDeviceCalls == 3 && removeCalls == 3 && !sysDrivers->Adapters && !adapters);
    startDeviceStatus = WKN6_STATUS_RESOURCES;
    adapterHandle = NULL;
    CHECK(initializeNative() == WKN6_STATUS_RESOURCES);
    startDeviceStatus = WKN6_STATUS_SUCCESS;
    CHECK(addCalls == 4 && startDeviceCalls == 4 && removeCalls == 4 && !adapterHandle && !sysDrivers->Adapters);
    failIrp = 1;
    CHECK(initializeNative() == WKN6_STATUS_RESOURCES);
    CHECK(!failIrp && addCalls == 5 && startDeviceCalls == 4 && removeCalls == 5 && !sysDrivers->Adapters);
    CHECK(traced("WKN6R: lower initialize=c000009a\n"));

    /* After a stop the FDO is known: the start callback runs from the PnP
     * hook on the start IRP, before NDIS.VXD's entry, and the record stays. */
    {
        char boundedDescription[127];
        /* The loader truncates an oversized DriverDesc before handing it to the glue. */
        memset(boundedDescription, 'A', sizeof(boundedDescription) - 1);
        boundedDescription[sizeof(boundedDescription) - 1] = 0;
        driverDescription = boundedDescription;
        CHECK(initializeNative() == WKN6_STATUS_SUCCESS && addCalls == 6 && startDeviceCalls == 5);
        driverDescription = NULL;
        checkVendorDescription(boundedDescription);
    }
    CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_PNP, IRP_MN_STOP_DEVICE) == STATUS_SUCCESS);
    CHECK(haltCalls == 3 && lastHalt == WK6_HALT_STOPPED && sysDrivers->Adapters && removeCalls == 5);
    before = nativeIrps;
    startDeviceStatus = WKN6_STATUS_FAILURE;
    CHECK(callDispatch(sysDispatch, &fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE) == STATUS_UNSUCCESSFUL);
    CHECK(startDeviceCalls == 6 && nativeIrps == before && !nativeContext);
    startDeviceStatus = WKN6_STATUS_SUCCESS;
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE);
    CHECK(startDeviceCalls == 7 && addCalls == 6 && nativeIrps == before + 1 && nativeContext);
    CHECK(traced("WKN6R: start callback at the start IRP=00000000\n"));
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_QUERY_REMOVE_DEVICE);
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
    CHECK(removeCalls == 6 && !sysDrivers->Adapters && !adapters && surpriseCalls == 1);

    /* The unload: no native unload entry, so the wrapper is terminated; the
     * vendor's entries come back. */
    object.DriverUnload(&object);
    CHECK(upperUnloads == 1 && vendorUnloads == 1 && terminated == 1 && !nativeUnloads && !sysDrivers);
    expectRestored();
    exerciseStopWithNativeTimer();
    CHECK(!sysPacketPool && !sysBufferPool && !bufferPools && !allocations);
    CHECK(configOpens == configCloses);

    /* A registration that does set AddDevice and an unload entry: the device
     * record comes from AddDevice, no filter device is attached, and the
     * start callback runs from the PnP hook. */
    nativeKeepsEntries = 0;
    CHECK(WkN6SysStart(&vendorDevice) == WKN6_STATUS_SUCCESS);
    CHECK(reg(&object, &registryPath, &vendorContext, &c, &driverHandle) == WKN6_STATUS_SUCCESS);
    WkN6SysDriverEntryComplete(&object, STATUS_SUCCESS);
    CHECK(traced("WKN6R: native registration set add.unload.pnp=00000007\n"));
    CHECK(extension.AddDevice == sysAddDevice && sysDrivers->Native.AddDevice == nativeAdd &&
        sysDrivers->Native.Unload == nativeUnload);
    CHECK(extension.AddDevice(&object, &pdo) == STATUS_SUCCESS && qualified);
    CHECK(addCalls == 7 && vendorAddCalls == 1 && nativeAddCalls == 1 && !sysDrivers->Filters && !filterDevices);
    CHECK(sysDrivers->Adapters && !sysDrivers->Adapters->RouteMade && sysDrivers->Adapters->Fdo == &fdo);
    CHECK(traced("WKN6R: device record made by AddDevice, fdo="));
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE);
    CHECK(startDeviceCalls == 8 && addCalls == 7 && nativeContext);
    /* Record 0119, section 4.7: an unplug reaches the route as WKN51.VXD's
     * configuration calls, before NDIS.VXD's handler and with no PnP IRP.
     * The listener was asked for once, at the first initialize. */
    CHECK(listenCalls == 1 && removalListener && traced("WKN6R: removal listener=00000001\n"));
    CHECK(sysDrivers->Adapters->DevNode == TEST_DEVNODE && traced("WKN6R: devnode=00c0de00\n"));
    if (removalListener) {
        unsigned pausesBefore = pauseCalls, irpsBefore = nativeIrps;
        removalListener(TEST_DEVNODE + 1, 0x0c, 0);        /* another devnode */
        removalListener(TEST_DEVNODE, 0x0c, 1);            /* a removal at shutdown */
        removalListener(TEST_DEVNODE, 0x01, 0);            /* a start */
        CHECK(pauseCalls == pausesBefore);
        CHECK(surpriseCalls == 1);
        CHECK(!sysDrivers->Adapters->Removing);
        removalListener(TEST_DEVNODE, 0x03, 1);            /* query-remove */
        CHECK(sysDrivers->Adapters->Orderly);
        removalListener(TEST_DEVNODE, 0x09, 0);            /* and its failure */
        CHECK(!sysDrivers->Adapters->Orderly);
        removalListener(TEST_DEVNODE, 0x0c, 0);            /* CONFIG_PREREMOVE of an unplug */
        /* Told of the surprise removal, the image is not paused as well
         * (the core's rule after a surprise removal). */
        CHECK(surpriseCalls == 2 && pauseCalls == pausesBefore && nativeIrps == irpsBefore);
        CHECK(sysDrivers->Adapters->Removing && traced("WKN6R: removal taken as surprise, devnode=00c0de00\n"));
        CHECK(traced("WKN6R: pause (none after a surprise notice) before NDIS.VXD's removal, devnode=00c0de00\n"));
        removalListener(TEST_DEVNODE, 0x04, 0);            /* CONFIG_REMOVE: told once */
        CHECK(surpriseCalls == 2 && pauseCalls == pausesBefore);
    }
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
    CHECK(surpriseCalls == 2 && lastHalt == WKN6_HALT_SURPRISE_REMOVED && removeCalls == 7 && !sysDrivers->Adapters);
    before = registerCalls;
    CHECK(extension.AddDevice(&object, &pdo) == STATUS_SUCCESS);
    /* The legacy listener can still be installed from the previous plug.
     * A qualification alone must not mark the new PDO as orderly. */
    CHECK(qualified && removalListener && !sysDrivers->Adapters->DevNode);
    removalListener(TEST_DEVNODE, 0x03, 1);              /* CONFIG_TEST, CAN_REMOVE */
    CHECK(!sysDrivers->Adapters->Orderly);
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_START_DEVICE);
    laterHold = 1;
    dispatchIrp(&fdo, IRP_MJ_PNP, IRP_MN_REMOVE_DEVICE);
    CHECK(registerCalls == before);       /* Me keeps its one lower registration */
    CHECK(nativeSleeps == 1 && laterPending && !otherRuns);
    CHECK(sys9xLaterCancel(&otherEvent) && laterPending);
    laterHold = 0;
    sysDeregisterMiniportDriver(driverHandle);
    CHECK(nativeUnloads == 1 && !sysDrivers && !drivers);
    CHECK(WkN6SysStop() && !laterPending && !allocations && !bufferPools && configOpens == configCloses);
    expectRestored();
    exerciseSe(c);
    exerciseSePages();
    exerciseReserve();
    exerciseLiveRecord(0x040a, "4.10.2222");
    exerciseLiveRecord(0x045a, "4.90.3000");
    exerciseReserveFallback(0x200000UL, 2);
    exerciseReserveFallback(0x100000UL, 3);
    exerciseReserveFallback(0, 3);
    CHECK(criticalWorkItems);                       /* the core's items went on the critical queue */
    CHECK(imageDelayedItems);                       /* the image's stayed on the delayed queue */
    printf("wkn6sys9x_test: %u checks passed\n", checks);
    return 0;
}
