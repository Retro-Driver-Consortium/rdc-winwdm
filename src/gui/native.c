/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifdef _WIN32
#ifdef WK_NATIVE_TEST
#include "native_win_fake.h"
#else
#include "kit.h"
#include "wkrt.h"
#endif
#include "nativeparse.h"
#include "nativecollect.h"
#include "nativeadopt.h"

#ifndef FILE_ATTRIBUTE_REPARSE_POINT
#define FILE_ATTRIBUTE_REPARSE_POINT 0x400
#endif
#ifndef BS_PUSHLIKE
#define BS_PUSHLIKE 0x1000
#endif

#define NATIVE_TIMER 1
#define TAB_FIRST 200
#define BTN_REFRESH 205
#define BTN_CLOSE 206
#define BTN_STOP 207
#define SERVICE_COMBO 208
#define BTN_ADOPT 209
#define BTN_RELEASE 210
#define NOT_REGULAR (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)
#define INVALID_ATTRIBUTES ((DWORD)-1)

static struct {
    DWORD (WINAPI *modulePath)(HMODULE, LPSTR, DWORD);
    DWORD (WINAPI *tempPath)(DWORD, LPSTR);
    BOOL (WINAPI *mkdir)(LPCSTR, LPSECURITY_ATTRIBUTES);
    BOOL (WINAPI *rmdir)(LPCSTR);
    HANDLE (WINAPI *first)(LPCSTR, LPWIN32_FIND_DATAA);
    BOOL (WINAPI *next)(HANDLE, LPWIN32_FIND_DATAA);
    BOOL (WINAPI *findClose)(HANDLE);
    void (WINAPI *systemTime)(LPFILETIME);
    BOOL (WINAPI *launch)(LPCSTR, LPSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES,
                         BOOL, DWORD, LPVOID, LPCSTR, LPSTARTUPINFOA, LPPROCESS_INFORMATION);
    DWORD (WINAPI *wait)(HANDLE, DWORD);
    BOOL (WINAPI *exitCode)(HANDLE, LPDWORD);
    BOOL (WINAPI *terminate)(HANDLE, UINT);
    BOOL (WINAPI *read)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
    BOOL (WINAPI *deleteFile)(LPCSTR);
    UINT_PTR (WINAPI *timer)(HWND, UINT_PTR, UINT, TIMERPROC);
    BOOL (WINAPI *killTimer)(HWND, UINT_PTR);
    LRESULT (WINAPI *send)(HWND, UINT, WPARAM, LPARAM);
    HCURSOR (WINAPI *cursor)(HCURSOR);
} api;

static HWND tabs[WK_INFO_VIEWS], refresh, cancel;
static int writeLocked;
static WkInfoSystem systemKind;

static void selectedServiceName(HWND combo, char name[WK_ADOPT_NAME_MAX + 2])
{
    LRESULT index, length;
    name[0] = 0;
    index = api.send(combo, CB_GETCURSEL, 0, 0);
    if (index == CB_ERR) return;
    length = api.send(combo, CB_GETLBTEXTLEN, index, 0);
    if (length < 0 || length > WK_ADOPT_NAME_MAX) return;
    if (api.send(combo, CB_GETLBTEXT, index, (LPARAM)name) == CB_ERR) name[0] = 0;
}

static void lockWriteControls(int locked)
{
    unsigned i;
    writeLocked = locked;
    for (i = 0; i < WK_INFO_VIEWS; ++i) EnableWindow(tabs[i], !locked);
    EnableWindow(refresh, !locked);
    if (locked) EnableWindow(cancel, FALSE);
}

#ifndef WK_NATIVE_TEST
/* Adopt and Release strings. */
static const char serviceLabel[] = "Service name";
static const char adoptLabel[] = "Adopt";
static const char releaseLabel[] = "Release";
static const char adminNote[] = "Administrator rights are required to adopt or release a driver.";
static const char listNote[] = "Could not read the adopted driver list. Choose Refresh to try again.";
static const char actionPending[] = "Running HOSTCTL.EXE...";
/* Approved wording. */
static const char actionSlow[] =
    "\r\nHOSTCTL.EXE is still running. You can close Info; the change finishes on its own.";
static const char actionExit[] = "HOSTCTL.EXE exit code %lu (%s).\r\n";
static const char actionDone[] = "done";
static const char actionFailed[] = "refused or failed";
static const char actionNotApplicable[] = "not applicable";
static const char actionMissingUsbd[] = "USBD.SYS is missing";
static const char actionNoExit[] = "Could not obtain a result from HOSTCTL.EXE.\r\n";

static HWND header, components, edit, closeButton;
static HWND serviceLabelWindow, serviceCombo, adoptButton, releaseButton, adoptNote;
static int administrator;
static WkAdoptList adopted;
static char actionText[2048];
static HCURSOR hourglass;
static HICON appIcon;
static char host[WK_COLLECT_PATH], notice[192], componentText[512];
static char *display;
static size_t displayCapacity;
static WkInfoView view, savedView;
static int ready, collecting;
#endif
static char temp[WK_COLLECT_PATH], reportFormat[11], commandOutput[WK_ADOPT_OUTPUT_CAP];
static char *reportBytes;
static WkInfoReport *report;
static WkInfoParseResult parseResult;
static HANDLE marker = INVALID_HANDLE_VALUE, child;

