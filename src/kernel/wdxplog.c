/* WKW120.SYS's private error log packet group (record 0041, section 4.4).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stddef.h>

typedef struct _WK_W120_LOG_PACKET {
    struct _WK_W120_LOG_PACKET *Next;
    PVOID Object, Driver;
    ULONG Charge;
    UCHAR Size;
    IO_ERROR_LOG_PACKET Packet;
} WK_W120_LOG_PACKET;

static KSPIN_LOCK W120LogLock;
static WK_W120_LOG_PACKET *W120LogPackets;
static ULONG W120LogCharge;
static BOOLEAN W120LogMissReported, W120LogWriteLost;

/* The DDK's IoAllocateErrorLogEntry and IoWriteErrorLogEntry permit
 * DISPATCH_LEVEL. Keep the live packet list in nonpaged pool. A pointer
 * match marks ownership without reading a header before a native packet. */
static WK_W120_LOG_PACKET *W120TakeLogPacket(PVOID packet)
{
    WK_W120_LOG_PACKET **link, *entry;
    KIRQL old;
    BOOLEAN report = FALSE;
    if (!packet) return NULL;
    old = KfAcquireSpinLock(&W120LogLock);
    link = &W120LogPackets;
    while ((entry = *link) != NULL) {
        if ((PVOID)&entry->Packet == packet) {
            *link = entry->Next;
            break;
        }
        link = &entry->Next;
    }
    if (!entry && !W120LogMissReported) {
        W120LogMissReported = TRUE;
        report = TRUE;
    }
    KfReleaseSpinLock(&W120LogLock, old);
    if (report) DbgPrint("WKW120: error log packet is outside the private live list\n");
    return entry;
}

static VOID W120ReleaseLogPacket(WK_W120_LOG_PACKET *entry)
{
    KIRQL old;
    if (entry->Object != entry->Driver) ObfDereferenceObject(entry->Object);
    if (entry->Driver) ObfDereferenceObject(entry->Driver);
    old = KfAcquireSpinLock(&W120LogLock);
    W120LogCharge -= entry->Charge;
    KfReleaseSpinLock(&W120LogLock, old);
    ExFreePool(entry);
}

static PVOID NTAPI W120_IoAllocateErrorLogEntry(PVOID object, UCHAR size)
{
    WK_W120_LOG_PACKET *entry;
    KIRQL old;
    PVOID driver;
    ULONG charge;
    UCHAR i;
    /* XP SP3 x86 IoAllocateErrorLogEntry, RVA 0x31666: valid object
     * types, packet size 0x30..0x98, aligned charge plus 0x20, and
     * admission while the previous charge is at most 0x1000. */
    if (!object || size < 0x30 || size > 0x98) return NULL;
    switch (*(CSHORT *)object) {
    case 3: driver = ((PDEVICE_OBJECT)object)->DriverObject; break;
    case 4: driver = object; break;
    default: return NULL;
    }
    charge = (((ULONG)size + 3) & ~3UL) + 0x20UL;
    old = KfAcquireSpinLock(&W120LogLock);
    if (W120LogCharge > 0x1000UL) {
        KfReleaseSpinLock(&W120LogLock, old);
        return NULL;
    }
    W120LogCharge += charge;
    KfReleaseSpinLock(&W120LogLock, old);
    entry = ExAllocatePoolWithTag(NonPagedPool, offsetof(WK_W120_LOG_PACKET, Packet) + size,
                                  WK_W120_TAG);
    if (!entry) {
        old = KfAcquireSpinLock(&W120LogLock);
        W120LogCharge -= charge;
        KfReleaseSpinLock(&W120LogLock, old);
        return NULL;
    }
    for (i = 0; i < size; ++i) ((PUCHAR)&entry->Packet)[i] = 0;
    entry->Object = object;
    entry->Size = size;
    entry->Charge = charge;
    entry->Driver = driver;
    if (object != driver) ObfReferenceObject(object);
    if (driver) ObfReferenceObject(driver);
    old = KfAcquireSpinLock(&W120LogLock);
    entry->Next = W120LogPackets;
    W120LogPackets = entry;
    KfReleaseSpinLock(&W120LogLock, old);
    return &entry->Packet;
}

/* IoFreeErrorLogEntry discards an unwritten packet. NTKERN provides no
 * discard routine for its own packets, which must stay in native pool. */
static VOID NTAPI W120_IoFreeErrorLogEntry(PVOID packet)
{
    WK_W120_LOG_PACKET *entry = W120TakeLogPacket(packet);
    if (entry) W120ReleaseLogPacket(entry);
}

static VOID NTAPI W120_IoWriteErrorLogEntry(PVOID packet)
{
    WK_W120_LOG_PACKET *entry = W120TakeLogPacket(packet);
    PVOID system;
    UCHAR i;
    if (!entry) return;
    system = IoAllocateErrorLogEntry(entry->Object, entry->Size);
    if (system) {
        for (i = 0; i < entry->Size; ++i) ((PUCHAR)system)[i] = ((PUCHAR)packet)[i];
        IoWriteErrorLogEntry(system);
    } else {
        KIRQL old = KfAcquireSpinLock(&W120LogLock);
        BOOLEAN report = (BOOLEAN)!W120LogWriteLost;
        W120LogWriteLost = TRUE;
        KfReleaseSpinLock(&W120LogLock, old);
        if (report) DbgPrint("WKW120: native error log allocation failed on submit\n");
    }
    W120ReleaseLogPacket(entry);
}
