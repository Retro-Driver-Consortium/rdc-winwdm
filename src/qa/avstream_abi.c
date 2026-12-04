/* Target-only XP x86 ABI checks for design record 0050.
 * Expected layouts and callback forms are from the XP DDK 5.1.2600.1106
 * inc/crt/ks.h under x86 /Zp8 and /Gz.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define _KSDDK_
#include "../kernel/nt_legacy.h"
#ifdef WK_AVS_XP_REFERENCE
/* The XP KS header enables its COM interfaces after IUnknown. */
#include <punknown.h>
#endif
#include <ks.h>
#ifndef WK_AVS_XP_REFERENCE
#include "../kernel/ks_avstream.h"
#endif

#define SIZE(type, size) typedef char size_##type[(sizeof(type) == (size)) ? 1 : -1]
#define OFFSET(type, field, offset) \
    typedef char offset_##type##_##field[(FIELD_OFFSET(type, field) == (offset)) ? 1 : -1]

SIZE(KSDEVICE, 36);
OFFSET(KSDEVICE, Descriptor, 0);
OFFSET(KSDEVICE, Bag, 4);
OFFSET(KSDEVICE, Context, 8);
OFFSET(KSDEVICE, FunctionalDeviceObject, 12);
OFFSET(KSDEVICE, PhysicalDeviceObject, 16);
OFFSET(KSDEVICE, NextDeviceObject, 20);
OFFSET(KSDEVICE, Started, 24);
OFFSET(KSDEVICE, SystemPowerState, 28);
OFFSET(KSDEVICE, DevicePowerState, 32);

SIZE(KSFILTERFACTORY, 12);
OFFSET(KSFILTERFACTORY, FilterDescriptor, 0);
OFFSET(KSFILTERFACTORY, Bag, 4);
OFFSET(KSFILTERFACTORY, Context, 8);

SIZE(KSFILTER, 12);
OFFSET(KSFILTER, Descriptor, 0);
OFFSET(KSFILTER, Bag, 4);
OFFSET(KSFILTER, Context, 8);

SIZE(KSPIN, 112);
OFFSET(KSPIN, Descriptor, 0);
OFFSET(KSPIN, Bag, 4);
OFFSET(KSPIN, Context, 8);
OFFSET(KSPIN, Id, 12);
OFFSET(KSPIN, Communication, 16);
OFFSET(KSPIN, ConnectionIsExternal, 20);
OFFSET(KSPIN, ConnectionInterface, 24);
OFFSET(KSPIN, ConnectionMedium, 48);
OFFSET(KSPIN, ConnectionPriority, 72);
OFFSET(KSPIN, ConnectionFormat, 80);
OFFSET(KSPIN, AttributeList, 84);
OFFSET(KSPIN, StreamHeaderSize, 88);
OFFSET(KSPIN, DataFlow, 92);
OFFSET(KSPIN, DeviceState, 96);
OFFSET(KSPIN, ResetState, 100);
OFFSET(KSPIN, ClientState, 104);

SIZE(KSSTREAM_POINTER_OFFSET, 16);
OFFSET(KSSTREAM_POINTER_OFFSET, Data, 0);
OFFSET(KSSTREAM_POINTER_OFFSET, Mappings, 0);
OFFSET(KSSTREAM_POINTER_OFFSET, Alignment, 4);
OFFSET(KSSTREAM_POINTER_OFFSET, Count, 8);
OFFSET(KSSTREAM_POINTER_OFFSET, Remaining, 12);

SIZE(KSSTREAM_POINTER, 48);
OFFSET(KSSTREAM_POINTER, Context, 0);
OFFSET(KSSTREAM_POINTER, Pin, 4);
OFFSET(KSSTREAM_POINTER, StreamHeader, 8);
OFFSET(KSSTREAM_POINTER, Offset, 12);
OFFSET(KSSTREAM_POINTER, OffsetIn, 16);
OFFSET(KSSTREAM_POINTER, OffsetOut, 32);

SIZE(KSSTREAM_HEADER, 48);
OFFSET(KSSTREAM_HEADER, Size, 0);
OFFSET(KSSTREAM_HEADER, TypeSpecificFlags, 4);
OFFSET(KSSTREAM_HEADER, PresentationTime, 8);
OFFSET(KSSTREAM_HEADER, Duration, 24);
OFFSET(KSSTREAM_HEADER, FrameExtent, 32);
OFFSET(KSSTREAM_HEADER, DataUsed, 36);
OFFSET(KSSTREAM_HEADER, Data, 40);
OFFSET(KSSTREAM_HEADER, OptionsFlags, 44);

