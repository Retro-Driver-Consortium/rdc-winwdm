/* The software mixer of the hosted wave outputs on NT 3.1 to 4.0 (design
 * record 0181, section 6): client objects that WDMWAVE.DLL opens in place
 * of a render pin, and the transport, one pin of the driver's, which plays
 * their sum. Built into WDMHOST.SYS alone.
 *
 * Locks. FilesLock of the device serialises create, close, cleanup,
 * removal and every state change; PC_MIXER.Lock covers the fields below and
 * is held while a packet is mixed, so a cancel, a stop or a position never
 * sees a packet half built. A pin is written, and requests are completed,
 * with Lock released. Order: FilesLock, Lock, a pin's Lock.
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "pcint.h"
#include "wkaudpol.h"
#include "../mmdrv/wavepcm.h"
#include "../mmdrv/wkmix.h"

#define MIX_CLIENTS 16
#define MIX_PACKETS 4                  /* transport requests of MIX_MS each */
#define MIX_MS 10
#define MIX_RATE 48000UL               /* the transport's highest rate */
#define MIX_FRAMES (MIX_RATE * MIX_MS / 1000)
#define MIX_IRPS 16                    /* requests queued by one client */
#define MIX_LOCKED 0x40000UL           /* and their bytes */
#define MIX_HEADERS 64

typedef struct MIX_CLIENT MIX_CLIENT;
typedef struct MIX_TRANSPORT MIX_TRANSPORT;

/* A client's write request. */
typedef struct {
    LIST_ENTRY Link;
    PIRP Irp;
    MIX_CLIENT *Client;
    ULONGLONG End;                     /* the client's byte count at its end */
    ULONG Bytes, Part, Offset;         /* Offset: bytes of Part mixed */
    ULONG Parts;
    NTSTATUS Status;
    BOOLEAN Listed, CancelRegistered, CancelFinished, CompletionDeferred;
    struct { PMDL Mdl; PVOID Mapping; PUCHAR Data; ULONG Length; } Data[1];
} MIX_IRP;

/* What a transport packet holds of a client: Epoch names one run of one
 * client, never used again, so a reset or a close leaves none of its. */
typedef struct {
    ULONG Epoch, Bytes, Frames;
} MIX_PART;

typedef struct {
    MIX_TRANSPORT *Transport;
    PIRP Irp;
    PC_KEPT *Kept;
    PMDL Mdl;
    PUCHAR Data;
    BOOLEAN Done;
    ULONG Parts;
    MIX_PART Part[MIX_CLIENTS];
} MIX_PACKET;

struct MIX_TRANSPORT {
    LONG References;                   /* one of the mixer's, one of each packet with the pin */
    struct PC_MIXER *Mixer;
    PC_PIN *Pin;
    WAVEFMT Format;
    ULONG Asked;                       /* the rate wanted, which the pin may have refused */
    ULONG Frames, Bytes;               /* of a packet */
    ULONG First, Count;
    MIX_PACKET Packet[MIX_PACKETS];
};

typedef struct PC_MIXER {
    LONG References;                   /* the port's, each client's, a transport's, a queued DPC's */
    PC_PORT *Port;
    ULONG PinId;
    KSPIN_LOCK Lock;
    KDPC Dpc;
    KEVENT Quiet;                      /* set when Building ends while Halting */
    MIX_TRANSPORT *Transport;
    MIX_CLIENT *Client[MIX_CLIENTS];
    ULONG Epochs;
    BOOLEAN DpcQueued, Building, More; /* Building: one thread mixes and submits */
    BOOLEAN Halting, Closing, Failed;
    WK_MIX_S32 Acc[2 * MIX_FRAMES];
    short Scratch[2 * MIX_FRAMES];
} PC_MIXER;

struct MIX_CLIENT {
    ULONG Type;                        /* PC_OBJ_MIXCLIENT; first, as in every object */
    PC_MIXER *Mixer;
    KSDATAFORMAT_WAVEFORMATEX Ks;
    WAVEFMT Format;
    KSSTATE State;
    RESAMPLER Rs;
    LIST_ENTRY Irps;
    ULONG IrpCount, Locked, Epoch;
    ULONGLONG Queued, Mixed, Retired;  /* bytes accepted, mixed and played since the last STOP */
    ULONGLONG Hold, Skipped, Largest;
    BOOLEAN Running, Held, Cleaned;
};

extern const GUID KSPROPSETID_Connection, KSPROPSETID_Audio;
static const GUID clientSet = WK_MIX_CLIENT_SET;
static const WK_MIX_GAIN unity = { WK_MIX_UNITY, WK_MIX_UNITY };

/* The transport's rate for a highest client rate (section 4.6). */
static ULONG mixRate(ULONG highest)
{
    return highest == 11025 || highest == 22050 || highest == 44100 ? 44100 : MIX_RATE;
}

/* ----------------------------------------------------------- references */

static VOID mixerRelease(PC_MIXER *m)
{
    if (!WhInterlockedAdd(&m->References, -1)) WhFree(m);
}

/* The packets' memory outlives the pin's close: a miniport may keep a
 * mapping until its stream is released. */
static VOID transportRelease(MIX_TRANSPORT *t)
{
    ULONG i;
    PC_MIXER *m = t->Mixer;
    if (WhInterlockedAdd(&t->References, -1)) return;
    for (i = 0; i < MIX_PACKETS; ++i) {
        if (t->Packet[i].Mdl) IoFreeMdl(t->Packet[i].Mdl);
        WhFree(t->Packet[i].Data);
        WhFree(t->Packet[i].Kept);
        WhFree(t->Packet[i].Irp);
    }
    if (t->Pin) PcPinRelease(t->Pin);
    WhFree(t);
    mixerRelease(m);
}

/* Caller holds Lock. */
static VOID wakeDpc(PC_MIXER *m)
{
    if (m->Closing || m->Failed || m->DpcQueued) return;
    m->DpcQueued = TRUE;
    WhInterlockedAdd(&m->References, 1);
    KeInsertQueueDpc(&m->Dpc, NULL, NULL);
}

/* ------------------------------------------------------ client requests */

