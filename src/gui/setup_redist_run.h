/* SETUP.EXE /REDIST (design record 0220): reads what is installed, runs the
 * Setup of this Windows where setup_redist.h says so, and answers with the
 * exit code and the report. Nothing here opens a window.
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef WK_SETUP_REDIST_RUN_H
#define WK_SETUP_REDIST_RUN_H

#include <windows.h>
#include "setup_launcher.h"
#include "setup_redist.h"
#include "../include/wkvercap.h"

#define WK_RD_TEXT2(value) #value
#define WK_RD_TEXT(value) WK_RD_TEXT2(value)
static const char wkRdOwn[] = WK_RD_TEXT(WK_KIT_VERSION);

/* The test (qa/setup_redist_run_test.py) gives the version of Windows, its
 * folder and the registry's place; Setup has the real ones. */
#ifdef WK_RD_TEST
static char wkRdPrefix[80];
#define WK_RD_ROOT HKEY_CURRENT_USER
static DWORD WkRdTestNumber(const char *name)
{
    char text[12];
    DWORD value = 0, i;
    if (!GetEnvironmentVariableA(name, text, sizeof(text))) return 0;
    for (i = 0; text[i]; ++i) value = value * 16 + (text[i] <= '9' ? text[i] - '0' : (text[i] | 32) - 'a' + 10);
    return value;
}
#define WK_RD_VERSION() WkRdTestNumber("WK_RD_TEST_VERSION")
#define WK_RD_LOCK(name) WkRdTestName(name)
static const char *WkRdTestName(const char *name)
{
    static char text[120];
    strcpy(text, wkRdPrefix + 9);               /* behind Software\ */
    text[strlen(text) - 1] = 0;
    strcat(text, "-");                          /* one place for both, as a console session has */
    return strcat(text, name[1] == 'l' ? name + 7 : name);
}
#else
#define wkRdPrefix ""
#define WK_RD_ROOT HKEY_LOCAL_MACHINE
#define WK_RD_VERSION() GetVersion()
#define WK_RD_LOCK(name) name
#endif

#define WK_RD_KIT "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit"
#define WK_RD_64 0x100          /* KEY_WOW64_64KEY */
#define WK_RD_WAIT (10 * 60 * 1000UL)

/* A value: 1 read, 0 not there, -1 another type, too long or not readable. */
static int WkRdValue(const char *key, const char *name, DWORD want, void *data, DWORD size, DWORD view)
{
    char path[200];
    HKEY handle;
    DWORD type, n = size;
    LONG result;
    strcpy(path, wkRdPrefix);
    strcat(path, key);
    result = RegOpenKeyExA(WK_RD_ROOT, path, 0, KEY_QUERY_VALUE | view, &handle);
    if (result == ERROR_SUCCESS) {
        result = RegQueryValueExA(handle, name, NULL, &type, (BYTE *)data, &n);
        RegCloseKey(handle);
        if (result == ERROR_SUCCESS && ((type != want && !(want == REG_SZ && type == REG_EXPAND_SZ)) || (want == REG_DWORD ? n != 4 : !n || ((char *)data)[n - 1])))
            return -1;
    }
    return result == ERROR_SUCCESS ? 1 :
           result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND ? 0 : -1;
}

static int WkRdString(const char *key, const char *name, char *data, DWORD size)
{
    int result = WkRdValue(key, name, REG_SZ, data, size, 0);
    if (result <= 0) data[0] = 0;
    return result;
}

static int WkRdNumber(const char *key, const char *name, DWORD *data)
{
    int result = WkRdValue(key, name, REG_DWORD, data, sizeof(*data), 0);
    if (result <= 0) *data = 0;
    return result;
}

/* A whole file into BUFFER with a NUL behind it. The count read; -1: not
 * there; -2: there and not readable, or longer. */
static long WkRdFile(const char *folder, const char *name, char *buffer, DWORD size)
{
    char path[MAX_PATH + 16];
    HANDLE file;
    DWORD n = 0;
    BOOL ok;
    strcpy(path, folder);
    strcat(path, name);
    file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? -1 : -2;
    }
    ok = ReadFile(file, buffer, size - 1, &n, NULL) && n < size - 1;
    CloseHandle(file);
    buffer[n] = 0;
    return ok ? (long)n : -2;
}