SIZE(KS_FRAMING_ITEM, 88);
SIZE(KSALLOCATOR_FRAMING, 24);
SIZE(KSALLOCATOR_FRAMING_EX, 112);
OFFSET(KSALLOCATOR_FRAMING_EX, FramingItem, 24);
SIZE(KSRESOLUTION, 16);
SIZE(KSCORRELATED_TIME, 16);
SIZE(KSCLOCK_FUNCTIONTABLE, 16);

SIZE(KSMAPPING, 16);
OFFSET(KSMAPPING, PhysicalAddress, 0);
OFFSET(KSMAPPING, ByteCount, 8);
OFFSET(KSMAPPING, Alignment, 12);

SIZE(KSPROCESSPIN, 40);
OFFSET(KSPROCESSPIN, Pin, 0);
OFFSET(KSPROCESSPIN, StreamPointer, 4);
OFFSET(KSPROCESSPIN, InPlaceCounterpart, 8);
OFFSET(KSPROCESSPIN, DelegateBranch, 12);
OFFSET(KSPROCESSPIN, CopySource, 16);
OFFSET(KSPROCESSPIN, Data, 20);
OFFSET(KSPROCESSPIN, BytesAvailable, 24);
OFFSET(KSPROCESSPIN, BytesUsed, 28);
OFFSET(KSPROCESSPIN, Flags, 32);
OFFSET(KSPROCESSPIN, Terminate, 36);

SIZE(KSPROCESSPIN_INDEXENTRY, 8);
OFFSET(KSPROCESSPIN_INDEXENTRY, Pins, 0);
OFFSET(KSPROCESSPIN_INDEXENTRY, Count, 4);

SIZE(KSGATE, 8);
OFFSET(KSGATE, Count, 0);
OFFSET(KSGATE, NextGate, 4);

SIZE(KSDEVICE_DESCRIPTOR, 16);
OFFSET(KSDEVICE_DESCRIPTOR, Dispatch, 0);
OFFSET(KSDEVICE_DESCRIPTOR, FilterDescriptorsCount, 4);
OFFSET(KSDEVICE_DESCRIPTOR, FilterDescriptors, 8);
OFFSET(KSDEVICE_DESCRIPTOR, Version, 12);

SIZE(KSDEVICE_DISPATCH, 56);
OFFSET(KSDEVICE_DISPATCH, Add, 0);
OFFSET(KSDEVICE_DISPATCH, Start, 4);
OFFSET(KSDEVICE_DISPATCH, PostStart, 8);
OFFSET(KSDEVICE_DISPATCH, QueryStop, 12);
OFFSET(KSDEVICE_DISPATCH, CancelStop, 16);
OFFSET(KSDEVICE_DISPATCH, Stop, 20);
OFFSET(KSDEVICE_DISPATCH, QueryRemove, 24);
OFFSET(KSDEVICE_DISPATCH, CancelRemove, 28);
OFFSET(KSDEVICE_DISPATCH, Remove, 32);
OFFSET(KSDEVICE_DISPATCH, QueryCapabilities, 36);
OFFSET(KSDEVICE_DISPATCH, SurpriseRemoval, 40);
OFFSET(KSDEVICE_DISPATCH, QueryPower, 44);
OFFSET(KSDEVICE_DISPATCH, SetPower, 48);
OFFSET(KSDEVICE_DISPATCH, QueryInterface, 52);

SIZE(KSFILTER_DESCRIPTOR, 64);
OFFSET(KSFILTER_DESCRIPTOR, Dispatch, 0);
OFFSET(KSFILTER_DESCRIPTOR, AutomationTable, 4);
OFFSET(KSFILTER_DESCRIPTOR, Version, 8);
OFFSET(KSFILTER_DESCRIPTOR, Flags, 12);
OFFSET(KSFILTER_DESCRIPTOR, ReferenceGuid, 16);
OFFSET(KSFILTER_DESCRIPTOR, PinDescriptorsCount, 20);
OFFSET(KSFILTER_DESCRIPTOR, PinDescriptorSize, 24);
OFFSET(KSFILTER_DESCRIPTOR, PinDescriptors, 28);
OFFSET(KSFILTER_DESCRIPTOR, CategoriesCount, 32);
OFFSET(KSFILTER_DESCRIPTOR, Categories, 36);
OFFSET(KSFILTER_DESCRIPTOR, NodeDescriptorsCount, 40);
OFFSET(KSFILTER_DESCRIPTOR, NodeDescriptorSize, 44);
OFFSET(KSFILTER_DESCRIPTOR, NodeDescriptors, 48);
OFFSET(KSFILTER_DESCRIPTOR, ConnectionsCount, 52);
OFFSET(KSFILTER_DESCRIPTOR, Connections, 56);
OFFSET(KSFILTER_DESCRIPTOR, ComponentId, 60);

