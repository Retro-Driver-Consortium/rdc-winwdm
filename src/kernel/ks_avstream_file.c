/* File forwarding and the COM-style KS control interface (record 0050).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"

static const GUID unknownId = { 0, 0, 0, {0xc0,0,0,0,0,0,0,0x46} };
/* IID_IKsControl, XP DDK 5.1.2600.1106 inc/crt/ks.h. */
static const GUID controlId = { 0x28f54685,0x06fd,0x11d2,{0xb2,0x7a,0,0xa0,0xc9,0x22,0x31,0x96} };

typedef struct AVS_CONTROL AVS_CONTROL;
typedef NTSTATUS (NTAPI *AVS_CONTROL_CALL)(AVS_CONTROL *, PKSIDENTIFIER, ULONG, PVOID, ULONG, PULONG);
typedef struct {
    NTSTATUS (NTAPI *QueryInterface)(AVS_CONTROL *, const GUID *, PVOID *);
    ULONG (NTAPI *AddRef)(AVS_CONTROL *);
    ULONG (NTAPI *Release)(AVS_CONTROL *);
    AVS_CONTROL_CALL Property;
    AVS_CONTROL_CALL Method;
    AVS_CONTROL_CALL Event;
} AVS_CONTROL_VTBL;

struct AVS_CONTROL {
    const AVS_CONTROL_VTBL *Vtable;
    LONG Refs;
    KSPIN_LOCK Lock;
    PFILE_OBJECT File;
};

static NTSTATUS NTAPI fileDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    ObDereferenceObject(context);
    return STATUS_SUCCESS;
}

static NTSTATUS transfer(PFILE_OBJECT file, PKEVENT event, PVOID port, PIO_STATUS_BLOCK io,
                          PVOID buffer, ULONG length, ULONG key, KPROCESSOR_MODE mode, UCHAR major)
{
    PDEVICE_OBJECT device;
    PIRP irp;
    PIO_STACK_LOCATION next;
    KEVENT done;
    LARGE_INTEGER offset;
    NTSTATUS status;
    BOOLEAN wait = !event;
    if (!file || !io || (length && !buffer)) return STATUS_INVALID_PARAMETER;
    if (event && (file->Flags & FO_SYNCHRONOUS_IO)) return STATUS_INVALID_PARAMETER;
    if (!event) {
        KeInitializeEvent(&done, NotificationEvent, FALSE);
        event = &done;
    } else KeResetEvent(event);
    offset = file->CurrentByteOffset;
    device = IoGetRelatedDeviceObject(file);
    status = ObReferenceObjectByPointer(file, 0, NULL, KernelMode);
    if (!NT_SUCCESS(status)) return status;
    irp = IoBuildSynchronousFsdRequest(major, device, buffer, length, &offset, event, io);
    if (!irp) { ObDereferenceObject(file); return STATUS_INSUFFICIENT_RESOURCES; }
    irp->RequestorMode = mode;
    irp->Overlay.AsynchronousParameters.UserApcContext = port;
    next = IoGetNextIrpStackLocation(irp);
    next->FileObject = file;
    irp->Tail.Overlay.OriginalFileObject = NULL; /* The completion routine releases our reference. */
    if (major == IRP_MJ_READ) next->Parameters.Read.Key = key;
    else next->Parameters.Write.Key = key;
    IoSetCompletionRoutine(irp, fileDone, file, TRUE, TRUE, TRUE);
    status = IoCallDriver(device, irp);
    if (status == STATUS_PENDING && wait) {
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
        status = io->Status;
    }
    return status;
}

NTSTATUS NTAPI KsReadFile(PFILE_OBJECT file, PKEVENT event, PVOID port, PIO_STATUS_BLOCK io,
                          PVOID buffer, ULONG length, ULONG key, KPROCESSOR_MODE mode)
{
    return transfer(file, event, port, io, buffer, length, key, mode, IRP_MJ_READ);
}

NTSTATUS NTAPI KsWriteFile(PFILE_OBJECT file, PKEVENT event, PVOID port, PIO_STATUS_BLOCK io,
                           PVOID buffer, ULONG length, ULONG key, KPROCESSOR_MODE mode)
{
    return transfer(file, event, port, io, buffer, length, key, mode, IRP_MJ_WRITE);
}

