/* The Windows forms of the KMDF component's operations (kmdfnt3.h) for the
 * Program Manager wizard and its Uninstall on Windows NT 3.1 to 3.51
 * (design record 0101, amendment for NT 3.1 to 3.51, "The wizard's helper
 * runs"), with services NT 3.1 has. Every routine the programs did not
 * import before is resolved at run time (GetProcAddress), so that their
 * import lists stay as they were (scripts/imports/nt3-setup.exe.allow,
 * nt3-uninst.exe.allow).
 *
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "kit.h"
#include <string.h>
#include "rtsha256.h"
#include "kmdfnt3.h"
#include "kmdfnt3w.h"
#include "kmdfsha.h"
#include "../include/wkhiveflush.h"

/* The kit's settings key (record 0101) and its values. */
#define SETTINGS_KEY "SOFTWARE\\WINWDM"
#define RECEIPT_VALUE "KmdfOwnSetup"
#define TRUST_VALUE "KmdfTrustWarning"
/* The resources of UNINST.EXE that carry the helper and OWN.MET. */
#define RES_HELPER 701
#define RES_METADATA 702
#define REPORT_LIMIT 16384UL
#define STAGE_FILES 4
#define HELD_FOLDERS 32

static const char *const stageNames[STAGE_FILES] = {
    "WKWDFX.EXE", "OWN.MET", "WDFLDR.SYS", "WDF01000.SYS"
};

/* ------------------------------------------------- run-time routines */

/* Native declarations as the NT 3.1 DDK's ntdef.h and ntioapi.h give them. */
typedef struct { USHORT Length, MaximumLength; WCHAR *Buffer; } KMDF_USTR;
typedef struct {
    ULONG Length;
    HANDLE RootDirectory;
    KMDF_USTR *ObjectName;
    ULONG Attributes;
    void *SecurityDescriptor, *SecurityQualityOfService;
} KMDF_OA;
typedef struct { LONG Status; ULONG Information; } KMDF_IOSB;
typedef struct { ULONG FileSystemAttributes; LONG MaximumComponentNameLength; ULONG NameLength; WCHAR Name[32]; } KMDF_FSATTR;

typedef LONG (WINAPI *NT_CREATE_FILE)(HANDLE *, ULONG, KMDF_OA *, KMDF_IOSB *, void *, ULONG, ULONG,
                                      ULONG, ULONG, void *, ULONG);
typedef LONG (WINAPI *NT_SET_INFO)(HANDLE, KMDF_IOSB *, void *, ULONG, ULONG);
typedef LONG (WINAPI *NT_QUERY_VOLUME)(HANDLE, KMDF_IOSB *, void *, ULONG, ULONG);
typedef BOOL (WINAPI *GET_FILE_INFO)(HANDLE, BY_HANDLE_FILE_INFORMATION *);
typedef DWORD (WINAPI *GET_FULL_PATH)(LPCSTR, DWORD, LPSTR, LPSTR *);
typedef BOOL (WINAPI *FLUSH_FILE)(HANDLE);
typedef DWORD (WINAPI *WAIT_ONE)(HANDLE, DWORD);
typedef BOOL (WINAPI *EXIT_CODE)(HANDLE, DWORD *);
typedef DWORD (WINAPI *CURRENT_PID)(VOID);
typedef HRSRC (WINAPI *FIND_RES)(HMODULE, LPCSTR, LPCSTR);
typedef HGLOBAL (WINAPI *LOAD_RES)(HMODULE, HRSRC);
typedef LPVOID (WINAPI *LOCK_RES)(HGLOBAL);
typedef DWORD (WINAPI *SIZE_RES)(HMODULE, HRSRC);
typedef LONG (WINAPI *REG_FLUSH)(HKEY);
typedef BOOL (WINAPI *INIT_SD)(void *, DWORD);
typedef BOOL (WINAPI *INIT_ACL)(void *, DWORD, DWORD);
typedef BOOL (WINAPI *ADD_ACE)(void *, DWORD, DWORD, void *);
typedef BOOL (WINAPI *GET_ACE)(void *, DWORD, void **);
typedef BOOL (WINAPI *SET_DACL)(void *, BOOL, void *, BOOL);
typedef BOOL (WINAPI *GET_OBJECT_SD)(HANDLE, DWORD, void *, DWORD, DWORD *);
typedef BOOL (WINAPI *GET_SD_OWNER)(void *, void **, BOOL *);
typedef BOOL (WINAPI *EQUAL_SID)(void *, void *);
typedef BOOL (WINAPI *OPEN_TOKEN)(HANDLE, DWORD, HANDLE *);
typedef BOOL (WINAPI *TOKEN_INFO)(HANDLE, DWORD, void *, DWORD, DWORD *);
typedef HANDLE (WINAPI *CURRENT_PROCESS)(VOID);

