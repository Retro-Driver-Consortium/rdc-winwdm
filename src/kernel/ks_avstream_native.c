/* The private KS resolver of the WDM supplement (design record 0050, section 4).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"
#include "pebind.h"
#include "ks_avstream_trace.h"

#if defined(WK_AVS_QEMU_UHCI) || defined(WK_AVS_NATIVE_TEST)
/* XP DDK 5.1.2600.1106 inc/ddk/wdm/wxp/usbbusif.h. Use the
 * 2000 DDK WDM types where that kit does not yet declare USBDI V1. */
typedef struct {
    USHORT Size, Version;
    PVOID Context;
    VOID (NTAPI *Reference)(PVOID);
    VOID (NTAPI *Dereference)(PVOID);
    VOID (NTAPI *GetVersion)(PVOID, PULONG, PULONG);
    NTSTATUS (NTAPI *QueryTime)(PVOID, PULONG);
    NTSTATUS (NTAPI *SubmitIsoOut)(PVOID, PVOID);
    NTSTATUS (NTAPI *QueryInformation)(PVOID, ULONG, PVOID, PULONG, PULONG);
    BOOLEAN (NTAPI *IsHighSpeed)(PVOID);
} AVS_UHCI_BUS;

static const GUID avsUsbBus = {0xb1a96a13, 0x3de0, 0x4574, {0x9b, 0x01, 0xc0, 0x8f, 0xea, 0xb3, 0x18, 0xd6}};
#define AVS_UHCI_V0_SIZE FIELD_OFFSET(AVS_UHCI_BUS, IsHighSpeed)
#ifdef _MSC_VER
typedef char AVS_UHCI_ABI[sizeof(AVS_UHCI_BUS) == 0x24 && AVS_UHCI_V0_SIZE == 0x20 ? 1 : -1];
#endif

static VOID NTAPI uhciReference(PVOID device)
{
    ObReferenceObjectByPointer(device, 0, NULL, KernelMode);
}

static VOID NTAPI uhciDereference(PVOID device) { ObDereferenceObject(device); }

static VOID NTAPI uhciVersion(PVOID device, PULONG version, PULONG capabilities)
{
    (void)device;
    if (version) {
        version[0] = 0; /* No USBDI revision reported by this stack. */
        version[1] = 0x0110; /* USB 1.1 fixture controller. */
    }
    if (capabilities) *capabilities = 0;
}

static NTSTATUS NTAPI uhciTime(PVOID device, PULONG frame)
{ (void)device; (void)frame; return STATUS_NOT_SUPPORTED; }

static NTSTATUS NTAPI uhciIsoOut(PVOID device, PVOID urb)
{ (void)device; (void)urb; return STATUS_NOT_SUPPORTED; }

static NTSTATUS NTAPI uhciInformation(PVOID device, ULONG level, PVOID buffer, PULONG length, PULONG actual)
{ (void)device; (void)level; (void)buffer; (void)length; (void)actual; return STATUS_NOT_SUPPORTED; }

static BOOLEAN NTAPI uhciHighSpeed(PVOID context) { (void)context; return FALSE; }

static NTSTATUS NTAPI uhciQueryDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* Use an owned IRP so a synchronous or pending native query cannot
 * complete the caller's IRP before its interface has been checked. */
static NTSTATUS uhciQuery(PDEVICE_OBJECT lower, PIO_STACK_LOCATION stack, AVS_UHCI_BUS *bus)
{
    PIRP query = IoAllocateIrp(lower->StackSize, FALSE);
    KEVENT done;
    NTSTATUS status;
    if (!query) return STATUS_INSUFFICIENT_RESOURCES;
    *IoGetNextIrpStackLocation(query) = *stack;
    IoGetNextIrpStackLocation(query)->Parameters.QueryInterface.Interface = (PVOID)bus;
    query->IoStatus.Status = STATUS_NOT_SUPPORTED;
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    IoSetCompletionRoutine(query, uhciQueryDone, &done, TRUE, TRUE, TRUE);
    status = IoCallDriver(lower, query);
    if (status == STATUS_PENDING) KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
    status = query->IoStatus.Status;
    IoFreeIrp(query);
    WkAvsTraceValue("WKW120: native USBDI query NTSTATUS=0x", status);
    WkAvsTraceValue("WKW120: native USBDI size=0x", bus->Size);
    WkAvsTraceValue("WKW120: native USBDI version=0x", bus->Version);
    return status;
}

