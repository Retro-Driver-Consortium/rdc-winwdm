/* NT UUID serialization with a model of the dispatcher's event handoff.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ntddk.h"
#include "../kernel/wdmrtl.h"

#define CHECK(test) do { \
    if (!(test)) { fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #test); exit(1); } \
} while (0)

typedef struct { unsigned char bytes[16]; } GUID;

static KIRQL irql;
static PKEVENT gate;
static unsigned waits, calls, releases;
static NTSTATUS waitStatus, coreStatus;
static ULONG WhNtVersion = 0x0400;
static BOOLEAN haveEnter = TRUE, haveLeave = TRUE, identified;
static unsigned apcDepth, expectedDepth, enters, leaves, nt31Enters;

static VOID NTAPI enterRegion(VOID)
{
    CHECK(!apcDepth);
    ++apcDepth;
    ++enters;
}

static VOID NTAPI enterNt31Region(VOID)
{
    ++nt31Enters;
    enterRegion();
}

static VOID NTAPI leaveRegion(VOID)
{
    CHECK(apcDepth == 1 && gate->Header.SignalState == 1);
    --apcDepth;
    ++leaves;
}

PVOID WhSystemRoutine(const char *name)
{
    if (!strcmp(name, "KeEnterCriticalRegion")) return haveEnter ? (PVOID)enterRegion : NULL;
    CHECK(!strcmp(name, "KeLeaveCriticalRegion"));
    return haveLeave ? (PVOID)leaveRegion : NULL;
}

BOOLEAN WhNt3RegionIsApproximate(void) { return !identified; }

PVOID WhNt3RegionOverride(BOOLEAN enter)
{
    CHECK(enter && identified && WhNtVersion == 0x0310);
    return (PVOID)enterNt31Region;
}

static KIRQL KeGetCurrentIrql(VOID) { return irql; }

static VOID KeInitializeEvent(PKEVENT event, EVENT_TYPE type, BOOLEAN signalled)
{
    CHECK(type == SynchronizationEvent && signalled);
    event->Header.SignalState = signalled;
    gate = event;
}

static NTSTATUS KeWaitForSingleObject(PVOID object, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER timeout)
{
    CHECK(gate && object == gate && reason == Executive && mode == KernelMode);
    CHECK(!alertable && !timeout && gate->Header.SignalState == 1);
    CHECK(apcDepth == expectedDepth);
    ++waits;
    if (waitStatus == STATUS_SUCCESS) gate->Header.SignalState = 0;
    return waitStatus;
}

static LONG KeSetEvent(PKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    CHECK(event == gate && !increment && !wait && event->Header.SignalState == 0);
    CHECK(apcDepth == expectedDepth);
    ++releases;
    event->Header.SignalState = 1;
    return 0;
}

static void uuidClock(unsigned long *low, unsigned long *high) { (void)low; (void)high; }
static int uuidRead(unsigned long *sequence) { (void)sequence; return 0; }
static int uuidWrite(unsigned long sequence) { (void)sequence; return 0; }
static void uuidSample(WK_UUID_ENTROPY *entropy) { (void)entropy; }

long WkUuidCreate(WK_UUID_STATE *state, void *output, WK_UUID_CLOCK clock,
                  WK_UUID_READ read, WK_UUID_WRITE write, WK_UUID_SAMPLE sample)
{
    static WK_UUID_STATE *previous;
    CHECK(gate && gate->Header.SignalState == 0 && output);
    CHECK(apcDepth == expectedDepth);
    CHECK(!previous || previous == state);
    CHECK(clock == uuidClock && read == uuidRead && write == uuidWrite && sample == uuidSample);
    previous = state;
    ++calls;
    return coreStatus;
}

#include "../host/huuid.h"

int main(void)
{
    const NTSTATUS retry = (NTSTATUS)0xc000022dL;
    GUID uuid;

    expectedDepth = 1;
    WhUuidInitialize();
    irql = APC_LEVEL;
    CHECK(exUuidCreate(&uuid) == retry);
    CHECK(!waits && !calls && !releases && !enters && !leaves && !apcDepth);
    irql = PASSIVE_LEVEL;

    waitStatus = STATUS_UNSUCCESSFUL;
    CHECK(exUuidCreate(&uuid) == waitStatus);
    CHECK(waits == 1 && !calls && !releases && enters == 1 && leaves == 1 && !apcDepth);
    waitStatus = STATUS_SUCCESS;

    coreStatus = retry; /* Retry from the UUID core must release the gate. */
    CHECK(exUuidCreate(&uuid) == coreStatus);
    CHECK(waits == 2 && calls == 1 && releases == 1 && enters == 2 && leaves == 2 && !apcDepth);
    coreStatus = 0x40020056L;
    CHECK(exUuidCreate(&uuid) == coreStatus);
    CHECK(waits == 3 && calls == 2 && releases == 2 && enters == 3 && leaves == 3 && !apcDepth);

    WhNtVersion = 0x0310;
    haveEnter = FALSE;
    identified = TRUE;
    WhUuidInitialize();
    CHECK(exUuidCreate(&uuid) == coreStatus);
    CHECK(nt31Enters == 1 && enters == 4 && leaves == 4 && !apcDepth);

    expectedDepth = 0;
    identified = FALSE;
    WhUuidInitialize();
    CHECK(exUuidCreate(&uuid) == coreStatus);
    CHECK(nt31Enters == 1 && enters == 4 && leaves == 4 && !apcDepth);

    WhNtVersion = 0x0400;
    haveEnter = TRUE;
    haveLeave = FALSE;
    WhUuidInitialize();
    CHECK(exUuidCreate(&uuid) == coreStatus);
    CHECK(enters == 4 && leaves == 4 && !apcDepth);
    puts("PASS: NT UUID gate and APC balance on wait failure, retry and success");
    return 0;
}