NTSTATUS NTAPI KsSynchronousIoControlDevice(PFILE_OBJECT file, KPROCESSOR_MODE mode, ULONG code,
                                            PVOID in, ULONG inSize, PVOID out, ULONG outSize, PULONG returned)
{
    PDEVICE_OBJECT device;
    PIO_STACK_LOCATION next;
    IO_STATUS_BLOCK io;
    KEVENT done;
    PIRP irp;
    NTSTATUS status;
    if (returned) *returned = 0;
    if (!file || (inSize && !in) || (outSize && !out)) return STATUS_INVALID_PARAMETER;
    device = IoGetRelatedDeviceObject(file);
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    RtlZeroMemory(&io, sizeof(io));
    irp = IoBuildDeviceIoControlRequest(code, device, in, inSize, out, outSize, FALSE, &done, &io);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->RequestorMode = mode;
    next = IoGetNextIrpStackLocation(irp);
    next->FileObject = file;
    status = IoCallDriver(device, irp);
    if (status == STATUS_PENDING) {
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
        status = io.Status;
    }
    if (returned) *returned = (ULONG)io.Information;
    return status;
}

static NTSTATUS NTAPI queryDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

NTSTATUS NTAPI KsQueryInformationFile(PFILE_OBJECT file, PVOID info, ULONG length, FILE_INFORMATION_CLASS type)
{
    PDEVICE_OBJECT device;
    PIO_STACK_LOCATION next;
    KEVENT done;
    PIRP irp;
    NTSTATUS status;
    if (!file || !info || !length) return STATUS_INVALID_PARAMETER;
    device = IoGetRelatedDeviceObject(file);
    irp = IoAllocateIrp(device->StackSize, FALSE);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->RequestorMode = KernelMode;
    irp->AssociatedIrp.SystemBuffer = info;
    irp->Tail.Overlay.Thread = PsGetCurrentThread();
    KeInitializeEvent(&done, NotificationEvent, FALSE);
    next = IoGetNextIrpStackLocation(irp);
    next->MajorFunction = IRP_MJ_QUERY_INFORMATION;
    next->Parameters.QueryFile.FileInformationClass = type;
    next->Parameters.QueryFile.Length = length;
    next->FileObject = file;
    IoSetCompletionRoutine(irp, queryDone, &done, TRUE, TRUE, TRUE);
    status = IoCallDriver(device, irp);
    if (status == STATUS_PENDING) {
        KeWaitForSingleObject(&done, Executive, KernelMode, FALSE, NULL);
        status = irp->IoStatus.Status;
    }
    IoFreeIrp(irp);
    return status;
}

static ULONG NTAPI controlAddRef(AVS_CONTROL *self)
{
    return (ULONG)WkAvsAdjustRef(&self->Lock, &self->Refs, 1);
}

static ULONG NTAPI controlRelease(AVS_CONTROL *self)
{
    LONG refs = WkAvsAdjustRef(&self->Lock, &self->Refs, -1);
    if (!refs) {
        ObDereferenceObject(self->File);
        WkAvsFree(self);
    }
    return (ULONG)refs;
}

