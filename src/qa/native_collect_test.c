/* Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "native_win_fake.h"
#define _WIN32
#define WK_NATIVE_TEST
#include "../gui/native.c"

enum { MARK = 1, PROC, THREAD, REPORT, ROOT_LIST, FILE_LIST, REPORT_LIST, NULL_INPUT,
       CURRENT_PROCESS, TOKEN, USER_SID, COMBO };
#define HAND(n) ((HANDLE)(intptr_t)(n))

static const char hostPath[] = "C:\\Program Files\\RDC WinWDM\\HOSTCTL.EXE";
static const char tempPath[] = "C:\\Documents and Settings\\A User\\Temp\\";
static const char validReport[] = "RDC WinWDM diagnostic report\r\nFormat=1\r\n"
    "[Event log rings]\r\n[Install/config snapshot]\r\n";
static const char *payload;
static char folder[WK_COLLECT_PATH], sequence[80];
static DWORD error, exitStatus;
static unsigned collisions, attempts, cursor, reads, polls, closed;
static size_t payloadBytes;
static int present, hasHost, hasMarker, parentLock, childLock, hasReport, sibling, extra;
static int active, exited, stopOnWait, failLaunch, failRead, oldFolder, linkFolder, linkFile;
static int failWait, failExit, appeared, deniedDirectory;
static const char *missingApi;
static unsigned lookups, securityLookups, securedFolders;
static enum { ACL_OK, ACL_OPEN_FAIL, ACL_SIZE_FAIL, ACL_INFO_FAIL, ACL_SID_FAIL,
              ACL_DESCRIPTOR_FAIL } aclResult;
static int tokenOpen;
static void *tokenUser, *sidText, *folderDescriptor;
static const char *expectedCommand;
static int inputOpen, outputOpen;

enum { UI_TAB_FIRST = 1, UI_REFRESH = UI_TAB_FIRST + WK_INFO_VIEWS, UI_CANCEL };
static BOOL enabled[UI_CANCEL + 1];

static BOOL EnableWindow(HWND window, BOOL enable)
{
    unsigned id = (unsigned)(intptr_t)window;
    BOOL wasDisabled;
    assert(id >= UI_TAB_FIRST && id <= UI_CANCEL);
    wasDisabled = !enabled[id];
    enabled[id] = enable;
    return wasDisabled;
}

static DWORD GetLastError(void) { return error; }

static HMODULE GetModuleHandleA(LPCSTR module)
{
    if (!strcmp(module, "KERNEL32.DLL")) return HAND(1);
    if (!strcmp(module, "USER32.DLL")) return HAND(2);
    assert(!strcmp(module, "ADVAPI32.DLL"));
    return HAND(3);
}

static HANDLE fakeCurrentProcess(void) { return HAND(CURRENT_PROCESS); }

static BOOL fakeOpenToken(HANDLE process, DWORD access, PHANDLE token)
{
    assert(process == HAND(CURRENT_PROCESS) && access == TOKEN_QUERY && !tokenOpen);
    if (aclResult == ACL_OPEN_FAIL) return FALSE;
    tokenOpen = 1;
    *token = HAND(TOKEN);
    return TRUE;
}

static BOOL fakeTokenInfo(HANDLE token, TOKEN_INFORMATION_CLASS kind, LPVOID out,
                          DWORD size, LPDWORD bytes)
{
    assert(token == HAND(TOKEN) && tokenOpen && kind == TokenUser);
    if (!out) {
        assert(!size && !tokenUser);
        if (aclResult == ACL_SIZE_FAIL) {
            error = ERROR_ACCESS_DENIED;
        } else {
            *bytes = sizeof(TOKEN_USER);
            error = ERROR_INSUFFICIENT_BUFFER;
        }
        return FALSE;
    }
    assert(size == sizeof(TOKEN_USER) && !tokenUser);
    tokenUser = out;
    if (aclResult == ACL_INFO_FAIL) return FALSE;
    ((TOKEN_USER *)out)->User.Sid = HAND(USER_SID);
    return TRUE;
}

static BOOL fakeSidToString(PSID sid, LPSTR *text)
{
    static const char user[] = "S-1-5-21-123-456-789-1001";
    assert(sid == HAND(USER_SID) && tokenOpen && tokenUser && !sidText);
    if (aclResult == ACL_SID_FAIL) return FALSE;
    sidText = malloc(sizeof(user));
    assert(sidText);
    memcpy(sidText, user, sizeof(user));
    *text = sidText;
    return TRUE;
}

static BOOL fakeStringToDescriptor(LPCSTR sddl, DWORD revision,
                                   PSECURITY_DESCRIPTOR *descriptor, LPDWORD size)
{
    assert(!strcmp(sddl, "D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;S-1-5-21-123-456-789-1001)"));
    assert(revision == 1 && !size && sidText && !folderDescriptor);
    if (aclResult == ACL_DESCRIPTOR_FAIL) return FALSE;
    folderDescriptor = malloc(1);
    assert(folderDescriptor);
    *descriptor = folderDescriptor;
    return TRUE;
}

static void unusedProc(void) {}

static FARPROC GetProcAddress(HMODULE module, LPCSTR name)
{
    static const struct {
        const char *name;
        FARPROC entry;
        int module;
    } securityApis[] = {
        { "GetCurrentProcess", (FARPROC)fakeCurrentProcess, 1 },
        { "LocalFree", (FARPROC)LocalFree, 1 },
        { "OpenProcessToken", (FARPROC)fakeOpenToken, 3 },
        { "GetTokenInformation", (FARPROC)fakeTokenInfo, 3 },
        { "ConvertSidToStringSidA", (FARPROC)fakeSidToString, 3 },
        { "ConvertStringSecurityDescriptorToSecurityDescriptorA", (FARPROC)fakeStringToDescriptor, 3 }
    };
    size_t i;
    for (i = 0; i < sizeof(securityApis) / sizeof(securityApis[0]); ++i) {
        if (!strcmp(name, securityApis[i].name)) {
            assert(module == HAND(securityApis[i].module));
            ++securityLookups;
            return missingApi && !strcmp(name, missingApi) ? NULL : securityApis[i].entry;
        }
    }
    assert(module == HAND(lookups < 14 ? 1 : 2));
    ++lookups;
    return missingApi && !strcmp(name, missingApi) ? NULL : unusedProc;
}

static const char *leafOf(const char *path)
{
    const char *leaf = strrchr(path, '\\');
    return leaf ? leaf + 1 : path;
}

static DWORD GetFileAttributesA(LPCSTR path)
{
    const char *leaf = leafOf(path);
    if (hasHost && !strcmp(path, hostPath)) return FILE_ATTRIBUTE_NORMAL;
    if ((present || deniedDirectory) && !strcmp(path, folder))
        return FILE_ATTRIBUTE_DIRECTORY | (linkFolder ? FILE_ATTRIBUTE_REPARSE_POINT : 0);
    if (present && !strncmp(path, folder, strlen(folder)) && path[strlen(folder)] == '\\') {
        if ((!strcmp(leaf, WK_COLLECT_REPORT) && (hasReport || appeared)) ||
            (!strcmp(leaf, WK_COLLECT_MARKER) && hasMarker) ||
            (!strcmp(leaf, "W123abcd.TMP") && sibling))
            return FILE_ATTRIBUTE_NORMAL |
                   (linkFile && !strcmp(leaf, WK_COLLECT_REPORT) ? FILE_ATTRIBUTE_REPARSE_POINT : 0);
    }
    error = ERROR_FILE_NOT_FOUND;
    return INVALID_ATTRIBUTES;
}

static HANDLE CreateFileA(LPCSTR path, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security,
                          DWORD action, DWORD attributes, HANDLE templateFile)
{
    const char *leaf = leafOf(path);
    assert(!templateFile);
    if (!strcmp(path, "NUL")) {
        assert(!inputOpen && access == GENERIC_READ && share == (FILE_SHARE_READ | FILE_SHARE_WRITE));
        assert(action == OPEN_EXISTING && security && security->bInheritHandle);
        inputOpen = 1;
        return HAND(NULL_INPUT);
    }
    assert(present && !strncmp(path, folder, strlen(folder)));
    if (!strcmp(leaf, WK_COLLECT_MARKER)) {
        assert(!share);
        if (action == CREATE_NEW) {
            assert(!parentLock && !childLock && !hasMarker);
            assert(attributes == FILE_ATTRIBUTE_NORMAL);
            assert(access == (GENERIC_READ | GENERIC_WRITE));
            assert(security && security->bInheritHandle && !security->lpSecurityDescriptor);
            hasMarker = 1;
        } else {
            assert(action == OPEN_EXISTING && access == GENERIC_READ && !security);
            if (!hasMarker || parentLock || childLock) return INVALID_HANDLE_VALUE;
        }
        parentLock = 1;
        return HAND(MARK);
    }
    assert(!strcmp(leaf, WK_COLLECT_REPORT));
    if (action == CREATE_NEW) {
        assert(inputOpen && !outputOpen && !hasReport && parentLock);
        assert(access == GENERIC_WRITE && share == FILE_SHARE_READ);
        assert(security && security->bInheritHandle && attributes == FILE_ATTRIBUTE_NORMAL);
        hasReport = outputOpen = 1;
    } else {
        assert(exited && access == GENERIC_READ && share == FILE_SHARE_READ);
        assert(action == OPEN_EXISTING && !security);
        outputOpen = hasReport;
    }
    return hasReport ? HAND(REPORT) : INVALID_HANDLE_VALUE;
}

static BOOL CloseHandle(HANDLE file)
{
    if (file == HAND(MARK)) {
        assert(parentLock);
        parentLock = 0;
    } else if (file == HAND(THREAD)) strcat(sequence, "thread ");
    else if (file == HAND(PROC)) {
        ++closed;
        strcat(sequence, "process ");
    } else if (file == HAND(TOKEN)) {
        assert(tokenOpen && !sidText && !tokenUser);
        tokenOpen = 0;
    } else if (file == HAND(NULL_INPUT)) {
        assert(inputOpen);
        inputOpen = 0;
    } else {
        assert(file == HAND(REPORT) && outputOpen);
        outputOpen = 0;
    }
    return TRUE;
}

static void *LocalAlloc(UINT flags, size_t bytes)
{
    assert(flags == LMEM_FIXED);
    return malloc(bytes);
}

static HLOCAL LocalFree(HLOCAL memory)
{
    if (memory == tokenUser) tokenUser = NULL;
    if (memory == sidText) sidText = NULL;
    if (memory == folderDescriptor) {
        folderDescriptor = NULL;
        error = ERROR_ACCESS_DENIED; /* The caller must preserve the mkdir error. */
    }
    free(memory);
    return NULL;
}