SIZE(KSFILTER_DISPATCH, 16);
OFFSET(KSFILTER_DISPATCH, Create, 0);
OFFSET(KSFILTER_DISPATCH, Close, 4);
OFFSET(KSFILTER_DISPATCH, Process, 8);
OFFSET(KSFILTER_DISPATCH, Reset, 12);

SIZE(KSPIN_DESCRIPTOR, 48);
OFFSET(KSPIN_DESCRIPTOR, InterfacesCount, 0);
OFFSET(KSPIN_DESCRIPTOR, Interfaces, 4);
OFFSET(KSPIN_DESCRIPTOR, MediumsCount, 8);
OFFSET(KSPIN_DESCRIPTOR, Mediums, 12);
OFFSET(KSPIN_DESCRIPTOR, DataRangesCount, 16);
OFFSET(KSPIN_DESCRIPTOR, DataRanges, 20);
OFFSET(KSPIN_DESCRIPTOR, DataFlow, 24);
OFFSET(KSPIN_DESCRIPTOR, Communication, 28);
OFFSET(KSPIN_DESCRIPTOR, Category, 32);
OFFSET(KSPIN_DESCRIPTOR, Name, 36);
OFFSET(KSPIN_DESCRIPTOR, ConstrainedDataRangesCount, 40);
OFFSET(KSPIN_DESCRIPTOR, ConstrainedDataRanges, 44);
OFFSET(KSPIN_DESCRIPTOR, Reserved, 40);

SIZE(KSPIN_DESCRIPTOR_EX, 80);
OFFSET(KSPIN_DESCRIPTOR_EX, Dispatch, 0);
OFFSET(KSPIN_DESCRIPTOR_EX, AutomationTable, 4);
OFFSET(KSPIN_DESCRIPTOR_EX, PinDescriptor, 8);
OFFSET(KSPIN_DESCRIPTOR_EX, Flags, 56);
OFFSET(KSPIN_DESCRIPTOR_EX, InstancesPossible, 60);
OFFSET(KSPIN_DESCRIPTOR_EX, InstancesNecessary, 64);
OFFSET(KSPIN_DESCRIPTOR_EX, AllocatorFraming, 68);
OFFSET(KSPIN_DESCRIPTOR_EX, IntersectHandler, 72);

SIZE(KSPIN_DISPATCH, 40);
OFFSET(KSPIN_DISPATCH, Create, 0);
OFFSET(KSPIN_DISPATCH, Close, 4);
OFFSET(KSPIN_DISPATCH, Process, 8);
OFFSET(KSPIN_DISPATCH, Reset, 12);
OFFSET(KSPIN_DISPATCH, SetDataFormat, 16);
OFFSET(KSPIN_DISPATCH, SetDeviceState, 20);
OFFSET(KSPIN_DISPATCH, Connect, 24);
OFFSET(KSPIN_DISPATCH, Disconnect, 28);
OFFSET(KSPIN_DISPATCH, Clock, 32);
OFFSET(KSPIN_DISPATCH, Allocator, 36);

SIZE(KSCLOCK_DISPATCH, 16);
OFFSET(KSCLOCK_DISPATCH, SetTimer, 0);
OFFSET(KSCLOCK_DISPATCH, CancelTimer, 4);
OFFSET(KSCLOCK_DISPATCH, CorrelatedTime, 8);
OFFSET(KSCLOCK_DISPATCH, Resolution, 12);

SIZE(IKsReferenceClock, 4);
OFFSET(IKsReferenceClock, lpVtbl, 0);
SIZE(IKsReferenceClockVtbl, 36);
OFFSET(IKsReferenceClockVtbl, QueryInterface, 0);
OFFSET(IKsReferenceClockVtbl, AddRef, 4);
OFFSET(IKsReferenceClockVtbl, Release, 8);
OFFSET(IKsReferenceClockVtbl, GetTime, 12);
OFFSET(IKsReferenceClockVtbl, GetPhysicalTime, 16);
OFFSET(IKsReferenceClockVtbl, GetCorrelatedTime, 20);
OFFSET(IKsReferenceClockVtbl, GetCorrelatedPhysicalTime, 24);
OFFSET(IKsReferenceClockVtbl, GetResolution, 28);
OFFSET(IKsReferenceClockVtbl, GetState, 32);