/* As install.c's flushHandle casts its routines: through a plain pointer. */
typedef void (*KMDF_PROC)(void);
static KMDF_PROC routine(const char *module, const char *name)
{
    HMODULE m = GetModuleHandleA(module);
    return m ? (KMDF_PROC)GetProcAddress(m, name) : NULL;
}
#define K32(name) routine("KERNEL32.DLL", name)
#define A32(name) routine("ADVAPI32.DLL", name)
#define NTDLL(name) routine("NTDLL.DLL", name)

/* ------------------------------------------------------------- the log */

/* The wizard's log in %TEMP%: WWSETUP.LOG on NT 3.x, WINWDM-SETUP.LOG,
 * which Explorer Setup writes too, on NT 4.0 (WkSetupLogName). */
static void logText(const char *text, DWORD length)
{
    char path[PATH_CAP];
    const char *leaf = WkSetupLogName(GetVersion());
    DWORD n = GetTempPathA(sizeof(path), path), written;
    HANDLE f;
    if (!n || n + strlen(leaf) + 1 > sizeof(path)) return;
    strcat(path, leaf);
    f = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    SetFilePointer(f, 0, NULL, FILE_END);
    WriteFile(f, text, length, &written, NULL);
    CloseHandle(f);
}

static void logLine(void *context, const char *step, const char *detail, long status)
{
    char line[4 * PATH_CAP + 160], tail[32];
    unsigned n;
    (void)context;
    wsprintfA(tail, " status=%ld\r\n", status);
    n = WkKmdfLogText(line, sizeof(line), step, detail, tail);
    if (n) logText(line, (DWORD)n);
}

/* ------------------------------------------------------------- staging */

typedef struct {
    char Kit[PATH_CAP], Windows[PATH_CAP], Stage[PATH_CAP], Media[PATH_CAP];
    HANDLE Held[HELD_FOLDERS];
    unsigned HeldCount;
    HANDLE Folder;
    HANDLE Pin[STAGE_FILES];
    BY_HANDLE_FILE_INFORMATION Made[STAGE_FILES];
    unsigned char Sha[STAGE_FILES][32];
    unsigned Files, Reports;
    char Report[REPORT_LIMIT + 1];
} KMDF_WIN;

static int digest(HANDLE file, unsigned char sha[32])
{
    WK_SHA256 c;
    /* Static, as the wizard is single-threaded: no 4 KB stack frame. */
    static unsigned char data[4096];
    DWORD n;
    if (SetFilePointer(file, 0, NULL, FILE_BEGIN) == 0xffffffffUL) return 0;
    WkSha256Start(&c);
    for (;;) {
        if (!ReadFile(file, data, sizeof(data), &n, NULL)) return 0;
        if (!n) break;
        WkSha256Add(&c, data, n);
    }
    WkSha256End(&c, sha);
    return SetFilePointer(file, 0, NULL, FILE_BEGIN) != 0xffffffffUL;
}

static int plainFolder(HANDLE h)
{
    GET_FILE_INFO info = (GET_FILE_INFO)K32("GetFileInformationByHandle");
    BY_HANDLE_FILE_INFORMATION i;
    return info && info(h, &i) && WkKmdfPlainFolder(i.dwFileAttributes);
}

/* NtSetInformationFile, FileDispositionInformation (13): the object the
 * handle names, never a path (deleteCngHandle in install.c does the same). */
static int deleteByHandle(HANDLE h)
{
    NT_SET_INFO set = (NT_SET_INFO)NTDLL("NtSetInformationFile");
    KMDF_IOSB io;
    BOOLEAN disposition = TRUE;
    return set && set(h, &io, &disposition, sizeof(disposition), 13) == 0;
}

static void release(KMDF_WIN *w)
{
    while (w->HeldCount) CloseHandle(w->Held[--w->HeldCount]);
}