static BOOL fakeMkdir(LPCSTR path, LPSECURITY_ATTRIBUTES security)
{
    assert(!strncmp(path, tempPath, strlen(tempPath)));
    assert(!tokenOpen && !tokenUser && !sidText);
    assert(!!security == !!folderDescriptor);
    if (security) {
        assert(security->nLength == sizeof(*security) && !security->bInheritHandle);
        assert(security->lpSecurityDescriptor == folderDescriptor);
        ++securedFolders;
    }
    assert(WkCollectFolderName(leafOf(path)));
    if (attempts++) assert(strcmp(path, folder));
    strcpy(folder, path);
    deniedDirectory = attempts == 2 && attempts <= collisions;
    if (attempts <= collisions) {
        error = deniedDirectory ? ERROR_ACCESS_DENIED : ERROR_ALREADY_EXISTS;
        return 0;
    }
    assert(!present);
    present = 1;
    return 1;
}

static BOOL fakeRmdir(LPCSTR path)
{
    assert(present && !strcmp(path, folder) && !hasMarker && !hasReport && !sibling && !extra);
    assert(!parentLock && !childLock);
    present = 0;
    strcat(sequence, "folder ");
    return 1;
}

static BOOL fakeNext(HANDLE list, LPWIN32_FIND_DATAA entry)
{
    assert(list == HAND(ROOT_LIST) || list == HAND(FILE_LIST));
    entry->dwFileAttributes = FILE_ATTRIBUTE_NORMAL;
    if (list == HAND(FILE_LIST)) {
        while (cursor < 4) {
            ++cursor;
            if (cursor == 1 && hasMarker) strcpy(entry->cFileName, WK_COLLECT_MARKER);
            else if (cursor == 2 && hasReport) strcpy(entry->cFileName, WK_COLLECT_REPORT);
            else if (cursor == 3 && sibling) strcpy(entry->cFileName, "W123abcd.TMP");
            else if (cursor == 4 && extra) strcpy(entry->cFileName, "OTHER.TXT");
            else continue;
            if (linkFile && cursor == 2) entry->dwFileAttributes |= FILE_ATTRIBUTE_REPARSE_POINT;
            return 1;
        }
    }
    error = ERROR_NO_MORE_FILES;
    return 0;
}

