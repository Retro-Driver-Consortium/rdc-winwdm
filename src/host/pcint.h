/* Internal declarations of the host's Port Class (PortCls) and Kernel
 * Streaming implementation. Port, stream and helper objects are C structures
 * whose first members are COM-style vtables, called with the x86 stdcall
 * convention the DDK uses for STDMETHOD. */
#ifndef WINWDM_PCINT_H
#define WINWDM_PCINT_H

#ifdef WK_PCLIB
/* Built into the Windows 95 PORTCLS.SYS (design record 0025, section 3.6):
 * the host's services given by the WDM kernel's own, and the adapter's
 * exports made public so that the image's .def can name them. */
#include "../kernel/portcls_wdm.h"
#define PC_EXPORT
#else
#include "host.h"
#define PC_EXPORT static
#endif
#if defined(__MINGW32__) && !defined(_TCHAR_DEFINED)
typedef WCHAR TCHAR;
#define _TCHAR_DEFINED
#endif
#define PC_NO_IMPORTS
#include <portcls.h>
#include <ksmedia.h>
#include "pcwavert.h"

#define PC_TAG_DEVICE 0x56444350UL     /* 'PCDV' */
#define PC_OBJ_FILTER 0x544c4946UL     /* 'FILT' */
#define PC_OBJ_PIN 0x204e4950UL        /* 'PIN ' */
#define PC_OBJ_CLOCK 0x4b434c43UL      /* 'CLCK' */
#define PC_OBJ_ALLOCATOR 0x434f4c41UL  /* 'ALOC' */
#define PC_OBJ_MIXCLIENT 0x4358494dUL  /* 'MIXC', pcmix.c */
#define PC_MAX_SUBDEVICES 8
#define PC_MAX_CONNECTIONS 32
#define PC_MAX_PINS 16

/* Callback types compiled by the DDK with its default stdcall convention. */
typedef NTSTATUS (NTAPI *PC_START_DEVICE)(PDEVICE_OBJECT, PIRP, PRESOURCELIST);
typedef NTSTATUS (NTAPI *PC_ADD_DEVICE)(PDRIVER_OBJECT, PDEVICE_OBJECT);
typedef NTSTATUS (NTAPI *PC_PROPERTY_HANDLER)(PPCPROPERTY_REQUEST);
typedef VOID (NTAPI *PC_IO_TIMER)(PDEVICE_OBJECT, PVOID);

enum { PC_PORT_WAVEPCI = 1, PC_PORT_WAVECYCLIC, PC_PORT_TOPOLOGY, PC_PORT_WAVERT, PC_PORT_MIDI };

struct PC_PORT;

typedef struct {
    PUNKNOWN From;
    ULONG FromPin;
    PUNKNOWN To;
    ULONG ToPin;
} PC_CONNECTION;

typedef struct PC_DEVICE {
    ULONG Tag;
    PDEVICE_OBJECT Fdo, Pdo, Next;
    PC_START_DEVICE Start;
    ULONG MaxObjects;
    struct {
        WCHAR Name[32];
        struct PC_PORT *Port;
        PUNKNOWN Unknown;
    } Sub[PC_MAX_SUBDEVICES];
    ULONG SubCount;
    PC_CONNECTION Connections[PC_MAX_CONNECTIONS];
    ULONG ConnectionCount;
    PADAPTERPOWERMANAGEMENT Power;
    DEVICE_POWER_STATE PowerState;
    PRESOURCELIST Resources;
    BOOLEAN Started;
    volatile BOOLEAN Removed;
    /* The adapter's remove lock over the device below: calls into it, and
     * whether the removal has closed the way (pcadapter.c). */
    KSPIN_LOCK LowerLock;
    KEVENT LowerIdle;
    ULONG LowerCalls;
    BOOLEAN LowerClosed;
#ifndef WK_PCLIB
    KEVENT FilesLock;
    LIST_ENTRY Pins;
#endif
    KTIMER IoTimer;
    KDPC IoTimerDpc;
    KSPIN_LOCK TimerLock;
    LIST_ENTRY Timers;
} PC_DEVICE;

