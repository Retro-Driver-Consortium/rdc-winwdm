/* PCI NDIS 6 miniports on route B of the 98 family, design record 0119,
 * section 4.10: the resource lists, scatter-gather lists through bounce
 * pages of native shared memory (question 933), shared memory after the
 * native DMA set-up, and bus data over
 * the native NDIS 5.0 of Windows 98 Second Edition, Me and 98 first edition.
 * Included by wkn6hw.c with WK6_HW_ROUTE_9X, after its hardware state and
 * the lower names are declared. Layouts and calling forms from the Windows
 * 2000 DDK ntddk.h and ndis.h (SCATTER_GATHER_LIST, CM_RESOURCE_LIST,
 * NdisMQueryAdapterResources, NdisMAllocateMapRegisters).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#define WK6_9X_DMA_32BITS 1              /* NDIS_DMA_32BITS (Windows 2000 DDK ndis.h) */
#define WK6_9X_LIMIT_32 WK6_DMA_LIMIT_32

/* One block of shared memory the miniport holds, as the native NDIS gave it,
 * or (Own) a contiguous allocation where the native NDIS refused. */
typedef struct WK6_SHARED {
    struct WK6_SHARED *Next;
    PVOID Address;
    PHYSICAL_ADDRESS Physical;
    ULONG Bytes;
    BOOLEAN Cached;
    BOOLEAN Own;
    WKN_CHUNK *Chunk;                   /* for a slice */
    ULONG Pages;
} WK6_SHARED;

#ifdef WK6_TEST
PVOID MmAllocateContiguousMemory(ULONG bytes, PHYSICAL_ADDRESS highest);
VOID MmFreeContiguousMemory(PVOID base);
#endif

typedef VOID (WK6_API *HW_QUERY_RESOURCES)(WKN_STATUS *, PVOID, PVOID, PUINT);
typedef WKN_STATUS (WK6_API *HW_ALLOCATE_MAPS)(PVOID, UINT, ULONG, ULONG, ULONG);
typedef VOID (WK6_API *HW_FREE_MAPS)(PVOID);
typedef ULONG (WK6_API *HW_SLOT_DATA)(PVOID, ULONG, ULONG, PVOID, ULONG);
typedef VOID (WK6_API *HW_UNMAP)(PVOID, PVOID, UINT);

static HW_QUERY_RESOURCES lowerQueryResources;
static HW_ALLOCATE_MAPS lowerAllocateMaps;
static HW_FREE_MAPS lowerFreeMaps;
static HW_SLOT_DATA lowerReadSlot, lowerWriteSlot;
static HW_UNMAP lowerUnmap;
/* The lower initialize's wrapper configuration context for a lower handle
 * (the route's, record 0119, section 4.10). */
typedef PVOID (*HW_CONFIGURATION)(PVOID);
static HW_CONFIGURATION lowerConfiguration;
/* The route's event-time queue (record 0119, section 4.12): TRUE when the
 * entry was put on it, FALSE when it waits there already; the second takes
 * a waiting entry off, TRUE when it did. */
typedef BOOLEAN (WK6_API *HW_LATER)(WK6_LATER *, VOID (WK6_API *)(WK6_LATER *));
typedef BOOLEAN (WK6_API *HW_LATER_CANCEL)(WK6_LATER *);
static HW_LATER lowerLater;
static HW_LATER_CANCEL lowerLaterCancel;
struct WK6_BOUNCE;
static VOID hw9xBounceRelease(WK6_ADAPTER *a, WK6_HARDWARE *hw);
static VOID hw9xGiveBackShared(WK6_ADAPTER *a, WK6_SHARED *block);

static PCM_PARTIAL_RESOURCE_DESCRIPTOR lineResource(WK6_HARDWARE *hw);

/* The 98 family's names beyond route A's, from the native NDIS.VXD; every
 * one is exported on all three systems (record 0119, section 2). */
static VOID hw9xBind(PVOID (*lookup)(const char *))
{
    lowerQueryResources = (HW_QUERY_RESOURCES)lookup("NdisMQueryAdapterResources");
    lowerAllocateMaps = (HW_ALLOCATE_MAPS)lookup("NdisMAllocateMapRegisters");
    lowerFreeMaps = (HW_FREE_MAPS)lookup("NdisMFreeMapRegisters");
    lowerReadSlot = (HW_SLOT_DATA)lookup("NdisReadPciSlotInformation");
    lowerWriteSlot = (HW_SLOT_DATA)lookup("NdisWritePciSlotInformation");
    lowerUnmap = (HW_UNMAP)lookup("NdisMUnmapIoSpace");
    lowerConfiguration = (HW_CONFIGURATION)lookup("WkN6Sys9xConfiguration");
    lowerLater = (HW_LATER)lookup("WkN6Sys9xLater");
    lowerLaterCancel = (HW_LATER_CANCEL)lookup("WkN6Sys9xLaterCancel");
    if (!lowerLater || !lowerLaterCancel) {
        lowerLater = NULL;                       /* both or neither */
        lowerLaterCancel = NULL;
    }
}

static BOOLEAN hw9xHaveLater(void)
{
    return lowerLater != NULL;
}

static void hw9xCopy(PVOID to, const VOID *from, ULONG bytes)
{
    PUCHAR t = to;
    const UCHAR *f = from;
    while (bytes--) *t++ = *f++;
}

/* The bytes of a partial list, its descriptors and the device-specific data
 * that may follow the last one (a CmResourceTypeDeviceSpecific descriptor's
 * DataSize, Windows 2000 DDK ntddk.h); 0 for a malformed list (no
 * descriptor, too many, device-specific data anywhere but last, or too much). */
static ULONG hw9xPartialBytes(const CM_PARTIAL_RESOURCE_LIST *part)
{
    ULONG count = part->Count, i, extra = 0;
    if (!count || count > 0x100) return 0;
    for (i = 0; i < count; ++i) {
        if (part->PartialDescriptors[i].Type != CmResourceTypeDeviceSpecific) continue;
        if (i != count - 1 || part->PartialDescriptors[i].u.DeviceSpecificData.DataSize > 0x10000) return 0;
        extra = part->PartialDescriptors[i].u.DeviceSpecificData.DataSize;
    }
    return (ULONG)FIELD_OFFSET(CM_PARTIAL_RESOURCE_LIST, PartialDescriptors) +
        count * (ULONG)sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR) + extra;
}

/* A one-descriptor CM_RESOURCE_LIST around a partial list, with any
 * device-specific data, in the layer's pool: the native NDIS owns the lists
 * it hands out (record 0119, 4.10). */
static PCM_RESOURCE_LIST hw9xList(INTERFACE_TYPE type, ULONG bus, const CM_PARTIAL_RESOURCE_LIST *part)
{
    PCM_RESOURCE_LIST list;
    ULONG partBytes = hw9xPartialBytes(part), bytes;
    if (!partBytes) return NULL;
    bytes = (ULONG)FIELD_OFFSET(CM_RESOURCE_LIST, List[0].PartialResourceList) + partBytes;
    list = ExAllocatePoolWithTag(NonPagedPool, bytes, HW_TAG);
    if (!list) return NULL;
    hwZero(list, bytes);
    list->Count = 1;
    list->List[0].InterfaceType = type;
    list->List[0].BusNumber = bus;
    hw9xCopy(&list->List[0].PartialResourceList, part, partBytes);
    return list;
}

/* The adapter's bus as the native NDIS shows it for this adapter's own
 * handle (question 927 as clarified, record 0119, section 4.10): PCI where
 * NdisReadPciSlotInformation answers a vendor word that is neither 0 nor
 * FFFFh; none where it answers one of those (no PCI configuration space, as
 * a USB adapter); unknown where there is no slot name or the read fails. */