static HANDLE fakeFirst(LPCSTR path, LPWIN32_FIND_DATAA entry)
{
    if (!strcmp(leafOf(path), WK_COLLECT_REPORT) && hasReport) {
        entry->dwFileAttributes = GetFileAttributesA(path);
        payloadBytes = strlen(payload);
        entry->nFileSizeLow = (DWORD)payloadBytes;
        entry->nFileSizeHigh = 0;
        return HAND(REPORT_LIST);
    }
    if (!strcmp(leafOf(path), WK_COLLECT_PATTERN) && present) {
        strcpy(entry->cFileName, leafOf(folder));
        entry->dwFileAttributes = GetFileAttributesA(folder);
        entry->ftCreationTime.dwHighDateTime = oldFolder ? 1 : 3;
        entry->ftCreationTime.dwLowDateTime = 0;
        return HAND(ROOT_LIST);
    }
    cursor = 0;
    if (!strcmp(leafOf(path), "*") && present && fakeNext(HAND(FILE_LIST), entry))
        return HAND(FILE_LIST);
    error = ERROR_FILE_NOT_FOUND;
    return INVALID_HANDLE_VALUE;
}

static BOOL fakeFindClose(HANDLE file)
{
    assert(file == HAND(ROOT_LIST) || file == HAND(FILE_LIST) || file == HAND(REPORT_LIST));
    return TRUE;
}

