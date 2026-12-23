/* The record follows the driver's extension; the device's own lifetime
 * protects it after lookup. The list lock is never held with a queue lock.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WH_DEVQUEUE_H
#define WH_DEVQUEUE_H
typedef struct DQ_START {
    struct DQ_START *Next;
    PDEVICE_OBJECT Device;
    KSPIN_LOCK StartIoLock;
    ULONG StartIoCount, StartIoKey;
    UCHAR StartIoFlags;
    BOOLEAN DeletePending;              /* a held deletion the table had no room for */
    PVOID PortCls;
} DQ_START;
/* The caller holds the list lock. Device lifetime protects a returned
 * record after that lock is released. */
static __inline DQ_START *WhStartFind(DQ_START *list, PDEVICE_OBJECT device)
{
    for (; list && list->Device != device; list = list->Next) ;
    return list;
}
static __inline void WhStartInsert(DQ_START **list, PDEVICE_OBJECT device, DQ_START *record)
{ record->Device = device; record->Next = *list; *list = record; }
static __inline void WhStartRemove(DQ_START **list, PDEVICE_OBJECT device)
{
    for (; *list; list = &(*list)->Next)
        if ((*list)->Device == device) { *list = (*list)->Next; break; }
}
static __inline BOOLEAN WhStartLayout(ULONG extension, PULONG offset, PULONG bytes)
{
    if (extension > 0xffffffffUL - sizeof(DEVICE_OBJECT) - sizeof(DQ_START) - 3u) return FALSE;
    *offset = (extension + 3u) & ~3u;
    *bytes = *offset + sizeof(DQ_START);
    return TRUE;
}
void WhStartRecord(PDEVICE_OBJECT device, DQ_START *record);
void WhRecordPortCls(PDEVICE_OBJECT device, PVOID adapter);
PVOID WhFindPortCls(PDEVICE_OBJECT device);
void WhForgetStartRecord(PDEVICE_OBJECT device);
/* A held deletion kept with the device's own record (hbus.c). */
BOOLEAN WhMarkDeletePending(PDEVICE_OBJECT device);
BOOLEAN WhTakeDeletePending(PDEVICE_OBJECT device);
BOOLEAN WhDeletePending(PDEVICE_OBJECT device);
#endif