NTSTATUS FASTCALL WkAvsUhciCall(PDEVICE_OBJECT lower, PIRP irp)
{
    PIO_STACK_LOCATION stack = IoGetNextIrpStackLocation(irp);
    AVS_UHCI_BUS bus;
    NTSTATUS status;
    if (stack->MajorFunction != IRP_MJ_PNP || stack->MinorFunction != IRP_MN_QUERY_INTERFACE ||
        stack->Parameters.QueryInterface.Version != 1 ||
        stack->Parameters.QueryInterface.Size != sizeof(bus) ||
        !stack->Parameters.QueryInterface.InterfaceType ||
        RtlCompareMemory(stack->Parameters.QueryInterface.InterfaceType, &avsUsbBus,
                         sizeof(avsUsbBus)) != sizeof(avsUsbBus) ||
        !stack->Parameters.QueryInterface.Interface || stack->Parameters.QueryInterface.InterfaceSpecificData ||
        irp->RequestorMode != KernelMode || KeGetCurrentIrql() != PASSIVE_LEVEL)
        return IoCallDriver(lower, irp);

    RtlZeroMemory(&bus, sizeof(bus));
    status = uhciQuery(lower, stack, &bus);
    if (status == STATUS_NOT_SUPPORTED || status == STATUS_NOINTERFACE) {
        status = ObReferenceObjectByPointer(lower, 0, NULL, KernelMode);
        if (NT_SUCCESS(status)) {
            bus.Context = lower;
            bus.Reference = uhciReference;
            bus.Dereference = uhciDereference;
            bus.GetVersion = uhciVersion;
            bus.QueryTime = uhciTime;
            bus.SubmitIsoOut = uhciIsoOut;
            bus.QueryInformation = uhciInformation;
            bus.IsHighSpeed = uhciHighSpeed;
            bus.Size = sizeof(bus);
            bus.Version = 1;
            WkAvsTrace("WKW120: UHCI fixture supplied USBDI V1\r\n");
        }
    } else if (NT_SUCCESS(status)) {
        if (bus.Size == AVS_UHCI_V0_SIZE && bus.Version == 0 && bus.Reference && bus.Dereference) {
            bus.IsHighSpeed = uhciHighSpeed;
            bus.Size = sizeof(bus);
            bus.Version = 1;
            WkAvsTrace("WKW120: UHCI fixture extended native USBDI V0\r\n");
        } else if (bus.Size != sizeof(bus) || bus.Version != 1 || !bus.IsHighSpeed ||
                   !bus.Reference || !bus.Dereference) {
            if (bus.Size >= FIELD_OFFSET(AVS_UHCI_BUS, GetVersion) && bus.Dereference)
                bus.Dereference(bus.Context);
            status = STATUS_INVALID_DEVICE_STATE;
        }
    }
    if (NT_SUCCESS(status)) *(AVS_UHCI_BUS *)stack->Parameters.QueryInterface.Interface = bus;

    /* Complete from the same stack location IofCallDriver would enter. */
    IoSetNextIrpStackLocation(irp);
    stack->DeviceObject = lower;
    return WkAvsComplete(irp, status);
}
#endif

#ifdef WK_AVS_QEMU_KS_START
static PVOID NTAPI fixtureCurrentThread(VOID) { return KeGetCurrentThread(); }
static VOID NTAPI fixtureInitializeLock(PKSPIN_LOCK lock) { KeInitializeSpinLock(lock); }
static KIRQL FASTCALL fixtureAcquireLock(PKSPIN_LOCK lock) { return KfAcquireSpinLock(lock); }
static VOID FASTCALL fixtureReleaseLock(PKSPIN_LOCK lock, KIRQL old) { KfReleaseSpinLock(lock, old); }

static const WK_AVS_START_OPS fixtureStartOps = {
    fixtureCurrentThread, fixtureInitializeLock, fixtureAcquireLock, fixtureReleaseLock
};
#endif

static const WKPB_ENTRY provider[] = {
#define WK_AVS_EXPORT(owner, step, name, bytes, result, args, failure) { #name, (PVOID)name },
#include "ks_avstream_exports.inc"
#undef WK_AVS_EXPORT
    { "KsCompletePendingRequest", (PVOID)KsCompletePendingRequest },
    { "KsPinGetTrailingEdgeStreamPointer", (PVOID)KsPinGetTrailingEdgeStreamPointer },
    { "KsStreamPointerLock", (PVOID)KsStreamPointerLock },
#ifdef WK_AVS_QEMU_UHCI
    { "WkAvsUhciCall", (PVOID)WkAvsUhciCall },
#endif
#ifdef WK_AVS_QEMU_KS_START
    { "WkAvsFixtureStartOps", (PVOID)&fixtureStartOps },
#endif
};

PVOID NTAPI WkW120AvsAddress(const char *name)
{
    unsigned i;
    for (i = 0; i < sizeof(provider) / sizeof(provider[0]); ++i) {
        const char *p = provider[i].Name, *q = name;
        while (*p && *p == *q) { ++p; ++q; }
        if (*p == *q) return provider[i].Address;
    }
    return NULL;
}
