/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "vxd_plat31.h"

#define SECTION_PAGE 4096UL
#define SECTION_LIMIT 0x4000000UL
#define SECTION_COMMIT 0x08000000UL
#define SECTION_READWRITE 4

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
    { NULL, NULL }
};