static int resolve(void)
{
    HMODULE module = GetModuleHandleA("KERNEL32.DLL");
    FARPROC entry;
#define LOAD(member, name) \
    do { \
        if (!module || !(entry = GetProcAddress(module, name))) return 0; \
        memcpy(&api.member, &entry, sizeof(entry)); \
    } while (0)
    LOAD(modulePath, "GetModuleFileNameA");
    LOAD(tempPath, "GetTempPathA");
    LOAD(mkdir, "CreateDirectoryA");
    LOAD(rmdir, "RemoveDirectoryA");
    LOAD(first, "FindFirstFileA");
    LOAD(next, "FindNextFileA");
    LOAD(findClose, "FindClose");
    LOAD(systemTime, "GetSystemTimeAsFileTime");
    LOAD(launch, "CreateProcessA");
    LOAD(wait, "WaitForSingleObject");
    LOAD(exitCode, "GetExitCodeProcess");
    LOAD(terminate, "TerminateProcess");
    LOAD(read, "ReadFile");
    LOAD(deleteFile, "DeleteFileA");
    module = GetModuleHandleA("USER32.DLL");
    LOAD(timer, "SetTimer");
    LOAD(killTimer, "KillTimer");
    LOAD(send, "SendMessageA");
    LOAD(cursor, "SetCursor");
#undef LOAD
    return 1;
}

#ifndef WK_NATIVE_TEST
WkInfoSystem WkInfoSystemVersion(void)
{
    DWORD version = GetVersion();
    int nineX = (version & 0x80000000UL) != 0;
    unsigned major = (unsigned)(version & 255), minor = (unsigned)((version >> 8) & 255);
    unsigned build = (unsigned)((version >> 16) & 0x7fff);
    if (nineX && major == 4 && minor == 10) {
        typedef BOOL (WINAPI *GetVersionExFn)(LPOSVERSIONINFOA);
        GetVersionExFn query = (GetVersionExFn)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "GetVersionExA");
        OSVERSIONINFOA os;
        memset(&os, 0, sizeof(os));
        os.dwOSVersionInfoSize = sizeof(os);
        if (query && query(&os)) build = (unsigned)(os.dwBuildNumber & 0xffff);
    }
    return WkInfoChoose(nineX, major, minor, build);
}
#endif

static int regular(DWORD attrs)
{
    return attrs != INVALID_ATTRIBUTES && !(attrs & NOT_REGULAR);
}

static int directory(DWORD attrs)
{
    return attrs != INVALID_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) &&
           !(attrs & FILE_ATTRIBUTE_REPARSE_POINT);
}

static int absent(DWORD error)
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

static int joinPath(char path[WK_COLLECT_PATH], const char *dir, const char *leaf)
{
    size_t base = strlen(dir), name = strlen(leaf);
    if (!base || base + name + 2 > WK_COLLECT_PATH) return 0;
    memcpy(path, dir, base);
    if (dir[base - 1] != '\\') path[base++] = '\\';
    memcpy(path + base, leaf, name + 1);
    return 1;
}

/* Check the entire listing before deleting any of it. */
static void cleanFolder(const char *folder, HANDLE lock)
{
    char files[16][13], path[WK_COLLECT_PATH];
    WIN32_FIND_DATAA entry;
    unsigned count = 0, i;
    int safe = 0, hasMarker = 0;
    HANDLE listing;
    if (directory(GetFileAttributesA(folder)) && joinPath(path, folder, "*")) {
        listing = api.first(path, &entry);
        if (listing == INVALID_HANDLE_VALUE) safe = GetLastError() == ERROR_FILE_NOT_FOUND;
        else {
            for (;;) {
                if (strcmp(entry.cFileName, ".") && strcmp(entry.cFileName, "..")) {
                    if (!regular(entry.dwFileAttributes) || !WkCollectFileName(entry.cFileName)) break;
                    if (!lstrcmpiA(entry.cFileName, WK_COLLECT_MARKER)) hasMarker = 1;
                    else {
                        if (count == sizeof(files) / sizeof(files[0])) break;
                        strcpy(files[count++], entry.cFileName);
                    }
                }
                if (!api.next(listing, &entry)) {
                    safe = GetLastError() == ERROR_NO_MORE_FILES;
                    break;
                }
            }
            api.findClose(listing);
        }
    }
    /* An unmarked directory may be empty after a crash between creation and
     * opening the marker. Only a held marker authorizes deleting files. */
    safe = safe && (lock != INVALID_HANDLE_VALUE || (!hasMarker && !count));
    if (safe) {
        for (i = 0; i < count && safe; ++i) {
            safe = joinPath(path, folder, files[i]) &&
                   directory(GetFileAttributesA(folder)) && regular(GetFileAttributesA(path)) &&
                   api.deleteFile(path);
        }
    }
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    if (safe && directory(GetFileAttributesA(folder))) {
        if (hasMarker) {
            if (!joinPath(path, folder, WK_COLLECT_MARKER) ||
                !regular(GetFileAttributesA(path)) || !api.deleteFile(path)) return;
        }
        api.rmdir(folder);
    }
}

static int oldEnough(FILETIME now, FILETIME created)
{
    DWORD high, borrow = now.dwLowDateTime < created.dwLowDateTime;
    if (!created.dwHighDateTime && !created.dwLowDateTime) return 0;
    if (now.dwHighDateTime < created.dwHighDateTime ||
        (now.dwHighDateTime == created.dwHighDateTime && borrow)) return 0;
    high = now.dwHighDateTime - created.dwHighDateTime - borrow;
    /* Allow ten minutes, including FAT's timestamp granularity. */
    return high > 1 || (high == 1 && now.dwLowDateTime - created.dwLowDateTime >=
                       1705032704UL); /* 6000000000 - 2^32 */
}

