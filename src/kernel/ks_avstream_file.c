/* File forwarding and the COM-style KS control interface (record 0050).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "ks_avstream_private.h"

#if defined(WK_AVS_EARLY_NT) && !defined(WK_AVS_TEST)
#include "../host/hpure.h"
#include "wkpe.h"
#endif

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

/* The native supplement retains its own file forwarding path. */
#ifdef WK_AVS_NATIVE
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

#else
#ifdef WK_HOST
static VOID clearFileEvent(PKEVENT event)
{
    typedef VOID (NTAPI *CLEAR_EVENT)(PKEVENT);
    /* The host uses KeResetEvent if the kernel lacks KeClearEvent. */
    CLEAR_EVENT clear = (CLEAR_EVENT)WhResolveImport("ntoskrnl.exe", "KeClearEvent");
    clear(event);
}
#elif defined(WK_AVS_EARLY_NT)
/* NT 3.1 exports KeResetEvent. Its previous-state result is unused. */
#define clearFileEvent KeResetEvent
#else
#define clearFileEvent KeClearEvent
#endif

static VOID referenceFileObject(PVOID object)
{
#if defined(WK_HOST) || defined(WK_AVS_EARLY_NT)
    /* The pre-NT 4 object manager exposes the reference-by-pointer entry. */
    ObReferenceObjectByPointer(object, 0, NULL, KernelMode);
#else
    ObReferenceObject(object);
#endif
}

#ifdef WK_AVS_EARLY_NT
/* The x86 scheduler's entry predates the DDK's ExGetPreviousMode name. */
NTKERNELAPI KPROCESSOR_MODE NTAPI KeGetPreviousMode(VOID);
#endif

static BOOLEAN fastIoAllowed(KPROCESSOR_MODE mode)
{
    if (mode != KernelMode) return TRUE;
#ifdef WK_HOST
    {
        typedef KPROCESSOR_MODE (NTAPI *PREVIOUS_MODE)(VOID);
        PREVIOUS_MODE previous = (PREVIOUS_MODE)WhResolveImport("ntoskrnl.exe", "KeGetPreviousMode");
        /* On NT 3.x the scheduler exports the previous-mode getter. */
        return previous && previous() == KernelMode;
    }
#elif defined(WK_AVS_EARLY_NT)
    return KeGetPreviousMode() == KernelMode;
#else
    return ExGetPreviousMode() == KernelMode;
#endif
}

#ifdef WK_AVS_EARLY_NT
#define AVS_NT_USER_LIMIT 0x7fff0000UL
#define AVS_NT_4GT_USER_LIMIT 0xbfff0000UL

