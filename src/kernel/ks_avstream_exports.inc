/* AVStream x86 export map (XP DDK 5.1.2600.1106, inc/crt/ks.h and
 * lib/wxp/i386/ks.lib, design record 0050). Rows are grouped by the state
 * they use. The step is the first implementation of that state. Until
 * then hosted loaders refuse the name and the early NT standalone image
 * exports a diagnostic stub.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* Owner, implementation step, external name, x86 stack bytes, return type,
 * parameters, stub failure. NTAPI is stdcall for every row. */

/* Control. */
WK_AVS_EXPORT(Control, 2, KsAcquireControl, 4, VOID,
    (PVOID Object), return)
WK_AVS_EXPORT(Control, 2, KsReleaseControl, 4, VOID,
    (PVOID Object), return)

/* Device. */
WK_AVS_EXPORT(Device, 2, KsInitializeDriver, 12, NTSTATUS,
    (PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPathName,
     const KSDEVICE_DESCRIPTOR* Descriptor), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(Device, 2, KsAcquireDevice, 4, VOID,
    (PKSDEVICE Device), return)
WK_AVS_EXPORT(Device, 2, KsReleaseDevice, 4, VOID,
    (PKSDEVICE Device), return)
WK_AVS_EXPORT(Device, 2, KsGetDevice, 4, PKSDEVICE,
    (PVOID Object), return NULL)

/* Factory. */
WK_AVS_EXPORT(Factory, 2, KsCreateFilterFactory, 32, NTSTATUS,
    (PDEVICE_OBJECT DeviceObject, const KSFILTER_DESCRIPTOR* Descriptor, PWCHAR RefString,
     PSECURITY_DESCRIPTOR SecurityDescriptor, ULONG CreateItemFlags,
     PFNKSFILTERFACTORYPOWER SleepCallback, PFNKSFILTERFACTORYPOWER WakeCallback,
     PKSFILTERFACTORY* FilterFactory), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(Factory, 2, KsFilterFactorySetDeviceClassesState, 8, NTSTATUS,
    (PKSFILTERFACTORY FilterFactory, BOOLEAN NewState), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(Factory, 2, KsFilterFactoryUpdateCacheData, 8, NTSTATUS,
    (PKSFILTERFACTORY FilterFactory, const KSFILTER_DESCRIPTOR *FilterDescriptor), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(Factory, 2, KsFreeObjectCreateItemsByContext, 8, NTSTATUS,
    (KSDEVICE_HEADER Header, PVOID Context), return STATUS_NOT_SUPPORTED)

/* Filter. */
WK_AVS_EXPORT(Filter, 2, KsFilterAddTopologyConnections, 12, NTSTATUS,
    (PKSFILTER Filter, ULONG NewConnectionsCount,
     const KSTOPOLOGY_CONNECTION * const NewTopologyConnections), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(Filter, 2, KsFilterCreatePinFactory, 12, NTSTATUS,
    (PKSFILTER Filter, const KSPIN_DESCRIPTOR_EX * const PinDescriptor, PULONG PinID), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(Filter, 2, KsFilterGetChildPinCount, 8, ULONG,
    (PKSFILTER Filter, ULONG PinId), return 0)
WK_AVS_EXPORT(Filter, 2, KsFilterGetFirstChildPin, 8, PKSPIN,
    (PKSFILTER Filter, ULONG PinId), return NULL)
WK_AVS_EXPORT(Filter, 2, KsGetFilterFromIrp, 4, PKSFILTER,
    (PIRP Irp), return NULL)
WK_AVS_EXPORT(Filter, 2, KsMergeAutomationTables, 16, NTSTATUS,
    (PKSAUTOMATION_TABLE* AutomationTableAB, PKSAUTOMATION_TABLE AutomationTableA,
     PKSAUTOMATION_TABLE AutomationTableB, KSOBJECT_BAG Bag), return STATUS_NOT_SUPPORTED)

/* Pin. */
WK_AVS_EXPORT(Pin, 2, KsGetPinFromIrp, 4, PKSPIN,
    (PIRP Irp), return NULL)
WK_AVS_EXPORT(Pin, 2, KsPinGetConnectedFilterInterface, 12, NTSTATUS,
    (PKSPIN Pin, const GUID* InterfaceId, PVOID* Interface), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(Pin, 2, KsPinGetConnectedPinDeviceObject, 4, PDEVICE_OBJECT,
    (PKSPIN Pin), return NULL)
WK_AVS_EXPORT(Pin, 2, KsPinGetConnectedPinFileObject, 4, PFILE_OBJECT,
    (PKSPIN Pin), return NULL)
WK_AVS_EXPORT(Pin, 2, KsPinGetConnectedPinInterface, 12, NTSTATUS,
    (PKSPIN Pin, const GUID* InterfaceId, PVOID* Interface), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(Pin, 2, KsPinGetNextSiblingPin, 4, PKSPIN,
    (PKSPIN Pin), return NULL)
WK_AVS_EXPORT(Pin, 2, KsPinGetParentFilter, 4, PKSFILTER,
    (PKSPIN Pin), return NULL)

/* ObjectTree. */
WK_AVS_EXPORT(ObjectTree, 2, KsGetFirstChild, 4, PVOID,
    (PVOID Object), return NULL)
WK_AVS_EXPORT(ObjectTree, 2, KsGetNextSibling, 4, PVOID,
    (PVOID Object), return NULL)
WK_AVS_EXPORT(ObjectTree, 2, KsGetObjectFromFileObject, 4, PVOID,
    (PFILE_OBJECT FileObject), return NULL)
WK_AVS_EXPORT(ObjectTree, 2, KsGetParent, 4, PVOID,
    (PVOID Object), return NULL)

/* ObjectBag. */
WK_AVS_EXPORT(ObjectBag, 2, KsAddItemToObjectBag, 12, NTSTATUS,
    (KSOBJECT_BAG ObjectBag, PVOID Item, PFNKSFREE Free), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(ObjectBag, 2, KsRemoveItemFromObjectBag, 12, ULONG,
    (KSOBJECT_BAG ObjectBag, PVOID Item, BOOLEAN Free), return 0)
WK_AVS_EXPORT(ObjectBag, 2, _KsEdit, 20, NTSTATUS,
    (KSOBJECT_BAG ObjectBag, PVOID* PointerToPointerToItem, ULONG NewSize, ULONG OldSize,
     ULONG Tag), return STATUS_NOT_SUPPORTED)

/* Automation. */
WK_AVS_EXPORT(Automation, 2, KsGetNodeIdFromIrp, 4, ULONG,
    (PIRP Irp), return MAXULONG)
WK_AVS_EXPORT(Automation, 2, KsHandleSizedListQuery, 16, NTSTATUS,
    (PIRP Irp, ULONG DataItemsCount, ULONG DataItemSize, const VOID* DataItems), return STATUS_NOT_SUPPORTED)

/* Event. */
WK_AVS_EXPORT(Event, 2, KsAddEvent, 8, VOID,
    (PVOID Object, PKSEVENT_ENTRY EventEntry), return)
WK_AVS_EXPORT(Event, 2, KsDefaultAddEventHandler, 12, NTSTATUS,
    (PIRP Irp, PKSEVENTDATA EventData, PKSEVENT_ENTRY EventEntry), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(Event, 2, KsGenerateEvent, 4, NTSTATUS,
    (PKSEVENT_ENTRY EventEntry), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(Event, 2, KsGenerateEvents, 28, VOID,
    (PVOID Object, const GUID* EventSet, ULONG EventId, ULONG DataSize, PVOID Data,
     PFNKSGENERATEEVENTCALLBACK CallBack, PVOID CallBackContext), return)

/* Worker. */
WK_AVS_EXPORT(Worker, 2, KsDecrementCountedWorker, 4, ULONG,
    (PKSWORKER Worker), return 0)
WK_AVS_EXPORT(Worker, 2, KsIncrementCountedWorker, 4, ULONG,
    (PKSWORKER Worker), return 0)
WK_AVS_EXPORT(Worker, 2, KsRegisterCountedWorker, 12, NTSTATUS,
    (WORK_QUEUE_TYPE WorkQueueType, PWORK_QUEUE_ITEM CountedWorkItem, PKSWORKER* Worker), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(Worker, 2, KsUnregisterWorker, 4, VOID,
    (PKSWORKER Worker), return)

/* File. */
WK_AVS_EXPORT(File, 2, KsQueryInformationFile, 16, NTSTATUS,
    (PFILE_OBJECT FileObject, PVOID FileInformation, ULONG Length,
     FILE_INFORMATION_CLASS FileInformationClass), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(File, 2, KsReadFile, 32, NTSTATUS,
    (PFILE_OBJECT FileObject, PKEVENT Event, PVOID PortContext, PIO_STATUS_BLOCK IoStatusBlock,
     PVOID Buffer, ULONG Length, ULONG Key, KPROCESSOR_MODE RequestorMode), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(File, 2, KsSynchronousIoControlDevice, 32, NTSTATUS,
    (PFILE_OBJECT FileObject, KPROCESSOR_MODE RequestorMode, ULONG IoControl, PVOID InBuffer,
     ULONG InSize, PVOID OutBuffer, ULONG OutSize, PULONG BytesReturned), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(File, 2, KsWriteFile, 32, NTSTATUS,
    (PFILE_OBJECT FileObject, PKEVENT Event, PVOID PortContext, PIO_STATUS_BLOCK IoStatusBlock,
     PVOID Buffer, ULONG Length, ULONG Key, KPROCESSOR_MODE RequestorMode), return STATUS_NOT_SUPPORTED)

/* Processing. */
WK_AVS_EXPORT(Processing, 3, KsFilterAcquireProcessingMutex, 4, VOID,
    (PKSFILTER Filter), return)
WK_AVS_EXPORT(Processing, 3, KsFilterAttemptProcessing, 8, VOID,
    (PKSFILTER Filter, BOOLEAN Asynchronous), return)
WK_AVS_EXPORT(Processing, 3, KsFilterReleaseProcessingMutex, 4, VOID,
    (PKSFILTER Filter), return)
WK_AVS_EXPORT(Processing, 3, KsPinAcquireProcessingMutex, 4, VOID,
    (PKSPIN Pin), return)
WK_AVS_EXPORT(Processing, 3, KsPinAttemptProcessing, 8, VOID,
    (PKSPIN Pin, BOOLEAN Asynchronous), return)
WK_AVS_EXPORT(Processing, 3, KsPinGetAndGate, 4, PKSGATE,
    (PKSPIN Pin), return NULL)
WK_AVS_EXPORT(Processing, 3, KsPinGetAvailableByteCount, 12, NTSTATUS,
    (PKSPIN Pin, PLONG InputDataBytes, PLONG OutputBufferBytes), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(Processing, 3, KsPinRegisterIrpCompletionCallback, 8, VOID,
    (PKSPIN Pin, PFNKSPINIRPCOMPLETION IrpCompletion), return)
WK_AVS_EXPORT(Processing, 3, KsPinReleaseProcessingMutex, 4, VOID,
    (PKSPIN Pin), return)
WK_AVS_EXPORT(Processing, 3, KsProcessPinUpdate, 4, BOOLEAN,
    (PKSPROCESSPIN ProcessPin), return FALSE)

/* StreamPointer. */
WK_AVS_EXPORT(StreamPointer, 3, KsPinGetLeadingEdgeStreamPointer, 8, PKSSTREAM_POINTER,
    (PKSPIN Pin, KSSTREAM_POINTER_STATE State), return NULL)
WK_AVS_EXPORT(StreamPointer, 3, KsStreamPointerAdvanceOffsets, 16, NTSTATUS,
    (PKSSTREAM_POINTER StreamPointer, ULONG InUsed, ULONG OutUsed, BOOLEAN Eject), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(StreamPointer, 3, KsStreamPointerAdvanceOffsetsAndUnlock, 16, VOID,
    (PKSSTREAM_POINTER StreamPointer, ULONG InUsed, ULONG OutUsed, BOOLEAN Eject), return)
WK_AVS_EXPORT(StreamPointer, 3, KsStreamPointerClone, 16, NTSTATUS,
    (PKSSTREAM_POINTER StreamPointer, PFNKSSTREAMPOINTER CancelCallback, ULONG ContextSize,
     PKSSTREAM_POINTER* CloneStreamPointer), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(StreamPointer, 3, KsStreamPointerDelete, 4, VOID,
    (PKSSTREAM_POINTER StreamPointer), return)
WK_AVS_EXPORT(StreamPointer, 3, KsStreamPointerGetIrp, 12, PIRP,
    (PKSSTREAM_POINTER StreamPointer, PBOOLEAN FirstFrameInIrp, PBOOLEAN LastFrameInIrp), return NULL)
WK_AVS_EXPORT(StreamPointer, 3, KsStreamPointerSetStatusCode, 8, NTSTATUS,
    (PKSSTREAM_POINTER StreamPointer, NTSTATUS Status), return STATUS_NOT_SUPPORTED)
WK_AVS_EXPORT(StreamPointer, 3, KsStreamPointerUnlock, 8, VOID,
    (PKSSTREAM_POINTER StreamPointer, BOOLEAN Eject), return)

/* Clock. */
WK_AVS_EXPORT(Clock, 3, KsPinGetReferenceClockInterface, 8, NTSTATUS,
    (PKSPIN Pin, PIKSREFERENCECLOCK* Interface), return STATUS_NOT_SUPPORTED)
