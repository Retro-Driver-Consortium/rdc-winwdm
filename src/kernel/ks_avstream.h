/* XP x86 AVStream interface facts from DDK 5.1.2600.1106, inc/crt/ks.h
 * (design record 0050). Include after the Windows 2000 DDK's base KS types.
 * The XP DDK x86 driver build uses stdcall for unqualified callbacks.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_KS_AVSTREAM_H
#define WK_KS_AVSTREAM_H

#include "ks_avstream_device.h"
typedef struct _KSFILTERFACTORY KSFILTERFACTORY, *PKSFILTERFACTORY;
typedef struct _KSFILTER KSFILTER, *PKSFILTER;
typedef struct _KSPIN KSPIN, *PKSPIN;
typedef struct _KSSTREAM_POINTER KSSTREAM_POINTER, *PKSSTREAM_POINTER;
typedef struct _KSPROCESSPIN_INDEXENTRY KSPROCESSPIN_INDEXENTRY, *PKSPROCESSPIN_INDEXENTRY;
typedef struct IKsReferenceClock IKsReferenceClock, *PIKSREFERENCECLOCK;

/* XP DDK ks.h and the C interface macros in basetyps.h. */
typedef struct {
    NTSTATUS (NTAPI *QueryInterface)(PIKSREFERENCECLOCK, const GUID *const, PVOID *);
    ULONG (NTAPI *AddRef)(PIKSREFERENCECLOCK);
    ULONG (NTAPI *Release)(PIKSREFERENCECLOCK);
    LONGLONG (NTAPI *GetTime)(PIKSREFERENCECLOCK);
    LONGLONG (NTAPI *GetPhysicalTime)(PIKSREFERENCECLOCK);
    LONGLONG (NTAPI *GetCorrelatedTime)(PIKSREFERENCECLOCK, PLONGLONG);
    LONGLONG (NTAPI *GetCorrelatedPhysicalTime)(PIKSREFERENCECLOCK, PLONGLONG);
    NTSTATUS (NTAPI *GetResolution)(PIKSREFERENCECLOCK, PKSRESOLUTION);
    NTSTATUS (NTAPI *GetState)(PIKSREFERENCECLOCK, PKSSTATE);
} IKsReferenceClockVtbl;

struct IKsReferenceClock {
    const IKsReferenceClockVtbl *lpVtbl;
};

typedef NTSTATUS (NTAPI *PFNKSFILTERIRP)(PKSFILTER Filter, PIRP Irp);
typedef NTSTATUS (NTAPI *PFNKSFILTERPROCESS)(PKSFILTER Filter, PKSPROCESSPIN_INDEXENTRY Index);
typedef NTSTATUS (NTAPI *PFNKSFILTERVOID)(PKSFILTER Filter);
typedef VOID (NTAPI *PFNKSFILTERFACTORYPOWER)(PKSFILTERFACTORY Factory, DEVICE_POWER_STATE State);

typedef NTSTATUS (NTAPI *PFNKSPINIRP)(PKSPIN Pin, PIRP Irp);
typedef NTSTATUS (NTAPI *PFNKSPIN)(PKSPIN Pin);
typedef VOID (NTAPI *PFNKSPINVOID)(PKSPIN Pin);
typedef NTSTATUS (NTAPI *PFNKSPINSETDATAFORMAT)(PKSPIN Pin, PKSDATAFORMAT OldFormat,
    PKSMULTIPLE_ITEM OldAttributes, const KSDATARANGE *DataRange, const KSATTRIBUTE_LIST *Attributes);
typedef NTSTATUS (NTAPI *PFNKSPINSETDEVICESTATE)(PKSPIN Pin, KSSTATE To, KSSTATE From);
typedef BOOLEAN (NTAPI *PFNKSPINSETTIMER)(PKSPIN Pin, PKTIMER Timer, LARGE_INTEGER DueTime, PKDPC Dpc);
typedef BOOLEAN (NTAPI *PFNKSPINCANCELTIMER)(PKSPIN Pin, PKTIMER Timer);
typedef LONGLONG (FASTCALL *PFNKSPINCORRELATEDTIME)(PKSPIN Pin, PLONGLONG SystemTime);
typedef VOID (NTAPI *PFNKSPINRESOLUTION)(PKSPIN Pin, PKSRESOLUTION Resolution);
typedef NTSTATUS (NTAPI *PFNKSPININITIALIZEALLOCATOR)(PKSPIN Pin, PKSALLOCATOR_FRAMING Framing,
    PVOID *Context);

typedef VOID (NTAPI *PFNKSSTREAMPOINTER)(PKSSTREAM_POINTER Pointer);
typedef VOID (NTAPI *PFNKSPINIRPCOMPLETION)(PKSPIN Pin, PIRP Irp);
typedef BOOLEAN (NTAPI *PFNKSGENERATEEVENTCALLBACK)(PVOID Context, PKSEVENT_ENTRY Entry);
/* XP DDK ks.h leaves PFNKSFREE unqualified. The bag calls through a thunk
 * because existing x86 minidrivers can also supply stdcall routines. */
