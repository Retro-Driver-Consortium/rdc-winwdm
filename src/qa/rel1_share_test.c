/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <ntddk.h>

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING path);

const KUSER_SHARED_DATA *SharedUserData;
static ULONG ntMajor, ntMinor;
static ULONG reported[4];
static unsigned messages;

BOOLEAN PsGetVersion(PULONG major, PULONG minor, PULONG build, PUNICODE_STRING csd)
{
    assert(!build && !csd);
    *major = ntMajor;
    *minor = ntMinor;
    return FALSE;
}

void DbgPrint(const char *format, ...)
{
    va_list args;
    unsigned i;

    assert(strcmp(format, "WKSHARE: shared %lu.%lu, PsGetVersion %lu.%lu\n") == 0);
    va_start(args, format);
    for (i = 0; i < sizeof(reported) / sizeof(reported[0]); ++i)
        reported[i] = va_arg(args, ULONG);
    va_end(args);
    ++messages;
}

static void checkVersion(ULONG major, ULONG minor, ULONG sharedMajor, ULONG sharedMinor)
{
    const KUSER_SHARED_DATA shared = { sharedMajor, sharedMinor };

    SharedUserData = &shared;
    ntMajor = major;
    ntMinor = minor;
    messages = 0;
    assert(DriverEntry(NULL, NULL) == STATUS_SUCCESS);
    assert(messages == 1);
    assert(reported[0] == sharedMajor && reported[1] == sharedMinor);
    assert(reported[2] == major && reported[3] == minor);
    SharedUserData = NULL;
}

int main(void)
{
    checkVersion(3, 10, 0, 0);
    checkVersion(3, 50, 0, 0);
    checkVersion(3, 51, 0, 0);
    checkVersion(4, 0, 4, 0);
    checkVersion(4, 0, 9, 1);
    puts("rel1_share_test: raw shared-page values and reported NT versions passed");
    return 0;
}
