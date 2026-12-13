/* wkwpawzc32.c - the system's side of wkwpawzc.c (design record 0036,
 * section 3.11): the service control manager, the door's BINDING control
 * and the Native Wifi API, every name found at run time by GetProcAddress so
 * that the programs' import lists gain nothing and the same build loads on
 * every system, the API missing (Server 2003, XP SP2 without the Wireless
 * LAN API update) then answered as a failure, which the decision counts as
 * managed. Windows 95, 98 and ME are never asked: they have no Wireless Zero
 * Configuration (WkWpaWzcOps is NULL there).
 *
 * The layouts are the 32-bit ones of the Windows SDK's wlanapi.h
 * (WLAN_INTERFACE_INFO_LIST, WLAN_INTERFACE_INFO), as Microsoft Learn's
 * pages for WlanOpenHandle, WlanEnumInterfaces and WlanQueryInterface give
 * them; the library is built for i386 alone.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "wkwpaint.h"
#include "wkwpawzc.h"

typedef char WkWzcThirtyTwoBit[sizeof(void *) == 4 ? 1 : -1];

/* A name of dll found at run time, copied into the function pointer dst as
 * wkwpaos.c does, so that no cast between function types is made. */
#define BIND(dst, dll, name) do { FARPROC proc_ = GetProcAddress((dll), (name)); \
    os_memcpy(&(dst), &proc_, sizeof(dst)); } while (0)

/* ---- the service control manager (advapi32.dll) ---- */

typedef void *(WINAPI *OpenManagerFn)(const char *, const char *, unsigned long);
typedef void *(WINAPI *OpenServiceFn)(void *, const char *, unsigned long);
typedef BOOL (WINAPI *QueryFn)(void *, SERVICE_STATUS *);
typedef BOOL (WINAPI *CloseFn)(void *);

typedef struct ScmCalls {
    OpenManagerFn openManager;
    OpenServiceFn openService;
    QueryFn query;
    CloseFn close;
} ScmCalls;

static void *scmOpenManager(void *ctx)
{
    return ((ScmCalls *)ctx)->openManager(NULL, NULL, SC_MANAGER_CONNECT);
}
static void *scmOpenService(void *ctx, void *manager, const char *name, unsigned long *error)
{
    void *service = ((ScmCalls *)ctx)->openService(manager, name, SERVICE_QUERY_STATUS);
    if (!service)
        *error = GetLastError();
    return service;
}
static int scmQuery(void *ctx, void *service, unsigned long *state)
{
    SERVICE_STATUS status;
    if (!((ScmCalls *)ctx)->query(service, &status))
        return 0;
    *state = status.dwCurrentState;
    return 1;
}
static void scmClose(void *ctx, void *handle)
{
    ((ScmCalls *)ctx)->close(handle);
}
static const WKWZC_SCM scmTable = { scmOpenManager, scmOpenService, scmQuery, scmClose };

static int service(void *ctx)
{
    HMODULE dll;
    ScmCalls calls;
    int state = WKWZC_SVC_UNKNOWN;
    (void)ctx;
    dll = LoadLibraryA("advapi32.dll");
    if (!dll)
        return WKWZC_SVC_UNKNOWN;
    BIND(calls.openManager, dll, "OpenSCManagerA");
    BIND(calls.openService, dll, "OpenServiceA");
    BIND(calls.query, dll, "QueryServiceStatus");
    BIND(calls.close, dll, "CloseServiceHandle");
    if (calls.openManager && calls.openService && calls.query && calls.close)
        state = WkWzcServiceState(&scmTable, &calls);
    FreeLibrary(dll);
    WkWpaTrace("WZC service state", WKWZC_SERVICE_NAME, (unsigned long)state, 0, 0);
    return state;
}

/* ---- the interface GUID of the door's binding ---- */

/* Asked of the door itself (BINDING): the GUID the system bound the door's
 * protocol with for this adapter, so that no address is matched and no other
 * interface can answer for it. A door without the control, or a binding not
 * named by a GUID, gives none, and the adapter is refused. */
static int name(void *ctx, const WKN_WPA_ADAPTER *a, char text[WKWZC_GUID_TEXT])
{
    char got[WKN_WPA_NAME];
    unsigned long result;
    (void)ctx;
    result = WkWpaLinkBinding(&WkWpaWin32Ops, NULL, a->Number, got);
    WkWpaTrace("WZC binding", got, a->Number, result, 0);
    if (result != WKN_WPA_OK || os_strlen(got) != WKWZC_GUID_TEXT - 1)
        return 0;
    os_memcpy(text, got, WKWZC_GUID_TEXT);
    return 1;
}

/* ---- the setting of an interface (wlanapi.dll) ---- */