enum { HW9X_BUS_UNKNOWN, HW9X_BUS_NONE, HW9X_BUS_PCI };

static int hw9xBus(WK6_ADAPTER *a)
{
    USHORT vendor = 0xffff;
    if (!lowerReadSlot || lowerReadSlot(a->Lower, 0, 0, &vendor, sizeof(vendor)) != sizeof(vendor))
        return HW9X_BUS_UNKNOWN;
    return vendor && vendor != 0xffff ? HW9X_BUS_PCI : HW9X_BUS_NONE;
}

/* Full lists that name PCIBus, whether or not they pass the checks: positive
 * PCI evidence of their own. */
static BOOLEAN hw9xFullNamesPci(PVOID raw, PVOID translated)
{
    PCM_RESOURCE_LIST lists[2];
    int i;
    lists[0] = raw;
    lists[1] = translated;
    for (i = 0; i < 2; ++i)
        if (lists[i] && lists[i]->Count && lists[i]->List[0].InterfaceType == PCIBus) return TRUE;
    return FALSE;
}

/* The full lists qualify as on route A, and their interrupt descriptor
 * passes record 0112's checks (lineResource). */
static BOOLEAN hw9xFullLists(PVOID raw, PVOID translated)
{
    WK6_HARDWARE probe;
    if (!pciLists(raw, translated)) return FALSE;
    hwZero(&probe, sizeof(probe));
    probe.Raw = raw;
    probe.Translated = translated;
    return lineResource(&probe) != NULL;
}

/* Record 0119, section 4.10: the partial list of NdisMQueryAdapterResources
 * (asked with the lower initialize's wrapper configuration context), used
 * only once it is shown to be this adapter's: each port and memory
 * descriptor is one of the BARs, and the interrupt descriptor is the
 * interrupt line, of the configuration space the native slot names read for
 * the adapter; then its bus-relative interrupt is translated by the HAL
 * (HalGetInterruptVector), the translated list carrying that and the bus
 * addresses (x86: the same), and the native NDIS must accept each port and
 * memory range by trial, after the native attributes are set as the NDIS 5.0
 * contract asks before resources are claimed. Asked only for an adapter
 * with positive PCI evidence. NULL on success; hw9xAbsent where there is no
 * list (no query name, wrapper context or slot name, or the query failed),
 * hw9xEmpty where the list has no port, memory or interrupt descriptor;
 * else the reason the list is invalid. Each refuses the adapter. */
static const char hw9xAbsent[] = "absent";
static const char hw9xEmpty[] = "empty";
static const char hw9xNoMatch[] = "it does not match the adapter's configuration space";

/* A little-endian dword of the configuration header. */
static ULONG hw9xDword(const UCHAR *config, ULONG offset)
{
    return (ULONG)config[offset] | (ULONG)config[offset + 1] << 8 | (ULONG)config[offset + 2] << 16 |
        (ULONG)config[offset + 3] << 24;
}

/* The aperture of each of the six BARs, by the sizing PCI 2.1 (6.2.5.1)
 * gives: decoding off in the command register, all ones written, the value
 * read back, the BAR and the command restored; 1 sized, 0 where an access
 * fails, -1 where a BAR was not shown restored (decoding then left off).
 * Run in the lower initialize, before the miniport touches the adapter. */
static const char hw9xNotRestored[] = "a BAR was not restored after sizing";

static int hw9xBarSizes(WK6_ADAPTER *a, const UCHAR *config, ULONG *sizes)
{
    USHORT command = (USHORT)(config[4] | config[5] << 8), off = (USHORT)(command & ~3U), check = 0;
    ULONG i, j, words, original[2], value[2], ones = 0xffffffffUL;
    BOOLEAN ok = TRUE, restored = TRUE;
    for (i = 0; i < 6; ++i) sizes[i] = 0;
    if (!lowerWriteSlot) return 0;
    if (lowerWriteSlot(a->Lower, 0, 4, &off, sizeof(off)) != sizeof(off) ||
            lowerReadSlot(a->Lower, 0, 4, &check, sizeof(check)) != sizeof(check) || (check & 3)) {
        /* Decoding not shown off: nothing was sized; the command goes back,
         * read back, traced when it does not. */
        check = 0;
        if (lowerWriteSlot(a->Lower, 0, 4, &command, sizeof(command)) != sizeof(command) ||
                lowerReadSlot(a->Lower, 0, 4, &check, sizeof(check)) != sizeof(check) || (check & 3) != (command & 3))
            DbgPrint("wkndis6: the command register was not restored after a failed sizing\n");
        return 0;
    }
    for (i = 0; ok && i < 6; i += words) {
        original[0] = hw9xDword(config, 0x10 + i * 4);
        original[1] = i < 5 ? hw9xDword(config, 0x14 + i * 4) : 0;
        /* A 64-bit memory BAR is sized as its pair of dwords. */
        words = !(original[0] & 1) && ((original[0] >> 1) & 3) == 2 && i < 5 ? 2 : 1;
        for (j = 0; j < words; ++j) {
            value[j] = 0;
            if (lowerWriteSlot(a->Lower, 0, 0x10 + (i + j) * 4, &ones, 4) != 4 ||
                    lowerReadSlot(a->Lower, 0, 0x10 + (i + j) * 4, &value[j], 4) != 4)
                ok = FALSE;
        }
        /* Every touched dword is restored and read back unchanged. */
        for (j = 0; j < words; ++j) {
            ULONG back = 0;
            if (lowerWriteSlot(a->Lower, 0, 0x10 + (i + j) * 4, &original[j], 4) != 4 ||
                    lowerReadSlot(a->Lower, 0, 0x10 + (i + j) * 4, &back, 4) != 4 ||
                    (back & 0xffffffffUL) != (original[j] & 0xffffffffUL))
                restored = FALSE;
        }
        if (!ok || !restored) break;
        /* A BAR that took the ones reads them back above its aperture (bit
         * 15 of an I/O BAR, bit 31 of a memory one, the high dword of a
         * 64-bit one); anything else, as an unchanged value, gives no size. */
        value[0] &= 0xffffffffUL;
        /* An unchanged readback is not refused as such: a BAR whose base
         * already has every bit above its aperture set reads back its own
         * value; the contiguity check below refuses what no BAR reads. */
        if (original[0] & 1) {
            if (value[0] & 0x8000UL) sizes[i] = (~((value[0] | 0xffff0000UL) & ~3UL) + 1) & 0xffffUL;
        } else if (words == 2) {
            if ((value[1] & 0xffffffffUL) == 0xffffffffUL && (value[0] & 0x80000000UL))
                sizes[i] = (~(value[0] & ~0xfUL) + 1) & 0xffffffffUL;
            else if (!(value[0] & ~0xfUL) && (value[1] & 0x80000000UL) &&
                    !(~value[1] & 0xffffffffUL & ((~value[1] & 0xffffffffUL) + 1)))
                sizes[i] = 0xffffffffUL;             /* an aperture of 4 GB or more: any span below 4 GB fits */
        } else if (value[0] & 0x80000000UL) {
            sizes[i] = (~(value[0] & ~0xfUL) + 1) & 0xffffffffUL;
        }
        /* The bits that took the ones are contiguous from the top: else no size. */
        if (sizes[i] && sizes[i] != 0xffffffffUL && (sizes[i] & (sizes[i] - 1))) sizes[i] = 0;
    }
    if (!restored) {
        /* A BAR not shown restored: decoding stays off rather than decode at
         * a sizing address; the adapter is not served from this list. */
        DbgPrint("wkndis6: a BAR was not restored after sizing; decoding left off\n");
        return -1;
    }
    if (lowerWriteSlot(a->Lower, 0, 4, &command, sizeof(command)) != sizeof(command) ||
            lowerReadSlot(a->Lower, 0, 4, &check, sizeof(check)) != sizeof(check) || (check & 3) != (command & 3))
        ok = FALSE;
    return ok ? 1 : 0;
}

