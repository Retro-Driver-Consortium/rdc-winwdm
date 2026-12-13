/* PCI resources and hardware entry points (design record 0069).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkndishw.h"
#include "wknwpa.h"                     /* WKN_BUFFER_TOO_SHORT */

#define HW_TAG 0x48444E57UL
#define RESOURCE_CONFLICT 0xC001001EUL
#define PCI_SLOT_MASK 0xffUL
#define PCI_CONFIG_BYTES 256UL

/* WKN_PCI_PROVIDER requires the provider imports listed for integration.
 * The host test defines it and supplies those names through its fake kernel. */

typedef struct _WKN_HW_RANGE {
    WKN_HW_RESOURCE Resource;
    ULONGLONG Address;
    ULONG Length;
    PVOID Base;
    BOOLEAN Port, Mapped;
} WKN_HW_RANGE;

static void copyBytes(PVOID out, const VOID *in, ULONG length)
{
    PUCHAR dst = out;
    const UCHAR *src = in;
    while (length--) *dst++ = *src++;
}

/* Windows 2000 DDK: a device-specific descriptor, if present, is last
 * and its data follows the descriptor array. The start IRP supplies
 * trusted provider lists without a separate byte count. */
static ULONG fullSize(const CM_FULL_RESOURCE_DESCRIPTOR *full)
{
    const CM_PARTIAL_RESOURCE_LIST *part = &full->PartialResourceList;
    ULONG size = FIELD_OFFSET(CM_FULL_RESOURCE_DESCRIPTOR, PartialResourceList.PartialDescriptors);
    ULONG count = part->Count;
    ULONG extra = 0;
    const CM_PARTIAL_RESOURCE_DESCRIPTOR *last;
    if (count > (0x7fffffffUL - size) / sizeof(*last)) return 0;
    size += count * sizeof(*last);
    if (count) {
        last = &part->PartialDescriptors[count - 1];
        if (last->Type == CmResourceTypeDeviceSpecific) extra = last->u.DeviceSpecificData.DataSize;
    }
    if (extra > 0x7fffffffUL - size) return 0;
    return size + extra;
}

static NTSTATUS copyList(PCM_RESOURCE_LIST source, PCM_RESOURCE_LIST *out)
{
    ULONG size = FIELD_OFFSET(CM_RESOURCE_LIST, List), i, bytes;
    if (!source) return STATUS_SUCCESS;
    for (i = 0; i < source->Count; ++i) {
        bytes = fullSize((const CM_FULL_RESOURCE_DESCRIPTOR *)((const UCHAR *)source + size));
        if (!bytes || bytes > 0x7fffffffUL - size) return STATUS_INVALID_PARAMETER;
        size += bytes;
    }
    *out = ExAllocatePoolWithTag(NonPagedPool, size, HW_TAG);
    if (!*out) return STATUS_INSUFFICIENT_RESOURCES;
    copyBytes(*out, source, size);
    return STATUS_SUCCESS;
}

NTSTATUS WkNdisCaptureHardware(WKN_ADAPTER *a, PCM_RESOURCE_LIST raw, PCM_RESOURCE_LIST translated)
{
    NTSTATUS status;
    status = copyList(raw, &a->RawResources);
    if (NT_SUCCESS(status)) status = copyList(translated, &a->TranslatedResources);
    if (!NT_SUCCESS(status)) {
        WkNdisReleaseHardware(a);
        return status;
    }
#ifdef WKN_PCI_PROVIDER
    /* The PDO supplies the Windows 2000 DDK PCI address as dev << 16 | fn.
     * HAL PCI_SLOT_NUMBER instead puts the function above the device bits. */
    if (a->RawResources && a->RawResources->Count && a->RawResources->List[0].InterfaceType == PCIBus) {
        ULONG bus, address, bytes;
        if (NT_SUCCESS(IoGetDeviceProperty(a->Pdo, DevicePropertyBusNumber, sizeof(bus), &bus, &bytes)) &&
            bytes == sizeof(bus) && bus <= 255 &&
            NT_SUCCESS(IoGetDeviceProperty(a->Pdo, DevicePropertyAddress, sizeof(address), &address, &bytes)) &&
            bytes == sizeof(address) && (address >> 16) < 32 && (address & 0xffff) < 8) {
            a->PciBus = bus;
            a->PciSlot = (address >> 16) | ((address & 7) << 5);
            a->PciLocationKnown = TRUE;
        }
    }
#ifdef WKN_PCI_TRACE
    /* The hang dump reads device registers only for the one device it knows. */
    a->PciId = 0;
    if (a->PciLocationKnown) {
        ULONG id = 0;
        if (HalGetBusDataByOffset(PCIConfiguration, a->PciBus, a->PciSlot, &id, 0, 4) == 4)   /* the 32-bit ID word */
            a->PciId = id;
    }
#endif
#endif
    return STATUS_SUCCESS;
}

static PCM_PARTIAL_RESOURCE_LIST rawPciList(WKN_ADAPTER *a)
{
    PCM_RESOURCE_LIST raw = a ? a->RawResources : NULL;
    if (!raw || !raw->Count || raw->List[0].InterfaceType != PCIBus) return NULL;
    return &raw->List[0].PartialResourceList;
}

/* Windows XP DDK: NDIS_RESOURCE_LIST is a CM_PARTIAL_RESOURCE_LIST.
 * ReactOS: both the query and the legacy assignment use the raw partial
 * list. The size-probe status here is the contract in record 0069. */
VOID NDISAPI NdisMQueryAdapterResources(WKN_STATUS *status, PVOID context, PVOID out, PUINT size)
{
    WKN_ADAPTER *a = WkNdisEnterHardware(context);
    PCM_RESOURCE_LIST raw = a ? a->RawResources : NULL;
    PCM_PARTIAL_RESOURCE_LIST part = raw && raw->Count ? &raw->List[0].PartialResourceList : NULL;
    UINT needed;
    *status = WKN_RESOURCES;
    if (part && size) {
        needed = fullSize(&raw->List[0]) -
            FIELD_OFFSET(CM_FULL_RESOURCE_DESCRIPTOR, PartialResourceList);
        *status = WKN_BUFFER_TOO_SHORT;
        if (out && *size >= needed) {
            copyBytes(out, part, needed);
            *status = WKN_SUCCESS;
        }
        *size = needed;
    }
    if (a) WkNdisLeaveHardware(a);
}

WKN_STATUS NDISAPI NdisMPciAssignResources(PVOID handle, ULONG slot, PVOID *out)
{
    WKN_ADAPTER *a = WkNdisEnterHardware(handle);
    PCM_PARTIAL_RESOURCE_LIST part = rawPciList(a);
    WKN_STATUS status = part ? WKN_SUCCESS : WKN_FAILURE;
    /* The XP DDK reserves SlotNumber for this entry point. */
    (void)slot;
    *out = part;
    if (a) {
        if (!a->RawResources) status = WKN_RESOURCES;  /* A USB adapter has no assigned list. */
        WkNdisLeaveHardware(a);
    }
    return status;
}