/* Every folder from the drive's root down to the Windows folder, held as
 * itself, sharing reading and writing but not deletion, checked plain. */
static int holdFolders(KMDF_WIN *w)
{
    unsigned lengths[HELD_FOLDERS], count = WkKmdfHeldFolders(w->Windows, lengths, HELD_FOLDERS), i;
    char path[PATH_CAP];
    if (!count) return 0;
    for (i = 0; i < count; ++i) {
        HANDLE h;
        memcpy(path, w->Windows, lengths[i]);
        path[lengths[i]] = 0;
        h = CreateFileA(path, 0x81UL /* list, read attributes */, FILE_SHARE_READ | FILE_SHARE_WRITE,
                        NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            logLine(w, "hold folder", path, (long)GetLastError());
            return 0;
        }
        w->Held[w->HeldCount++] = h;
        if (!plainFolder(h)) {
            logLine(w, "held folder is not plain", path, 0);
            return 0;
        }
    }
    return 1;
}

/* SYSTEM (S-1-5-18) and the Administrators group (S-1-5-32-544). */
static const BYTE systemSid[] = { 1, 1, 0, 0, 0, 0, 0, 5, 18, 0, 0, 0 };
static const BYTE adminSid[] = { 1, 2, 0, 0, 0, 0, 0, 5, 32, 0, 0, 0, 0x20, 2, 0, 0 };

static int descriptor(BYTE *sd, BYTE *acl, DWORD aclSize)
{
    INIT_SD initSd = (INIT_SD)A32("InitializeSecurityDescriptor");
    INIT_ACL initAcl = (INIT_ACL)A32("InitializeAcl");
    ADD_ACE add = (ADD_ACE)A32("AddAccessAllowedAce");
    GET_ACE get = (GET_ACE)A32("GetAce");
    SET_DACL dacl = (SET_DACL)A32("SetSecurityDescriptorDacl");
    void *ace;
    DWORD i;
    if (!initSd || !initAcl || !add || !get || !dacl) return 0;
    if (!initAcl(acl, aclSize, 2) || !add(acl, 2, 0x1F01FFUL, (void *)systemSid) ||
        !add(acl, 2, 0x1F01FFUL, (void *)adminSid))
        return 0;
    /* Each entry is inherited by the files made in the folder. */
    for (i = 0; i < 2; ++i) {
        if (!get(acl, i, &ace)) return 0;
        ((BYTE *)ace)[1] = 3;
    }
    return initSd(sd, 1) && dacl(sd, TRUE, acl, FALSE);
}

/* On a volume that keeps access rights, the folder's owner is the
 * Administrators group or the user running Setup. */
static int ownFolder(KMDF_WIN *w)
{
    NT_QUERY_VOLUME volume = (NT_QUERY_VOLUME)NTDLL("NtQueryVolumeInformationFile");
    GET_OBJECT_SD getSd = (GET_OBJECT_SD)A32("GetKernelObjectSecurity");
    GET_SD_OWNER getOwner = (GET_SD_OWNER)A32("GetSecurityDescriptorOwner");
    EQUAL_SID equal = (EQUAL_SID)A32("EqualSid");
    OPEN_TOKEN openToken = (OPEN_TOKEN)A32("OpenProcessToken");
    TOKEN_INFO tokenInfo = (TOKEN_INFO)A32("GetTokenInformation");
    CURRENT_PROCESS process = (CURRENT_PROCESS)K32("GetCurrentProcess");
    KMDF_IOSB io;
    KMDF_FSATTR fs;
    BYTE sd[1024], user[256];
    void *owner;
    BOOL defaulted;
    DWORD size;
    HANDLE token;
    int same;
    if (!volume) return 0;
    if (volume(w->Folder, &io, &fs, sizeof(fs), 5) == 0 && !(fs.FileSystemAttributes & 8UL)) return 1;
    if (!getSd || !getOwner || !equal) return 0;
    if (!getSd(w->Folder, 1 /* OWNER_SECURITY_INFORMATION */, sd, sizeof(sd), &size) ||
        !getOwner(sd, &owner, &defaulted) || !owner)
        return 0;
    if (equal(owner, (void *)adminSid)) return 1;
    same = 0;
    if (openToken && tokenInfo && process && openToken(process(), 8 /* TOKEN_QUERY */, &token)) {
        /* TokenUser (1): a TOKEN_USER whose first member points to the SID. */
        if (tokenInfo(token, 1, user, sizeof(user), &size)) same = equal(owner, *(void **)user);
        CloseHandle(token);
    }
    return same;
}