/* Whether a port or memory descriptor is one of the six BARs (PCI 2.1,
 * 6.2.5) and lies within its aperture: a 64-bit memory BAR read as its pair
 * of dwords, unused BARs skipped; a descriptor with no length, or one running
 * past the I/O space or 4 GB, is no BAR. */
static BOOLEAN hw9xIsBar(const UCHAR *config, const ULONG *sizes, const CM_PARTIAL_RESOURCE_DESCRIPTOR *d)
{
    ULONGLONG start = (ULONGLONG)d->u.Port.Start.QuadPart, base;
    ULONG length = d->u.Port.Length, i, bar;
    int port = d->Type == CmResourceTypePort;
    if (!length || start + length - 1 > (port ? 0xffffUL : WK6_9X_LIMIT_32) || start + length - 1 < start)
        return FALSE;
    for (i = 0x10; i < 0x28; i += 4) {
        bar = hw9xDword(config, i);
        if (bar & 1) {
            base = (ULONGLONG)(bar & ~3UL);
        } else {
            base = (ULONGLONG)(bar & ~0xfUL);
            if (((bar >> 1) & 3) == 2) {             /* 64-bit: the next dword is the high half */
                if (i + 4 >= 0x28) return FALSE;
                i += 4;
                base |= (ULONGLONG)hw9xDword(config, i) << 32;
            }
        }
        if (!base) continue;
        if (port == (int)(bar & 1) && base == start)
            return !sizes || sizes[(i - 0x10) / 4 - (((bar >> 1) & 3) == 2 && !(bar & 1) ? 1 : 0)] >= length;
    }
    return FALSE;
}

static const char *hw9xPartialLists(WK6_ADAPTER *a, PCM_RESOURCE_LIST *rawOut, PCM_RESOURCE_LIST *cookedOut)
{
    PCM_PARTIAL_RESOURCE_LIST part = NULL;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR line = NULL;
    WK6_HARDWARE probe;
    WKN_STATUS status = WKN6_STATUS_FAILURE;
    PVOID configuration;
    UCHAR config[64];
    ULONG sizes[6];
    UINT size = (UINT)(FIELD_OFFSET(CM_PARTIAL_RESOURCE_LIST, PartialDescriptors) +
        16 * sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR)), asked;
    ULONG i, vector;
    KIRQL irql = 0;
    KAFFINITY affinity = 0;
    int tries, hardware = 0;
    const char *why = NULL;
    *rawOut = *cookedOut = NULL;
    configuration = lowerConfiguration ? lowerConfiguration(a->Lower) : NULL;
    if (!lowerQueryResources || !configuration || !lowerReadSlot) return hw9xAbsent;
    for (tries = 0; tries < 2; ++tries) {
        part = ExAllocatePoolWithTag(NonPagedPool, size, HW_TAG);
        if (!part) return "no pool for the partial list";
        hwZero(part, size);
        asked = size;
        lowerQueryResources(&status, configuration, part, &size);
        if (status == WKN6_STATUS_SUCCESS && size <= asked) break;
        ExFreePool(part);
        part = NULL;
        if (status != WKN6_STATUS_BUFFER_TOO_SHORT || size <= asked || size > 0x10000) break;
    }
    if (!part) return hw9xAbsent;
    if (size < FIELD_OFFSET(CM_PARTIAL_RESOURCE_LIST, PartialDescriptors) ||
            part->Count > (size - FIELD_OFFSET(CM_PARTIAL_RESOURCE_LIST, PartialDescriptors)) /
                sizeof(CM_PARTIAL_RESOURCE_DESCRIPTOR) ||
            (part->Count && (!hw9xPartialBytes(part) || hw9xPartialBytes(part) > size))) {
        ExFreePool(part);
        return "the partial list is malformed or longer than its size";
    }
    for (i = 0; i < part->Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = &part->PartialDescriptors[i];
        if (d->Type == CmResourceTypePort || d->Type == CmResourceTypeMemory || d->Type == CmResourceTypeInterrupt)
            ++hardware;
        if (d->Type == CmResourceTypeInterrupt)
            DbgPrint("wkndis6: the partial list's interrupt: level %lu, vector %lu, flags %x, share %u\n",
                d->u.Interrupt.Level, d->u.Interrupt.Vector, (ULONG)d->Flags, (ULONG)d->ShareDisposition);
    }
    if (!hardware) {
        /* No port, memory or interrupt for an adapter shown to be PCI. */
        ExFreePool(part);
        return hw9xEmpty;
    }
    hwZero(config, sizeof(config));
    if (lowerReadSlot(a->Lower, 0, 0, config, sizeof(config)) != sizeof(config)) why = hw9xNoMatch;
    for (i = 0; !why && i < part->Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = &part->PartialDescriptors[i];
        if (d->Type == CmResourceTypePort || d->Type == CmResourceTypeMemory) {
            if (!hw9xIsBar(config, NULL, d))
                why = hw9xNoMatch;
        } else if (d->Type == CmResourceTypeInterrupt) {
            if (line || d->u.Interrupt.Vector != config[0x3c] ||
                    d->u.Interrupt.Level != d->u.Interrupt.Vector || d->u.Interrupt.Vector >= 16)
                why = hw9xNoMatch;
            line = d;
        }
    }
    if (!why && !line) why = hw9xNoMatch;
    /* Only once the bases and the line show the header to be the adapter's:
     * its apertures, which every port and memory descriptor must fit. */
    if (!why) {
        int sized = hw9xBarSizes(a, config, sizes);
        /* The header is the adapter's but a BAR could not be put back: the
         * adapter is refused rather than served without resources. */
        if (sized < 0) {
            ExFreePool(part);
            return hw9xNotRestored;
        }
        if (!sized) why = hw9xNoMatch;
    }
    for (i = 0; !why && i < part->Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = &part->PartialDescriptors[i];
        if ((d->Type == CmResourceTypePort || d->Type == CmResourceTypeMemory) && !hw9xIsBar(config, sizes, d))
            why = hw9xNoMatch;
    }
    if (why) {
        /* Hardware resources that are not shown to be this adapter's: the
         * adapter is refused, not started without its resources. */
        ExFreePool(part);
        return why;
    }
    vector = HalGetInterruptVector(PCIBus, 0, line->u.Interrupt.Level, line->u.Interrupt.Vector, &irql, &affinity);
    *rawOut = hw9xList(PCIBus, 0, part);
    *cookedOut = hw9xList(PCIBus, 0, part);
    if (!*rawOut || !*cookedOut) why = "no pool for the list copies";
    else if (!vector) why = "the HAL does not translate its interrupt";
    if (!why) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR t = &(*cookedOut)->List[0].PartialResourceList.PartialDescriptors[line -
            part->PartialDescriptors];
        PCM_PARTIAL_RESOURCE_DESCRIPTOR rw = &(*rawOut)->List[0].PartialResourceList.PartialDescriptors[line -
            part->PartialDescriptors];
        t->u.Interrupt.Vector = vector;
        t->u.Interrupt.Level = irql;
        t->u.Interrupt.Affinity = affinity;
        /* A PCI line: level-sensitive and shareable, whatever NDIS.VXD wrote
         * (the 98 IRQ router shares PCI lines). */
        t->Flags = rw->Flags = 0;        /* CM_RESOURCE_INTERRUPT_LEVEL_SENSITIVE */
        t->ShareDisposition = rw->ShareDisposition = CmResourceShareShared;
        hwZero(&probe, sizeof(probe));
        probe.Raw = *rawOut;
        probe.Translated = *cookedOut;
        if (!lineResource(&probe)) why = "its translated interrupt fails the checks";
    }
    /* NDIS 5.0: the attributes before any resource is claimed; the core
     * sets the full ones after MiniportInitializeEx (record 0112, 3.2). */
    if (!why && lowerAttributes) lowerAttributes(a->Lower, a, 0, 0x20UL, (ULONG)PCIBus);
    for (i = 0; !why && i < part->Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = &part->PartialDescriptors[i];
        if (d->Type == CmResourceTypePort) {
            PVOID offset = NULL;
            if (!lowerRegisterPorts || !lowerDeregisterPorts || d->u.Port.Start.QuadPart > 0xffff ||
                    lowerRegisterPorts(&offset, a->Lower, (UINT)d->u.Port.Start.QuadPart, d->u.Port.Length) !=
                        WKN6_STATUS_SUCCESS)
                why = "the native NDIS refuses its port range";
            else lowerDeregisterPorts(a->Lower, (UINT)d->u.Port.Start.QuadPart, d->u.Port.Length, offset);
        } else if (d->Type == CmResourceTypeMemory) {
            PVOID va = NULL;
            if (!lowerMap || !lowerUnmap ||
                    lowerMap(&va, a->Lower, d->u.Memory.Start, d->u.Memory.Length) != WKN6_STATUS_SUCCESS || !va)
                why = "the native NDIS refuses its memory range";
            else lowerUnmap(a->Lower, va, d->u.Memory.Length);
        }
    }
    ExFreePool(part);
    if (why) {
        if (*rawOut) ExFreePool(*rawOut);
        if (*cookedOut) ExFreePool(*cookedOut);
        *rawOut = *cookedOut = NULL;
    }
    return why;
}