/* ReactOS: the first handle is the wrapper context; the miniport handle is
 * optional. For a PnP PCI adapter, the PDO owns the bus number. An override
 * cannot retarget config access to a function on another bus. */
VOID NDISAPI NdisOverrideBusNumber(PVOID context, PVOID handle, ULONG number)
{
    (void)context; (void)handle; (void)number;
}

#if defined(WKN_PCI_TRACE) && defined(WKN_PCI_PROVIDER)
/* The trace build's hang dump checks BAR 0 and reads the registers with no
 * hosted configuration write between (WkNdisPciDumpHardware); a write waits
 * for the dump's reads. Writers are admitted only at PASSIVE_LEVEL
 * (WkNdisEnterHardware refuses others), so the wait is a delay. */
static void pciWriteBegin(WKN_ADAPTER *a)
{
    KIRQL old;
    for (;;) {
        KeAcquireSpinLock(&a->Lock, &old);
        if (!a->PciDumping) {
            ++a->PciConfigWriters;
            KeReleaseSpinLock(&a->Lock, old);
            return;
        }
        KeReleaseSpinLock(&a->Lock, old);
        {
            LARGE_INTEGER delay;
            delay.QuadPart = -10000;
            KeDelayExecutionThread(KernelMode, FALSE, &delay);
        }
    }
}

static void pciWriteEnd(WKN_ADAPTER *a)
{
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    --a->PciConfigWriters;
    KeReleaseSpinLock(&a->Lock, old);
}
#else
#define pciWriteBegin(a) ((void)0)
#define pciWriteEnd(a) ((void)0)
#endif

static ULONG pciConfig(PVOID handle, ULONG slot, ULONG offset, PVOID buffer, ULONG length, BOOLEAN write)
{
#ifdef WKN_PCI_PROVIDER
    ULONG done = 0;
    USHORT vendor = 0xffff;
    WKN_ADAPTER *a;
    if (!buffer || !length || offset >= PCI_CONFIG_BYTES || (slot & ~PCI_SLOT_MASK)) return 0;
    a = WkNdisEnterHardware(handle);
    if (!a) return 0;
    if (a->PciLocationKnown && slot == a->PciSlot) {
        if (length > PCI_CONFIG_BYTES - offset) length = PCI_CONFIG_BYTES - offset;
        /* 0065: NT's PDO reads and the VMM's raw PCI access can differ on
         * an empty slot. Normalize the result using the HAL vendor word. */
        if (HalGetBusDataByOffset(PCIConfiguration, a->PciBus, slot, &vendor, 0, sizeof(vendor)) == sizeof(vendor)) {
            if (vendor != 0xffff) {
                if (write) {
                    pciWriteBegin(a);
                    done = HalSetBusDataByOffset(PCIConfiguration, a->PciBus, slot, buffer, offset, length);
                    pciWriteEnd(a);
                }
                else done = HalGetBusDataByOffset(PCIConfiguration, a->PciBus, slot, buffer, offset, length);
            } else if (!write && !offset && length >= sizeof(vendor)) {
                copyBytes(buffer, &vendor, sizeof(vendor));
                done = sizeof(vendor);
            }
        }
    }
    WkNdisLeaveHardware(a);
    return done;
#else
    (void)handle; (void)slot; (void)offset; (void)buffer; (void)length; (void)write;
    return 0;
#endif
}

ULONG NDISAPI NdisReadPciSlotInformation(PVOID h, ULONG slot, ULONG offset, PVOID buffer, ULONG length)
{ return pciConfig(h, slot, offset, buffer, length, FALSE); }

ULONG NDISAPI NdisWritePciSlotInformation(PVOID h, ULONG slot, ULONG offset, PVOID buffer, ULONG length)
{ return pciConfig(h, slot, offset, buffer, length, TRUE); }

ULONG NDISAPI NdisImmediateReadPciSlotInformation(PVOID h, ULONG slot, ULONG offset, PVOID buffer, ULONG length)
{ return pciConfig(h, slot, offset, buffer, length, FALSE); }

ULONG NDISAPI NdisImmediateWritePciSlotInformation(PVOID h, ULONG slot, ULONG offset, PVOID buffer, ULONG length)
{ return pciConfig(h, slot, offset, buffer, length, TRUE); }

static BOOLEAN contains(ULONGLONG base, ULONG size, ULONGLONG address, ULONG length)
{
    return length && length <= size && address >= base && address - base <= size - length;
}

#ifdef WKN_PCI_PROVIDER

/* XP DDK's i386 layout, including the wrapper's embedded KDPC and KEVENT. */
#if defined(_X86_) && !defined(WINWDM_QA_WKNDIS_NTDDK_H)
typedef char wknInterruptSize[sizeof(WKN_MINIPORT_INTERRUPT) == 80 ? 1 : -1];
typedef char wknInterruptMiniport[FIELD_OFFSET(WKN_MINIPORT_INTERRUPT, Miniport) == 52 ? 1 : -1];
typedef char wknInterruptDpcsCompleted[FIELD_OFFSET(WKN_MINIPORT_INTERRUPT, DpcsCompletedEvent) == 60 ? 1 : -1];
#endif

/* Windows DDK cm resource and ndis.h layouts. Reject a line the bus
 * did not assign, including a provider's failed translation (vector 0). */
static PCM_PARTIAL_RESOURCE_DESCRIPTOR interruptResource(WKN_ADAPTER *a, UINT vector, UINT level)
{
    PCM_PARTIAL_RESOURCE_LIST raw = rawPciList(a), cooked;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR r, t;
    ULONG i;
    if (!raw || !a->TranslatedResources || !a->TranslatedResources->Count) return NULL;
    cooked = &a->TranslatedResources->List[0].PartialResourceList;
    if (raw->Count != cooked->Count) return NULL;
    for (i = 0; i < raw->Count; ++i) {
        r = &raw->PartialDescriptors[i];
        if (r->Type != CmResourceTypeInterrupt || r->u.Interrupt.Vector != vector ||
            r->u.Interrupt.Level != level) continue;
        t = &cooked->PartialDescriptors[i];
        if (t->Type == CmResourceTypeInterrupt && t->u.Interrupt.Vector &&
            t->u.Interrupt.Level > DISPATCH_LEVEL && t->u.Interrupt.Level <= HIGH_LEVEL &&
            t->u.Interrupt.Affinity) return t;
    }
    return NULL;
}

static ULONG interruptDpcRefs(WKN_INTERRUPT *irq, ULONG increment)
{
    return ExInterlockedAddUlong(&irq->DpcRefs, increment, &irq->DpcRefsLock);
}

