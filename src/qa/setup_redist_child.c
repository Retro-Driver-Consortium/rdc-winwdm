/* The Setup that setup_redist_run_test.py gives the starter: it writes down how
 * it was called, waits for the test, and ends with the code the test says.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <windows.h>
#include <string.h>

static HANDLE place(const char *folder, const char *name, DWORD access, DWORD how)
{
    char path[MAX_PATH + 16];
    strcpy(path, folder);
    strcat(path, name);
    return CreateFileA(path, access, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, how, 0, NULL);
}

int PASCAL WinMain(HINSTANCE app, HINSTANCE previous, LPSTR tail, int show)
{
    char folder[MAX_PATH], text[1024], value[12];
    HANDLE file;
    DWORD n, code = 0, i, tries;
    (void)app;
    (void)previous;
    (void)show;
    if (!GetEnvironmentVariableA("WK_RD_TEST_WINDOWS", folder, sizeof(folder))) return 99;
    text[0] = 0;
    if (strlen(tail) < sizeof(text) - 300) strcpy(text, tail);
    strcat(text, "|");
    value[0] = 0;
    GetEnvironmentVariableA("RDCWINWDM_REDIST", value, sizeof(value));
    for (i = 0; value[i]; ++i) code = code * 10 + (DWORD)(value[i] - '0');
    /* The handle it names is a mutex of this process. */
    strcat(text, code && WaitForSingleObject((HANDLE)code, 0) == WAIT_OBJECT_0 && ReleaseMutex((HANDLE)code) ? "1" : "0");
    code = 0;
    strcat(text, "|");
    GetCurrentDirectoryA(200, text + strlen(text));
    file = place(folder, "\\CHILD.TMP", GENERIC_WRITE, CREATE_ALWAYS);
    WriteFile(file, text, strlen(text), &n, NULL);
    CloseHandle(file);
    strcpy(text, folder);
    strcat(text, "\\CHILD.TMP");
    strcpy(value, "");
    {
        char to[MAX_PATH + 16];
        strcpy(to, folder);
        strcat(to, "\\CHILD.TXT");
        MoveFileA(text, to);
    }
    for (tries = 0; tries < 3000; ++tries) {
        file = place(folder, "\\GO.TXT", GENERIC_READ, OPEN_EXISTING);
        if (file != INVALID_HANDLE_VALUE) {
            ReadFile(file, text, 20, &n, NULL);
            CloseHandle(file);
            for (i = 0; i < n; ++i) code = code * 10 + (DWORD)(text[i] - '0');
            return (int)code;
        }
        Sleep(10);
    }
    return 98;
}