/* WININIT.INI, which other programs and Windows write meanwhile (design
 * record 0221): a reading counts when two in a row agree, and a file that is
 * in use or not there is asked for again for about a second, one that has
 * been read and does not stand still for four. After "in use" or a reading it must be away for five
 * looks in a row. As WkRdFile. */
static long WkRdSteady(const char *folder, const char *name, char *buffer, DWORD size)
{
    static char last[32768];
    DWORD start = GetTickCount();
    long n, before = -3;
    int reads = 0, empty = 0, away = 5;
    for (;;) {
        n = WkRdFile(folder, name, buffer, size);
        if (n >= 0) {
            ++reads;
            away = 0;
            /* An empty file can be one that is just being written anew: all five. */
            if (n) empty = 0;
            else if (++empty == 5) return 0;
            if (n && n == before && !memcmp(buffer, last, (size_t)n)) return n;
            if (reads >= 5 && GetTickCount() - start >= 4000) return -2;
            before = n;
            if (n > (long)sizeof(last)) return -2;
            memcpy(last, buffer, (size_t)n);
        } else {
            away = n == -1 ? away + 1 : 0;
            empty = 0;
            before = -3;
            if (GetTickCount() - start >= (reads ? 4000UL : 1000UL)) return away < 5 ? -2 : n;
        }
        Sleep(50);
    }
}

