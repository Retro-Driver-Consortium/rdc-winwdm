/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_plat31.h"

#define SECTION_PAGE 4096UL
#define SECTION_LIMIT 0x4000000UL
#define SECTION_COMMIT 0x08000000UL
#define SECTION_READWRITE 4

/* ntstatus.h names missing from some DDK and host test headers. */
#ifndef STATUS_INVALID_HANDLE
#define STATUS_INVALID_HANDLE ((NTSTATUS)0xc0000008L)
#endif
#ifndef STATUS_NO_MEMORY
#define STATUS_NO_MEMORY ((NTSTATUS)0xc0000017L)
#endif
#ifndef STATUS_CONFLICTING_ADDRESSES
#define STATUS_CONFLICTING_ADDRESSES ((NTSTATUS)0xc0000018L)
#endif
#ifndef STATUS_UNABLE_TO_FREE_VM
#define STATUS_UNABLE_TO_FREE_VM ((NTSTATUS)0xc000001aL)
#endif
#ifndef STATUS_INVALID_PAGE_PROTECTION
#define STATUS_INVALID_PAGE_PROTECTION ((NTSTATUS)0xc0000045L)
#endif
#ifndef STATUS_FREE_VM_NOT_AT_BASE
#define STATUS_FREE_VM_NOT_AT_BASE ((NTSTATUS)0xc000009fL)
#endif

#ifndef STATUS_MEMORY_NOT_ALLOCATED
#define STATUS_MEMORY_NOT_ALLOCATED ((NTSTATUS)0xc00000a0L)
#endif
#ifndef STATUS_INVALID_PARAMETER_3
#define STATUS_INVALID_PARAMETER_3 ((NTSTATUS)0xc00000f1L)
#endif
#ifndef STATUS_INVALID_PARAMETER_4
#define STATUS_INVALID_PARAMETER_4 ((NTSTATUS)0xc00000f2L)
#endif
#ifndef STATUS_INVALID_PARAMETER_5
#define STATUS_INVALID_PARAMETER_5 ((NTSTATUS)0xc00000f3L)
#endif

#ifndef NtCurrentProcess
#define NtCurrentProcess() ((HANDLE)(ULONG_PTR)-1)
#endif

#define VM_COMMIT 0x1000UL
#define VM_RESERVE 0x2000UL
#define VM_DECOMMIT 0x4000UL
#define VM_RELEASE 0x8000UL
#define VM_RESET 0x80000UL
#define VM_TOP_DOWN 0x100000UL
#define VM_WRITE_WATCH 0x200000UL
#define VM_PHYSICAL 0x400000UL
#define VM_LARGE_PAGES 0x20000000UL
#define VM_UNSUPPORTED_ALLOC (VM_RESET | VM_WRITE_WATCH | VM_PHYSICAL | VM_LARGE_PAGES)
#define VM_NOACCESS 1
#define VM_READONLY 2
#define VM_READWRITE 4
#define VM_EXECUTE_READ 0x20
#define VM_EXECUTE_READWRITE 0x40

typedef struct WK_VM_REGION {
    struct WK_VM_REGION *Next;
    PVOID Base;
    ULONG Pages;
    ULONG Handle;
    ULONG Generation;
} WK_VM_REGION;

static WK_VM_REGION *regions;
static ULONG regionGeneration;

/* Called with interrupts masked so that the returned link stays valid. */
static WK_VM_REGION **findRegion(PVOID base)
{
    WK_VM_REGION **link;

    for (link = &regions; *link; link = &(*link)->Next)
        if ((ULONG_PTR)base - (ULONG_PTR)(*link)->Base < (*link)->Pages * SECTION_PAGE)
            return link;
    return NULL;
}

/* Bound the unrounded request first, so neither rounding nor a wrapped
 * end address can take the request past the region. */
static BOOLEAN roundRegionRange(WK_VM_REGION *region, PVOID *base, PSIZE_T bytes)
{
    ULONG_PTR offset = (ULONG_PTR)*base - (ULONG_PTR)region->Base;
    ULONG_PTR leading = offset & (SECTION_PAGE - 1);

    if (*bytes > region->Pages * SECTION_PAGE - offset) return FALSE;
    *base = (PUCHAR)region->Base + offset - leading;
    *bytes = (*bytes + leading + SECTION_PAGE - 1) & ~((SIZE_T)SECTION_PAGE - 1);
    return TRUE;
}