#ifdef WKN_PCI_TRACE
#include <stdarg.h>
BOOLEAN WkNdisPciTrace(WKN_ADAPTER *a)
{
    return rawPciList(a) != NULL;
}

/* A conversion of a trace format: what it reads (a pointer for %p and %s,
 * an unsigned long for an l modifier, else an unsigned int; every one of
 * them a 32-bit word on x86) and where the next text starts. The formats are
 * the host's own literals, only these conversions: flags 0 and -, a width,
 * l, and d i u x X c p s, and %% for a percent. */
enum { PCI_ARG_NONE, PCI_ARG_INT, PCI_ARG_LONG, PCI_ARG_POINTER };
typedef struct {
    const char *Start, *End;             /* the conversion, % to its letter */
    BOOLEAN Zero, Left, Long;
    ULONG Width;
    char Letter;
    int Kind;
} PCI_SPEC;

/* The next conversion at or after f, or NULL at the end of the format. */
static const char *pciSpec(const char *f, PCI_SPEC *c)
{
    for (; *f; ++f) {
        if (*f != '%') continue;
        if (f[1] == '%') { ++f; continue; }
        c->Start = f++;
        c->Zero = c->Left = c->Long = FALSE;
        c->Width = 0;
        for (; *f == '0' || *f == '-'; ++f) { if (*f == '0') c->Zero = TRUE; else c->Left = TRUE; }
        for (; *f >= '0' && *f <= '9'; ++f) if (c->Width < 64) c->Width = c->Width * 10 + (ULONG)(*f - '0');
        if (*f == 'l') { c->Long = TRUE; ++f; }
        c->Letter = *f;
        if (*f == 'p' || *f == 's') c->Kind = PCI_ARG_POINTER;
        else if (*f == 'd' || *f == 'i' || *f == 'u' || *f == 'x' || *f == 'X' || *f == 'c')
            c->Kind = c->Long ? PCI_ARG_LONG : PCI_ARG_INT;
        else c->Kind = PCI_ARG_NONE;     /* not one the host writes: the record is refused */
        if (*f) ++f;
        c->End = f;
        return c->Start;
    }
    return NULL;
}

/* The conversions of a format, or WKN_PCI_ARGS + 1 for one the ring cannot
 * keep (too many, or a conversion outside the set). */
static ULONG pciCount(const char *format)
{
    PCI_SPEC c;
    ULONG n = 0;
    const char *f = format;
    while (f && (f = pciSpec(f, &c)) != NULL) {
        if (c.Kind == PCI_ARG_NONE || ++n > WKN_PCI_ARGS) return WKN_PCI_ARGS + 1;
        f = c.End;
    }
    return n;
}

/* ARGS: the adapter first, as every line's first argument. The record takes
 * exactly the arguments its format names, each read as its conversion reads
 * it, and is published by its commit marker last. A format the ring cannot
 * keep is not recorded (the long lines are printed directly, WKN_PCI_PRINT). */
void WkNdisPciRecord(const char *format, ...)
{
    va_list ap;
    WKN_ADAPTER *a;
    WKN_PCI_EVENT *e;
    ULONG_PTR v[WKN_PCI_ARGS];
    ULONG count = pciCount(format), n;
    UINT index;
    PCI_SPEC c;
    const char *f = format;
    va_start(ap, format);
    a = va_arg(ap, WKN_ADAPTER *);
    if (count == 0 || count > WKN_PCI_ARGS) {
        va_end(ap);
        ExInterlockedAddUlong(&a->PciRingDropped, 1, &a->PciTraceLock);
        return;
    }
    v[0] = (ULONG_PTR)a;
    f = pciSpec(f, &c);
    for (n = 1; n < count; ++n) {
        f = pciSpec(c.End, &c);
        if (c.Kind == PCI_ARG_POINTER) v[n] = (ULONG_PTR)va_arg(ap, void *);
        else if (c.Kind == PCI_ARG_LONG) v[n] = (ULONG_PTR)va_arg(ap, unsigned long);
        else v[n] = (ULONG_PTR)va_arg(ap, unsigned int);
    }
    va_end(ap);
    (void)f;
    index = (UINT)ExInterlockedAddUlong(&a->PciRingNext, 1, &a->PciTraceLock);
    e = &a->PciRing[index % 256];
    /* A writer 256 records behind still in this slot keeps it; this record is dropped. */
    if (ExInterlockedAddUlong((PULONG)&e->Busy, 1, &a->PciTraceLock)) {
        ExInterlockedAddUlong((PULONG)&e->Busy, (ULONG)-1, &a->PciTraceLock);
        ExInterlockedAddUlong(&a->PciRingDropped, 1, &a->PciTraceLock);
        return;
    }
    /* Under the slot's guard: a writer that reserved this index and was held
     * while the ring went round finds a newer record committed here and
     * leaves it; its own, older, record is dropped. Newer is modulo 2^32, so
     * that it holds across the rollover of the index. */
    if (e->Committed && (int)(UINT)(e->Seq - index) > 0) {
        ExInterlockedAddUlong((PULONG)&e->Busy, (ULONG)-1, &a->PciTraceLock);
        ExInterlockedAddUlong(&a->PciRingDropped, 1, &a->PciTraceLock);
        return;
    }
    e->Committed = 0;
    e->Format = format;
    e->Count = count;
    for (n = 0; n < count; ++n) e->Value[n] = v[n];
    e->Seq = index;
    /* The interlocked operation orders the stores before it on x86. */
    ExInterlockedAddUlong((PULONG)&e->Committed, 1, &a->PciTraceLock);
    ExInterlockedAddUlong((PULONG)&e->Busy, (ULONG)-1, &a->PciTraceLock);
}

static ULONG pciPut(char *out, ULONG at, ULONG size, char ch)
{
    if (at + 1 < size) out[at] = ch;
    return at + 1;
}

/* One record as text, conversion by conversion, into out (NUL-terminated,
 * cut at size). Only DbgPrint("%s") prints it, so no conversion of the
 * format ever reads a value the record does not hold. */