static void sweep(void)
{
    char folder[WK_COLLECT_PATH], path[WK_COLLECT_PATH];
    WIN32_FIND_DATAA entry;
    HANDLE listing;
    FILETIME now;
    if (!joinPath(path, temp, WK_COLLECT_PATTERN)) return;
    listing = api.first(path, &entry);
    if (listing == INVALID_HANDLE_VALUE) return;
    api.systemTime(&now);
    do {
        HANDLE lock = INVALID_HANDLE_VALUE;
        FILETIME created = entry.ftCreationTime;
        DWORD attrs;
        if (!created.dwHighDateTime && !created.dwLowDateTime) created = entry.ftLastWriteTime;
        if (!WkCollectFolderName(entry.cFileName) || !directory(entry.dwFileAttributes) ||
            !oldEnough(now, created)) continue;
        if (!joinPath(folder, temp, entry.cFileName) ||
            !directory(GetFileAttributesA(folder)) || !joinPath(path, folder, WK_COLLECT_MARKER)) continue;
        attrs = GetFileAttributesA(path);
        if (regular(attrs)) {
            lock = CreateFileA(path, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
            if (lock == INVALID_HANDLE_VALUE) continue;
        } else if (attrs != INVALID_ATTRIBUTES || !absent(GetLastError())) continue;
        cleanFolder(folder, lock);
    } while (api.next(listing, &entry));
    api.findClose(listing);
}

static int hostExists(const char *path)
{
    return regular(GetFileAttributesA(path));
}

typedef HLOCAL (WINAPI *FreeLocal)(HLOCAL);

static PSECURITY_DESCRIPTOR folderSecurity(FreeLocal *freeLocal)
{
    typedef HANDLE (WINAPI *CurrentProcess)(void);
    typedef BOOL (WINAPI *OpenToken)(HANDLE, DWORD, PHANDLE);
    typedef BOOL (WINAPI *TokenInfo)(HANDLE, TOKEN_INFORMATION_CLASS, LPVOID, DWORD, LPDWORD);
    typedef BOOL (WINAPI *SidToString)(PSID, LPSTR *);
    typedef BOOL (WINAPI *StringToDescriptor)(LPCSTR, DWORD, PSECURITY_DESCRIPTOR *, LPDWORD);
    static const char prefix[] = "D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;";
    HMODULE advapi, kernel;
    CurrentProcess currentProcess;
    OpenToken openToken;
    TokenInfo tokenInfo;
    SidToString sidToString;
    StringToDescriptor stringToDescriptor;
    HANDLE token;
    DWORD bytes = 0;
    TOKEN_USER *user = NULL;
    LPSTR sid = NULL;
    PSECURITY_DESCRIPTOR descriptor = NULL;
    char sddl[256];

    if (systemKind != WK_INFO_2000 && systemKind != WK_INFO_NT5) return NULL;
    advapi = GetModuleHandleA("ADVAPI32.DLL");
    kernel = GetModuleHandleA("KERNEL32.DLL");
    if (!advapi || !kernel) return NULL;
    currentProcess = (CurrentProcess)GetProcAddress(kernel, "GetCurrentProcess");
    *freeLocal = (FreeLocal)GetProcAddress(kernel, "LocalFree");
    openToken = (OpenToken)GetProcAddress(advapi, "OpenProcessToken");
    tokenInfo = (TokenInfo)GetProcAddress(advapi, "GetTokenInformation");
    sidToString = (SidToString)GetProcAddress(advapi, "ConvertSidToStringSidA");
    stringToDescriptor = (StringToDescriptor)GetProcAddress(
        advapi, "ConvertStringSecurityDescriptorToSecurityDescriptorA");
    if (!currentProcess || !*freeLocal || !openToken || !tokenInfo ||
        !sidToString || !stringToDescriptor) return NULL;
    if (!openToken(currentProcess(), TOKEN_QUERY, &token)) return NULL;

    if (tokenInfo(token, TokenUser, NULL, 0, &bytes) ||
        GetLastError() != ERROR_INSUFFICIENT_BUFFER || !bytes) goto done;
    user = LocalAlloc(LMEM_FIXED, bytes);
    if (!user || !tokenInfo(token, TokenUser, user, bytes, &bytes) ||
        !sidToString(user->User.Sid, &sid)) goto done;
    if (sizeof(prefix) + strlen(sid) + 1 > sizeof(sddl)) goto done;
    /* Protect the DACL from Temp's inherited permissions. The marker and
     * HOSTCTL outputs inherit these ACEs, and the child runs as this user. */
    strcpy(sddl, prefix);
    strcat(sddl, sid);
    strcat(sddl, ")");
    if (!stringToDescriptor(sddl, 1, &descriptor, NULL)) descriptor = NULL;

done:
    if (sid) (*freeLocal)(sid);
    if (user) (*freeLocal)(user);
    CloseHandle(token);
    return descriptor;
}

static WkCollectPath createFolder(const char *path)
{
    SECURITY_ATTRIBUTES security;
    FreeLocal freeLocal = NULL;
    BOOL created;
    DWORD error, attributes;

    security.nLength = sizeof(security);
    security.lpSecurityDescriptor = folderSecurity(&freeLocal);
    security.bInheritHandle = FALSE;
    created = api.mkdir(path, security.lpSecurityDescriptor ? &security : NULL);
    error = created ? 0 : GetLastError();
    if (security.lpSecurityDescriptor) freeLocal(security.lpSecurityDescriptor);
    if (created) return WK_PATH_NEW;
    attributes = GetFileAttributesA(path);
    /* Windows 9x can report access denied for an existing directory. */
    if (attributes != INVALID_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY))
        return WK_PATH_COLLISION;
    return error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS ?
           WK_PATH_COLLISION : WK_PATH_ERROR;
}