static void fakeTime(LPFILETIME now)
{
    now->dwHighDateTime = 3;
    now->dwLowDateTime = 0;
}

static BOOL fakeLaunch(LPCSTR path, LPSTR command, LPSECURITY_ATTRIBUTES unused1,
                       LPSECURITY_ATTRIBUTES unused2, BOOL inherit, DWORD flags, LPVOID env,
                       LPCSTR dir, LPSTARTUPINFOA start, LPPROCESS_INFORMATION process)
{
    char expected[2 * WK_COLLECT_PATH + 24];
    assert(!strcmp(path, hostPath) && !unused1 && !unused2 && !env && !dir);
    assert(inherit && flags == DETACHED_PROCESS);
    assert(start->cb == sizeof(*start) && start->wShowWindow == SW_HIDE);
    assert(!appeared && parentLock);
    if (expectedCommand) {
        assert(inputOpen && outputOpen && hasReport);
        assert(start->dwFlags == (STARTF_USESHOWWINDOW | STARTF_USESTDHANDLES));
        assert(start->hStdInput == HAND(NULL_INPUT));
        assert(start->hStdOutput == HAND(REPORT) && start->hStdError == HAND(REPORT));
        sprintf(expected, "\"%s\" %s", hostPath, expectedCommand);
        payloadBytes = strlen(payload);
    } else {
        assert(start->dwFlags == STARTF_USESHOWWINDOW && !hasReport);
        sprintf(expected, "\"%s\" log collect \"%s\\REPORT.TXT\"", hostPath, folder);
    }
    assert(!strcmp(command, expected));
    if (failLaunch) return 0;
    process->hProcess = HAND(PROC);
    process->hThread = HAND(THREAD);
    active = childLock = 1;
    return 1;
}

static void publish(int success)
{
    exited = 1;
    active = childLock = 0;
    hasReport = success;
}

static DWORD fakeWait(HANDLE file, DWORD ms)
{
    assert(file == HAND(PROC) && (ms == 0 || ms == WK_COLLECT_CLOSE_WAIT));
    ++polls;
    if (failWait) return (DWORD)-1;
    if (ms && stopOnWait) {
        strcat(sequence, "wait500 ");
        publish(0);
    }
    return exited ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
}

static BOOL fakeExitCode(HANDLE file, LPDWORD code)
{
    assert(file == HAND(PROC) && exited);
    *code = exitStatus;
    return !failExit;
}

