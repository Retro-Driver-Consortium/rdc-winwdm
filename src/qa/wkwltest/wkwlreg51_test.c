/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef unsigned int UINT;
typedef unsigned long ULONG;
typedef int NDIS_STATUS;
typedef void *NDIS_HANDLE;
typedef void (*ADAPTER_SHUTDOWN_HANDLER)(NDIS_HANDLE);
#define NDIS_STATUS_SUCCESS 0

typedef struct {
    unsigned char MajorNdisVersion, MinorNdisVersion;
    unsigned char handlers[0x60 - 2];
} CHARS50;

typedef struct {
    CHARS50 V50;
    unsigned char handlers51[0x7c - 0x60];
} WKWL_CHARS51;

static NDIS_STATUS NdisMRegisterMiniport(NDIS_HANDLE wrapper, CHARS50 *chars, UINT length);
static void NdisMRegisterAdapterShutdownHandler(NDIS_HANDLE handle, NDIS_HANDLE context,
                                                ADAPTER_SHUTDOWN_HANDLER handler);
static void NdisMDeregisterAdapterShutdownHandler(NDIS_HANDLE handle);
static void say(const char *what, ULONG value);
#include "wkwlreg51.h"

static NDIS_STATUS firstStatus, secondStatus;
static unsigned calls, logs, shutdownRegistrations, shutdownLogs, shutdownDeregistrations;
static WKWL_CHARS51 fixture;

static NDIS_STATUS NdisMRegisterMiniport(NDIS_HANDLE wrapper, CHARS50 *chars, UINT length)
{
    assert(wrapper == &fixture && chars == &fixture.V50);
    assert(chars->MajorNdisVersion == 5);
    assert(calls == logs);
    if (calls++ == 0) {
        assert(chars->MinorNdisVersion == 1 && length == 0x7c);
        assert(registrationAttributes == WKWL_SURPRISE_REMOVE_OK);
        return firstStatus;
    }
    assert(calls == 2);
    assert(chars->MinorNdisVersion == 0 && length == 0x60);
    assert(registrationAttributes == 0);
    return secondStatus;
}

static void shutdownHandler(NDIS_HANDLE context)
{
    assert(context == &fixture);
}

static void NdisMRegisterAdapterShutdownHandler(NDIS_HANDLE handle, NDIS_HANDLE context,
                                                ADAPTER_SHUTDOWN_HANDLER handler)
{
    assert(handle == &fixture.V50 && context == &fixture && handler == shutdownHandler);
    assert(shutdownRegistrations == 0);
    ++shutdownRegistrations;
}

static void NdisMDeregisterAdapterShutdownHandler(NDIS_HANDLE handle)
{
    assert(handle == &fixture.V50);
    assert(shutdownRegistrations == 1 && shutdownLogs == 1 && shutdownDeregistrations == 0);
    ++shutdownDeregistrations;
}

static void say(const char *what, ULONG value)
{
    if (strcmp(what, "shutdown handler registered") == 0) {
        assert(value == 0 && shutdownRegistrations == 1 && shutdownLogs == 0);
        ++shutdownLogs;
        return;
    }
    assert(calls == logs + 1);
    if (logs++ == 0) {
        assert(strcmp(what, "register 5.1") == 0 && value == (ULONG)firstStatus);
    } else {
        assert(strcmp(what, "register 5.0") == 0 && value == (ULONG)secondStatus);
    }
}

static void scenario(UINT version, NDIS_STATUS first, NDIS_STATUS second,
                     unsigned attempts, NDIS_STATUS expected)
{
    unsigned fallback = attempts == 2 && expected == NDIS_STATUS_SUCCESS;

    calls = logs = 0;
    shutdownRegistrations = shutdownLogs = shutdownDeregistrations = 0;
    firstStatus = first;
    secondStatus = second;
    fixture.V50.MajorNdisVersion = 5;
    assert(registerMiniport51(&fixture, &fixture, version) == expected);
    assert(calls == attempts && logs == attempts);
    if (expected == NDIS_STATUS_SUCCESS) {
        registerFallbackShutdown(&fixture.V50, &fixture, shutdownHandler);
        deregisterFallbackShutdown(&fixture.V50);
    }
    assert(shutdownRegistrations == fallback && shutdownLogs == fallback);
    assert(shutdownDeregistrations == fallback);
}

int main(void)
{
    scenario(0x00050001U, 0, 0, 1, 0);
    scenario(0x00050000U, 0, 0, 1, 0);
    scenario(0x00050000U, 1, 0, 2, 0);
    scenario(0x00050000U, 1, 2, 2, 2);
    scenario(0x00050001U, 1, 0, 1, 1);
    puts("wkwlreg51_test: 5 scenarios passed");
    return 0;
}