ULONG WkNdisPciFormat(char *out, ULONG size, const char *format, const ULONG_PTR *value, ULONG count)
{
    PCI_SPEC c;
    const char *f = format, *next;
    ULONG at = 0, n = 0;
    static const char lower[] = "0123456789abcdef", upper[] = "0123456789ABCDEF";
    if (!size) return 0;
    for (;;) {
        next = pciSpec(f, &c);
        for (; *f && f != next; ++f) {
            if (*f == '%' && f[1] == '%') ++f;
            at = pciPut(out, at, size, *f);
        }
        if (!next) break;
        f = c.End;
        if (n >= count) { at = pciPut(out, at, size, '?'); continue; }
        {
            char digits[24];
            const char *text = digits;
            ULONG len = 0, i, pad;
            ULONG_PTR x = value[n++];
            if (c.Letter == 's') {
                text = x ? (const char *)x : "(null)";
                while (text[len] && len < 64) ++len;
            } else if (c.Letter == 'c') {
                digits[0] = (char)x;
                len = 1;
            } else {
                const char *set = c.Letter == 'X' ? upper : lower;
                ULONG base = (c.Letter == 'x' || c.Letter == 'X' || c.Letter == 'p') ? 16 : 10;
                BOOLEAN negative = FALSE;
                char rev[24];
                ULONG r = 0;
                if (c.Kind == PCI_ARG_INT) x = (unsigned int)x;
                if ((c.Letter == 'd' || c.Letter == 'i')) {
                    long s = c.Kind == PCI_ARG_INT ? (long)(int)(unsigned int)x : (long)x;
                    if (s < 0) { negative = TRUE; x = (ULONG_PTR)(-(s + 1)) + 1; }
                }
                if (c.Letter == 'p' && !c.Width) { c.Width = sizeof(PVOID) * 2; c.Zero = TRUE; }
                do { rev[r++] = set[x % base]; x /= base; } while (x && r < sizeof(rev));
                if (negative) digits[len++] = '-';
                while (r) digits[len++] = rev[--r];
            }
            pad = c.Width > len ? c.Width - len : 0;
            if (!c.Left) for (i = 0; i < pad; ++i) at = pciPut(out, at, size, (char)(c.Zero && c.Letter != 's' ? '0' : ' '));
            for (i = 0; i < len; ++i) at = pciPut(out, at, size, text[i]);
            if (c.Left) for (i = 0; i < pad; ++i) at = pciPut(out, at, size, ' ');
        }
    }
    out[at < size ? at : size - 1] = 0;
    return at;
}

/* The ring, oldest first. A slot whose commit marker is not this record's,
 * or is busy, is a record still being written or already overwritten: it is
 * counted, not printed. The marker is read before and after the copy. */
void WkNdisPciDump(WKN_ADAPTER *a)
{
    UINT next = (UINT)a->PciRingNext, n, k;
    ULONG skipped = 0, i;
    DbgPrint("wkndis pci %p: ring of the last 256 lines before the hang\n", a);
    for (k = 0; k < 256; ++k) {
        WKN_PCI_EVENT *e;
        ULONG_PTR value[WKN_PCI_ARGS];
        const char *format;
        ULONG count;
        char line[200];
        n = next - 256 + k;              /* modulo 2^32 */
        e = &a->PciRing[n % 256];
        if (e->Busy || !e->Committed || e->Seq != n) { ++skipped; continue; }
        format = e->Format;
        count = e->Count;
        if (count > WKN_PCI_ARGS) count = WKN_PCI_ARGS;
        for (i = 0; i < count; ++i) value[i] = e->Value[i];
        if (e->Busy || !e->Committed || e->Seq != n) { ++skipped; continue; }
        WkNdisPciFormat(line, sizeof(line), format, value, count);
        DbgPrint("%s", line);
    }
    DbgPrint("wkndis pci %p: ring end, %lu empty or incomplete, %lu dropped\n", a, skipped, a->PciRingDropped);
}
#endif

/* Called at DIRQL, where the adapter's ordinary spin lock is unsafe. A
 * reference covers the interval before the provider actually enters the DPC. */
static void queueInterruptDpc(WKN_INTERRUPT *irq)
{
    interruptDpcRefs(irq, 1);
    if (!KeInsertQueueDpc(&irq->Dpc, NULL, NULL)) interruptDpcRefs(irq, (ULONG)-1);
}

static VOID NTAPI interruptDpc(PKDPC dpc, PVOID context, PVOID arg1, PVOID arg2)
{
    WKN_ADAPTER *a = context;
    WKN_INTERRUPT *irq = &a->Interrupt;
    KIRQL old;
    (void)dpc; (void)arg1; (void)arg2;
    WKN_PCI_LOG(a, ("wkndis pci %p: interrupt DPC\n", a));
    KeAcquireSpinLock(&a->Lock, &old);
    if (!irq->Closed) WkNdisPostInterruptLocked(a);
    interruptDpcRefs(irq, (ULONG)-1);
    KeReleaseSpinLock(&a->Lock, old);
}

/* ReactOS: the ISR can run during initialize even for a private interrupt
 * with RequestIsr clear. Use the disable handler when no ISR was supplied.
 * Record 0069 latches a request made during initialize until it succeeds. */
static BOOLEAN NTAPI serviceInterrupt(PKINTERRUPT object, PVOID context)
{
    WKN_ADAPTER *a = context;
    WKN_INTERRUPT *irq = &a->Interrupt;
    WKN_CHARS *chars = &a->Driver->Chars;
    PVOID miniport = a->Block.MiniportAdapterContext;
    BOOLEAN recognized = FALSE, deferred = FALSE;
    (void)object;
    /* After the miniport's halt or failed initialize its handlers and context
     * may be gone; until the host's disconnect the line is not its own. */
    if (irq->MiniportGone) return FALSE;
    if (irq->RequestIsr || (irq->Initializing && chars->ISRHandler)) {
        ((WKN_ISR_HANDLER)chars->ISRHandler)(&recognized, &deferred, miniport);
    } else {
        ((WKN_INTERRUPT_HANDLER)chars->DisableInterruptHandler)(miniport);
        recognized = deferred = TRUE;
    }
#ifdef WKN_PCI_TRACE
    ++a->PciIsrCalls;                    /* serialized by the interrupt object */
    WKN_PCI_LOG(a, ("wkndis pci %p: ISR #%lu recognized=%u queue=%u latched=%u\n",
        a, a->PciIsrCalls, (UINT)recognized, (UINT)deferred, (UINT)(irq->Initializing || irq->Reconnecting)));
#endif
    if (deferred) {
        if (irq->Initializing || irq->Reconnecting) irq->Deferred = TRUE;
        else queueInterruptDpc(irq);
    }
    return recognized;
}

static BOOLEAN NTAPI initializeInterruptDone(PVOID context)
{
    WKN_INTERRUPT *irq = context;
    irq->Initializing = irq->Reconnecting = FALSE;
    if (irq->Deferred) {
        irq->Deferred = FALSE;
        queueInterruptDpc(irq);
    }
    return TRUE;
}

/* InitializeHandler has returned. From here on a connect is a reset worker's
 * and makes its own handoff (NdisMRegisterInterrupt), even while the adapter
 * is still INITIALIZING for its address read. A reconnect that lands between
 * the flag and the handoff below takes the reset path; the handoff then finds
 * the old object closing and does nothing, or runs again on the new one,
 * which is harmless. */