static BOOL fakeTerminate(HANDLE file, UINT code)
{
    assert(file == HAND(PROC) && code && active);
    strcat(sequence, "terminate ");
    return 1;
}

static BOOL fakeRead(HANDLE file, LPVOID out, DWORD bytes, LPDWORD got, LPOVERLAPPED overlap)
{
    size_t available = payloadBytes - reads;
    assert(file == HAND(REPORT) && !overlap && exited);
    if (failRead) return 0;
    if (available > bytes) available = bytes;
    if (available > 29) available = 29; /* Multiple successful short reads. */
    memcpy(out, payload + reads, available);
    *got = (DWORD)available;
    reads += *got;
    return 1;
}

static BOOL fakeDelete(LPCSTR path)
{
    const char *leaf = leafOf(path);
    assert(present && !active && !childLock);
    if (!strcmp(leaf, WK_COLLECT_MARKER)) {
        assert(!parentLock && hasMarker);
        hasMarker = 0;
    } else {
        assert(parentLock);
        if (!strcmp(leaf, WK_COLLECT_REPORT)) {
            assert(hasReport);
            hasReport = 0;
        } else {
            assert(sibling && !strcmp(leaf, "W123abcd.TMP"));
            sibling = 0;
        }
    }
    return 1;
}

static void reset(void)
{
    WkInfoRelease(report, release);
    if (reportBytes) release(reportBytes);
    report = NULL;
    reportBytes = NULL;
    payload = validReport;
    expectedCommand = NULL;
    inputOpen = outputOpen = 0;
    strcpy(temp, tempPath);
    *folder = *sequence = 0;
    error = exitStatus = 0;
    collisions = attempts = cursor = reads = polls = closed = 0;
    deniedDirectory = 0;
    securityLookups = securedFolders = 0;
    aclResult = ACL_OK;
    missingApi = NULL;
    systemKind = WK_INFO_98FE;
    present = parentLock = childLock = hasMarker = hasReport = sibling = extra = 0;
    active = exited = stopOnWait = failLaunch = failRead = oldFolder = linkFolder = linkFile = 0;
    failWait = failExit = appeared = 0;
    hasHost = 1;
    marker = INVALID_HANDLE_VALUE;
    child = NULL;
    api.mkdir = fakeMkdir;
    api.rmdir = fakeRmdir;
    api.first = fakeFirst;
    api.next = fakeNext;
    api.findClose = fakeFindClose;
    api.systemTime = fakeTime;
    api.launch = fakeLaunch;
    api.wait = fakeWait;
    api.exitCode = fakeExitCode;
    api.terminate = fakeTerminate;
    api.read = fakeRead;
    api.deleteFile = fakeDelete;
}

static void start(unsigned long tick)
{
    assert(WkCollectStart(&run, hostPath, temp, tick) == WK_COLLECT_RUNNING);
    assert(parentLock && childLock && marker == HAND(MARK) && child == HAND(PROC));
}

static void normal(void)
{
    reset();
    collisions = 2;
    start(10);
    assert(attempts == 3 && polls == 0);
    assert(WkCollectPoll(&run, 20) == WK_COLLECT_RUNNING && polls == 1 && present);
    oldFolder = 1;
    sweep();
    assert(present && hasMarker && parentLock);
    sibling = 1;
    publish(1);
    assert(WkCollectPoll(&run, 100) == WK_COLLECT_OK && report && parseResult == WK_INFO_VALID);
    assert(closed == 1 && !present && !hasMarker && !hasReport && !sibling);
}

static void folderAcl(void)
{
    int fail;
    reset();
    systemKind = WK_INFO_2000;
    collisions = 2;
    start(0);
    assert(attempts == 3 && securedFolders == 3 && !folderDescriptor);
    publish(1);
    assert(WkCollectPoll(&run, 1) == WK_COLLECT_OK && !present);

    reset();
    systemKind = WK_INFO_NT5;
    missingApi = "ConvertStringSecurityDescriptorToSecurityDescriptorA";
    start(0);
    assert(securityLookups && !securedFolders && !folderDescriptor);
    publish(1);
    assert(WkCollectPoll(&run, 1) == WK_COLLECT_OK && !present);

    for (fail = ACL_OPEN_FAIL; fail <= ACL_DESCRIPTOR_FAIL; ++fail) {
        reset();
        systemKind = WK_INFO_2000;
        aclResult = fail;
        start(0);
        assert(securityLookups && !securedFolders && !folderDescriptor);
        publish(1);
        assert(WkCollectPoll(&run, 1) == WK_COLLECT_OK && !present);
    }

    reset();
    start(0);
    assert(!securityLookups && !securedFolders);
    publish(1);
    assert(WkCollectPoll(&run, 1) == WK_COLLECT_OK && !present);
}

