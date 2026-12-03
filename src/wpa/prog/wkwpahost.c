/* wkwpahost.c - the shared program-side supplicant host (record 0036):
 * the ring of events, the commands the pipe and the Windows 9x window bring,
 * and the renewal of addresses after a join.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkrt.h"
#include "wkwpahost.h"

static CRITICAL_SECTION ringLock;
static WkUiRing ring;
static HANDLE renewEvent, stopEvent, renewThread;
static volatile int initialized;
static int attempted;

static void push(const char *text)
{
    EnterCriticalSection(&ringLock);
    WkUiRingPush(&ring, text);
    LeaveCriticalSection(&ringLock);
}

static void WKWPA_CALL monitor(void *context, const char *ifname, int level, const char *text)
{
    (void)context;
    (void)ifname;
    (void)level;
    if (!text) return;
    push(text);
    if (!strncmp(text, "CTRL-EVENT-CONNECTED", 20) && (!text[20] || text[20] == ' ')) {
        BOOL ok = SetEvent(renewEvent);
        WkWpaTrace("host SetEvent renew", "ok Win32", ok, ok ? 0 : GetLastError(), 0);
    }
}

static DWORD WINAPI renewal(void *context)
{
    HANDLE events[2];
    (void)context;
    WkWpaTrace("renewal thread entry", "", GetCurrentThreadId(), 0, 0);
    events[0] = stopEvent;
    events[1] = renewEvent;
    while (WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
        WkHostRenew();
        /* Coalesce joins while allowing stop to interrupt the cooldown. */
        if (WaitForSingleObject(stopEvent, 3000) != WAIT_TIMEOUT) break;
    }
    return 0;
}

int WkHostStart(void)
{
    DWORD id;
    int result;
    if (attempted) return WKWPA_ERR_STATE;
    attempted = 1;
    InitializeCriticalSection(&ringLock);
    initialized = 1;
    WkUiRingInit(&ring);
    stopEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    WkWpaTrace("host CreateEventA", "stop Win32", stopEvent ? 0 : GetLastError(), 0, 0);
    renewEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    WkWpaTrace("host CreateEventA", "renew Win32", renewEvent ? 0 : GetLastError(), 0, 0);
    if (!stopEvent || !renewEvent) {
        WkHostStop();
        return WKWPA_ERR_RESOURCES;
    }
    renewThread = CreateThread(NULL, 0, renewal, NULL, 0, &id);
    WkWpaTrace("host CreateThread", "renew Win32", renewThread ? 0 : GetLastError(), 0, 0);
    if (!renewThread) {
        WkHostStop();
        return WKWPA_ERR_RESOURCES;
    }
    WkWpaSetMonitor(monitor, NULL);
    result = WkWpaStart(WKWPA_CONFIG, NULL);
    if (result != WKWPA_OK) WkHostStop();
    return result;
}

void WkHostStop(void)
{
    int abandoned = 0;
    if (!initialized) return;
    WkWpaSetMonitor(NULL, NULL);
    if (stopEvent) {
        BOOL ok = SetEvent(stopEvent);
        WkWpaTrace("host SetEvent stop", "ok Win32", ok, ok ? 0 : GetLastError(), 0);
    }
    if (renewThread) {
        /* IpRenewAddress waits for a whole DHCP exchange, longer than a
         * service may take to stop: past the limit the thread is left to end
         * with the process and the objects it still uses are kept. */
        if (WaitForSingleObject(renewThread, 5000) == WAIT_TIMEOUT) abandoned = 1;
        else {
            CloseHandle(renewThread);
            renewThread = NULL;
        }
    }
    WkWpaStop();
    if (abandoned) return;
    if (renewEvent) CloseHandle(renewEvent);
    if (stopEvent) CloseHandle(stopEvent);
    renewEvent = stopEvent = NULL;
    DeleteCriticalSection(&ringLock);
    initialized = 0;
}

