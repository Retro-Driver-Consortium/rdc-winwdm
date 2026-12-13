/* The Win32 half of the 98 SE/Me NetDi callback (record 0135).
 *
 * Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include <windows.h>
#include "wkrt.h"
#include <stdlib.h>
#include <string.h>
#include "hostctl_lib.h"
#define WK_N6_NETDI_DLL
#include "hostctl_ndis6_win.h"
#define WK_N6_VALIDATE_REQUEST
#include "wkn6adopt_abi.h"
#include "wkn6adopt_choose.h"

BOOL APIENTRY LibMain(HANDLE module, DWORD reason, LPVOID reserved)
{
    (void)module;
    (void)reason;
    (void)reserved;
    return TRUE;
}

/* The calling thread's ESP and its TIB stack bounds (FS:4 base, FS:8 limit). */
unsigned long wkEsp(void);
#pragma aux wkEsp = "mov eax,esp" value [eax] modify exact [eax];
unsigned long wkStackBase(void);
#pragma aux wkStackBase = "mov eax,fs:[4]" value [eax] modify exact [eax];
unsigned long wkStackLimit(void);
#pragma aux wkStackLimit = "mov eax,fs:[8]" value [eax] modify exact [eax];

/* The adoption's deepest chain, about 12.5 KB (record 0135). */
#define WK_N6_ROOM_NEED 12800UL

/* The free stack between ESP and the TIB's limit, or WK_N6_ROOM_UNKNOWN
 * when the TIB's bounds do not hold ESP (a thunked call on the 16-bit
 * stack: 98 SE's Found New Hardware runs with SS a 16-bit selector). */
static unsigned long wkN6Room(unsigned long esp)
{
    unsigned long base = wkStackBase(), limit = wkStackLimit();
    return esp > limit && esp <= base && esp - limit < WK_N6_ROOM_UNKNOWN ? esp - limit : WK_N6_ROOM_UNKNOWN;
}

/* Where the deep steps may run in place (record 0135):
 * - Found New Hardware's MSGSRV32.EXE on 98 SE, where they were read to
 *   fit although its ESP lies outside the TIB's bounds;
 * - any process but RUNDLL32.EXE whose TIB bounds hold ESP with at least
 *   the chain's need free: Me's Found New Hardware measured 49176 bytes.
 * Device Manager (Update Driver, Remove), Add New Hardware and the Network
 * control panel run the NetDi calls in RUNDLL32.EXE, on a thread whose
 * stack the deep steps overran; they always defer, and so does any other
 * process without a measured room and an image that cannot be read. When
 * the bounds hold ESP and show less than the need, every caller defers.
 * 1: in place allowed. */
static int wkN6InPlace(unsigned long room, int *rundll)
{
    char exe[MAX_PATH];
    const char *leaf;
    DWORD length = GetModuleFileName(NULL, exe, sizeof(exe));
    int image = length && length < sizeof(exe), msgsrv = 0;
    *rundll = 0;
    if (image) {
        exe[length] = 0;
        leaf = hcPathLeaf(exe);
        *rundll = hcSame(leaf, "RUNDLL32.EXE");
        msgsrv = hcSame(leaf, "MSGSRV32.EXE");
    }
    return wkN6InPlaceChoice(room != WK_N6_ROOM_UNKNOWN, room, WK_N6_ROOM_NEED, image, *rundll, msgsrv);
}

static DWORD wkN6Route(unsigned long esp)
{
    unsigned long room = wkN6Room(esp);
    DWORD answer;
    int rundll;
    answer = room | WK_N6_ROUTE_VALID;
    if (!wkN6InPlace(room, &rundll)) answer |= WK_N6_ROUTE_DEFER;
    if (rundll) answer |= WK_N6_ROUTE_RUNDLL;
    return answer;
}

/* The Win16 caller keeps the translated buffer locked until we return. */
DWORD WINAPI WkN6Adopt32V1(WkN6Request *request)
{
    unsigned long esp = wkEsp();
    WkN6Request args;
    HANDLE mutex;
    DWORD wait, result = WK_N6_FAILED;
    int rc;
    if (!wkN6RequestHeader(request) || !ndis6NetSystem(GetVersion())) return WK_N6_BAD_REQUEST;
    if (request->operation == WK_N6_ROUTE) return wkN6Route(esp);
    /* The deep steps refuse outside the in-place caller too, so a hook
     * that never asks (an earlier WKN6ADPT.DLL) cannot run them there. */
    if (request->operation == WK_N6_INSTALL || request->operation == WK_N6_CAPTURE ||
        request->operation == WK_N6_CANCEL) {
        int rundll;
        if (!wkN6InPlace(wkN6Room(esp), &rundll)) return WK_N6_FAILED;
    }
    memcpy(&args, request, sizeof(args));
    if (!wkN6RequestFields(&args) || !ndis6EnumPath(args.identity)) return WK_N6_BAD_REQUEST;
    if (args.operation == WK_N6_END_UNDO) {
        mutex = (HANDLE)hcU32(args.undoMutex);
        if (!mutex) return WK_N6_BAD_REQUEST;
        hcN6Pack32(request->undoMutex, 0);
        rc = ReleaseMutex(mutex);
        CloseHandle(mutex);
        return rc ? WK_N6_OK : WK_N6_FAILED;
    }
    mutex = CreateMutex(NULL, FALSE, N6_NET_MUTEX);
    if (!mutex) return WK_N6_FAILED;
    wait = WaitForSingleObject(mutex, 60000);
    if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) {
        if (args.operation == WK_N6_INSTALL) {
            rc = ndis6Net(args.instance, NULL, args.identity, args.inf, args.section);
            if (!rc) result = WK_N6_OK;
            else if (rc == 4) result = WK_N6_REPAIR;
            else if (rc == 1 && args.fresh && ndis6CanUndoNative(args.instance, args.identity)) {
                /* Keep the check and SETUPX rollback serialized against HOSTCTL.
                 * The caller ends the undo on this same synchronous thunk thread. */
                hcN6Pack32(request->undoMutex, (DWORD)mutex);
                return WK_N6_UNDO_NATIVE;
            }
        } else if (args.operation == WK_N6_CAPTURE) {
            rc = ndis6CaptureRemoval(args.instance, args.identity);
            result = rc < 0 ? WK_N6_FAILED : rc ? WK_N6_CAPTURED : WK_N6_OK;
        } else if (args.operation == WK_N6_CANCEL && ndis6CancelRemoval(args.instance, args.identity))
            result = WK_N6_OK;
        ReleaseMutex(mutex);
    }
    CloseHandle(mutex);
    return result;
}