typedef struct PC_PORT {
    const void *Vtbl;                  /* IPortWavePci, IPortWaveCyclic, IPortTopology, IPortWaveRT or IPortMidi */
    const IPortEventsVtbl *EventsVtbl;
    struct PC_PORT_SINK *Sink;         /* calls the miniport's Service routine */
    WORK_QUEUE_ITEM ReleaseWork;
    KDPC EventDpc;
    volatile LONG EventPending;
    GUID EventSet;
    ULONG EventId, EventPin, EventNode;
    BOOLEAN EventHasSet, EventHasPin, EventHasNode;
    LONG References;
    ULONG Kind;
    PC_DEVICE *Device;
    PDEVICE_OBJECT Fdo;
    PVOID Miniport;                    /* the typed miniport interface */
    PPCFILTER_DESCRIPTOR Description;
    KSPIN_DESCRIPTOR KsPins[PC_MAX_PINS];
    LONG Instances[PC_MAX_PINS];
    PSERVICEGROUP Group;
    KSPIN_LOCK Lock;
    BOOLEAN Initialized;
    WCHAR Name[32];
    KSTOPOLOGY Topology;
    GUID *NodeTypes;
    LIST_ENTRY PinList;                /* MIDI: the open pins, serviced with the port's group */
#ifndef WK_PCLIB
    struct PC_MIXER *Mixer[PC_MAX_PINS]; /* pcmix.c, under FilesLock */
#endif
} PC_PORT;

typedef struct PC_FILTER {
    ULONG Type;
    PC_PORT *Port;
} PC_FILTER;

/* One KSSTREAM_HEADER of a streaming IRP. */
typedef struct PC_PACKET {
    LIST_ENTRY Link;
    PIRP Irp;
    PKSSTREAM_HEADER Header;
    PMDL Mdl;
    PVOID Mapping;                     /* address returned by the mapper */
    PUCHAR System;
    ULONG Length;
    ULONG Offset;                      /* bytes handed to the miniport or copied */
    ULONG Done;                        /* bytes released or played */
    LONG Mappings;                     /* outstanding WavePci mappings */
    ULONGLONG StartPosition;           /* stream position of the first byte, once Offset is not 0 */
    ULONGLONG EndPosition;             /* stream position of the last byte (WaveCyclic) */
    BOOLEAN Kept;                      /* of a PC_KEPT; Mdl is neither mapped nor locked here */
    BOOLEAN Placed;
} PC_PACKET;

typedef struct PC_IRP {
    LONG Packets;
    ULONG HeaderBytes;
    PVOID UserHeaders;
    PKSSTREAM_HEADER Headers;          /* kernel copy, written back on completion */
    PMDL HeaderMdl;                    /* locks a user-mode caller's headers */
    PVOID HeaderMapping;               /* address returned by the mapper */
    PVOID MappedHeaders;               /* system address of the caller's headers */
    struct PC_PIN *Pin;
    NTSTATUS Status;
    BOOLEAN Capture;
    BOOLEAN EndOfStream;
    BOOLEAN CancelRegistered;
    BOOLEAN CancelFinished;
    BOOLEAN CompletionDeferred;
    BOOLEAN Kept;                      /* with its header, the mixer's own: not freed here */
} PC_IRP;

/* What one of the mixer's writes needs in the port, kept by the mixer from
 * one write to the next, so that a write allocates nothing. Played: retired
 * in success, though its IRP may not have completed yet; the mixer clears
 * it before the write. */
typedef struct PC_KEPT {
    PC_IRP Info;
    PC_PACKET Packet;
    KSSTREAM_HEADER Header;
    BOOLEAN Played;
} PC_KEPT;