SIZE(KSALLOCATOR_DISPATCH, 16);
OFFSET(KSALLOCATOR_DISPATCH, InitializeAllocator, 0);
OFFSET(KSALLOCATOR_DISPATCH, DeleteAllocator, 4);
OFFSET(KSALLOCATOR_DISPATCH, Allocate, 8);
OFFSET(KSALLOCATOR_DISPATCH, Free, 12);

SIZE(KSAUTOMATION_TABLE, 40);
OFFSET(KSAUTOMATION_TABLE, PropertySetsCount, 0);
OFFSET(KSAUTOMATION_TABLE, PropertyItemSize, 4);
OFFSET(KSAUTOMATION_TABLE, PropertySets, 8);
OFFSET(KSAUTOMATION_TABLE, MethodSetsCount, 12);
OFFSET(KSAUTOMATION_TABLE, MethodItemSize, 16);
OFFSET(KSAUTOMATION_TABLE, MethodSets, 20);
OFFSET(KSAUTOMATION_TABLE, EventSetsCount, 24);
OFFSET(KSAUTOMATION_TABLE, EventItemSize, 28);
OFFSET(KSAUTOMATION_TABLE, EventSets, 32);
OFFSET(KSAUTOMATION_TABLE, Alignment, 36);

SIZE(KSNODE_DESCRIPTOR, 16);
OFFSET(KSNODE_DESCRIPTOR, AutomationTable, 0);
OFFSET(KSNODE_DESCRIPTOR, Type, 4);
OFFSET(KSNODE_DESCRIPTOR, Name, 8);
OFFSET(KSNODE_DESCRIPTOR, Alignment, 12);

SIZE(KSPROPERTY_SET, 20);
OFFSET(KSPROPERTY_SET, PropertyItem, 8);
OFFSET(KSPROPERTY_SET, FastIoTable, 16);
SIZE(KSPROPERTY_ITEM, 40);
OFFSET(KSPROPERTY_ITEM, GetPropertyHandler, 4);
OFFSET(KSPROPERTY_ITEM, SetPropertyHandler, 16);
OFFSET(KSPROPERTY_ITEM, SupportHandler, 32);

SIZE(KSMETHOD_SET, 20);
OFFSET(KSMETHOD_SET, MethodItem, 8);
OFFSET(KSMETHOD_SET, FastIoTable, 16);
SIZE(KSMETHOD_ITEM, 24);
OFFSET(KSMETHOD_ITEM, MethodHandler, 4);
OFFSET(KSMETHOD_ITEM, SupportHandler, 16);

SIZE(KSEVENT_SET, 12);
OFFSET(KSEVENT_SET, EventItem, 8);
SIZE(KSEVENT_ITEM, 24);
OFFSET(KSEVENT_ITEM, AddHandler, 12);
OFFSET(KSEVENT_ITEM, RemoveHandler, 16);
OFFSET(KSEVENT_ITEM, SupportHandler, 20);

SIZE(KSALLOCATOR_FRAMING_EX, 112);
OFFSET(KSALLOCATOR_FRAMING_EX, OutputCompression, 8);
OFFSET(KSALLOCATOR_FRAMING_EX, FramingItem, 24);

/* Initializers require the exact argument, return and calling types even
 * for members that occupy indistinguishable pointer-sized layout slots. */
extern NTSTATUS __stdcall deviceAdd(PKSDEVICE);
extern NTSTATUS __stdcall deviceStart(PKSDEVICE, PIRP, PCM_RESOURCE_LIST, PCM_RESOURCE_LIST);
extern NTSTATUS __stdcall devicePostStart(PKSDEVICE);
extern NTSTATUS __stdcall deviceQuery(PKSDEVICE, PIRP);
extern VOID __stdcall deviceNotify(PKSDEVICE, PIRP);
extern NTSTATUS __stdcall deviceQueryCaps(PKSDEVICE, PIRP, PDEVICE_CAPABILITIES);
extern NTSTATUS __stdcall deviceQueryPower(PKSDEVICE, PIRP, DEVICE_POWER_STATE,
    DEVICE_POWER_STATE, SYSTEM_POWER_STATE, SYSTEM_POWER_STATE, POWER_ACTION);
extern VOID __stdcall deviceSetPower(PKSDEVICE, PIRP, DEVICE_POWER_STATE, DEVICE_POWER_STATE);
const KSDEVICE_DISPATCH avsDevice = {
    deviceAdd, deviceStart, devicePostStart, deviceQuery, deviceNotify, deviceNotify,
    deviceQuery, deviceNotify, deviceNotify, deviceQueryCaps, deviceNotify,
    deviceQueryPower, deviceSetPower, deviceQuery
};