static VOID freeRequest(MIX_IRP *r)
{
    ULONG i;
    for (i = 0; i < r->Parts; ++i)
        if (r->Data[i].Mdl) {
            MmUnmapLockedPages(r->Data[i].Mapping, r->Data[i].Mdl);
            MmUnlockPages(r->Data[i].Mdl);
            IoFreeMdl(r->Data[i].Mdl);
        }
    WhFree(r);
}

static VOID completeRequest(MIX_IRP *r)
{
    PIRP irp = r->Irp;
    irp->IoStatus.Status = r->Status;
    freeRequest(r);
    IoCompleteRequest(irp, IO_SOUND_INCREMENT);
}

/* Completes the requests taken off their clients. A request whose cancel
 * routine has been called is left to that routine, as PcFinishStreamIrps
 * leaves it. */
static VOID finishRequests(PC_MIXER *m, LIST_ENTRY *done)
{
    while (!IsListEmpty(done)) {
        LIST_ENTRY *e;
        MIX_IRP *r;
        BOOLEAN deferred;
        KIRQL old, cancel;
        e = RemoveHeadList(done);
        r = CONTAINING_RECORD(e, MIX_IRP, Link);
        KeAcquireSpinLock(&m->Lock, &old);
        IoAcquireCancelSpinLock(&cancel);
        deferred = r->CancelRegistered && !r->CancelFinished && !IoSetCancelRoutine(r->Irp, NULL);
        IoReleaseCancelSpinLock(cancel);
        r->CompletionDeferred = deferred;
        KeReleaseSpinLock(&m->Lock, old);
        if (!deferred) completeRequest(r);
    }
}

/* Caller holds Lock. */
static VOID takeRequest(MIX_IRP *r, LIST_ENTRY *done, NTSTATUS status)
{
    RemoveEntryList(&r->Link);
    r->Listed = FALSE;
    r->Status = status;
    r->Client->IrpCount--;
    r->Client->Locked -= r->Bytes;
    if (done) InsertTailList(done, &r->Link);
}

/* Caller holds Lock. The requests whose last byte has played. */
static VOID settle(MIX_CLIENT *c, LIST_ENTRY *done)
{
    while (!IsListEmpty(&c->Irps)) {
        MIX_IRP *r = CONTAINING_RECORD(c->Irps.Flink, MIX_IRP, Link);
        if (r->End > c->Retired) break;
        takeRequest(r, done, STATUS_SUCCESS);
    }
}

/* Caller holds Lock. */
static VOID takeAll(MIX_CLIENT *c, LIST_ENTRY *done, NTSTATUS status)
{
    while (!IsListEmpty(&c->Irps)) takeRequest(CONTAINING_RECORD(c->Irps.Flink, MIX_IRP, Link), done, status);
}

/* Caller holds Lock. The bytes of a cancelled request not mixed yet leave
 * the client's count; those mixed play out, and are counted, in their turn. */
static VOID dropUnmixed(MIX_IRP *r)
{
    MIX_CLIENT *c = r->Client;
    ULONGLONG start = r->End - r->Bytes, drop = c->Mixed > start ? r->End - c->Mixed : r->Bytes;
    LIST_ENTRY *e;
    if (c->Mixed >= r->End || !drop) return;
    for (e = r->Link.Flink; e != &c->Irps; e = e->Flink) CONTAINING_RECORD(e, MIX_IRP, Link)->End -= drop;
    r->End -= drop;
    c->Queued -= drop;
}

static VOID NTAPI cancelRequest(PDEVICE_OBJECT device, PIRP irp)
{
    MIX_IRP *r = irp->Tail.Overlay.DriverContext[0];
    PC_MIXER *m = r->Client->Mixer;    /* the client is open while its request is */
    BOOLEAN ours;
    KIRQL old;
    (void)device;
    IoReleaseCancelSpinLock(irp->CancelIrql);
    KeAcquireSpinLock(&m->Lock, &old);
    ours = r->Listed;
    if (ours) {
        dropUnmixed(r);
        takeRequest(r, NULL, STATUS_CANCELLED);
    }
    r->CancelFinished = TRUE;
    if (r->CompletionDeferred) ours = TRUE;
    KeReleaseSpinLock(&m->Lock, old);
    if (ours) completeRequest(r);
}

/* ---------------------------------------------------------------- mixing */

/* Caller holds Lock. The next bytes of a client not mixed yet. */
static PUCHAR nextData(MIX_CLIENT *c, ULONG *bytes, MIX_IRP **request)
{
    LIST_ENTRY *e;
    for (e = c->Irps.Flink; e != &c->Irps; e = e->Flink) {
        MIX_IRP *r = CONTAINING_RECORD(e, MIX_IRP, Link);
        if (r->End <= c->Mixed) continue;
        while (r->Part < r->Parts && r->Offset >= r->Data[r->Part].Length) { ++r->Part; r->Offset = 0; }
        if (r->Part == r->Parts) continue;
        *request = r;
        *bytes = r->Data[r->Part].Length - r->Offset;
        return r->Data[r->Part].Data + r->Offset;
    }
    return NULL;
}

/* Caller holds Lock. The client's next frames, 16-bit stereo at the
 * transport's rate, into the scratch; the last ones a converter holds are
 * played out where the client has no more data. *credit is the client bytes
 * whose audio they end. */
static ULONG clientFrames(PC_MIXER *m, MIX_CLIENT *c, ULONG *credit)
{
    MIX_TRANSPORT *t = m->Transport;
    PUCHAR out = (PUCHAR)m->Scratch;
    ULONG room = t->Frames * 4, made = 0, done = WkPcmDone(&c->Rs);
    WAVEFMT scratch;
    WhZero(&scratch, sizeof(scratch));
    scratch.wFormatTag = 1;
    scratch.nChannels = 2;
    scratch.wBitsPerSample = 16;
    scratch.nBlockAlign = 4;
    scratch.nSamplesPerSec = t->Format.nSamplesPerSec;
    *credit = 0;
    while (made < room) {
        MIX_IRP *r = NULL;
        WK_PCM_U32 used = 0, wrote;
        PUCHAR data = c->Rs.Drain ? NULL : nextData(c, &used, &r);
        if (data) {
            wrote = WkPcmConvert(&c->Rs, data, &used, &c->Format, out + made, room - made, &scratch, 0xffffffffUL);
            r->Offset += used;
            c->Mixed += used;
            made += wrote;
            if (!used && !wrote) break;
            continue;
        }
        if (!c->Rs.Drain && !WkPcmHeld(&c->Rs)) break;
        made += WkPcmDrain(&c->Rs, out + made, room - made, &scratch, 0xffffffffUL);
        if (WkPcmHeld(&c->Rs)) break;                /* the next packet takes the rest */
        *credit += (WkPcmDone(&c->Rs) - done) * c->Format.nBlockAlign;
        WkPcmResetQuality(&c->Rs, c->Format.nSamplesPerSec, t->Format.nSamplesPerSec, c->Rs.Quality);
        done = 0;
    }
    *credit += (WkPcmDone(&c->Rs) - done) * c->Format.nBlockAlign;
    return made / 4;
}

