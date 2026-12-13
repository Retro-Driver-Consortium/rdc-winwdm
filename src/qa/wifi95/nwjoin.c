/* Copyright (c) 2026 Retro Driver Consortium. Contributors: ages2001 and yeokm1.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

/* nwjoin.c - rig tool for the Native Wi-Fi legs (not shipped, not tracked): talks to WKWPASVC's pipe like wpajoin.
 * No C run time: kernel32 and user32 (wsprintfA) only, so it starts on NT 3.x and 4.0.
 *   nwjoin cmd COMMAND...             one command, reply on stdout
 *   nwjoin scan SECS                  SCAN, wait SECS, SCAN_RESULTS
 *   nwjoin join SSID PASS|- [secs]    PASS "-" joins the open network (key_mgmt NONE); polls STATUS for COMPLETED
 * Exit 0 joined/replied, 1 not joined, 2 pipe error. */
#include <windows.h>
#ifdef NWJOIN95
#include "wkwpahost.h"
#endif
#define PIPE "\\\\.\\pipe\\WKWPA"
static HANDLE out;
static void put(const char *s) { DWORD n, len = 0; while (s[len]) len++; WriteFile(out, s, len, &n, NULL); }
static int has(const char *h, const char *needle)
{
    const char *p, *a, *b;
    for (p = h; *p; p++) { for (a = p, b = needle; *a && *b && *a == *b; a++, b++) {} if (!*b) return 1; }
    return 0;
}
static int ask(const char *c, char *r, DWORD n)
{
#ifdef NWJOIN95
    unsigned long got;
    r[0] = 0;
    return WkHostCommand(c, r, n, &got);
#else
    /* opened as the supplicant's own client opens the pipe (FILE_GENERIC_READ | FILE_WRITE_DATA | FILE_WRITE_ATTRIBUTES): the
     * pipe's DACL gives Administrators no more, and CallNamedPipe asks for GENERIC_READ | GENERIC_WRITE (error 5, access denied) */
    DWORD got = 0, len = 0, mode = PIPE_READMODE_MESSAGE; int i;
    while (c[len]) len++;
    for (i = 0; i < 30; i++) {
        HANDLE h = CreateFileA(PIPE, FILE_GENERIC_READ | FILE_WRITE_DATA | FILE_WRITE_ATTRIBUTES, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            int ok;
            SetNamedPipeHandleState(h, &mode, NULL, NULL);
            ok = TransactNamedPipe(h, (LPVOID)c, len, r, n - 1, &got, NULL);
            CloseHandle(h);
            if (ok) { r[got] = 0; return 0; }
            Sleep(1000);
        } else if (GetLastError() == ERROR_PIPE_BUSY) WaitNamedPipeA(PIPE, 3000);
        else Sleep(1000);
    }
    r[0] = 0; return -1;
#endif
}
#ifdef NWJOIN95
#define COMMAND_ERROR "COMMAND-ERROR"
#else
#define COMMAND_ERROR "PIPE-ERROR"
#endif
static int number(const char *s) { int v = 0; while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0'); return v; }
static char reply[16384], cmdline[512], tmp[600];
static int step(const char *label, const char *c)
{
    if (ask(c, reply, sizeof reply)) { wsprintfA(tmp, "%s: " COMMAND_ERROR " %lu\r\n", label, GetLastError()); put(tmp); return -1; }
    put(label); put(": "); put(reply); put("\r\n"); return 0;
}
#ifdef NWJOIN95
static void marker(const char *path, const char *event)
{
    HANDLE file;
    DWORD written;
    char line[64];
    file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS,
                       FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return;
    SetFilePointer(file, 0, NULL, FILE_END);
    wsprintfA(line, "%s %lu\r\n", event, GetTickCount());
    WriteFile(file, line, lstrlenA(line), &written, NULL);
    CloseHandle(file);
}

static int watchShutdown(void)
{
    DWORD started = GetTickCount();
    marker("B:\\SHUTUI.TXT", "ready");
    while (GetTickCount() - started < 900000UL) {
        HWND window = GetForegroundWindow();
        char title[80];
        if (window && GetWindowTextA(window, title, sizeof title) &&
            !lstrcmpiA(title, "Shut Down Windows")) {
            /* Exit before Explorer asks console applications to end the session. */
            marker("B:\\SHUTUI.TXT", "shown");
            return 0;
        }
        Sleep(250);
    }
    return 0;
}

static void startShutdownWatch(void)
{
    char command[] = "C:\\WDMKIT\\NWJOIN95.EXE --shutdown-watch";
    STARTUPINFOA si = {0};
    PROCESS_INFORMATION child;
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    if (CreateProcessA(NULL, command, NULL, NULL, FALSE, CREATE_NEW_CONSOLE,
                       NULL, NULL, &si, &child)) {
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
    } else {
        marker("B:\\SHUTUI.TXT", "watch-launch-failed");
    }
}

static void heartbeat(const char *event)
{
    marker("B:\\HEART.TXT", event);
}
#else
#define heartbeat(event) ((void)0)
#endif

static int run(int argc, char **argv)
{
    int id, i, secs = 60;
    if (argc >= 3 && !lstrcmpA(argv[1], "cmd")) {
        cmdline[0] = 0;
        for (i = 2; i < argc; i++) { if (i > 2) lstrcatA(cmdline, " "); lstrcatA(cmdline, argv[i]); }
        if (ask(cmdline, reply, sizeof reply)) { wsprintfA(tmp, COMMAND_ERROR " %lu\r\n", GetLastError()); put(tmp); return 2; }
        put(reply); put("\r\n"); return 0;
    }
    if (argc >= 3 && !lstrcmpA(argv[1], "scan")) {
        secs = number(argv[2]);
        heartbeat("scan-request");
        if (step("scan", "SCAN")) return 2;
        heartbeat("scan-accepted");
        for (i = 0; i < secs; i++) {
            Sleep(1000);
            if (i % 5 == 4) heartbeat("scan-tick");
        }
        heartbeat("scan-results");
        if (step("results", "SCAN_RESULTS")) return 2;
        return 0;
    }
    if (argc >= 4 && !lstrcmpA(argv[1], "join")) {
        if (argc > 4) secs = number(argv[4]);
        if (ask("ADD_NETWORK", reply, sizeof reply)) { wsprintfA(tmp, COMMAND_ERROR " %lu\r\n", GetLastError()); put(tmp); return 2; }
        if (reply[0] < '0' || reply[0] > '9') { put(reply); return 1; }
        id = number(reply);
        wsprintfA(tmp, "network %d\r\n", id); put(tmp);
        wsprintfA(cmdline, "SET_NETWORK %d ssid \"%s\"", id, argv[2]); step("ssid", cmdline);
        if (argv[3][0] == '-' && !argv[3][1]) { wsprintfA(cmdline, "SET_NETWORK %d key_mgmt NONE", id); step("key_mgmt", cmdline); }
        else {
            wsprintfA(cmdline, "SET_NETWORK %d psk \"%s\"", id, argv[3]); step("psk", cmdline);
#ifdef NWJOIN95
            wsprintfA(cmdline, "SET_NETWORK %d proto RSN", id); step("proto", cmdline);
            wsprintfA(cmdline, "SET_NETWORK %d key_mgmt WPA-PSK", id); step("key_mgmt", cmdline);
            wsprintfA(cmdline, "SET_NETWORK %d pairwise CCMP", id); step("pairwise", cmdline);
            wsprintfA(cmdline, "SET_NETWORK %d group CCMP", id); step("group", cmdline);
#endif
        }
        heartbeat("enable-request");
        wsprintfA(cmdline, "ENABLE_NETWORK %d", id); step("enable", cmdline);
        heartbeat("enable-return");
        heartbeat("select-request");
        wsprintfA(cmdline, "SELECT_NETWORK %d", id); step("select", cmdline);
        heartbeat("select-return");
        for (i = 0; i < secs; i++) {
            Sleep(1000);
            if (i % 5 == 0) heartbeat("join-tick");
            if (ask("STATUS", reply, sizeof reply)) continue;
            if (has(reply, "wpa_state=COMPLETED")) { put("JOINED\r\n"); put(reply); put("\r\n"); return 0; }
        }
        ask("STATUS", reply, sizeof reply);
        put("NOT-JOINED\r\n"); put(reply); put("\r\n"); return 1;
    }
    put("usage: nwjoin cmd COMMAND... | scan SECS | join SSID PASS|- [seconds]\r\n");
    return 2;
}
#ifdef NWJOIN95
/* Win95 has no pipe server. Keep the in-process supplicant and its WDMKIT
 * gateway session up until the network probes have collected their evidence. */
static HANDLE evidence(const char *path, DWORD disposition)
{
    return CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, disposition, FILE_ATTRIBUTE_NORMAL, NULL);
}
static int capture(const char *path, DWORD mode, int argc, char **argv)
{
    int result;
    out = evidence(path, mode);
    if (out == INVALID_HANDLE_VALUE) return 2;
    if (mode == OPEN_EXISTING) SetFilePointer(out, 0, NULL, FILE_END);
    result = run(argc, argv);
    CloseHandle(out);
    return result;
}
static void probe_note(const char *name, const char *state, DWORD value)
{
    out = evidence("B:\\NWNET.TXT", OPEN_ALWAYS);
    if (out == INVALID_HANDLE_VALUE) return;
    SetFilePointer(out, 0, NULL, FILE_END);
    wsprintfA(tmp, "%s %s %lu\r\n", name, state, value);
    put(tmp);
    CloseHandle(out);
}

