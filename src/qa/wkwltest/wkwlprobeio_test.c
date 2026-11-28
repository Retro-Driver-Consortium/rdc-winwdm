/* Host tests for the cancellation fixture's native completion waits.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <string.h>

typedef int BOOLEAN, NDIS_STATUS, NDIS_EVENT, LONG;
typedef unsigned char UCHAR;
typedef unsigned long ULONG;
typedef void VOID, *NDIS_HANDLE, *PNDIS_PACKET, *PNDIS_BUFFER;
enum {FALSE, TRUE};
enum {NDIS_STATUS_SUCCESS, NDIS_STATUS_PENDING, NDIS_STATUS_FAILURE};

static unsigned checks, failures, waited, freed, closed, deregistered;
static int closeResult;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)
static BOOLEAN NdisWaitEvent(NDIS_EVENT *event, unsigned ms) { waited = ms; return *event; }
static void NdisResetEvent(NDIS_EVENT *event) { *event = FALSE; }
static void releaseShadow(PNDIS_PACKET p) { CHECK(p != NULL); ++freed; }
#define NdisFreePacket releaseShadow
#define NdisFreeBuffer releaseShadow
#define NdisFreePacketPool releaseShadow
#define NdisFreeBufferPool releaseShadow
static void NdisCloseAdapter(NDIS_STATUS *status, NDIS_HANDLE handle)
{ CHECK(handle != NULL); ++closed; *status = closeResult; }
static void NdisDeregisterProtocol(NDIS_STATUS *status, NDIS_HANDLE protocol)
{ CHECK(protocol != NULL); ++deregistered; *status = NDIS_STATUS_SUCCESS; }
static void say(const char *message, unsigned n) { (void)message; (void)n; }
#define zero(p, n) memset(p, 0, n)
#ifndef PROBE_IO_SOURCE
#define PROBE_IO_SOURCE "wkwlprobeio.h"
#endif
#include PROBE_IO_SOURCE

int main(void)
{
    PROBE_IO io = {0};
    PROBE_BINDING *b = &io.Bindings[0];
    NDIS_EVENT ready = TRUE;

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