static void replyText(const char *text, char *reply, unsigned long capacity,
                      unsigned long *length)
{
    unsigned long n = (unsigned long)strlen(text), copy;
    if (length) *length = n;
    if (!capacity) return;
    copy = n < capacity ? n : capacity - 1;
    memcpy(reply, text, copy);
    reply[copy] = 0;
}

int WkHostCommand(const char *command, char *reply, unsigned long capacity,
                  unsigned long *length)
{
    unsigned long after;
    int isEvents, result;
    char events[WKUI_RING_COUNT * (WKUI_RING_LINE + 16) + 32];
    char empty;
    if (capacity) reply[0] = 0;
    if (length) *length = 0;
    if (!WkUiCommandAllowed(command)) {
        replyText("FAIL", reply, capacity, length);
        return WKWPA_OK;
    }
    after = WkUiEventsArg(command, &isEvents);
    if (isEvents) {
        if (!initialized) {
            replyText("SEQ 0\n", reply, capacity, length);
        } else {
            EnterCriticalSection(&ringLock);
            WkUiRingReply(&ring, after, events,
                          capacity && capacity < sizeof(events) ? capacity : sizeof(events));
            LeaveCriticalSection(&ringLock);
            replyText(events, reply, capacity, length);
        }
        return WKWPA_OK;
    }
    if (!strcmp(command, "WKWPA_INFO")) {
        char text[16];
        sprintf(text, "%lu", WkWpaInfo());
        replyText(text, reply, capacity, length);
        return WKWPA_OK;
    }
    /* The library requires at least one byte, even for a caller with none. */
    result = WkWpaCommand(command, capacity ? reply : &empty,
                         capacity ? capacity : 1, length);
    if (capacity) reply[capacity - 1] = 0;
    return result;
}

/* IPHLPAPI's interface layout, also on kits without iphlpapi.h. */
typedef struct WkIpAdapterIndexMap {
    ULONG Index;
    WCHAR Name[128];
} WkIpAdapterIndexMap;
typedef struct WkIpInterfaceInfo {
    LONG NumAdapters;
    WkIpAdapterIndexMap Adapter[1];
} WkIpInterfaceInfo;
typedef DWORD (WINAPI *WkGetInterfaceInfo)(WkIpInterfaceInfo *, PULONG);
typedef DWORD (WINAPI *WkIpRenewAddress)(WkIpAdapterIndexMap *);

int WkHostRenew(void)
{
    HMODULE dll;
    WkGetInterfaceInfo info;
    WkIpRenewAddress renew;
    WkIpInterfaceInfo *interfaces;
    ULONG size = 0, allocated;
    LONG i;
    int asked = 0;
    dll = LoadLibraryA("iphlpapi.dll");
    info = dll ? (WkGetInterfaceInfo)GetProcAddress(dll, "GetInterfaceInfo") : NULL;
    renew = dll ? (WkIpRenewAddress)GetProcAddress(dll, "IpRenewAddress") : NULL;
    if (!info || !renew) {
        if (initialized) push("WKWPA-RENEW-ADVISE");
        if (dll) FreeLibrary(dll);
        return 0;
    }
    /* Renewal after a join is not yet read on a guest (record 0036, R5). */
    if (info(NULL, &size) == ERROR_INSUFFICIENT_BUFFER &&
        size >= sizeof(WkIpInterfaceInfo)) {
        allocated = size;
        interfaces = HeapAlloc(GetProcessHeap(), 0, size);
        if (interfaces) {
            if (info(interfaces, &size) == NO_ERROR && size <= allocated &&
                size >= offsetof(WkIpInterfaceInfo, Adapter) &&
                interfaces->NumAdapters >= 0 &&
                (ULONG)interfaces->NumAdapters <=
                (size - offsetof(WkIpInterfaceInfo, Adapter)) / sizeof(WkIpAdapterIndexMap)) {
                for (i = 0; i < interfaces->NumAdapters; ++i)
                    renew(&interfaces->Adapter[i]);
                asked = 1;
            }
            HeapFree(GetProcessHeap(), 0, interfaces);
        }
    }
    FreeLibrary(dll);
    return asked;
}
