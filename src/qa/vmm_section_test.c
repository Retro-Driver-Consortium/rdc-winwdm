/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdlib.h>

static void *modelAlignedAlloc(size_t alignment, size_t size);
static void modelFree(void *address);
#define aligned_alloc modelAlignedAlloc
#define free modelFree
#define WkObjectCreate unusedObjectCreate
#define WkObjectDereference unusedObjectDereference
#define WkPlatRestore modelRestore
#define WkPlatFreePages modelFreePages
#include "model.h"
#undef WkObjectCreate
#undef WkObjectDereference
#undef WkPlatRestore
#undef WkPlatFreePages
#undef aligned_alloc
#undef free

/* Recycle the actual addresses through the model's normal allocation
 * and free paths, independent of the host allocator's reuse policy. */
static struct {
    void *address;
    size_t size;
    BOOLEAN available;
} recycle[2];

static void *modelAlignedAlloc(size_t alignment, size_t size)
{
    for (size_t i = 0; i < sizeof(recycle) / sizeof(recycle[0]); ++i)
        if (recycle[i].available && recycle[i].size == size) {
            recycle[i].available = FALSE;
            return recycle[i].address;
        }
    return aligned_alloc(alignment, size);
}

static void modelFree(void *address)
{
    for (size_t i = 0; i < sizeof(recycle) / sizeof(recycle[0]); ++i)
        if (recycle[i].address == address) {
            CHECK(!recycle[i].available);
            recycle[i].available = TRUE;
            return;
        }
    free(address);
}

static void (*afterMaskRestore)(void);
static ULONG deferredPageHandle;
static BOOLEAN deferPageFree;

VOID WkPlatRestore(ULONG token)
{
    modelRestore(token);
    if (afterMaskRestore)
        afterMaskRestore();
}

VOID WkPlatFreePages(ULONG handle)
{
    if (deferPageFree) {
        CHECK(!disableDepth && !deferredPageHandle);
        deferredPageHandle = handle;
    } else {
        modelFreePages(handle);
    }
}

#include "vxd_imagesection.h"

#define SECTION_COMMIT 0x08000000UL
#define TEST_SECTION_LIMIT 0x4000000UL

static ULONG references;
static PVOID object;
static VOID (*destroy)(PVOID);
static BOOLEAN failHandle;

PVOID WkPoolAllocate(SIZE_T bytes) { return WkPlatAllocate((ULONG)bytes); }
VOID WkPoolFree(PVOID p) { WkPlatFree(p); }

PVOID WkObjectCreate(ULONG bytes, UCHAR kind, VOID (*remove)(PVOID))
{
    CHECK(!references && kind == WK_OBJECT_SECTION && kind != WK_OBJECT_PROCESS);
    object = WkPoolAllocate(bytes);
    if (object) {
        references = 1;
        destroy = remove;
    }
    return object;
}

VOID WkObjectReference(PVOID body)
{
    CHECK(body == object && references);
    ++references;
}

VOID WkObjectDereference(PVOID body)
{
    CHECK(body == object && references);
    if (!--references) {
        destroy(body);
        WkPoolFree(body);
        object = NULL;
    }
}

HANDLE WkHandleCreate(UCHAR kind, ULONG_PTR value)
{
    CHECK(kind == WK_HANDLE_OBJECT && value == (ULONG_PTR)object);
    return failHandle ? NULL : (HANDLE)4;
}

typedef NTSTATUS (NTAPI *CREATE_SECTION)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES,
    PLARGE_INTEGER, ULONG, ULONG, HANDLE);
typedef NTSTATUS (NTAPI *MAP_VIEW)(PVOID, PVOID *, SIZE_T *);
typedef NTSTATUS (NTAPI *UNMAP_VIEW)(PVOID);
typedef PVOID (NTAPI *LOCK_DATA)(PVOID);
typedef VOID (NTAPI *SECTION_LOCK)(PVOID);

typedef NTSTATUS (NTAPI *ALLOCATE_VM)(HANDLE, PVOID *, ULONG_PTR, PSIZE_T, ULONG, ULONG);
typedef NTSTATUS (NTAPI *FREE_VM)(HANDLE, PVOID *, PSIZE_T, ULONG);

