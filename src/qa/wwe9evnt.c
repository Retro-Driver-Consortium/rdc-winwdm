/* Windows 98 family guest probe: IoCreateNotificationEvent and IoCreateSynchronizationEvent.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <ntddk.h>
#define PROBE "WWE9EVNT"
#include "wwxpe9.h"

typedef PKEVENT (NTAPI *CREATE_EVENT)(PUNICODE_STRING, PHANDLE);
extern CREATE_EVENT _imp__IoCreateNotificationEvent;
extern CREATE_EVENT _imp__IoCreateSynchronizationEvent;

static void Exercise(PWSTR path, PWSTR reopen, CREATE_EVENT create, BOOLEAN notification)
{
    UNICODE_STRING name;
    LARGE_INTEGER zero;
    HANDLE h1 = NULL, h2 = NULL;
    PKEVENT first, second;

    zero.QuadPart = 0;
    RtlInitUnicodeString(&name, path);
    first = create(&name, &h1);
    CHECK(first != NULL && h1 != NULL);
    if (!first)
        return;
    CHECK(KeWaitForSingleObject(first, Executive, KernelMode, FALSE, &zero) == STATUS_SUCCESS);
    CHECK(KeWaitForSingleObject(first, Executive, KernelMode, FALSE, &zero) ==
          (notification ? STATUS_SUCCESS : STATUS_TIMEOUT));
    KeClearEvent(first);
    CHECK(first->Header.SignalState == 0);
    RtlInitUnicodeString(&name, reopen);
    second = create(&name, &h2);
    CHECK(second == first && h2 != NULL);
    if (second == first) {
        CHECK(KeWaitForSingleObject(second, Executive, KernelMode, FALSE, &zero) == STATUS_TIMEOUT);
        KeSetEvent(second, 0, FALSE);
        CHECK(KeResetEvent(first) != 0);
        CHECK(KeWaitForSingleObject(second, Executive, KernelMode, FALSE, &zero) == STATUS_TIMEOUT);
    }
    if (h2)
        ZwClose(h2);
    if (h1)
        ZwClose(h1);
}

/* Names in or naming the Win32 namespace (on XP \BaseNamedObjects is a
 * directory, not an event) are refused: NULL, the handle left as passed. */
static void Refused(PWSTR path, CREATE_EVENT create)
{
    UNICODE_STRING name;
    HANDLE sentinel = (HANDLE)(ULONG_PTR)-1;
    HANDLE handle = sentinel;
    PKEVENT event;

    RtlInitUnicodeString(&name, path);
    event = create(&name, &handle);
    CHECK(event == NULL && handle == sentinel);
    /* A wrong answer may give a handle with or without the event. */
    if (handle && handle != sentinel)
        ZwClose(handle);
}

static void InspectGlobalNamespace(CREATE_EVENT create, PWSTR adjacent)
{
    UNICODE_STRING name;
    HANDLE handle = NULL;
    PKEVENT event;

    Refused(L"\\bAsEnAmEdObJeCtS\\Wwe9Event", create);
    Refused(L"\\BASENAMEDOBJECTS", create);
    Refused(L"\\basenamedobjects\\", create);
    /* An adjacent name in the root is an ordinary local event name. */
    RtlInitUnicodeString(&name, adjacent);
    event = create(&name, &handle);
    CHECK(event != NULL && handle != NULL);
    if (handle)
        ZwClose(handle);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    (void)driver;
    (void)registry;
    BEGIN();
    Exercise(L"\\Wwe9Notification", L"\\WWE9NOTIFICATION", _imp__IoCreateNotificationEvent, TRUE);
    Exercise(L"\\Wwe9Synchronization", L"\\WWE9SYNCHRONIZATION", _imp__IoCreateSynchronizationEvent, FALSE);
    InspectGlobalNamespace(_imp__IoCreateNotificationEvent, L"\\BaseNamedObjectsWwe9N");
    InspectGlobalNamespace(_imp__IoCreateSynchronizationEvent, L"\\BaseNamedObjectsWwe9S");
    FINISH();
}