static int lockFolder(const char *folder)
{
    SECURITY_ATTRIBUTES security;
    char path[WK_COLLECT_PATH];
    security.nLength = sizeof(security);
    security.lpSecurityDescriptor = NULL;
    /* Inherit the handle so a child that outlives WM_CLOSE still blocks
     * competing startup sweeps until it exits. */
    security.bInheritHandle = TRUE;
    if (!joinPath(path, folder, WK_COLLECT_MARKER)) return 0;
    marker = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, &security,
                         CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (marker == INVALID_HANDLE_VALUE) api.rmdir(folder);
    return marker != INVALID_HANDLE_VALUE;
}

static int destinationAbsent(const char *path)
{
    return GetFileAttributesA(path) == INVALID_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND;
}

static int launch(const char *path, char *command, const char *output)
{
    STARTUPINFOA start;
    PROCESS_INFORMATION process;
    SECURITY_ATTRIBUTES security;
    HANDLE input = INVALID_HANDLE_VALUE, capture = INVALID_HANDLE_VALUE;
    BOOL launched;
    memset(&start, 0, sizeof(start));
    start.cb = sizeof(start);
    start.dwFlags = STARTF_USESHOWWINDOW;
    start.wShowWindow = SW_HIDE;
    if (output) {
        security.nLength = sizeof(security);
        security.lpSecurityDescriptor = NULL;
        security.bInheritHandle = TRUE;
        input = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                            &security, OPEN_EXISTING, 0, NULL);
        if (input == INVALID_HANDLE_VALUE) return 0;
        capture = CreateFileA(output, GENERIC_WRITE, FILE_SHARE_READ, &security,
                              CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
        if (capture == INVALID_HANDLE_VALUE) {
            CloseHandle(input);
            return 0;
        }
        start.dwFlags |= STARTF_USESTDHANDLES;
        start.hStdInput = input;
        start.hStdOutput = start.hStdError = capture;
    }
    launched = api.launch(path, command, NULL, NULL, TRUE, DETACHED_PROCESS, NULL, NULL,
                          &start, &process);
    if (output) {
        CloseHandle(capture);
        CloseHandle(input);
    }
    if (!launched) return 0;
    child = process.hProcess;
    CloseHandle(process.hThread);
    return 1;
}

static WkCollectWait waitChild(unsigned long ms)
{
    DWORD state = api.wait(child, ms);
    if (state == WAIT_OBJECT_0) return WK_WAIT_EXITED;
    return state == WAIT_TIMEOUT ? WK_WAIT_PENDING : WK_WAIT_FAILED;
}

static int exitCode(unsigned long *code)
{
    DWORD value;
    if (!api.exitCode(child, &value)) return 0;
    *code = value;
    return 1;
}

static void terminate(void)
{
    api.terminate(child, 1);
}

static void *allocate(size_t bytes)
{
    return LocalAlloc(LMEM_FIXED, bytes);
}

static void release(void *memory)
{
    LocalFree(memory);
}

static int readReport(const char *path)
{
    size_t used = 0;
    DWORD got, bytesLeft;
    char *bytes;
    HANDLE file, found;
    WIN32_FIND_DATAA info;
    WkInfoReport *parsed;
    if (!regular(GetFileAttributesA(path))) return 0;
    file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    /* Check the size with the read handle held, before asking ReadFile for
     * any bytes. A full-size valid report needs no extra read past the cap. */
    found = api.first(path, &info);
    if (found == INVALID_HANDLE_VALUE) {
        CloseHandle(file);
        return 0;
    }
    api.findClose(found);
    if (!regular(info.dwFileAttributes) || info.nFileSizeHigh || info.nFileSizeLow > WK_INFO_REPORT_CAP) {
        CloseHandle(file);
        parseResult = WK_INFO_INVALID;
        return 1;
    }
    bytesLeft = info.nFileSizeLow;
    bytes = allocate(bytesLeft ? bytesLeft : 1);
    if (!bytes) {
        CloseHandle(file);
        return 0;
    }
    while (bytesLeft) {
        if (!api.read(file, bytes + used, bytesLeft, &got, NULL) || !got) {
            CloseHandle(file);
            release(bytes);
            return 0;
        }
        used += got;
        bytesLeft -= got;
    }
    CloseHandle(file);
    parseResult = WkInfoParse(bytes, used, allocate, &parsed, reportFormat);
    if (parseResult == WK_INFO_VALID) {
        WkInfoRelease(report, release);
        if (reportBytes) release(reportBytes);
        reportBytes = bytes;
        report = parsed;
    } else release(bytes);
    return 1;
}

static int readOutput(const char *path)
{
    HANDLE file;
    DWORD got, used = 0;
    int ok = 1;
    *commandOutput = 0;
    if (!regular(GetFileAttributesA(path))) return 0;
    file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    while (used < sizeof(commandOutput) - 1) {
        if (!api.read(file, commandOutput + used, sizeof(commandOutput) - 1 - used, &got, NULL)) {
            ok = 0;
            break;
        }
        if (!got) break;
        used += got;
    }
    commandOutput[ok ? used : 0] = 0;
    CloseHandle(file);
    return ok;
}

static void closeProcess(void)
{
    CloseHandle(child);
    child = NULL;
}

static void finishFolder(const char *folder, int remove)
{
    if (remove) cleanFolder(folder, marker);
    else if (marker != INVALID_HANDLE_VALUE) CloseHandle(marker);
    marker = INVALID_HANDLE_VALUE;
}