#define CURRENT_PROCESS ((HANDLE)(ULONG_PTR)-1)
#define MEM_COMMIT 0x1000UL
#define MEM_RESERVE 0x2000UL
#define MEM_DECOMMIT 0x4000UL
#define MEM_RELEASE 0x8000UL
#define MEM_RESET 0x80000UL
#define MEM_TOP_DOWN 0x100000UL
#define MEM_WRITE_WATCH 0x200000UL
#define MEM_PHYSICAL 0x400000UL
#define MEM_LARGE_PAGES 0x20000000UL
#define MEM_DOS_LIM 0x40000000UL
#define MEM_4MB_PAGES 0x80000000UL
#define PAGE_NOACCESS 1
#define PAGE_GUARD 0x100
#define PAGE_NOCACHE 0x200
#define PAGE_WRITECOMBINE 0x400
#define PAGE_READONLY 2
#define PAGE_READWRITE 4
#define PAGE_EXECUTE_READ 0x20
#define PAGE_EXECUTE_READWRITE 0x40
#define STATUS_INVALID_HANDLE ((NTSTATUS)0xc0000008L)
#define STATUS_NO_MEMORY ((NTSTATUS)0xc0000017L)
#define STATUS_CONFLICTING_ADDRESSES ((NTSTATUS)0xc0000018L)
#define STATUS_UNABLE_TO_FREE_VM ((NTSTATUS)0xc000001aL)
#define STATUS_INVALID_PAGE_PROTECTION ((NTSTATUS)0xc0000045L)
#define STATUS_FREE_VM_NOT_AT_BASE ((NTSTATUS)0xc000009fL)
#define STATUS_MEMORY_NOT_ALLOCATED ((NTSTATUS)0xc00000a0L)
#define STATUS_INVALID_PARAMETER_3 ((NTSTATUS)0xc00000f1L)
#define STATUS_INVALID_PARAMETER_4 ((NTSTATUS)0xc00000f2L)
#define STATUS_INVALID_PARAMETER_5 ((NTSTATUS)0xc00000f3L)