/* WDK ZwAllocateVirtualMemory, BaseAddress, RegionSize, AllocationType
 * and Protect. The VMM system arena has one address space, and its
 * pages are always writable and executable. A reservation here commits
 * the entire region up front, so an explicit commit just returns the
 * page range. Pages are zeroed when the region is first allocated. */
static NTSTATUS NTAPI allocateVirtualMemory(HANDLE process, PVOID *base, ULONG_PTR zeroBits,
    PSIZE_T bytes, ULONG allocationType, ULONG protect)
{
    WK_VM_REGION **link, *region;
    PVOID linear;
    ULONG pages, handle, token;
    BOOLEAN fits;

    if (WkIrql != PASSIVE_LEVEL) return STATUS_INVALID_PARAMETER;
    if (!base || !bytes) return STATUS_INVALID_PARAMETER;
    if (zeroBits > 21) return STATUS_INVALID_PARAMETER_3;
    if (zeroBits) return STATUS_NOT_SUPPORTED;
    if (allocationType & ~(VM_COMMIT | VM_RESERVE | VM_TOP_DOWN | VM_UNSUPPORTED_ALLOC))
        return STATUS_INVALID_PARAMETER_5;
    if (allocationType & VM_UNSUPPORTED_ALLOC) return STATUS_NOT_SUPPORTED;
    if (!(allocationType & (VM_COMMIT | VM_RESERVE))) return STATUS_INVALID_PARAMETER_5;
    if (protect != VM_READONLY && protect != VM_READWRITE &&
        protect != VM_EXECUTE_READ && protect != VM_EXECUTE_READWRITE &&
        !(protect == VM_NOACCESS && !(allocationType & VM_COMMIT)))
        return STATUS_INVALID_PAGE_PROTECTION;
    if (!*bytes) return STATUS_INVALID_PARAMETER_4;
    if (process != NtCurrentProcess()) return STATUS_INVALID_HANDLE;
    if (*bytes > SECTION_LIMIT) return STATUS_NO_MEMORY;

    if (*base) {
        if (allocationType & VM_RESERVE) return STATUS_CONFLICTING_ADDRESSES;
        token = WkPlatDisable();
        link = findRegion(*base);
        fits = link && roundRegionRange(*link, base, bytes);
        WkPlatRestore(token);
        return fits ? STATUS_SUCCESS : STATUS_CONFLICTING_ADDRESSES;
    }

    /* Subtract first to avoid overflow in the round-up; the limit bounds
     * the resulting page count and its conversion back to bytes. */
    pages = (ULONG)((*bytes - 1) / SECTION_PAGE + 1);
    linear = WkPlatAllocateRegion(pages, &handle);
    if (!linear) return STATUS_NO_MEMORY;
    region = WkPoolAllocate(sizeof(*region));
    if (!region) {
        WkPlatFreePages(handle);
        return STATUS_NO_MEMORY;
    }
    region->Base = linear;
    region->Pages = pages;
    region->Handle = handle;
    token = WkPlatDisable();
    region->Generation = ++regionGeneration;
    region->Next = regions;
    regions = region;
    WkPlatRestore(token);
    *base = linear;
    *bytes = pages * SECTION_PAGE;
    return STATUS_SUCCESS;
}

/* WDK ZwFreeVirtualMemory, BaseAddress, RegionSize and FreeType.
 * Decommit clears the range so a later commit sees zeroed pages. VMM's
 * fixed system pages cannot fault on access to a decommitted range. */