typedef VOID (__cdecl *PFNKSFREE)(PVOID Data);

typedef struct _KSFILTER_DISPATCH {
    PFNKSFILTERIRP Create;
    PFNKSFILTERIRP Close;
    PFNKSFILTERPROCESS Process;
    PFNKSFILTERVOID Reset;
} KSFILTER_DISPATCH;

typedef struct _KSCLOCK_DISPATCH {
    PFNKSPINSETTIMER SetTimer;
    PFNKSPINCANCELTIMER CancelTimer;
    PFNKSPINCORRELATEDTIME CorrelatedTime;
    PFNKSPINRESOLUTION Resolution;
} KSCLOCK_DISPATCH;

typedef struct _KSALLOCATOR_DISPATCH {
    PFNKSPININITIALIZEALLOCATOR InitializeAllocator;
    PFNKSDELETEALLOCATOR DeleteAllocator;
    PFNKSDEFAULTALLOCATE Allocate;
    PFNKSDEFAULTFREE Free;
} KSALLOCATOR_DISPATCH;

typedef struct _KSPIN_DISPATCH {
    PFNKSPINIRP Create;
    PFNKSPINIRP Close;
    PFNKSPIN Process;
    PFNKSPINVOID Reset;
    PFNKSPINSETDATAFORMAT SetDataFormat;
    PFNKSPINSETDEVICESTATE SetDeviceState;
    PFNKSPIN Connect;
    PFNKSPINVOID Disconnect;
    const KSCLOCK_DISPATCH *Clock;
    const KSALLOCATOR_DISPATCH *Allocator;
} KSPIN_DISPATCH;

typedef struct KSAUTOMATION_TABLE_ {
    ULONG PropertySetsCount;
    ULONG PropertyItemSize;
    const KSPROPERTY_SET *PropertySets;
    ULONG MethodSetsCount;
    ULONG MethodItemSize;
    const KSMETHOD_SET *MethodSets;
    ULONG EventSetsCount;
    ULONG EventItemSize;
    const KSEVENT_SET *EventSets;
    PVOID Alignment;
} KSAUTOMATION_TABLE, *PKSAUTOMATION_TABLE;

typedef struct _KSNODE_DESCRIPTOR {
    const KSAUTOMATION_TABLE *AutomationTable;
    const GUID *Type;
    const GUID *Name;
    PVOID Alignment;
} KSNODE_DESCRIPTOR;

typedef struct _KSPIN_DESCRIPTOR_EX {
    const KSPIN_DISPATCH *Dispatch;
    const KSAUTOMATION_TABLE *AutomationTable;
    KSPIN_DESCRIPTOR PinDescriptor;
    ULONG Flags;
    ULONG InstancesPossible;
    ULONG InstancesNecessary;
    const KSALLOCATOR_FRAMING_EX *AllocatorFraming;
    PFNKSINTERSECTHANDLEREX IntersectHandler;
} KSPIN_DESCRIPTOR_EX;

typedef struct _KSFILTER_DESCRIPTOR {
    const KSFILTER_DISPATCH *Dispatch;
    const KSAUTOMATION_TABLE *AutomationTable;
    ULONG Version;
    ULONG Flags;
    const GUID *ReferenceGuid;
    ULONG PinDescriptorsCount;
    ULONG PinDescriptorSize;
    const KSPIN_DESCRIPTOR_EX *PinDescriptors;
    ULONG CategoriesCount;
    const GUID *Categories;
    ULONG NodeDescriptorsCount;
    ULONG NodeDescriptorSize;
    const KSNODE_DESCRIPTOR *NodeDescriptors;
    ULONG ConnectionsCount;
    const KSTOPOLOGY_CONNECTION *Connections;
    const KSCOMPONENTID *ComponentId;
} KSFILTER_DESCRIPTOR;

#define KSFILTER_DESCRIPTOR_VERSION ((ULONG)-1)

struct _KSFILTERFACTORY {
    const KSFILTER_DESCRIPTOR *FilterDescriptor;
    KSOBJECT_BAG Bag;
    PVOID Context;
};

struct _KSFILTER {
    const KSFILTER_DESCRIPTOR *Descriptor;
    KSOBJECT_BAG Bag;
    PVOID Context;
};

struct _KSPIN {
    const KSPIN_DESCRIPTOR_EX *Descriptor;
    KSOBJECT_BAG Bag;
    PVOID Context;
    ULONG Id;
    KSPIN_COMMUNICATION Communication;
    BOOLEAN ConnectionIsExternal;
    KSPIN_INTERFACE ConnectionInterface;
    KSPIN_MEDIUM ConnectionMedium;
    KSPRIORITY ConnectionPriority;
    PKSDATAFORMAT ConnectionFormat;
    PKSMULTIPLE_ITEM AttributeList;
    ULONG StreamHeaderSize;
    KSPIN_DATAFLOW DataFlow;
    KSSTATE DeviceState;
    KSRESET ResetState;
    KSSTATE ClientState;
};

