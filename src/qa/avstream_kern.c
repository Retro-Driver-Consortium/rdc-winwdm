/* Kernel services added by the AVStream host fixture to the stream harness.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#include "kern.h"
#include <assert.h>

/* The slots hold type pointers. Each mock type's first word is a decoy. */
static POBJECT_TYPE decoyType;
static POBJECT_TYPE fileType = (POBJECT_TYPE)&decoyType;
static POBJECT_TYPE eventType = (POBJECT_TYPE)&decoyType;
static POBJECT_TYPE semaphoreType = (POBJECT_TYPE)&decoyType;
POBJECT_TYPE *IoFileObjectType = &fileType;
POBJECT_TYPE *ExEventObjectType = &eventType;
POBJECT_TYPE *ExSemaphoreObjectType = &semaphoreType;
unsigned AvsIrps;
unsigned AvsFailIrpAt;
unsigned AvsReferences;
unsigned AvsCacheWrites;
unsigned AvsMapFaultAt;
BOOLEAN AvsSemaphoreLimit;
HANDLE AvsSemaphoreHandle;

#ifdef WK_AVS_NATIVE_TEST
BOOLEAN WkW120UsesNtTypeImports(void) { return FALSE; }
#endif

NTSTATUS WkAvsTestNativeMap(PMDL mdl, KPROCESSOR_MODE mode, LOCK_OPERATION op, PVOID *mapped)
{
    MmProbeAndLockPages(mdl, mode, op);
    if (!(mdl->MdlFlags & MDL_PAGES_LOCKED)) return STATUS_INVALID_USER_BUFFER;
    if (AvsMapFaultAt && !--AvsMapFaultAt) return STATUS_ACCESS_VIOLATION;
    *mapped = MmMapLockedPages(mdl, KernelMode);
    return *mapped ? STATUS_SUCCESS : STATUS_INSUFFICIENT_RESOURCES;
}

NTSTATUS WkAvsTestNativeSemaphore(PVOID target, KPRIORITY increment, LONG adjustment)
{
    if (AvsSemaphoreLimit) return STATUS_SEMAPHORE_LIMIT_EXCEEDED;
    KeReleaseSemaphore(target, increment, adjustment, FALSE);
    return STATUS_SUCCESS;
}

ULONG KeQueryTimeIncrement(void) { return 10000; }
VOID KeQueryTickCount(PLARGE_INTEGER ticks) { ticks->QuadPart = K_Now() / KeQueryTimeIncrement(); }
VOID KeQuerySystemTime(PLARGE_INTEGER time) { time->QuadPart = 10000000 + K_Now(); }
LARGE_INTEGER RtlExtendedIntegerMultiply(LARGE_INTEGER number, LONG multiplier)
{
    number.QuadPart *= multiplier;
    return number;
}

PIRP IoAllocateIrp(CCHAR depth, BOOLEAN quota)
{
    PIRP irp;
    (void)quota;
    if (AvsFailIrpAt && !--AvsFailIrpAt) return NULL;
    irp = K_NewIrp();
    irp->StackCount = depth;
    irp->CurrentLocation = depth + 1;
    ++AvsIrps;
    return irp;
}

VOID IoFreeIrp(PIRP irp)
{
    K_RequireIrql("IoFreeIrp", K_PassiveTeardown ? PASSIVE_LEVEL : DISPATCH_LEVEL);
    assert(AvsIrps);
    --AvsIrps;
    K_FreeIrp(irp);
}

BOOLEAN IoCancelIrp(PIRP irp)
{
    BOOLEAN had = irp->CancelRoutine != NULL;
    K_CancelIrp(irp);
    return had;
}

LONG KeResetEvent(PKEVENT event)
{
    LONG old = event->State;
    event->State = 0;
    return old;
}
VOID KeClearEvent(PKEVENT event) { KeResetEvent(event); }

VOID KeInitializeMutex(PKMUTEX mutex, ULONG level)
{
    mutex->Level = level;
    mutex->Magic = K_MAGIC_MUTEX;
    mutex->Type = SynchronizationEvent;
    mutex->State = 1;
    mutex->Depth = 0;
    mutex->Owner = NULL;
}

LONG KeReleaseMutex(PKMUTEX mutex, BOOLEAN wait)
{
    (void)wait;
    assert(mutex->Owner == K_ThreadCurrent());
    assert(mutex->Depth);
    if (!--mutex->Depth) {
        mutex->Owner = NULL;
        KeSetEvent((PKEVENT)mutex, 0, FALSE);
    }
    return 0;
}

LONG KeReleaseSemaphore(PVOID object, KPRIORITY priority, LONG count, BOOLEAN wait)
{
    (void)count;
    return KeSetEvent(object, priority, wait);
}

static VOID runWork(PVOID context)
{
    PWORK_QUEUE_ITEM item = context;
    VOID (*run)(PVOID) = item->WorkerRoutine;
    PVOID arg = item->Parameter;
    item->Link.Flink = NULL;
    run(arg);
}