/* A surprise removal's retirement (wkndis.c doRetire), decided and done in
 * one step with the adapter's lock held by the caller and, while an interrupt
 * is connected, the provider's interrupt lock too: no ISR is then between its
 * entry and the publication of its deferred work, and none can start before
 * the sends have left the miniport's list. Interrupt work (a DPC reference, a
 * latched request, the loop's interrupt item queued or running) means no
 * retirement; so does a connection being closed. Lock order: the adapter's
 * lock, then the interrupt lock; no ISR-side path takes the adapter's lock. */
typedef struct {
    WKN_ADAPTER *Adapter;
    void (*Move)(WKN_ADAPTER *);
} RETIRE_STEP;

static BOOLEAN retireNow(WKN_ADAPTER *a, void (*move)(WKN_ADAPTER *))
{
    WKN_INTERRUPT *irq = &a->Interrupt;
    if (interruptDpcRefs(irq, 0) || irq->Deferred || irq->Item.Queued || irq->Running) return FALSE;
    move(a);
    return TRUE;
}

static BOOLEAN NTAPI retireSynchronized(PVOID context)
{
    RETIRE_STEP *step = context;
    return retireNow(step->Adapter, step->Move);
}

BOOLEAN WkNdisRetireLocked(WKN_ADAPTER *a, void (*move)(WKN_ADAPTER *))
{
    WKN_INTERRUPT *irq = &a->Interrupt;
    RETIRE_STEP step;
    if (irq->Closing) return FALSE;
    /* Not closing with the adapter's lock held: the object stays connected. */
    if (!irq->Object) return retireNow(a, move);
    step.Adapter = a;
    step.Move = move;
    return KeSynchronizeExecution(irq->Object, retireSynchronized, &step);
}

static BOOLEAN NTAPI markMiniportGone(PVOID context)
{
    ((WKN_INTERRUPT *)context)->MiniportGone = TRUE;
    return TRUE;
}

/* The miniport's halt or failed initialize has returned and it did not
 * deregister: from here the ISR does not enter it and the host's disconnect
 * writes none of its storage. Set with the interrupt lock held, so that an
 * ISR already in the miniport finishes first. Only the host runs now (the
 * loop gives no deferred work while HALTING), so the object is read without
 * the adapter lock: its first acquisition after this is the disconnect's. */
void WkNdisInterruptHalted(WKN_ADAPTER *a)
{
    WKN_INTERRUPT *irq = &a->Interrupt;
    PKINTERRUPT object = irq->Public && !irq->Closing ? irq->Object : NULL;
    if (object) KeSynchronizeExecution(object, markMiniportGone, irq);
    else irq->MiniportGone = TRUE;
}

void WkNdisInterruptInitialized(WKN_ADAPTER *a)
{
    WKN_INTERRUPT *irq = &a->Interrupt;
    PVOID interrupt;
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    irq->HandedOff = TRUE;
    interrupt = irq->Public;
    KeReleaseSpinLock(&a->Lock, old);
    if (interrupt) NdisMSynchronizeWithInterrupt(interrupt, initializeInterruptDone, irq);
}

/* Private interrupt enable runs at DISPATCH_LEVEL after HandleInterrupt
 * (DDK ff549442). An ISR-based miniport manages the device mask itself. */
void WkNdisRunInterrupt(WKN_ADAPTER *a)
{
    WKN_INTERRUPT *irq = &a->Interrupt;
    WKN_CHARS *chars = &a->Driver->Chars;
    PVOID miniport = a->Block.MiniportAdapterContext;
    BOOLEAN run, enable;
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    run = !irq->Closed && a->Phase != WKN_PHASE_HALTING;
    if (!run) irq->Running = FALSE;
    KeReleaseSpinLock(&a->Lock, old);
    if (!run) return;

    WKN_PCI_LOG(a, ("wkndis pci %p: HandleInterrupt\n", a));
    ((WKN_INTERRUPT_HANDLER)chars->HandleInterruptHandler)(miniport);
    KeAcquireSpinLock(&a->Lock, &old);
    enable = !irq->Closing && !irq->RequestIsr && chars->EnableInterruptHandler != NULL;
    if (enable) ++irq->SyncUsers;
    KeReleaseSpinLock(&a->Lock, old);
    if (enable) ((WKN_INTERRUPT_HANDLER)chars->EnableInterruptHandler)(miniport);
    KeAcquireSpinLock(&a->Lock, &old);
    if (enable) --irq->SyncUsers;
    irq->Running = FALSE;
    KeReleaseSpinLock(&a->Lock, old);
}

/* Initialization and PnP are passive. An explicit deregistration racing
 * closure waits for its owner. Closing fences provider users; Closed fences
 * deferred work once the ISR has been disconnected. */
static void waitInterrupt(void)
{
    LARGE_INTEGER delay;
    delay.QuadPart = -10000;
    KeDelayExecutionThread(KernelMode, FALSE, &delay);
}

/* generation: the registration a deregistration found (WkNdisFindInterrupt),
 * or NULL for the host's own close, which takes the one there at its first
 * look. A close that waits for another's drain closes only that same
 * registration: a replacement made meanwhile in the same storage survives. */
void WkNdisCloseInterrupt(WKN_ADAPTER *a, PVOID interrupt, const ULONG *generation)
{
    WKN_INTERRUPT *irq = &a->Interrupt;
    WKN_MINIPORT_INTERRUPT *public;
    PKINTERRUPT object;
    KIRQL old;
    BOOLEAN idle, known = generation != NULL;
    ULONG want = generation ? *generation : 0;
    for (;;) {
        KeAcquireSpinLock(&a->Lock, &old);
        public = irq->Public;
        if (public && !known) {
            want = irq->Generation;
            known = TRUE;
        }
        if (!public || (interrupt && public != interrupt) || irq->Generation != want) {
            KeReleaseSpinLock(&a->Lock, old);
            return;
        }
        object = irq->Object;
        if (object && !irq->Closing) {
            irq->Closing = TRUE;
            KeReleaseSpinLock(&a->Lock, old);
            break;
        }
        KeReleaseSpinLock(&a->Lock, old);
        waitInterrupt();
    }
    for (;;) {
        KeAcquireSpinLock(&a->Lock, &old);
        idle = irq->SyncUsers == 0;
        KeReleaseSpinLock(&a->Lock, old);
        if (idle) break;
        waitInterrupt();
    }
    IoDisconnectInterrupt(object);
    WKN_PCI_LOGR(a, ("wkndis pci %p: interrupt disconnected %p\n", a, object));
    KeAcquireSpinLock(&a->Lock, &old);
    irq->Closed = TRUE;
    irq->Object = NULL;
    irq->Deferred = FALSE;               /* no ISR can run now: a latched request is void */
    /* Vendor storage is written only while the miniport still owns it. */
    if (!irq->MiniportGone) public->InterruptObject = NULL;
    while (interruptDpcRefs(irq, 0) || irq->Item.Queued || irq->Running) {
        KeReleaseSpinLock(&a->Lock, old);
        waitInterrupt();
        KeAcquireSpinLock(&a->Lock, &old);
    }
    /* Deferred work drained and the registration gone: the closing is over
     * (Closed stays set), so a later step such as a surprise removal's
     * retirement is not held back by it. */
    irq->Public = NULL;
    irq->Closing = FALSE;
    KeReleaseSpinLock(&a->Lock, old);
}

