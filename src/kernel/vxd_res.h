/* Resource reports (design record 0064, sections 2 and 3).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_VXD_RES_H
#define WINWDM_VXD_RES_H

#include "vxd_host.h"
#include <stddef.h>

enum { WK_RES_USAGE, WK_RES_DETECTION };

typedef struct {
    UCHAR Type, Share;
    ULONGLONG Start;
    ULONG Length;
} WK_RES_RANGE;

typedef struct WK_RES_CLAIM {
    struct WK_RES_CLAIM *Next;
    PDRIVER_OBJECT Driver;
    PDEVICE_OBJECT Device;
    UCHAR Kind;
    WK_RES_RANGE Range;
} WK_RES_CLAIM;

typedef NTSTATUS (*WK_RES_VISIT)(PVOID context, const WK_RES_RANGE *range);
typedef BOOLEAN (*WK_RES_SYSTEM)(PDRIVER_OBJECT driver, const WK_RES_CLAIM *pending);

static VOID wkResRead(PVOID dest, const UCHAR *source, ULONG bytes)
{
    PUCHAR out = dest;
    while (bytes--) *out++ = *source++;
}

/* Windows 2000 DDK ntddk.h: DeviceSpecificData is last in a full
 * descriptor and carries DataSize bytes after its fixed descriptor.
 * Read by bytes since that payload can leave the next header unaligned. */
static NTSTATUS wkResWalk(const VOID *list, ULONG bytes, WK_RES_VISIT visit,
    PVOID context, BOOLEAN *present)
{
    const UCHAR *p = list;
    ULONG full, count;
    const ULONG listHeader = offsetof(CM_RESOURCE_LIST, List);
    const ULONG fullHeader = offsetof(CM_FULL_RESOURCE_DESCRIPTOR, PartialResourceList.PartialDescriptors);
    const ULONG countOffset = offsetof(CM_FULL_RESOURCE_DESCRIPTOR, PartialResourceList.Count);

    if (present) *present = FALSE;
    if (!list || !bytes) return STATUS_SUCCESS;
    if (bytes < sizeof(full)) return STATUS_INVALID_PARAMETER;
    wkResRead(&full, p, sizeof(full));
    if (!full) return STATUS_SUCCESS;
    if (bytes < listHeader) return STATUS_INVALID_PARAMETER;
    if (present) *present = TRUE;
    p += listHeader;
    bytes -= listHeader;
    if (full > bytes / fullHeader) return STATUS_INVALID_PARAMETER;

    while (full--) {
        if (bytes < fullHeader) return STATUS_INVALID_PARAMETER;
        wkResRead(&count, p + countOffset, sizeof(count));
        p += fullHeader;
        bytes -= fullHeader;
        if (count > bytes / sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR)) return STATUS_INVALID_PARAMETER;
        while (count--) {
            CM_PARTIAL_RESOURCE_DESCRIPTOR d;
            WK_RES_RANGE range;
            NTSTATUS status;
            wkResRead(&d, p, sizeof(d));
            p += sizeof(d);
            bytes -= sizeof(d);
            range.Type = d.Type;
            range.Share = d.ShareDisposition;
            range.Length = 1;
            switch (d.Type) {
            case CmResourceTypePort:
                range.Start = (ULONGLONG)d.u.Port.Start.QuadPart;
                range.Length = d.u.Port.Length;
                break;
            case CmResourceTypeMemory:
                range.Start = (ULONGLONG)d.u.Memory.Start.QuadPart;
                range.Length = d.u.Memory.Length;
                break;
            case CmResourceTypeInterrupt:
                range.Start = d.u.Interrupt.Vector;
                break;
            case CmResourceTypeDma:
                range.Start = d.u.Dma.Channel;
                break;
            case CmResourceTypeDeviceSpecific:
                if (count || d.u.DeviceSpecificData.DataSize > bytes) return STATUS_INVALID_PARAMETER;
                p += d.u.DeviceSpecificData.DataSize;
                bytes -= d.u.DeviceSpecificData.DataSize;
                continue;
            default:
                continue;
            }
            if (visit && range.Length) {
                status = visit(context, &range);
                if (!NT_SUCCESS(status)) return status;
            }
        }
    }
    return STATUS_SUCCESS;
}

static BOOLEAN wkResConflict(const WK_RES_RANGE *a, const WK_RES_RANGE *b)
{
    if (a->Type != b->Type) return FALSE;
    if (a->Type == CmResourceTypeDma) return a->Start == b->Start;
    if (a->Share == CmResourceShareShared && b->Share == CmResourceShareShared) return FALSE;
    if (a->Type == CmResourceTypeInterrupt) return a->Start == b->Start;
    /* Subtraction from the larger start avoids overflowing end addresses. */
    if (!a->Length || !b->Length) return FALSE;
    if (a->Start <= b->Start) return b->Start - a->Start < a->Length;
    return a->Start - b->Start < b->Length;
}