/* RTM has no IPHLPAPI. Drive Winipcfg's Renew All button on the English
 * rig guests before running the peer probes. */
static void renew95(void)
{
    char command[] = "C:\\WINDOWS\\WINIPCFG.EXE";
    STARTUPINFOA si = {0};
    PROCESS_INFORMATION child;
    HWND window = NULL, button;
    DWORD pid = 0;
    int i;
    si.cb = sizeof(si);
    probe_note("renew", "start", 0);
    if (!CreateProcessA(NULL, command, NULL, NULL, FALSE, 0, NULL, NULL, &si, &child)) {
        probe_note("renew", "CreateProcess error", GetLastError());
        return;
    }
    for (i = 0; i < 40; i++) {
        window = FindWindowA("WinIpCfgClass", "IP Configuration");
        if (window && GetWindowThreadProcessId(window, &pid) && pid == child.dwProcessId) break;
        window = NULL;
        Sleep(250);
    }
    if (window) {
        for (button = GetWindow(window, GW_CHILD); button; button = GetWindow(button, GW_HWNDNEXT)) {
            char caption[40];
            if (GetWindowTextA(button, caption, sizeof(caption)) &&
                !lstrcmpiA(caption, "Rene&w All") && IsWindowEnabled(button)) {
                if (PostMessageA(window, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(button), BN_CLICKED), (LPARAM)button))
                    probe_note("renew", "clicked", 0);
                else
                    probe_note("renew", "PostMessage error", GetLastError());
                Sleep(15000);
                break;
            }
        }
        PostMessageA(window, WM_CLOSE, 0, 0);
    } else probe_note("renew", "window missing", 0);
    if (WaitForSingleObject(child.hProcess, 5000) != WAIT_OBJECT_0)
        probe_note("renew", "still running", 0);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
}