WKN_STATUS NDISAPI NdisMRegisterInterrupt(PVOID interrupt, PVOID handle, UINT vector, UINT level,
    BOOLEAN requestIsr, BOOLEAN shared, ULONG mode)
{
    WKN_ADAPTER *a;
    WKN_INTERRUPT *irq;
    WKN_MINIPORT_INTERRUPT *public = interrupt;
    WKN_CHARS *chars;
    PKINTERRUPT object = NULL;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR line;
    NTSTATUS status;
    WKN_STATUS result = WKN_FAILURE;
    KIRQL old;
    ULONG i;
    BOOLEAN reconnect;
    if (!public || (shared && !requestIsr) || (mode != LevelSensitive && mode != Latched)) return result;
    a = WkNdisEnterHardware(handle);
    if (!a) return result;
    if (!a->RawResources) {
        result = WKN_RESOURCES;
        goto out;
    }
    irq = &a->Interrupt;
    chars = &a->Driver->Chars;
    line = interruptResource(a, vector, level);
    KeAcquireSpinLock(&a->Lock, &old);
    /* LWRTL's passive reset worker can deregister and replace its interrupt
     * before NdisMResetComplete. The start assignment is still in force. The
     * reset may be the address read's time-out, while the adapter is still
     * INITIALIZING: what decides is whether InitializeHandler has returned. */
    reconnect = irq->Registered && irq->HandedOff && a->ResetState == WKN_RESET_RUNNING &&
        (a->Phase == WKN_PHASE_READY || a->Phase == WKN_PHASE_INITIALIZING);
    if ((!reconnect && (a->Phase != WKN_PHASE_INITIALIZING || irq->HandedOff)) || irq->Public ||
        !chars->HandleInterruptHandler ||
        (requestIsr ? !chars->ISRHandler : !chars->DisableInterruptHandler)) {
        KeReleaseSpinLock(&a->Lock, old);
        goto out;
    }
    if (!line) {
        result = RESOURCE_CONFLICT;
        KeReleaseSpinLock(&a->Lock, old);
        goto out;
    }
    irq->Public = public;
    ++irq->Generation;
    irq->Closing = irq->Closed = irq->Deferred = irq->MiniportGone = FALSE;
    irq->Initializing = !reconnect;
    irq->Reconnecting = reconnect;
    irq->RequestIsr = requestIsr;
    KeReleaseSpinLock(&a->Lock, old);

    /* ReactOS: the public layout exposes the object and the registered
     * callbacks. Keep the live DPC and rundown state in the adapter. */
    for (i = 0; i < sizeof(*public); ++i) ((PUCHAR)public)[i] = 0;
    KeInitializeSpinLock(&public->DpcCountLock);
    KeInitializeEvent(&public->DpcsCompletedEvent, NotificationEvent, TRUE);
    public->Miniport = &a->Block;
    public->MiniportIsr = (WKN_ISR_HANDLER)chars->ISRHandler;
    public->MiniportDpc = (WKN_INTERRUPT_HANDLER)chars->HandleInterruptHandler;
    public->SharedInterrupt = shared;
    public->IsrRequested = requestIsr;
    KeInitializeSpinLock(&irq->DpcRefsLock);
    KeInitializeDpc(&irq->Dpc, interruptDpc, a);
    status = IoConnectInterrupt(&object, serviceInterrupt, a, NULL,
        line->u.Interrupt.Vector, (KIRQL)line->u.Interrupt.Level, (KIRQL)line->u.Interrupt.Level,
        (KINTERRUPT_MODE)mode, shared, line->u.Interrupt.Affinity, FALSE);
    KeAcquireSpinLock(&a->Lock, &old);
    if (NT_SUCCESS(status)) {
        irq->Object = public->InterruptObject = object;
        irq->Registered = TRUE;
        if (reconnect) ++irq->SyncUsers;
        result = WKN_SUCCESS;
    } else {
        irq->Public = NULL;
        if (status == STATUS_INSUFFICIENT_RESOURCES) result = WKN_RESOURCES;
        else if (status == STATUS_CONFLICTING_ADDRESSES) result = RESOURCE_CONFLICT;
    }
    KeReleaseSpinLock(&a->Lock, old);
    WKN_PCI_PRINT(a, ("wkndis pci %p: interrupt connect raw=%u/%u vector=%x irql=%u affinity=%lx mode=%lu shared=%u requestIsr=%u reconnect=%u status=%08lx\n",
        a, vector, level, (UINT)line->u.Interrupt.Vector, (UINT)line->u.Interrupt.Level,
        (ULONG)line->u.Interrupt.Affinity, mode, (UINT)shared, (UINT)requestIsr, (UINT)reconnect, (ULONG)status));
    if (reconnect && result == WKN_SUCCESS) {
        /* No initialize handoff follows a reset-time connect. Publish the
         * object before releasing deferred work, and pin it until then. */
        KeSynchronizeExecution(object, initializeInterruptDone, irq);
        KeAcquireSpinLock(&a->Lock, &old);
        --irq->SyncUsers;
        KeReleaseSpinLock(&a->Lock, old);
    }
out:
    if (result != WKN_SUCCESS)
        WKN_PCI_LOGR(a, ("wkndis pci %p: interrupt registration refused raw=%u/%u status=%08lx\n",
            a, vector, level, result));
    WkNdisLeaveHardware(a);
    return result;
}

VOID NDISAPI NdisMDeregisterInterrupt(PVOID interrupt)
{
    WKN_ADAPTER *a;
    ULONG generation = 0;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    a = WkNdisFindInterrupt(interrupt, &generation);
    if (a) {
        WkNdisCloseInterrupt(a, interrupt, &generation);
        WkNdisLeaveHardware(a);
    }
}

/* ReactOS: synchronization uses the connected object and propagates the
 * callback result. Record 0069 returns FALSE if no connection can be pinned. */
BOOLEAN NDISAPI NdisMSynchronizeWithInterrupt(PVOID interrupt, PVOID function, PVOID context)
{
    WKN_ADAPTER *a;
    WKN_INTERRUPT *irq;
    PKINTERRUPT object = NULL;
    BOOLEAN result = FALSE;
    KIRQL old;
    if (!function) return FALSE;
    a = WkNdisFindInterrupt(interrupt, NULL);
    if (!a) return FALSE;
    irq = &a->Interrupt;
    KeAcquireSpinLock(&a->Lock, &old);
    if (irq->Public == interrupt && !irq->Closing && irq->Object) {
        object = irq->Object;
        ++irq->SyncUsers;
    }
    KeReleaseSpinLock(&a->Lock, old);
    if (object) {
        result = KeSynchronizeExecution(object, (PKSYNCHRONIZE_ROUTINE)function, context);
        KeAcquireSpinLock(&a->Lock, &old);
        --irq->SyncUsers;
        KeReleaseSpinLock(&a->Lock, old);
    }
    WkNdisLeaveHardware(a);
    return result;
}