static BOOLEAN wkResMatches(const WK_RES_CLAIM *pending, const WK_RES_RANGE *range)
{
    for (; pending; pending = pending->Next)
        if (wkResConflict(&pending->Range, range)) return TRUE;
    return FALSE;
}

typedef struct {
    WK_RES_CLAIM *Head;
    PDRIVER_OBJECT Driver;
    PDEVICE_OBJECT Device;
    UCHAR Kind;
} WK_RES_PENDING;

static NTSTATUS wkResAppend(PVOID context, const WK_RES_RANGE *range)
{
    WK_RES_PENDING *pending = context;
    WK_RES_CLAIM *claim = WkPoolAllocate(sizeof(*claim));
    if (!claim) return STATUS_INSUFFICIENT_RESOURCES;
    claim->Driver = pending->Driver;
    claim->Device = pending->Device;
    claim->Kind = pending->Kind;
    claim->Range = *range;
    claim->Next = pending->Head;
    pending->Head = claim;
    return STATUS_SUCCESS;
}

enum { WK_RES_REMOVE_DRIVER = 1, WK_RES_REMOVE_DEVICE = 2, WK_RES_REMOVE_ALL = 4 };

static VOID wkResRemove(WK_RES_CLAIM **table, PDRIVER_OBJECT driver,
    PDEVICE_OBJECT device, UCHAR kind, unsigned remove)
{
    while (*table) {
        WK_RES_CLAIM *claim = *table;
        if (claim->Driver == driver && ((remove & WK_RES_REMOVE_ALL) ||
                (claim->Kind == kind &&
                 (((remove & WK_RES_REMOVE_DRIVER) && !claim->Device) ||
                  ((remove & WK_RES_REMOVE_DEVICE) && claim->Device == device))))) {
            *table = claim->Next;
            WkPoolFree(claim);
        } else table = &claim->Next;
    }
}

/* The caller holds the report lock across validation, comparison and commit. */
static NTSTATUS wkResReport(WK_RES_CLAIM **table, PDRIVER_OBJECT driver,
    const VOID *driverList, ULONG driverSize, PDEVICE_OBJECT device,
    const VOID *deviceList, ULONG deviceSize, UCHAR kind, BOOLEAN overrideConflict,
    PBOOLEAN conflict, WK_RES_SYSTEM system)
{
    WK_RES_PENDING pending;
    WK_RES_CLAIM *claim;
    BOOLEAN driverPresent, devicePresent, hit = FALSE;
    unsigned remove;
    NTSTATUS status;

    if (conflict) *conflict = FALSE;
    if (!driver) return STATUS_INVALID_PARAMETER;
    status = wkResWalk(driverList, driverSize, NULL, NULL, &driverPresent);
    if (!NT_SUCCESS(status)) return status;
    status = wkResWalk(deviceList, deviceSize, NULL, NULL, &devicePresent);
    if (!NT_SUCCESS(status)) return status;
    if (kind == WK_RES_USAGE && devicePresent && !device) return STATUS_INVALID_PARAMETER;

    pending.Head = NULL;
    pending.Driver = driver;
    pending.Device = NULL;
    pending.Kind = kind;
    status = wkResWalk(driverList, driverSize, wkResAppend, &pending, NULL);
    if (NT_SUCCESS(status)) {
        if (kind == WK_RES_USAGE) pending.Device = device;
        status = wkResWalk(deviceList, deviceSize, wkResAppend, &pending, NULL);
    }
    if (NT_SUCCESS(status)) {
        if (system) hit = system(driver, pending.Head);
        for (claim = *table; !hit && claim && pending.Head; claim = claim->Next)
            if (claim->Driver != driver && wkResMatches(pending.Head, &claim->Range)) hit = TRUE;
        if (conflict) *conflict = hit;
        if (hit && !overrideConflict) status = STATUS_CONFLICTING_ADDRESSES;
    }
    if (NT_SUCCESS(status)) {
        if (kind == WK_RES_DETECTION) remove = WK_RES_REMOVE_DRIVER;
        else if (!driverPresent && !devicePresent) remove = WK_RES_REMOVE_DRIVER | WK_RES_REMOVE_DEVICE;
        else remove = (driverPresent ? WK_RES_REMOVE_DRIVER : 0) |
                      (devicePresent ? WK_RES_REMOVE_DEVICE : 0);
        wkResRemove(table, driver, device, kind, remove);
        while ((claim = pending.Head) != NULL) {
            pending.Head = claim->Next;
            claim->Next = *table;
            *table = claim;
        }
    }
    wkResRemove(&pending.Head, driver, NULL, kind, WK_RES_REMOVE_ALL);
    return status;
}

#endif