static NTSTATUS NTAPI freeVirtualMemory(HANDLE process, PVOID *base, PSIZE_T bytes, ULONG freeType)
{
    WK_VM_REGION **link, *region;
    ULONG_PTR pageAddress = 0;
    SIZE_T remaining = 0;
    ULONG_PTR regionAddress = 0;
    ULONG generation = 0;
    ULONG token;
    NTSTATUS status = STATUS_SUCCESS;

    if (WkIrql != PASSIVE_LEVEL) return STATUS_INVALID_PARAMETER;
    if (!base || !bytes) return STATUS_INVALID_PARAMETER;
    if (freeType != VM_RELEASE && freeType != VM_DECOMMIT) return STATUS_INVALID_PARAMETER_4;
    if (process != NtCurrentProcess()) return STATUS_INVALID_HANDLE;

    token = WkPlatDisable();
    link = findRegion(*base);
    region = link ? *link : NULL;
    if (!region)
        status = STATUS_MEMORY_NOT_ALLOCATED;
    else if (!*bytes && *base != region->Base)
        status = STATUS_FREE_VM_NOT_AT_BASE;
    else if (*bytes && freeType == VM_RELEASE) {
        SIZE_T whole = region->Pages * SECTION_PAGE;

        /* A size in the last page rounds to the whole region. Reject
         * other ranges before changing the caller's arguments. */
        if (*base != region->Base || *bytes > whole || *bytes <= whole - SECTION_PAGE)
            status = STATUS_UNABLE_TO_FREE_VM;
    } else if (*bytes && !roundRegionRange(region, base, bytes))
        status = STATUS_UNABLE_TO_FREE_VM;
    if (status == STATUS_SUCCESS) {
        if (!*bytes || freeType == VM_RELEASE) *bytes = region->Pages * SECTION_PAGE;
        if (freeType == VM_RELEASE) {
            *base = region->Base;
            *link = region->Next;
        } else {
            pageAddress = (ULONG_PTR)*base;
            remaining = *bytes;
            regionAddress = (ULONG_PTR)region;
            generation = region->Generation;
        }
    }
    WkPlatRestore(token);

    if (status == STATUS_SUCCESS && freeType == VM_RELEASE) {
        WkPlatFreePages(region->Handle);
        WkPoolFree(region);
    }

    /* Let interrupts run between pages even for a large range. Recheck
     * ownership under the mask in case a release ran in the gap. */
    for (; remaining; pageAddress += SECTION_PAGE, remaining -= SECTION_PAGE) {
        PULONG word;
        SIZE_T count = SECTION_PAGE / sizeof(*word);

        token = WkPlatDisable();
        link = findRegion((PVOID)pageAddress);
        if (!link || (ULONG_PTR)*link != regionAddress || (*link)->Generation != generation) {
            WkPlatRestore(token);
            break;
        }
        word = (PULONG)pageAddress;
        while (count--)
            *word++ = 0;
        WkPlatRestore(token);
    }
    return status;
}

typedef struct WK_SECTION {
    struct WK_SECTION *Next;
    ULONG Count;
    ULONG Pages[1];               /* frames followed by allocation handles */
} WK_SECTION;

typedef struct WK_SECTION_VIEW {
    struct WK_SECTION_VIEW *Next;
    WK_SECTION *Section;
    PVOID Base;
    ULONG Count;
    BOOLEAN Session;
} WK_SECTION_VIEW;

static WK_SECTION *sections;
static WK_SECTION_VIEW *views;

static VOID removeSection(PVOID body)
{
    WK_SECTION *section = body, **link;
    ULONG i, token = WkPlatDisable();
    for (link = &sections; *link && *link != section; link = &(*link)->Next)
        ;
    if (*link) *link = section->Next;
    WkPlatRestore(token);
    for (i = 0; i < section->Count; ++i)
        if (section->Pages[section->Count + i])
            WkPlatFreePages(section->Pages[section->Count + i]);
}

/* The XP DDK ntddk.h section-view calls consume referenced section
 * objects. Create anonymous committed sections in the hosted object
 * namespace. Fixed zeroed pages let VMM 4 map the same frames in each
 * system view without giving an unowned pager a fault callback. */