static WKN6_STATUS prepareHardware(WK6_ADAPTER *a, PVOID *resources)
{
    PDEVICE_OBJECT pdo = NULL, fdo = NULL, next = NULL;
    PVOID raw = NULL, translated = NULL;
    PCM_RESOURCE_LIST rawCopy = NULL, cookedCopy = NULL;
    WK6_HARDWARE *hw;
    const char *source, *why;
    int bus;
    *resources = NULL;
    /* Question 927 as clarified (record 0119, section 4.10): both native
     * sources are tried; an adapter with positive PCI evidence (full lists
     * naming PCIBus, or a PCI vendor word from the slot read of its own
     * handle) and no usable list is refused before MiniportInitializeEx; an
     * adapter with no PCI configuration space (a USB adapter) and one whose
     * bus is unknown are served without hardware resources, traced apart. */
    if (lowerProperty) lowerProperty(a->Lower, &pdo, &fdo, &next, &raw, &translated);
    if (pdo && hw9xFullLists(raw, translated)) {
        source = "the device property lists";
        rawCopy = hw9xList(PCIBus, ((PCM_RESOURCE_LIST)raw)->List[0].BusNumber,
            &((PCM_RESOURCE_LIST)raw)->List[0].PartialResourceList);
        cookedCopy = hw9xList(PCIBus, ((PCM_RESOURCE_LIST)translated)->List[0].BusNumber,
            &((PCM_RESOURCE_LIST)translated)->List[0].PartialResourceList);
        if (!rawCopy || !cookedCopy) {
            if (rawCopy) ExFreePool(rawCopy);
            if (cookedCopy) ExFreePool(cookedCopy);
            return WKN6_STATUS_RESOURCES;
        }
    } else {
        bus = hw9xBus(a);
        if (bus != HW9X_BUS_PCI && !hw9xFullNamesPci(raw, translated)) {
            if (bus == HW9X_BUS_NONE)
                DbgPrint("wkndis6: no PCI configuration space: the adapter is served without hardware resources\n");
            else
                DbgPrint("wkndis6: the adapter's bus is unknown (no PCI configuration space read): served without hardware resources\n");
            return WKN6_STATUS_SUCCESS;
        }
        source = "NdisMQueryAdapterResources";
        why = hw9xPartialLists(a, &rawCopy, &cookedCopy);
        if (why) {
            if (why == hw9xAbsent || why == hw9xEmpty)
                DbgPrint("wkndis6: PCI adapter refused: no usable resource list (the list is %s)\n", why);
            else
                DbgPrint("wkndis6: PCI adapter refused: no usable resource list (invalid: %s)\n", why);
            return WK6_RESOURCE_CONFLICT;
        }
    }
    hw = ExAllocatePoolWithTag(NonPagedPool, sizeof(*hw), HW_TAG);
    if (!hw) {
        ExFreePool(rawCopy);
        ExFreePool(cookedCopy);
        return WKN6_STATUS_RESOURCES;
    }
    hwZero(hw, sizeof(*hw));
    KeInitializeSpinLock(&hw->SharedLock);
    WknLowOpen(&hw->LowHold);
    WknLowOpen(&hw->OwnHold);
    hw->Raw = rawCopy;
    hw->Translated = cookedCopy;
    hw->Pdo = pdo;
    hw->Fdo = fdo;
    hw->Next = next;
    queryBusInterface(hw);
    a->Hardware = hw;
    *resources = partialList(hw->Translated);
    DbgPrint("wkndis6: PCI adapter, %lu descriptors from %s, bus interface %s\n",
        (ULONG)partialList(hw->Translated)->Count, source, hw->HaveBus ? "kept" : "absent");
    return WKN6_STATUS_SUCCESS;
}

/* After HaltHandlerEx (or a failed initialize), before the lower halt
 * returns: what the miniport left and the bounce pages, then the native map
 * registers, after the shared memory they stand under (record 0119, section
 * 4.10). */
static VOID hw9xLowClose(WK6_ADAPTER *a);

static VOID releaseHardware(WK6_ADAPTER *a)
{
    WK6_HARDWARE *hw = a->Hardware;
    orphanSharedAsync(hw);       /* record 0149 */
    hw9xLowClose(a);
    retireInterrupts(hw);
    if (closeDma(NULL, hw))
        DbgPrint("wkndis6: NdisMDeregisterScatterGatherDma after the halt, for the miniport\n");
    abandonRawLists(hw);
    if (hw->HaveBus) {
        if (hw->Bus.InterfaceDereference) hw->Bus.InterfaceDereference(hw->Bus.Context);
        ObDereferenceObject(hw->Pdo);
        hw->HaveBus = FALSE;
    }
    while (hw->Shared) {
        WK6_SHARED *left = hw->Shared;
        hw->Shared = left->Next;
        DbgPrint("wkndis6: NdisMFreeSharedMemory of %lu bytes after the halt, for the miniport\n", left->Bytes);
        hw9xGiveBackShared(a, left);
        ExFreePool(left);
    }
    hw9xBounceRelease(a, hw);
    if (hw->MapRegisters && lowerFreeMaps) lowerFreeMaps(a->Lower);
    hw->MapRegisters = FALSE;
    ExFreePool(hw->Raw);
    ExFreePool(hw->Translated);
    a->Hardware = NULL;
    ExFreePool(hw);
}

/* ------------------------------------------------------------ shared memory */