static void errors(void)
{
    static char oversized[WK_INFO_REPORT_CAP + 2];
    unsigned i;
    reset();
    hasHost = 0;
    assert(WkCollectStart(&run, hostPath, temp, 0) == WK_COLLECT_MISSING && !attempts);
    reset();
    failLaunch = 1;
    assert(WkCollectStart(&run, hostPath, temp, 0) == WK_COLLECT_LAUNCH_ERROR && !present);
    reset();
    appeared = 1;
    assert(WkCollectStart(&run, hostPath, temp, 0) == WK_COLLECT_FOLDER_ERROR && present && !active);
    for (i = 1; i <= 2; ++i) {
        reset();
        start(0);
        exitStatus = i;
        publish(0);
        assert(WkCollectPoll(&run, 1) == WK_COLLECT_EXIT_ERROR && !present);
        assert(run.hasExitCode && run.exitCode == i && !reads);
    }
    reset();
    start(0);
    failExit = 1;
    publish(0);
    assert(WkCollectPoll(&run, 1) == WK_COLLECT_EXIT_ERROR && !run.hasExitCode);
    reset();
    start(0);
    publish(0);
    assert(WkCollectPoll(&run, 1) == WK_COLLECT_READ_ERROR && !present);
    reset();
    start(0);
    publish(1);
    failRead = 1;
    assert(WkCollectPoll(&run, 1) == WK_COLLECT_READ_ERROR && !present);
    reset();
    start(0);
    publish(1);
    memset(oversized, 'B', sizeof(oversized) - 1);
    payload = oversized;
    assert(WkCollectPoll(&run, 1) == WK_COLLECT_OK && parseResult == WK_INFO_INVALID && !report);
    assert(!reads);
    reset();
    start(0);
    publish(1);
    {
        size_t at = strlen(validReport);
        memcpy(oversized, validReport, at);
        while (at + 4 < WK_INFO_REPORT_CAP) {
            memcpy(oversized + at, "X\r\n", 3);
            at += 3;
        }
        memset(oversized + at, 'X', WK_INFO_REPORT_CAP - at - 2);
        strcpy(oversized + WK_INFO_REPORT_CAP - 2, "\r\n");
    }
    payload = oversized;
    assert(WkCollectPoll(&run, 1) == WK_COLLECT_OK && parseResult == WK_INFO_VALID && report);
    assert(reads == WK_INFO_REPORT_CAP);
    reset();
    start(0);
    failWait = 1;
    assert(WkCollectPoll(&run, 1) == WK_COLLECT_WAIT_ERROR && present && childLock && !parentLock);
}

static void stops(void)
{
    reset();
    start(0xfffffff0UL);
    assert(WkCollectPoll(&run, 0x10) == WK_COLLECT_RUNNING);
    assert(!strstr(sequence, "terminate"));
    assert(WkCollectPoll(&run, WK_COLLECT_TIMEOUT) == WK_COLLECT_RUNNING);
    assert(strstr(sequence, "terminate") && present);
    publish(0);
    assert(WkCollectPoll(&run, WK_COLLECT_TIMEOUT + 100) == WK_COLLECT_TIMEOUT_ERROR && !present);
    reset();
    start(0);
    WkCollectCancel(&run);
    assert(WkCollectPoll(&run, 1) == WK_COLLECT_RUNNING && present);
    publish(0);
    assert(WkCollectPoll(&run, 2) == WK_COLLECT_CANCELLED && !present && !reads);
    reset();
    start(0);
    stopOnWait = sibling = 1;
    WkCollectClose(&run);
    assert(!present && !sibling && !strcmp(sequence, "thread terminate wait500 process folder "));
    reset();
    start(0);
    WkCollectClose(&run);
    assert(polls == 1 && present && childLock && !parentLock && closed == 1);
    oldFolder = 1;
    sweep();
    assert(present && hasMarker);
    publish(1);
    oldFolder = 0;
    sweep();
    assert(present && hasReport);
    oldFolder = extra = 1;
    sweep();
    assert(present && hasReport && hasMarker);
    extra = 0;
    linkFolder = 1;
    sweep();
    assert(present && hasReport && hasMarker);
    linkFolder = 0;
    linkFile = 1;
    sweep();
    assert(present && hasReport && hasMarker);
    linkFile = 0;
    sibling = 1;
    sweep();
    assert(!present && !hasReport && !hasMarker && !sibling);
}

