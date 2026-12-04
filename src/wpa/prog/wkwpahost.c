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
    DWORD wait;
    (void)context;
    WkWpaTrace("renewal thread entry", "", GetCurrentThreadId(), 0, 0);
    events[0] = stopEvent;
    events[1] = renewEvent;
    for (;;) {
        WkWpaTrace("wait renewal events begin", "", 0, 0, 0);
        wait = WaitForMultipleObjects(2, events, FALSE, INFINITE);
        WkWpaTrace("wait renewal events end", "wait", wait, 0, 0);
        if (wait != WAIT_OBJECT_0 + 1) break;
        WkWpaTrace("WkHostRenew begin", "", 0, 0, 0);
        WkWpaTrace("WkHostRenew end", "asked", WkHostRenew(), 0, 0);
        /* Coalesce joins while allowing stop to interrupt the cooldown. */
        WkWpaTrace("wait renewal cooldown begin", "", 0, 0, 0);
        wait = WaitForSingleObject(stopEvent, 3000);
        WkWpaTrace("wait renewal cooldown end", "wait", wait, 0, 0);
        if (wait != WAIT_TIMEOUT) break;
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
    WkWpaTrace("host CreateThread begin", "renew", 0, 0, 0);
    renewThread = CreateThread(NULL, 0, renewal, NULL, 0, &id);
    WkWpaTrace("host CreateThread", "renew Win32", renewThread ? 0 : GetLastError(), 0, 0);
    if (!renewThread) {
        WkHostStop();
        return WKWPA_ERR_RESOURCES;
    }
    WkWpaTrace("WkWpaSetMonitor begin", "install", 0, 0, 0);
    WkWpaSetMonitor(monitor, NULL);
    WkWpaTrace("WkWpaSetMonitor end", "install", 0, 0, 0);
    WkWpaTrace("WkWpaStart begin", "", 0, 0, 0);
    result = WkWpaStart(WKWPA_CONFIG, NULL);
    WkWpaTrace("WkWpaStart end", "result", result, 0, 0);
    if (result != WKWPA_OK) WkHostStop();
    return result;
}

int WkHostStop(void)
{
    DWORD wait;
    int abandoned = 0;
    if (!initialized) return 1;
    WkWpaTrace("WkWpaSetMonitor begin", "remove", 0, 0, 0);
    WkWpaSetMonitor(NULL, NULL);
    WkWpaTrace("WkWpaSetMonitor end", "remove", 0, 0, 0);
    if (stopEvent) {
        BOOL ok = SetEvent(stopEvent);
        WkWpaTrace("host SetEvent stop", "ok Win32", ok, ok ? 0 : GetLastError(), 0);
    }
    if (renewThread) {
        /* IpRenewAddress waits for a whole DHCP exchange, longer than a
         * service may take to stop: past the limit the thread is left to end
         * with the process and the objects it still uses are kept. */
        WkWpaTrace("wait renewal thread begin", "", 0, 0, 0);
        wait = WaitForSingleObject(renewThread, 5000);
        WkWpaTrace("wait renewal thread end", "wait", wait, 0, 0);
        if (wait != WAIT_OBJECT_0) abandoned = 1;
        else {
            CloseHandle(renewThread);
            renewThread = NULL;
        }
    }
    WkWpaTrace("WkWpaStop begin", "", 0, 0, 0);
    WkWpaStop();
    WkWpaTrace("WkWpaStop end", "", 0, 0, 0);
    if (abandoned) return 0;
    if (renewEvent) CloseHandle(renewEvent);
    if (stopEvent) CloseHandle(stopEvent);
    renewEvent = stopEvent = NULL;
    DeleteCriticalSection(&ringLock);
    initialized = 0;
    return 1;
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
            unsigned long size = WKUI_RING_COUNT * (WKUI_RING_LINE + 16) + 32;
            char *events;
            if (capacity && capacity < size) size = capacity;
            /* A full ring exceeds a stack page, and service calls can overlap. */
            events = HeapAlloc(GetProcessHeap(), 0, size);
            if (!events) return WKWPA_ERR_RESOURCES;
            EnterCriticalSection(&ringLock);
            WkUiRingReply(&ring, after, events, size);
            LeaveCriticalSection(&ringLock);
            replyText(events, reply, capacity, length);
            HeapFree(GetProcessHeap(), 0, events);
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
    DWORD result;
    LONG i;
    int asked = 0;
    WkWpaTrace("LoadLibraryA begin", "iphlpapi", 0, 0, 0);
    dll = LoadLibraryA("iphlpapi.dll");
    WkWpaTrace("LoadLibraryA end", "iphlpapi Win32", dll ? 0 : GetLastError(), 0, 0);
    info = dll ? (WkGetInterfaceInfo)GetProcAddress(dll, "GetInterfaceInfo") : NULL;
    renew = dll ? (WkIpRenewAddress)GetProcAddress(dll, "IpRenewAddress") : NULL;
    if (!info || !renew) {
        if (initialized) push("WKWPA-RENEW-ADVISE");
        if (dll) FreeLibrary(dll);
        return 0;
    }
    /* Renewal after a join is not yet read on a guest (record 0036, R5). */
    WkWpaTrace("GetInterfaceInfo begin", "size", 0, 0, 0);
    result = info(NULL, &size);
    WkWpaTrace("GetInterfaceInfo end", "size Win32", size, result, 0);
    if (result == ERROR_INSUFFICIENT_BUFFER && size >= sizeof(WkIpInterfaceInfo)) {
        allocated = size;
        interfaces = HeapAlloc(GetProcessHeap(), 0, size);
        if (interfaces) {
            WkWpaTrace("GetInterfaceInfo begin", "list", 0, 0, 0);
            result = info(interfaces, &size);
            WkWpaTrace("GetInterfaceInfo end", "list Win32", result, 0, 0);
            if (result == NO_ERROR && size <= allocated &&
                size >= offsetof(WkIpInterfaceInfo, Adapter) &&
                interfaces->NumAdapters >= 0 &&
                (ULONG)interfaces->NumAdapters <=
                (size - offsetof(WkIpInterfaceInfo, Adapter)) / sizeof(WkIpAdapterIndexMap)) {
                for (i = 0; i < interfaces->NumAdapters; ++i) {
                    WkWpaTrace("IpRenewAddress begin", "index", interfaces->Adapter[i].Index, 0, 0);
                    result = renew(&interfaces->Adapter[i]);
                    WkWpaTrace("IpRenewAddress end", "index Win32", interfaces->Adapter[i].Index, result, 0);
                }
                asked = 1;
            }
            HeapFree(GetProcessHeap(), 0, interfaces);
        }
    }
    FreeLibrary(dll);
    return asked;
}
