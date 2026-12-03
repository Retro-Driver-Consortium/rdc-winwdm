/* Host tests for the cancellation fixture's native completion waits.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>

typedef int BOOLEAN, NDIS_STATUS, NDIS_EVENT, NDIS_SPIN_LOCK, LONG;
typedef unsigned char UCHAR;
typedef unsigned short USHORT, WCHAR;
typedef struct { USHORT Length, MaximumLength; WCHAR *Buffer; } NDIS_STRING;
typedef struct { USHORT Length, MaximumLength; char *Buffer; } ANSI_STRING;
typedef unsigned long ULONG;
typedef void VOID, *NDIS_HANDLE, *PNDIS_PACKET, *PNDIS_BUFFER;
enum {FALSE, TRUE};
enum {NDIS_STATUS_SUCCESS, NDIS_STATUS_PENDING, NDIS_STATUS_FAILURE, NDIS_STATUS_BAD_VERSION,
      NDIS_STATUS_ADAPTER_NOT_FOUND};
typedef struct { unsigned MajorNdisVersion; } NDIS30_PROTOCOL_CHARACTERISTICS, *PNDIS_PROTOCOL_CHARACTERISTICS;
typedef struct { unsigned MajorNdisVersion, Extended; } NDIS50_PROTOCOL_CHARACTERISTICS;

static unsigned checks, failures, waited, freed, closed, deregistered;
static unsigned signaled;
static int closeResult, registerResults[2];
static unsigned registerCalls, protocolVersion[2], protocolBytes[2];
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)
static BOOLEAN NdisWaitEvent(NDIS_EVENT *event, unsigned ms) { waited = ms; return *event; }
static void NdisResetEvent(NDIS_EVENT *event) { *event = FALSE; }
static void NdisSetEvent(NDIS_EVENT *event) { *event = TRUE; ++signaled; }
static void NdisAcquireSpinLock(NDIS_SPIN_LOCK *lock) { CHECK(!*lock); *lock = TRUE; }
static void NdisReleaseSpinLock(NDIS_SPIN_LOCK *lock) { CHECK(*lock); *lock = FALSE; }
static inline LONG NdisInterlockedIncrement(LONG *p)
{
    LONG value = ++*p;
    return (value > 0) - (value < 0);
}
static void releaseShadow(PNDIS_PACKET p) { CHECK(p != NULL); ++freed; }
#define NdisFreePacket releaseShadow
#define NdisFreeBuffer releaseShadow
#define NdisFreePacketPool releaseShadow
#define NdisFreeBufferPool releaseShadow
static void NdisCloseAdapter(NDIS_STATUS *status, NDIS_HANDLE handle)
{ CHECK(handle != NULL); ++closed; *status = closeResult; }
static void NdisRegisterProtocol(NDIS_STATUS *status, NDIS_HANDLE *protocol,
                                 PNDIS_PROTOCOL_CHARACTERISTICS chars, unsigned bytes)
{
    unsigned i = registerCalls++;
    CHECK(i < 2);
    if (i >= 2) { *status = NDIS_STATUS_FAILURE; return; }
    memcpy(&protocolVersion[i], chars, sizeof(protocolVersion[i]));
    protocolBytes[i] = bytes;
    *status = registerResults[i];
    if (*status == NDIS_STATUS_SUCCESS) *protocol = chars;
}
static void NdisDeregisterProtocol(NDIS_STATUS *status, NDIS_HANDLE protocol)
{ CHECK(protocol != NULL); ++deregistered; *status = NDIS_STATUS_SUCCESS; }
static void say(const char *message, unsigned n) { (void)message; (void)n; }
#define zero(p, n) memset(p, 0, n)
#ifndef PROBE_IO_SOURCE
#define PROBE_IO_SOURCE "wkwlprobeio.h"
#endif
#include PROBE_IO_SOURCE

static void registration(void)
{
    NDIS50_PROTOCOL_CHARACTERISTICS chars = {3, 0};
    NDIS_HANDLE protocol = NULL;

    registerCalls = 0;
    registerResults[0] = NDIS_STATUS_SUCCESS;
    CHECK(registerProbeProtocol(&protocol, &chars) == NDIS_STATUS_SUCCESS && protocol == &chars);
    CHECK(registerCalls == 1 && protocolVersion[0] == 3 && protocolBytes[0] == sizeof(NDIS30_PROTOCOL_CHARACTERISTICS));

    registerCalls = 0;
    registerResults[0] = NDIS_STATUS_FAILURE;
    protocol = NULL;
    CHECK(registerProbeProtocol(&protocol, &chars) == NDIS_STATUS_FAILURE && protocol == NULL);
    CHECK(registerCalls == 1 && chars.MajorNdisVersion == 3);

    registerCalls = 0;
    registerResults[0] = NDIS_STATUS_BAD_VERSION;
    registerResults[1] = NDIS_STATUS_SUCCESS;
    CHECK(registerProbeProtocol(&protocol, &chars) == NDIS_STATUS_SUCCESS && protocol == &chars);
    CHECK(registerCalls == 2 && protocolVersion[0] == 3 && protocolVersion[1] == 5 &&
          protocolBytes[1] == sizeof(chars));

    registerCalls = 0;
    registerResults[0] = NDIS_STATUS_FAILURE;
    protocol = NULL;
    CHECK(registerProbeProtocol(&protocol, &chars) == NDIS_STATUS_FAILURE && protocol == NULL);
    CHECK(registerCalls == 1 && protocolVersion[0] == 5 && protocolBytes[0] == sizeof(chars));
}

static void bindingName(void)
{
    WCHAR text[] = {'\\','D','e','v','i','c','e','\\','0','0','1','7',0};
    NDIS_STRING wide = {sizeof(text) - sizeof(*text), sizeof(text), text};
    ANSI_STRING ansi = {0};
    char storage[5];

    memset(storage, 1, sizeof(storage));

    CHECK(probeAnsiBinding(NDIS_STATUS_ADAPTER_NOT_FOUND, 5, &wide, &ansi, storage, sizeof(storage)));
    CHECK(!memcmp(storage, "0017", sizeof(storage)) && ansi.Buffer == storage &&
          ansi.Length == sizeof(storage) - 1 && ansi.MaximumLength == sizeof(storage));
    CHECK(!probeAnsiBinding(NDIS_STATUS_FAILURE, 5, &wide, &ansi, storage, sizeof(storage)));
    CHECK(!probeAnsiBinding(NDIS_STATUS_ADAPTER_NOT_FOUND, 3, &wide, &ansi, storage, sizeof(storage)));
    CHECK(!probeAnsiBinding(NDIS_STATUS_ADAPTER_NOT_FOUND, 5, &wide, &ansi, storage, sizeof(storage) - 1));
    --wide.Length;
    CHECK(!probeAnsiBinding(NDIS_STATUS_ADAPTER_NOT_FOUND, 5, &wide, &ansi, storage, sizeof(storage)));
    ++wide.Length;
    text[8] = 0x0130;
    CHECK(!probeAnsiBinding(NDIS_STATUS_ADAPTER_NOT_FOUND, 5, &wide, &ansi, storage, sizeof(storage)));
    text[8] = 0;
    CHECK(!probeAnsiBinding(NDIS_STATUS_ADAPTER_NOT_FOUND, 5, &wide, &ansi, storage, sizeof(storage)));
    text[8] = '0';
    text[1] = 'N';
    CHECK(!probeAnsiBinding(NDIS_STATUS_ADAPTER_NOT_FOUND, 5, &wide, &ansi, storage, sizeof(storage)));
}

int main(void)
{
    PROBE_IO io = {0};
    PROBE_SEND send = {0};
    PROBE_BINDING *b = &io.Bindings[0];
    NDIS_SPIN_LOCK lock = FALSE;
    NDIS_EVENT ready = TRUE;

    registration();
    bindingName();
    recordProbeCompletion(&lock, &send, NDIS_STATUS_FAILURE);
    CHECK(send.Completions == 1 && send.Status == NDIS_STATUS_FAILURE && send.Done && signaled == 1);
    recordProbeCompletion(&lock, &send, NDIS_STATUS_SUCCESS);
    CHECK(send.Completions == 2 && send.Status == NDIS_STATUS_FAILURE && signaled == 1);
    CHECK(waitProbe(&ready, TRUE, "", 0) && waited == 0);
    io.Sends[0].Native = io.Sends[0].Shadow = io.Sends[0].Buffer = &io;
    io.Packets = io.Buffers = &io;
    io.Submitted = 1;
    io.Protocols[0] = b->Handle = &io;
    b->Open = TRUE;
    CHECK(!cleanProbe(&io, releaseShadow, FALSE));
    CHECK(waited == 5000 && !freed && !closed && !deregistered && io.Submitted == 1);
    io.Sends[0].Done = TRUE;
    closeResult = NDIS_STATUS_PENDING;
    CHECK(!cleanProbe(&io, releaseShadow, FALSE));
    CHECK(waited == 5000 && freed == 5 && closed == 1 && !deregistered && b->Closing);
    CHECK(!cleanProbe(&io, releaseShadow, FALSE));
    CHECK(freed == 5 && closed == 1 && !deregistered);
    b->Idle = TRUE;
    b->Status = NDIS_STATUS_SUCCESS;
    CHECK(cleanProbe(&io, releaseShadow, FALSE));
    CHECK(!b->Open && !b->Closing && closed == 1 && deregistered == 1);

    b->Idle = FALSE; b->Opening = TRUE;
    io.Protocols[0] = &io;
    CHECK(!cleanProbe(&io, releaseShadow, FALSE));
    CHECK(waited == 5000 && b->Opening && closed == 1 && deregistered == 1);
    b->Idle = TRUE; b->Status = NDIS_STATUS_FAILURE;
    CHECK(cleanProbe(&io, releaseShadow, FALSE));
    CHECK(!b->Open && !b->Opening && closed == 1 && deregistered == 2);

    b->Idle = TRUE; b->Opening = TRUE; b->Status = NDIS_STATUS_SUCCESS;
    io.Protocols[0] = &io;
    closeResult = NDIS_STATUS_FAILURE;
    CHECK(!cleanProbe(&io, releaseShadow, FALSE));
    CHECK(!b->Open && !b->Opening && b->CloseFailed && closed == 2 && deregistered == 2);
    CHECK(!cleanProbe(&io, releaseShadow, FALSE));
    CHECK(closed == 2 && deregistered == 2);
    printf("wkwlprobeio: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