typedef struct {
    PVOID Tag;
    PC_PACKET *Packet;
    ULONG Length;
} PC_MAPPING;

#define PC_MAX_MAPPINGS 256

typedef struct PC_PIN {
    ULONG Type;
    const IPortWavePciStreamVtbl *PciStreamVtbl;
    const IServiceSinkVtbl *SinkVtbl;
    const void *RtStreamVtbl;
    LONG References;
    PC_PORT *Port;
    ULONG PinId;
    BOOLEAN Capture;
    PVOID Stream;                      /* the typed miniport stream interface */
    PDMACHANNEL Dma;
    PSERVICEGROUP Group;
    KSSTATE State;
    PKSDATAFORMAT Format;
    KEVENT FormatGate;
    KSPIN_LOCK Lock;
    LIST_ENTRY Packets;
    PC_MAPPING Map[PC_MAX_MAPPINGS];
    ULONG MapCount;
    BOOLEAN Revoking, Stopping;
    ULONGLONG Queued, Released;
    ULONGLONG Mapped;                  /* WavePci: bytes handed to the miniport since the last STOP */
    /* cyclic buffer (WaveCyclic and the WaveRT copy path) */
    PUCHAR Buffer;
    ULONG BufferSize, FrameSize, WriteOffset, LastPosition, Ahead;
    ULONG Padding;          /* underrun silence at the tail of the Ahead bytes */
    ULONGLONG Written, Played;
    KTIMER Timer;
    KDPC TimerDpc;
    BOOLEAN TimerArmed, TimerPending;
    LONG StreamCalls;                  /* includes one reference until close */
    WORK_QUEUE_ITEM CloseWork;
    PDEVICE_OBJECT CloseDevice;
    PMDL RtMdl;                        /* WaveRT: the cyclic buffer of AllocateAudioBuffer */
    ULONG RtOffset, RtSize;
#ifndef WK_PCLIB
    LIST_ENTRY DeviceLink;
#endif
    LIST_ENTRY PortLink;               /* MIDI: in PC_PORT.PinList */
    ULONG MidiSub;                     /* MIDI render: bytes of the current event written */
    BOOLEAN MidiTimed;                 /* MIDI render: MidiDue is the current event's time */
    ULONGLONG MidiDue, MidiLast;       /* MIDI: 100 ns system time of the current / last event */
    KSAUDIO_POSITION Position;
    ULONG Trace;
    ULONG Underruns, Overruns;
    PVOID Clock;                       /* PC_CLOCK opened on this pin, under Lock */
    HANDLE Allocator, MasterClock;     /* KSPROPSETID_Stream settings */
    volatile BOOLEAN Removed;
    BOOLEAN Closed;                    /* protected by Lock */
    BOOLEAN Cleaned;                   /* protected by Lock */
} PC_PIN;

#define PC_PIN_FROM_STREAM(p) CONTAINING_RECORD((p), PC_PIN, PciStreamVtbl)
#define PC_PIN_FROM_SINK(p) CONTAINING_RECORD((p), PC_PIN, SinkVtbl)
#define PC_PIN_FROM_RT(p) CONTAINING_RECORD((p), PC_PIN, RtStreamVtbl)
#define PC_PORT_FROM_EVENTS(p) CONTAINING_RECORD((p), PC_PORT, EventsVtbl)

extern const GUID WhIidUnknown;

#ifndef WK_PCLIB
void PcDrainRemovedPins(PC_DEVICE *dev, LIST_ENTRY *done);
void PcFinishStreamIrps(LIST_ENTRY *done);

/* pcport.c for pcmix.c: the pin of a transport, which has no file object.
 * FilesLock is held for all but the write, the cursor and the position. */
