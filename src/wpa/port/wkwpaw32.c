/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <string.h>
#include "wkwpadr.h"
#include "wkwpa.h"
void WkWpaPortInfo(unsigned long set, unsigned long clear);
#include "../../include/wk_gate.h"

typedef struct { HANDLE handle; int gateway; } PORT_DOOR;
static void *door_open(void *ctx)
{
    PORT_DOOR *p;
    HANDLE h;
    DWORD bytes;
    WK_GATE_INFO info;
    struct { unsigned long access; char name[7]; } request;
    int gateway = 0;
    (void) ctx;
    if (!(GetVersion() & 0x80000000UL))
        h = CreateFileA("\\\\.\\WKNWPA", GENERIC_READ | GENERIC_WRITE, 0, NULL,
                        OPEN_EXISTING, 0, NULL);
    else {
        h = CreateFileA("\\\\.\\WKNWPA.VXD", 0, 0, NULL, 0,
                        FILE_FLAG_DELETE_ON_CLOSE, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            h = CreateFileA("\\\\.\\WDMKIT", GENERIC_READ | GENERIC_WRITE, 0, NULL,
                            OPEN_EXISTING, 0, NULL);
            if (h != INVALID_HANDLE_VALUE) {
                request.access = WK_GATE_GENERIC_READ | WK_GATE_GENERIC_WRITE;
                memcpy(request.name, "WKNWPA", 7);
                if (!DeviceIoControl(h, WK_GATE_VERSION, NULL, 0, &info, sizeof(info), &bytes, NULL) ||
                    bytes < sizeof(info) || info.Version != WK_GATE_LEVEL ||
                    !DeviceIoControl(h, WK_GATE_OPEN, &request, sizeof(unsigned long) + 7,
                                     NULL, 0, &bytes, NULL)) {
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
            DeviceIoControl(h, WK_GATE_CLOSE, NULL, 0, NULL, 0, &bytes, NULL);
        CloseHandle(h);
        return NULL;
    }
    p->handle = h;
    p->gateway = gateway;
    return p;
}
static int door_control(void *ctx, void *handle, unsigned long code,
    const void *in, unsigned long inlen, void *out, unsigned long cap, unsigned long *length)
{
    PORT_DOOR *p = handle;
    DWORD done;
    (void) ctx;
    if (!DeviceIoControl(p->handle, code, (void *) in, inlen, out, cap, &done, NULL))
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
        DeviceIoControl(p->handle, WK_GATE_CLOSE, NULL, 0, NULL, 0, &done, NULL);
    CloseHandle(p->handle);
    LocalFree(p);
}
static void door_sleep(void *ctx, unsigned long ms) { (void) ctx; Sleep(ms); }
const WKWPA_DOOR_OPS WkWpaWin32Ops = {door_open, door_control, door_close, door_sleep};