VOID ExQueueWorkItem(PWORK_QUEUE_ITEM item, WORK_QUEUE_TYPE queue)
{
    (void)queue;
    assert(!item->Link.Flink);
    item->Link.Flink = &item->Link;
    K_Spawn("executive work", runWork, item);
}

NTSTATUS ObReferenceObjectByHandle(HANDLE handle, ACCESS_MASK mask, POBJECT_TYPE type,
                                  KPROCESSOR_MODE mode, PVOID *object, PVOID info)
{
    POBJECT_TYPE expected = (POBJECT_TYPE)&fileType;
    (void)info;
    if (!handle) return STATUS_INVALID_PARAMETER;
    if (mask == EVENT_MODIFY_STATE)
        expected = (POBJECT_TYPE)(handle == AvsSemaphoreHandle ? &semaphoreType : &eventType);
    if (type != expected) return STATUS_OBJECT_TYPE_MISMATCH;
    *object = handle;
    return ObReferenceObjectByPointer(handle, 0, type, mode);
}

NTSTATUS ObReferenceObjectByPointer(PVOID object, ACCESS_MASK mask, POBJECT_TYPE type, KPROCESSOR_MODE mode)
{
    (void)mask;
    (void)type;
    (void)mode;
    if (!object) return STATUS_INVALID_PARAMETER;
    ++AvsReferences;
    return STATUS_SUCCESS;
}

LONG ObDereferenceObject(PVOID object)
{
    assert(object && AvsReferences);
    return --AvsReferences;
}

PDEVICE_OBJECT IoGetRelatedDeviceObject(PFILE_OBJECT file) { return file->DeviceObject; }

static NTSTATUS builderDone(PDEVICE_OBJECT dev, PIRP irp, PVOID context)
{
    PKEVENT event = irp->UserEvent;
    (void)dev;
    (void)context;
    *irp->UserIosb = irp->IoStatus;
    IoFreeIrp(irp);
    KeSetEvent(event, 0, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

PIRP IoBuildSynchronousFsdRequest(ULONG major, PDEVICE_OBJECT device, PVOID buffer, ULONG bytes,
                                  PLARGE_INTEGER offset, PKEVENT event, PIO_STATUS_BLOCK iosb)
{
    PIRP irp = IoAllocateIrp(device->StackSize, FALSE);
    PIO_STACK_LOCATION stack;
    if (!irp) return NULL;
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = (UCHAR)major;
    stack->Parameters.Read.Length = bytes;
    stack->Parameters.Read.ByteOffset = *offset;
    irp->UserBuffer = buffer;
    irp->UserIosb = iosb;
    irp->UserEvent = event;
    return irp;
}

PIRP IoBuildDeviceIoControlRequest(ULONG code, PDEVICE_OBJECT device, PVOID in, ULONG inSize,
                                    PVOID out, ULONG outSize, BOOLEAN internal,
                                    PKEVENT event, PIO_STATUS_BLOCK iosb)
{
    PIRP irp = IoAllocateIrp(device->StackSize, FALSE);
    PIO_STACK_LOCATION next;
    if (!irp) return NULL;
    next = IoGetNextIrpStackLocation(irp);
    next->MajorFunction = internal ? IRP_MJ_INTERNAL_DEVICE_CONTROL : IRP_MJ_DEVICE_CONTROL;
    next->Parameters.DeviceIoControl.IoControlCode = code;
    next->Parameters.DeviceIoControl.Type3InputBuffer = in;
    next->Parameters.DeviceIoControl.InputBufferLength = inSize;
    next->Parameters.DeviceIoControl.OutputBufferLength = outSize;
    irp->UserBuffer = out;
    irp->UserIosb = iosb;
    irp->UserEvent = event;
    IoSetCompletionRoutine(irp, builderDone, NULL, TRUE, TRUE, TRUE);
    return irp;
}

NTSTATUS IoOpenDeviceInterfaceRegistryKey(PUNICODE_STRING link, ACCESS_MASK access, PHANDLE key)
{
    (void)access;
    *key = link;
    return STATUS_SUCCESS;
}

NTSTATUS ZwSetValueKey(HANDLE key, PUNICODE_STRING name, ULONG title, ULONG type, PVOID data, ULONG length)
{
    (void)name;
    assert(key && !title && type == REG_BINARY && length >= 16 && *(ULONG *)data == 2);
    ++AvsCacheWrites;
    return STATUS_SUCCESS;
}

NTSTATUS ZwCreateFile(PHANDLE result, ACCESS_MASK access, OBJECT_ATTRIBUTES *name, PIO_STATUS_BLOCK io,
                      PVOID size, ULONG attrs, ULONG share, ULONG disposition, ULONG options, PVOID ea, ULONG eaSize)
{
    (void)result; (void)access; (void)name; (void)io; (void)size; (void)attrs;
    (void)share; (void)disposition; (void)options; (void)ea; (void)eaSize;
    return STATUS_NOT_SUPPORTED;
}
