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
static void say(const char *what, ULONG value);
#include "wkwlreg51.h"

static NDIS_STATUS firstStatus, secondStatus;
static unsigned calls, logs;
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

static void say(const char *what, ULONG value)
{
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
    calls = logs = 0;
    firstStatus = first;
    secondStatus = second;
    fixture.V50.MajorNdisVersion = 5;
    assert(registerMiniport51(&fixture, &fixture, version) == expected);
    assert(calls == attempts && logs == attempts);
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