#else

void WkNdisInterruptInitialized(WKN_ADAPTER *a) { (void)a; }
void WkNdisRunInterrupt(WKN_ADAPTER *a) { (void)a; }
void WkNdisCloseInterrupt(WKN_ADAPTER *a, PVOID interrupt, const ULONG *generation) { (void)a; (void)interrupt; (void)generation; }
BOOLEAN WkNdisRetireLocked(WKN_ADAPTER *a, void (*move)(WKN_ADAPTER *)) { move(a); return TRUE; }
void WkNdisInterruptHalted(WKN_ADAPTER *a) { (void)a; }

WKN_STATUS NDISAPI NdisMRegisterInterrupt(PVOID i, PVOID h, UINT v, UINT l, BOOLEAN r, BOOLEAN s, ULONG m)
{ (void)i; (void)h; (void)v; (void)l; (void)r; (void)s; (void)m; return WKN_RESOURCES; }
VOID NDISAPI NdisMDeregisterInterrupt(PVOID i) { (void)i; }
BOOLEAN NDISAPI NdisMSynchronizeWithInterrupt(PVOID i, PVOID f, PVOID c)
{ (void)i; (void)f; (void)c; return FALSE; }

#endif

/* Both providers translate PCI descriptors in place in the cooked copy.
 * Match by descriptor index and keep the byte offset within the BAR. */
static BOOLEAN translate(WKN_ADAPTER *a, BOOLEAN port, ULONGLONG address, ULONG length,
    PHYSICAL_ADDRESS *physical, BOOLEAN *mapped)
{
    PCM_PARTIAL_RESOURCE_LIST raw = rawPciList(a), cooked;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR r, t;
    ULONG i, rawLength, cookedLength;
    ULONGLONG base, offset, translated;
    UCHAR type = port ? CmResourceTypePort : CmResourceTypeMemory;
    if (!raw || !a->TranslatedResources || !a->TranslatedResources->Count) return FALSE;
    cooked = &a->TranslatedResources->List[0].PartialResourceList;
    if (raw->Count != cooked->Count) return FALSE;
    for (i = 0; i < raw->Count; ++i) {
        r = &raw->PartialDescriptors[i];
        t = &cooked->PartialDescriptors[i];
        if (r->Type != type) continue;
        base = port ? r->u.Port.Start.QuadPart : r->u.Memory.Start.QuadPart;
        rawLength = port ? r->u.Port.Length : r->u.Memory.Length;
        if (!contains(base, rawLength, address, length)) continue;
        if (t->Type == CmResourceTypeMemory) {
            translated = t->u.Memory.Start.QuadPart;
            cookedLength = t->u.Memory.Length;
            *mapped = TRUE;
        } else if (port && t->Type == CmResourceTypePort) {
            translated = t->u.Port.Start.QuadPart;
            cookedLength = t->u.Port.Length;
            *mapped = !(t->Flags & CM_RESOURCE_PORT_IO);
        } else return FALSE;
        offset = address - base;
        if (length > cookedLength || offset > cookedLength - length ||
            offset > ~(ULONGLONG)0 - translated) return FALSE;
        translated += offset;
        if (length - 1 > ~(ULONGLONG)0 - translated) return FALSE;
        physical->QuadPart = translated;
        return TRUE;
    }
    return FALSE;
}

static void releaseRange(WKN_HW_RESOURCE *resource)
{
    WKN_HW_RANGE *range = (WKN_HW_RANGE *)resource;
#ifdef WKN_PCI_PROVIDER
    if (range->Mapped) MmUnmapIoSpace(range->Base, range->Length);
#endif
    ExFreePool(range);
}

void WkNdisTrackHardwareLocked(WKN_ADAPTER *a, WKN_HW_RESOURCE *resource)
{
    resource->Next = a->HardwareResources;
    a->HardwareResources = resource;
}

void WkNdisUntrackHardwareLocked(WKN_ADAPTER *a, WKN_HW_RESOURCE *resource)
{
    WKN_HW_RESOURCE **link;
    for (link = &a->HardwareResources; *link; link = &(*link)->Next) {
        if (*link == resource) {
            *link = resource->Next;
            return;
        }
    }
}

void WkNdisReleaseHardware(WKN_ADAPTER *a)
{
    WKN_HW_RESOURCE *resource;
    /* No admitted hardware calls remain. The head is always the newest. */
    while ((resource = a->HardwareResources) != NULL) {
        a->HardwareResources = resource->Next;
        DbgPrint("wkndis: releasing %s\n", resource->Name);
        resource->Release(resource);
    }
    WkNdisReleaseDmaAdapter(a);
    if (a->RawResources) ExFreePool(a->RawResources);
    if (a->TranslatedResources) ExFreePool(a->TranslatedResources);
    a->RawResources = a->TranslatedResources = NULL;
    a->PciLocationKnown = FALSE;
}

static BOOLEAN overlaps(const WKN_HW_RANGE *r, ULONGLONG address, ULONG length)
{
    if (!r->Port) return FALSE;
    if (address >= r->Address) return address - r->Address < r->Length;
    return r->Address - address < length;
}

/* ReactOS: true I/O ports are returned as port addresses; a translated
 * memory range requires a mapping. The bus has already assigned the BAR;
 * the claim here prevents a second registration within this adapter. */
static WKN_STATUS claimRange(WKN_ADAPTER *a, PVOID *out, BOOLEAN port, ULONGLONG address, ULONG length)
{
    WKN_HW_RANGE *range;
    WKN_HW_RESOURCE *r;
    PHYSICAL_ADDRESS physical;
    BOOLEAN mapped;
    KIRQL old;
    if (!translate(a, port, address, length, &physical, &mapped))
        return rawPciList(a) ? WKN_FAILURE : WKN_RESOURCES;
    if (!mapped && ((ULONGLONG)physical.QuadPart > 0xffff || length - 1 > 0xffff - (ULONG)physical.QuadPart))
        return WKN_FAILURE;
    range = ExAllocatePoolWithTag(NonPagedPool, sizeof(*range), HW_TAG);
    if (!range) return WKN_RESOURCES;
    range->Base = NULL;
    if (mapped) {
#ifdef WKN_PCI_PROVIDER
        range->Base = MmMapIoSpace(physical, length, MmNonCached);
#endif
        if (!range->Base) {
            ExFreePool(range);
            return WKN_RESOURCES;
        }
    } else range->Base = (PVOID)(ULONG_PTR)(ULONG)physical.QuadPart;
    range->Port = port;
    range->Mapped = mapped;
    range->Address = address;
    range->Length = length;
    KeAcquireSpinLock(&a->Lock, &old);
    for (r = a->HardwareResources; port && r; r = r->Next)
        if (r->Release == releaseRange && overlaps((WKN_HW_RANGE *)r, address, length)) break;
    if (port && r) {
        KeReleaseSpinLock(&a->Lock, old);
        releaseRange(&range->Resource);
        return RESOURCE_CONFLICT;
    }
    range->Resource.Name = port ? "NdisMRegisterIoPortRange" : "NdisMMapIoSpace";
    range->Resource.Release = releaseRange;
    WkNdisTrackHardwareLocked(a, &range->Resource);
    *out = range->Base;
    KeReleaseSpinLock(&a->Lock, old);
    return WKN_SUCCESS;
}