typedef struct {
    KMDF_WIN *Win;
    NT_CREATE_FILE Create;
    void *Descriptor;
} KMDF_MAKE;

static long createFolder(void *context, const char *path)
{
    KMDF_MAKE *m = context;
    WCHAR wide[PATH_CAP + 16];
    char native[PATH_CAP + 16];
    KMDF_USTR name;
    KMDF_OA attributes;
    KMDF_IOSB io;
    unsigned i;
    if (!WkKmdfNativePath(GetVersion(), path, native, sizeof(native))) return -1;
    for (i = 0; native[i]; ++i) wide[i] = (WCHAR)(unsigned char)native[i];
    wide[i] = 0;
    name.Buffer = wide;
    name.Length = (USHORT)(i * sizeof(WCHAR));
    name.MaximumLength = (USHORT)(name.Length + sizeof(WCHAR));
    attributes.Length = sizeof(attributes);
    attributes.RootDirectory = NULL;
    attributes.ObjectName = &name;
    attributes.Attributes = 0x40UL;          /* OBJ_CASE_INSENSITIVE */
    attributes.SecurityDescriptor = m->Descriptor;
    attributes.SecurityQualityOfService = NULL;
    /* Create only, held for listing and deletion, deletion not shared. */
    return m->Create(&m->Win->Folder, 0x80110000UL /* read, delete, synchronize */, &attributes, &io, NULL,
                     0x80UL, FILE_SHARE_READ | FILE_SHARE_WRITE, 2 /* FILE_CREATE */,
                     0x21UL /* directory, synchronous */, NULL, 0);
}

/* KMS<five hexadecimal digits>.STG in the held Windows folder, made and
 * opened in one NtCreateFile call with SYSTEM's and the Administrators'
 * rights only (WkKmdfMakeStage). */
static int makeFolder(KMDF_WIN *w)
{
    CURRENT_PID pid = (CURRENT_PID)K32("GetCurrentProcessId");
    BYTE sd[64], acl[128];
    KMDF_MAKE make;
    long status;
    make.Win = w;
    make.Create = (NT_CREATE_FILE)NTDLL("NtCreateFile");
    make.Descriptor = sd;
    if (!make.Create || !descriptor(sd, acl, sizeof(acl))) return 0;
    status = WkKmdfMakeStage(w->Windows, ((pid ? pid() : 0) << 4) ^ GetTickCount(), w->Stage,
                             sizeof(w->Stage), createFolder, &make);
    if (status != 0) {
        logLine(w, "make private folder", w->Stage, status);
        w->Folder = NULL;
        return 0;
    }
    if (!plainFolder(w->Folder) || !ownFolder(w)) {
        logLine(w, "private folder fails its checks", w->Stage, 0);
        if (!deleteByHandle(w->Folder))
            logLine(w, "private folder left for an administrator (rd /s)", w->Stage, (long)GetLastError());
        CloseHandle(w->Folder);
        w->Folder = NULL;
        return 0;
    }
    return 1;
}

/* A file of the private folder: made create only sharing nothing, written
 * through that handle, closed, then held for reading sharing reading. */
static int place(KMDF_WIN *w, const char *name, const BYTE *data, DWORD size, HANDLE source)
{
    GET_FILE_INFO info = (GET_FILE_INFO)K32("GetFileInformationByHandle");
    FLUSH_FILE flush = (FLUSH_FILE)K32("FlushFileBuffers");
    char path[PATH_CAP];
    static BYTE buffer[4096];   /* no 4 KB stack frame */
    DWORD n, written;
    HANDLE f;
    int ok = 1;
    unsigned slot = w->Files;
    if (!info || slot == STAGE_FILES) return 0;
    wsprintfA(path, "%s\\%s", w->Stage, name);
    f = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        logLine(w, "make staged file", path, (long)GetLastError());
        return 0;
    }
    if (data) {
        ok = WriteFile(f, data, size, &written, NULL) && written == size;
    } else {
        for (;;) {
            if (!ReadFile(source, buffer, sizeof(buffer), &n, NULL)) { ok = 0; break; }
            if (!n) break;
            if (!WriteFile(f, buffer, n, &written, NULL) || written != n) { ok = 0; break; }
        }
    }
    if (ok && flush && !flush(f)) ok = 0;
    if (!CloseHandle(f)) ok = 0;
    if (!ok) {
        logLine(w, "write staged file", path, (long)GetLastError());
        return 0;
    }
    f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    if (!info(f, &w->Made[slot]) || !digest(f, w->Sha[slot])) {
        CloseHandle(f);
        return 0;
    }
    w->Pin[slot] = f;
    w->Files = slot + 1;
    return 1;
}

