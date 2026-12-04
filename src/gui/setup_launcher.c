/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "setup_launcher.h"

static int SetupError(const char *message)
{
    MessageBoxA(NULL, message, "WINWDM Setup", MB_OK | MB_ICONSTOP);
    return 1;
}

int PASCAL WinMain(HINSTANCE app, HINSTANCE previous, LPSTR tail, int show)
{
    static char command[32767]; /* CreateProcess limit including the NUL. */
    char module[MAX_PATH], folder[MAX_PATH], child[MAX_PATH];
    const char *edition = WkSetupEdition(GetVersion());
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    DWORD length, result;
    BOOL completed;

    (void)app;
    (void)previous;
    (void)tail;
    (void)show;
    /* Draft wording. */
    if (!edition)
        return SetupError("This Setup supports Windows 95, Windows 98 First and "
                          "Second Edition, Windows Me, Windows NT 3.1, 3.5, "
                          "3.51 and 4.0, and Windows 2000.");

    length = GetModuleFileNameA(NULL, module, sizeof(module));
    if (!length || length >= sizeof(module) ||
        !WkSetupPaths(module, edition, folder, child, sizeof(child)))
        return SetupError("Cannot locate Setup or its installation path is too long.");
    if (!WkSetupCommand(GetCommandLineA(), child, command, sizeof(command)))
        return SetupError("The Setup command line is too long.");

    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);
    /* The quoted absolute path in command also works with the Win9x
     * CreateProcess convention of passing a NULL application name. */
    if (!CreateProcessA(NULL, command, NULL, NULL, FALSE, 0, NULL, folder,
                        &startup, &process)) {
        char message[MAX_PATH + sizeof("Setup file is missing:\n")];
        DWORD error = GetLastError();
        strcpy(message, (error == ERROR_FILE_NOT_FOUND ||
                         error == ERROR_PATH_NOT_FOUND || error == ERROR_DIRECTORY)
                        ? "Setup file is missing:\n" : "Cannot start Setup:\n");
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