static int WkRdThere(const char *folder, const char *name)
{
    char path[MAX_PATH * 2 + 48];
    DWORD attributes;
    strcpy(path, folder);
    strcat(path, name);
    attributes = GetFileAttributesA(path);
    return attributes != (DWORD)-1 && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

/* Whether a key has the value, of whatever type. */
static int WkRdPresent(const char *key, const char *name)
{
    char value[4];
    return WkRdValue(key, name, REG_SZ, value, sizeof(value), 0) != 0;
}

/* Windows 95, 98 and Me: what KmdfLegacyDetect and KmdfLegacyRegistered95 of
 * setup_kmdf_legacy.nsh go by. */
static int WkRdLegacy(int system)
{
    static const char control[] = "System\\CurrentControlSet\\Control\\WkWdf";
    char value[MAX_PATH + 32], kit[MAX_PATH + 32], *image = value;
    int route = WkRdString(control, "Route", value, sizeof(value));
    if (WkRdPresent(WK_RD_KIT, "KmdfFiles") || WkRdPresent(WK_RD_KIT, "KmdfPending") ||
        WkRdPresent(WK_RD_KIT, "Kmdf98PriorRoute") || (route > 0 && WkRdSame(value, "microsoft", 10))) return 1;
    if (system != WK_RD_95 || route || WkRdPresent(WK_RD_KIT, "KmdfLegacyDone") ||
        (WkRdString(WK_RD_KIT, "Kmdf98Setup", value, sizeof(value)) > 0 && !strcmp(value, "installed")) ||
        WkRdString("System\\CurrentControlSet\\Control\\Wdf\\Kmdf\\KmdfLibrary\\Versions\\1", "Service", value,
                   sizeof(value)) <= 0 || !WkRdSame(value, "Wdf01000", 9) ||
        WkRdString("System\\CurrentControlSet\\Services\\Wdf01000", "ImagePath", value, sizeof(value)) <= 0 ||
        WkRdString(WK_RD_KIT, "InstallLocation", kit, MAX_PATH) <= 0) return 0;
    if (!strncmp(image, "\\??\\", 4)) image += 4;
    strcat(kit, "\\WKWDF\\wdf01000.sys");
    return WkRdSame(image, kit, sizeof(kit));
}

/* The framework that Setup installed and that is chosen, now or from the next
 * start on. OWN: the kit's is installed whole; VERSION: the version of
 * Microsoft's that Setup installed, or empty. */
static int WkRdKmdf(int own, const char *version, int *restart)
{
    static const char control[] = "System\\CurrentControlSet\\Control\\WkWdf";
    char route[12];
    int found = WkRdString(control, "PendingRoute", route, sizeof(route));
    if (found) *restart = 1;                    /* chosen by Setup or HOSTCTL, and not yet in use */
    else found = WkRdString(control, "Route", route, sizeof(route));
    if (found && !WkRdSame(route, "own", 4) && !WkRdSame(route, "microsoft", 10)) return WK_RD_KMDF_OTHER;
    if (found > 0 && WkRdSame(route, "own", 4)) return own ? WK_RD_KMDF_RDC : WK_RD_KMDF_NONE;
    if (!strcmp(version, "1.9")) return WK_RD_KMDF_MS19;
    if (!strcmp(version, "1.11")) return WK_RD_KMDF_MS111;
    return found > 0 && WkRdSame(route, "microsoft", 10) ? WK_RD_KMDF_OTHER : WK_RD_KMDF_NONE;
}

/* TEXT, N characters, holds NAME and then a backslash or an end. */
static int WkRdNames(const char *text, DWORD n, const char *name)
{
    size_t length = strlen(name);
    DWORD i;
    for (i = 0; length && i + length < n; ++i)
        if (WkRdSame(text + i, name, length) && (text[i + length] == '\\' || !text[i + length])) return 1;
    return 0;
}

/* NT: whether Windows' queue for the next start names a file of the kit, as an
 * uninstall that could not delete one leaves it, 1.9's too: UpgradeReadNtQueue
 * and UpgradeQueuedPath of setup_upgrade.nsh go by the same names. A queue
 * that cannot be read counts as one. TEXT takes SIZE characters. */
static int WkRdQueued(const char *folder, char *text, DWORD size)
{
    static const char *const values[] = { "PendingFileRenameOperations", "PendingFileRenameOperations2" };
    static const char *const files[] = {
        "\\System32\\WDMWAVE.DLL", "\\System32\\USBD.SYS", "\\drivers\\WDMHOST.SYS", "\\drivers\\STREAM.SYS",
        "\\drivers\\RDCCNG.SYS", "\\drivers\\WKW120.SYS", "\\drivers\\WKW120L.SYS", "\\drivers\\WKW120U.SYS",
        "\\drivers\\WKW120A.SYS", "\\drivers\\WKS600L.SYS", "\\drivers\\WKS600U.SYS", "\\drivers\\WKWDFB.SYS" };
    typedef DWORD (WINAPI *Short)(LPCSTR, LPSTR, DWORD);
    Short shortName = (Short)GetProcAddress(GetModuleHandleA("kernel32"), "GetShortPathNameA");   /* not on NT 3.1 */
    char path[MAX_PATH + 16];
    HKEY key;
    unsigned v, i;
    int queued = 0;
    strcpy(path, wkRdPrefix);
    strcat(path, "System\\CurrentControlSet\\Control\\Session Manager");
    if (RegOpenKeyExA(WK_RD_ROOT, path, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return 0;
    path[0] = 0;
    if (shortName && shortName(folder, path, sizeof(path)) >= sizeof(path)) path[0] = 0;
    for (v = 0; v < 2 && !queued; ++v) {
        DWORD type = 0, n = size;
        LONG result = RegQueryValueExA(key, values[v], NULL, &type, (BYTE *)text, &n);
        if (result != ERROR_SUCCESS) {
            queued = result != ERROR_FILE_NOT_FOUND;
            continue;
        }
        queued = WkRdNames(text, n, folder) || WkRdNames(text, n, path);
        for (i = 0; i < sizeof(files) / sizeof(*files) && !queued; ++i) queued = WkRdNames(text, n, files[i]);
    }
    RegCloseKey(key);
    return queued;
}

/* The file that a registration names is there. VALUE is ImagePath or
 * StaticVxD; OTHERWISE is what Windows takes without one, NULL for nothing. */
static int WkRdImageThere(const char *windows, const char *key, const char *value, const char *otherwise)
{
    char image[MAX_PATH], path[MAX_PATH * 2];
    const char *rest = image;
    if (WkRdString(key, value, image, sizeof(image)) <= 0) {
        if (!otherwise) return 0;
        strcpy(image, otherwise);
    }
    path[0] = 0;
    if (!strncmp(image, "\\??\\", 4)) rest = image + 4;
    else if (image[0] && image[1] != ':') {
        strcpy(path, windows);
        strcat(path, "\\");
        if (WkRdSame(image, "\\SystemRoot\\", 12)) rest = image + 12;
    }
    strcat(path, rest);
    return WkRdThere(path, "");
}

static enum WkSetupMachine wkRdMachine;

/* The stubs that adopting takes, STEM and a letter for each: what
 * HOSTCTL looks for (qa/hostctl_lib.h). A 32-bit program finds a 64-bit
 * Windows' drivers only with the redirection off; without the call for that
 * (XP x64 has it) they are taken for there. */
static int WkRdStubs(const char *windows, const char *stem, const char *letters)
{
    typedef BOOL (WINAPI *Off)(PVOID *);
    typedef BOOL (WINAPI *On)(PVOID);
    HMODULE kernel = GetModuleHandleA("kernel32");
    Off off = (Off)GetProcAddress(kernel, "Wow64DisableWow64FsRedirection");
    On on = (On)GetProcAddress(kernel, "Wow64RevertWow64FsRedirection");
    PVOID before = NULL;
    char name[48];
    int there = 1;
    if (wkRdMachine != WK_SETUP_X86 && (!off || !on || !off(&before))) return 1;
    for (; *letters && there; ++letters) {
        size_t n;
        strcpy(name, "\\System32\\drivers\\");
        strcat(name, stem);
        n = strlen(name);
        if (*letters != '-') name[n++] = *letters;      /* - for the one without */
        strcpy(name + n, ".SYS");
        there = WkRdThere(windows, name);
    }
    if (wkRdMachine != WK_SETUP_X86) on(before);
    return there;
}

/* Whether A and B name one folder, each with its long or its short name. */
static int WkRdPlace(const char *a, const char *b)
{
    typedef DWORD (WINAPI *Short)(LPCSTR, LPSTR, DWORD);
    Short shortName = (Short)GetProcAddress(GetModuleHandleA("kernel32"), "GetShortPathNameA");   /* not on NT 3.1 */
    char one[MAX_PATH], two[MAX_PATH];
    DWORD n, m;
    if (!lstrcmpiA(a, b)) return 1;
    if (!shortName) return 0;
    n = shortName(a, one, sizeof(one));
    m = shortName(b, two, sizeof(two));
    return n && m && n < sizeof(one) && m < sizeof(two) && !lstrcmpiA(one, two);
}

/* What is installed. WINDOWS is the Windows folder, without a backslash at its end. */
static void WkRdRead(const char *windows, WK_RD_STATE *state)
{
    static char text[32768];
    char folder[MAX_PATH + 16], value[MAX_PATH + 16];
    DWORD number, approximate;
    unsigned version, receipt = 0;
    int nt = state->system >= WK_RD_NT3, record, placed = 1, system = state->system;
    long n;
    memset(state, 0, sizeof(*state));
    state->system = system;
    if (system == WK_RD_LATER) return;

    /* A restart that is outstanding. */
    if (nt) {
        HKEY key;
        strcpy(value, wkRdPrefix);
        strcat(value, "SOFTWARE\\WINWDM-Restart");
        if (RegOpenKeyExA(WK_RD_ROOT, value, 0, KEY_QUERY_VALUE, &key) == ERROR_SUCCESS) {
            state->restart = 1;
            RegCloseKey(key);
        }
    } else {
        n = WkRdSteady(windows, "\\WININIT.INI", text, sizeof(text));
        strcpy(folder, windows);
        strcat(folder, "\\WINWDM");
        if (WkRdString(WK_RD_KIT, "InstallLocation", value, MAX_PATH) > 0) strcpy(folder, value);
        state->restart = n == -2 || (n > 0 && WkRdPending(text, (size_t)n, windows, folder, WkRdPlace));
    }

    strcpy(folder, windows);
    strcat(folder, "\\WINWDM");
    if (nt && WkRdThere(folder, "\\KIT.ID")) {
        /* The Program Manager wizard's. KIT.VER is its last word, and KIT.NEW
         * is there until its first run has ended. */
        state->wizard = 1;
        n = WkRdFile(folder, "\\KIT.VER", text, sizeof(text));
        state->unfinished = WkRdThere(folder, "\\KIT.NEW");
        if (n > 0) {
            size_t end = 0;
            while (text[end] && text[end] != '\r' && text[end] != '\n') ++end;
            state->installed = WkRdVersion(text, end);
        }
        if (!state->installed && !state->unfinished) state->unknown = 1;
    } else {
        /* The wizard's first run, cut before its KIT.ID: the wizard goes on with it. */
        if (nt && WkRdThere(folder, "\\KIT.NEW")) state->unfinished = state->wizard = 1;
        record = WkRdString(WK_RD_KIT, "InstallLocation", value, MAX_PATH);
        if (record < 0) state->unknown = 1;
        if (record > 0) strcpy(folder, value);
        n = WkRdFile(folder, "\\DESKTOP.VER", text, sizeof(text));
        if (n == -1) n = WkRdFile(folder, "\\DESKTOP.O15", text, sizeof(text));
        if (n > 0) receipt = WkRdReceipt(text, (size_t)n, &placed);
        if (n == -2) state->unknown = 1;
        record = WkRdString(WK_RD_KIT, "DisplayVersion", value, MAX_PATH);
        version = record > 0 ? WkRdVersion(value, strlen(value)) : 0;
        if (record < 0 || (record && !version)) state->unknown = 1;
        state->installed = version;
        /* The version comes last, so a receipt that names another one is of a
         * run that was cut. */
        if (receipt && (!placed || receipt != version)) {
            state->unfinished = 1;
            if (receipt > version) state->installed = receipt;
        }
    }
    if (!state->installed && !state->unfinished) {
        if (nt && WkRdQueued(folder, text, sizeof(text))) state->restart = 1;
        return;
    }

    if (system == WK_RD_95) {
        /* What a driver is told, as kernel/vxd_plat31.c reads it. */
        char level[32], optIn[32], own[32], ini[MAX_PATH + 16];
        unsigned notes, implemented;
        unsigned long ceiling;
        strcpy(ini, windows);
        strcat(ini, "\\SYSTEM.INI");
        GetPrivateProfileStringA("WINWDM", "WdmMaxLevel", "", level, sizeof(level), ini);
        GetPrivateProfileStringA("WINWDM", "WdmApproximate", "", optIn, sizeof(optIn), ini);
        implemented = (unsigned)WkVerCapOptInIniLevel(optIn, &notes);
        state->level = WkVerCapFromText(WKVC_WDM, implemented ? implemented : wkRdSystems[system].base, level, &notes);
        if (!WkRdImageThere(windows, "System\\CurrentControlSet\\Services\\VxD\\WDMKIT", "StaticVxD", NULL))
            state->unfinished = 1;
        /* What Setup did not write it keeps (CheckWdm95Choice of desktop.nsi). */
        WkRdString(WK_RD_KIT, "WdmMaxLevelValue", own, sizeof(own));
        if (strcmp(level, own) && WkVerCapParseText(WKVC_WDM, level, &ceiling)) state->limit = (unsigned)ceiling;
        if (optIn[0] && (WkRdNumber(WK_RD_KIT, "WdmApproximate", &number) <= 0 || number > 9 ||
                         optIn[0] != (char)('0' + number) || optIn[1])) state->limit = state->level;
        state->sound = WkRdNumber("Software\\WdmKit\\Winmm95", "Enabled", &number) > 0 && number == 1;
    } else if (!nt) {
        if (WkRdNumber(WK_RD_KIT, "Wdm120Supplement", &number) > 0 && number == 1) {
            WkRdNumber(WK_RD_KIT, "WdmApproximate", &approximate);
            state->level = approximate == 2 ? 0x600 : approximate == 1 ? 0x120 : 0;     /* 0: turned off */
            /* The VxD, under either of its two names, and the two images beside it. */
            if (!WkRdImageThere(windows, "System\\CurrentControlSet\\Services\\VxD\\WKW120", "StaticVxD", NULL) ||
                !WkRdThere(windows, "\\SYSTEM\\WKW120\\WKW120.SYS") || !WkRdThere(windows, "\\SYSTEM\\WKW120\\WKW1209.SYS"))
                state->unfinished = 1;
        }
    } else if (system == WK_RD_NT3 || system == WK_RD_NT4) {
        /* What a driver is told, as host/hload.c reads it: the driver host's settings, whoever made it. Every run of Setup ends
         * with one, so without it the installation is not finished. */
        static const char host[] = "System\\CurrentControlSet\\Services\\WDMHOST";
        DWORD level = 0, ignored = 0, pending = 0;
        int start, marked = 0;
        unsigned notes, implemented, base = wkRdSystems[system].base;
        approximate = 0;
        start = WkRdNumber(host, "Start", &number);
        if (start < 0) state->unknown = 1;
        if (start > 0 && number == 4) state->disabled = 1;
        if (!start || !WkRdImageThere(windows, host, "ImagePath", "System32\\drivers\\WDMHOST.SYS") ||
            !WkRdImageThere(windows, "System\\CurrentControlSet\\Services\\WdmKit", "ImagePath", NULL)) state->unfinished = 1;
        number = 0;
        if (WkRdNumber(host, "WdmMaxLevel", &number) < 0 || WkRdNumber(host, "WdmApproximate", &approximate) < 0 ||
            WkRdNumber(host, "WdmLevel", &level) < 0 || WkRdNumber(host, "IgnoreLevels", &ignored) < 0 ||
            (marked = WkRdNumber(host, "LevelsPending", &pending)) < 0)
            state->unknown = 1;
        /* The mark of a start that did not finish has the settings ignored too, whatever its number. */
        implemented = approximate <= 2 ? (unsigned)WkVerCapOptInValue(approximate) : 0;
        state->level = WkVerCapApply(WKVC_WDM, implemented ? implemented : base, number != 0, number, &notes);
        /* A host that is not the kit's keeps its settings from Setup too. */
        if (WkRdPresent(host, "Start") &&
            (WkRdString(WK_RD_KIT, "HostService", value, MAX_PATH) <= 0 || strcmp(value, "1"))) state->limit = state->level;
        if (ignored == 1 || marked > 0) {
            level = 0;
            state->level = state->limit = base;
        }
        /* (a WdmLevel of 1.00 for every driver is not taken) */
        if (level > 0x100 && WkVerCapIsLevel(WKVC_WDM, level)) 
            state->limit = state->limit && state->limit < level ? state->limit : (unsigned)level;
        state->level = WkVerCapApply(WKVC_WDM, state->level, level > 0x100, level, &notes);
    } else {
        DWORD supplement, templates;
        WkRdNumber(WK_RD_KIT, "Wdm120Supplement", &supplement);
        WkRdNumber(WK_RD_KIT, "Wdm600Templates", &templates);
        if (supplement == 2 || templates == 1 || templates == 2) {
            if (!WkRdNumber("System\\CurrentControlSet\\Control\\WdmKit", "WdmApproximate", &approximate) &&
                WkRdValue(WK_RD_KIT, "WdmApproximate", REG_DWORD, &approximate, 4, WK_RD_64) <= 0)
                WkRdNumber(WK_RD_KIT, "WdmApproximate", &approximate);
            state->level = approximate == 2 ? 0x600 : approximate == 1 && supplement == 2 ? 0x120 : 0;
            /* Setup writes 2 when they are placed. */
            if (templates == 1 || (templates == 2 && !WkRdStubs(windows, "WKS600", "LU")) ||
                (supplement == 2 && !WkRdStubs(windows, "WKW120", "-LUA"))) state->unfinished = 1;
        }
    }

    if (!nt) {
        state->legacy = WkRdLegacy(system);
        state->kmdf = WkRdKmdf(WkRdString(WK_RD_KIT, "Kmdf98Setup", value, MAX_PATH) > 0 && !strcmp(value, "installed"), "",
                               &state->restart);
        if (state->kmdf == WK_RD_KMDF_OTHER) state->kmdf = WK_RD_KMDF_NONE;     /* it is not used here */
    } else {
        char kmdf[16];
        int owns = WkRdString(system == WK_RD_NT3 ? "SOFTWARE\\WINWDM" : WK_RD_KIT, "KmdfOwnSetup", value, MAX_PATH) > 0 &&
                   !strcmp(value, "installed");
        WkRdString(WK_RD_KIT, "KmdfVersion", kmdf, sizeof(kmdf));
        state->kmdf = WkRdKmdf(owns, kmdf, &state->restart);
    }
}

/* Whether this user may install: on NT, make a service. 95, 98 and Me ask nobody. */
static int WkRdMayInstall(DWORD version)
{
    typedef HANDLE (WINAPI *Open)(LPCSTR, LPCSTR, DWORD);
    typedef BOOL (WINAPI *Close)(HANDLE);
    HMODULE library;
    Open openManager;
    Close closeHandle;
    HANDLE manager;
    if (version & 0x80000000UL) return 1;
#ifdef WK_RD_TEST
    if (WkRdTestNumber("WK_RD_TEST_USER")) return 0;
#endif
    library = GetModuleHandleA("advapi32");
    openManager = (Open)GetProcAddress(library, "OpenSCManagerA");
    closeHandle = (Close)GetProcAddress(library, "CloseServiceHandle");
    if (!openManager || !closeHandle) return 0;
#ifdef WK_RD_TEST
    manager = openManager(NULL, NULL, 1);              /* SC_MANAGER_CONNECT: anyone may */
#else
    manager = openManager(NULL, NULL, 2);              /* SC_MANAGER_CREATE_SERVICE */
#endif
    if (!manager) return 0;
    closeHandle(manager);
    return 1;
}

/* The starters' mutex, held until the process ends. 0: another has it still. */
static int WkRdTurn(const char *name)
{
    HANDLE lock = CreateMutexA(NULL, FALSE, WK_RD_LOCK(name));
    DWORD result = lock ? WaitForSingleObject(lock, WK_RD_WAIT) : WAIT_FAILED;
    return result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
}

static HANDLE wkRdKit;      /* the kit's own mutex, which the Setup that is started names */

/* The kit's, which is held by being there. The Setup that is started gets the
 * handle with its first breath, so the lock outlives this starter. A starter that has just ended gives
 * back the one above first, so this is asked for more than once. */
static int WkRdLock(const char *name, HANDLE *held)
{
    int tries;
    for (tries = 0; tries < 8; ++tries) {
        SECURITY_ATTRIBUTES inherited;
        HANDLE lock;
        DWORD error;
        if (tries) Sleep(250);
        memset(&inherited, 0, sizeof(inherited));
        inherited.nLength = sizeof(inherited);
        inherited.bInheritHandle = TRUE;
        SetLastError(0);
        lock = CreateMutexA(&inherited, FALSE, WK_RD_LOCK(name));
        error = GetLastError();
        if (lock && error != ERROR_ALREADY_EXISTS) {
            *held = lock;
            return 1;
        }
        if (lock) CloseHandle(lock);
    }
    return 0;
}

static int WkRdLocks(DWORD version)
{
    int sessions = !(version & 0x80000000UL) && (version & 0xff) >= 5;
    HANDLE all;
    return WkRdTurn(sessions ? "Global\\WINWDM-Redist" : "WINWDM-Redist") && WkRdLock("WINWDM-Kit-Setup", &wkRdKit) &&
           (!sessions || WkRdLock("Global\\WINWDM-Kit-Setup-All", &all));
}

/* The Setup of this Windows, run to its end. 0: it could not be started. */
static int WkRdChild(const char *child, const char *folder, const char *switches, DWORD *code)
{
    char command[MAX_PATH + WK_RD_COMMAND + 4], digits[12];
    STARTUPINFOA startup;
    PROCESS_INFORMATION process;
    BOOL ok;
    strcpy(command, "\"");
    strcat(command, child);
    strcat(command, "\" ");
    strcat(command, switches);
    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);
    SetEnvironmentVariableA(WK_RD_VARIABLE, WkRdDigits((unsigned long)wkRdKit, 1, digits));
    if (!CreateProcessA(child, command, NULL, NULL, TRUE, 0, NULL, folder, &startup, &process)) return 0;
    CloseHandle(process.hThread);
    ok = WaitForSingleObject(process.hProcess, INFINITE) == WAIT_OBJECT_0 && GetExitCodeProcess(process.hProcess, code);
    CloseHandle(process.hProcess);
    if (!ok) *code = 1;
    return 1;
}

static int WkRdWriteReport(HANDLE file, const char *text)
{
    DWORD n, size = strlen(text);
    int ok = WriteFile(file, text, size, &n, NULL) && n == size && FlushFileBuffers(file);
    CloseHandle(file);
    return ok;
}

/* -1: the call is not SETUP.EXE /REDIST. */
static int WkRdMain(const char *tail, enum WkSetupMachine machine)
{
    WK_RD_REQUEST request;
    WK_RD_STATE before, now;
    WK_RD_RESULT answer;
    char module[MAX_PATH], folder[MAX_PATH], child[MAX_PATH], windows[MAX_PATH], switches[WK_RD_COMMAND];
    char text[WK_RD_REPORT_SIZE];
    HANDLE report = INVALID_HANDLE_VALUE;
    DWORD version = WK_RD_VERSION(), exitCode = 0;
    const char *edition;
    unsigned build = 0, own = WkRdVersion(wkRdOwn, sizeof(wkRdOwn));
    int parsed = WkRdParse(tail, &request), code;

    if (!parsed) return -1;
    if (parsed < 0) return WK_RD_BAD_CALL;
    wkRdMachine = machine;
#ifdef WK_RD_TEST
    GetEnvironmentVariableA("WK_RD_TEST_KEY", wkRdPrefix, sizeof(wkRdPrefix));
#endif
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    if (request.report[0]) {
        report = CreateFileA(request.report, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_NEW,
                             FILE_ATTRIBUTE_NORMAL, NULL);
        if (report == INVALID_HANDLE_VALUE) return WK_RD_BAD_CALL;
    }
    memset(&before, 0, sizeof(before));
    memset(&answer, 0, sizeof(answer));
    answer.own = wkRdOwn;
    answer.why = "";
    if ((version & 0x800000ffUL) == 0x80000004UL) {
        /* NT 3.1 does not have it; Windows 98 is asked for its build. */
        typedef BOOL (WINAPI *Info)(OSVERSIONINFOA *);
        Info info = (Info)GetProcAddress(GetModuleHandleA("kernel32"), "GetVersionExA");
        OSVERSIONINFOA system;
        system.dwOSVersionInfoSize = sizeof(system);
        if (info && info(&system)) build = system.dwBuildNumber & 0xffff;
#ifdef WK_RD_TEST
        build = WkRdTestNumber("WK_RD_TEST_BUILD");
#endif
    }
    before.system = WkRdSystem(version, build);
    edition = WkSetupFolder(version, machine);
    if (before.system < 0 || (!edition && before.system != WK_RD_LATER)) {
        /* No Setup for this Windows, and no word on what it has. */
        answer.why = "RDC WinWDM has no Setup for this Windows.";
        if (before.system < 0) before.system = WK_RD_LATER;
        code = WkRdNative(&request, &before) && before.system != WK_RD_LATER ? WK_RD_NOTHING : WK_RD_NOT_AVAILABLE;
        now = before;
        goto done;
    }
    now = before;
    if (WkRdNative(&request, &before)) {
        code = WkRdDecide(&request, &before, own, switches, &answer.why);
        goto done;
    }
    if (!request.status && !WkRdMayInstall(version)) {
        code = WK_RD_NOT_ADMIN;
        answer.why = "Only an administrator can install RDC WinWDM.";
        goto done;
    }
    if (!WkRdLocks(version)) {
        code = WK_RD_BUSY;
        answer.why = "Another Setup or Uninstall of RDC WinWDM is running.";
        goto done;
    }
#ifdef WK_RD_TEST
    windows[0] = 0;
    GetEnvironmentVariableA("WK_RD_TEST_WINDOWS", windows, sizeof(windows));
#else
    if (!GetWindowsDirectoryA(windows, sizeof(windows)) || strlen(windows) > MAX_PATH - 32) windows[0] = 0;
#endif
    if (windows[0] && windows[strlen(windows) - 1] == '\\') windows[strlen(windows) - 1] = 0;
    WkRdRead(windows, &before);
    answer.read = 1;
    now = before;
    code = WkRdDecide(&request, &before, own, switches, &answer.why);
    if (code < 0) {
        DWORD length = GetModuleFileNameA(NULL, module, sizeof(module));
        /* A kit of the Program Manager wizard on NT 4.0 stays that wizard's. */
        if (before.system == WK_RD_NT4 && before.wizard) edition = "nt3-4";
        if (!length || length >= sizeof(module) || !WkSetupPaths(module, edition, folder, child, sizeof(child)) ||
            !WkRdThere(child, "")) {
            code = WK_RD_BAD_CALL;
            answer.why = "A file of the package is missing: SETUP.EXE in the folder";
            answer.folder = edition;
        }
    }
    if (request.status) {
        code = WkRdStatus(code);
        goto done;
    }
    if (code < 0) {
        if (!WkRdChild(child, folder, switches, &exitCode)) {
            code = WK_RD_FAILED;
            answer.why = "Setup could not be started.";
        } else {
            answer.ran = 1;
            answer.exitCode = exitCode;
            WkRdRead(windows, &now);
            code = WkRdAfter(&request, &now, own, exitCode, &answer.why);
        }
    }
done:
    if (report != INVALID_HANDLE_VALUE) {
        WkRdReport(text, code, &before, &now, &answer);
        /* One that cannot be written lacks its last line; the exit code stands. */
        WkRdWriteReport(report, text);
    }
    return code;
}

#endif
