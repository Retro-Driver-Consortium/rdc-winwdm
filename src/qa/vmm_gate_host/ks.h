/* Base KS and x86 wire declarations used by the gateway host tests.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WINWDM_QA_VMM_GATE_KS_H
#define WINWDM_QA_VMM_GATE_KS_H
typedef struct { GUID Set; ULONG Id, Flags; } KSPROPERTY;
typedef struct { KSPROPERTY Property; ULONG PinId, Reserved; } KSP_PIN;
typedef struct { ULONG Size, Count; } KSMULTIPLE_ITEM;
typedef struct { ULONG PriorityClass, PrioritySubClass; } KSPRIORITY;
typedef struct { KSPROPERTY Interface, Medium; ULONG PinId, PinToHandle; KSPRIORITY Priority; } KSPIN_CONNECT;
typedef struct { ULONG FormatSize, Flags, SampleSize, Reserved; GUID MajorFormat, SubFormat, Specifier; }
    KSDATAFORMAT, KSDATARANGE;
typedef enum { KSSTATE_STOP, KSSTATE_ACQUIRE, KSSTATE_PAUSE, KSSTATE_RUN } KSSTATE;

typedef struct {
    ULONG Size, TypeSpecificFlags;
    struct { LONGLONG Time; ULONG Numerator, Denominator; } PresentationTime;
    LONGLONG Duration;
    ULONG FrameExtent, DataUsed;
    PVOID Data;
    ULONG OptionsFlags;
} KSSTREAM_HEADER;

#define STATIC_KSPROPSETID_Pin 0x8c134960,0x51ad,0x11cf,{0x87,0x8a,0x94,0xf8,1,0xc1,0,0}
#define STATIC_KSPROPSETID_Connection 0x1d58c920,0xac9b,0x11cf,{0xa5,0xd6,0x28,0xdb,4,0xc1,0,0}
#define STATIC_KSINTERFACESETID_Standard 0x1a8766a0,0x62ce,0x11cf,{0xa5,0xd6,0x28,0xdb,4,0xc1,0,0}
#define STATIC_KSMEDIUMSETID_Standard 0x4747b320,0x62ce,0x11cf,{0xa5,0xd6,0x28,0xdb,4,0xc1,0,0}
#define KSINTERFACE_STANDARD_STREAMING 0
#define KSMEDIUM_TYPE_ANYINSTANCE 0
#define KSPROPERTY_TYPE_GET 1
#define KSPROPERTY_TYPE_SET 2
#define KSPROPERTY_PIN_CINSTANCES 0
#define KSPROPERTY_PIN_CTYPES 1
#define KSPROPERTY_PIN_DATAFLOW 2
#define KSPROPERTY_PIN_DATARANGES 3
#define KSPROPERTY_PIN_DATAINTERSECTION 4
#define KSPROPERTY_PIN_COMMUNICATION 7
#define KSPROPERTY_PIN_CATEGORY 11
#define KSPROPERTY_CONNECTION_STATE 0
#define KSPROPERTY_CONNECTION_DATAFORMAT 2
#define IOCTL_KS_PROPERTY 0x002f0003UL
#define IOCTL_KS_ENABLE_EVENT 0x002f0007UL
#define IOCTL_KS_DISABLE_EVENT 0x002f000bUL
#define IOCTL_KS_METHOD 0x002f000fUL
#define IOCTL_KS_RESET_STATE 0x002f001bUL
#define IOCTL_KS_READ_STREAM 0x002f4017UL
#define IOCTL_KS_WRITE_STREAM 0x002f8013UL

#define KSPRIORITY_NORMAL 0x40000000U
#define KSDATAFORMAT_TEMPORAL_COMPRESSION 1U
#define KSPROPERTY_CONNECTION_ALLOCATORFRAMING 3
#define STATIC_KSCATEGORY_CAPTURE 0x65e8773d,0x8f56,0x11d0,{0xa3,0xb9,0,0xa0,0xc9,0x22,0x31,0x96}
#define STATIC_KSDATAFORMAT_SPECIFIER_NONE 0x0f6417d6,0xc318,0x11d0,{0xa4,0x3f,0,0xa0,0xc9,0x22,0x31,0x96}
#endif