static int placeFromMedia(KMDF_WIN *w, const char *name)
{
    char path[PATH_CAP];
    HANDLE source;
    int ok;
    wsprintfA(path, "%s\\%s", w->Media, name);
    source = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (source == INVALID_HANDLE_VALUE) {
        logLine(w, "open media file", path, (long)GetLastError());
        return 0;
    }
    ok = place(w, name, NULL, 0, source);
    CloseHandle(source);
    return ok;
}

static int placeFromImage(KMDF_WIN *w, const char *name, int id)
{
    FIND_RES find = (FIND_RES)K32("FindResourceA");
    LOAD_RES load = (LOAD_RES)K32("LoadResource");
    LOCK_RES lock = (LOCK_RES)K32("LockResource");
    SIZE_RES size = (SIZE_RES)K32("SizeofResource");
    HMODULE self = GetModuleHandleA(NULL);
    HRSRC r;
    HGLOBAL g;
    void *data;
    if (!find || !load || !lock || !size) return 0;
    r = find(self, MAKEINTRESOURCE(id), MAKEINTRESOURCE(10) /* RT_RCDATA */);
    if (!r || !(g = load(self, r)) || !(data = lock(g)) || !size(self, r)) {
        logLine(w, "carried file missing", name, (long)GetLastError());
        return 0;
    }
    return place(w, name, (const BYTE *)data, size(self, r), NULL);
}

