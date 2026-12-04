/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <string.h>
#include "wkwpadr.h"
#include "wkwpa.h"
void WkWpaPortInfo(unsigned long set, unsigned long clear);
#include "../../include/wk_gate.h"

static WkWpaTraceSink traceSink;

void WKWPA_CALL WkWpaSetTrace(WkWpaTraceSink sink) { traceSink = sink; }

void WKWPA_CALL WkWpaTrace(const char *message, const char *detail,
    unsigned long a, unsigned long b, unsigned long c)
{
    if (traceSink) traceSink(message, detail, a, b, c);
}

typedef struct { HANDLE handle; int gateway; const char *kind; } PORT_DOOR;

static HANDLE open_device(const char *path, const char *kind, DWORD access,
                          DWORD creation, DWORD flags)
{
    HANDLE h;
    DWORD error;
    WkWpaTrace("CreateFile begin", kind, 0, 0, 0);
    h = CreateFileA(path, access, 0, NULL, creation, flags, NULL);
    error = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    WkWpaTrace(path, kind, error, 0, 0); /* first field is Win32 error */
    return h;
}

static const char *control_name(DWORD code)
{
    switch (code) {
    case WKN_WPA_LIST: return "LIST";
    case WKN_WPA_OPEN: return "OPEN";
    case WKN_WPA_ATTACH: return "ATTACH";
    case WKN_WPA_QUERY: return "QUERY";
    case WKN_WPA_SET: return "SET";
    case WKN_WPA_WAIT: return "WAIT";
    case WKN_WPA_SEND: return "SEND";
    case WKN_WPA_EPOCH: return "EPOCH";
    case WK_GATE_VERSION: return "gate VERSION";
    case WK_GATE_OPEN: return "gate OPEN";
    case WK_GATE_CLOSE: return "gate CLOSE";
    default: return "unknown control";
    }
}

static BOOL device_control(HANDLE h, const char *kind, DWORD code, const void *in,
    DWORD inlen, void *out, DWORD cap, DWORD *done)
{
    BOOL ok;
    DWORD error;
    WKN_WPA_REPLY reply;
    const char *name = control_name(code);
    unsigned long oid = 0;
    if ((code == WKN_WPA_QUERY || code == WKN_WPA_SET) &&
        inlen >= sizeof(WKN_WPA_OID_REQUEST)) {
        WKN_WPA_OID_REQUEST request;
        memcpy(&request, in, sizeof(request));
        oid = request.Oid;
    }
    if (code != WKN_WPA_WAIT)
        WkWpaTrace("DeviceIoControl begin (code OID)", kind, code, oid, 0);
    ok = DeviceIoControl(h, code, (void *)in, inlen, out, cap, done, NULL);
    error = ok ? 0 : GetLastError();
    /* Win32 translates a failed IRP's NTSTATUS to its Win32 error. The
     * kernel trace has the raw status. A complete door reply has its own
     * Result and NdisStatus, including a header-only failure. */
    if (ok && code != WK_GATE_VERSION && code != WK_GATE_OPEN &&
        code != WK_GATE_CLOSE && cap >= sizeof(reply) && *done >= sizeof(reply)) {
        memcpy(&reply, out, sizeof(reply));
        if (code != WKN_WPA_WAIT || reply.Result != WKN_WPA_NONE)
            WkWpaTrace(name, kind, 0, reply.Result, reply.NdisStatus);
    } else {
        WkWpaTrace(name, kind, error, 0xFFFFFFFFUL, 0xFFFFFFFFUL);
    }
    return ok;
}

static void *door_open(void *ctx, const char *kind)
{
    PORT_DOOR *p;
    HANDLE h;
    DWORD bytes;
    WK_GATE_INFO info;
    struct { unsigned long access; char name[7]; } request;
    int gateway = 0;
    (void) ctx;
    if (!(GetVersion() & 0x80000000UL))
        h = open_device("\\\\.\\WKNWPA", kind, GENERIC_READ | GENERIC_WRITE,
                        OPEN_EXISTING, 0);
    else {
        h = open_device("\\\\.\\WKNWPA.VXD", kind, 0, 0, FILE_FLAG_DELETE_ON_CLOSE);
        if (h == INVALID_HANDLE_VALUE) {
            h = open_device("\\\\.\\WDMKIT", kind, GENERIC_READ | GENERIC_WRITE,
                            OPEN_EXISTING, 0);
            if (h != INVALID_HANDLE_VALUE) {
                request.access = WK_GATE_GENERIC_READ | WK_GATE_GENERIC_WRITE;
                memcpy(request.name, "WKNWPA", 7);
                if (!device_control(h, kind, WK_GATE_VERSION, NULL, 0, &info, sizeof(info), &bytes) ||
                    bytes < sizeof(info) || info.Version != WK_GATE_LEVEL ||
                    !device_control(h, kind, WK_GATE_OPEN, &request, sizeof(unsigned long) + 7,
                                    NULL, 0, &bytes)) {
                    CloseHandle(h);
                    h = INVALID_HANDLE_VALUE;
                } else
                    gateway = 1;
            }
        }
    }
    if (h == INVALID_HANDLE_VALUE) {
        WkWpaPortInfo(WKWPA_INFO_NO_DOOR, 0);
        return NULL;
    }
    WkWpaPortInfo(0, WKWPA_INFO_NO_DOOR);
    p = LocalAlloc(LMEM_FIXED, sizeof(*p));
    if (!p) {
        if (gateway)
            device_control(h, kind, WK_GATE_CLOSE, NULL, 0, NULL, 0, &bytes);
        CloseHandle(h);
        return NULL;
    }
    p->handle = h;
    p->gateway = gateway;
    p->kind = kind;
    return p;
}
static int door_control(void *ctx, void *handle, unsigned long code,
    const void *in, unsigned long inlen, void *out, unsigned long cap, unsigned long *length)
{
    PORT_DOOR *p = handle;
    DWORD done;
    (void) ctx;
    if (!device_control(p->handle, p->kind, code, in, inlen, out, cap, &done))
        return 0;
    *length = done;
    return 1;
}
static void door_close(void *ctx, void *handle)
{
    PORT_DOOR *p = handle;
    DWORD done;
    (void) ctx;
    if (p->gateway)
        device_control(p->handle, p->kind, WK_GATE_CLOSE, NULL, 0, NULL, 0, &done);
    WkWpaTrace("door CloseHandle begin", p->kind, 0, 0, 0);
    if (CloseHandle(p->handle))
        WkWpaTrace("door CloseHandle end", p->kind, 0, 0, 0);
    else
        WkWpaTrace("door CloseHandle end", p->kind, GetLastError(), 0, 0);
    LocalFree(p);
}
static void door_sleep(void *ctx, unsigned long ms) { (void) ctx; Sleep(ms); }
const WKWPA_DOOR_OPS WkWpaWin32Ops = {door_open, door_control, door_close, door_sleep};
