/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "setup_launcher.h"

static int SetupError(const char *message)
{
    MessageBoxA(NULL, message, "RDC WinWDM Setup", MB_OK | MB_ICONSTOP);
    return 1;
}

int PASCAL WinMain(HINSTANCE app, HINSTANCE previous, LPSTR tail, int show)
{
    static char command[32767]; /* CreateProcess limit including the NUL. */
    char module[MAX_PATH], folder[MAX_PATH], child[MAX_PATH];
    const char *edition = WkSetupEditionForCommand(GetVersion(), tail);
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    DWORD length, result = 0;
    BOOL completed;

    (void)app;
    (void)previous;
    (void)show;
    /* Draft wording. */
    if (!edition)
        return SetupError("This Setup supports Windows 95, Windows 98 First and "
                          "Second Edition, Windows Me, Windows NT 3.1, 3.5, "
                          "3.51 and 4.0, and Windows 2000; on Windows XP and "
                          "Server 2003 it offers WPA. The WPA Setup also offers "
                          "NDIS 6.20 when the matching payload is included.");

    length = GetModuleFileNameA(NULL, module, sizeof(module));
    if (!length || length >= sizeof(module) ||
        !WkSetupPaths(module, edition, folder, child, sizeof(child)))
        return SetupError("Cannot locate Setup or its installation path is too long.");
    /* The selected installer validates its switches, including the
     * NDIS level request. Forward its status and let it handle /S. */
    if (!WkSetupCommand(GetCommandLineA(), child, command, sizeof(command)))
        return SetupError("The Setup command line is too long.");

    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);
    /* NT 3.1 can find the image without parsing argv[0] from command. */
    if (!CreateProcessA(child, command, NULL, NULL, FALSE, 0, NULL, folder,
                        &startup, &process)) {
        DWORD error = GetLastError();
        char digits[11]; /* A DWORD has at most ten decimal digits. */
        char message[MAX_PATH + sizeof("Cannot start Setup (error ):\n") +
                     sizeof(digits) - 1];
        char *digit = digits + sizeof(digits);

        *--digit = '\0';
        do {
            *--digit = '0' + (char)(error % 10);
            error /= 10;
        } while (error);
        strcpy(message, "Cannot start Setup (error ");
        strcat(message, digit);
        strcat(message, "):\n");
        strcat(message, child);
        return SetupError(message);
    }
    CloseHandle(process.hThread);
    completed = WaitForSingleObject(process.hProcess, INFINITE) == WAIT_OBJECT_0 &&
                GetExitCodeProcess(process.hProcess, &result);
    CloseHandle(process.hProcess);
    if (!completed)
        return SetupError("Cannot read the Setup exit code.");
    return (int)result;
}