static int probe95(const char *name, char *command, const char *output, DWORD timeout)
{
    SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
    STARTUPINFOA si = {0};
    PROCESS_INFORMATION child;
    HANDLE log = INVALID_HANDLE_VALUE, input = INVALID_HANDLE_VALUE;
    DWORD wait, code;
    int result = 2;

    probe_note(name, "start", 0);
    si.cb = sizeof(si);
    if (output) {
        log = CreateFileA(output, GENERIC_WRITE, FILE_SHARE_READ, &sa,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (log == INVALID_HANDLE_VALUE) {
            probe_note(name, "open output error", GetLastError());
            return 2;
        }
        input = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (input == INVALID_HANDLE_VALUE) {
            probe_note(name, "open input error", GetLastError());
            CloseHandle(log);
            return 2;
        }
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = input;
        si.hStdOutput = log;
        si.hStdError = log;
    }
    if (!CreateProcessA(NULL, command, NULL, NULL, output != NULL, 0, NULL, NULL, &si, &child)) {
        probe_note(name, "CreateProcess error", GetLastError());
    } else {
        probe_note(name, "launched", 0);
        wait = WaitForSingleObject(child.hProcess, timeout);
        if (wait == WAIT_OBJECT_0) {
            if (GetExitCodeProcess(child.hProcess, &code)) {
                probe_note(name, "exit", code);
                result = code ? 2 : 0;
            } else probe_note(name, "GetExitCodeProcess error", GetLastError());
        } else {
            if (wait == WAIT_TIMEOUT) probe_note(name, "timeout ms", timeout);
            else probe_note(name, "wait error", GetLastError());
            if (!TerminateProcess(child.hProcess, 2))
                probe_note(name, "TerminateProcess error", GetLastError());
            else
                WaitForSingleObject(child.hProcess, 5000);
        }
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
    }
    if (input != INVALID_HANDLE_VALUE) CloseHandle(input);
    if (log != INVALID_HANDLE_VALUE) CloseHandle(log);
    return result;
}

static int transition(const char *command, const char *state, const char *path)
{
    int i, ok = 0;
    out = evidence(path, CREATE_ALWAYS);
    if (out == INVALID_HANDLE_VALUE) return 2;
    if (!step(command, command) && !lstrcmpA(reply, "OK\n")) {
        for (i = 0; i < 90; ++i) {
            Sleep(1000);
            if (!ask("STATUS", reply, sizeof reply) && has(reply, state)) {
                put(reply);
                ok = 1;
                break;
            }
        }
    }
    if (!ok) {
        put("Transition did not complete. Last STATUS:\r\n");
        if (!ask("STATUS", reply, sizeof reply)) put(reply);
    }
    CloseHandle(out);
    return ok ? 0 : 2;
}

int main(int argc, char **argv)
{
    char *ping[] = {"nwjoin", "cmd", "PING"};
    char *adapters[] = {"nwjoin", "cmd", "WKWPA_ADAPTERS"};
    char *scan[] = {"nwjoin", "scan", "20"};
    char *join[] = {"nwjoin", "join", NULL, NULL, "90"};
    char ping32[] = "C:\\WINDOWS\\PING.EXE -n 8 -l 32 10.0.2.2";
    char ping1472[] = "C:\\WINDOWS\\PING.EXE -n 8 -l 1472 10.0.2.2";
    char ip[] = "C:\\WINDOWS\\WINIPCFG.EXE /ALL /BATCH B:\\IP.TXT";
    char transfer[] = "C:\\WDMKIT\\NWUPLOAD.EXE";
    int result;
    if (argc == 2 && !lstrcmpA(argv[1], "--shutdown-watch")) return watchShutdown();
    if (argc != 3) return 2;
    join[2] = argv[1];
    join[3] = argv[2];
    result = WkHostStart();
    out = evidence("B:\\W1.TXT", CREATE_ALWAYS);
    if (out != INVALID_HANDLE_VALUE) {
        wsprintfA(tmp, "WkHostStart (WDMKIT/WKNWPA): %d\r\n", result);
        put(tmp);
        CloseHandle(out);
    }
    if (result) return 2;
    capture("B:\\W2.TXT", CREATE_ALWAYS, 3, ping);
    capture("B:\\W2.TXT", OPEN_EXISTING, 3, adapters);
    capture("B:\\W3.TXT", CREATE_ALWAYS, 3, scan);
    result = capture("B:\\JOIN.TXT", CREATE_ALWAYS, 5, join);
    if (!result) {
        renew95();
        /* Keep both pings independent of Winipcfg's batch export. */
        result = probe95("ping32", ping32, "B:\\PING32.TXT", 45000);
        result |= probe95("ping1472", ping1472, "B:\\PING1472.TXT", 45000);
        result |= probe95("ip", ip, NULL, 15000);
        result |= probe95("upload", transfer, NULL, 180000);
        out = evidence("B:\\PROOF.TXT", CREATE_ALWAYS);
        if (out != INVALID_HANDLE_VALUE) {
            put("ready\r\n");
            CloseHandle(out);
        }
        /* Keep the connection active while the host captures the proof. */
        {
            int i;
            for (i = 0; i < 120 && GetFileAttributesA("B:\\PROOFDON.TXT") == 0xffffffffUL; i++)
                Sleep(1000);
        }
        if (transition("DISCONNECT", "wpa_state=DISCONNECTED", "B:\\LEAVE.TXT")) {
            result = 2;
        } else if (argv[2][0] == '-' && !argv[2][1]) {
            result |= transition("RECONNECT", "wpa_state=COMPLETED", "B:\\REJOIN.TXT");
        } else {
            /* Rejoin with a fresh security profile on the same live adapter.
             * PMKSA_FLUSH excludes a cached security association from this reading. */
            char *remove[] = {"nwjoin", "cmd", "REMOVE_NETWORK", "all"};
            char *flush[] = {"nwjoin", "cmd", "PMKSA_FLUSH"};
            result |= capture("B:\\RPREP.TXT", CREATE_ALWAYS, 4, remove);
            result |= capture("B:\\RPREP.TXT", OPEN_EXISTING, 3, flush);
            heartbeat("rejoin-start");
            result |= capture("B:\\REJOIN.TXT", CREATE_ALWAYS, 5, join);
            heartbeat("rejoin-return");
        }
    }
    WkHostStop();
    startShutdownWatch();
    return result;
}
#else
void __stdcall mainStart(void)
{
    static char *argv[16];
    char *p = GetCommandLineA();
    int argc = 0, quote = 0;
    out = GetStdHandle(STD_OUTPUT_HANDLE);
    while (*p && argc < 16) {
        while (*p == ' ') p++;
        if (!*p) break;
        if (*p == '"') { quote = 1; p++; }
        argv[argc++] = p;
        while (*p && (quote ? *p != '"' : *p != ' ')) p++;
        if (*p) *p++ = 0;
        quote = 0;
    }
    ExitProcess(run(argc, argv));
}
#endif