static void dropRange(WKN_ADAPTER *a, BOOLEAN port, ULONGLONG address, PVOID base, ULONG length)
{
    WKN_HW_RESOURCE *resource;
    KIRQL old;
    KeAcquireSpinLock(&a->Lock, &old);
    for (resource = a->HardwareResources; resource; resource = resource->Next) {
        WKN_HW_RANGE *range = (WKN_HW_RANGE *)resource;
        if (resource->Release != releaseRange) continue;
        if (range->Port == port && range->Base == base && range->Length == length &&
            (!port || range->Address == address)) {
            WkNdisUntrackHardwareLocked(a, resource);
            break;
        }
    }
    KeReleaseSpinLock(&a->Lock, old);
    if (resource) releaseRange(resource);
}

WKN_STATUS NDISAPI NdisMRegisterIoPortRange(PVOID *out, PVOID handle, UINT port, UINT count)
{
    WKN_ADAPTER *a = WkNdisEnterHardware(handle);
    WKN_STATUS status = WKN_RESOURCES;
    *out = NULL;
    if (a) {
        status = claimRange(a, out, TRUE, port, count);
        WkNdisLeaveHardware(a);
    }
    return status;
}

VOID NDISAPI NdisMDeregisterIoPortRange(PVOID handle, UINT port, UINT count, PVOID base)
{
    WKN_ADAPTER *a = WkNdisEnterHardware(handle);
    if (a) {
        dropRange(a, TRUE, port, base, count);
        WkNdisLeaveHardware(a);
    }
}

WKN_STATUS NDISAPI NdisMMapIoSpace(PVOID *out, PVOID handle, PHYSICAL_ADDRESS address, UINT length)
{
    WKN_ADAPTER *a = WkNdisEnterHardware(handle);
    WKN_STATUS status = WKN_RESOURCES;
    *out = NULL;
    if (a) {
        status = claimRange(a, out, FALSE, address.QuadPart, length);
        WkNdisLeaveHardware(a);
    }
    return status;
}

VOID NDISAPI NdisMUnmapIoSpace(PVOID handle, PVOID base, UINT length)
{
    WKN_ADAPTER *a = WkNdisEnterHardware(handle);
    if (a) {
        dropRange(a, FALSE, 0, base, length);
        WkNdisLeaveHardware(a);
    }
}

static ULONG immediatePort(PVOID handle, ULONG port, ULONG width, BOOLEAN write, ULONG value)
{
#ifdef WKN_PCI_PROVIDER
    WKN_ADAPTER *a = WkNdisEnterHardware(handle);
    PHYSICAL_ADDRESS physical;
    BOOLEAN mapped, claimed = FALSE;
    WKN_HW_RANGE *r;
    WKN_HW_RESOURCE *resource;
    KIRQL old;
    PVOID base;
    ULONG result = 0;
    if (!a) return 0;
    /* XP DDK NdisMRegisterIoPortRange: the immediate names are for ports
     * that have not been registered. They do not leave a claim behind. */
    KeAcquireSpinLock(&a->Lock, &old);
    for (resource = a->HardwareResources; resource; resource = resource->Next) {
        r = (WKN_HW_RANGE *)resource;
        if (resource->Release != releaseRange) continue;
        if (overlaps(r, port, width)) {
            claimed = TRUE;
            break;
        }
    }
    KeReleaseSpinLock(&a->Lock, old);
    if (!claimed && translate(a, TRUE, port, width, &physical, &mapped)) {
        if (mapped) {
            base = MmMapIoSpace(physical, width, MmNonCached);
            if (base) {
                if (write) {
                    if (width == 1) *(volatile UCHAR *)base = (UCHAR)value;
                    else if (width == 2) *(volatile USHORT *)base = (USHORT)value;
                    else *(volatile unsigned int *)base = (unsigned int)value;
                } else {
                    if (width == 1) result = *(volatile UCHAR *)base;
                    else if (width == 2) result = *(volatile USHORT *)base;
                    else result = *(volatile unsigned int *)base;
                }
                MmUnmapIoSpace(base, width);
            }
        } else if ((ULONGLONG)physical.QuadPart <= 0xffff && width - 1 <= 0xffff - (ULONG)physical.QuadPart) {
            base = (PVOID)(ULONG_PTR)(ULONG)physical.QuadPart;
            if (write) {
                if (width == 1) WRITE_PORT_UCHAR(base, (UCHAR)value);
                else if (width == 2) WRITE_PORT_USHORT(base, (USHORT)value);
                else WRITE_PORT_ULONG(base, value);
            } else {
                if (width == 1) result = READ_PORT_UCHAR(base);
                else if (width == 2) result = READ_PORT_USHORT(base);
                else result = READ_PORT_ULONG(base);
            }
        }
    }
    WkNdisLeaveHardware(a);
    return result;
#else
    (void)handle; (void)port; (void)width; (void)write; (void)value;
    return 0;
#endif
}

VOID NDISAPI NdisImmediateReadPortUchar(PVOID h, ULONG port, UCHAR *data)
{ *data = (UCHAR)immediatePort(h, port, 1, FALSE, 0); }
VOID NDISAPI NdisImmediateReadPortUshort(PVOID h, ULONG port, USHORT *data)
{ *data = (USHORT)immediatePort(h, port, 2, FALSE, 0); }
VOID NDISAPI NdisImmediateReadPortUlong(PVOID h, ULONG port, ULONG *data)
{ *data = immediatePort(h, port, 4, FALSE, 0); }
VOID NDISAPI NdisImmediateWritePortUchar(PVOID h, ULONG port, UCHAR data)
{ immediatePort(h, port, 1, TRUE, data); }
VOID NDISAPI NdisImmediateWritePortUshort(PVOID h, ULONG port, USHORT data)
{ immediatePort(h, port, 2, TRUE, data); }
VOID NDISAPI NdisImmediateWritePortUlong(PVOID h, ULONG port, ULONG data)
{ immediatePort(h, port, 4, TRUE, data); }
