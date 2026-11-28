/* Stand-in kernel streaming declarations for the host test of STREAM.SYS's
 * WDM side (src/qa/stream_kern_test.c): the DDK's names for what
 * src/kernel/stream.c reads of ks.h. The GUIDs' values are the test's own.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_STREAM_KERN_KS_H
#define WINWDM_QA_STREAM_KERN_KS_H

#define STATIC_KSPROPSETID_Pin 0x8c134960, 0x51ad, 0x11cf, { 0x87, 0x8a, 0x94, 0xf8, 0x01, 0xc1, 0x00, 0x00 }
#define STATIC_KSPROPSETID_Topology 0x720d4ac0, 0x7533, 0x11d0, { 0xa5, 0xd6, 0x28, 0xdb, 0x04, 0xc1, 0x00, 0x00 }
#define STATIC_KSPROPSETID_Connection 0x1d58c920, 0xac9b, 0x11cf, { 0xa5, 0xd6, 0x28, 0xdb, 0x04, 0xc1, 0x00, 0x00 }
#define STATIC_KSINTERFACESETID_Standard 0x1a8766a0, 0x62ce, 0x11cf, { 0xa5, 0xd6, 0x28, 0xdb, 0x04, 0xc1, 0x00, 0x00 }
#define STATIC_KSMEDIUMSETID_Standard 0x4747b320, 0x62ce, 0x11cf, { 0xa5, 0xd6, 0x28, 0xdb, 0x04, 0xc1, 0x00, 0x00 }
#define KSINTERFACE_STANDARD_STREAMING 0
#define KSMEDIUM_TYPE_ANYINSTANCE 0

typedef struct _KSIDENTIFIER {
    union {
        struct { GUID Set; ULONG Id; ULONG Flags; };
        LONGLONG Alignment;
    };
} KSIDENTIFIER, KSPROPERTY, *PKSPROPERTY, *PKSIDENTIFIER, KSPIN_INTERFACE, KSPIN_MEDIUM;

typedef struct { ULONG PriorityClass, PrioritySubClass; } KSPRIORITY;
typedef struct { KSPIN_INTERFACE Interface; KSPIN_MEDIUM Medium; ULONG PinId; HANDLE PinToHandle; KSPRIORITY Priority; } KSPIN_CONNECT, *PKSPIN_CONNECT;

typedef struct { ULONG FormatSize, Flags, SampleSize, Reserved; GUID MajorFormat, SubFormat, Specifier; } KSDATAFORMAT, *PKSDATAFORMAT, KSDATARANGE, *PKSDATARANGE;

typedef enum { KSPIN_DATAFLOW_IN = 1, KSPIN_DATAFLOW_OUT } KSPIN_DATAFLOW;
typedef enum { KSPIN_COMMUNICATION_NONE, KSPIN_COMMUNICATION_SINK, KSPIN_COMMUNICATION_SOURCE, KSPIN_COMMUNICATION_BOTH, KSPIN_COMMUNICATION_BRIDGE } KSPIN_COMMUNICATION;
typedef enum { KSSTATE_STOP, KSSTATE_ACQUIRE, KSSTATE_PAUSE, KSSTATE_RUN } KSSTATE, *PKSSTATE;

typedef struct {
    ULONG InterfacesCount;
    const KSPIN_INTERFACE *Interfaces;
    ULONG MediumsCount;
    const KSPIN_MEDIUM *Mediums;
    ULONG DataRangesCount;
    const PKSDATARANGE *DataRanges;
    KSPIN_DATAFLOW DataFlow;
    KSPIN_COMMUNICATION Communication;
    const GUID *Category;
    const GUID *Name;
    ULONG ConstrainedDataRangesCount;
    const PKSDATARANGE *ConstrainedDataRanges;
} KSPIN_DESCRIPTOR;

typedef struct { ULONG CategoriesCount; const GUID *Categories; ULONG TopologyNodesCount; const void *TopologyNodes; ULONG TopologyConnectionsCount; const void *TopologyConnections; } KSTOPOLOGY;

#define KSPROPERTY_TYPE_GET 0x00000001
#define KSPROPERTY_TYPE_SET 0x00000002
#define KSPROPERTY_TYPE_BASICSUPPORT 0x00000200
#define KSPROPERTY_PIN_CINSTANCES 0
#define KSPROPERTY_PIN_DATAINTERSECTION 4
#define KSPROPERTY_PIN_GLOBALCINSTANCES 8
#define KSPROPERTY_CONNECTION_STATE 0
#define KSPROPERTY_CONNECTION_DATAFORMAT 2
#define KSPROPERTY_CONNECTION_PROPOSEDATAFORMAT 4
#define IOCTL_KS_PROPERTY 0x002f0003UL
#define IOCTL_KS_WRITE_STREAM 0x002f8013UL
#define IOCTL_KS_READ_STREAM 0x002f4017UL

typedef struct { KSPROPERTY Property; ULONG PinId; ULONG Reserved; } KSP_PIN, *PKSP_PIN;
typedef struct { ULONG Size, Count; } KSMULTIPLE_ITEM, *PKSMULTIPLE_ITEM;
typedef struct { ULONG PossibleCount, CurrentCount; } KSPIN_CINSTANCES, *PKSPIN_CINSTANCES;
typedef struct { LONGLONG Time; ULONG Numerator, Denominator; } KSTIME;
typedef struct {
    ULONG Size, TypeSpecificFlags;
    KSTIME PresentationTime;
    LONGLONG Duration;
    ULONG FrameExtent, DataUsed;
    PVOID Data;
    ULONG OptionsFlags;
} KSSTREAM_HEADER, *PKSSTREAM_HEADER;

typedef struct { ULONG MembersFlags, MembersSize, MembersCount, Flags; } KSPROPERTY_MEMBERSHEADER;
typedef struct { KSPROPERTY_MEMBERSHEADER MembersHeader; const void *Members; } KSPROPERTY_MEMBERSLIST;
typedef struct { KSIDENTIFIER PropTypeSet; ULONG MembersListCount; const KSPROPERTY_MEMBERSLIST *MembersList; } KSPROPERTY_VALUES;
typedef NTSTATUS (*PFNKSHANDLER)(PIRP, PKSIDENTIFIER, PVOID);
typedef struct {
    ULONG PropertyId;
    union { PFNKSHANDLER GetPropertyHandler; BOOLEAN GetSupported; };
    ULONG MinProperty, MinData;
    union { PFNKSHANDLER SetPropertyHandler; BOOLEAN SetSupported; };
    const KSPROPERTY_VALUES *Values;
    ULONG RelationsCount;
    const void *Relations;
    PFNKSHANDLER SupportHandler;
    ULONG SerializedSize;
} KSPROPERTY_ITEM;
typedef struct { const GUID *Set; ULONG PropertiesCount; const KSPROPERTY_ITEM *PropertyItem; ULONG FastIoCount; const void *FastIoTable; } KSPROPERTY_SET, *PKSPROPERTY_SET;
typedef struct { ULONG AccessFlags, DescriptionSize; KSIDENTIFIER PropTypeSet; ULONG MembersListCount, Reserved; } KSPROPERTY_DESCRIPTION, *PKSPROPERTY_DESCRIPTION;


#define STATIC_KSPROPSETID_Clock 0xdf12a4c0,0xac17,0x11cf,{0xa5,0xd6,0x28,0xdb,4,0xc1,0,0}
#define KSSTRING_Clock L"{53172480-4791-11D0-A5D6-28DB04C10000}"
#define KSSTRING_Allocator L"{642F5D00-4791-11D0-A5D6-28DB04C10000}"
#define KSSTRING_Pin L"{146F1A80-4791-11D0-A5D6-28DB04C10000}"
#define KSMEDIUM_STANDARD_DEVIO 0
#define KSDATAFORMAT_ATTRIBUTES 2
#define KSDATARANGE_ATTRIBUTES 2
#define KSDATARANGE_REQUIRED_ATTRIBUTES 1
#define KSFILTER_NODE MAXULONG
#define IOCTL_KS_METHOD 0x002f000fUL
#define IOCTL_KS_ENABLE_EVENT 0x002f0007UL
#define IOCTL_KS_RESET_STATE 0x002f001bUL
#define IOCTL_KS_DISABLE_EVENT 0x002f000bUL
#define KSPROPERTY_TYPE_SETSUPPORT 0x100
#define KSPROPERTY_TYPE_TOPOLOGY 0x10000000
#define KSMETHOD_TYPE_SEND 1
#define KSMETHOD_TYPE_BASICSUPPORT 0x200
#define KSEVENT_TYPE_ENABLE 1
#define KSEVENT_TYPE_ONESHOT 2
#define KSEVENT_TYPE_ENABLEBUFFERED 4
#define KSEVENT_TYPE_SETSUPPORT 0x100
#define KSEVENT_TYPE_BASICSUPPORT 0x200
#define KSEVENT_TYPE_QUERYBUFFER 0x400
#define KSEVENT_TYPE_TOPOLOGY 0x10000000
#define KSEVENTF_EVENT_HANDLE 1
#define KSEVENTF_SEMAPHORE_HANDLE 2
#define KSEVENTF_EVENT_OBJECT 4
#define KSEVENTF_SEMAPHORE_OBJECT 8
#define KSEVENTF_DPC 16
#define KSEVENTF_WORKITEM 32
#define KSEVENT_ENTRY_DELETED 1
#define KSEVENT_ENTRY_ONESHOT 2
#define KSPROPERTY_PIN_CTYPES 1
#define KSPROPERTY_PIN_DATAFLOW 2
#define KSPROPERTY_PIN_DATARANGES 3
#define KSPROPERTY_PIN_INTERFACES 5
#define KSPROPERTY_PIN_MEDIUMS 6
#define KSPROPERTY_PIN_COMMUNICATION 7
#define KSPROPERTY_PIN_NECESSARYINSTANCES 9
#define KSPROPERTY_PIN_PHYSICALCONNECTION 10
#define KSPROPERTY_PIN_CATEGORY 11
#define KSPROPERTY_PIN_NAME 12
#define KSPROPERTY_PIN_CONSTRAINEDDATARANGES 13
#define KSPROPERTY_PIN_PROPOSEDATAFORMAT 14
#define KSPROPERTY_TOPOLOGY_CATEGORIES 0
#define KSPROPERTY_TOPOLOGY_NODES 1
#define KSPROPERTY_TOPOLOGY_CONNECTIONS 2
#define KSPROPERTY_TOPOLOGY_NAME 3
#define KSPROPERTY_CONNECTION_PRIORITY 1
#define KSPROPERTY_CONNECTION_ALLOCATORFRAMING_EX 6
#define STATIC_KSPROPSETID_Stream 0x65aaba60,0x98ae,0x11cf,{0xa1,0x0d,0,0x20,0xaf,0xd1,0x56,0xe4}
#define KSPROPERTY_STREAM_MASTERCLOCK 3
#define KSPROPERTY_CLOCK_TIME 0
#define KSPROPERTY_CLOCK_PHYSICALTIME 1
#define KSPROPERTY_CLOCK_CORRELATEDTIME 2
#define KSPROPERTY_CLOCK_CORRELATEDPHYSICALTIME 3
#define KSPROPERTY_CLOCK_RESOLUTION 4
#define KSPROPERTY_CLOCK_STATE 5
#define KSPROPERTY_CLOCK_FUNCTIONTABLE 6
typedef struct { LONGLONG Time, SystemTime; } KSCORRELATED_TIME, *PKSCORRELATED_TIME;
typedef struct { LONGLONG Granularity, Error; } KSRESOLUTION, *PKSRESOLUTION;
typedef struct {
    LONGLONG (*GetTime)(PFILE_OBJECT);
    LONGLONG (*GetPhysicalTime)(PFILE_OBJECT);
    LONGLONG (*GetCorrelatedTime)(PFILE_OBJECT, PLONGLONG);
    LONGLONG (*GetCorrelatedPhysicalTime)(PFILE_OBJECT, PLONGLONG);
} KSCLOCK_FUNCTIONTABLE;
#define KSSTREAM_HEADER_OPTIONSF_DATADISCONTINUITY 0x04
#define KSSTREAM_HEADER_OPTIONSF_TIMEVALID 0x10
#define KSSTREAM_HEADER_OPTIONSF_TIMEDISCONTINUITY 0x40
#define KSSTREAM_HEADER_OPTIONSF_DURATIONVALID 0x100
#define KSSTREAM_HEADER_OPTIONSF_ENDOFSTREAM 0x200
#define KSSTREAM_HEADER_OPTIONSF_LOOPEDDATA 0x80000000UL
typedef struct { ULONG CreateFlags; } KSCLOCK_CREATE;
typedef PVOID KSOBJECT_HEADER, KSDEVICE_HEADER;
typedef struct {
    PDRIVER_DISPATCH Create;
    PVOID Context;
    UNICODE_STRING ObjectClass;
    PSECURITY_DESCRIPTOR SecurityDescriptor;
    ULONG Flags;
} KSOBJECT_CREATE_ITEM;
#define KSCREATE_ITEM_WILDCARD 2
#define KSCREATE_ITEM_NOPARAMETERS 4
#define KSCREATE_ITEM_FREEONSTOP 8
typedef struct { KSPROPERTY Property; ULONG NodeId, Reserved; } KSP_NODE, *PKSP_NODE;
typedef struct { ULONG FromNode, FromNodePin, ToNode, ToNodePin; } KSTOPOLOGY_CONNECTION;
typedef struct { ULONG Unused; } KSATTRIBUTE_LIST, KSCOMPONENTID;
#define FILE_READ_DATA 1
#define KSALLOCATOR_OPTIONF_VALID 3
#define KSALLOCATOR_OPTIONF_SYSTEM_MEMORY 2
#define KSALLOCATOR_REQUIREMENTF_MUST_ALLOCATE 8
#define KSALLOCATOR_FLAG_DEVICE_SPECIFIC 0x20
#define STATIC_KSMEMORY_TYPE_SYSTEM 0x091bb638,0x603f,0x11d1,{0xb0,0x67,0,0xa0,0xc9,6,0x28,2}
#define STATIC_KSMEMORY_TYPE_KERNEL_NONPAGED 0x4a6d5fc4,0x7895,0x11d1,{0xb0,0x69,0,0xa0,0xc9,6,0x28,2}
#define STATIC_KSMETHODSETID_StreamAllocator 0xcf6e4341,0xec87,0x11cf,{0xa1,0x30,0,0x20,0xaf,0xd1,0x56,0xe4}
#define KSMETHOD_STREAMALLOCATOR_ALLOC 0
#define KSMETHOD_STREAMALLOCATOR_FREE 1
typedef struct {
    ULONG OptionsFlags;
    POOL_TYPE PoolType;
    ULONG Frames, FrameSize, FileAlignment, Reserved;
} KSALLOCATOR_FRAMING, *PKSALLOCATOR_FRAMING;
typedef struct { ULONG MinFrameSize, MaxFrameSize, Stepping; } KS_FRAMING_RANGE;
typedef struct { KS_FRAMING_RANGE Range; ULONG InPlaceWeight, NotInPlaceWeight; } KS_FRAMING_RANGE_WEIGHTED;
typedef struct {
    GUID MemoryType, BusType;
    ULONG MemoryFlags, BusFlags, Flags, Frames, FileAlignment, MemoryTypeWeight;
    KS_FRAMING_RANGE PhysicalRange;
    KS_FRAMING_RANGE_WEIGHTED FramingRange;
} KS_FRAMING_ITEM;
typedef struct { ULONG RatioNumerator, RatioDenominator, RatioConstantMargin; } KS_COMPRESSION;
typedef struct {
    ULONG CountItems, PinFlags;
    KS_COMPRESSION OutputCompression;
    ULONG PinWeight;
    KS_FRAMING_ITEM FramingItem[1];
} KSALLOCATOR_FRAMING_EX;
typedef enum { KSRESET_BEGIN, KSRESET_END } KSRESET;
typedef VOID (*PFNKSDELETEALLOCATOR)(PVOID);
typedef PVOID (*PFNKSDEFAULTALLOCATE)(PVOID);
typedef VOID (*PFNKSDEFAULTFREE)(PVOID, PVOID);
typedef NTSTATUS (*PFNKSINTERSECTHANDLER)(PIRP, PKSP_PIN, PKSDATARANGE, PVOID);
typedef NTSTATUS (*PFNKSINTERSECTHANDLEREX)(PVOID, PIRP, PKSP_PIN, PKSDATARANGE, PKSDATARANGE, ULONG, PVOID, PULONG);
typedef struct {
    ULONG MethodId;
    PFNKSHANDLER MethodHandler;
    ULONG MinMethod, MinData;
    PFNKSHANDLER SupportHandler;
    ULONG Flags;
} KSMETHOD_ITEM;
typedef struct { const GUID *Set; ULONG MethodsCount; const KSMETHOD_ITEM *MethodItem; ULONG FastIoCount; const void *FastIoTable; } KSMETHOD_SET, *PKSMETHOD_SET;
typedef PVOID PKSWORKER;
typedef struct {
    ULONG NotificationType;
    union {
        struct { HANDLE Event; } EventHandle;
        struct { HANDLE Semaphore; ULONG Reserved; LONG Adjustment; } SemaphoreHandle;
        struct { PVOID Event; KPRIORITY Increment; } EventObject;
        struct { PVOID Semaphore; KPRIORITY Increment; LONG Adjustment; } SemaphoreObject;
        struct { PKDPC Dpc; } Dpc;
        struct { PWORK_QUEUE_ITEM WorkQueueItem; WORK_QUEUE_TYPE WorkQueueType; } WorkItem;
    };
} KSEVENTDATA, *PKSEVENTDATA;
#define STATIC_KSEVENTSETID_Clock 0x364d8e20,0x62c7,0x11cf,{0xa5,0xd6,0x28,0xdb,4,0xc1,0,0}
#define KSEVENT_CLOCK_INTERVAL_MARK 0
#define KSEVENT_CLOCK_POSITION_MARK 1
typedef struct { KSEVENTDATA EventData; LONGLONG MarkTime; } KSEVENT_TIME_MARK, *PKSEVENT_TIME_MARK;
typedef struct { KSEVENTDATA EventData; LONGLONG TimeBase, Interval; } KSEVENT_TIME_INTERVAL, *PKSEVENT_TIME_INTERVAL;
typedef struct _KSEVENT_ENTRY KSEVENT_ENTRY, *PKSEVENT_ENTRY;
typedef struct {
    ULONG EventId, DataInput, ExtraEntryData;
    NTSTATUS (*AddHandler)(PIRP, PKSEVENTDATA, PKSEVENT_ENTRY);
    VOID (*RemoveHandler)(PFILE_OBJECT, PKSEVENT_ENTRY);
    PFNKSHANDLER SupportHandler;
} KSEVENT_ITEM;
typedef struct { const GUID *Set; ULONG EventsCount; const KSEVENT_ITEM *EventItem; } KSEVENT_SET, *PKSEVENT_SET;
struct _KSEVENT_ENTRY {
    LIST_ENTRY ListEntry;
    PVOID Object, DpcItem;
    PKSEVENTDATA EventData;
    ULONG NotificationType;
    const KSEVENT_SET *EventSet;
    const KSEVENT_ITEM *EventItem;
    PFILE_OBJECT FileObject;
    ULONG SemaphoreAdjustment, Reserved, Flags;
};

#endif
