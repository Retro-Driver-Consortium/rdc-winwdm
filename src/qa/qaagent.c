/* QAAGENT.EXE - unattended test agent for native NT 3.1 - 4.0 QEMU guests.
 * Started from Winlogon's Userinit value, it runs AUTORUN.BAT from its own
 * directory with the output in OUT.TXT, copies that output to COM1 and shuts
 * the guest down (unless a file named NOSHUT is present). */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static HANDLE com = INVALID_HANDLE_VALUE;

static void say(const char *text)
{
    DWORD n;
    if (com != INVALID_HANDLE_VALUE) WriteFile(com, text, (DWORD)strlen(text), &n, NULL);
}

int main(void)
{
    char dir[MAX_PATH], command[3 * MAX_PATH], path[MAX_PATH], buffer[4096];
    STARTUPINFO si;
    PROCESS_INFORMATION pi;
    HANDLE token, out;
    TOKEN_PRIVILEGES tp;
    DWORD n;
    GetModuleFileName(NULL, dir, sizeof(dir));
    *strrchr(dir, '\\') = 0;
    {
        /* The serial driver can still be busy while the shell starts. */
        int tries;
        for (tries = 0; tries < 30; ++tries) {
            com = CreateFile("COM1", GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
            if (com != INVALID_HANDLE_VALUE) break;
            Sleep(1000);
        }
    }
    say("##AGENT-START##\r\n");
    sprintf(command, "cmd.exe /c %s\\AUTORUN.BAT > %s\\OUT.TXT", dir, dir);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (CreateProcess(NULL, command, NULL, NULL, FALSE, 0, NULL, dir, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 30 * 60 * 1000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else say("agent: cannot start cmd.exe\r\n");
    sprintf(path, "%s\\OUT.TXT", dir);
    out = CreateFile(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (out != INVALID_HANDLE_VALUE) {
        while (ReadFile(out, buffer, sizeof(buffer), &n, NULL) && n) {
            DWORD w;
            if (com != INVALID_HANDLE_VALUE) WriteFile(com, buffer, n, &w, NULL);
        }
        CloseHandle(out);
    }
    say("\r\n##AGENT-DONE##\r\n");
    sprintf(path, "%s\\NOSHUT", dir);
    if (GetFileAttributes(path) != 0xFFFFFFFF) { say("##AGENT-NOSHUT##\r\n"); return 0; }
    say("##AGENT-SHUTDOWN##\r\n");
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        LookupPrivilegeValue(NULL, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid);
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        AdjustTokenPrivileges(token, FALSE, &tp, 0, NULL, NULL);
    }
    ExitWindowsEx(EWX_SHUTDOWN | EWX_FORCE, 0);
    return 0;
}
