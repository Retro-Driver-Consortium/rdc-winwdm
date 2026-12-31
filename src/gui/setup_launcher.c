/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include "setup_launcher.h"
#include "setup_redist_run.h"

static int SetupError(const char *message)
{
    MessageBoxA(NULL, message, "RDC WinWDM Setup", MB_OK | MB_ICONSTOP);
    return 1;
}

static enum WkSetupMachine SetupMachine(DWORD version)
{
    typedef BOOL (WINAPI *Wow64Probe)(HANDLE, PBOOL);
    typedef VOID (WINAPI *NativeInfo)(LPSYSTEM_INFO);
    HMODULE kernel;
    Wow64Probe probe;
    NativeInfo nativeInfo;
    BOOL wow64 = FALSE;
    SYSTEM_INFO info;

    if ((version & 0x800000ffUL) != 5)
        return WK_SETUP_X86;

    kernel = GetModuleHandleA("kernel32");
    probe = (Wow64Probe)GetProcAddress(kernel, "IsWow64Process");
    /* The Win32 current-process pseudo handle requires no extra import. */
    if (!probe || !probe((HANDLE)-1, &wow64) || !wow64)
        return WK_SETUP_X86;

    nativeInfo = (NativeInfo)GetProcAddress(kernel, "GetNativeSystemInfo");
    if (!nativeInfo)
        return WK_SETUP_OTHER_WOW64;
    nativeInfo(&info);
    return info.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ?
           WK_SETUP_AMD64 : WK_SETUP_OTHER_WOW64;
}

static int RefuseSetup(const char *edition, const char *tail)
{
    const char *message;
    int result = WkSetupRefusal(edition, tail, &message);

    if (message)
        MessageBoxA(NULL, message, "RDC WinWDM Setup", MB_OK | MB_ICONSTOP);
    return result;
}

int PASCAL WinMain(HINSTANCE app, HINSTANCE previous, LPSTR tail, int show)
{
    static char command[32767]; /* CreateProcess limit including the NUL. */
    char module[MAX_PATH], folder[MAX_PATH], child[MAX_PATH];
    DWORD version = GetVersion();
    const char *edition = WkSetupFolder(version, SetupMachine(version));
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    DWORD length, result = 0;
    BOOL completed;
    int redist = WkRdMain(tail, SetupMachine(version));

    (void)app;
    (void)previous;
    (void)show;
    if (redist >= 0)
        return redist;
    if (!edition)
        return RefuseSetup(NULL, tail);

    length = GetModuleFileNameA(NULL, module, sizeof(module));
    if (!length || length >= sizeof(module) ||
        !WkSetupPaths(module, edition, folder, child, sizeof(child)))
        return SetupError("Cannot locate Setup or its installation path is too long.");
    /* The selected installer validates its switches and handles /S. */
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

        /* Both kit variants share the starter. The x86-only kit omits
         * nt-x64, so a missing x64 Setup is a refusal. */
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            int refusal = RefuseSetup(edition, tail);
            if (refusal)
                return refusal;
        }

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
