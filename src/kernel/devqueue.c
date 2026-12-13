/* Portable device queues and packet starts (design record 0040, 4.1).
 * Included after the backend's hooks: dqRaise and dqLower (to and from
 * DISPATCH_LEVEL), dqQueueLock and dqQueueUnlock (the queue's own lock,
 * raising when asked), dqCancelLock and dqCancelUnlock (the system's cancel
 * lock), dqExtra, dqStateLock and dqStateUnlock (the device's start record
 * and its lock, taken alone), dqNoRecord (a device without a record).
 * NT 4.0 NTDDK.H 8697: the queue owns its lock; 14201: packet starts.
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
/* A device object's own queue is made zeroed with the object: a list head
 * of zero is an empty list. */
static PLIST_ENTRY queueHead(PKDEVICE_QUEUE queue)
{
    PLIST_ENTRY head = &queue->DeviceListHead;
    if (!head->Flink) head->Flink = head->Blink = head;
    return head;
}

static VOID insertBefore(PLIST_ENTRY at, PLIST_ENTRY entry)
{
    entry->Flink = at;
    entry->Blink = at->Blink;
    at->Blink->Flink = entry;
    at->Blink = entry;
}

static VOID takeOut(PLIST_ENTRY entry)
{
    entry->Blink->Flink = entry->Flink;
    entry->Flink->Blink = entry->Blink;
}

static VOID NTAPI keInitializeDeviceQueue(PKDEVICE_QUEUE queue)
{
    queue->Type = 20;                  /* DeviceQueueObject */
    queue->Size = (CSHORT)sizeof(*queue);
    queue->DeviceListHead.Flink = queue->DeviceListHead.Blink = &queue->DeviceListHead;
    queue->Lock = 0;
    queue->Busy = FALSE;
}

static BOOLEAN insertQueue(PKDEVICE_QUEUE queue, PKDEVICE_QUEUE_ENTRY entry, BOOLEAN sorted, ULONG key)
{
    ULONG token = dqQueueLock(queue, FALSE);
    PLIST_ENTRY head = queueHead(queue), at = head;
    BOOLEAN inserted = queue->Busy;
#ifdef DQ_PRESERVE_FIFO_KEY
    if (sorted || !DQ_PRESERVE_FIFO_KEY())
#endif
        entry->SortKey = key;
    if (inserted) {
        /* Sorted: behind the entries of the same key. */
        if (sorted)
            for (at = head->Flink; at != head; at = at->Flink)
                if (((PKDEVICE_QUEUE_ENTRY)at)->SortKey > key) break;
        insertBefore(at, &entry->DeviceListEntry);
    }
    queue->Busy = TRUE;
    entry->Inserted = inserted;
    dqQueueUnlock(queue, token, FALSE);
    return inserted;
}

static BOOLEAN NTAPI keInsertDeviceQueue(PKDEVICE_QUEUE queue, PKDEVICE_QUEUE_ENTRY entry)
{
    return insertQueue(queue, entry, FALSE, 0);
}

static BOOLEAN NTAPI keInsertByKeyDeviceQueue(PKDEVICE_QUEUE queue, PKDEVICE_QUEUE_ENTRY entry, ULONG key)
{
    return insertQueue(queue, entry, TRUE, key);
}

static PKDEVICE_QUEUE_ENTRY removeQueue(PKDEVICE_QUEUE queue, BOOLEAN keyed, ULONG key, BOOLEAN onlyIfBusy)
{
    ULONG token = dqQueueLock(queue, FALSE);
    PLIST_ENTRY head = queueHead(queue), at = head->Flink;
    PKDEVICE_QUEUE_ENTRY entry = NULL;
    if (onlyIfBusy && !queue->Busy) {
        dqQueueUnlock(queue, token, FALSE);
        return NULL;
    }
    if (at == head) queue->Busy = FALSE;
    else {
        /* The first at or past the key, else the lowest. */
        if (keyed) {
            while (at != head && ((PKDEVICE_QUEUE_ENTRY)at)->SortKey < key) at = at->Flink;
            if (at == head) at = head->Flink;
        }
        entry = (PKDEVICE_QUEUE_ENTRY)at;
        takeOut(at);
        entry->Inserted = FALSE;
    }
    dqQueueUnlock(queue, token, FALSE);
    return entry;
}

