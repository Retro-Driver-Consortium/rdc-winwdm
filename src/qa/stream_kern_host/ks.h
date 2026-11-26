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
} KSIDENTIFIER, KSPROPERTY, *PKSPROPERTY, KSPIN_INTERFACE, KSPIN_MEDIUM;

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
#define IOCTL_KS_WRITE_STREAM 0x002f000fUL
#define IOCTL_KS_READ_STREAM 0x002f000bUL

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
typedef struct {
    ULONG PropertyId;
    PVOID GetPropertyHandler;
    ULONG MinProperty, MinData;
    PVOID SetPropertyHandler;
    const KSPROPERTY_VALUES *Values;
    ULONG RelationsCount;
    const void *Relations;
    const void *SupportHandler;
    ULONG SerializedSize;
} KSPROPERTY_ITEM;
typedef struct { const GUID *Set; ULONG PropertiesCount; const KSPROPERTY_ITEM *PropertyItem; ULONG FastIoCount; const void *FastIoTable; } KSPROPERTY_SET;
typedef struct { ULONG AccessFlags, DescriptionSize; KSIDENTIFIER PropTypeSet; ULONG MembersListCount, Reserved; } KSPROPERTY_DESCRIPTION, *PKSPROPERTY_DESCRIPTION;

#endif