NTSTATUS PcPinCreateInternal(PC_PORT *port, ULONG pinId, ULONG rate, USHORT channels, USHORT bits, PC_PIN **out);
void PcPinWriteInternal(PC_PIN *pin, PIRP irp, PC_KEPT *kept, PMDL mdl, PVOID data, ULONG bytes);
NTSTATUS PcPinStateInternal(PC_PIN *pin, KSSTATE state);
void PcPinStopInternal(PC_PIN *pin);
void PcPinCloseInternal(PC_PIN *pin);
void PcPinRateRange(PC_PORT *port, ULONG pinId, ULONG *lowest, ULONG *highest);
ULONGLONG PcPinCursor(PC_PIN *pin);
ULONG PcPinPacketPlayed(PC_PIN *pin, const PC_KEPT *kept, ULONGLONG cursor);
BOOLEAN PcIsPcmFormat(const KSDATAFORMAT *format);
BOOLEAN PcUserRange(PIRP irp, const VOID *p, ULONG bytes);
NTSTATUS PcMapStreamBuffer(PVOID buffer, ULONG bytes, KPROCESSOR_MODE mode, LOCK_OPERATION operation,
                           PMDL *mdl, PVOID *mapping, PVOID *address);

/* pcmix.c: the software mixer (design record 0181, section 6). */
BOOLEAN PcPinMixed(PC_PORT *port, ULONG pin);
BOOLEAN PcMixCreate(PC_PORT *port, KPROCESSOR_MODE mode, const KSPIN_CONNECT *connect, PFILE_OBJECT file, NTSTATUS *status);
VOID PcMixCleanup(PVOID client);
VOID PcMixClose(PVOID client);
VOID PcMixRemoved(PC_PORT *port);
NTSTATUS PcMixWrite(PVOID client, PIRP irp, PIO_STACK_LOCATION s);
NTSTATUS PcMixProperty(PVOID client, const KSPROPERTY *p, PVOID out, ULONG capacity, ULONG_PTR *information);
#endif

/* pcadapter.c */
PC_DEVICE *PcDeviceFromFdo(PDEVICE_OBJECT fdo);
NTSTATUS NTAPI PcDispatchIrp(PDEVICE_OBJECT device, PIRP irp);

/* pcmisc.c */
NTSTATUS NTAPI PcNewServiceGroup(PSERVICEGROUP *out, PUNKNOWN outer);
NTSTATUS NTAPI PcNewRegistryKey(PREGISTRYKEY *out, PUNKNOWN outer, ULONG type, ACCESS_MASK access,
    PVOID device, PVOID subdevice, POBJECT_ATTRIBUTES attributes, ULONG options, PULONG disposition);
NTSTATUS PcNewMasterDma(PDMACHANNEL *out, PC_DEVICE *dev, PDEVICE_DESCRIPTION description, ULONG maximumLength, BOOLEAN slave);
NTSTATUS NTAPI PcNewDmaChannel(PDMACHANNEL *out, PUNKNOWN outer, POOL_TYPE pool, PDEVICE_DESCRIPTION description, PDEVICE_OBJECT device);
extern const IPortEventsVtbl PcPortEventsVtbl;
VOID NTAPI PcPortEventDpc(PKDPC, PVOID, PVOID, PVOID);
NTSTATUS PcVersionObject(PVOID *out);
BOOLEAN PcGuidEqual(const GUID *a, const GUID *b);
BOOLEAN PcIsUnknown(const GUID *id);

/* pcport.c */
ULONG PcPinAddRef(PC_PIN *pin);
ULONG PcPinRelease(PC_PIN *pin);
NTSTATUS PcCreatePort(PPORT *out, REFCLSID id);
NTSTATUS PcFilterCreate(PC_PORT *port, PIRP irp, PFILE_OBJECT file);
NTSTATUS PcPinCreate(PC_FILTER *filter, PIRP irp, PFILE_OBJECT file);
NTSTATUS PcObjectClose(PIRP irp, PFILE_OBJECT file);
void PcObjectCleanup(PFILE_OBJECT file);
NTSTATUS PcObjectIoctl(PIRP irp, PFILE_OBJECT file);
NTSTATUS PcRegisterPortInterfaces(PC_DEVICE *dev, PC_PORT *port, PCWSTR name);
PC_PORT *PcPortFromUnknown(PUNKNOWN unknown);