typedef struct WkWlanInterfaceInfo {
    BYTE Guid[16];
    WCHAR Description[256];
    LONG State;
} WkWlanInterfaceInfo;
typedef struct WkWlanInterfaceList {
    DWORD Count;
    DWORD Index;
    WkWlanInterfaceInfo Item[1];
} WkWlanInterfaceList;
typedef DWORD (WINAPI *WlanOpenFn)(DWORD, void *, DWORD *, HANDLE *);
typedef DWORD (WINAPI *WlanCloseFn)(HANDLE, void *);
typedef DWORD (WINAPI *WlanEnumFn)(HANDLE, void *, WkWlanInterfaceList **);
typedef DWORD (WINAPI *WlanQueryFn)(HANDLE, const BYTE *, DWORD, void *, DWORD *, void **, DWORD *);
typedef void (WINAPI *WlanFreeFn)(void *);

/* WlanOpenHandle's client version of Windows XP SP2 and SP3, and the opcode
 * wlan_intf_opcode_autoconf_enabled (WLAN_INTF_OPCODE's second member). */
#define WK_WLAN_CLIENT_XP        1UL
#define WK_WLAN_AUTOCONF_ENABLED 1UL

typedef struct WlanCalls {
    WlanOpenFn open;
    WlanCloseFn close;
    WlanEnumFn enumerate;
    WlanQueryFn query;
    WlanFreeFn release;
    WKWZC_WLAN_IFACE ifaces[WKWZC_MAX_ITEMS];
} WlanCalls;

static void *wlanOpen(void *ctx)
{
    DWORD negotiated = 0;
    HANDLE handle = NULL;
    if (((WlanCalls *)ctx)->open(WK_WLAN_CLIENT_XP, NULL, &negotiated, &handle) != NO_ERROR)
        return NULL;
    return handle;
}
static int wlanEnum(void *ctx, void *handle, const WKWZC_WLAN_IFACE **list, unsigned long *count, void **memory)
{
    WlanCalls *calls = ctx;
    WkWlanInterfaceList *got = NULL;
    unsigned long i, n;
    if (calls->enumerate(handle, NULL, &got) != NO_ERROR)
        return 0;
    *memory = got;
    if (!got) {
        *list = NULL;
        *count = 0;
        return 1;
    }
    n = got->Count < WKWZC_MAX_ITEMS ? got->Count : WKWZC_MAX_ITEMS;
    for (i = 0; i < n; ++i)
        os_memcpy(calls->ifaces[i].Guid, got->Item[i].Guid, 16);
    *list = calls->ifaces;
    *count = n;
    return 1;
}
static int wlanQuery(void *ctx, void *handle, const unsigned char guid[16], int *enabled, void **memory)
{
    DWORD size = 0, type = 0;
    void *data = NULL;
    if (((WlanCalls *)ctx)->query(handle, guid, WK_WLAN_AUTOCONF_ENABLED, NULL, &size, &data, &type) != NO_ERROR)
        return 0;
    *memory = data;
    if (!data || size < sizeof(BOOL))
        return 0;
    *enabled = *(BOOL *)data != 0;
    return 1;
}
static void wlanFree(void *ctx, void *memory)
{
    ((WlanCalls *)ctx)->release(memory);
}
static void wlanClose(void *ctx, void *handle)
{
    ((WlanCalls *)ctx)->close(handle, NULL);
}
static const WKWZC_WLAN wlanTable = { wlanOpen, wlanEnum, wlanQuery, wlanFree, wlanClose };

static int autoconf(void *ctx, const char *text)
{
    HMODULE dll;
    WlanCalls *calls;
    int setting = WKWZC_CONF_FAILED;
    (void)ctx;
    dll = LoadLibraryA("wlanapi.dll");
    if (!dll) {
        WkWpaTrace("WZC no wlanapi.dll", "", 0, 0, 0);
        return WKWZC_CONF_FAILED;
    }
    calls = os_malloc(sizeof(*calls));
    if (calls) {
        BIND(calls->open, dll, "WlanOpenHandle");
        BIND(calls->close, dll, "WlanCloseHandle");
        BIND(calls->enumerate, dll, "WlanEnumInterfaces");
        BIND(calls->query, dll, "WlanQueryInterface");
        BIND(calls->release, dll, "WlanFreeMemory");
        if (calls->open && calls->close && calls->enumerate && calls->query && calls->release)
            setting = WkWzcAutoConf(&wlanTable, calls, text);
        os_free(calls);
    }
    FreeLibrary(dll);
    WkWpaTrace("WZC autoconf", text, (unsigned long)setting, 0, 0);
    return setting;
}

static const WKWZC_OPS win32Ops = { service, name, autoconf };

int WkWpaHolds(void)
{
    return WkWzcHolds(GetVersion());
}

const WKWZC_OPS *WkWpaWzcOps(void)
{
    /* Windows 95, 98 and ME have no services and no Wireless Zero
     * Configuration: no check there. */
    return (GetVersion() & 0x80000000UL) ? NULL : &win32Ops;
}
