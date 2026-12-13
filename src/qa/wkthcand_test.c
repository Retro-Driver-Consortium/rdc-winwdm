/* Host checks for the private system-thread fixture (record 0137).
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "wkcc.h"

static void captureByte(unsigned short port, unsigned char byte);
#define WkCcOutByte captureByte
#include "wkthcand.c"
#undef WkCcOutByte

static char output[4096];
static unsigned length, created, closed;
static unsigned maskProbes, nativeReleases;
static unsigned providerReady;
static ULONGLONG clockTicks;
static int foreign;

static void captureByte(unsigned short port, unsigned char byte)
{
    assert(port == 0xe9 && length + 1 < sizeof(output));
    output[length++] = byte;
    output[length] = 0;
}

static unsigned NTAPI ready(VOID) { return providerReady; }
static PVOID NTAPI current(VOID) { return &foreign; }
static ULONGLONG NTAPI interruptTime(VOID) { return clockTicks; }

static VOID NTAPI init(PKEVENT event, EVENT_TYPE type, BOOLEAN state)
{
    assert(type == NotificationEvent);
    event->Header.SignalState = state;
}

static LONG NTAPI set(PKEVENT event, KPRIORITY increment, BOOLEAN wait)
{
    assert(increment == IO_NO_INCREMENT && !wait);
    event->Header.SignalState = 1;
    return 0;
}

static NTSTATUS NTAPI create(PHANDLE handle, ULONG access, POBJECT_ATTRIBUTES attributes,
    HANDLE process, PCLIENT_ID client, PKSTART_ROUTINE start, PVOID context)
{
    WORKER *worker = context;

    assert(created < 2 && worker == &workers[created]);
    assert(access && !attributes && !process && !client && start == runWorker);
    ++created;
    *handle = worker;
    /* Model a worker past Ready that has not left the fixture's code. */
    worker->Self = worker;
    set(&worker->Ready, IO_NO_INCREMENT, FALSE);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI reference(HANDLE handle, ACCESS_MASK access, POBJECT_TYPE type,
    KPROCESSOR_MODE mode, PVOID *body, POBJECT_HANDLE_INFORMATION info)
{
    assert(access && !type && mode == KernelMode && !info);
    *body = handle;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI nativeReference(HANDLE handle, ACCESS_MASK access, POBJECT_TYPE type,
    KPROCESSOR_MODE mode, PVOID *body, POBJECT_HANDLE_INFORMATION info)
{
    assert(handle == &workers[0] && !workers[0].Stop.Header.SignalState);
    assert(!type && mode == KernelMode && !info && maskProbes < 2);
    if (maskProbes++ == 0) {
        assert(access == 0x001fffffUL);
        return STATUS_ACCESS_DENIED;
    }
    assert(access == 0x001f03ffUL);
    *body = handle;
    return STATUS_SUCCESS;
}

static VOID FASTCALL nativeDereference(PVOID body)
{
    assert(body == &workers[0] && maskProbes == 2 && !nativeReleases);
    ++nativeReleases;
}

static VOID FASTCALL dereference(PVOID body)
{
    assert(body == &workers[0] || body == &workers[1]);
}

static NTSTATUS NTAPI closeHandle(HANDLE handle)
{
    assert(handle == &workers[closed]);
    ++closed;
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI nativeWait(PVOID body, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER time)
{
    assert(reason == Executive && mode == KernelMode && !alertable && time);
    assert(body == &workers[0].Ready || body == &workers[1].Ready);
    return ((PKEVENT)body)->Header.SignalState ? STATUS_SUCCESS : STATUS_TIMEOUT;
}

static NTSTATUS NTAPI waitOne(PVOID body, KWAIT_REASON reason, KPROCESSOR_MODE mode,
    BOOLEAN alertable, PLARGE_INTEGER time)
{
    assert(reason == Executive && mode == KernelMode && !alertable && time);
    if (body == &foreign)
        return STATUS_NOT_SUPPORTED;
    assert(body == &workers[0]);
    /* Report success after Stop without establishing that a worker exited. */
    return workers[0].Stop.Header.SignalState ? STATUS_SUCCESS : STATUS_TIMEOUT;
}

static NTSTATUS NTAPI waitHandleMock(HANDLE handle, BOOLEAN alertable, PLARGE_INTEGER time)
{
    return waitOne(handle, Executive, KernelMode, alertable, time);
}

static NTSTATUS NTAPI waitMany(ULONG count, PVOID *objects, WAIT_TYPE type, KWAIT_REASON reason,
    KPROCESSOR_MODE mode, BOOLEAN alertable, PLARGE_INTEGER time, PKWAIT_BLOCK blocks)
{
    assert(count == 2 && objects[0] == &workers[1] && blocks);
    assert(reason == Executive && mode == KernelMode && !alertable && time);
    if (objects[1] == &workers[0].Ready)
        return STATUS_NOT_SUPPORTED;
    assert(objects[1] == &workers[0]);
    if (type == WaitAny)
        return STATUS_WAIT_0 + 1;
    return workers[1].Stop.Header.SignalState ? STATUS_SUCCESS : STATUS_TIMEOUT;
}

PVOID _imp__KeGetCurrentThread = (PVOID)current;
PVOID _imp__KeInitializeEvent = (PVOID)init;
PVOID _imp__KeQueryInterruptTime = (PVOID)interruptTime;
PVOID _imp__KeSetEvent = (PVOID)set;
PVOID _imp__KeWaitForSingleObject = (PVOID)nativeWait;
PVOID _imp__ObReferenceObjectByHandle = (PVOID)nativeReference;
PVOID _imp__ObfDereferenceObject = (PVOID)nativeDereference;
PVOID _imp__WkW120ThreadReady = (PVOID)ready;
PVOID _imp__WkW120Thread_PsCreateSystemThread = (PVOID)create;
PVOID _imp__WkW120Thread_PsTerminateSystemThread;
PVOID _imp__WkW120Thread_ObReferenceObjectByHandle = (PVOID)reference;
PVOID _imp__WkW120Thread_ObfDereferenceObject = (PVOID)dereference;
PVOID _imp__WkW120Thread_ZwClose = (PVOID)closeHandle;
PVOID _imp__WkW120Thread_KeWaitForSingleObject = (PVOID)waitOne;
PVOID _imp__WkW120Thread_KeWaitForMultipleObjects = (PVOID)waitMany;
PVOID _imp__WkW120Thread_ZwWaitForSingleObject = (PVOID)waitHandleMock;

int main(void)
{
    assert(DriverEntry(NULL, NULL) == STATUS_UNSUCCESSFUL);
    assert(!created && failures == 1);
    assert(strstr(output, "WKTHCAND DONE failures 00000001\n"));

    failures = 0;
    length = 0;
    providerReady = 1;
    assert(DriverEntry(NULL, NULL) == STATUS_SUCCESS);
    assert(!failures && created == 2 && closed == 2);
    assert(strstr(output, "WKTHCAND DONE failures 00000000\n"));
    assert(maskProbes == 2 && nativeReleases == 1);
    assert(strstr(output, "candidate native reference 001fffff c0000022\n"
        "candidate native reference 001f03ff 00000000\n"));

    length = 0;
    clockTicks = 0x100000000ULL + 9000;
    elapsed("elapsed ms (hex)", 0x100000000ULL - 1000);
    elapsed("elapsed ms (hex)", 9000);
    elapsed("elapsed ms (hex)", clockTicks + 1);
    assert(!strcmp(output, "elapsed ms (hex) 00000001\n"
        "candidate invalid elapsed sample 00000001\n"
        "candidate invalid elapsed sample 00000001\n"));
    puts("wkthcand_test: both native reference masks, status output and release passed");
    return 0;
}