static NTSTATUS NTAPI createSection(PHANDLE handle, ACCESS_MASK access,
    POBJECT_ATTRIBUTES attributes, PLARGE_INTEGER maximum, ULONG protection,
    ULONG flags, HANDLE file)
{
    WK_SECTION *section;
    ULONG count, i, token;
    (void)access;
    if (!handle) return STATUS_INVALID_PARAMETER;
    *handle = NULL;
    if (WkPlat31VmmVersion() < 0x0400 || WkIrql != PASSIVE_LEVEL ||
        file || protection != SECTION_READWRITE || flags != SECTION_COMMIT ||
        (attributes && (attributes->ObjectName || attributes->RootDirectory ||
                        attributes->SecurityDescriptor || attributes->SecurityQualityOfService)))
        return STATUS_NOT_SUPPORTED;
    if (!maximum || maximum->QuadPart <= 0 || maximum->QuadPart > (LONGLONG)SECTION_LIMIT)
        return STATUS_INVALID_PARAMETER;
    count = (maximum->LowPart + SECTION_PAGE - 1) / SECTION_PAGE;
    section = WkObjectCreate(sizeof(*section) + (2 * count - 1) * sizeof(ULONG),
                             WK_OBJECT_SECTION, removeSection);
    if (!section) return STATUS_INSUFFICIENT_RESOURCES;
    section->Count = count;
    for (i = 0; i < count; ++i)
        if (!WkPlatAllocatePage(0, 0xfffffUL, &section->Pages[count + i], &section->Pages[i])) {
            WkObjectDereference(section);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
    token = WkPlatDisable();
    section->Next = sections;
    sections = section;
    WkPlatRestore(token);
    *handle = WkHandleCreate(WK_HANDLE_OBJECT, (ULONG_PTR)section);
    if (*handle) return STATUS_SUCCESS;
    WkObjectDereference(section);
    return STATUS_INSUFFICIENT_RESOURCES;
}

static NTSTATUS mapView(PVOID object, PVOID *base, SIZE_T *bytes, BOOLEAN session)
{
    WK_SECTION *section;
    WK_SECTION_VIEW *view;
    ULONG count, token;
    if (!base || !bytes || WkIrql > APC_LEVEL) return STATUS_INVALID_PARAMETER;
    token = WkPlatDisable();
    for (section = sections; section && section != object; section = section->Next)
        ;
    if (section) WkObjectReference(section);
    WkPlatRestore(token);
    if (!section) return STATUS_NOT_SUPPORTED;
    if (*bytes > section->Count * SECTION_PAGE) {
        WkObjectDereference(section);
        return STATUS_INVALID_VIEW_SIZE;
    }
    count = *bytes ? (ULONG)((*bytes + SECTION_PAGE - 1) / SECTION_PAGE) : section->Count;
    view = WkPoolAllocate(sizeof(*view));
    if (view) {
        view->Base = WkPlatMapFrames(section->Pages, count);
        if (view->Base) {
            view->Section = section;
            view->Count = count;
            view->Session = session;
            *base = view->Base;
            *bytes = count * SECTION_PAGE;
            token = WkPlatDisable();
            view->Next = views;
            views = view;
            WkPlatRestore(token);
            return STATUS_SUCCESS;
        }
        WkPoolFree(view);
    }
    WkObjectDereference(section);
    return STATUS_INSUFFICIENT_RESOURCES;
}

static NTSTATUS unmapView(PVOID base, BOOLEAN session)
{
    WK_SECTION_VIEW **link, *view;
    ULONG token;
    if (!base || WkIrql > APC_LEVEL) return STATUS_INVALID_PARAMETER;
    token = WkPlatDisable();
    for (link = &views; *link; link = &(*link)->Next) {
        ULONG_PTR offset = (ULONG_PTR)base - (ULONG_PTR)(*link)->Base;
        if ((*link)->Session == session && offset < (*link)->Count * SECTION_PAGE)
            break;
    }
    view = *link;
    if (view) *link = view->Next;
    WkPlatRestore(token);
    if (!view) return STATUS_NOT_MAPPED_VIEW;
    WkPlatUnmapFrames(view->Base, view->Count);
    WkObjectDereference(view->Section);
    WkPoolFree(view);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI mapSystem(PVOID section, PVOID *base, SIZE_T *bytes)
{
    return mapView(section, base, bytes, FALSE);
}

static NTSTATUS NTAPI mapSession(PVOID section, PVOID *base, SIZE_T *bytes)
{
    return mapView(section, base, bytes, TRUE);
}

static NTSTATUS NTAPI unmapSystem(PVOID base) { return unmapView(base, FALSE); }
static NTSTATUS NTAPI unmapSession(PVOID base) { return unmapView(base, TRUE); }

const WK_EXPORT WkSectionExports[] = {
    { "ZwCreateSection", (PVOID)createSection },
    { "MmMapViewInSystemSpace", (PVOID)mapSystem },
    { "MmUnmapViewInSystemSpace", (PVOID)unmapSystem },
    { "MmMapViewInSessionSpace", (PVOID)mapSession },
    { "MmUnmapViewInSessionSpace", (PVOID)unmapSession },
    { "ZwAllocateVirtualMemory", (PVOID)allocateVirtualMemory },
    { "ZwFreeVirtualMemory", (PVOID)freeVirtualMemory },
    { NULL, NULL }
};