static const WkCollectOps collectorOps = {
    hostExists, createFolder, lockFolder, destinationAbsent, launch,
    waitChild, exitCode, terminate, readReport, readOutput, closeProcess, finishFolder
};
static WkCollector run = {&collectorOps, {0}, {0}, 0, 0, 0, WK_COLLECT_IDLE, WK_COMMAND_REPORT};

#ifndef WK_NATIVE_TEST
static int isAdministrator(void)
{
    typedef BOOL (WINAPI *AllocSid)(PSID_IDENTIFIER_AUTHORITY, BYTE, DWORD, DWORD,
                                    DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, PSID *);
    typedef PVOID (WINAPI *ReleaseSid)(PSID);
    typedef BOOL (WINAPI *CheckMembership)(HANDLE, PSID, PBOOL);
    HMODULE module = GetModuleHandleA("ADVAPI32.DLL");
    SID_IDENTIFIER_AUTHORITY nt = SECURITY_NT_AUTHORITY;
    AllocSid allocSid;
    ReleaseSid freeSid;
    CheckMembership check;
    PSID sid;
    BOOL member = FALSE, checked;
    if (!module) return 0;
    allocSid = (AllocSid)GetProcAddress(module, "AllocateAndInitializeSid");
    freeSid = (ReleaseSid)GetProcAddress(module, "FreeSid");
    check = (CheckMembership)GetProcAddress(module, "CheckTokenMembership");
    if (!allocSid || !freeSid || !check ||
        !allocSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                  0, 0, 0, 0, 0, 0, &sid)) return 0;
    checked = check(NULL, sid, &member);
    freeSid(sid);
    return checked && member;
}

static void serviceName(char name[WK_ADOPT_NAME_MAX + 2])
{
    name[0] = 0;
    api.send(serviceCombo, WM_GETTEXT, WK_ADOPT_NAME_MAX + 2, (LPARAM)name);
}

static WkAdoptButtons adoptionButtons(const char *name)
{
    return WkAdoptButtonState(systemKind, administrator, collecting, &adopted, name);
}

static void enableAdoption(const char *name)
{
    WkAdoptButtons state = adoptionButtons(name);
    EnableWindow(serviceCombo, administrator && !collecting);
    EnableWindow(adoptButton, state == WK_ADOPT_ENABLE);
    EnableWindow(releaseButton, state == WK_RELEASE_ENABLE);
}

static void updateServices(void)
{
    char selected[WK_ADOPT_NAME_MAX + 2];
    const char *name;
    serviceName(selected);
    api.send(serviceCombo, CB_RESETCONTENT, 0, 0);
    if (adopted.readable) {
        for (name = adopted.names; *name; name += strlen(name) + 1) {
            if (api.send(serviceCombo, CB_ADDSTRING, 0, (LPARAM)name) < 0) {
                api.send(serviceCombo, CB_RESETCONTENT, 0, 0);
                adopted.readable = 0;
                break;
            }
        }
    }
    SetWindowTextA(serviceCombo, selected);
}

static void failure(const char *reason)
{
    wsprintfA(notice, "RDC WinWDM could not collect its state (%s).", reason);
}

static void reportFailure(const char *reason)
{
    wsprintfA(notice, "RDC WinWDM could not collect its state (%s, HOSTCTL.EXE exit code %lu).",
              reason, run.exitCode);
}

static void layout(HWND w)
{
    RECT client, words;
    HDC dc;
    HFONT saved;
    int width, bottom, x = 12, y, i;
    GetClientRect(w, &client);
    width = client.right - 24;
    bottom = client.bottom - 32;
    SetRect(&words, 0, 0, width, 0);
    dc = GetDC(components);
    saved = (HFONT)SelectObject(dc, GetStockObject(SYSTEM_FONT));
    DrawTextA(dc, componentText, -1, &words, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, saved);
    ReleaseDC(components, dc);
    MoveWindow(header, 52, 12, client.right - 64, 25, TRUE);
    MoveWindow(components, 12, 43, width, words.bottom + 2, TRUE);
    y = 49 + words.bottom;
    for (i = 0; i < WK_INFO_VIEWS; ++i) {
        int right = 12 + width * (i + 1) / WK_INFO_VIEWS;
        MoveWindow(tabs[i], x, y, right - x, 23, TRUE);
        x = right;
    }
    if (serviceCombo && view == WK_INFO_DRIVERS) {
        MoveWindow(serviceLabelWindow, 12, y + 31, 100, 20, TRUE);
        MoveWindow(serviceCombo, 114, y + 27, width - 264, 150, TRUE);
        MoveWindow(adoptButton, client.right - 168, y + 27, 74, 23, TRUE);
        MoveWindow(releaseButton, client.right - 90, y + 27, 78, 23, TRUE);
        MoveWindow(adoptNote, 12, y + 53, width, 20, TRUE);
        y += 48;
    }
    MoveWindow(edit, 12, y + 27, width, bottom - y > 33 ? bottom - y - 33 : 1, TRUE);
    MoveWindow(refresh, client.right - 174, bottom, 76, 23, TRUE);
    MoveWindow(closeButton, client.right - 90, bottom, 78, 23, TRUE);
    MoveWindow(cancel, client.right - 258, bottom, 76, 23, TRUE);
}