static void commands(void)
{
    reset();
    assert(WkCollectStartCommand(&run, hostPath, temp, 0, WK_COMMAND_ADOPT, "a/b") ==
           WK_COLLECT_LAUNCH_ERROR && !attempts);

    expectedCommand = "wdm120 inuse";
    payload = "wdm120 inuse: adopted driver(s):\r\nwdm120 inuse:   Example\r\n";
    assert(WkCollectStartCommand(&run, hostPath, temp, 0, WK_COMMAND_INUSE, "") == WK_COLLECT_RUNNING);
    assert(!inputOpen && !outputOpen && parentLock && childLock);
    assert(WkCollectPoll(&run, 1) == WK_COLLECT_RUNNING && !reads);
    exitStatus = 1;
    publish(1);
    assert(WkCollectPoll(&run, 2) == WK_COLLECT_OK && run.hasExitCode && run.exitCode == 1);
    assert(!strcmp(commandOutput, payload) && !present && !outputOpen);

    reset();
    expectedCommand = "wdm120 adopt \"Service Name\"";
    payload = "wdm120 Service Name: not applicable\r\n";
    assert(WkCollectStartCommand(&run, hostPath, temp, 0, WK_COMMAND_ADOPT, "Service Name") ==
           WK_COLLECT_RUNNING);
    WkCollectCancel(&run);
    assert(WkCollectPoll(&run, WK_COLLECT_TIMEOUT) == WK_COLLECT_RUNNING);
    assert(!strstr(sequence, "terminate"));
    exitStatus = 2;
    publish(1);
    assert(WkCollectPoll(&run, WK_COLLECT_TIMEOUT + 1) == WK_COLLECT_OK);
    assert(run.exitCode == 2 && !strcmp(commandOutput, payload) && !present);

    reset();
    expectedCommand = "wdm120 release \"Example\"";
    assert(WkCollectStartCommand(&run, hostPath, temp, 0, WK_COMMAND_RELEASE, "Example") ==
           WK_COLLECT_RUNNING);
    WkCollectClose(&run);
    assert(present && active && hasReport && !parentLock && childLock && closed == 1);
    assert(!strstr(sequence, "terminate"));
    publish(1);
    oldFolder = 1;
    sweep();
    assert(!present);

    reset();
    expectedCommand = "wdm120 inuse";
    failLaunch = 1;
    assert(WkCollectStartCommand(&run, hostPath, temp, 0, WK_COMMAND_INUSE, "") ==
           WK_COLLECT_LAUNCH_ERROR);
    assert(!inputOpen && !outputOpen && !present);
}

static LRESULT comboIndex, comboLength, comboCopyResult;
static unsigned comboCalls;

static LRESULT fakeCombo(HWND combo, UINT message, WPARAM index, LPARAM out)
{
    assert(combo == HAND(COMBO));
    switch (comboCalls++) {
    case 0:
        assert(message == CB_GETCURSEL && !index && !out);
        return comboIndex;
    case 1:
        assert(message == CB_GETLBTEXTLEN && (LRESULT)index == comboIndex && !out);
        return comboLength;
    default:
        assert(comboCalls == 3 && message == CB_GETLBTEXT && (LRESULT)index == comboIndex);
        assert(out && comboLength >= 0 && comboLength <= WK_ADOPT_NAME_MAX);
        memset((char *)out, 'x', (size_t)comboLength);
        ((char *)out)[comboLength] = 0;
        return comboCopyResult;
    }
}