/* The 98 family's NDIS.VXD takes shared memory from VMM's contiguous heap of
 * low locked memory (HeapAllocateEx with HEAPCONTIG and HEAPLOCKEDLOW, the
 * Windows 98 DDK's vmm.h), which refuses the megabyte-sized blocks an NDIS 6
 * miniport asks for, and smaller ones once low memory is taken. Where the
 * native allocation refuses a block, requests up to 32 KB take slices
 * from 64 KB chunks (wknchunk.h, record 0129). Larger requests keep their
 * own block. This takes a fresh chunk or block from NTKERN below 4 GB
 * at PASSIVE_LEVEL, with its physical address from MmGetPhysicalAddress. */
static BOOLEAN hw9xOwnShared(ULONG bytes, PVOID *address, PHYSICAL_ADDRESS *physical)
{
    PHYSICAL_ADDRESS highest;
    PVOID block;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return FALSE;
    highest.QuadPart = (LONGLONG)WK6_9X_LIMIT_32;
    block = MmAllocateContiguousMemory(bytes, highest);
    if (!block) return FALSE;
    *address = block;
    *physical = MmGetPhysicalAddress(block);
    return TRUE;
}

/* Record 0129: while MiniportInitializeEx runs, the miniport's blocks, the
 * bounce pages and the layer's own contiguous blocks skip the pages below
 * 1 MB (wknlowhold.h); the holds close as soon as it returns, and again,
 * harmlessly, at the release of the hardware state. */
static VOID WK6_API hw9xOwnAllocate(PVOID unused, ULONG bytes, BOOLEAN cached, PVOID *address,
    PHYSICAL_ADDRESS *physical)
{
    (void)unused;
    (void)cached;
    if (!hw9xOwnShared(bytes, address, physical)) {
        *address = NULL;
        physical->QuadPart = 0;
    }
}

static VOID WK6_API hw9xOwnFree(PVOID unused, ULONG bytes, BOOLEAN cached, PVOID address,
    PHYSICAL_ADDRESS physical)
{
    (void)unused;
    (void)bytes;
    (void)cached;
    (void)physical;
    MmFreeContiguousMemory(address);
}

static VOID hw9xLowClose(WK6_ADAPTER *a)
{
    WK6_HARDWARE *hw = a->Hardware;
    WKN_LOW_REPORT report, own;
    BOOLEAN shared, contiguous;
    if (!hw) return;
    shared = WknLowClose(&hw->LowHold, (WKN_LOW_FREE)lowerFreeShared, a->Lower, &report);
    contiguous = WknLowClose(&hw->OwnHold, hw9xOwnFree, NULL, &own);
    if (shared && (report.Calls || report.Held)) {
        DbgPrint("wkndis6: shared blocks below 1 MB held back %u\n", report.Held);
        DbgPrint("wkndis6: shared blocks below 1 MB given %u\n", report.Given);
        if (report.HighSeen)
            DbgPrint("wkndis6: first shared block at or above 1 MB %08lx\n", report.FirstHigh);
    }
    if (contiguous && own.Held)
        DbgPrint("wkndis6: contiguous blocks below 1 MB held back %u\n", own.Held);
}

/* A listed block back where it came from. */
static VOID hw9xGiveBackShared(WK6_ADAPTER *a, WK6_SHARED *block)
{
    if (block->Chunk) {
        WK6_HARDWARE *hw = a->Hardware;
        WKN_CHUNK *empty;
        KIRQL old;
        KeAcquireSpinLock(&hw->SharedLock, &old);
        empty = WknChunkRelease(&hw->OwnPool, block->Chunk, block->Pages);
        KeReleaseSpinLock(&hw->SharedLock, old);
        /* The empty chunk goes with the last slice's cached flag, which
         * hw9xOwnFree ignores, as WKN51R always has. */
        if (empty) WknChunkFree(empty, hw9xOwnFree, block->Cached);
    } else if (block->Own) MmFreeContiguousMemory(block->Address);
    else lowerFreeShared(a->Lower, block->Bytes, block->Cached, block->Address, block->Physical);
}

/* Under a registration and the native map registers; each block listed with
 * the size and caching it was allocated with. NULL, or the refusal. */
static const char *hw9xAllocateShared(WK6_ADAPTER *a, WK6_HARDWARE *hw, ULONG bytes, BOOLEAN cached,
    PVOID *address, PHYSICAL_ADDRESS *physical)
{
    WK6_SHARED *block;
    KIRQL old;
    if (!hw->MapRegisters) return "no native DMA set-up";
    if (!bytes) return "no size";
    block = ExAllocatePoolWithTag(NonPagedPool, sizeof(*block), HW_TAG);
    if (!block) return "no pool";
    block->Own = FALSE;
    block->Chunk = NULL;
    WknLowAllocate(&hw->LowHold, (WKN_LOW_ALLOCATE)lowerAllocateShared, (WKN_LOW_FREE)lowerFreeShared,
                   a->Lower, bytes, cached, address, physical);
    if (!*address) {
        physical->QuadPart = 0;
        if (bytes && bytes <= WKN_CHUNK_SLICE_MAX)
            WknChunkSlice(&hw->OwnPool, &hw->SharedLock, &hw->OwnHold, hw9xOwnAllocate, hw9xOwnFree,
                          HW_TAG, bytes, cached, &block->Chunk, &block->Pages, address, physical);
        else
            WknLowAllocate(&hw->OwnHold, hw9xOwnAllocate, hw9xOwnFree, NULL, bytes, cached, address, physical);
        block->Own = (BOOLEAN)(*address != NULL);
        if (!block->Own) {
            ExFreePool(block);
            *address = NULL;
            physical->QuadPart = 0;
            return "the native allocation failed";
        }
    }
    block->Address = *address;
    block->Physical = *physical;
    block->Bytes = bytes;
    block->Cached = cached;
    if ((ULONGLONG)physical->QuadPart > WK6_9X_LIMIT_32 - (bytes - 1)) {
        const char *why = block->Own ? "the contiguous allocation lies past 4 GB" :
            "the native allocation lies past 4 GB";
        hw9xGiveBackShared(a, block);
        ExFreePool(block);
        *address = NULL;
        physical->QuadPart = 0;
        return why;
    }
    KeAcquireSpinLock(&hw->SharedLock, &old);
    block->Next = hw->Shared;
    hw->Shared = block;
    KeReleaseSpinLock(&hw->SharedLock, old);
    return NULL;
}

/* A block this adapter holds goes back with its own size, caching and
 * physical address; anything else is not passed down. */
static VOID hw9xFreeShared(WK6_ADAPTER *a, WK6_HARDWARE *hw, ULONG bytes, PVOID address)
{
    WK6_SHARED **link, *found = NULL;
    KIRQL old;
    KeAcquireSpinLock(&hw->SharedLock, &old);
    for (link = &hw->Shared; *link; link = &(*link)->Next)
        if ((*link)->Address == address) {
            found = *link;
            *link = found->Next;
            break;
        }
    KeReleaseSpinLock(&hw->SharedLock, old);
    if (found) {
        if (found->Bytes != bytes && traceable())
            DbgPrint("wkndis6: NdisMFreeSharedMemory of %lu bytes frees the %lu allocated\n", bytes, found->Bytes);
        hw9xGiveBackShared(a, found);
        ExFreePool(found);
    } else if (traceable()) {
        DbgPrint("wkndis6: NdisMFreeSharedMemory of %lu bytes ignored: not allocated here\n", bytes);
    }
}

/* ------------------------------------------------------------ bus data */