static PKDEVICE_QUEUE_ENTRY NTAPI keRemoveDeviceQueue(PKDEVICE_QUEUE queue) { return removeQueue(queue, FALSE, 0, FALSE); }
static PKDEVICE_QUEUE_ENTRY NTAPI keRemoveByKeyDeviceQueue(PKDEVICE_QUEUE queue, ULONG key) { return removeQueue(queue, TRUE, key, FALSE); }
/* A queue that is not busy has nothing to hand on: NULL, and it stays not busy. */
static PKDEVICE_QUEUE_ENTRY NTAPI keRemoveByKeyDeviceQueueIfBusy(PKDEVICE_QUEUE queue, ULONG key)
{
    return removeQueue(queue, TRUE, key, TRUE);
}

static BOOLEAN NTAPI keRemoveEntryDeviceQueue(PKDEVICE_QUEUE queue, PKDEVICE_QUEUE_ENTRY entry)
{
    ULONG token = dqQueueLock(queue, TRUE);
    BOOLEAN inserted = entry->Inserted;
    (void)queue;
    if (inserted) {
        takeOut(&entry->DeviceListEntry);
        entry->Inserted = FALSE;
    }
    dqQueueUnlock(queue, token, TRUE);
    return inserted;
}

/* IoSetStartIoAttributes's flags (WDM 1.20), kept in the device's start
 * record: a non-cancelable StartIo is handed its packet with the cancel
 * routine cleared, where the start was made cancelable; a deferred StartIo
 * is not entered again by an IoStartNextPacket it makes itself, the start
 * waiting until it returns (the order of the Windows XP DDK's description,
 * read against ReactOS 0.4.16's io/iomgr/device.c for the sequence: facts
 * only). The last three are a deferred start's, kept while StartIo runs. */
#define WK_SIO_DEFERRED   0x01
#define WK_SIO_NO_CANCEL  0x02
#define WK_SIO_WITH_KEY   0x04
#define WK_SIO_NO_KEY     0x08
#define WK_SIO_CANCELABLE 0x10
#define WK_SIO_PENDING    (WK_SIO_WITH_KEY | WK_SIO_NO_KEY | WK_SIO_CANCELABLE)

static VOID NTAPI ioSetStartIoAttributes(PDEVICE_OBJECT device, BOOLEAN deferred, BOOLEAN nonCancelable)
{
    DQ_START *extra = dqExtra(device);
    ULONG old;
    if (!extra) {
        dqNoRecord();
        return;
    }
    /* Set, never cleared, as on XP. */
    old = dqStateLock(extra);
    if (deferred) extra->StartIoFlags |= WK_SIO_DEFERRED;
    if (nonCancelable) extra->StartIoFlags |= WK_SIO_NO_CANCEL;
    dqStateUnlock(extra, old);
}

static UCHAR startFlags(DQ_START *extra)
{
    ULONG old;
    UCHAR flags = 0;
    if (!extra) return 0;
    old = dqStateLock(extra);
    flags = extra->StartIoFlags;
    dqStateUnlock(extra, old);
    return flags;
}

/* At DISPATCH_LEVEL: the next packet to StartIo, the cancel lock before the
 * queue's and both released before StartIo is called. */
#ifndef DQ_NEEDS_CANCEL_LOCK
#define DQ_NEEDS_CANCEL_LOCK(requested) TRUE
#endif
static VOID startNextNow(PDEVICE_OBJECT device, DQ_START *extra, BOOLEAN keyed, ULONG key, BOOLEAN cancelable)
{
    PKDEVICE_QUEUE_ENTRY entry;
    PIRP irp = NULL;
    UCHAR flags = startFlags(extra);
    BOOLEAN lock = DQ_NEEDS_CANCEL_LOCK(cancelable);
    KIRQL cancel = lock ? dqCancelLock() : DISPATCH_LEVEL;
    device->CurrentIrp = NULL;
    entry = removeQueue(&device->DeviceQueue, keyed, key, FALSE);
    if (entry) {
        irp = CONTAINING_RECORD(entry, IRP, Tail.Overlay.DeviceQueueEntry);
        device->CurrentIrp = irp;
        if (cancelable && (flags & WK_SIO_NO_CANCEL)) irp->CancelRoutine = NULL;
    }
    if (lock) dqCancelUnlock(cancel);
    if (irp && device->DriverObject->DriverStartIo) device->DriverObject->DriverStartIo(device, irp);
}

/* The state lock is taken alone. The last returning start claims the
 * pending request before dropping it, including requests from another CPU. */