static void unstage(void *context)
{
    KMDF_WIN *w = context;
    GET_FILE_INFO info = (GET_FILE_INFO)K32("GetFileInformationByHandle");
    char path[PATH_CAP];
    unsigned i;
    int clean = 1;
    for (i = 0; i < w->Files; ++i) {
        BY_HANDLE_FILE_INFORMATION now;
        unsigned char sha[32];
        HANDLE f;
        CloseHandle(w->Pin[i]);
        wsprintfA(path, "%s\\%s", w->Stage, stageNames[i]);
        f = CreateFileA(path, GENERIC_READ | DELETE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (f == INVALID_HANDLE_VALUE) { clean = 0; continue; }
        /* The file made, by its identity and its bytes, deleted through the
         * handle that checked it. */
        if (info && info(f, &now) && now.dwVolumeSerialNumber == w->Made[i].dwVolumeSerialNumber &&
            now.nFileIndexHigh == w->Made[i].nFileIndexHigh && now.nFileIndexLow == w->Made[i].nFileIndexLow &&
            digest(f, sha) && !memcmp(sha, w->Sha[i], 32)) {
            if (!deleteByHandle(f)) clean = 0;
        } else {
            logLine(w, "staged file changed; left", path, 0);
            clean = 0;
        }
        CloseHandle(f);
    }
    w->Files = 0;
    if (w->Folder) {
        if (!clean || !deleteByHandle(w->Folder))
            logLine(w, "private folder left for an administrator (rd /s)", w->Stage, (long)GetLastError());
        CloseHandle(w->Folder);
        w->Folder = NULL;
    }
    release(w);
}

/* The two files' order in stageNames matches the ops' digests. */
static int stage(void *context, int from, int pair, unsigned char helper[32], unsigned char metadata[32])
{
    KMDF_WIN *w = context;
    GET_FULL_PATH full = (GET_FULL_PATH)K32("GetFullPathNameA");
    char windows[PATH_CAP], *part;
    DWORD n;
    w->Files = w->HeldCount = 0;
    w->Folder = NULL;
    n = GetWindowsDirectoryA(windows, sizeof(windows));
    if (!full || !n || n >= sizeof(windows)) return WK_KMDF_FAIL;
    n = full(windows, sizeof(w->Windows), w->Windows, &part);
    if (!n || n >= sizeof(w->Windows)) return WK_KMDF_FAIL;
    if (n > 3 && w->Windows[n - 1] == '\\') w->Windows[n - 1] = 0;
    if (!holdFolders(w) || !makeFolder(w)) {
        release(w);
        return WK_KMDF_FAIL;
    }
    if (from == WK_KMDF_FROM_IMAGE ?
        !placeFromImage(w, stageNames[0], RES_HELPER) || !placeFromImage(w, stageNames[1], RES_METADATA) :
        !placeFromMedia(w, stageNames[0]) || !placeFromMedia(w, stageNames[1]) ||
        (pair && (!placeFromMedia(w, stageNames[2]) || !placeFromMedia(w, stageNames[3])))) {
        unstage(w);
        return WK_KMDF_FAIL;
    }
    memcpy(helper, w->Sha[0], 32);
    memcpy(metadata, w->Sha[1], 32);
    logLine(w, "staged", w->Stage, (long)w->Files);
    return WK_KMDF_OK;
}

/* ------------------------------------------------------------ the runs */

/* The report: a new file the helper made, opened for reading and deletion
 * sharing nothing, a plain file of at most 16 KB, read once and deleted
 * through that handle. */
static void takeReport(KMDF_WIN *w, const char *path)
{
    GET_FILE_INFO info = (GET_FILE_INFO)K32("GetFileInformationByHandle");
    BY_HANDLE_FILE_INFORMATION i;
    DWORD n = 0;
    HANDLE f = CreateFileA(path, GENERIC_READ | DELETE, 0, NULL, OPEN_EXISTING, 0, NULL);
    w->Report[0] = 0;
    if (f == INVALID_HANDLE_VALUE) return;
    if (info && info(f, &i) && WkKmdfPlainFile(i.dwFileAttributes, i.nFileSizeHigh, i.nFileSizeLow, REPORT_LIMIT) &&
        ReadFile(f, w->Report, i.nFileSizeLow, &n, NULL)) {
        w->Report[n] = 0;
        logText(w->Report, n);
    } else {
        logLine(w, "helper report refused", path, 0);
    }
    if (!deleteByHandle(f)) logLine(w, "helper report not deleted", path, (long)GetLastError());
    CloseHandle(f);
}

static int run(void *context, int command, int *exitCode)
{
    KMDF_WIN *w = context;
    WAIT_ONE wait = (WAIT_ONE)K32("WaitForSingleObject");
    EXIT_CODE code = (EXIT_CODE)K32("GetExitCodeProcess");
    char exe[PATH_CAP], report[PATH_CAP], line[4 * PATH_CAP + 64], kmdf[PATH_CAP];
    STARTUPINFOA startup;
    PROCESS_INFORMATION child;
    DWORD result;
    if (!wait || !code) return WK_KMDF_FAIL;
    wsprintfA(exe, "%s\\WKWDFX.EXE", w->Stage);
    wsprintfA(report, "%s\\R%u.LOG", w->Stage, ++w->Reports);
    wsprintfA(kmdf, "%s\\KMDF", w->Kit);
    switch (command) {
    case WK_KMDF_RUN_TRUST:
        /* The kit folder, its KMDF folder, UNINST.EXE and the folders above. */
        if (GetFileAttributesA(kmdf) == (DWORD)-1)
            wsprintfA(line, "\"%s\" trust \"%s\\UNINST.EXE\" \"%s\"", exe, w->Kit, w->Kit);
        else
            wsprintfA(line, "\"%s\" trust \"%s\\UNINST.EXE\" \"%s\" \"%s\"", exe, w->Kit, w->Kit, kmdf);
        report[0] = 0;
        break;
    case WK_KMDF_RUN_INSTALL:
        wsprintfA(line, "\"%s\" /SETUP install \"%s\" \"%s\" /SOURCE=own \"/LOG=%s\"",
                  exe, w->Stage, w->Kit, report);
        break;
    default:
        wsprintfA(line, "\"%s\" /SETUP %s /SOURCE=own \"/DEST=%s\" \"/LOG=%s\"", exe,
                  command == WK_KMDF_RUN_STATUS ? "status" : command == WK_KMDF_RUN_MAINTAIN ? "maintain" : "remove",
                  w->Kit, report);
        break;
    }
    memset(&startup, 0, sizeof(startup));
    startup.cb = sizeof(startup);
    /* By its absolute path, the held Windows folder current, no console. */
    if (!CreateProcessA(exe, line, NULL, NULL, FALSE, DETACHED_PROCESS, NULL, w->Windows, &startup, &child)) {
        logLine(w, "start helper", line, (long)GetLastError());
        return WK_KMDF_FAIL;
    }
    CloseHandle(child.hThread);
    result = wait(child.hProcess, INFINITE);
    if (result != 0 || !code(child.hProcess, &result)) {
        CloseHandle(child.hProcess);
        return WK_KMDF_FAIL;
    }
    CloseHandle(child.hProcess);
    *exitCode = (int)result;
    logLine(w, "helper", line, (long)result);
    if (report[0]) takeReport(w, report);
    return WK_KMDF_OK;
}

/* ----------------------------------------------------------- the receipt */

static int openSettings(HKEY *key)
{
    return RegCreateKeyA(HKEY_LOCAL_MACHINE, SETTINGS_KEY, key) == ERROR_SUCCESS;
}

static int flush(HKEY key)
{
    REG_FLUSH f = (REG_FLUSH)A32("RegFlushKey");
    if (!f || f(key) != ERROR_SUCCESS) return 0;
    WkFlushHiveVolume();
    return 1;
}

static int readReceipt(void *context, int *receipt)
{
    HKEY key;
    char text[32];
    DWORD type, size = sizeof(text) - 1;
    LONG r = RegOpenKeyExA(HKEY_LOCAL_MACHINE, SETTINGS_KEY, 0, KEY_QUERY_VALUE, &key);
    (void)context;
    if (r == ERROR_FILE_NOT_FOUND) {
        *receipt = WK_KMDF_RECEIPT_NONE;
        return WK_KMDF_OK;
    }
    if (r != ERROR_SUCCESS) return WK_KMDF_FAIL;
    r = RegQueryValueExA(key, RECEIPT_VALUE, NULL, &type, (BYTE *)text, &size);
    RegCloseKey(key);
    if (r == ERROR_FILE_NOT_FOUND) {
        *receipt = WK_KMDF_RECEIPT_NONE;
        return WK_KMDF_OK;
    }
    if (r == ERROR_MORE_DATA || (r == ERROR_SUCCESS && type != REG_SZ)) {
        *receipt = WK_KMDF_RECEIPT_OTHER;
        return WK_KMDF_OK;
    }
    if (r != ERROR_SUCCESS) return WK_KMDF_FAIL;
    text[size < sizeof(text) ? size : sizeof(text) - 1] = 0;
    *receipt = WkKmdfReceiptParse(text);
    if (*receipt == WK_KMDF_RECEIPT_NONE) *receipt = WK_KMDF_RECEIPT_OTHER;
    return WK_KMDF_OK;
}

static int setValue(const char *name, const char *value)
{
    HKEY key;
    LONG r;
    int ok;
    if (!openSettings(&key)) return WK_KMDF_FAIL;
    if (value) r = RegSetValueExA(key, name, 0, REG_SZ, (const BYTE *)value, strlen(value) + 1);
    else {
        r = RegDeleteValueA(key, name);
        if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;
    }
    ok = r == ERROR_SUCCESS && flush(key);
    RegCloseKey(key);
    return ok ? WK_KMDF_OK : WK_KMDF_FAIL;
}

static int writeReceipt(void *context, int receipt)
{
    int ok = setValue(RECEIPT_VALUE, receipt == WK_KMDF_RECEIPT_NONE ? NULL : WkKmdfReceiptText(receipt));
    logLine(context, "receipt", receipt == WK_KMDF_RECEIPT_NONE ? "(deleted)" : WkKmdfReceiptText(receipt), ok);
    return ok;
}

static int trustWarning(void *context, const char *value)
{
    (void)context;
    return setValue(TRUST_VALUE, value);
}

static const char *reportText(void *context)
{
    return ((KMDF_WIN *)context)->Report;
}

/* ---------------------------------------------------------- the wizard */

static KMDF_WIN state;

static int kitFolder(char *kit)
{
    UINT n = GetWindowsDirectoryA(kit, PATH_CAP);
    if (!n || n > PATH_CAP - 16) return 0;
    strcat(kit, "\\" KIT_DIR);
    return 1;
}

int WkKmdfReceipt(void)
{
    int receipt;
    return readReceipt(NULL, &receipt) ? WK_KMDF_RECEIPT_OTHER : receipt;
}

/* WDMHOST's decision for this boot (record 0101, "Capture and the host's
 * decision"): "refused processors" in the volatile Host key. Unread or
 * absent is no refusal; the host decides again at its next start. */
static int hostRefusedProcessors(void)
{
    HKEY key;
    char text[32];
    DWORD type, size = sizeof(text) - 1;
    LONG r;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Control\\WkWdf\\Host", 0,
                      KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return 0;
    r = RegQueryValueExA(key, "State", NULL, &type, (BYTE *)text, &size);
    RegCloseKey(key);
    if (r != ERROR_SUCCESS || type != REG_SZ) return 0;
    text[size < sizeof(text) ? size : sizeof(text) - 1] = 0;
    return !strcmp(text, "refused processors");
}

int WkKmdfAvailable(void)
{
    char kit[PATH_CAP], media[PATH_CAP], *leaf;
    int payload = 1;
#ifdef WK_SETUP
    unsigned i;
#endif
    if (!kitFolder(kit)) return WK_KMDF_NO_KIT;
#ifdef WK_SETUP
    if (!GetModuleFileNameA(NULL, media, sizeof(media)) || !(leaf = strrchr(media, '\\')) ||
        leaf - media > PATH_CAP - 24)
        payload = 0;
    else
        for (i = 0; payload && i < STAGE_FILES; ++i) {
            wsprintfA(leaf, "\\kmdf\\%s", stageNames[i]);
            payload = GetFileAttributesA(media) != (DWORD)-1;
        }
#else
    (void)media;
    (void)leaf;
#endif
    return WkKmdfAvailability(GetVersion(), hostRefusedProcessors(), payload);
}

static const WK_KMDF_OPS ops = {
    &state, readReceipt, writeReceipt, stage, run, unstage, trustWarning, logLine, reportText
};

#ifdef WK_SETUP
int WkKmdfMark(void)
{
    return WkKmdfMarkUpgrade(&ops);
}

int WkKmdfMarkRemoving(void)
{
    return WkKmdfMarkRemoval(&ops);
}
#endif

int WkKmdfApply(HWND owner, int keep, int upgrade, int silent, BOOL *restart)
{
    WK_KMDF_REQUEST request;
    WK_KMDF_OUTCOME outcome;
    char *leaf, message[1024];
    memset(&state, 0, sizeof(state));
    *restart = FALSE;
    if (!kitFolder(state.Kit)) return WK_KMDF_FAILED;
#ifdef WK_SETUP
    if (!GetModuleFileNameA(NULL, state.Media, sizeof(state.Media)) ||
        !(leaf = strrchr(state.Media, '\\')) || leaf - state.Media > PATH_CAP - 8)
        return WK_KMDF_FAILED;
    strcpy(leaf, "\\kmdf");
    request.Uninstall = 0;
#else
    (void)leaf;
    request.Uninstall = 1;
#endif
    request.Keep = keep && !request.Uninstall;
    request.Upgrade = upgrade;
    request.HelperSha = WkKmdfShaTable + WK_KMDF_SHA_HELPER;
    request.MetadataSha = WkKmdfShaTable + WK_KMDF_SHA_METADATA;
    WkKmdfRun(&ops, &request, &outcome);
    if (outcome.Warning && !silent) MessageBoxA(owner, outcome.Warning, KIT_TITLE, MB_OK | MB_ICONEXCLAMATION);
    if (outcome.Message && !silent) {
        /* The helper's own text, when it said why. */
        if (state.Report[0] && outcome.Result != WK_KMDF_RESTART && strlen(state.Report) < sizeof(message) - 256)
            wsprintfA(message, "%s\r\n\r\n%s", outcome.Message, state.Report);
        else {
            /* src/rt has no strncpy: the message cut to the buffer. */
            size_t n = strlen(outcome.Message);
            if (n > sizeof(message) - 1) n = sizeof(message) - 1;
            memcpy(message, outcome.Message, n);
            message[n] = 0;
        }
        MessageBoxA(owner, message, KIT_TITLE, MB_OK | (outcome.Result == WK_KMDF_RESTART ?
                    MB_ICONINFORMATION : MB_ICONEXCLAMATION));
    }
    if (outcome.Message) logLine(&state, "result", outcome.Message, outcome.Result);
    *restart = outcome.Result == WK_KMDF_RESTART;
    return outcome.Result;
}