/* Where the PDO answers no standard bus interface: the native slot names,
 * configuration space only; the native NDIS 5.0 ignores the slot number. */
static WKN6_U32 hw9xSlotData(WK6_ADAPTER *a, WKN6_U32 space, WKN6_U32 offset, PVOID data,
    WKN6_U32 length, int write)
{
    HW_SLOT_DATA slot = write ? lowerWriteSlot : lowerReadSlot;
    if (space != PCI_WHICHSPACE_CONFIG || !slot) return 0;
    return slot(a->Lower, 0, offset, data, length);
}

/* ------------------------------------------------------------ the bounce pages */

/* Record 0119, section 4.10, question 933: no DMA provider of the 98 family
 * is trusted. Each scatter-gather list is built over the hardware's own
 * pages of native shared memory, whose physical addresses the native
 * NdisMAllocateSharedMemory gives, and the NET_BUFFER's bytes are copied
 * into them (from the device's side, back out at the free). One element per
 * page, every page below 4 GB. */
#define WK6_9X_BOUNCE_MIN 64             /* pages: at least, and twice the largest list */
#define WK6_9X_BOUNCE_MAX 512
#define WK6_9X_BOUNCE_SIGNATURE 0x4239574BUL

typedef struct WK6_BOUNCE {
    KSPIN_LOCK Lock;
    ULONG Pages, Free, PerList;
    ULONG Out;                           /* pages in lists, and the release's own hold */
    BOOLEAN Closed;                      /* released: pages coming back are not reused */
    PHYSICAL_ADDRESS *Physical;
    PVOID *Address;
    ULONG *Stack;                        /* the free pages' indexes, Free of them */
    struct WK6_BOUNCE_LIST *Lists;       /* the lists handed out, not yet freed */
} WK6_BOUNCE;

typedef struct WK6_BOUNCE_LIST {
    struct WK6_BOUNCE_LIST *Next;
    WKN6_U32 Signature;
    WK6_DMA *Dma;
    WK6_BOUNCE *Pool;
    ULONG Length;                        /* bytes from the start of CurrentMdl */
    ULONG Pages;                         /* private count of pages taken */
    BOOLEAN Write;                       /* toward the device: not copied back at the free */
    ULONG *Index;                        /* each element's page, after the elements */
    SCATTER_GATHER_LIST List;            /* last: its elements follow */
} WK6_BOUNCE_LIST;

static ULONG dmaRefs(WK6_DMA *dma, ULONG increment);

/* The pages the pool holds, given back to the native NDIS (PASSIVE_LEVEL). */
static VOID hw9xBounceGiveBack(WK6_ADAPTER *a, WK6_BOUNCE *pool, const ULONG *index, ULONG count)
{
    ULONG i;
    for (i = 0; i < count; ++i)
        lowerFreeShared(a->Lower, PAGE_SIZE, TRUE, pool->Address[index[i]], pool->Physical[index[i]]);
}

/* At the first registration of the hardware: the pool, sized for twice the
 * largest list and at least WK6_9X_BOUNCE_MIN pages; a native allocation
 * that fails ends the filling, and fewer pages than one list refuse it. */
static const char *hw9xBounceCreate(WK6_ADAPTER *a, WK6_HARDWARE *hw, ULONG perList)
{
    WK6_BOUNCE *pool;
    ULONG want = perList * 2, i, head = (sizeof(WK6_BOUNCE) + 7) & ~7UL;
    if (!lowerAllocateShared || !lowerFreeShared) return "no native NdisMAllocateSharedMemory";
    if (want < WK6_9X_BOUNCE_MIN) want = WK6_9X_BOUNCE_MIN;
    if (want > WK6_9X_BOUNCE_MAX) want = perList > WK6_9X_BOUNCE_MAX ? perList : WK6_9X_BOUNCE_MAX;
    pool = ExAllocatePoolWithTag(NonPagedPool,
        head + want * (sizeof(PHYSICAL_ADDRESS) + sizeof(PVOID) + sizeof(ULONG)), HW_TAG);
    if (!pool) return "no pool for the bounce pages";
    hwZero(pool, sizeof(*pool));
    KeInitializeSpinLock(&pool->Lock);
    pool->Physical = (PHYSICAL_ADDRESS *)((PUCHAR)pool + head);
    pool->Address = (PVOID *)(pool->Physical + want);
    pool->Stack = (ULONG *)(pool->Address + want);
    pool->PerList = perList;
    for (i = 0; i < want; ++i) {
        PVOID va = NULL;
        PHYSICAL_ADDRESS pa;
        pa.QuadPart = 0;
        WknLowAllocate(&hw->LowHold, (WKN_LOW_ALLOCATE)lowerAllocateShared, (WKN_LOW_FREE)lowerFreeShared,
                       a->Lower, PAGE_SIZE, TRUE, &va, &pa);
        if (!va) break;
        if ((ULONGLONG)pa.QuadPart > WK6_9X_LIMIT_32 - (PAGE_SIZE - 1)) {
            lowerFreeShared(a->Lower, PAGE_SIZE, TRUE, va, pa);
            break;
        }
        pool->Address[i] = va;
        pool->Physical[i] = pa;
        pool->Stack[i] = i;
        pool->Pages = pool->Free = i + 1;
    }
    if (pool->Pages < perList) {
        hw9xBounceGiveBack(a, pool, pool->Stack, pool->Pages);
        ExFreePool(pool);
        return "the native shared memory gave too few bounce pages";
    }
    hw->Bounce = pool;
    DbgPrint("wkndis6: scatter-gather DMA through %lu bounce pages of native shared memory\n", pool->Pages);
    return NULL;
}

/* After the halt (PASSIVE_LEVEL), before the native map registers go: the
 * free pages back to the native NDIS. Pages still in lists (the miniport
 * broke the halt contract) are not given back; nothing of the layer runs on
 * them asynchronously (the handler is called inside the allocation), so the
 * pool ends with the last list the miniport frees, if it ever does. */
static VOID hw9xBounceRelease(WK6_ADAPTER *a, WK6_HARDWARE *hw)
{
    WK6_BOUNCE *pool = hw->Bounce;
    ULONG count, out;
    KIRQL old;
    BOOLEAN end;
    if (!pool) return;
    hw->Bounce = NULL;
    KeAcquireSpinLock(&pool->Lock, &old);
    pool->Closed = TRUE;
    count = pool->Free;
    pool->Free = 0;
    ++pool->Out;                         /* the release's hold, while it reads the stack */
    KeReleaseSpinLock(&pool->Lock, old);
    hw9xBounceGiveBack(a, pool, pool->Stack, count);
    KeAcquireSpinLock(&pool->Lock, &old);
    out = --pool->Out;
    end = !out;
    KeReleaseSpinLock(&pool->Lock, old);
    if (end) {
        ExFreePool(pool);
    } else {
        DbgPrint("wkndis6: %lu bounce pages still in scatter-gather lists after the halt are not given back\n", out);
    }
}

/* The MDL's bytes, mapped as the copy paths of the route map them. */
static PUCHAR hw9xMdlBytes(PMDL m)
{
    if (m->MdlFlags & (MDL_MAPPED_TO_SYSTEM_VA | MDL_SOURCE_IS_NONPAGED_POOL)) return m->MappedSystemVa;
    if (m->MdlFlags & (MDL_PAGES_LOCKED | MDL_PARTIAL)) return MmMapLockedPages(m, KernelMode);
    return NULL;
}

/* The list's bytes between the MDL chain from the start of CurrentMdl and
 * its pages, in (toPages) or out; FALSE where the chain is short or an MDL
 * has no mapping. */