static void comboSelection(void)
{
    static const struct {
        LRESULT index, length, copyResult;
        unsigned calls, nameLength;
    } cases[] = {
        {CB_ERR, 0, 0, 1, 0},
        {0, CB_ERR, 0, 2, 0},
        {2, WK_ADOPT_NAME_MAX + 1, 0, 2, 0},
        {2, WK_ADOPT_NAME_MAX, WK_ADOPT_NAME_MAX, 3, WK_ADOPT_NAME_MAX},
        {2, 3, CB_ERR, 3, 0}
    };
    char name[WK_ADOPT_NAME_MAX + 2];
    size_t i;
    api.send = fakeCombo;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        comboIndex = cases[i].index;
        comboLength = cases[i].length;
        comboCopyResult = cases[i].copyResult;
        comboCalls = 0;
        memset(name, '!', sizeof(name));
        selectedServiceName(HAND(COMBO), name);
        assert(comboCalls == cases[i].calls && strlen(name) == cases[i].nameLength);
        assert(name[sizeof(name) - 1] == '!');
    }
}

static void actionStates(void)
{
    WkAdoptList list;
    memset(&list, 0, sizeof(list));
    strcpy(list.names, "Adopted");
    list.readable = 1;
    assert(WkAdoptButtonState(WK_INFO_2000, 1, 0, &list, "New Driver") == WK_ADOPT_ENABLE);
    assert(WkAdoptButtonState(WK_INFO_2000, 1, 0, &list, "Adopted") == WK_RELEASE_ENABLE);
    assert(WkAdoptButtonState(WK_INFO_2000, 1, 0, &list, "") == WK_ADOPT_DISABLED);
    assert(WkAdoptButtonState(WK_INFO_2000, 1, 1, &list, "New Driver") == WK_ADOPT_DISABLED);
    assert(WkAdoptButtonState(WK_INFO_2000, 1, 1, &list, "Adopted") == WK_ADOPT_DISABLED);
    assert(WkAdoptButtonState(WK_INFO_98FE, 1, 0, &list, "Adopted") == WK_ADOPT_DISABLED);
}

static void writeControls(void)
{
    unsigned i;
    for (i = 0; i < WK_INFO_VIEWS; ++i) tabs[i] = HAND(UI_TAB_FIRST + i);
    refresh = HAND(UI_REFRESH);
    cancel = HAND(UI_CANCEL);
    for (i = UI_TAB_FIRST; i <= UI_CANCEL; ++i) enabled[i] = TRUE;

    lockWriteControls(1);
    assert(writeLocked);
    for (i = UI_TAB_FIRST; i <= UI_CANCEL; ++i) assert(!enabled[i]);
    lockWriteControls(0);
    assert(!writeLocked && !enabled[UI_CANCEL]);
    for (i = UI_TAB_FIRST; i <= UI_REFRESH; ++i) assert(enabled[i]);
}

static void writeHints(void)
{
    const unsigned long threshold = 60000UL - 16;
    run.started = 0xfffffff0UL; /* Sixteen ticks before wrap. */
    run.command = WK_COMMAND_ADOPT;
    assert(!WkCollectWriteHint(&run, threshold - 1));
    assert(WkCollectWriteHint(&run, threshold));
    run.command = WK_COMMAND_RELEASE;
    assert(WkCollectWriteHint(&run, threshold + 1));
    run.command = WK_COMMAND_INUSE;
    assert(!WkCollectWriteHint(&run, threshold + 1));
    run.command = WK_COMMAND_REPORT;
    assert(!WkCollectWriteHint(&run, threshold + 1));
}

int main(void)
{
    assert(WkCollectFolderName("wkiABc05") && !WkCollectFolderName("WKIX1234"));
    assert(WkCollectFileName("report.txt") && WkCollectFileName("W0cdef01.TMP"));
    assert(!WkCollectFileName("WWcdef01.TMP") && !WkCollectFileName("REPORT.TXT\\other"));
    assert(resolve() && lookups == 18);
    lookups = 0;
    missingApi = "SetCursor";
    assert(!resolve() && lookups == 18);
    normal();
    folderAcl();
    errors();
    stops();
    commands();
    comboSelection();
    actionStates();
    writeControls();
    writeHints();
    reset();
    puts("native Info collector tests passed");
    return 0;
}
