/* Cancellation fixture state that must live through native completion.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#define PROBE_COUNT 4
#define PROBE_TIMEOUT 5000

typedef struct {
    NDIS_HANDLE Handle;
    NDIS_EVENT Idle;
    NDIS_STATUS Status;
    BOOLEAN Opening, Open, Closing, CloseFailed;
} PROBE_BINDING;
typedef struct {
    PROBE_BINDING *Binding;
    PNDIS_PACKET Native, Shadow;
    PNDIS_BUFFER Buffer;
    NDIS_EVENT Done;
    LONG Completions;
    NDIS_STATUS Status;
    UCHAR Frame[60];
} PROBE_SEND;
typedef struct {
    PROBE_SEND Sends[PROBE_COUNT];
    PROBE_BINDING Bindings[2];
    NDIS_HANDLE Protocols[2], Packets, Buffers;
    unsigned Submitted;
} PROBE_IO;

static VOID recordProbeCompletion(NDIS_SPIN_LOCK *lock, PROBE_SEND *s, NDIS_STATUS status)
{
    BOOLEAN first;
    NdisAcquireSpinLock(lock);
    first = s->Completions == 0;
    ++s->Completions;
    if (first) s->Status = status;
    NdisReleaseSpinLock(lock);
    if (first) NdisSetEvent(&s->Done);
}

static NDIS_STATUS registerProbeProtocol(NDIS_HANDLE *protocol,
                                         NDIS50_PROTOCOL_CHARACTERISTICS *chars)
{
    NDIS_STATUS status;
    if (chars->MajorNdisVersion == 3) {
        NdisRegisterProtocol(&status, protocol, (PNDIS_PROTOCOL_CHARACTERISTICS)chars,
                             sizeof(NDIS30_PROTOCOL_CHARACTERISTICS));
        if (status != NDIS_STATUS_BAD_VERSION) return status;
        chars->MajorNdisVersion = 5;
    }
    NdisRegisterProtocol(&status, protocol, (PNDIS_PROTOCOL_CHARACTERISTICS)chars, sizeof(*chars));
    return status;
}

/* The 9x miniport handle holds a wide device path. Native
 * NdisOpenAdapter instead takes the bare Net instance as bytes. */
static BOOLEAN probeAnsiBinding(NDIS_STATUS status, unsigned version, const NDIS_STRING *wide,
                                ANSI_STRING *ansi, char *storage, unsigned capacity)
{
    static const char prefix[] = "\\DEVICE\\";
    unsigned i, path = sizeof(prefix) - 1;
    if (status != NDIS_STATUS_ADAPTER_NOT_FOUND || version != 5 ||
        wide->Length != (path + 4) * sizeof(WCHAR) || capacity < 5) return FALSE;
    for (i = 0; i < path; ++i) {
        WCHAR c = wide->Buffer[i];
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        if (c != (WCHAR)prefix[i]) return FALSE;
    }
    for (i = 0; i < 4; ++i) {
        WCHAR c = wide->Buffer[path + i];
        if (c < '0' || c > '9') return FALSE;
        storage[i] = (char)c;
    }
    storage[4] = 0;
    ansi->Buffer = storage;
    ansi->Length = 4;
    ansi->MaximumLength = 5;
    return TRUE;
}

/* A failed CREATE can return while NDIS still owns these objects.
 * The next probe reaps them before starting. Unload must drain them
 * before discarding the fixture and its protocol callback code. */
static BOOLEAN waitProbe(NDIS_EVENT *event, BOOLEAN unloading, const char *label, unsigned index)
{
    if (NdisWaitEvent(event, unloading ? 0 : PROBE_TIMEOUT)) return TRUE;
    say(label, index);
    return FALSE;
}
static BOOLEAN cleanProbe(PROBE_IO *io, VOID (*release)(PNDIS_PACKET), BOOLEAN unloading)
{
    NDIS_STATUS status;
    unsigned i;

    for (i = 0; i < io->Submitted; ++i)
        if (!waitProbe(&io->Sends[i].Done, unloading, "native send completion timed out", i)) return FALSE;
    io->Submitted = 0;
    for (i = 0; i < PROBE_COUNT; ++i) {
        PROBE_SEND *s = &io->Sends[i];
        if (s->Shadow) release(s->Shadow);
        if (s->Native) NdisFreePacket(s->Native);
        if (s->Buffer) NdisFreeBuffer(s->Buffer);
        zero(s, sizeof(*s));
    }
    if (io->Buffers) NdisFreeBufferPool(io->Buffers);
    if (io->Packets) NdisFreePacketPool(io->Packets);
    io->Buffers = io->Packets = NULL;
    for (i = 0; i < 2; ++i) {
        PROBE_BINDING *b = &io->Bindings[i];
        if (b->Opening) {
            if (!waitProbe(&b->Idle, unloading, "native open timed out", i)) return FALSE;
            b->Opening = FALSE;
            b->Open = b->Status == NDIS_STATUS_SUCCESS;
        }
        if (b->CloseFailed) return FALSE;
        if (b->Open) {
            NdisResetEvent(&b->Idle);
            NdisCloseAdapter(&status, b->Handle);
            /* The binding handle is invalid from the first close call. */
            b->Open = FALSE;
            b->Closing = status == NDIS_STATUS_PENDING;
            if (!b->Closing && status != NDIS_STATUS_SUCCESS) {
                b->CloseFailed = TRUE;
                say("native close failed", (ULONG)status);
                return FALSE;
            }
        }
        if (b->Closing) {
            if (!waitProbe(&b->Idle, unloading, "native close timed out", i)) return FALSE;
            b->Closing = FALSE;
            if (b->Status != NDIS_STATUS_SUCCESS) {
                b->CloseFailed = TRUE;
                say("native close failed", (ULONG)b->Status);
                return FALSE;
            }
        }
        if (io->Protocols[i]) {
            NdisDeregisterProtocol(&status, io->Protocols[i]);
            if (status != NDIS_STATUS_SUCCESS) return FALSE;
            io->Protocols[i] = NULL;
        }
    }
    return TRUE;
}
