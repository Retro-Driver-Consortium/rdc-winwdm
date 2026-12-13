/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_imagesection.h"

typedef struct WK_IMAGE_SECTION {
    ULONG Offset, Bytes, Locks;
} WK_IMAGE_SECTION;

typedef struct WK_SECTION_IMAGE {
    struct WK_SECTION_IMAGE *Next;
    PUCHAR Base;
    ULONG Pages, Count, Locks;
    BOOLEAN Retiring;
    WORK_QUEUE_ITEM Release;
    WK_IMAGE_SECTION Sections[1];
} WK_SECTION_IMAGE;

static WK_SECTION_IMAGE *images;

BOOLEAN WkImageSectionsAdd(PUCHAR base, ULONG bytes, ULONG pages,
    const IMAGE_SECTION_HEADER *sections, ULONG count)
{
    WK_SECTION_IMAGE *image;
    ULONG i, token;
    if (!count || count > 65535) return FALSE;
    image = WkPoolAllocate(sizeof(*image) + (count - 1) * sizeof(*image->Sections));
    if (!image) return FALSE;
    image->Base = base;
    image->Pages = pages;
    image->Count = count;
    for (i = 0; i < count; ++i) {
        ULONG offset = sections[i].VirtualAddress;
        ULONG length = sections[i].Misc.VirtualSize ?
            sections[i].Misc.VirtualSize : sections[i].SizeOfRawData;
        if (offset > bytes || length > bytes - offset) {
            WkPoolFree(image);
            return FALSE;
        }
        image->Sections[i].Offset = offset;
        image->Sections[i].Bytes = length;
    }
    token = WkPlatDisable();
    image->Next = images;
    images = image;
    WkPlatRestore(token);
    return TRUE;
}

static VOID NTAPI releaseImage(PVOID context)
{
    WK_SECTION_IMAGE *image = context;
    WkLoaderReleaseImagePages(image->Pages);
    WkPoolFree(image);
}

BOOLEAN WkImageSectionsRetire(ULONG pages)
{
    WK_SECTION_IMAGE **link, *image, *release = NULL;
    BOOLEAN found;
    ULONG token = WkPlatDisable();
    for (link = &images; *link && (*link)->Pages != pages; link = &(*link)->Next)
        ;
    image = *link;
    found = image != NULL;
    if (image) {
        image->Retiring = TRUE;
        if (!image->Locks) {
            *link = image->Next;
            release = image;
        }
    }
    WkPlatRestore(token);
    if (release) releaseImage(release);
    return found;
}

static BOOLEAN retain(WK_SECTION_IMAGE *image, WK_IMAGE_SECTION *section)
{
    if (image->Locks == 0xffffffffUL) return FALSE;
    ++image->Locks;
    ++section->Locks;
    return TRUE;
}

/* XP DDK wdm.h: MmLockPagableDataSection returns a section handle,
 * valid for relock after its lock count returns to zero. The VMM
 * loader has already pinned all of this image's pages. Each lock keeps
 * that existing pin alive through image retirement. */
static PVOID NTAPI lockData(PVOID address)
{
    WK_SECTION_IMAGE *image;
    WK_IMAGE_SECTION *section = NULL;
    ULONG i, token;
    if (WkIrql > APC_LEVEL) return NULL;
    token = WkPlatDisable();
    for (image = images; image && !section; image = image->Next) {
        ULONG_PTR offset = (ULONG_PTR)address - (ULONG_PTR)image->Base;
        if (image->Retiring) continue;
        for (i = 0; i < image->Count; ++i) {
            WK_IMAGE_SECTION *candidate = &image->Sections[i];
            if (offset >= candidate->Offset && offset - candidate->Offset < candidate->Bytes) {
                if (retain(image, candidate)) section = candidate;
                break;
            }
        }
    }
    WkPlatRestore(token);
    return section;
}

static VOID changeLock(PVOID handle, BOOLEAN lock)
{
    WK_SECTION_IMAGE **link, *release = NULL;
    BOOLEAN found = FALSE;
    ULONG token;
    if (WkIrql > DISPATCH_LEVEL) return;
    token = WkPlatDisable();
    for (link = &images; *link && !found; link = &(*link)->Next) {
        WK_SECTION_IMAGE *image = *link;
        ULONG i;
        for (i = 0; i < image->Count; ++i) {
            WK_IMAGE_SECTION *section = &image->Sections[i];
            if (handle != section || !section->Bytes) continue;
            if (lock) {
                found = !image->Retiring && retain(image, section);
            } else if (section->Locks) {
                --section->Locks;
                --image->Locks;
                found = TRUE;
                if (image->Retiring && !image->Locks)
                    release = image;
            }
            break;
        }
        if (release) {
            *link = image->Next;
            break;
        }
    }
    WkPlatRestore(token);
    if (release) {
        /* The unlocker can be a DPC in the retiring image itself. */
        release->Release.WorkerRoutine = releaseImage;
        release->Release.Parameter = release;
        release->Release.List.Flink = NULL;
        WvExQueueWorkItem(&release->Release, DelayedWorkQueue);
    }
    if (!found) WkPlatDebug("WINWDM: pageable image section handle refused\r\n");
}

static VOID NTAPI relock(PVOID handle) { changeLock(handle, TRUE); }
static VOID NTAPI unlock(PVOID handle) { changeLock(handle, FALSE); }

const WK_EXPORT WkImageSectionExports[] = {
    { "MmLockPagableDataSection", (PVOID)lockData },
    { "MmLockPagableSectionByHandle", (PVOID)relock },
    { "MmUnlockPagableImageSection", (PVOID)unlock },
    { NULL, NULL }
};