static NTSTATUS NTAPI controlQuery(AVS_CONTROL *self, const GUID *iid, PVOID *out)
{
    if (!out) return STATUS_INVALID_PARAMETER;
    *out = NULL;
    if (!WkAvsGuid(iid, &controlId) && !WkAvsGuid(iid, &unknownId)) return STATUS_NOINTERFACE;
    controlAddRef(self);
    *out = self;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI controlProperty(AVS_CONTROL *self, PKSIDENTIFIER id, ULONG input,
                                      PVOID data, ULONG bytes, PULONG returned)
{
    return KsSynchronousIoControlDevice(self->File, KernelMode, IOCTL_KS_PROPERTY, id, input, data, bytes, returned);
}

static NTSTATUS NTAPI controlMethod(AVS_CONTROL *self, PKSIDENTIFIER id, ULONG input,
                                    PVOID data, ULONG bytes, PULONG returned)
{
    return KsSynchronousIoControlDevice(self->File, KernelMode, IOCTL_KS_METHOD, id, input, data, bytes, returned);
}

static NTSTATUS NTAPI controlEvent(AVS_CONTROL *self, PKSIDENTIFIER id, ULONG input,
                                   PVOID data, ULONG bytes, PULONG returned)
{
    if (!id)
        return KsSynchronousIoControlDevice(self->File, KernelMode, IOCTL_KS_DISABLE_EVENT,
                                            data, bytes, NULL, 0, returned);
    return KsSynchronousIoControlDevice(self->File, KernelMode, IOCTL_KS_ENABLE_EVENT,
                                        id, input, data, bytes, returned);
}

static const AVS_CONTROL_VTBL controlVtbl = {
    controlQuery, controlAddRef, controlRelease, controlProperty, controlMethod, controlEvent
};

PFILE_OBJECT NTAPI KsPinGetConnectedPinFileObject(PKSPIN pin)
{
    AVS_OBJECT *object = WkAvsObject(pin);
    return object && object->Type == AvsPin ? object->Peer : NULL;
}

PDEVICE_OBJECT NTAPI KsPinGetConnectedPinDeviceObject(PKSPIN pin)
{
    PFILE_OBJECT peer = KsPinGetConnectedPinFileObject(pin);
    return peer ? IoGetRelatedDeviceObject(peer) : NULL;
}

static NTSTATUS peerInterface(PFILE_OBJECT file, const GUID *iid, PVOID *out)
{
    AVS_CONTROL *self;
    NTSTATUS status;
    if (!out) return STATUS_INVALID_PARAMETER;
    *out = NULL;
    if (!file || (!WkAvsGuid(iid, &controlId) && !WkAvsGuid(iid, &unknownId))) return STATUS_NOINTERFACE;
    self = WkAvsAlloc(sizeof(*self));
    if (!self) return STATUS_INSUFFICIENT_RESOURCES;
    status = ObReferenceObjectByPointer(file, 0, NULL, KernelMode);
    if (!NT_SUCCESS(status)) { WkAvsFree(self); return status; }
    self->File = file;
    self->Refs = 1;
    KeInitializeSpinLock(&self->Lock);
    self->Vtable = &controlVtbl;
    *out = self;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI KsPinGetConnectedPinInterface(PKSPIN pin, const GUID *iid, PVOID *out)
{
    return peerInterface(KsPinGetConnectedPinFileObject(pin), iid, out);
}

NTSTATUS NTAPI KsPinGetConnectedFilterInterface(PKSPIN pin, const GUID *iid, PVOID *out)
{
    PFILE_OBJECT peer = KsPinGetConnectedPinFileObject(pin);
    AVS_OBJECT *object = WkAvsFromFile(peer);
    return peerInterface(object && object->Filter ? object->Filter->File : NULL, iid, out);
}

#ifdef WK_AVS_VMM
NTSTATUS NTAPI DllInitialize(PUNICODE_STRING path)
{
    (void)path;
    return STATUS_SUCCESS;
}
#endif

/* FilterData is the version-two filter mapper record. Its pin records carry
 * relative offsets to categories, media-type GUIDs and REGPINMEDIUM values.
 * No pointer or minidriver-owned storage goes into the registry. */
static ULONG cacheAppend(UCHAR *buffer, ULONG *offset, const VOID *value, ULONG size)
{
    ULONG position = *offset;
    RtlCopyMemory(buffer + position, value, size);
    *offset += size;
    return position;
}

NTSTATUS WkAvsUpdateCache(AVS_OBJECT *factory, const KSFILTER_DESCRIPTOR *descriptor)
{
#ifdef WK_AVS_EARLY_NT
    (void)factory;
    (void)descriptor;
    return STATUS_NOT_SUPPORTED;
#else
    ULONG mainBytes = 4 * sizeof(ULONG), dataBytes = 0;
    ULONG count = descriptor->PinDescriptorsCount, i, j, offset;
    PULONG words;
    PUCHAR buffer;
    UNICODE_STRING name;
    NTSTATUS status = STATUS_SUCCESS;
#ifdef WK_HOST
    typedef NTSTATUS (NTAPI *AVS_OPEN_KEY)(PUNICODE_STRING, ACCESS_MASK, PHANDLE);
    AVS_OPEN_KEY openKey = (AVS_OPEN_KEY)WhResolveImport("ntoskrnl.exe", "IoOpenDeviceInterfaceRegistryKey");
    if (!openKey) return STATUS_NOT_SUPPORTED;
#else
#define openKey IoOpenDeviceInterfaceRegistryKey
#endif
    for (i = 0; i < factory->LinkCount; ++i)
        if (!WkAvsGuid(&descriptor->Categories[i], &factory->Public.Factory.FilterDescriptor->Categories[i]))
            return STATUS_INVALID_PARAMETER;
    for (i = 0; i < count; ++i) {
        const KSPIN_DESCRIPTOR_EX *pin = (const KSPIN_DESCRIPTOR_EX *)
            ((const UCHAR *)descriptor->PinDescriptors + i * descriptor->PinDescriptorSize);
        const KSPIN_DESCRIPTOR *d = &pin->PinDescriptor;
        if (d->DataRangesCount > AVS_MAX_BUFFER / (4 * sizeof(ULONG) + 2 * sizeof(GUID)) ||
            d->MediumsCount > AVS_MAX_BUFFER / (sizeof(ULONG) + sizeof(KSPIN_MEDIUM)) ||
            (d->MediumsCount && !d->Mediums) || (d->DataRangesCount && !d->DataRanges)) return STATUS_INVALID_PARAMETER;
        mainBytes += (6 + (d->Category != NULL) + 4 * d->DataRangesCount + d->MediumsCount) * sizeof(ULONG);
        dataBytes += (d->Category ? sizeof(GUID) : 0) + 2 * sizeof(GUID) * d->DataRangesCount +
                     d->MediumsCount * sizeof(KSPIN_MEDIUM);
        if (mainBytes + dataBytes > AVS_MAX_BUFFER) return STATUS_INTEGER_OVERFLOW;
        for (j = 0; j < d->DataRangesCount; ++j)
            if (!d->DataRanges[j] || d->DataRanges[j]->FormatSize < sizeof(KSDATARANGE))
                return STATUS_INVALID_PARAMETER;
    }
    buffer = WkAvsAlloc(mainBytes + dataBytes);
    if (!buffer) return STATUS_INSUFFICIENT_RESOURCES;
    words = (PULONG)buffer;
    *words++ = 2;
    *words++ = 0x00600000UL; /* MERIT_NORMAL */
    *words++ = count;
    ++words; /* reserved */
    offset = mainBytes;
    for (i = 0; i < count; ++i) {
        const KSPIN_DESCRIPTOR_EX *pin = (const KSPIN_DESCRIPTOR_EX *)
            ((const UCHAR *)descriptor->PinDescriptors + i * descriptor->PinDescriptorSize);
        const KSPIN_DESCRIPTOR *d = &pin->PinDescriptor;
        ULONG flags = d->DataFlow == KSPIN_DATAFLOW_OUT ? 8 : 0;
        if (!pin->InstancesNecessary) flags |= 1; /* REG_PINFLAG_B_ZERO */
        if (pin->InstancesPossible > 1) flags |= 4;
        *words++ = 0x33697000UL | (UCHAR)('0' + i);
        *words++ = flags;
        *words++ = pin->InstancesPossible;
        *words++ = d->DataRangesCount;
        *words++ = d->MediumsCount;
        *words++ = d->Category != NULL;
        if (d->Category) *words++ = cacheAppend(buffer, &offset, d->Category, sizeof(GUID));
        for (j = 0; j < d->DataRangesCount; ++j) {
            const KSDATARANGE *r = d->DataRanges[j];
            *words++ = 0x33797400UL | (UCHAR)('0' + j);
            ++words; /* reserved */
            *words++ = cacheAppend(buffer, &offset, &r->MajorFormat, sizeof(GUID));
            *words++ = cacheAppend(buffer, &offset, &r->SubFormat, sizeof(GUID));
        }
        for (j = 0; j < d->MediumsCount; ++j)
            *words++ = cacheAppend(buffer, &offset, &d->Mediums[j], sizeof(KSPIN_MEDIUM));
    }
    RtlInitUnicodeString(&name, L"FilterData");
    for (i = 0; i < factory->LinkCount; ++i) {
        HANDLE key;
        status = openKey(&factory->Links[i], KEY_SET_VALUE, &key);
        if (!NT_SUCCESS(status)) break;
        status = ZwSetValueKey(key, &name, 0, REG_BINARY, buffer, offset);
        ZwClose(key);
        if (!NT_SUCCESS(status)) break;
    }
    WkAvsFree(buffer);
    return status;
#endif
}