extern NTSTATUS __stdcall filterIrp(PKSFILTER, PIRP);
extern NTSTATUS __stdcall filterProcess(PKSFILTER, PKSPROCESSPIN_INDEXENTRY);
extern NTSTATUS __stdcall filterReset(PKSFILTER);
const KSFILTER_DISPATCH avsFilter = { filterIrp, filterIrp, filterProcess, filterReset };

extern NTSTATUS __stdcall pinIrp(PKSPIN, PIRP);
extern NTSTATUS __stdcall pinProcess(PKSPIN);
extern VOID __stdcall pinNotify(PKSPIN);
extern NTSTATUS __stdcall pinSetFormat(PKSPIN, PKSDATAFORMAT, PKSMULTIPLE_ITEM,
    const KSDATARANGE *, const KSATTRIBUTE_LIST *);
extern NTSTATUS __stdcall pinSetState(PKSPIN, KSSTATE, KSSTATE);
extern BOOLEAN __stdcall pinSetTimer(PKSPIN, PKTIMER, LARGE_INTEGER, PKDPC);
extern BOOLEAN __stdcall pinCancelTimer(PKSPIN, PKTIMER);
extern LONGLONG __fastcall pinTime(PKSPIN, PLONGLONG);
extern VOID __stdcall pinResolution(PKSPIN, PKSRESOLUTION);
extern NTSTATUS __stdcall pinInitAllocator(PKSPIN, PKSALLOCATOR_FRAMING, PVOID *);
extern VOID __stdcall pinDeleteAllocator(PVOID);
extern PVOID __stdcall pinAlloc(PVOID);
extern VOID __stdcall pinFree(PVOID, PVOID);
extern NTSTATUS __stdcall clockQuery(PIKSREFERENCECLOCK, const GUID *const, PVOID *);
extern ULONG __stdcall clockRef(PIKSREFERENCECLOCK);
extern LONGLONG __stdcall clockTime(PIKSREFERENCECLOCK);
extern LONGLONG __stdcall clockCorrelated(PIKSREFERENCECLOCK, PLONGLONG);
extern NTSTATUS __stdcall clockResolution(PIKSREFERENCECLOCK, PKSRESOLUTION);
extern NTSTATUS __stdcall clockState(PIKSREFERENCECLOCK, PKSSTATE);
const IKsReferenceClockVtbl avsClockInterface = {
    clockQuery, clockRef, clockRef, clockTime, clockTime,
    clockCorrelated, clockCorrelated, clockResolution, clockState
};

const KSCLOCK_DISPATCH avsClock = { pinSetTimer, pinCancelTimer, pinTime, pinResolution };
const KSALLOCATOR_DISPATCH avsAllocator = { pinInitAllocator, pinDeleteAllocator, pinAlloc, pinFree };
const KSPIN_DISPATCH avsPin = {
    pinIrp, pinIrp, pinProcess, pinNotify, pinSetFormat, pinSetState,
    pinProcess, pinNotify, &avsClock, &avsAllocator
};

extern NTSTATUS __stdcall pinIntersect(PVOID, PIRP, PKSP_PIN, PKSDATARANGE,
    PKSDATARANGE, ULONG, PVOID, PULONG);
extern VOID __stdcall streamCancel(PKSSTREAM_POINTER);
#ifdef WK_AVS_XP_REFERENCE
/* The SDK declaration follows the compiler default. */
extern VOID freeItem(PVOID);
#else
/* Check the hosted callback even when the host's compiler default is -Gz. */
extern VOID __cdecl freeItem(PVOID);
#endif
extern BOOLEAN __stdcall eventCallback(PVOID, PKSEVENT_ENTRY);
extern VOID __stdcall factoryPower(PKSFILTERFACTORY, DEVICE_POWER_STATE);
extern VOID __stdcall pinComplete(PKSPIN, PIRP);
PFNKSINTERSECTHANDLEREX avsIntersect = pinIntersect;
PFNKSSTREAMPOINTER avsStreamCancel = streamCancel;
PFNKSFREE avsFreeItem = freeItem;
PFNKSGENERATEEVENTCALLBACK avsEvent = eventCallback;
PFNKSFILTERFACTORYPOWER avsFactory = factoryPower;
PFNKSPINIRPCOMPLETION avsPinComplete = pinComplete;