/* pcmidi.c: the Microsoft UART (MPU-401) miniport of PcNewMiniport */
NTSTATUS PcNewUartMiniport(PMINIPORT *out);

/* pcwavert.c: IPortWaveRTStream (the buffer allocations of WaveRT miniports) */
extern const IPortWaveRTStreamVtbl PcRtStreamVtbl;
PVOID PcRtBufferAddress(PMDL mdl);

/* pcevent.c */
NTSTATUS PcEnableEvent(PIRP irp, PIO_STACK_LOCATION s, ULONG type, PVOID object);
NTSTATUS PcDisableEvent(PIRP irp, PIO_STACK_LOCATION s);
void PcDisableFileEvents(PFILE_OBJECT file);
void PcSignalEvents(PVOID owner, const GUID *set, ULONG id);
void PcCheckPositionEvents(PC_PIN *pin, ULONGLONG bytes, ULONG perSecond);
void PcPortAddEvent(PC_PORT *port, PKSEVENT_ENTRY entry);
void PcPortGenerateEvents(PC_PORT *port, const GUID *set, ULONG id, BOOLEAN pinEvent, ULONG pinId, BOOLEAN nodeEvent, ULONG node);
BOOLEAN PcIsClockCreate(PFILE_OBJECT file);
BOOLEAN PcIsAllocatorCreate(PFILE_OBJECT file);
NTSTATUS PcClockCreate(PC_PIN *pin, PFILE_OBJECT file);
void PcClockClose(PVOID clock);
NTSTATUS PcClockProperty(PVOID clock, PIRP irp, PKSPROPERTY p, PVOID out, ULONG capacity, ULONG_PTR *information);
NTSTATUS PcAllocatorCreate(PC_PIN *pin, PFILE_OBJECT file);
void PcAllocatorClose(PVOID allocator);
NTSTATUS PcAllocatorProperty(PVOID allocator, PIRP irp, PKSPROPERTY p, PVOID out, ULONG capacity, ULONG_PTR *information);
NTSTATUS PcAllocatorMethod(PFILE_OBJECT file, PIRP irp, PKSMETHOD m, PVOID data, ULONG bytes, ULONG_PTR *information);

/* pcport.c */
ULONGLONG PcPinPosition(PC_PIN *pin);
ULONG PcPinByteRate(PC_PIN *pin);

/* existing modules */
NTSTATUS NTAPI PcNewInterruptSync(PINTERRUPTSYNC *out, PUNKNOWN outer, PRESOURCELIST resources, ULONG index, INTERRUPTSYNCMODE mode);
NTSTATUS NTAPI PcNewResourceList(PRESOURCELIST *out, PUNKNOWN outer, POOL_TYPE pool, PCM_RESOURCE_LIST cooked, PCM_RESOURCE_LIST raw);
NTSTATUS NTAPI PcNewResourceSublist(PRESOURCELIST *out, PUNKNOWN outer, POOL_TYPE pool, PRESOURCELIST parent, ULONG maximum);
ULONGLONG NTAPI PcGetTimeInterval(ULONGLONG since);
NTSTATUS NTAPI KsPinPropertyHandler(PIRP irp, PKSPROPERTY property, PVOID output, ULONG count, const KSPIN_DESCRIPTOR *pins);
NTSTATUS NTAPI KsTopologyPropertyHandler(PIRP irp, PKSPROPERTY property, PVOID output, const KSTOPOLOGY *topology);
NTSTATUS NTAPI KsValidateConnectRequest(PIRP irp, ULONG count, const KSPIN_DESCRIPTOR *pins, PKSPIN_CONNECT *connect);

#endif