static BOOLEAN hw9xBounceCopy(WK6_BOUNCE_LIST *l, WKN6_NET_BUFFER *nb, BOOLEAN toPages)
{
    PMDL m;
    ULONG done = 0;
    for (m = (PMDL)nb->CurrentMdl; m && done < l->Length; m = m->Next) {
        ULONG bytes = MmGetMdlByteCount(m), at = 0;
        PUCHAR data;
        if (!bytes) continue;
        data = hw9xMdlBytes(m);
        if (!data) return FALSE;
        if (bytes > l->Length - done) bytes = l->Length - done;
        while (at < bytes) {
            ULONG page = (done + at) / PAGE_SIZE, offset = (done + at) % PAGE_SIZE;
            ULONG run = PAGE_SIZE - offset;
            PUCHAR mapped = (PUCHAR)l->Pool->Address[l->Index[page]] + offset;
            if (run > bytes - at) run = bytes - at;
            if (toPages) hw9xCopy(mapped, data + at, run);
            else hw9xCopy(data + at, mapped, run);
            at += run;
        }
        done += bytes;
    }
    return done == l->Length;
}

/* Retire a claim. A NULL index keeps abandoned pages out of circulation. */
static VOID hw9xBounceReturn(WK6_BOUNCE *pool, const ULONG *index, ULONG pages)
{
    ULONG i;
    KIRQL old;
    BOOLEAN end;
    KeAcquireSpinLock(&pool->Lock, &old);
    if (index && !pool->Closed)
        for (i = 0; i < pages; ++i) pool->Stack[pool->Free++] = index[i];
    pool->Out -= pages;
    end = pool->Closed && !pool->Out;
    KeReleaseSpinLock(&pool->Lock, old);
    if (end) ExFreePool(pool);
}

static BOOLEAN hw9xBounceTake(WK6_BOUNCE *pool, ULONG *index, ULONG pages)
{
    ULONG i;
    KIRQL old;
    KeAcquireSpinLock(&pool->Lock, &old);
    if (pool->Closed || pool->Free < pages) {
        KeReleaseSpinLock(&pool->Lock, old);
        return FALSE;
    }
    for (i = 0; i < pages; ++i) index[i] = pool->Stack[--pool->Free];
    pool->Out += pages;
    KeReleaseSpinLock(&pool->Lock, old);
    return TRUE;
}

/* NdisMAllocateNetBufferSGList on the 98 family: the pages taken, the bytes
 * copied in (either direction), the list handed to the miniport's handler at
 * DISPATCH_LEVEL before the call returns. NDIS_STATUS_RESOURCES, nothing
 * held, where the pool has too few free pages or the bytes cannot be read;
 * the miniport may send again. */
static WKN6_STATUS hw9xBounceAllocate(WK6_DMA *dma, WKN6_NET_BUFFER *nb, PVOID context, BOOLEAN write)
{
    WK6_BOUNCE *pool = dma->Bounce;
    WK6_BOUNCE_LIST *l;
    ULONG length, pages, i;
    KIRQL old;
    /* No bytes: no list (a list of no pages would hold no page of the pool,
     * and so not keep the pool alive while it is out). */
    if (!pool || !nb->DataLength || ExInterlockedAddUlong(&dma->Closed, 0, &dma->RefsLock) ||
            nb->CurrentMdlOffset > (WKN6_U32)~0UL - nb->DataLength ||
            nb->CurrentMdlOffset + nb->DataLength > dma->Maximum)
        return WKN6_STATUS_RESOURCES;
    /* Section 3.6: from the start of CurrentMdl, the miniport skipping the
     * offset, as on the other routes. */
    length = nb->CurrentMdlOffset + nb->DataLength;
    pages = (length + PAGE_SIZE - 1) / PAGE_SIZE;
    l = ExAllocatePoolWithTag(NonPagedPool, FIELD_OFFSET(WK6_BOUNCE_LIST, List.Elements) +
        pages * (sizeof(SCATTER_GATHER_ELEMENT) + sizeof(ULONG)), HW_TAG);
    if (!l) return WKN6_STATUS_RESOURCES;
    l->Index = (ULONG *)&l->List.Elements[pages];
    if (!hw9xBounceTake(pool, l->Index, pages)) {
        ExFreePool(l);
        if (traceable()) DbgPrint("wkndis6: no free bounce pages for a scatter-gather list of %lu bytes\n", length);
        return WKN6_STATUS_RESOURCES;
    }
    l->Signature = WK6_9X_BOUNCE_SIGNATURE;
    l->Dma = dma;
    l->Pool = pool;
    l->Length = length;
    l->Pages = pages;
    /* A send the layer built is never copied back, whatever the direction
     * flag says: a miniport may complete the send, and with it free the
     * NET_BUFFER and its bytes, before it frees the list. */
    l->Write = (BOOLEAN)(write || (ULONG)(ULONG_PTR)nb->NdisReserved[1] == WK6_NB_LAYER_SEND);
    l->List.NumberOfElements = pages;
    l->List.Reserved = 0;
    for (i = 0; i < pages; ++i) {
        l->List.Elements[i].Address = pool->Physical[l->Index[i]];
        l->List.Elements[i].Length = i + 1 < pages ? PAGE_SIZE : length - i * PAGE_SIZE;
        l->List.Elements[i].Reserved = 0;
    }
    /* The bytes go in whatever the direction says: a miniport that sends
     * with the flag clear still sends what its NET_BUFFER holds. */
    if (!hw9xBounceCopy(l, nb, TRUE)) {
        hw9xBounceReturn(pool, l->Index, pages);
        ExFreePool(l);
        if (traceable()) DbgPrint("wkndis6: a NET_BUFFER's bytes could not be read for its scatter-gather list\n");
        return WKN6_STATUS_RESOURCES;
    }
    /* Listed, so that a free finds it by its address before reading it. */
    KeAcquireSpinLock(&pool->Lock, &old);
    l->Next = pool->Lists;
    pool->Lists = l;
    KeReleaseSpinLock(&pool->Lock, old);
    /* The list's reference on the DMA record, dropped at its free. */
    dmaRefs(dma, 1);
    nb->NdisReserved[0] = (PVOID)((ULONG_PTR)dma | (write ? 1 : 0));
    KeRaiseIrql(DISPATCH_LEVEL, &old);
    dma->Process(dma->Fdo, NULL, &l->List, context);
    KeLowerIrql(old);
    return WKN6_STATUS_SUCCESS;
}

/* NdisMFreeNetBufferSGList on the 98 family: a list of this record only,
 * found among the pool's lists by its address before anything of it is
 * read; the device's bytes copied back out where it wrote them, then the
 * pages returned. */
static VOID hw9xBounceFree(WK6_DMA *dma, PSCATTER_GATHER_LIST list, WKN6_NET_BUFFER *nb)
{
    WK6_BOUNCE *pool = dma->Bounce;
    WK6_BOUNCE_LIST **link, *l = NULL;
    KIRQL old;
    if (pool) {
        KeAcquireSpinLock(&pool->Lock, &old);
        for (link = &pool->Lists; *link; link = &(*link)->Next)
            if (&(*link)->List == list && (*link)->Dma == dma) {
                l = *link;
                *link = l->Next;
                break;
            }
        KeReleaseSpinLock(&pool->Lock, old);
    }
    if (!l || l->Signature != WK6_9X_BOUNCE_SIGNATURE) {
        if (traceable()) DbgPrint("wkndis6: NdisMFreeNetBufferSGList of a list not allocated here ignored\n");
        return;
    }
    if (!l->Write && nb && !hw9xBounceCopy(l, nb, FALSE) && traceable())
        DbgPrint("wkndis6: a scatter-gather list's bytes could not be copied back to its NET_BUFFER\n");
    l->Signature = 0;
    hw9xBounceReturn(l->Pool, l->Index, l->Pages);
    ExFreePool(l);
    dmaRefs(dma, (ULONG)-1);
}