static void render(HWND w)
{
    if (serviceCombo) {
        int visible = view == WK_INFO_DRIVERS ? SW_SHOW : SW_HIDE;
        char name[WK_ADOPT_NAME_MAX + 2];
        serviceName(name);
        enableAdoption(name);
        SetWindowTextA(adoptNote, !administrator ? adminNote :
                       !collecting && !adopted.readable ? listNote : "");
        ShowWindow(serviceLabelWindow, visible);
        ShowWindow(serviceCombo, visible);
        ShowWindow(adoptButton, visible);
        ShowWindow(releaseButton, visible);
        ShowWindow(adoptNote, visible);
    }
    WkInfoComponents(report, systemKind, componentText, sizeof(componentText));
    SetWindowTextA(components, componentText);
    layout(w);
    if (view == WK_INFO_DRIVERS && *actionText) SetWindowTextA(edit, actionText);
    else if (collecting) SetWindowTextA(edit, "Collecting...");
    else if (*notice) SetWindowTextA(edit, notice);
    else if (display && report) {
        WkInfoRender(report, systemKind, view, display, displayCapacity);
        SetWindowTextA(edit, display);
    } else SetWindowTextA(edit, "");
    if (ready) api.send(tabs[view], BM_SETCHECK, BST_CHECKED, 0);
}

static void finishRun(HWND w)
{
    int wasWrite = writeLocked;
    HWND focus;
    collecting = 0;
    api.killTimer(w, NATIVE_TIMER);
    if (wasWrite) lockWriteControls(0);
    else {
        EnableWindow(refresh, TRUE);
        if (GetFocus() == cancel) SetFocus(refresh);
    }
    ShowWindow(cancel, SW_HIDE);
    api.cursor(LoadCursorA(NULL, IDC_ARROW));
    render(w);
    /* Windows may leave no focus after the disabled control is re-enabled: give it back. */
    focus = GetFocus();
    if (!focus || focus == w || focus == cancel || !IsWindowEnabled(focus))
        SetFocus(wasWrite && view == WK_INFO_DRIVERS && serviceCombo && IsWindowEnabled(serviceCombo)
                 ? serviceCombo : refresh);
}

static void reportComplete(WkCollectResult result)
{
    switch (result) {
    case WK_COLLECT_CANCELLED:
        if (view != savedView) {
            api.send(tabs[view], BM_SETCHECK, BST_UNCHECKED, 0);
            view = savedView;
        }
        break;
    case WK_COLLECT_OK:
        if (parseResult == WK_INFO_VALID) *notice = 0;
        else if (parseResult == WK_INFO_UNSUPPORTED)
            wsprintfA(notice, "This Info does not know report format %s. Save the report with HOSTCTL log collect.", reportFormat);
        else if (parseResult == WK_INFO_NO_MEMORY) reportFailure("out of memory");
        else reportFailure("invalid report");
        break;
    case WK_COLLECT_TIMEOUT_ERROR: failure("collection timed out"); break;
    case WK_COLLECT_MISSING: failure("HOSTCTL.EXE is missing"); break;
    case WK_COLLECT_FOLDER_ERROR: failure("could not prepare the temporary report folder"); break;
    case WK_COLLECT_LAUNCH_ERROR: failure("could not start HOSTCTL.EXE"); break;
    case WK_COLLECT_WAIT_ERROR: failure("could not wait for HOSTCTL.EXE"); break;
    case WK_COLLECT_READ_ERROR: reportFailure("could not read the report"); break;
    case WK_COLLECT_EXIT_ERROR:
        if (run.hasExitCode) wsprintfA(notice, "RDC WinWDM could not collect its state (HOSTCTL.EXE exit code %lu).", run.exitCode);
        else failure("could not read the HOSTCTL.EXE exit code");
        break;
    default: break;
    }
}

static void showActionResult(void)
{
    static const char *const meanings[] = {
        actionDone, actionFailed, actionNotApplicable, actionMissingUsbd
    };
    const char *p;
    char *out;
    int lines = 0;
    WkAdoptResult result = WkAdoptClassify(run.exitCode);
    if (run.hasExitCode) wsprintfA(actionText, actionExit, run.exitCode, meanings[result]);
    else strcpy(actionText, actionNoExit);
    out = actionText + strlen(actionText);
    for (p = commandOutput; *p && lines < 8 && (size_t)(out - actionText) + 2 < sizeof(actionText); ++p) {
        if (*p == '\r') continue;
        if (*p == '\n') {
            *out++ = '\r';
            ++lines;
        }
        if ((unsigned char)*p >= ' ' || *p == '\n' || *p == '\t') *out++ = *p;
    }
    *out = 0;
}

static void startInUse(HWND w)
{
    WkCollectResult result;
    adopted.readable = 0;
    *commandOutput = 0;
    result = WkCollectStartCommand(&run, host, temp, GetTickCount(), WK_COMMAND_INUSE, "");
    if (result == WK_COLLECT_RUNNING) render(w);
    else {
        updateServices();
        finishRun(w);
    }
}

static void complete(HWND w, WkCollectResult result)
{
    switch (run.command) {
    case WK_COMMAND_REPORT:
        reportComplete(result);
        if (serviceCombo && result != WK_COLLECT_CANCELLED) {
            startInUse(w);
            return;
        }
        break;
    case WK_COMMAND_INUSE:
        adopted.readable = 0;
        if (result == WK_COLLECT_OK) WkAdoptInUse(&adopted, run.exitCode, commandOutput);
        updateServices();
        break;
    case WK_COMMAND_ADOPT:
    case WK_COMMAND_RELEASE:
        if (view != WK_INFO_DRIVERS) {
            api.send(tabs[view], BM_SETCHECK, BST_UNCHECKED, 0);
            view = WK_INFO_DRIVERS;
        }
        showActionResult();
        startInUse(w);
        return;
    }
    finishRun(w);
}