#ifdef WK_AVS_TEST
ULONG WkAvsTestUserProbeLimit(VOID);
#define userProbeLimit WkAvsTestUserProbeLimit
#else
static int readKernelHeader(void *context, unsigned long address, void *out, unsigned long length)
{
    if (address < *(const ULONG_PTR *)context) return 0;
    __try {
        RtlCopyMemory(out, (PVOID)(ULONG_PTR)address, length);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
    return 1;
}

/* The NT 3.x x86 probes use the fixed 2 GB user split. NT 4 can use
 * 4GT and exports its live boundary as MmUserProbeAddress. The early
 * NT intersection has no routine for optional kernel export lookup.
 * Find the running image from a resident import as WDMHOST does.
 * Called inside probeFileBuffer's exception frame. */
static ULONG userProbeLimit(VOID)
{
    ULONG_PTR anchor = (ULONG_PTR)KeGetPreviousMode;
    /* Keep the scan above the user range even if the image header is missing. */
    ULONG_PTR floor = anchor >= 0xc0000000UL ? 0xc0000000UL : 0x80000000UL;
    unsigned long size;
    const UCHAR *base = (const UCHAR *)WhScanImage(anchor, readKernelHeader, &floor, &size);
    const IMAGE_NT_HEADERS *nt;
    const IMAGE_DATA_DIRECTORY *directory;
    const IMAGE_EXPORT_DIRECTORY *exports;
    const ULONG *names, *functions;
    const USHORT *ordinals;
    ULONG i, rva;

    if (!base) return 0;
    nt = (const IMAGE_NT_HEADERS *)(base + ((const IMAGE_DOS_HEADER *)base)->e_lfanew);
    directory = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    rva = directory->VirtualAddress;
    /* The table is the running kernel's own loader-validated export table. */
    exports = (const IMAGE_EXPORT_DIRECTORY *)(base + rva);
    names = (const ULONG *)(base + exports->AddressOfNames);
    ordinals = (const USHORT *)(base + exports->AddressOfNameOrdinals);
    functions = (const ULONG *)(base + exports->AddressOfFunctions);
    for (i = 0; i < exports->NumberOfNames; ++i) {
        static const char name[] = "MmUserProbeAddress";
        if (RtlCompareMemory(base + names[i], name, sizeof(name)) == sizeof(name)) {
            ULONG cell = functions[ordinals[i]];
            if (cell > size - sizeof(ULONG) || cell % sizeof(ULONG) ||
                (cell >= rva && cell - rva < directory->Size))
                return 0;
            return *(const ULONG *)(base + cell);
        }
    }
    return AVS_NT_USER_LIMIT;
}
#endif

static NTSTATUS probeReadRange(PVOID buffer, ULONG length, ULONG alignment)
{
    ULONG_PTR first = (ULONG_PTR)buffer, last;
    ULONG limit;

    if (!length) return STATUS_SUCCESS;
    if (first & (alignment - 1)) return STATUS_DATATYPE_MISALIGNMENT;
    last = first + (length - 1);
    if (last < first || last >= AVS_NT_4GT_USER_LIMIT) return STATUS_ACCESS_VIOLATION;
    if (last < AVS_NT_USER_LIMIT) return STATUS_SUCCESS;
    limit = userProbeLimit();
    /* If the kernel boundary cannot be read, do not guess in the 4GT range. */
    if (!limit) return STATUS_NOT_SUPPORTED;
    return last < limit ? STATUS_SUCCESS : STATUS_ACCESS_VIOLATION;
}
#endif

#ifdef WK_AVS_TEST
NTSTATUS WkAvsTestProbeFileBuffer(PVOID buffer, ULONG length, BOOLEAN writeAccess);
#ifdef WK_AVS_EARLY_NT
NTSTATUS WkAvsTestProbeReadRange(PVOID buffer, ULONG length, ULONG alignment)
{
    return probeReadRange(buffer, length, alignment);
}
#endif
#else
static NTSTATUS probeFileBuffer(PVOID buffer, ULONG length, BOOLEAN writeAccess)
{
    __try {
        if (writeAccess) ProbeForWrite(buffer, length, 1);
        else {
#if defined(WK_HOST)
            typedef VOID (NTAPI *READ_PROBE)(const VOID *, ULONG, ULONG);
            READ_PROBE probe = (READ_PROBE)WhResolveImport("ntoskrnl.exe", "ProbeForRead");
            probe(buffer, length, 1);
#elif defined(WK_AVS_EARLY_NT)
            NTSTATUS status = probeReadRange(buffer, length, 1);
            if (status != STATUS_SUCCESS) ExRaiseStatus(status);
#else
            ProbeForRead(buffer, length, 1);
#endif
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
    return STATUS_SUCCESS;
}
#endif

static NTSTATUS transfer(PFILE_OBJECT file, PKEVENT event, PVOID port, PIO_STATUS_BLOCK io,
                          PVOID buffer, ULONG length, ULONG key, KPROCESSOR_MODE mode, UCHAR major)
{
    PDEVICE_OBJECT device;
    PIRP irp;
    PIO_STACK_LOCATION next;
    NTSTATUS status;
    BOOLEAN read = (BOOLEAN)(major == IRP_MJ_READ);

    if (event) clearFileEvent(event);
    if (length && mode != KernelMode) {
#ifdef WK_AVS_TEST
#ifdef WK_AVS_EARLY_NT
        status = read ? STATUS_SUCCESS : probeReadRange(buffer, length, 1);
        if (status != STATUS_SUCCESS) return status;
#endif
        status = WkAvsTestProbeFileBuffer(buffer, length, read);
#else
        status = probeFileBuffer(buffer, length, read);
#endif
        if (status != STATUS_SUCCESS) return status;
    }

    device = IoGetRelatedDeviceObject(file);
    if (file->PrivateCacheMap && fastIoAllowed(mode)) {
        PFAST_IO_DISPATCH fast = device->DriverObject->FastIoDispatch;
        /* XP trusts the file system's Fast I/O table once the file is cached. */
        if (read) {
            if (fast->FastIoRead(file, &file->CurrentByteOffset, length, TRUE, key, buffer, io, device) &&
                (io->Status == STATUS_SUCCESS || io->Status == STATUS_BUFFER_OVERFLOW ||
                 io->Status == STATUS_END_OF_FILE))
                return io->Status;
        } else if (fast->FastIoWrite(file, &file->CurrentByteOffset, length, TRUE, key, buffer, io, device) &&
                   io->Status == STATUS_SUCCESS) {
            return STATUS_SUCCESS;
        }
    }

    clearFileEvent(&file->Event);
    irp = IoBuildSynchronousFsdRequest(major, device, buffer, length, &file->CurrentByteOffset, event, io);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->RequestorMode = mode;
    irp->Tail.Overlay.OriginalFileObject = file;
    irp->Overlay.AsynchronousParameters.UserApcContext = port;
    next = IoGetNextIrpStackLocation(irp);
    if (read) next->Parameters.Read.Key = key;
    else next->Parameters.Write.Key = key;
    next->FileObject = file;
    if (event) referenceFileObject(event);
    referenceFileObject(file);
    status = IoCallDriver(device, irp);
    if (status == STATUS_PENDING && (file->Flags & FO_SYNCHRONOUS_IO)) {
        KeWaitForSingleObject(&file->Event, Executive, mode, FALSE, NULL);
        status = file->FinalStatus;
    }
    return status;
}

#endif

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
#ifdef WK_AVS_NATIVE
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
#else
    device = IoGetRelatedDeviceObject(file);
    if (fastIoAllowed(mode)) {
        PFAST_IO_DISPATCH fast = device->DriverObject->FastIoDispatch;
        if (fast && fast->FastIoDeviceControl &&
            fast->FastIoDeviceControl(file, TRUE, in, inSize, out, outSize, code, &io, device)) {
            *returned = (ULONG)io.Information;
            return io.Status;
        }
    }

    KeInitializeEvent(&done, NotificationEvent, FALSE);
    irp = IoBuildDeviceIoControlRequest(code, device, in, inSize, out, outSize, FALSE, &done, &io);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    irp->RequestorMode = mode;
    irp->Tail.Overlay.OriginalFileObject = file;
    referenceFileObject(file);
    irp->Flags |= IRP_SYNCHRONOUS_API;
    next = IoGetNextIrpStackLocation(irp);
    next->FileObject = file;
    status = IoCallDriver(device, irp);
    if (status == STATUS_PENDING) {
        KeWaitForSingleObject(&done, Suspended, KernelMode, FALSE, NULL);
        status = io.Status;
    }
    *returned = (ULONG)io.Information;
    return status;
#endif
}

static NTSTATUS NTAPI queryDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    (void)device;
    (void)irp;
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* FAST_IO_DISPATCH in the Windows 2000 DDK ntddk.h is sized by the driver.
 * Older or partial tables need not contain both query entries. */
#define HAS_FAST_IO(table, member) ((table) && \
    (table)->SizeOfFastIoDispatch >= FIELD_OFFSET(FAST_IO_DISPATCH, member) + sizeof((table)->member) && \
    (table)->member)

NTSTATUS NTAPI KsQueryInformationFile(PFILE_OBJECT file, PVOID info, ULONG length, FILE_INFORMATION_CLASS type)
{
    PDEVICE_OBJECT device;
    PFAST_IO_DISPATCH fast;
    IO_STATUS_BLOCK io;
    PIO_STACK_LOCATION next;
    KEVENT done;
    PIRP irp;
    NTSTATUS status;
    if (!file || !info || !length) return STATUS_INVALID_PARAMETER;
    status = ObReferenceObjectByPointer(file, 0, NULL, KernelMode);
    if (!NT_SUCCESS(status)) return status;
    device = IoGetRelatedDeviceObject(file);
    fast = device->DriverObject ? device->DriverObject->FastIoDispatch : NULL;
    if ((type == FileBasicInformation && length >= sizeof(FILE_BASIC_INFORMATION) &&
         HAS_FAST_IO(fast, FastIoQueryBasicInfo) &&
         fast->FastIoQueryBasicInfo(file, TRUE, info, &io, device)) ||
        (type == FileStandardInformation && length >= sizeof(FILE_STANDARD_INFORMATION) &&
         HAS_FAST_IO(fast, FastIoQueryStandardInfo) &&
         fast->FastIoQueryStandardInfo(file, TRUE, info, &io, device))) {
        ObDereferenceObject(file);
        return io.Status;
    }
    irp = IoAllocateIrp(device->StackSize, FALSE);
    if (!irp) {
        ObDereferenceObject(file);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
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
    ObDereferenceObject(file);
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

/* Keep the control interface's optional count and buffer validation. */
static NTSTATUS controlIoctl(AVS_CONTROL *self, ULONG code, PVOID in, ULONG inSize,
                             PVOID out, ULONG outSize, PULONG returned)
{
    ULONG ignored;
    if (!returned) returned = &ignored;
    *returned = 0;
    if ((inSize && !in) || (outSize && !out)) return STATUS_INVALID_PARAMETER;
    return KsSynchronousIoControlDevice(self->File, KernelMode, code, in, inSize, out, outSize, returned);
}

static NTSTATUS NTAPI controlProperty(AVS_CONTROL *self, PKSIDENTIFIER id, ULONG input,
                                      PVOID data, ULONG bytes, PULONG returned)
{
    return controlIoctl(self, IOCTL_KS_PROPERTY, id, input, data, bytes, returned);
}

static NTSTATUS NTAPI controlMethod(AVS_CONTROL *self, PKSIDENTIFIER id, ULONG input,
                                    PVOID data, ULONG bytes, PULONG returned)
{
    return controlIoctl(self, IOCTL_KS_METHOD, id, input, data, bytes, returned);
}

static NTSTATUS NTAPI controlEvent(AVS_CONTROL *self, PKSIDENTIFIER id, ULONG input,
                                   PVOID data, ULONG bytes, PULONG returned)
{
    if (!id)
        return controlIoctl(self, IOCTL_KS_DISABLE_EVENT, data, bytes, NULL, 0, returned);
    return controlIoctl(self, IOCTL_KS_ENABLE_EVENT, id, input, data, bytes, returned);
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

static NTSTATUS peerInterface(PFILE_OBJECT file, const GUID *iid, PVOID *out, AVS_TYPE type)
{
    AVS_CONTROL *self;
    NTSTATUS status;
    if (!out) return STATUS_INVALID_PARAMETER;
    *out = NULL;
    if (!file || (!WkAvsGuid(iid, &controlId) && !WkAvsGuid(iid, &unknownId))) return STATUS_NOINTERFACE;
    if (!WkAvsVerifyPeer(file, type)) return STATUS_NOINTERFACE;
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
    PFILE_OBJECT file = KsPinGetConnectedPinFileObject(pin);
    return peerInterface(file, iid, out, AvsPin);
}

NTSTATUS NTAPI KsPinGetConnectedFilterInterface(PKSPIN pin, const GUID *iid, PVOID *out)
{
    PFILE_OBJECT peer = KsPinGetConnectedPinFileObject(pin);
    AVS_OBJECT *object = WkAvsFromFile(peer);
    return peerInterface(object && object->Filter ? object->Filter->File : NULL, iid, out, AvsFilter);
}

#ifdef WK_AVS_VMM
NTSTATUS NTAPI DllInitialize(PUNICODE_STRING path)
{
    (void)path;
    return STATUS_SUCCESS;
}
#endif

#ifndef WK_AVS_EARLY_NT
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
#endif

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
