/* The Microsoft UART miniport of PortCls (PcNewMiniport(CLSID_MiniportDriverUart)): an
 * IMiniportMidi for an MPU-401 in UART mode at the first I/O port range of the
 * resource list (data at +0, command / status at +1), with its interrupt when the
 * list has one, else polled. Filter: pin 0 MIDI render stream, pin 1 its bridge to
 * the MIDI out jack, pin 2 the bridge from the MIDI in jack, pin 3 MIDI capture
 * stream, as Microsoft's miniport has them. The port's MIDI transport (pcport.c)
 * calls Write / Read of the streams. A port that reads FFh (nothing there) takes the
 * bytes and drops them, so a stream never blocks on missing hardware. */
#include "pcint.h"

NTHALAPI UCHAR NTAPI READ_PORT_UCHAR(PUCHAR port);
NTHALAPI VOID NTAPI WRITE_PORT_UCHAR(PUCHAR port, UCHAR value);

#define MPU_DSR 0x80                    /* status: 0 = a byte is waiting at the data port */
#define MPU_DRR 0x40                    /* status: 0 = the command / data port takes a byte */
#define MPU_ACK 0xFE
#define MPU_RESET 0xFF
#define MPU_UART 0x3F
#define UART_RING 512

static const GUID iidMiniport = {0xb4c90a24, 0x5791, 0x11d0, {0x86, 0xf9, 0x00, 0xa0, 0xc9, 0x11, 0xb5, 0x44}};
static const GUID iidMiniportMidi = {0xb4c90a41, 0x5791, 0x11d0, {0x86, 0xf9, 0x00, 0xa0, 0xc9, 0x11, 0xb5, 0x44}};
static const GUID iidMiniportMidiStream = {0xb4c90a42, 0x5791, 0x11d0, {0x86, 0xf9, 0x00, 0xa0, 0xc9, 0x11, 0xb5, 0x44}};
static const GUID typeMusic = {STATIC_KSDATAFORMAT_TYPE_MUSIC};
static const GUID subMidi = {STATIC_KSDATAFORMAT_SUBTYPE_MIDI};
static const GUID subMidiBus = {STATIC_KSDATAFORMAT_SUBTYPE_MIDI_BUS};
static const GUID specNone = {STATIC_KSDATAFORMAT_SPECIFIER_NONE};
static const GUID categories[3] = {{STATIC_KSCATEGORY_AUDIO}, {STATIC_KSCATEGORY_RENDER}, {STATIC_KSCATEGORY_CAPTURE}};

typedef struct UART {
    const IMiniportMidiVtbl *Vtbl;
    LONG References;
    PUCHAR Base;
    PPORTMIDI Port;
    PSERVICEGROUP Group;
    PINTERRUPTSYNC Sync;
    KSPIN_LOCK Lock;                    /* the ring and the ports when there is no interrupt */
    UCHAR Ring[UART_RING];
    ULONG Head, Tail;
    BOOLEAN Absent;
    ULONG Dropped;
} UART;

typedef struct {
    const IMiniportMidiStreamVtbl *Vtbl;
    LONG References;
    UART *Uart;
    BOOLEAN Capture;
    KSSTATE State;
} UART_STREAM;

/* --------------------------------------------------------------- filter */

static KSDATARANGE streamRange, bridgeRange;     /* filled by rangesInit */
static PKSDATARANGE streamRanges[1] = {&streamRange};
static PKSDATARANGE bridgeRanges[1] = {&bridgeRange};

#define PIN(maxi, mini, ranges, flow, comm) \
    {maxi, maxi, mini, NULL, {0, NULL, 0, NULL, 1, ranges, flow, comm, NULL, NULL, 0}}
static PCPIN_DESCRIPTOR pins[4] = {
    PIN(1, 0, streamRanges, KSPIN_DATAFLOW_IN, KSPIN_COMMUNICATION_SINK),
    PIN(0, 0, bridgeRanges, KSPIN_DATAFLOW_OUT, KSPIN_COMMUNICATION_NONE),
    PIN(0, 0, bridgeRanges, KSPIN_DATAFLOW_IN, KSPIN_COMMUNICATION_NONE),
    PIN(1, 0, streamRanges, KSPIN_DATAFLOW_OUT, KSPIN_COMMUNICATION_SINK),
};
static PCCONNECTION_DESCRIPTOR connections[2] = {
    {PCFILTER_NODE, 0, PCFILTER_NODE, 1}, {PCFILTER_NODE, 2, PCFILTER_NODE, 3}
};
static PCFILTER_DESCRIPTOR filter = {
    0, NULL, sizeof(PCPIN_DESCRIPTOR), 4, pins, sizeof(PCNODE_DESCRIPTOR), 0, NULL, 2, connections, 3, categories
};