static void testVirtualMemoryRefusals(ALLOCATE_VM allocate, FREE_VM release)
{
    static const ULONG unsupportedFlags[] = {
        MEM_RESET, MEM_WRITE_WATCH, MEM_PHYSICAL, MEM_LARGE_PAGES
    };
    PVOID base = NULL;
    SIZE_T bytes = 1, i;
    ULONG attempts;

    WkIrql = APC_LEVEL;
    CHECK(allocate(NULL, &base, 22, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_INVALID_PARAMETER);
    CHECK(release(NULL, &base, &bytes, 0) == STATUS_INVALID_PARAMETER);
    WkIrql = PASSIVE_LEVEL;
    CHECK(allocate(NULL, &base, 0, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_INVALID_HANDLE);
    CHECK(release((HANDLE)4, &base, &bytes, MEM_DECOMMIT) == STATUS_INVALID_HANDLE);
    CHECK(allocate(CURRENT_PROCESS, NULL, 0, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_INVALID_PARAMETER);
    CHECK(allocate(CURRENT_PROCESS, &base, 0, NULL, MEM_COMMIT, PAGE_READWRITE) == STATUS_INVALID_PARAMETER);
    CHECK(release(CURRENT_PROCESS, NULL, &bytes, MEM_DECOMMIT) == STATUS_INVALID_PARAMETER);
    CHECK(release(CURRENT_PROCESS, &base, NULL, MEM_DECOMMIT) == STATUS_INVALID_PARAMETER);
    CHECK(allocate(NULL, &base, 1, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_NOT_SUPPORTED);
    CHECK(allocate(CURRENT_PROCESS, &base, 21, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_NOT_SUPPORTED);
    CHECK(allocate(NULL, &base, 0, &bytes, MEM_TOP_DOWN, PAGE_GUARD) == STATUS_INVALID_PARAMETER_5);
    CHECK(allocate(NULL, &base, 0, &bytes, MEM_COMMIT | MEM_DECOMMIT, PAGE_READWRITE) == STATUS_INVALID_PARAMETER_5);
    CHECK(allocate(NULL, &base, 0, &bytes, MEM_RESET | MEM_DECOMMIT, PAGE_READWRITE) == STATUS_INVALID_PARAMETER_5);
    CHECK(allocate(NULL, &base, 0, &bytes, MEM_COMMIT | MEM_DOS_LIM, PAGE_READWRITE) == STATUS_INVALID_PARAMETER_5);
    CHECK(allocate(NULL, &base, 0, &bytes, MEM_COMMIT | MEM_4MB_PAGES, PAGE_READWRITE) == STATUS_INVALID_PARAMETER_5);
    for (i = 0; i < sizeof(unsupportedFlags) / sizeof(unsupportedFlags[0]); ++i) {
        CHECK(allocate(NULL, &base, 0, &bytes, unsupportedFlags[i], PAGE_READWRITE) == STATUS_NOT_SUPPORTED);
        CHECK(allocate(NULL, &base, 0, &bytes, MEM_COMMIT | unsupportedFlags[i], PAGE_GUARD) == STATUS_NOT_SUPPORTED);
    }
    CHECK(allocate(NULL, &base, 0, &bytes, MEM_COMMIT, PAGE_READWRITE | PAGE_GUARD) == STATUS_INVALID_PAGE_PROTECTION);
    CHECK(allocate(NULL, &base, 0, &bytes, MEM_COMMIT, PAGE_READWRITE | PAGE_NOCACHE) == STATUS_INVALID_PAGE_PROTECTION);
    CHECK(allocate(NULL, &base, 0, &bytes, MEM_COMMIT, PAGE_READWRITE | PAGE_WRITECOMBINE) == STATUS_INVALID_PAGE_PROTECTION);
    base = (PVOID)4096;
    CHECK(allocate(CURRENT_PROCESS, &base, 0, &bytes, MEM_COMMIT, PAGE_NOACCESS) == STATUS_INVALID_PAGE_PROTECTION);
    CHECK(allocate(CURRENT_PROCESS, &base, 0, &bytes, MEM_COMMIT | MEM_RESERVE, PAGE_NOACCESS) == STATUS_INVALID_PAGE_PROTECTION);
    CHECK(release((HANDLE)4, &base, &bytes, 0) == STATUS_INVALID_PARAMETER_4);
    CHECK(release(CURRENT_PROCESS, &base, &bytes, MEM_RELEASE | MEM_DECOMMIT) == STATUS_INVALID_PARAMETER_4);
    CHECK(base == (PVOID)4096 && bytes == 1 && !livePages && !liveBlocks && !liveContiguous);
    CHECK(release(CURRENT_PROCESS, &base, &bytes, MEM_RELEASE) == STATUS_MEMORY_NOT_ALLOCATED);
    CHECK(release(CURRENT_PROCESS, &base, &bytes, MEM_DECOMMIT) == STATUS_MEMORY_NOT_ALLOCATED);
    CHECK(base == (PVOID)4096 && bytes == 1);
    base = NULL;
    bytes = 0;
    CHECK(allocate(NULL, &base, 22, &bytes, 0, PAGE_GUARD) == STATUS_INVALID_PARAMETER_3);
    CHECK(allocate(NULL, &base, 0, &bytes, 0, PAGE_GUARD) == STATUS_INVALID_PARAMETER_5);
    CHECK(allocate(NULL, &base, 0, &bytes, MEM_COMMIT, PAGE_GUARD) == STATUS_INVALID_PAGE_PROTECTION);
    CHECK(allocate(NULL, &base, 0, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_INVALID_PARAMETER_4);
    CHECK(!base && !bytes && !livePages && !liveBlocks && !liveContiguous);
    attempts = heapAttempts;
    bytes = TEST_SECTION_LIMIT + 1;
    CHECK(allocate(CURRENT_PROCESS, &base, 0, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_NO_MEMORY);
    CHECK(!base && bytes == TEST_SECTION_LIMIT + 1 && !livePages && !liveBlocks && !liveContiguous);
    bytes = (SIZE_T)-1;
    CHECK(allocate(CURRENT_PROCESS, &base, 0, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_NO_MEMORY);
    CHECK(!base && bytes == (SIZE_T)-1 && !livePages && !liveBlocks && !liveContiguous);
    CHECK(heapAttempts == attempts);

    bytes = TEST_SECTION_LIMIT;
    attempts = heapAttempts;
    failPages = 1;
    CHECK(allocate(CURRENT_PROCESS, &base, 0, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_NO_MEMORY);
    CHECK(!failPages && heapAttempts == attempts);
    CHECK(!base && bytes == TEST_SECTION_LIMIT && !livePages && !liveBlocks && !liveContiguous);

    bytes = 4097;
    attempts = heapAttempts;
    failPool = 1;
    CHECK(allocate(CURRENT_PROCESS, &base, 0, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_NO_MEMORY);
    CHECK(!failPool && heapAttempts == attempts + 1);
    CHECK(!base && bytes == 4097 && !livePages && !liveBlocks && !liveContiguous);
}

static int allBytesEqual(const UCHAR *base, SIZE_T bytes, UCHAR value)
{
    while (bytes--)
        if (*base++ != value) return 0;
    return 1;
}

static void testVirtualMemoryRelease(ALLOCATE_VM allocate, FREE_VM release)
{
    static const struct {
        SIZE_T offset;
        SIZE_T size;
        NTSTATUS status;
    } cases[] = {
        { 0, 8192, STATUS_SUCCESS },
        { 0, 4097, STATUS_SUCCESS },
        { 0, 4096, STATUS_UNABLE_TO_FREE_VM },
        { 0, 8193, STATUS_UNABLE_TO_FREE_VM },
        { 1, 8191, STATUS_UNABLE_TO_FREE_VM },
        { 1, 0, STATUS_FREE_VM_NOT_AT_BASE }
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        PVOID base = NULL, request;
        SIZE_T bytes = 8192;

        CHECK(allocate(CURRENT_PROCESS, &base, 0, &bytes, MEM_RESERVE, PAGE_NOACCESS) == STATUS_SUCCESS);
        if (!base) return;
        CHECK(bytes == 8192);
        CHECK(allocate(CURRENT_PROCESS, &base, 0, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
        CHECK(livePages == 2 && liveBlocks == 1 && !liveContiguous);
        memset(base, 0xa5, 8192);

        request = (UCHAR *)base + cases[i].offset;
        bytes = cases[i].size;
        CHECK(release(CURRENT_PROCESS, &request, &bytes, MEM_RELEASE) == cases[i].status);
        if (cases[i].status == STATUS_SUCCESS) {
            CHECK(request == base && bytes == 8192);
            CHECK(!livePages && !liveBlocks && !liveContiguous);
        } else {
            CHECK(request == (UCHAR *)base + cases[i].offset && bytes == cases[i].size);
            CHECK(livePages == 2 && liveBlocks == 1 && !liveContiguous);
            if (livePages) CHECK(allBytesEqual(base, 8192, 0xa5));
        }
        if (liveBlocks) {
            bytes = 0;
            CHECK(release(CURRENT_PROCESS, &base, &bytes, MEM_RELEASE) == STATUS_SUCCESS);
            CHECK(bytes == 8192 && !livePages && !liveBlocks && !liveContiguous);
        }
    }
}

static const UCHAR *decommitPages;
static ULONG decommitRestores;
static FREE_VM releaseDuringDecommit;

static void observeDecommit(void)
{
    CHECK(!disableDepth);
    ++decommitRestores;
    CHECK(allBytesEqual(decommitPages, 4096, decommitRestores >= 2 ? 0 : 0xa5));
    CHECK(allBytesEqual(decommitPages + 4096, 4096, decommitRestores >= 3 ? 0 : 0xa5));
    if (releaseDuringDecommit && decommitRestores == 2) {
        PVOID base = (PVOID)(decommitPages - 4096);
        SIZE_T bytes = 0;

        afterMaskRestore = NULL;
        /* Keep the backing store readable so an erroneous write can be detected. */
        deferPageFree = TRUE;
        CHECK(releaseDuringDecommit(CURRENT_PROCESS, &base, &bytes, MEM_RELEASE) == STATUS_SUCCESS);
        deferPageFree = FALSE;
        CHECK(bytes == 16384 && deferredPageHandle);
    }
}

static void testVirtualMemoryDecommit(ALLOCATE_VM allocate, FREE_VM release)
{
    PVOID base = NULL, request;
    SIZE_T bytes = 16384;
    UCHAR *region;

    CHECK(allocate(CURRENT_PROCESS, &base, 0, &bytes, MEM_RESERVE, PAGE_READWRITE) == STATUS_SUCCESS);
    if (!base) return;
    CHECK(bytes == 16384);
    region = base;
    decommitPages = region + 4096;

    memset(region, 0xa5, 16384);
    request = region + 8191;
    bytes = 2;
    decommitRestores = 0;
    afterMaskRestore = observeDecommit;
    CHECK(release(CURRENT_PROCESS, &request, &bytes, MEM_DECOMMIT) == STATUS_SUCCESS);
    afterMaskRestore = NULL;
    CHECK(decommitRestores == 3 && !disableDepth);
    CHECK(request == region + 4096 && bytes == 8192);
    CHECK(allBytesEqual(region, 4096, 0xa5));
    CHECK(allBytesEqual(region + 4096, 8192, 0));
    CHECK(allBytesEqual(region + 12288, 4096, 0xa5));

    memset(region, 0xa5, 16384);
    request = region + 8191;
    bytes = 2;
    decommitRestores = 0;
    releaseDuringDecommit = release;
    afterMaskRestore = observeDecommit;
    CHECK(release(CURRENT_PROCESS, &request, &bytes, MEM_DECOMMIT) == STATUS_SUCCESS);
    afterMaskRestore = NULL;
    releaseDuringDecommit = NULL;
    CHECK(decommitRestores == 2 && !disableDepth);
    CHECK(request == region + 4096 && bytes == 8192);
    CHECK(allBytesEqual(region + 8192, 4096, 0xa5));
    if (deferredPageHandle) {
        modelFreePages(deferredPageHandle);
        deferredPageHandle = 0;
    } else {
        bytes = 0;
        CHECK(release(CURRENT_PROCESS, &base, &bytes, MEM_RELEASE) == STATUS_SUCCESS);
    }
    CHECK(!livePages && !liveBlocks);
}

static void testVirtualMemoryRanges(ALLOCATE_VM allocate, FREE_VM release)
{
    PVOID base = NULL, other = NULL, request;
    SIZE_T bytes = 8193, otherBytes = 1;
    UCHAR *region;

    CHECK(allocate(CURRENT_PROCESS, &base, 0, &bytes, MEM_RESERVE | MEM_TOP_DOWN, PAGE_READONLY) == STATUS_SUCCESS);
    CHECK(base && !((ULONG_PTR)base & 4095) && bytes == 12288);
    if (!base) return;
    region = base;
    CHECK(livePages == 3 && liveBlocks == 1 && !liveContiguous);
    CHECK(allBytesEqual(region, 12288, 0));
    memset(region, 0xa5, 12288);

    CHECK(allocate(CURRENT_PROCESS, &other, 0, &otherBytes, MEM_RESERVE | MEM_COMMIT,
                   PAGE_EXECUTE_READWRITE) == STATUS_SUCCESS);
    CHECK(other && other != base && otherBytes == 4096);
    request = region + 4095;
    bytes = 2;
    CHECK(allocate(CURRENT_PROCESS, &request, 0, &bytes, MEM_COMMIT, PAGE_EXECUTE_READ) == STATUS_SUCCESS);
    CHECK(request == base && bytes == 8192 && allBytesEqual(region, 12288, 0xa5));
    request = region + 1;
    bytes = 1;
    CHECK(allocate(CURRENT_PROCESS, &request, 0, &bytes, MEM_RESERVE | MEM_COMMIT,
                   PAGE_READWRITE) == STATUS_CONFLICTING_ADDRESSES);
    CHECK(request == region + 1 && bytes == 1);
    bytes = 0;
    CHECK(allocate(CURRENT_PROCESS, &request, 0, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_INVALID_PARAMETER_4);
    request = (PVOID)4096;
    bytes = 1;
    CHECK(allocate(CURRENT_PROCESS, &request, 0, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_CONFLICTING_ADDRESSES);
    request = region + 12287;
    bytes = 2;
    CHECK(allocate(CURRENT_PROCESS, &request, 0, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_CONFLICTING_ADDRESSES);
    CHECK(release(CURRENT_PROCESS, &request, &bytes, MEM_DECOMMIT) == STATUS_UNABLE_TO_FREE_VM);
    bytes = (SIZE_T)-1;
    CHECK(allocate(CURRENT_PROCESS, &request, 0, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_NO_MEMORY);
    CHECK(release(CURRENT_PROCESS, &request, &bytes, MEM_DECOMMIT) == STATUS_UNABLE_TO_FREE_VM);
    CHECK(request == region + 12287 && bytes == (SIZE_T)-1);

    bytes = 0;
    CHECK(release(CURRENT_PROCESS, &request, &bytes, MEM_RELEASE) == STATUS_FREE_VM_NOT_AT_BASE);
    CHECK(release(CURRENT_PROCESS, &request, &bytes, MEM_DECOMMIT) == STATUS_FREE_VM_NOT_AT_BASE);
    request = region + 8191;
    bytes = 2;
    CHECK(release(CURRENT_PROCESS, &request, &bytes, MEM_DECOMMIT) == STATUS_SUCCESS);
    CHECK(request == region + 4096 && bytes == 8192);
    CHECK(allBytesEqual(region, 4096, 0xa5) && allBytesEqual(region + 4096, 8192, 0));
    request = region + 8193;
    bytes = 1;
    CHECK(allocate(CURRENT_PROCESS, &request, 0, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    CHECK(request == region + 8192 && bytes == 4096 && allBytesEqual(region + 8192, 4096, 0));

    request = base;
    bytes = 0;
    CHECK(release(CURRENT_PROCESS, &request, &bytes, MEM_DECOMMIT) == STATUS_SUCCESS);
    CHECK(request == base && bytes == 12288 && allBytesEqual(region, 12288, 0));
    CHECK(livePages == 4 && liveBlocks == 2 && !liveContiguous);
    bytes = 0;
    CHECK(release(CURRENT_PROCESS, &request, &bytes, MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(request == base && bytes == 12288);
    CHECK(livePages == 1 && liveBlocks == 1);
    bytes = 0;
    CHECK(release(CURRENT_PROCESS, &request, &bytes, MEM_RELEASE) == STATUS_MEMORY_NOT_ALLOCATED);
    CHECK(request == base && !bytes);
    CHECK(release(CURRENT_PROCESS, &other, &bytes, MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(bytes == 4096 && !livePages && !liveBlocks && !liveContiguous);
}

static FREE_VM recycleRelease;
static ALLOCATE_VM recycleAllocate;
static PVOID replacement;

static void replaceDuringDecommit(void)
{
    PVOID base = recycle[0].address;
    SIZE_T bytes = 0;

    if (++decommitRestores != 2) return;
    afterMaskRestore = NULL;
    CHECK(allBytesEqual(base, 4096, 0));
    CHECK(recycleRelease(CURRENT_PROCESS, &base, &bytes, MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(bytes == 8192 && !livePages && !liveBlocks);
    CHECK(recycle[0].available && recycle[1].available);
    CHECK(recycleAllocate(CURRENT_PROCESS, &replacement, 0, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    CHECK(replacement == base && !recycle[0].available && !recycle[1].available);
    CHECK(lastHeapAllocation == (UCHAR *)recycle[1].address + sizeof(ULONG));
    if (replacement) memset(replacement, 0x5a, 8192);
}

static void testVirtualMemoryReuse(ALLOCATE_VM allocate, FREE_VM release)
{
    PVOID base = NULL, request;
    SIZE_T bytes = 8192;

    CHECK(allocate(CURRENT_PROCESS, &base, 0, &bytes, MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    if (!base) return;
    memset(base, 0xa5, 8192);
    recycle[0].address = base;
    recycle[0].size = 8192;
    recycle[1].address = (UCHAR *)lastHeapAllocation - sizeof(ULONG);
    recycle[1].size = 4096;
    recycleRelease = release;
    recycleAllocate = allocate;

    decommitRestores = 0;
    afterMaskRestore = replaceDuringDecommit;
    request = base;
    CHECK(release(CURRENT_PROCESS, &request, &bytes, MEM_DECOMMIT) == STATUS_SUCCESS);
    afterMaskRestore = NULL;
    CHECK(request == base && bytes == 8192 && decommitRestores == 2 && !disableDepth);
    CHECK(replacement == base);
    if (replacement) {
        CHECK(allBytesEqual(replacement, 8192, 0x5a));
        bytes = 0;
        CHECK(release(CURRENT_PROCESS, &replacement, &bytes, MEM_RELEASE) == STATUS_SUCCESS);
    }
    CHECK(!livePages && !liveBlocks && !liveContiguous);
    for (size_t i = 0; i < sizeof(recycle) / sizeof(recycle[0]); ++i) {
        CHECK(recycle[i].available);
        if (recycle[i].available) free(recycle[i].address);
    }
    memset(recycle, 0, sizeof(recycle));
}

static void testVirtualMemory(void)
{
    const WK_EXPORT *entry;
    ALLOCATE_VM allocate = NULL;
    FREE_VM release = NULL;

    for (entry = WkSectionExports; entry->Name; ++entry) {
        if (!strcmp(entry->Name, "ZwAllocateVirtualMemory")) allocate = (ALLOCATE_VM)entry->Address;
        if (!strcmp(entry->Name, "ZwFreeVirtualMemory")) release = (FREE_VM)entry->Address;
    }
    CHECK(allocate && release);
    if (!allocate || !release) return;
    testVirtualMemoryRefusals(allocate, release);
    testVirtualMemoryRanges(allocate, release);
    testVirtualMemoryRelease(allocate, release);
    testVirtualMemoryDecommit(allocate, release);
    testVirtualMemoryReuse(allocate, release);
}

static ULONG releasedImage;
static PWORK_QUEUE_ITEM pendingImageRelease;

VOID NTAPI WvExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE type)
{
    CHECK(!pendingImageRelease && !disableDepth && type == DelayedWorkQueue);
    pendingImageRelease = item;
}

VOID WkLoaderReleaseImagePages(ULONG handle)
{
    CHECK(WkIrql == PASSIVE_LEVEL && !disableDepth);
    releasedImage = handle;
}

static void testImageSections(void)
{
    LOCK_DATA lockData = (LOCK_DATA)WkImageSectionExports[0].Address;
    SECTION_LOCK relock = (SECTION_LOCK)WkImageSectionExports[1].Address;
    SECTION_LOCK unlock = (SECTION_LOCK)WkImageSectionExports[2].Address;
    IMAGE_SECTION_HEADER header[2];
    UCHAR backing[256];
    ULONG debug;
    PVOID h1, h2;
    memset(header, 0, sizeof(header));
    header[0].VirtualAddress = 32;
    header[0].Misc.VirtualSize = 64;
    header[1].VirtualAddress = 96;
    header[1].SizeOfRawData = 32;
    CHECK(!WkImageSectionsAdd(backing, sizeof(backing), 3, header, 0));
    CHECK(!WkImageSectionsAdd(backing, 96, 3, header, 2));
    failPool = 1;
    CHECK(!WkImageSectionsAdd(backing, sizeof(backing), 3, header, 2));
    CHECK(!liveBlocks);
    CHECK(WkImageSectionsAdd(backing, sizeof(backing), 3, header, 2));
    CHECK(!lockData(backing + 31) && !lockData(backing + 128));
    WkIrql = DISPATCH_LEVEL;
    CHECK(!lockData(backing + 32));
    WkIrql = PASSIVE_LEVEL;
    h1 = lockData(backing + 32);
    h2 = lockData(backing + 96);
    CHECK(h1 && h2 && h1 != h2 && lockData(backing + 95) == h1);
    unlock(h1);
    unlock(h1);
    relock(h1);
    CHECK(!WkImageSectionsRetire(4) && !releasedImage);
    CHECK(WkImageSectionsRetire(3) && !releasedImage);
    CHECK(!lockData(backing + 32));
    debug = debugCount;
    relock(h1);
    unlock(backing);
    CHECK(debugCount == debug + 2);
    unlock(h2);
    CHECK(!releasedImage);
    WkIrql = DISPATCH_LEVEL;
    unlock(h1);
    CHECK(!releasedImage && pendingImageRelease);
    WkIrql = PASSIVE_LEVEL;
    if (pendingImageRelease) {
        PWORK_QUEUE_ITEM work = pendingImageRelease;
        pendingImageRelease = NULL;
        ((VOID (NTAPI *)(PVOID))work->WorkerRoutine)(work->Parameter);
    }
    CHECK(releasedImage == 3 && !liveBlocks && !WkImageSectionsRetire(3));
    debug = debugCount;
    unlock(h1);
    CHECK(debugCount == debug + 1);
}

static void giveFrames(const ULONG *frames, ULONG count)
{
    memcpy(freeFrames, frames, count * sizeof(*frames));
    freeFrameCount = count;
}

int main(void)
{
    /* The shared memory model starts at VMM 3.10; these cases begin on 4.00. */
    vmmVersion = 0x400;
    CREATE_SECTION createSection = (CREATE_SECTION)WkSectionExports[0].Address;
    MAP_VIEW mapSystem = (MAP_VIEW)WkSectionExports[1].Address;
    UNMAP_VIEW unmapSystem = (UNMAP_VIEW)WkSectionExports[2].Address;
    MAP_VIEW mapSession = (MAP_VIEW)WkSectionExports[3].Address;
    UNMAP_VIEW unmapSession = (UNMAP_VIEW)WkSectionExports[4].Address;
    static const ULONG frames[] = { 0x500, 0x502 };
    HANDLE handle = (HANDLE)4;
    LARGE_INTEGER maximum;
    PVOID system = NULL, session = NULL, ignored = NULL;
    SIZE_T bytes;
    ULONG frame, i;
    OBJECT_ATTRIBUTES attributes = {0};

    CHECK(!strcmp(WkSectionExports[0].Name, "ZwCreateSection"));
    CHECK(!strcmp(WkSectionExports[1].Name, "MmMapViewInSystemSpace"));
    CHECK(!strcmp(WkSectionExports[2].Name, "MmUnmapViewInSystemSpace"));
    CHECK(!strcmp(WkSectionExports[3].Name, "MmMapViewInSessionSpace"));
    CHECK(!strcmp(WkSectionExports[4].Name, "MmUnmapViewInSessionSpace"));

    maximum.QuadPart = 4097;
    CHECK(createSection(NULL, 0, NULL, &maximum, 4, SECTION_COMMIT, NULL) == STATUS_INVALID_PARAMETER);
    for (i = 0; i < 5; ++i) {
        attributes.RootDirectory = i == 4 ? (HANDLE)4 : NULL;
        vmmVersion = i == 0 ? 0x30a : 0x400;
        WkIrql = i == 1 ? APC_LEVEL : PASSIVE_LEVEL;
        CHECK(createSection(&handle, 0, &attributes, &maximum, i == 2 ? 2 : 4,
                            SECTION_COMMIT, i == 3 ? (HANDLE)4 : NULL) == STATUS_NOT_SUPPORTED);
        CHECK(!handle && !references);
    }
    CHECK(createSection(&handle, 0, NULL, NULL, 4, SECTION_COMMIT, NULL) == STATUS_INVALID_PARAMETER);
    maximum.QuadPart = 0;
    CHECK(createSection(&handle, 0, NULL, &maximum, 4, SECTION_COMMIT, NULL) == STATUS_INVALID_PARAMETER);
    maximum.QuadPart = TEST_SECTION_LIMIT + 1;
    CHECK(createSection(&handle, 0, NULL, &maximum, 4, SECTION_COMMIT, NULL) == STATUS_INVALID_PARAMETER);
    maximum.QuadPart = 4097;

    failPool = 1;
    CHECK(createSection(&handle, 0, NULL, &maximum, 4, SECTION_COMMIT, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    giveFrames(frames, 1);
    CHECK(createSection(&handle, 0, NULL, &maximum, 4, SECTION_COMMIT, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!livePages && !liveBlocks && !references);
    giveFrames(frames, 2);
    failHandle = TRUE;
    CHECK(createSection(&handle, 0, NULL, &maximum, 4, SECTION_COMMIT, NULL) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!livePages && !liveBlocks && !references);
    giveFrames(frames, 2);
    failHandle = FALSE;
    CHECK(createSection(&handle, 0, NULL, &maximum, 4, SECTION_COMMIT, NULL) == STATUS_SUCCESS);
    CHECK(handle && livePages == 2 && references == 1);
    bytes = 8193;
    CHECK(mapSystem(&maximum, &ignored, &bytes) == STATUS_NOT_SUPPORTED);
    CHECK(mapSystem(object, &ignored, &bytes) == STATUS_INVALID_VIEW_SIZE);
    CHECK(mapSystem(object, NULL, &bytes) == STATUS_INVALID_PARAMETER);
    CHECK(mapSystem(object, &ignored, NULL) == STATUS_INVALID_PARAMETER);
    WkIrql = DISPATCH_LEVEL;
    CHECK(mapSystem(object, &ignored, &bytes) == STATUS_INVALID_PARAMETER);
    CHECK(unmapSystem((PVOID)4) == STATUS_INVALID_PARAMETER);
    WkIrql = PASSIVE_LEVEL;
    CHECK(!ignored && bytes == 8193 && references == 1);
    bytes = 1;
    failPool = 1;
    CHECK(mapSystem(object, &ignored, &bytes) == STATUS_INSUFFICIENT_RESOURCES);
    failMap = TRUE;
    CHECK(mapSession(object, &ignored, &bytes) == STATUS_INSUFFICIENT_RESOURCES);
    CHECK(!ignored && bytes == 1 && references == 1 && liveMapped == 0 && liveBlocks == 1);
    failMap = FALSE;

    CHECK(mapSystem(object, &system, &bytes) == STATUS_SUCCESS && bytes == 4096);
    bytes = 0;
    CHECK(mapSession(object, &session, &bytes) == STATUS_SUCCESS && bytes == 8192);
    CHECK(session != system && references == 3 && liveMapped == 2);
    CHECK(WkPlatPageFrame(system, &frame) && frame == frames[0]);
    CHECK(WkPlatPageFrame(session, &frame) && frame == frames[0]);
    CHECK(WkPlatPageFrame((PUCHAR)session + 4096, &frame) && frame == frames[1]);
    CHECK(unmapSystem(session) == STATUS_NOT_MAPPED_VIEW);
    CHECK(unmapSession(NULL) == STATUS_INVALID_PARAMETER);
    WkObjectDereference(object);
    CHECK(unmapSystem((PUCHAR)system + 5) == STATUS_SUCCESS && livePages == 2);
    CHECK(unmapSystem(system) == STATUS_NOT_MAPPED_VIEW);
    CHECK(unmapSession(session) == STATUS_SUCCESS);
    CHECK(!livePages && !liveMapped && !liveBlocks && !references);

    testImageSections();
    testVirtualMemory();
    printf("vmm_section_test: %s\n", failures ? "FAIL" : "PASS");
    return failures != 0;
}