/* Caller holds Lock. Bytes that gave no frame go with the client's last
 * frames still queued, or have played when it has none. */
static VOID creditEmpty(MIX_TRANSPORT *t, MIX_CLIENT *c, ULONG bytes, LIST_ENTRY *done)
{
    ULONG i, j;
    for (i = t->Count; i--;) {
        MIX_PACKET *p = &t->Packet[(t->First + i) % MIX_PACKETS];
        for (j = 0; j < p->Parts; ++j)
            if (p->Part[j].Epoch == c->Epoch) { p->Part[j].Bytes += bytes; return; }
    }
    c->Retired += bytes;
    settle(c, done);
}

/* Caller holds Lock. Mixes the next packet; FALSE when no client gave any
 * frame. */
static BOOLEAN buildPacket(PC_MIXER *m, MIX_PACKET *p, LIST_ENTRY *done)
{
    MIX_TRANSPORT *t = m->Transport;
    ULONG i;
    p->Parts = 0;
    for (i = 0; i < MIX_CLIENTS; ++i) {
        MIX_CLIENT *c = m->Client[i];
        ULONG frames, credit;
        if (!c || !c->Running) continue;
        frames = clientFrames(m, c, &credit);
        if (!frames) {
            if (credit) creditEmpty(t, c, credit, done);
            continue;
        }
        if (!p->Parts) WhZero(m->Acc, sizeof(m->Acc));
        WkMixAdd(m->Acc, m->Scratch, frames, &unity);
        p->Part[p->Parts].Epoch = c->Epoch;
        p->Part[p->Parts].Bytes = credit;
        p->Part[p->Parts].Frames = frames;
        ++p->Parts;
    }
    if (!p->Parts) return FALSE;
    WkMixOut(p->Data, m->Acc, t->Frames, t->Format.wBitsPerSample, t->Format.nChannels);
    return TRUE;
}

/* Caller holds Lock. Packets that have played are counted from the oldest
 * on, since a WavePci miniport may return them out of order. */
static VOID commit(PC_MIXER *m, LIST_ENTRY *done)
{
    MIX_TRANSPORT *t = m->Transport;
    while (t->Count && t->Packet[t->First].Done) {
        MIX_PACKET *p = &t->Packet[t->First];
        ULONG i, j;
        for (j = 0; j < p->Parts; ++j)
            for (i = 0; i < MIX_CLIENTS; ++i)
                if (m->Client[i] && m->Client[i]->Epoch == p->Part[j].Epoch) {
                    m->Client[i]->Retired += p->Part[j].Bytes;
                    settle(m->Client[i], done);
                }
        t->First = (t->First + 1) % MIX_PACKETS;
        --t->Count;
    }
}

/* Caller holds Lock. Every request is returned as a removed device's, which
 * is how WDMWAVE.DLL learns that a stream is over. */
static VOID failMixer(PC_MIXER *m, LIST_ENTRY *done)
{
    ULONG i;
    m->Failed = TRUE;
    for (i = 0; i < MIX_CLIENTS; ++i)
        if (m->Client[i]) takeAll(m->Client[i], done, STATUS_DEVICE_REMOVED);
}

