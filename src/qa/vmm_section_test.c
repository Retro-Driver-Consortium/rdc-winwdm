/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define WkObjectCreate unusedObjectCreate
#define WkObjectDereference unusedObjectDereference
#include "model.h"
#undef WkObjectCreate
#undef WkObjectDereference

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
    printf("vmm_section_test: %s\n", failures ? "FAIL" : "PASS");
    return failures != 0;
}