/* Raw mappings remember the exact mapped spans and page indexes, without
 * needing to read or reconstruct the caller's MDL chain at free. */
typedef struct WK6_RAW_SPAN {
    PUCHAR Address;
    ULONG Bytes;
} WK6_RAW_SPAN;

typedef struct WK6_RAW_BOUNCE {
    WK6_BOUNCE *Pool;
    ULONG Pages, Count;
    ULONG *Index;
    WK6_RAW_SPAN Spans[1];
} WK6_RAW_BOUNCE;

static VOID hw9xRawCopy(WK6_RAW_BOUNCE *bounce, BOOLEAN toDevice)
{
    ULONG i, done = 0;
    for (i = 0; i < bounce->Count; ++i) {
        WK6_RAW_SPAN *span = &bounce->Spans[i];
        ULONG at = 0;
        while (at < span->Bytes) {
            ULONG offset = done % PAGE_SIZE;
            ULONG run = PAGE_SIZE - offset;
            PUCHAR page = (PUCHAR)bounce->Pool->Address[bounce->Index[done / PAGE_SIZE]] + offset;
            if (run > span->Bytes - at) run = span->Bytes - at;
            if (toDevice) hw9xCopy(page, span->Address + at, run);
            else hw9xCopy(span->Address + at, page, run);
            done += run;
            at += run;
        }
    }
}

static WKN6_STATUS hw9xRawBuild(WK6_RAW_SG *raw, WK6_RAW_SG_PARAMETERS *p, ULONG offset, ULONG count)
{
    WK6_BOUNCE *pool = raw->Dma->Bounce;
    WK6_RAW_BOUNCE *bounce;
    ULONG pages = (p->Length - 1) / PAGE_SIZE + 1, i, left = p->Length;
    ULONG needed = (ULONG)(FIELD_OFFSET(SCATTER_GATHER_LIST, Elements) + pages * sizeof(SCATTER_GATHER_ELEMENT));
    ULONGLONG bytes = FIELD_OFFSET(WK6_RAW_BOUNCE, Spans) +
        (ULONGLONG)count * sizeof(WK6_RAW_SPAN) + pages * sizeof(ULONG);
    PMDL mdl = p->Mdl;

    p->ScatterGatherListBufferSizeNeeded = needed;
    if (p->ScatterGatherListBufferSize < needed) return WKN6_STATUS_BUFFER_TOO_SHORT;
    if (!pool || pages > pool->PerList || bytes > 0xffffffffUL) return WKN6_STATUS_RESOURCES;
    bounce = ExAllocatePoolWithTag(NonPagedPool, (ULONG)bytes, HW_TAG);
    if (!bounce) return WKN6_STATUS_RESOURCES;
    bounce->Pool = pool;
    bounce->Pages = pages;
    bounce->Count = count;
    bounce->Index = (ULONG *)(bounce->Spans + count);
    for (i = 0; i < count; ++i, mdl = mdl->Next) {
        ULONG run = MmGetMdlByteCount(mdl) - offset;
        PUCHAR mapped = hw9xMdlBytes(mdl);
        if (run > left) run = left;
        if (!mapped || (ULONG_PTR)mapped > ~(ULONG_PTR)0 - offset - (run - 1)) {
            ExFreePool(bounce);
            return WKN6_STATUS_RESOURCES;
        }
        bounce->Spans[i].Address = mapped + offset;
        bounce->Spans[i].Bytes = run;
        offset = 0;
        left -= run;
    }
    if (!hw9xBounceTake(pool, bounce->Index, pages)) {
        ExFreePool(bounce);
        return WKN6_STATUS_RESOURCES;
    }
    raw->Bounce = bounce;
    raw->Buffer->NumberOfElements = pages;
    raw->Buffer->Reserved = 0;
    for (i = 0; i < pages; ++i) {
        SCATTER_GATHER_ELEMENT *element = &raw->Buffer->Elements[i];
        element->Address = pool->Physical[bounce->Index[i]];
        element->Length = i + 1 < pages ? PAGE_SIZE : p->Length - i * PAGE_SIZE;
        element->Reserved = 0;
    }
    /* Preserve bytes the device might leave untouched on a partial write. */
    hw9xRawCopy(bounce, TRUE);
    return WKN6_STATUS_SUCCESS;
}

static VOID hw9xRawAbandon(WK6_RAW_SG *raw)
{
    WK6_RAW_BOUNCE *bounce = raw->Bounce;
    hw9xBounceReturn(bounce->Pool, NULL, bounce->Pages);
    ExFreePool(bounce);
}

static VOID hw9xRawPut(WK6_RAW_SG *raw)
{
    WK6_RAW_BOUNCE *bounce = raw->Bounce;
    if (!raw->Write) hw9xRawCopy(bounce, FALSE);
    hw9xBounceReturn(bounce->Pool, bounce->Index, bounce->Pages);
    ExFreePool(bounce);
}

/* Record 0119, section 4.10, at the scatter-gather registration: the native
 * map registers the native NDIS 5.0 asks for before NdisMAllocateSharedMemory,
 * then the hardware's bounce pool (once), sized for the miniport's maximum
 * mapping; the list size for one element per page. */
static WKN6_STATUS hw9xRegisterDma(WK6_ADAPTER *a, WK6_HARDWARE *hw, WK6_DMA *dma, ULONG maximum,
    ULONG *size, const char **why)
{
    ULONG perList = (ULONG)(((ULONGLONG)maximum + PAGE_SIZE - 1) / PAGE_SIZE);
    WKN_STATUS status;
    BOOLEAN mapsHere = FALSE;
    if (!hw->Bounce && perList > WK6_9X_BOUNCE_MAX) {
        *why = "the maximum mapping is larger than the bounce pool";
        return WKN6_STATUS_RESOURCES;
    }
    if (!hw->MapRegisters) {
        if (!lowerAllocateMaps || !lowerFreeMaps) {
            *why = "no native NdisMAllocateMapRegisters and NdisMFreeMapRegisters";
            return WKN6_STATUS_NOT_SUPPORTED;
        }
        status = lowerAllocateMaps(a->Lower, 0, WK6_9X_DMA_32BITS, 1, maximum);
        if (status != WKN6_STATUS_SUCCESS) {
            *why = "the native map registers were not allocated";
            return (WKN6_STATUS)status;
        }
        hw->MapRegisters = TRUE;
        mapsHere = TRUE;
    }
    if (!hw->Bounce) {
        *why = hw9xBounceCreate(a, hw, perList);
        if (*why) {
            /* The native map registers this registration took go back with
             * it, so a later registration asks for its own maximum. */
            if (mapsHere) {
                lowerFreeMaps(a->Lower);
                hw->MapRegisters = FALSE;
            }
            return WKN6_STATUS_RESOURCES;
        }
    } else if (hw->Bounce->PerList < perList) {
        *why = "the bounce pool is smaller than the new maximum mapping";
        return WKN6_STATUS_NOT_SUPPORTED;
    }
    dma->Bounce = hw->Bounce;
    *size = (ULONG)(FIELD_OFFSET(SCATTER_GATHER_LIST, Elements) + perList * sizeof(SCATTER_GATHER_ELEMENT));
    return WKN6_STATUS_SUCCESS;
}