static VOID finishStart(PDEVICE_OBJECT device, DQ_START *extra)
{
    ULONG old;
    UCHAR flags;
    ULONG key;
    if (!extra) return;
    for (;;) {
        old = dqStateLock(extra);
        --extra->StartIoCount;
        flags = (UCHAR)(extra->StartIoFlags & WK_SIO_PENDING);
        key = extra->StartIoKey;
        if (extra->StartIoCount || !(flags & (WK_SIO_WITH_KEY | WK_SIO_NO_KEY))) {
            dqStateUnlock(extra, old);
            return;
        }
        extra->StartIoCount = 1;
        extra->StartIoFlags &= (UCHAR)~WK_SIO_PENDING;
        dqStateUnlock(extra, old);
        startNextNow(device, extra, (BOOLEAN)((flags & WK_SIO_WITH_KEY) != 0), key,
                     (BOOLEAN)((flags & WK_SIO_CANCELABLE) != 0));
    }
}

/* Raised to DISPATCH_LEVEL first, the cancel and queue locks taken and
 * released inside that interval, StartIo called with neither held, and the
 * entry IRQL given back last (ReactOS device.c 1894 to 1941: the sequence
 * only). Every packet operation is counted in the start record, so that a
 * deferred start asked meanwhile on another processor is made by whichever
 * returns last. */
static VOID NTAPI ioStartPacket(PDEVICE_OBJECT device, PIRP irp, PULONG key, PDRIVER_CANCEL cancel)
{
    KIRQL old = dqRaise(), held;
    ULONG state;
    DQ_START *extra = dqExtra(device);
    UCHAR flags = 0;
    BOOLEAN lock = DQ_NEEDS_CANCEL_LOCK(cancel != NULL);
    BOOLEAN inserted, cancelled = FALSE;
    if (extra) {
        state = dqStateLock(extra);
        ++extra->StartIoCount;
        flags = extra->StartIoFlags;
        dqStateUnlock(extra, state);
    }
    held = lock ? dqCancelLock() : DISPATCH_LEVEL;
    if (cancel) irp->CancelRoutine = cancel;
    inserted = key ? keInsertByKeyDeviceQueue(&device->DeviceQueue, &irp->Tail.Overlay.DeviceQueueEntry, *key) :
                     keInsertDeviceQueue(&device->DeviceQueue, &irp->Tail.Overlay.DeviceQueueEntry);
    if (inserted) {
        if (cancel && irp->Cancel && irp->CancelRoutine) {
            irp->CancelRoutine = NULL;
            irp->CancelIrql = held;
            cancel(device, irp);       /* releases the cancel lock */
            cancelled = TRUE;
        }
    } else {
        device->CurrentIrp = irp;
        if (cancel && (flags & WK_SIO_NO_CANCEL)) irp->CancelRoutine = NULL;
    }
    if (lock && !cancelled) dqCancelUnlock(held);
    if (!inserted && device->DriverObject->DriverStartIo) device->DriverObject->DriverStartIo(device, irp);
    finishStart(device, extra);
    dqLower(old);
}

static VOID startNext(PDEVICE_OBJECT device, BOOLEAN keyed, ULONG key, BOOLEAN cancelable)
{
    KIRQL old = dqRaise();
    ULONG state;
    DQ_START *extra = dqExtra(device);
    UCHAR flags = (UCHAR)((keyed ? WK_SIO_WITH_KEY : WK_SIO_NO_KEY) | (cancelable ? WK_SIO_CANCELABLE : 0));
    if (extra) {
        state = dqStateLock(extra);
        if ((extra->StartIoFlags & WK_SIO_DEFERRED) && extra->StartIoCount) {
            extra->StartIoFlags = (UCHAR)((extra->StartIoFlags & ~WK_SIO_PENDING) | flags);
            extra->StartIoKey = key;
            dqStateUnlock(extra, state);
            dqLower(old);
            return;
        }
        ++extra->StartIoCount;
        dqStateUnlock(extra, state);
    }
    startNextNow(device, extra, keyed, key, cancelable);
    finishStart(device, extra);
    dqLower(old);
}
static VOID NTAPI ioStartNextPacket(PDEVICE_OBJECT device, BOOLEAN cancelable) { startNext(device, FALSE, 0, cancelable); }
static VOID NTAPI ioStartNextPacketByKey(PDEVICE_OBJECT device, BOOLEAN cancelable, ULONG key)
{ startNext(device, TRUE, key, cancelable); }