typedef struct _KSMAPPING {
    PHYSICAL_ADDRESS PhysicalAddress;
    ULONG ByteCount;
    ULONG Alignment;
} KSMAPPING, *PKSMAPPING;

typedef struct _KSSTREAM_POINTER_OFFSET {
    union {
        PUCHAR Data;
        PKSMAPPING Mappings;
    };
    PVOID Alignment;
    ULONG Count;
    ULONG Remaining;
} KSSTREAM_POINTER_OFFSET, *PKSSTREAM_POINTER_OFFSET;

struct _KSSTREAM_POINTER {
    PVOID Context;
    PKSPIN Pin;
    PKSSTREAM_HEADER StreamHeader;
    PKSSTREAM_POINTER_OFFSET Offset;
    KSSTREAM_POINTER_OFFSET OffsetIn;
    KSSTREAM_POINTER_OFFSET OffsetOut;
};

typedef enum {
    KSSTREAM_POINTER_STATE_UNLOCKED = 0,
    KSSTREAM_POINTER_STATE_LOCKED
} KSSTREAM_POINTER_STATE;

typedef struct _KSPROCESSPIN {
    PKSPIN Pin;
    PKSSTREAM_POINTER StreamPointer;
    struct _KSPROCESSPIN *InPlaceCounterpart;
    struct _KSPROCESSPIN *DelegateBranch;
    struct _KSPROCESSPIN *CopySource;
    PVOID Data;
    ULONG BytesAvailable;
    ULONG BytesUsed;
    ULONG Flags;
    BOOLEAN Terminate;
} KSPROCESSPIN, *PKSPROCESSPIN;

struct _KSPROCESSPIN_INDEXENTRY {
    PKSPROCESSPIN *Pins;
    ULONG Count;
};

typedef struct _KSGATE {
    LONG Count;
    struct _KSGATE *NextGate;
} KSGATE, *PKSGATE;

/* XP DDK 5.1.2600.1106, inc/crt/ks.h descriptor flags. */
#define KSFILTER_FLAG_DISPATCH_LEVEL_PROCESSING 0x00000001UL
#define KSPIN_FLAG_DISPATCH_LEVEL_PROCESSING KSFILTER_FLAG_DISPATCH_LEVEL_PROCESSING
#define KSPIN_FLAG_CRITICAL_PROCESSING 0x00000002UL
#define KSPIN_FLAG_HYPERCRITICAL_PROCESSING 0x00000004UL
#define KSPIN_FLAG_ASYNCHRONOUS_PROCESSING 0x00000008UL
#define KSPIN_FLAG_DO_NOT_INITIATE_PROCESSING 0x00000010UL
#define KSPIN_FLAG_INITIATE_PROCESSING_ON_EVERY_ARRIVAL 0x00000020UL
#define KSPIN_FLAG_FRAMES_NOT_REQUIRED_FOR_PROCESSING 0x00000040UL
#define KSPIN_FLAG_ENFORCE_FIFO 0x00000080UL
#define KSPIN_FLAG_GENERATE_MAPPINGS 0x00000100UL
#define KSPIN_FLAG_DISTINCT_TRAILING_EDGE 0x00000200UL
#define KSPIN_FLAG_PROCESS_IN_RUN_STATE_ONLY 0x00010000UL
#define KSPIN_FLAG_SPLITTER 0x00020000UL
#define KSPIN_FLAG_USE_STANDARD_TRANSPORT 0x00040000UL
#define KSPIN_FLAG_DO_NOT_USE_STANDARD_TRANSPORT 0x00080000UL
#define KSPIN_FLAG_FIXED_FORMAT 0x00100000UL
#define KSPIN_FLAG_IMPLEMENT_CLOCK 0x00400000UL
#define KSPIN_FLAG_SOME_FRAMES_REQUIRED_FOR_PROCESSING 0x00800000UL
#define KSPIN_FLAG_PROCESS_IF_ANY_IN_RUN_STATE 0x01000000UL
#define KSPIN_FLAG_DENY_USERMODE_ACCESS 0x80000000UL

/* The two companion operations needed to use an unlocked or trailing edge. */
PKSSTREAM_POINTER NTAPI KsPinGetTrailingEdgeStreamPointer(PKSPIN, KSSTREAM_POINTER_STATE);
NTSTATUS NTAPI KsStreamPointerLock(PKSSTREAM_POINTER);

#define WK_AVS_EXPORT(owner, step, name, bytes, type, args, failure) type NTAPI name args;
#include "ks_avstream_exports.inc"
#undef WK_AVS_EXPORT

#endif