static void actOnDriver(HWND w, WkCollectCommand action)
{
    char name[WK_ADOPT_NAME_MAX + 2];
    WkCollectResult result;
    HWND button = action == WK_COMMAND_ADOPT ? adoptButton : releaseButton;
    if (!serviceCombo || view != WK_INFO_DRIVERS || collecting ||
        !button || !IsWindowEnabled(button)) return;
    serviceName(name);
    if (adoptionButtons(name) != (action == WK_COMMAND_ADOPT ? WK_ADOPT_ENABLE : WK_RELEASE_ENABLE))
        return;
    *commandOutput = 0;
    if (!api.timer(w, NATIVE_TIMER, 100, NULL)) {
        strcpy(actionText, actionNoExit);
        render(w);
        return;
    }
    collecting = 1;
    lockWriteControls(1);
    ShowWindow(cancel, SW_HIDE);
    strcpy(actionText, actionPending);
    result = WkCollectStartCommand(&run, host, temp, GetTickCount(), action, name);
    if (result == WK_COLLECT_RUNNING) {
        render(w);
        api.cursor(hourglass);
    } else complete(w, result);
}

static void collect(HWND w)
{
    WkCollectResult result;
    if (collecting) return;
    *actionText = 0;
    if (!ready || !display) {
        failure(!ready ? "required Windows functions are unavailable" : "out of memory");
        render(w);
        return;
    }
    if (!api.timer(w, NATIVE_TIMER, 100, NULL)) {
        failure("could not start the collection timer");
        render(w);
        return;
    }
    savedView = view;
    collecting = 1;
    EnableWindow(cancel, TRUE);
    ShowWindow(cancel, SW_SHOW);
    if (GetFocus() == refresh || !GetFocus()) SetFocus(cancel);
    EnableWindow(refresh, FALSE);
    result = WkCollectStart(&run, host, temp, GetTickCount());
    if (result != WK_COLLECT_RUNNING) {
        complete(w, result);
        return;
    }
    render(w);
    api.cursor(hourglass);
}

static int createAdoption(HWND w, HINSTANCE instance)
{
    DWORD style = WS_CHILD | WS_TABSTOP | WS_DISABLED;
    administrator = isAdministrator();
    serviceLabelWindow = CreateWindowA("STATIC", serviceLabel, WS_CHILD | WS_GROUP,
                                      0, 0, 0, 0, w, NULL, instance, NULL);
    serviceCombo = CreateWindowA("COMBOBOX", "", style | CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL,
                                 0, 0, 0, 0, w, (HMENU)SERVICE_COMBO, instance, NULL);
    adoptButton = CreateWindowA("BUTTON", adoptLabel, style, 0, 0, 0, 0,
                                w, (HMENU)BTN_ADOPT, instance, NULL);
    releaseButton = CreateWindowA("BUTTON", releaseLabel, style, 0, 0, 0, 0,
                                  w, (HMENU)BTN_RELEASE, instance, NULL);
    adoptNote = CreateWindowA("STATIC", "", WS_CHILD | SS_NOPREFIX,
                              0, 0, 0, 0, w, NULL, instance, NULL);
    if (!serviceLabelWindow || !serviceCombo || !adoptButton || !releaseButton || !adoptNote)
        return 0;
    api.send(serviceCombo, CB_LIMITTEXT, WK_ADOPT_NAME_MAX + 1, 0);
    return 1;
}

static int create(HWND w, HINSTANCE instance, HFONT titleFont)
{
    static const char *const labels[WK_INFO_VIEWS] = {"Summary", "Drivers", "KMDF", "Logs"};
    DWORD length;
    unsigned i;
    char *leaf;
    ready = resolve();
    appIcon = LoadIconA(instance, MAKEINTRESOURCE(1));
    hourglass = LoadCursorA(NULL, IDC_WAIT);
    header = CreateWindowA("STATIC", "RDC WinWDM on this system",
                           WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, w, NULL, instance, NULL);
    components = CreateWindowA("STATIC", "", WS_CHILD | WS_VISIBLE | SS_NOPREFIX,
                               0, 0, 0, 0, w, NULL, instance, NULL);
    for (i = 0; i < WK_INFO_VIEWS; ++i) {
        tabs[i] = CreateWindowA("BUTTON", labels[i],
                               WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE |
                               (i == 0 ? WS_GROUP | WS_TABSTOP : 0),
                               0, 0, 0, 0, w, (HMENU)(TAB_FIRST + i), instance, NULL);
        if (!tabs[i]) return 0;
    }
    if (ready && WkAdoptSystem(systemKind) && !createAdoption(w, instance)) return 0;
    edit = CreateWindowA("EDIT", "", WS_CHILD | WS_VISIBLE | WS_GROUP | WS_TABSTOP |
                         WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                         0, 0, 0, 0, w, NULL, instance, NULL);
    refresh = CreateWindowA("BUTTON", "&Refresh", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                            0, 0, 0, 0, w, (HMENU)BTN_REFRESH, instance, NULL);
    closeButton = CreateWindowA("BUTTON", "&Close", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                0, 0, 0, 0, w, (HMENU)BTN_CLOSE, instance, NULL);
    cancel = CreateWindowA("BUTTON", "&Cancel", WS_CHILD | WS_TABSTOP,
                           0, 0, 0, 0, w, (HMENU)BTN_STOP, instance, NULL);
    if (!header || !components || !edit || !refresh || !closeButton || !cancel) return 0;
    if (ready) {
        api.send(header, WM_SETFONT, (WPARAM)titleFont, FALSE);
        api.send(edit, WM_SETFONT, (WPARAM)GetStockObject(ANSI_FIXED_FONT), FALSE);
        api.send(edit, EM_LIMITTEXT, WkInfoNineX(systemKind) ? WK_INFO_9X_CAP : WK_INFO_FULL_CAP, 0);
        length = api.modulePath(NULL, host, sizeof(host));
        leaf = length && length < sizeof(host) ? strrchr(host, '\\') : NULL;
        if (leaf && (size_t)(leaf + 1 - host) + sizeof("HOSTCTL.EXE") <= sizeof(host))
            strcpy(leaf + 1, "HOSTCTL.EXE");
        else *host = 0;
        length = api.tempPath(sizeof(temp), temp);
        if (!length || length > sizeof(temp) - WK_COLLECT_SUFFIX_CAP)
            *temp = 0;
        sweep();
        displayCapacity = WkInfoNineX(systemKind) ? 3UL * WK_INFO_9X_CAP : WK_INFO_FULL_CAP;
        display = allocate(displayCapacity);
    }
    SetFocus(refresh);
    collect(w);
    return 1;
}