static NTSTATUS NTAPI packetDone(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    MIX_PACKET *p = context;
    MIX_TRANSPORT *t = p->Transport;
    PC_MIXER *m = t->Mixer;
    LIST_ENTRY done;
    KIRQL old;
    (void)device;
    InitializeListHead(&done);
    KeAcquireSpinLock(&m->Lock, &old);
    p->Done = TRUE;
    if (t == m->Transport) {
        /* Played, or cut by a STOP: anything else did not reach the device
         * and never will. */
        if (!NT_SUCCESS(irp->IoStatus.Status) && irp->IoStatus.Status != STATUS_CANCELLED) failMixer(m, &done);
        commit(m, &done);
        wakeDpc(m);
    }
    KeReleaseSpinLock(&m->Lock, old);
    finishRequests(m, &done);
    transportRelease(t);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

/* Mixes and submits while a packet is free and a client has audio, at most
 * MIX_PACKETS packets a call; one thread at a time, so the pin takes the
 * packets in the order they were mixed. */
static VOID pump(PC_MIXER *m)
{
    LIST_ENTRY done;
    ULONG budget = MIX_PACKETS;
    KIRQL old;
    InitializeListHead(&done);
    KeAcquireSpinLock(&m->Lock, &old);
    if (m->Building) {
        m->More = TRUE;
        KeReleaseSpinLock(&m->Lock, old);
        return;
    }
    m->Building = TRUE;
    do {
        m->More = FALSE;
        while (budget && m->Transport && m->Transport->Count < MIX_PACKETS && !m->Halting && !m->Closing && !m->Failed) {
            MIX_TRANSPORT *t = m->Transport;
            MIX_PACKET *p = &t->Packet[(t->First + t->Count) % MIX_PACKETS];
            if (!buildPacket(m, p, &done)) break;
            --budget;
            ++t->Count;
            p->Done = p->Kept->Played = FALSE;
            WhInterlockedAdd(&t->References, 1);     /* packetDone's */
            KeReleaseSpinLock(&m->Lock, old);
            finishRequests(m, &done);
            IoInitializeIrp(p->Irp, IoSizeOfIrp(1), 1);
            IoSetCompletionRoutine(p->Irp, packetDone, p, TRUE, TRUE, TRUE);
            PcPinWriteInternal(t->Pin, p->Irp, p->Kept, p->Mdl, p->Data, t->Bytes);
            KeAcquireSpinLock(&m->Lock, &old);
        }
    } while (m->More && budget);
    m->Building = FALSE;
    if (!budget) wakeDpc(m);
    if (m->Halting) KeSetEvent(&m->Quiet, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&m->Lock, old);
    finishRequests(m, &done);
}

static VOID NTAPI mixerDpc(PKDPC dpc, PVOID context, PVOID a, PVOID b)
{
    PC_MIXER *m = context;
    KIRQL old;
    (void)dpc; (void)a; (void)b;
    KeAcquireSpinLock(&m->Lock, &old);
    m->DpcQueued = FALSE;
    KeReleaseSpinLock(&m->Lock, old);
    pump(m);
    mixerRelease(m);
}

/* From here to resume no packet is mixed or submitted. */
static VOID halt(PC_MIXER *m)
{
    BOOLEAN wait;
    KIRQL old;
    KeAcquireSpinLock(&m->Lock, &old);
    m->Halting = TRUE;
    wait = m->Building;
    if (wait) KeResetEvent(&m->Quiet);
    KeReleaseSpinLock(&m->Lock, old);
    if (wait) WhWaitForSingleObject(&m->Quiet, Executive, KernelMode, FALSE, NULL);
}

static VOID resume(PC_MIXER *m)
{
    KIRQL old;
    KeAcquireSpinLock(&m->Lock, &old);
    m->Halting = FALSE;
    wakeDpc(m);
    KeReleaseSpinLock(&m->Lock, old);
}

/* ------------------------------------------------------------- transport */

static BOOLEAN preparePackets(MIX_TRANSPORT *t)
{
    ULONG i;
    for (i = 0; i < MIX_PACKETS; ++i) {
        MIX_PACKET *p = &t->Packet[i];
        p->Transport = t;
        p->Irp = WhAlloc(NonPagedPool, IoSizeOfIrp(1));
        p->Data = WhAlloc(NonPagedPool, t->Bytes);
        p->Kept = WhAlloc(NonPagedPool, sizeof(*p->Kept));
        if (!p->Irp || !p->Data || !p->Kept) return FALSE;
        p->Mdl = IoAllocateMdl(p->Data, t->Bytes, FALSE, FALSE, NULL);
        if (!p->Mdl) return FALSE;
        MmBuildMdlForNonPagedPool(p->Mdl);
    }
    return TRUE;
}

/* The transport in PAUSE, or NULL: the rate asked for, the other of 44,100
 * and 48,000 Hz, 22,050 Hz, then the pin's own highest and lowest; at each,
 * 16-bit stereo, 16-bit mono, then 8 bits. FilesLock is held. */
static MIX_TRANSPORT *createTransport(PC_MIXER *m, ULONG rate)
{
    static const struct { USHORT Bits, Channels; } shapes[] = { { 16, 2 }, { 16, 1 }, { 8, 2 }, { 8, 1 } };
    MIX_TRANSPORT *t = WhAlloc(NonPagedPool, sizeof(*t));
    ULONG rates[5], i, j, k;
    if (!t) return NULL;
    t->References = 1;
    t->Mixer = m;
    t->Asked = rate;
    WhInterlockedAdd(&m->References, 1);
    rates[0] = rate;
    rates[1] = rate == 44100 ? MIX_RATE : 44100;
    rates[2] = 22050;
    PcPinRateRange(m->Port, m->PinId, &rates[4], &rates[3]);
    for (i = 0; i < 5; ++i) {
        for (k = 0; k < i && rates[k] != rates[i]; ++k) ;
        if (k < i || rates[i] > MIX_RATE || rates[i] < 1000) continue;
        for (j = 0; j < sizeof(shapes) / sizeof(shapes[0]); ++j) {
            PC_PIN *pin;
            NTSTATUS status = PcPinCreateInternal(m->Port, m->PinId, rates[i], shapes[j].Channels, shapes[j].Bits, &pin);
            if (!NT_SUCCESS(status)) continue;
            status = PcPinStateInternal(pin, KSSTATE_PAUSE);
            if (NT_SUCCESS(status)) {
                PcPinAddRef(pin);
                t->Pin = pin;
                t->Format.wFormatTag = 1;
                t->Format.nChannels = shapes[j].Channels;
                t->Format.wBitsPerSample = shapes[j].Bits;
                t->Format.nBlockAlign = (USHORT)(shapes[j].Channels * shapes[j].Bits / 8);
                t->Format.nSamplesPerSec = rates[i];
                t->Format.nAvgBytesPerSec = rates[i] * t->Format.nBlockAlign;
                t->Frames = rates[i] * MIX_MS / 1000;
                t->Bytes = t->Frames * t->Format.nBlockAlign;
                if (preparePackets(t)) {
                    WhLog("portcls: mixer on pin %u, %u Hz, %u channel(s), %u bit\n", m->PinId, rates[i],
                          shapes[j].Channels, shapes[j].Bits);
                    return t;
                }
                PcPinStopInternal(pin);
                PcPinCloseInternal(pin);
                transportRelease(t);
                return NULL;
            }
            PcPinStopInternal(pin);
            PcPinCloseInternal(pin);
        }
    }
    transportRelease(t);
    return NULL;
}

/* Ends the transport: its pin is stopped and closed, and its packets freed
 * once the miniport has returned the last. Halted, or no client left. */
static VOID closeTransport(PC_MIXER *m)
{
    MIX_TRANSPORT *t = m->Transport;
    KIRQL old;
    if (!t) return;
    PcPinStopInternal(t->Pin);
    KeAcquireSpinLock(&m->Lock, &old);
    m->Transport = NULL;
    KeReleaseSpinLock(&m->Lock, old);
    PcPinCloseInternal(t->Pin);
    transportRelease(t);
}

/* A new transport at the rate, or else at another; the converters start
 * again. Halted, with FilesLock held. */
static BOOLEAN replaceTransport(PC_MIXER *m, ULONG rate)
{
    MIX_TRANSPORT *t;
    ULONG i;
    KIRQL old;
    closeTransport(m);
    t = createTransport(m, rate);
    if (!t) return FALSE;
    KeAcquireSpinLock(&m->Lock, &old);
    m->Transport = t;
    for (i = 0; i < MIX_CLIENTS; ++i)
        if (m->Client[i])
            WkPcmResetQuality(&m->Client[i]->Rs, m->Client[i]->Format.nSamplesPerSec, t->Format.nSamplesPerSec,
                              m->Client[i]->Rs.Quality);
    KeReleaseSpinLock(&m->Lock, old);
    return TRUE;
}

static VOID fail(PC_MIXER *m)
{
    LIST_ENTRY done;
    KIRQL old;
    InitializeListHead(&done);
    KeAcquireSpinLock(&m->Lock, &old);
    failMixer(m, &done);
    KeReleaseSpinLock(&m->Lock, old);
    WhLog("portcls: mixer on pin %u failed\n", m->PinId);
    finishRequests(m, &done);
}

/* Caller holds Lock. */
static BOOLEAN anyRunning(const PC_MIXER *m)
{
    ULONG i;
    for (i = 0; i < MIX_CLIENTS; ++i)
        if (m->Client[i] && m->Client[i]->Running) return TRUE;
    return FALSE;
}

/* At a start from rest: nothing queued and no converter holding audio, the
 * transport takes the rate of the client that starts (section 4.6). */
static BOOLEAN retune(PC_MIXER *m, const MIX_CLIENT *c)
{
    ULONG rate = mixRate(c->Format.nSamplesPerSec), i;
    BOOLEAN rest, ok = TRUE;
    KIRQL old;
    if (m->Transport->Format.nSamplesPerSec == rate || m->Transport->Asked == rate) return TRUE;
    halt(m);
    KeAcquireSpinLock(&m->Lock, &old);
    rest = !m->Transport->Count && !m->Failed;
    for (i = 0; i < MIX_CLIENTS; ++i)
        if (m->Client[i] && WkPcmHeld(&m->Client[i]->Rs)) rest = FALSE;
    KeReleaseSpinLock(&m->Lock, old);
    if (rest) ok = replaceTransport(m, rate);
    resume(m);
    return ok;
}

/* Cuts the transport's tail after a client stopped, unless a packet holds
 * another client's audio. FALSE when the transport did not come back. */
static BOOLEAN cutTail(PC_MIXER *m)
{
    MIX_TRANSPORT *t = m->Transport;
    ULONG i, j, k, left;
    BOOLEAN shared = FALSE, ok = TRUE, running;
    KIRQL old;
    if (!t || m->Failed) return TRUE;
    halt(m);
    KeAcquireSpinLock(&m->Lock, &old);
    for (i = 0; i < t->Count; ++i) {
        const MIX_PACKET *p = &t->Packet[(t->First + i) % MIX_PACKETS];
        for (j = 0; j < p->Parts; ++j)
            for (k = 0; k < MIX_CLIENTS; ++k)
                if (m->Client[k] && m->Client[k]->Epoch == p->Part[j].Epoch) shared = TRUE;
    }
    left = t->Count;
    running = anyRunning(m);
    KeReleaseSpinLock(&m->Lock, old);
    if (left && !shared) {
        PcPinStopInternal(t->Pin);
        KeAcquireSpinLock(&m->Lock, &old);
        left = t->Count;
        KeReleaseSpinLock(&m->Lock, old);
        /* A miniport that keeps a mapping keeps its packets: a fresh pin. */
        ok = left ? replaceTransport(m, t->Format.nSamplesPerSec) : NT_SUCCESS(PcPinStateInternal(t->Pin, KSSTATE_PAUSE));
        if (ok && running) ok = NT_SUCCESS(PcPinStateInternal(m->Transport->Pin, KSSTATE_RUN));
    }
    resume(m);
    return ok;
}

/* --------------------------------------------------------------- clients */

/* Caller holds Lock. The client's played bytes with the part of each queued
 * packet the pin has played; cursor is PcPinCursor's, read before. */
static ULONGLONG played(const PC_MIXER *m, const MIX_CLIENT *c, ULONGLONG cursor)
{
    const MIX_TRANSPORT *t = m->Transport;
    ULONGLONG bytes = c->Retired;
    ULONG i, j;
    if (!t || m->Failed) return bytes;
    for (i = 0; i < t->Count; ++i) {
        const MIX_PACKET *p = &t->Packet[(t->First + i) % MIX_PACKETS];
        ULONG part = p->Done ? t->Bytes : PcPinPacketPlayed(t->Pin, p->Kept, cursor), frames = part / t->Format.nBlockAlign;
        for (j = 0; j < p->Parts; ++j)
            if (p->Part[j].Epoch == c->Epoch) {
                ULONG share = frames >= p->Part[j].Frames ? p->Part[j].Bytes : p->Part[j].Bytes * frames / p->Part[j].Frames;
                bytes += share - share % c->Format.nBlockAlign;
            }
        if (part < t->Bytes) break;
    }
    return bytes;
}

static ULONGLONG clientCursor(PC_MIXER *m)
{
    MIX_TRANSPORT *t;
    ULONGLONG cursor = 0;
    KIRQL old;
    KeAcquireSpinLock(&m->Lock, &old);
    t = m->Transport;
    if (t) WhInterlockedAdd(&t->References, 1);
    KeReleaseSpinLock(&m->Lock, old);
    if (t) {
        cursor = PcPinCursor(t->Pin);
        transportRelease(t);
    }
    return cursor;
}

/* The client leaves RUN: its position stays where it is now, whatever of
 * its queued audio plays on with another client's. */
static NTSTATUS clientPause(MIX_CLIENT *c)
{
    PC_MIXER *m = c->Mixer;
    ULONGLONG cursor = clientCursor(m);
    BOOLEAN last;
    KIRQL old;
    KeAcquireSpinLock(&m->Lock, &old);
    last = c->Running;
    if (c->Running) {
        c->Hold = played(m, c, cursor) - c->Skipped;
        if (c->Hold < c->Largest) c->Hold = c->Largest;
        c->Held = TRUE;
        c->Running = FALSE;
        last = !anyRunning(m);
    }
    KeReleaseSpinLock(&m->Lock, old);
    if (!last || m->Failed || !m->Transport) return STATUS_SUCCESS;
    return PcPinStateInternal(m->Transport->Pin, KSSTATE_PAUSE);
}

static NTSTATUS clientRun(MIX_CLIENT *c)
{
    PC_MIXER *m = c->Mixer;
    ULONGLONG cursor;
    BOOLEAN first;
    KIRQL old;
    if (m->Failed) return STATUS_DEVICE_REMOVED;
    KeAcquireSpinLock(&m->Lock, &old);
    first = !anyRunning(m);
    KeReleaseSpinLock(&m->Lock, old);
    if (first && !retune(m, c)) return STATUS_UNSUCCESSFUL;
    cursor = clientCursor(m);
    KeAcquireSpinLock(&m->Lock, &old);
    if (c->Held) {
        /* What played after the pause is not counted twice. */
        c->Skipped = played(m, c, cursor) - c->Hold;
        c->Held = FALSE;
    }
    c->Running = TRUE;
    KeReleaseSpinLock(&m->Lock, old);
    pump(m);                                         /* the pin runs with its first packets queued */
    return first ? PcPinStateInternal(m->Transport->Pin, KSSTATE_RUN) : STATUS_SUCCESS;
}

/* Caller holds Lock. */
static VOID clientReset(MIX_CLIENT *c, LIST_ENTRY *done)
{
    PC_MIXER *m = c->Mixer;
    takeAll(c, done, STATUS_CANCELLED);
    c->Epoch = ++m->Epochs;
    c->Queued = c->Mixed = c->Retired = c->Hold = c->Skipped = c->Largest = 0;
    c->Held = FALSE;
    WkPcmResetQuality(&c->Rs, c->Format.nSamplesPerSec,
                      m->Transport ? m->Transport->Format.nSamplesPerSec : c->Format.nSamplesPerSec, c->Rs.Quality);
}

static NTSTATUS clientStop(MIX_CLIENT *c)
{
    PC_MIXER *m = c->Mixer;
    LIST_ENTRY done;
    NTSTATUS status = clientPause(c);
    KIRQL old;
    InitializeListHead(&done);
    KeAcquireSpinLock(&m->Lock, &old);
    clientReset(c, &done);
    KeReleaseSpinLock(&m->Lock, old);
    finishRequests(m, &done);
    if (!cutTail(m) && NT_SUCCESS(status)) status = STATUS_UNSUCCESSFUL;
    return status;
}

/* FilesLock is held. A transport that does not follow a client's state is
 * of no more use to any client. */
static NTSTATUS clientState(MIX_CLIENT *c, KSSTATE state)
{
    PC_MIXER *m = c->Mixer;
    NTSTATUS status = STATUS_SUCCESS;
    if (c->Cleaned) return STATUS_CANCELLED;
    if (m->Failed) return STATUS_DEVICE_REMOVED;
    if (state == c->State) return STATUS_SUCCESS;
    if (state == KSSTATE_RUN) status = clientRun(c);
    else if (state == KSSTATE_STOP) status = clientStop(c);
    else if (c->State == KSSTATE_RUN) status = clientPause(c);
    if (!NT_SUCCESS(status)) fail(m);
    else c->State = state;
    return status;
}

/* The user's PCM format, whole and self-consistent, or FALSE (section 6.1). */
static BOOLEAN clientFormat(const KSDATAFORMAT *f, WAVEFMT *out)
{
    const WAVEFORMATEX *w = &((const KSDATAFORMAT_WAVEFORMATEX *)f)->WaveFormatEx;
    if (f->FormatSize < sizeof(KSDATAFORMAT) + FIELD_OFFSET(WAVEFORMATEX, cbSize) || !PcIsPcmFormat(f)) return FALSE;
    if (w->wFormatTag != 1 || (w->wBitsPerSample != 8 && w->wBitsPerSample != 16) || (w->nChannels != 1 && w->nChannels != 2) ||
        w->nSamplesPerSec < 1000 || w->nSamplesPerSec > 192000 || w->nBlockAlign != w->nChannels * w->wBitsPerSample / 8 ||
        w->nAvgBytesPerSec != w->nSamplesPerSec * w->nBlockAlign) return FALSE;
    WhZero(out, sizeof(*out));
    out->wFormatTag = 1;
    out->nChannels = w->nChannels;
    out->wBitsPerSample = w->wBitsPerSample;
    out->nBlockAlign = w->nBlockAlign;
    out->nSamplesPerSec = w->nSamplesPerSec;
    out->nAvgBytesPerSec = w->nAvgBytesPerSec;
    return TRUE;
}

BOOLEAN PcPinMixed(PC_PORT *port, ULONG pin)
{
    const PCPIN_DESCRIPTOR *d;
    const KSPIN_DESCRIPTOR *k;
    if (!port->Description || pin >= port->Description->PinCount || !WhAudioPolicy.SoftwareMixer ||
        (port->Kind != PC_PORT_WAVEPCI && port->Kind != PC_PORT_WAVECYCLIC && port->Kind != PC_PORT_WAVERT)) return FALSE;
    k = &port->KsPins[pin];
    if (k->DataFlow != KSPIN_DATAFLOW_IN ||
        (k->Communication != KSPIN_COMMUNICATION_SINK && k->Communication != KSPIN_COMMUNICATION_BOTH)) return FALSE;
    d = (const PCPIN_DESCRIPTOR *)((const UCHAR *)port->Description->Pins + pin * port->Description->PinSize);
    return WhAudioPolicy.SoftwareMixer == 2 || d->MaxFilterInstanceCount == 1;
}

static PC_MIXER *createMixer(PC_PORT *port, ULONG pin, ULONG rate)
{
    PC_MIXER *m = WhAlloc(NonPagedPool, sizeof(*m));
    if (!m) return NULL;
    m->References = 1;
    m->Port = port;
    m->PinId = pin;
    KeInitializeSpinLock(&m->Lock);
    KeInitializeDpc(&m->Dpc, mixerDpc, m);
    KeInitializeEvent(&m->Quiet, SynchronizationEvent, FALSE);
    m->Transport = createTransport(m, mixRate(rate));
    if (m->Transport) return m;
    mixerRelease(m);
    return NULL;
}

/* A client object in place of a pin; FALSE when the create is an ordinary
 * one: another caller, another format, a pin that is not mixed, or no
 * transport to be had. FilesLock is held. */
BOOLEAN PcMixCreate(PC_PORT *port, KPROCESSOR_MODE mode, const KSPIN_CONNECT *connect, PFILE_OBJECT file, NTSTATUS *status)
{
    const KSDATAFORMAT *f = (const KSDATAFORMAT *)(connect + 1);
    PC_MIXER *m;
    MIX_CLIENT *c;
    WAVEFMT format;
    ULONG i;
    KIRQL old;
    if (mode != UserMode || connect->Priority.PrioritySubClass != WK_MIX_MARK || !PcPinMixed(port, connect->PinId) ||
        !clientFormat(f, &format)) return FALSE;
    m = port->Mixer[connect->PinId];
    if (m && m->Failed) return FALSE;
    c = WhAlloc(NonPagedPool, sizeof(*c));
    if (!c) { *status = STATUS_INSUFFICIENT_RESOURCES; return TRUE; }
    if (!m) {
        m = createMixer(port, connect->PinId, format.nSamplesPerSec);
        if (!m) { WhFree(c); return FALSE; }
    }
    for (i = 0; i < MIX_CLIENTS && m->Client[i]; ++i) ;
    if (i == MIX_CLIENTS) {
        WhFree(c);
        *status = STATUS_UNSUCCESSFUL;               /* the pin's own limit is told so too */
        return TRUE;
    }
    c->Type = PC_OBJ_MIXCLIENT;
    c->Mixer = m;
    c->Format = format;
    WhCopy(&c->Ks, f, f->FormatSize < sizeof(c->Ks) ? f->FormatSize : sizeof(c->Ks));
    c->Ks.DataFormat.FormatSize = sizeof(c->Ks);
    c->Ks.WaveFormatEx.cbSize = 0;
    c->State = KSSTATE_STOP;
    c->Rs.Quality = (USHORT)WhAudioPolicy.Quality;
    InitializeListHead(&c->Irps);
    WhInterlockedAdd(&m->References, 1);
    KeAcquireSpinLock(&m->Lock, &old);
    c->Epoch = ++m->Epochs;
    WkPcmResetQuality(&c->Rs, format.nSamplesPerSec, m->Transport->Format.nSamplesPerSec, c->Rs.Quality);
    m->Client[i] = c;
    KeReleaseSpinLock(&m->Lock, old);
    port->Mixer[connect->PinId] = m;
    file->FsContext = c;
    file->FsContext2 = NULL;
    WhLog("portcls: mixer client %u on pin %u, %u Hz, %u channel(s), %u bit\n", i, m->PinId, format.nSamplesPerSec,
          format.nChannels, format.wBitsPerSample);
    *status = STATUS_SUCCESS;
    return TRUE;
}

/* IRP_MJ_CLEANUP, with FilesLock held. */
VOID PcMixCleanup(PVOID object)
{
    MIX_CLIENT *c = object;
    PC_MIXER *m = c->Mixer;
    KIRQL old;
    KeAcquireSpinLock(&m->Lock, &old);
    c->Cleaned = TRUE;                               /* no write is taken from here */
    KeReleaseSpinLock(&m->Lock, old);
    if (!NT_SUCCESS(clientStop(c)) && !m->Failed) fail(m);
}

/* IRP_MJ_CLOSE, with FilesLock held: the last client closes the transport. */
VOID PcMixClose(PVOID object)
{
    MIX_CLIENT *c = object;
    PC_MIXER *m = c->Mixer;
    BOOLEAN last = TRUE;
    ULONG i;
    KIRQL old;
    KeAcquireSpinLock(&m->Lock, &old);
    for (i = 0; i < MIX_CLIENTS; ++i) {
        if (m->Client[i] == c) m->Client[i] = NULL;
        if (m->Client[i]) last = FALSE;
    }
    KeReleaseSpinLock(&m->Lock, old);
    WhFree(c);
    if (last) {
        halt(m);
        KeAcquireSpinLock(&m->Lock, &old);
        m->Closing = TRUE;
        KeReleaseSpinLock(&m->Lock, old);
        closeTransport(m);
        m->Port->Mixer[m->PinId] = NULL;
        mixerRelease(m);                             /* the port's */
    }
    mixerRelease(m);                                 /* the client's */
}

/* The device is gone, whether or not a packet was queued. FilesLock is held. */
VOID PcMixRemoved(PC_PORT *port)
{
    ULONG i;
    for (i = 0; i < PC_MAX_PINS; ++i)
        if (port->Mixer[i]) fail(port->Mixer[i]);
}

NTSTATUS PcMixProperty(PVOID object, const KSPROPERTY *p, PVOID out, ULONG capacity, ULONG_PTR *information)
{
    MIX_CLIENT *c = object;
    PC_MIXER *m = c->Mixer;
    PC_DEVICE *dev = m->Port->Device;
    BOOLEAN get = (p->Flags & KSPROPERTY_TYPE_GET) != 0;
    const VOID *data = NULL;
    KSAUDIO_POSITION position;
    ULONG bytes = 0, version = 1;
    if (p->Flags & KSPROPERTY_TYPE_TOPOLOGY) return STATUS_NOT_FOUND;
    if (PcGuidEqual(&p->Set, &KSPROPSETID_Connection)) {
        if (p->Id == KSPROPERTY_CONNECTION_STATE && (p->Flags & KSPROPERTY_TYPE_SET)) {
            KSSTATE state;
            NTSTATUS status;
            if (capacity < sizeof(state)) return STATUS_BUFFER_TOO_SMALL;
            state = *(KSSTATE *)out;
            if ((ULONG)state > KSSTATE_RUN) return STATUS_INVALID_PARAMETER;
            WhWaitForSingleObject(&dev->FilesLock, Executive, KernelMode, FALSE, NULL);
            status = clientState(c, state);
            KeSetEvent(&dev->FilesLock, IO_NO_INCREMENT, FALSE);
            return status;
        }
        if (p->Id == KSPROPERTY_CONNECTION_STATE && get) { data = &c->State; bytes = sizeof(c->State); }
        if (p->Id == KSPROPERTY_CONNECTION_DATAFORMAT && get) { data = &c->Ks; bytes = sizeof(c->Ks); }
    } else if (PcGuidEqual(&p->Set, &KSPROPSETID_Audio) && p->Id == KSPROPERTY_AUDIO_POSITION && get) {
        ULONGLONG cursor = clientCursor(m);
        KIRQL old;
        KeAcquireSpinLock(&m->Lock, &old);
        position.PlayOffset = c->Held ? c->Hold : played(m, c, cursor) - c->Skipped;
        if (position.PlayOffset < c->Largest) position.PlayOffset = c->Largest;
        c->Largest = position.PlayOffset;
        position.WriteOffset = c->Queued;
        KeReleaseSpinLock(&m->Lock, old);
        data = &position;
        bytes = sizeof(position);
    } else if (PcGuidEqual(&p->Set, &clientSet) && !p->Id && get) {
        data = &version;
        bytes = sizeof(version);
    }
    if (!data) return STATUS_NOT_FOUND;
    *information = bytes;
    if (!capacity) return STATUS_BUFFER_OVERFLOW;
    if (capacity < bytes) return STATUS_BUFFER_TOO_SMALL;
    WhCopy(out, data, bytes);
    return STATUS_SUCCESS;
}

/* IOCTL_KS_WRITE_STREAM: the headers are captured and their data locked in
 * the caller's context, as streamIo does. */
NTSTATUS PcMixWrite(PVOID object, PIRP irp, PIO_STACK_LOCATION s)
{
    MIX_CLIENT *c = object;
    PC_MIXER *m = c->Mixer;
    PVOID user = irp->UserBuffer, mapping, address;
    PMDL mdl;
    ULONG bytes = s->Parameters.DeviceIoControl.OutputBufferLength, offset, count = 0;
    PUCHAR headers;
    MIX_IRP *r;
    LIST_ENTRY done;
    NTSTATUS status;
    KIRQL old;
    if (bytes < sizeof(KSSTREAM_HEADER)) {
        user = s->Parameters.DeviceIoControl.Type3InputBuffer;
        bytes = s->Parameters.DeviceIoControl.InputBufferLength;
    }
    if (bytes < sizeof(KSSTREAM_HEADER) || bytes > MIX_HEADERS * sizeof(KSSTREAM_HEADER) * 4 || !PcUserRange(irp, user, bytes))
        return STATUS_INVALID_BUFFER_SIZE;
    headers = WhAlloc(NonPagedPool, bytes);
    r = WhAlloc(NonPagedPool, sizeof(*r) + (MIX_HEADERS - 1) * sizeof(r->Data[0]));
    status = STATUS_INSUFFICIENT_RESOURCES;
    if (!headers || !r) goto failed;
    status = PcMapStreamBuffer(user, bytes, irp->RequestorMode, IoReadAccess, &mdl, &mapping, &address);
    if (!NT_SUCCESS(status)) goto failed;
    WhCopy(headers, address, bytes);
    MmUnmapLockedPages(mapping, mdl);
    MmUnlockPages(mdl);
    IoFreeMdl(mdl);
    for (offset = 0; offset < bytes; ++count) {
        const KSSTREAM_HEADER *h = (const KSSTREAM_HEADER *)(headers + offset);
        ULONG size, length;
        status = STATUS_INVALID_BUFFER_SIZE;
        if (count == MIX_HEADERS || bytes - offset < sizeof(*h)) goto failed;
        size = h->Size ? h->Size : sizeof(*h);
        length = h->DataUsed;
        if (size < sizeof(*h) || size > bytes - offset || (size & 7) || length > h->FrameExtent) goto failed;
        if (length % c->Format.nBlockAlign) { status = STATUS_INVALID_PARAMETER; goto failed; }
        status = STATUS_INSUFFICIENT_RESOURCES;
        if (length > MIX_LOCKED - r->Bytes) goto failed;
        if (length) {
            status = STATUS_INVALID_USER_BUFFER;
            if (!PcUserRange(irp, h->Data, length)) goto failed;
            status = PcMapStreamBuffer(h->Data, length, irp->RequestorMode, IoReadAccess, &mdl, &mapping, &address);
            if (!NT_SUCCESS(status)) goto failed;
            r->Data[r->Parts].Mdl = mdl;
            r->Data[r->Parts].Mapping = mapping;
            r->Data[r->Parts].Data = address;
            r->Data[r->Parts].Length = length;
            ++r->Parts;
            r->Bytes += length;
        }
        offset += size;
    }
    WhFree(headers);
    headers = NULL;
    r->Irp = irp;
    r->Client = c;
    r->Status = STATUS_SUCCESS;
    InitializeListHead(&done);
    KeAcquireSpinLock(&m->Lock, &old);
    status = m->Failed ? STATUS_DEVICE_REMOVED : c->Cleaned ? STATUS_CANCELLED :
             c->IrpCount >= MIX_IRPS || r->Bytes > MIX_LOCKED - c->Locked ? STATUS_INSUFFICIENT_RESOURCES : STATUS_SUCCESS;
    if (!NT_SUCCESS(status)) {
        KeReleaseSpinLock(&m->Lock, old);
        goto failed;
    }
    irp->Tail.Overlay.DriverContext[0] = r;
    irp->IoStatus.Information = bytes;
    IoMarkIrpPending(irp);
    c->Queued += r->Bytes;
    r->End = c->Queued;
    c->Locked += r->Bytes;
    c->IrpCount++;
    r->Listed = TRUE;
    InsertTailList(&c->Irps, &r->Link);
    r->CancelRegistered = TRUE;
    (void)IoSetCancelRoutine(irp, cancelRequest);
    /* Cancelled before the routine was set: IoCancelIrp did not call it. */
    if (irp->Cancel && IoSetCancelRoutine(irp, NULL)) {
        r->CancelRegistered = FALSE;
        dropUnmixed(r);
        takeRequest(r, &done, STATUS_CANCELLED);
    }
    settle(c, &done);
    if (c->Running) wakeDpc(m);
    KeReleaseSpinLock(&m->Lock, old);
    finishRequests(m, &done);
    return STATUS_PENDING;

failed:
    if (r) freeRequest(r);
    WhFree(headers);
    return status;
}
