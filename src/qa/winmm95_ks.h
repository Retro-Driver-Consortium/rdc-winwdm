/* KS stand-ins for the hosted WinMM fixture. Field names follow the Windows
 * 2000 DDK ks.h, ksmedia.h and mmreg.h. The fixture uses private identifiers
 * and host layouts and does not check the x86 binary ABI.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_QA_WINMM95_KS_H
#define WK_QA_WINMM95_KS_H

#define STATIC_KSPROPSETID_Pin 1, 0, 0, {0}
#define STATIC_KSPROPSETID_Connection 2, 0, 0, {0}
#define STATIC_KSINTERFACESETID_Standard 3, 0, 0, {0}
#define STATIC_KSMEDIUMSETID_Standard 4, 0, 0, {0}
#define STATIC_KSDATAFORMAT_TYPE_AUDIO 5, 0, 0, {0}
#define STATIC_KSDATAFORMAT_SUBTYPE_PCM 6, 0, 0, {0}
#define STATIC_KSDATAFORMAT_SPECIFIER_WAVEFORMATEX 7, 0, 0, {0}
#define STATIC_KSDATAFORMAT_TYPE_MUSIC 8, 0, 0, {0}
#define STATIC_KSDATAFORMAT_SUBTYPE_MIDI 9, 0, 0, {0}
#define STATIC_KSDATAFORMAT_SPECIFIER_NONE 10, 0, 0, {0}
#define KSSTRING_Pin L"Pin"

enum {
    KSPROPERTY_PIN_DATAFLOW, KSPROPERTY_PIN_COMMUNICATION, KSPROPERTY_PIN_INTERFACES,
    KSPROPERTY_PIN_MEDIUMS, KSPROPERTY_PIN_DATARANGES, KSPROPERTY_PIN_DATAINTERSECTION,
    KSPROPERTY_PIN_CTYPES, KSPROPERTY_PIN_CINSTANCES, KSPROPERTY_CONNECTION_STATE, KSPROPERTY_TYPE_GET, KSPROPERTY_TYPE_SET
};
enum {
    IOCTL_KS_PROPERTY, IOCTL_KS_READ_STREAM, IOCTL_KS_WRITE_STREAM,
    KSPIN_DATAFLOW_IN, KSPIN_DATAFLOW_OUT, KSPIN_COMMUNICATION_SINK, KSPIN_COMMUNICATION_BOTH
};
#define KSDATARANGE_REQUIRED_ATTRIBUTES 4
#define KSSTREAM_HEADER_OPTIONSF_DURATIONVALID 0x100
#define KSPRIORITY_NORMAL 0x40000000
#define FIELD_OFFSET(type, field) offsetof(type, field)

typedef enum { KSSTATE_STOP, KSSTATE_ACQUIRE, KSSTATE_PAUSE, KSSTATE_RUN } KSSTATE;
typedef struct { GUID Set; ULONG Id, Flags; } KSPROPERTY, KSIDENTIFIER;
typedef struct { KSPROPERTY Property; ULONG PinId, Reserved; } KSP_PIN;
typedef struct { ULONG Size, Count; } KSMULTIPLE_ITEM;
typedef struct { ULONG PossibleCount, CurrentCount; } KSPIN_CINSTANCES;
typedef struct {
    ULONG FormatSize, Flags, SampleSize, Reserved;
    GUID MajorFormat, SubFormat, Specifier;
} KSDATAFORMAT, KSDATARANGE;
typedef struct {
    KSDATARANGE DataRange;
    ULONG MaximumChannels, MinimumBitsPerSample, MaximumBitsPerSample;
    ULONG MinimumSampleFrequency, MaximumSampleFrequency;
} KSDATARANGE_AUDIO;
typedef struct {
    KSIDENTIFIER Interface, Medium;
    ULONG PinId;
    HANDLE PinToHandle;
    struct { ULONG PriorityClass, PrioritySubClass; } Priority;
} KSPIN_CONNECT;
typedef struct {
    USHORT wFormatTag, nChannels;
    ULONG nSamplesPerSec, nAvgBytesPerSec;
    USHORT nBlockAlign, wBitsPerSample, cbSize;
} WAVEFORMATEX;
typedef struct {
    ULONG Size, FrameExtent, DataUsed, OptionsFlags;
    LONGLONG Duration;
    PVOID Data;
} KSSTREAM_HEADER;

#endif