/* The window's own background behind the texts, in the system's colours: a
 * program of subsystem 3.10 gets white for them. GetSysColorBrush is not on
 * NT 3.1, whose loader takes this image too. */
static HBRUSH face;

static LRESULT faceText(HDC dc)
{
    if (!face) face = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));
    if (!face) return 0;
    SetTextColor(dc, GetSysColor(COLOR_BTNTEXT));
    SetBkMode(dc, TRANSPARENT);
    return (LRESULT)face;
}

LRESULT WkNativeInfo(HWND w, UINT msg, WPARAM wp, LPARAM lp, HINSTANCE instance,
                     HFONT titleFont, WkInfoSystem system)
{
    switch (msg) {
    case WM_CREATE:
        systemKind = system;
        return create(w, instance, titleFont) ? 0 : -1;
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED && cancel) layout(w);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(w, &paint);
        if (appIcon) DrawIcon(dc, 12, 6, appIcon);
        EndPaint(w, &paint);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
        /* The read-only report asks with this message too and keeps its own. */
        if ((HWND)lp != edit && faceText((HDC)wp)) return (LRESULT)face;
        break;
    case WM_SYSCOLORCHANGE:
        if (face) DeleteObject(face);
        face = NULL;
        InvalidateRect(w, NULL, TRUE);
        InvalidateRect(header, NULL, TRUE);
        InvalidateRect(components, NULL, TRUE);
        if (serviceLabelWindow) InvalidateRect(serviceLabelWindow, NULL, TRUE);
        if (adoptNote) InvalidateRect(adoptNote, NULL, TRUE);
        break;
    case WM_SETCURSOR:
        if (collecting && LOWORD(lp) == HTCLIENT) {
            api.cursor(hourglass);
            return TRUE;
        }
        break;
    case WM_COMMAND:
        if (LOWORD(wp) == SERVICE_COMBO && serviceCombo) {
            char name[WK_ADOPT_NAME_MAX + 2];
            if (HIWORD(wp) == CBN_SELCHANGE) {
                selectedServiceName(serviceCombo, name);
                enableAdoption(name);
            } else if (HIWORD(wp) == CBN_EDITCHANGE) {
                serviceName(name);
                enableAdoption(name);
            }
            return 0;
        }
        if (HIWORD(wp) != BN_CLICKED) break;
        if (LOWORD(wp) >= TAB_FIRST && LOWORD(wp) < TAB_FIRST + WK_INFO_VIEWS) {
            WkInfoView nextView = (WkInfoView)(LOWORD(wp) - TAB_FIRST);
            if (writeLocked) return 0;
            if (ready) api.send(tabs[view], BM_SETCHECK, BST_UNCHECKED, 0);
            if (nextView != view) *actionText = 0;
            view = nextView;
            render(w);
        } else if (LOWORD(wp) == BTN_REFRESH) collect(w);
        else if (LOWORD(wp) == BTN_ADOPT) actOnDriver(w, WK_COMMAND_ADOPT);
        else if (LOWORD(wp) == BTN_RELEASE) actOnDriver(w, WK_COMMAND_RELEASE);
        else if (LOWORD(wp) == BTN_STOP && collecting && !writeLocked) {
            WkCollectCancel(&run);
            EnableWindow(cancel, FALSE);
        } else if (LOWORD(wp) == BTN_CLOSE) PostMessageA(w, WM_CLOSE, 0, 0);
        return 0;
    case WM_TIMER:
        if (wp == NATIVE_TIMER && collecting) {
            DWORD ticks = GetTickCount();
            WkCollectResult result = WkCollectPoll(&run, ticks);
            if (result != WK_COLLECT_RUNNING) complete(w, result);
            else if (WkCollectWriteHint(&run, ticks) && !strcmp(actionText, actionPending)) {
                strcat(actionText, actionSlow);
                SetWindowTextA(edit, actionText);
            }
        }
        return 0;
    case WM_CLOSE:
        if (collecting) {
            api.killTimer(w, NATIVE_TIMER);
            WkCollectClose(&run);
            collecting = 0;
        }
        DestroyWindow(w);
        return 0;
    case WM_DESTROY:
        WkInfoRelease(report, release);
        if (reportBytes) release(reportBytes);
        if (display) release(display);
        if (face) DeleteObject(face);
        face = NULL;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(w, msg, wp, lp);
}
#endif
#endif