/* --------------------------------------------------------------- hardware */

static UCHAR mpuStatus(UART *u) { return READ_PORT_UCHAR(u->Base + 1); }

/* Bytes waiting at the data port into the ring (ISR, or the caller holds the lock). */
static ULONG drain(UART *u)
{
    ULONG n = 0;
    UCHAR st;
    while (n < 64 && ((st = mpuStatus(u)) & MPU_DSR) == 0 && st != 0xFF) {
        UCHAR b = READ_PORT_UCHAR(u->Base);
        ULONG next = (u->Tail + 1) % UART_RING;
        if (next != u->Head) { u->Ring[u->Tail] = b; u->Tail = next; } else u->Dropped++;
        n++;
    }
    return n;
}

static BOOLEAN command(UART *u, UCHAR c)
{
    ULONG i;
    for (i = 0; i < 2000 && (mpuStatus(u) & MPU_DRR); ++i) KeStallExecutionProcessor(5);
    if (mpuStatus(u) & MPU_DRR) return FALSE;
    WRITE_PORT_UCHAR(u->Base + 1, c);
    for (i = 0; i < 4000; ++i) {
        if (!(mpuStatus(u) & MPU_DSR) && READ_PORT_UCHAR(u->Base) == MPU_ACK) return TRUE;
        KeStallExecutionProcessor(5);
    }
    return FALSE;
}

static NTSTATUS NTAPI isr(PINTERRUPTSYNC sync, PVOID context)
{
    UART *u = context;
    (void)sync;
    if (u->Absent || !drain(u)) return STATUS_UNSUCCESSFUL;
    if (u->Port) u->Port->lpVtbl->Notify(u->Port, u->Group);
    return STATUS_SUCCESS;
}

typedef struct { UART *Uart; PUCHAR Buffer; ULONG Length, Done; BOOLEAN Write; } UART_IO;

static NTSTATUS NTAPI io(PINTERRUPTSYNC sync, PVOID context)
{
    UART_IO *r = context;
    UART *u = r->Uart;
    (void)sync;
    if (r->Write) {
        while (r->Done < r->Length) {
            ULONG i;
            UCHAR st = mpuStatus(u);
            if (u->Absent || st == 0xFF) { r->Done = r->Length; break; }      /* nothing there: drop */
            for (i = 0; i < 20 && (st & MPU_DRR); ++i) {
                if (!(st & MPU_DSR)) drain(u);       /* some MPUs hold off output while input waits */
                KeStallExecutionProcessor(5);
                st = mpuStatus(u);
            }
            if (st & MPU_DRR) break;                 /* busy: the port tries again later */
            WRITE_PORT_UCHAR(u->Base, r->Buffer[r->Done++]);
        }
        return STATUS_SUCCESS;
    }
    if (!u->Absent) drain(u);
    while (r->Done < r->Length && u->Head != u->Tail) {
        r->Buffer[r->Done++] = u->Ring[u->Head];
        u->Head = (u->Head + 1) % UART_RING;
    }
    return STATUS_SUCCESS;
}

static void doIo(UART *u, UART_IO *r)
{
    if (u->Sync) u->Sync->lpVtbl->CallSynchronizedRoutine(u->Sync, io, r);
    else {
        KIRQL old;
        KeAcquireSpinLock(&u->Lock, &old);
        io(NULL, r);
        KeReleaseSpinLock(&u->Lock, old);
    }
}

/* --------------------------------------------------------------- stream */

static NTSTATUS NTAPI sQuery(PMINIPORTMIDISTREAM iface, REFIID id, PVOID *out)
{
    UART_STREAM *s = (UART_STREAM *)iface;
    if (PcIsUnknown(id) || PcGuidEqual(id, &iidMiniportMidiStream)) {
        WhInterlockedAdd(&s->References, 1);
        *out = s;
        return STATUS_SUCCESS;
    }
    *out = NULL;
    return STATUS_NOINTERFACE;
}

static ULONG NTAPI sAddRef(PMINIPORTMIDISTREAM iface) { return (ULONG)WhInterlockedAdd(&((UART_STREAM *)iface)->References, 1); }

static ULONG NTAPI uRelease(PMINIPORTMIDI iface);

