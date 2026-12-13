/* XP x86 zone layout and free-list semantics (ntddk.h:12877-12907).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_WDXPZONE_H
#define WINWDM_WDXPZONE_H

typedef struct _WK_SINGLE { struct _WK_SINGLE *Next; } WK_SINGLE;
typedef struct { WK_SINGLE SegmentList; PVOID Reserved; } WK_ZONE_SEGMENT;
typedef struct { WK_SINGLE FreeList; WK_SINGLE SegmentList; ULONG BlockSize; ULONG TotalSegmentSize; } WK_ZONE;

static ULONG zoneUsed(ULONG bytes, ULONG blockSize)
{
    ULONG available = bytes - sizeof(WK_ZONE_SEGMENT);
    return bytes - available % blockSize;
}

static VOID carveZone(WK_ZONE *zone, PVOID segment, ULONG used)
{
    WK_ZONE_SEGMENT *header = segment;
    ULONG at;
    header->SegmentList.Next = zone->SegmentList.Next;
    zone->SegmentList.Next = &header->SegmentList;
    for (at = sizeof(*header); at < used; at += zone->BlockSize) {
        WK_SINGLE *block = (WK_SINGLE *)((PUCHAR)segment + at);
        block->Next = zone->FreeList.Next;
        zone->FreeList.Next = block;
    }
}

static NTSTATUS initializeZone(WK_ZONE *zone, ULONG blockSize, PVOID segment, ULONG bytes)
{
    if (!zone || !segment || ((ULONG_PTR)segment & 7) || !blockSize || (blockSize & 7) ||
        bytes < sizeof(WK_ZONE_SEGMENT) || blockSize > bytes)
        return STATUS_INVALID_PARAMETER;
    zone->BlockSize = blockSize;
    zone->FreeList.Next = NULL;
    zone->SegmentList.Next = NULL;
    ((WK_ZONE_SEGMENT *)segment)->Reserved = NULL;
    zone->TotalSegmentSize = zoneUsed(bytes, blockSize);
    carveZone(zone, segment, zone->TotalSegmentSize);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI wkExInitializeZone(WK_ZONE *zone, ULONG blockSize, PVOID segment, ULONG bytes)
{
    if (bytes & 7) return STATUS_INVALID_PARAMETER;
    return initializeZone(zone, blockSize, segment, bytes);
}

static NTSTATUS NTAPI wkExExtendZone(WK_ZONE *zone, PVOID segment, ULONG bytes)
{
    ULONG used;
    if (!zone || !segment || ((ULONG_PTR)segment & 7) || (bytes & 7) ||
        bytes < sizeof(WK_ZONE_SEGMENT) || !zone->BlockSize || zone->BlockSize > bytes)
        return STATUS_UNSUCCESSFUL;
    used = zoneUsed(bytes, zone->BlockSize);
    if (used > 0xFFFFFFFFUL - zone->TotalSegmentSize) return STATUS_UNSUCCESSFUL;
    carveZone(zone, segment, used);
    zone->TotalSegmentSize += used;
    return STATUS_SUCCESS;
}
#endif
