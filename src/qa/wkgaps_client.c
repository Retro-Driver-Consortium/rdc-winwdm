/* The guest programs of design record 0185. WKGHAND.EXE (WK_GAPS_TYPE) makes
 * an event and a semaphore and gives WKGTYPE.SYS their handles (section 2.4);
 * the driver writes the outcomes. WKGBCAST.EXE makes the three broadcasts of
 * a hardware profile change itself, with BroadcastSystemMessage to the VxDs,
 * to read SHELL's bridge apart from CONFIGMG (section 4.5): a query and its
 * cancellation, a change alone, then a query and a change; it is run when WKGPROF.SYS says
 * that it is ready. Each prints what it did, judges each of its own calls and
 * closes with the counts, its exit status 1 when one failed. What the drivers
 * saw is judged by them (wkgaps_test.c).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "wkgtype.h"

static void text(const char *what)
{
    DWORD written;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), what, lstrlenA(what), &written, NULL);
}

static void say(const char *what, unsigned long value)
{
    char digits[16];
    int at = sizeof(digits) - 1;
    DWORD written;
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    digits[at] = '\n';
    digits[--at] = '\r';
    do {
        digits[--at] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    digits[--at] = ' ';
    text(what);
    WriteFile(out, digits + at, sizeof(digits) - at, &written, NULL);
}

#ifdef WK_GAPS_TYPE
#define NAME "WKGHAND"
#else
#define NAME "WKGBCAST"
#endif
static int checks, failed;

/* "<image>: <what> ok" or "FAILED", with the error of a failed call. */
static int check(int ok, const char *what)
{
    DWORD error = ok ? 0 : GetLastError();
    ++checks;
    if (!ok) ++failed;
    text(NAME ": ");
    text(what);
    say(ok ? " ok, error" : " FAILED, error", error);
    return ok;
}

static int finish(void)
{
    say(NAME ": checks", checks);
    say(NAME ": failed", failed);
    return failed ? 1 : 0;
}

#ifdef WK_GAPS_TYPE
int main(void)
{
    WKGTYPE_HANDLES handles;
    DWORD got;
    HANDLE device = CreateFileA("\\\\.\\WKGTYPE", GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (!check(device != INVALID_HANDLE_VALUE, "the driver opened")) return finish();
    handles.Event = CreateEventA(NULL, TRUE, FALSE, NULL);
    check(handles.Event != NULL, "an event");
    handles.Semaphore = CreateSemaphoreA(NULL, 0, 1, NULL);
    check(handles.Semaphore != NULL, "a semaphore");
    /* Asked with a handle missing too: the driver's checks of it then fail. */
    check(DeviceIoControl(device, WKGTYPE_CHECK, &handles, sizeof(handles), NULL, 0, &got, NULL), "the driver asked");
    CloseHandle(device);
    return finish();
}
#else
typedef long (WINAPI *BROADCAST)(DWORD flags, LPDWORD recipients, UINT message, WPARAM wParam, LPARAM lParam);

int main(void)
{
    /* DBT.H: query, cancelled, changed, query, changed (wkgaps_test.c says why). */
    static const WPARAM changes[5] = { 0x17, 0x19, 0x18, 0x17, 0x18 };
    /* Not in every system's USER32.DLL: looked up. */
    HMODULE user = LoadLibraryA("USER32.DLL");
    BROADCAST broadcast = user ? (BROADCAST)GetProcAddress(user, "BroadcastSystemMessageA") : NULL;
    int i;
    if (user && !broadcast) broadcast = (BROADCAST)GetProcAddress(user, "BroadcastSystemMessage");
    if (!check(broadcast != NULL, "BroadcastSystemMessage found")) return finish();
    for (i = 0; i < 5; ++i) {
        DWORD recipients = 1;                                         /* BSM_VXDS */
        long answer = broadcast(changes[i] == 0x17 ? 1 : 0, &recipients, 0x0219, changes[i], 0);
        /* Above 0 it was made; 0, a recipient refused the query; -1, it failed. */
        check(answer > 0, "a broadcast");
        say(NAME ": of change", changes[i]);
        say(NAME ": answered", (unsigned long)answer);
        Sleep(1000);
    }
    return finish();
}
#endif