static ULONG NTAPI sRelease(PMINIPORTMIDISTREAM iface)
{
    UART_STREAM *s = (UART_STREAM *)iface;
    LONG n = WhInterlockedAdd(&s->References, -1);
    if (!n) { uRelease((PMINIPORTMIDI)s->Uart); WhFree(s); }
    return (ULONG)n;
}

static NTSTATUS NTAPI sSetFormat(PMINIPORTMIDISTREAM iface, PKSDATAFORMAT format)
{
    (void)iface;
    return format && PcGuidEqual(&format->SubFormat, &subMidi) ? STATUS_SUCCESS : STATUS_INVALID_PARAMETER;
}

static NTSTATUS NTAPI sSetState(PMINIPORTMIDISTREAM iface, KSSTATE state)
{
    UART_STREAM *s = (UART_STREAM *)iface;
    if (s->Capture && state == KSSTATE_RUN && s->State != KSSTATE_RUN) {
        UART_IO r;                                  /* bytes from before the start are old */
        UCHAR junk[32];
        WhZero(&r, sizeof(r));
        r.Uart = s->Uart;
        r.Buffer = junk;
        do { r.Length = sizeof(junk); r.Done = 0; doIo(s->Uart, &r); } while (r.Done == sizeof(junk));
    }
    s->State = state;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI sRead(PMINIPORTMIDISTREAM iface, PVOID buffer, ULONG length, PULONG got)
{
    UART_STREAM *s = (UART_STREAM *)iface;
    UART_IO r;
    *got = 0;
    if (!s->Capture) return STATUS_INVALID_DEVICE_REQUEST;
    WhZero(&r, sizeof(r));
    r.Uart = s->Uart;
    r.Buffer = buffer;
    r.Length = length;
    doIo(s->Uart, &r);
    *got = r.Done;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI sWrite(PMINIPORTMIDISTREAM iface, PVOID buffer, ULONG length, PULONG written)
{
    UART_STREAM *s = (UART_STREAM *)iface;
    UART_IO r;
    *written = 0;
    if (s->Capture) return STATUS_INVALID_DEVICE_REQUEST;
    WhZero(&r, sizeof(r));
    r.Uart = s->Uart;
    r.Buffer = buffer;
    r.Length = length > 64 ? 64 : length;
    r.Write = TRUE;
    doIo(s->Uart, &r);
    *written = r.Done;
    return STATUS_SUCCESS;
}

static const IMiniportMidiStreamVtbl streamVtbl = { sQuery, sAddRef, sRelease, sSetFormat, sSetState, sRead, sWrite };

/* --------------------------------------------------------------- miniport */

static NTSTATUS NTAPI uQuery(PMINIPORTMIDI iface, REFIID id, PVOID *out)
{
    UART *u = (UART *)iface;
    if (PcIsUnknown(id) || PcGuidEqual(id, &iidMiniport) || PcGuidEqual(id, &iidMiniportMidi)) {
        WhInterlockedAdd(&u->References, 1);
        *out = u;
        return STATUS_SUCCESS;
    }
    *out = NULL;
    return STATUS_NOINTERFACE;
}

static ULONG NTAPI uAddRef(PMINIPORTMIDI iface) { return (ULONG)WhInterlockedAdd(&((UART *)iface)->References, 1); }

static ULONG NTAPI uRelease(PMINIPORTMIDI iface)
{
    UART *u = (UART *)iface;
    LONG n = WhInterlockedAdd(&u->References, -1);
    if (!n) {
        if (u->Sync) { u->Sync->lpVtbl->Disconnect(u->Sync); u->Sync->lpVtbl->Release(u->Sync); }
        if (u->Group) u->Group->lpVtbl->Release(u->Group);
        if (u->Base && !u->Absent) command(u, MPU_RESET);      /* back to intelligent mode */
        WhFree(u);
    }
    return (ULONG)n;
}

static NTSTATUS NTAPI uGetDescription(PMINIPORTMIDI iface, PPCFILTER_DESCRIPTOR *out)
{
    (void)iface;
    *out = &filter;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI uIntersection(PMINIPORTMIDI iface, ULONG pin, PKSDATARANGE client, PKSDATARANGE mine,
                                    ULONG length, PVOID format, PULONG got)
{
    (void)iface; (void)pin; (void)client; (void)mine; (void)length; (void)format; (void)got;
    return STATUS_NOT_IMPLEMENTED;               /* the port's plain intersection */
}

static NTSTATUS NTAPI uInit(PMINIPORTMIDI iface, PUNKNOWN adapter, PRESOURCELIST resources, PPORTMIDI port, PSERVICEGROUP *group)
{
    UART *u = (UART *)iface;
    PCM_PARTIAL_RESOURCE_DESCRIPTOR io;
    NTSTATUS status;
    (void)adapter;
    if (!resources || !port || !group) return STATUS_INVALID_PARAMETER;
    *group = NULL;
    io = resources->lpVtbl->FindTranslatedEntry(resources, CmResourceTypePort, 0);
    if (!io) { WhLog("portcls: UART: no I/O port in the resources\n"); return STATUS_DEVICE_CONFIGURATION_ERROR; }
    u->Base = (PUCHAR)(ULONG_PTR)io->u.Port.Start.LowPart;
    u->Port = port;
    status = PcNewServiceGroup(&u->Group, NULL);
    if (!NT_SUCCESS(status)) return status;
    if (mpuStatus(u) == 0xFF) {
        u->Absent = TRUE;
        WhLog("portcls: UART at %x reads FFh: no MPU-401 there, output is dropped\n", (ULONG)(ULONG_PTR)u->Base);
    } else {
        BOOLEAN reset = command(u, MPU_RESET), uart = command(u, MPU_UART);
        WhLog("portcls: UART at %x: reset %s, UART mode %s\n", (ULONG)(ULONG_PTR)u->Base, reset ? "acknowledged" : "no answer",
              uart ? "acknowledged" : "no answer");
    }
    if (resources->lpVtbl->NumberOfEntriesOfType(resources, CmResourceTypeInterrupt) &&
        NT_SUCCESS(PcNewInterruptSync(&u->Sync, NULL, resources, 0, InterruptSyncModeNormal))) {
        u->Sync->lpVtbl->RegisterServiceRoutine(u->Sync, isr, u, FALSE);
        status = u->Sync->lpVtbl->Connect(u->Sync);
        WhLog("portcls: UART interrupt connect %x\n", status);
        if (!NT_SUCCESS(status)) { u->Sync->lpVtbl->Release(u->Sync); u->Sync = NULL; }
    }
    u->Group->lpVtbl->AddRef(u->Group);
    *group = u->Group;
    return STATUS_SUCCESS;
}

static void NTAPI uService(PMINIPORTMIDI iface) { (void)iface; }

static NTSTATUS NTAPI uNewStream(PMINIPORTMIDI iface, PMINIPORTMIDISTREAM *out, PUNKNOWN outer, POOL_TYPE pool,
                                 ULONG pin, BOOLEAN capture, PKSDATAFORMAT format, PSERVICEGROUP *group)
{
    UART *u = (UART *)iface;
    UART_STREAM *s;
    (void)outer; (void)pool; (void)format;
    if (pin != 0 && pin != 3) return STATUS_INVALID_PARAMETER;
    s = WhAlloc(NonPagedPool, sizeof(*s));
    if (!s) return STATUS_INSUFFICIENT_RESOURCES;
    s->Vtbl = &streamVtbl;
    s->References = 1;
    s->Uart = u;
    s->Capture = capture;
    s->State = KSSTATE_STOP;
    uAddRef(iface);
    *out = (PMINIPORTMIDISTREAM)s;
    /* the stream is serviced with the miniport's group (its interrupt) */
    if (group) { u->Group->lpVtbl->AddRef(u->Group); *group = u->Group; }
    WhLog("portcls: UART %s stream\n", capture ? "capture" : "render");
    return STATUS_SUCCESS;
}

static const IMiniportMidiVtbl uartVtbl = {
    uQuery, uAddRef, uRelease, uGetDescription, uIntersection, uInit, uService, uNewStream
};

static void rangesInit(void)
{
    if (streamRange.FormatSize) return;
    streamRange.FormatSize = bridgeRange.FormatSize = sizeof(KSDATARANGE);
    streamRange.MajorFormat = bridgeRange.MajorFormat = typeMusic;
    streamRange.SubFormat = subMidi;
    bridgeRange.SubFormat = subMidiBus;
    streamRange.Specifier = bridgeRange.Specifier = specNone;
}

NTSTATUS PcNewUartMiniport(PMINIPORT *out)
{
    UART *u;
    rangesInit();
    u = WhAlloc(NonPagedPool, sizeof(*u));
    if (!u) return STATUS_INSUFFICIENT_RESOURCES;
    u->Vtbl = &uartVtbl;
    u->References = 1;
    KeInitializeSpinLock(&u->Lock);
    *out = (PMINIPORT)u;
    return STATUS_SUCCESS;
}
