/*
 * Copyright (c) 2026 Retro Driver Consortium.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The Win32 side of DESKTOP Setup's KMDF file claims (design record 0100,
 * section 3): the claims journal, a registry key only SYSTEM, the
 * Administrators group and the installing user may change; the publication
 * of a staged file under a claim that holds its SHA-256 and file identity;
 * the removal that deletes a claimed file through the handle it verified;
 * and the reading of the kit's access rights.
 */
#include <windows.h>
#include <stddef.h>
#include "wkrt.h"
#include "wkwdfx_win.h"
#include "wkclaim.h"
#include "rtsha256.h"
#include "../../kernel/wkcarrier.h"

#ifndef FILE_ATTRIBUTE_REPARSE_POINT
#define FILE_ATTRIBUTE_REPARSE_POINT WKWDFX_ATTR_REPARSE_POINT
#endif
#ifndef FS_PERSISTENT_ACLS
#define FS_PERSISTENT_ACLS 0x00000008
#endif
#define DACL_PROTECTED 0x1000

/* The security functions are taken from advapi32.dll when the access
 * rights are first read, not imported: Windows NT has them all from 3.1 on,
 * and WKWDFX's other commands keep loading where they are missing
 * (Windows 95, 98 and Me), where the claims and trust commands fail. */
typedef BOOL (WINAPI *AddAllowedFn)(PACL, DWORD, DWORD, PSID);
typedef BOOL (WINAPI *AllocSidFn)(PSID_IDENTIFIER_AUTHORITY, BYTE, DWORD, DWORD, DWORD, DWORD,
                                  DWORD, DWORD, DWORD, DWORD, PSID *);
typedef BOOL (WINAPI *EqualSidFn)(PSID, PSID);
typedef PVOID (WINAPI *FreeSidFn)(PSID);
typedef BOOL (WINAPI *GetAceFn)(PACL, DWORD, LPVOID *);
typedef BOOL (WINAPI *GetFileSecFn)(LPCSTR, SECURITY_INFORMATION, PSECURITY_DESCRIPTOR, DWORD,
                                    LPDWORD);
typedef BOOL (WINAPI *GetSdDaclFn)(PSECURITY_DESCRIPTOR, LPBOOL, PACL *, LPBOOL);
typedef BOOL (WINAPI *GetSdOwnerFn)(PSECURITY_DESCRIPTOR, PSID *, LPBOOL);
typedef BOOL (WINAPI *GetTokenFn)(HANDLE, TOKEN_INFORMATION_CLASS, LPVOID, DWORD, PDWORD);
typedef BOOL (WINAPI *InitAclFn)(PACL, DWORD, DWORD);
typedef BOOL (WINAPI *InitSdFn)(PSECURITY_DESCRIPTOR, DWORD);
typedef BOOL (WINAPI *ValidSidFn)(PSID);
typedef BOOL (WINAPI *OpenTokenFn)(HANDLE, DWORD, PHANDLE);
typedef LONG (WINAPI *KeySecFn)(HKEY, SECURITY_INFORMATION, PSECURITY_DESCRIPTOR, LPDWORD);
typedef BOOL (WINAPI *SetSdDaclFn)(PSECURITY_DESCRIPTOR, BOOL, PACL, BOOL);
typedef BOOL (WINAPI *SetSdOwnerFn)(PSECURITY_DESCRIPTOR, PSID, BOOL);

static struct {
    int loaded;
    AddAllowedFn add_allowed;
    AllocSidFn alloc_sid;
    EqualSidFn equal_sid;
    FreeSidFn free_sid;
    GetAceFn get_ace;
    GetFileSecFn get_file_sec;
    GetSdDaclFn get_sd_dacl;
    GetSdOwnerFn get_sd_owner;
    GetTokenFn get_token;
    InitAclFn init_acl;
    InitSdFn init_sd;
    ValidSidFn valid_sid;
    OpenTokenFn open_token;
    KeySecFn key_sec;
    SetSdDaclFn set_sd_dacl;
    SetSdOwnerFn set_sd_owner;
} sec;

static int security_functions(void)
{
    HMODULE advapi;

    if (sec.loaded)
        return sec.loaded > 0;
    sec.loaded = -1;
    /* The registry imports have loaded the process's own advapi32 already:
     * take that copy. A 32-bit helper on a 64-bit Windows can run with the
     * file system redirection off, where the system folder's advapi32 is
     * the 64-bit one (the "Machine Type Mismatch" of XP and Server 2003
     * x64); WkclaimWinPrepare also loads these before it is turned off. */
    advapi = GetModuleHandleA("advapi32.dll");
    if (!advapi) {
        /* From the system folder by its full path, never the helper's own
         * or current folder. */
        char path[MAX_PATH];
        UINT len = GetSystemDirectoryA(path, MAX_PATH - 14);

        if (!len || len >= MAX_PATH - 14)
            return 0;
        strcpy(path + len, "\\advapi32.dll");
        advapi = LoadLibraryA(path);
    }
    if (!advapi)
        return 0;
    sec.add_allowed = (AddAllowedFn)GetProcAddress(advapi, "AddAccessAllowedAce");
    sec.alloc_sid = (AllocSidFn)GetProcAddress(advapi, "AllocateAndInitializeSid");
    sec.equal_sid = (EqualSidFn)GetProcAddress(advapi, "EqualSid");
    sec.free_sid = (FreeSidFn)GetProcAddress(advapi, "FreeSid");
    sec.get_ace = (GetAceFn)GetProcAddress(advapi, "GetAce");
    sec.get_file_sec = (GetFileSecFn)GetProcAddress(advapi, "GetFileSecurityA");
    sec.get_sd_dacl = (GetSdDaclFn)GetProcAddress(advapi, "GetSecurityDescriptorDacl");
    sec.get_sd_owner = (GetSdOwnerFn)GetProcAddress(advapi, "GetSecurityDescriptorOwner");
    sec.get_token = (GetTokenFn)GetProcAddress(advapi, "GetTokenInformation");
    sec.init_acl = (InitAclFn)GetProcAddress(advapi, "InitializeAcl");
    sec.init_sd = (InitSdFn)GetProcAddress(advapi, "InitializeSecurityDescriptor");
    sec.valid_sid = (ValidSidFn)GetProcAddress(advapi, "IsValidSid");
    sec.open_token = (OpenTokenFn)GetProcAddress(advapi, "OpenProcessToken");
    sec.key_sec = (KeySecFn)GetProcAddress(advapi, "RegGetKeySecurity");
    sec.set_sd_dacl = (SetSdDaclFn)GetProcAddress(advapi, "SetSecurityDescriptorDacl");
    sec.set_sd_owner = (SetSdOwnerFn)GetProcAddress(advapi, "SetSecurityDescriptorOwner");
    if (!sec.add_allowed || !sec.alloc_sid || !sec.equal_sid || !sec.free_sid || !sec.get_ace ||
        !sec.get_file_sec || !sec.get_sd_dacl || !sec.get_sd_owner || !sec.get_token ||
        !sec.init_acl || !sec.init_sd || !sec.valid_sid || !sec.open_token || !sec.key_sec ||
        !sec.set_sd_dacl || !sec.set_sd_owner)
        return 0;
    sec.loaded = 1;
    return 1;
}

/* Called only after trusted_open has loaded them. */
#define AddAccessAllowedAce sec.add_allowed
#define AllocateAndInitializeSid sec.alloc_sid
#define EqualSid sec.equal_sid
#define FreeSid sec.free_sid
#define GetAce sec.get_ace
#define GetFileSecurityA sec.get_file_sec
#define GetSecurityDescriptorDacl sec.get_sd_dacl
#define GetSecurityDescriptorOwner sec.get_sd_owner
#define GetTokenInformation sec.get_token
#define InitializeAcl sec.init_acl
#define InitializeSecurityDescriptor sec.init_sd
#define IsValidSid sec.valid_sid
#define OpenProcessToken sec.open_token
#define RegGetKeySecurity sec.key_sec
#define SetSecurityDescriptorDacl sec.set_sd_dacl
#define SetSecurityDescriptorOwner sec.set_sd_owner
#define CLAIM_FILE_LIMIT WKWDFX_MAX_DRIVER_SIZE
#define CLAIM_MAX 64
#define STEP_CLAIMED 101
#define STEP_MOVED 102
#define STEP_BEFORE_OPEN 110
#define STEP_OPENED 111
#define STEP_TRUST 120

static HKEY claim_hive = HKEY_LOCAL_MACHINE;
static const char *claim_path = "SOFTWARE\\WINWDM\\KmdfSetupClaims";
static int claim_noacl, claim_test;
static int fault_claim, fault_discard;

void WkclaimWinConfigure(HKEY hive, const char *key, int simulate_noacl)
{
    claim_hive = hive;
    claim_path = key;
    claim_noacl = simulate_noacl;
    claim_test = 1;
}

void WkclaimWinFaults(int fail_staged_claim, int fail_discard)
{
    fault_claim = fail_staged_claim;
    fault_discard = fail_discard;
}

typedef struct {
    PSID system, admins, user;
    unsigned char token[256];
} Trusted;

static int trusted_open(Trusted *t)
{
    SID_IDENTIFIER_AUTHORITY nt = {SECURITY_NT_AUTHORITY};
    HANDLE token;
    DWORD size;

    memset(t, 0, sizeof(*t));
    if (!security_functions())
        return 0;
    if (!AllocateAndInitializeSid(&nt, 1, SECURITY_LOCAL_SYSTEM_RID, 0, 0, 0, 0, 0, 0, 0, &t->system))
        return 0;
    if (!AllocateAndInitializeSid(&nt, 2, SECURITY_BUILTIN_DOMAIN_RID, DOMAIN_ALIAS_RID_ADMINS,
                                  0, 0, 0, 0, 0, 0, &t->admins))
        return 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return 0;
    if (GetTokenInformation(token, TokenUser, t->token, sizeof(t->token), &size))
        t->user = ((TOKEN_USER *)t->token)->User.Sid;
    CloseHandle(token);
    return t->user != NULL;
}

static void trusted_close(Trusted *t)
{
    if (t->system)
        FreeSid(t->system);
    if (t->admins)
        FreeSid(t->admins);
}

static int is_trusted(const Trusted *t, PSID sid)
{
    return sid && IsValidSid(sid) &&
           (EqualSid(sid, t->system) || EqualSid(sid, t->admins) ||
            (t->user && EqualSid(sid, t->user)));
}

/* 1 open to an untrusted principal, 0 closed, -1 unreadable. */
static int descriptor_open(const Trusted *t, PSECURITY_DESCRIPTOR sd, enum WktrustRole role)
{
    WktrustAce aces[CLAIM_MAX];
    PSID owner = NULL;
    PACL dacl = NULL;
    BOOL present = FALSE, defaulted;
    unsigned count = 0, i;

    if (!GetSecurityDescriptorOwner(sd, &owner, &defaulted) ||
        !GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted))
        return -1;
    if (present && dacl) {
        if (dacl->AceCount > CLAIM_MAX)
            return 1;
        for (i = 0; i < dacl->AceCount; ++i) {
            ACE_HEADER *head;

            if (!GetAce(dacl, i, (void **)&head))
                return -1;
            aces[count].type = head->AceType;
            aces[count].flags = head->AceFlags;
            aces[count].mask = 0;
            aces[count].trusted = 1;
            if (head->AceType == ACCESS_ALLOWED_ACE_TYPE) {
                ACCESS_ALLOWED_ACE *ace = (ACCESS_ALLOWED_ACE *)head;

                aces[count].mask = ace->Mask;
                aces[count].trusted = is_trusted(t, (PSID)&ace->SidStart);
            }
            ++count;
        }
    }
    return WktrustOpen(role, is_trusted(t, owner), present && dacl != NULL, aces, count);
}

/* The descriptor of a new claims key: owned by the Administrators group,
 * full control for SYSTEM and that group only (so that any administrator
 * can later remove the kit), inherited by subkeys, protected from the
 * parent's inheritable entries where Windows has them. The test build, run
 * by a user who is not an administrator, gives that user the access and
 * keeps the default owner. */
static int protected_descriptor(const Trusted *t, SECURITY_DESCRIPTOR *sd, PACL acl, DWORD size,
                                DWORD mask)
{
    DWORD version = GetVersion();
    unsigned i;

    if (!InitializeSecurityDescriptor(sd, SECURITY_DESCRIPTOR_REVISION) ||
        !InitializeAcl(acl, size, ACL_REVISION) ||
        !AddAccessAllowedAce(acl, ACL_REVISION, mask, t->system) ||
        !AddAccessAllowedAce(acl, ACL_REVISION, mask, t->admins) ||
        (claim_test && !AddAccessAllowedAce(acl, ACL_REVISION, mask, t->user)) ||
        (!claim_test && !SetSecurityDescriptorOwner(sd, t->admins, FALSE)))
        return 0;
    for (i = 0; i < acl->AceCount; ++i) {
        ACE_HEADER *head;

        if (!GetAce(acl, i, (void **)&head))
            return 0;
        head->AceFlags = OBJECT_INHERIT_ACE | CONTAINER_INHERIT_ACE;
    }
    if (!SetSecurityDescriptorDacl(sd, TRUE, acl, FALSE))
        return 0;
    if (!(version & 0x80000000UL) && (version & 0xFF) >= 5)
        sd->Control |= DACL_PROTECTED;
    return 1;
}

static int key_open(const Trusted *t, HKEY key)
{
    DWORD size = 0;
    unsigned char *sd;
    int open;

    RegGetKeySecurity(key, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, NULL, &size);
    if (!size || size > 65536 || !(sd = malloc(size)))
        return -1;
    if (RegGetKeySecurity(key, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, sd, &size) !=
        ERROR_SUCCESS) {
        open = -1;
    } else {
        /* The journal as it is made: owned by SYSTEM or the Administrators
         * group, changed by them alone. The user running the helper counts
         * only in the test build, which keeps its claims for that user. */
        Trusted production = *t;

        if (!claim_test)
            production.user = NULL;
        open = descriptor_open(&production, sd, WKTRUST_KEY);
    }
    free(sd);
    return open;
}

/* create: make the key when it is missing. Returns WKWDFX_OK with *key set,
 * WKWDFX_OK with *key NULL when it is missing and create is 0, or
 * WKWDFX_JOURNAL when the key exists but somebody other than an
 * administrator may change it. */
static int journal(int create, HKEY *key)
{
    Trusted t;
    SECURITY_DESCRIPTOR sd;
    SECURITY_ATTRIBUTES sa;
    unsigned char acl[256];
    DWORD disposition = REG_OPENED_EXISTING_KEY;
    LONG rc;
    int open, result = WKWDFX_JOURNAL;

    *key = NULL;
    if (!trusted_open(&t)) {
        trusted_close(&t);
        printf("Could not read the identity of this program's user.\n");
        return WKWDFX_JOURNAL;
    }
    if (create) {
        if (protected_descriptor(&t, &sd, (PACL)acl, sizeof(acl), KEY_ALL_ACCESS)) {
            sa.nLength = sizeof(sa);
            sa.lpSecurityDescriptor = &sd;
            sa.bInheritHandle = FALSE;
            rc = RegCreateKeyExA(claim_hive, claim_path, 0, NULL, REG_OPTION_NON_VOLATILE,
                                 KEY_ALL_ACCESS, &sa, key, &disposition);
        } else {
            rc = ERROR_INVALID_SECURITY_DESCR;
        }
    } else {
        rc = RegOpenKeyExA(claim_hive, claim_path, 0, KEY_ALL_ACCESS, key);
        if (rc == ERROR_FILE_NOT_FOUND) {
            *key = NULL;
            trusted_close(&t);
            return WKWDFX_OK;
        }
    }
    if (rc != ERROR_SUCCESS) {
        *key = NULL;
        printf("Could not open the KMDF Setup claims (error %ld).\n", (long)rc);
    } else if ((open = key_open(&t, *key)) != 0) {
        /* A key made now is read back too: its rights are what counts. */
        printf(open < 0 ? "Could not read the access rights of the KMDF Setup claims.\n"
                        : "Somebody other than an administrator may change the KMDF Setup claims; "
                          "they are not used.\n");
        RegCloseKey(*key);
        *key = NULL;
    } else {
        result = WKWDFX_OK;
    }
    trusted_close(&t);
    return result;
}

static int missing(DWORD error)
{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

static int busy(DWORD error)
{
    return error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION ||
           error == ERROR_ACCESS_DENIED;
}

#define OPEN_REPARSE_POINT 0x00200000UL

static int nt5(void)
{
    DWORD version = GetVersion();

    return !(version & 0x80000000UL) && (version & 0xFF) >= 5;
}

static int examine_handle(HANDLE file, WkclaimIdentity *id, DWORD *attrs)
{
    BY_HANDLE_FILE_INFORMATION info;

    if (!GetFileInformationByHandle(file, &info))
        return 0;
    *attrs = info.dwFileAttributes;
    id->volume = info.dwVolumeSerialNumber;
    id->index_high = info.nFileIndexHigh;
    id->index_low = info.nFileIndexLow;
    id->size_high = info.nFileSizeHigh;
    id->size_low = info.nFileSizeLow;
    return 1;
}

/* Open path so that nobody can write, rename or delete it while it is open. */
static enum WkclaimSeen examine(const char *path, DWORD access, HANDLE *file,
                                WkclaimIdentity *id, DWORD *attrs)
{
    DWORD error;

    *file = INVALID_HANDLE_VALUE;
    *attrs = GetFileAttributesA(path);
    if (*attrs == INVALID_FILE_ATTRIBUTES) {
        error = GetLastError();
        return missing(error) ? WKCLAIM_ABSENT : busy(error) ? WKCLAIM_LOCKED : WKCLAIM_FAILED;
    }
    if (*attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        return WKCLAIM_OPENED;
    /* Windows 2000 and later: open a reparse point itself, never its
     * target, so that a path swapped to one after the check above is seen
     * in the handle's attributes (NT 4.0 has none and knows no such flag). */
    *file = CreateFileA(path, access, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                        FILE_ATTRIBUTE_NORMAL | (nt5() ? OPEN_REPARSE_POINT : 0), NULL);
    if (*file == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        return missing(error) ? WKCLAIM_ABSENT : busy(error) ? WKCLAIM_LOCKED : WKCLAIM_FAILED;
    }
    if (!examine_handle(*file, id, attrs)) {
        CloseHandle(*file);
        *file = INVALID_HANDLE_VALUE;
        return WKCLAIM_FAILED;
    }
    return WKCLAIM_OPENED;
}

static int digest_handle(HANDLE file, unsigned char *digest)
{
    DWORD high, size, got;
    unsigned char *data;
    int ok;

    if (SetFilePointer(file, 0, NULL, FILE_BEGIN) != 0)
        return 0;
    size = GetFileSize(file, &high);
    if (size == INVALID_FILE_SIZE || high || size > CLAIM_FILE_LIMIT)
        return 0;
    data = malloc(size ? size : 1);
    if (!data)
        return 0;
    ok = !size || (ReadFile(file, data, size, &got, NULL) && got == size);
    if (ok)
        WkSha256(data, size, digest);
    free(data);
    return ok;
}

typedef struct {
    LONG status;
    ULONG_PTR information;
} IoStatus;
typedef LONG (WINAPI *SetInformationFn)(HANDLE, IoStatus *, void *, ULONG, int);
#define FILE_DISPOSITION_CLASS 13

/* Mark the open file for deletion, so that the file deleted is the file
 * verified; it goes when the handle is closed. */
static LONG delete_status(HANDLE file)
{
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    SetInformationFn set = ntdll ? (SetInformationFn)GetProcAddress(ntdll, "NtSetInformationFile") : NULL;
    IoStatus io;
    BOOLEAN yes = TRUE;

    return set ? set(file, &io, &yes, sizeof(yes), FILE_DISPOSITION_CLASS)
               : (LONG)0xC0000001UL;
}

static int delete_open(HANDLE file)
{
    return delete_status(file) >= 0;
}

/* Delete the new file this run made, through its handle; a failure names
 * the file left and the status, for Setup to show. */
static int discard_new(HANDLE file, const char *path)
{
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    SetInformationFn set = ntdll ? (SetInformationFn)GetProcAddress(ntdll, "NtSetInformationFile") : NULL;
    IoStatus io;
    BOOLEAN yes = TRUE;
    LONG status = (LONG)0xC0000001UL;

    if (set && !fault_discard)
        status = set(file, &io, &yes, sizeof(yes), FILE_DISPOSITION_CLASS);
    if (status >= 0)
        return 1;
    printf("Left in place: %s (the new file this run made, unclaimed; it could not be deleted, "
           "status 0x%08lX); delete it by hand before Setup runs again.\n", path,
           (unsigned long)status);
    return 0;
}

#define FILE_RENAME_CLASS 10

/* NtSetInformationFile for the rename; the host test puts its own here. */
static SetInformationFn rename_set;

/* Rename the open file (opened with DELETE) to target, never over an
 * existing file: FILE_RENAME_INFORMATION is a BOOLEAN ReplaceIfExists, the
 * root directory handle, the name's length in bytes and the name, here the
 * native DOS or UNC path of the target. */
static int rename_open(HANDLE file, const char *target)
{
    HMODULE ntdll = rename_set ? NULL : GetModuleHandleA("ntdll.dll");
    SetInformationFn set = rename_set ? rename_set
                           : ntdll ? (SetInformationFn)GetProcAddress(ntdll, "NtSetInformationFile")
                           : NULL;
    /* The name at offset 12 and 4 zero bytes after it, 8-byte aligned. */
    char name[WKCLAIM_PATH + sizeof("\\DosDevices\\UNC\\")];
    unsigned char store[40 + 2 * sizeof(name)];
    unsigned char *info = store + ((8 - ((ULONG_PTR)store & 7)) & 7);
    WCHAR *wide = (WCHAR *)(info + 12);
    ULONG length;
    IoStatus io;
    LONG status;
    int chars;

    if (!set || strlen(target) >= WKCLAIM_PATH || strlen(target) < 3)
        return 0;
    if (!WkwdfxNtRenamePath(name, sizeof(name), GetVersion(), target))
        return 0;
    chars = MultiByteToWideChar(CP_ACP, 0, name, -1, wide, sizeof(name));
    if (chars < 2)
        return 0;
    length = (ULONG)(chars - 1) * sizeof(WCHAR);
    memset(info, 0, 12);
    memcpy(info + 8, &length, sizeof(length));
    /* The buffer is the structure's size plus the name, as Microsoft's own
     * callers pass it (sizeof (FILE_RENAME_INFORMATION) + the name's
     * length), the bytes past the name zero: the WOW64 of XP x64 and
     * Server 2003 x64 refuses a 32-bit process's buffer of only the name's
     * offset plus its length with STATUS_INVALID_PARAMETER. */
    memset(info + 12 + length, 0, 4); /* the 4 bytes past the name in 16 + length */
    status = set(file, &io, info, 16 + length, FILE_RENAME_CLASS);
    if (status < 0)
        printf("NtSetInformationFile could not rename to %s (status 0x%08lx).\n",
               target, (unsigned long)status);
    return status >= 0;
}

/* The folders above a claimed path, held open on Windows 2000 and later
 * (NT 4.0 has no reparse points): each opened as itself, never through a
 * reparse point, checked by its handle to be a plain folder, and held
 * without sharing its deletion, so that none of them can be renamed or
 * swapped while the file below is opened, renamed or deleted. */
#define PIN_MAX (WKCLAIM_PATH / 2)
typedef struct {
    HANDLE folder[PIN_MAX];
    unsigned count;
} Pinned;

enum { PIN_OK = 1, PIN_REPARSE = 0, PIN_MISSING = -1, PIN_FAILED = -2 };

static void unpin(Pinned *pinned)
{
    while (pinned->count)
        CloseHandle(pinned->folder[--pinned->count]);
}

static int pin_folders(const char *path, Pinned *pinned)
{
    char walk[WKCLAIM_PATH];
    size_t base, i;
    BY_HANDLE_FILE_INFORMATION info;
    HANDLE folder;
    DWORD error, flags;

    pinned->count = 0;
    if (strlen(path) >= sizeof(walk))
        return PIN_FAILED;
    strcpy(walk, path);
    /* Skip the drive's root or \\server\share. */
    if (walk[0] && walk[1] == ':' && walk[2] == '\\') {
        base = 3;
    } else if (walk[0] == '\\' && walk[1] == '\\') {
        char *share = strchr(walk + 2, '\\');

        share = share ? strchr(share + 1, '\\') : NULL;
        if (!share)
            return PIN_FAILED;
        base = (size_t)(share - walk) + 1;
    } else {
        return PIN_FAILED;
    }
    flags = FILE_FLAG_BACKUP_SEMANTICS | (nt5() ? OPEN_REPARSE_POINT : 0);
    for (i = base; walk[i]; ++i) {
        if (walk[i] != '\\')
            continue;
        walk[i] = '\0';
        if (pinned->count == PIN_MAX) {
            unpin(pinned);
            return PIN_FAILED;
        }
        /* Listing access makes the hold count in the sharing of deletion:
         * held without sharing it, the folder cannot be opened for
         * deletion, so it cannot be renamed, removed or swapped. */
        folder = CreateFileA(walk, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, flags, NULL);
        error = folder == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
        walk[i] = '\\';
        if (folder == INVALID_HANDLE_VALUE) {
            unpin(pinned);
            return missing(error) ? PIN_MISSING : PIN_FAILED;
        }
        pinned->folder[pinned->count++] = folder;
        if (!GetFileInformationByHandle(folder, &info)) {
            unpin(pinned);
            return PIN_FAILED;
        }
        if ((info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
            !(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
            unpin(pinned);
            return PIN_REPARSE;
        }
    }
    return PIN_OK;
}

static int root_copy(char *out, const char *root)
{
    size_t len = strlen(root);

    if (len >= WKCLAIM_PATH)
        return 0;
    strcpy(out, root);
    while (len > 3 && out[len - 1] == '\\')
        out[--len] = '\0';
    return 1;
}

static int put_claim(HKEY key, const char *name, const WkclaimRecord *record)
{
    unsigned char data[WKCLAIM_SIZE];

    WkclaimEncode(record, data);
    return RegSetValueExA(key, name, 0, REG_BINARY, data, sizeof(data)) == ERROR_SUCCESS &&
           RegFlushKey(key) == ERROR_SUCCESS;
}

/* The new file a publication fills beside its target, in the kit folder:
 * the claims never name a file outside it. */
#define STAGED_SUFFIX ".KMDFNEW"
#define OWN_OWNER_FILE "WKWDFH.SYS"
#define OWN_BOOT_FILE "WKWDFB.SYS"

/* A new file at staged, made by this run alone (create only) and shared with
 * nobody, filled with the bytes of source; returned open for reading and
 * deletion, or INVALID_HANDLE_VALUE (a file this run made is deleted again
 * through its handle). */
static HANDLE fill_new(const char *source, const char *staged, DWORD *error)
{
    char buffer[4096];
    HANDLE in, out;
    DWORD got, put;
    int ok = 1;

    *error = ERROR_SUCCESS;
    in = CreateFileA(source, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (in == INVALID_HANDLE_VALUE) {
        *error = GetLastError();
        return INVALID_HANDLE_VALUE;
    }
    out = CreateFileA(staged, GENERIC_READ | GENERIC_WRITE | DELETE, 0, NULL, CREATE_NEW,
                      FILE_ATTRIBUTE_NORMAL, NULL);
    if (out == INVALID_HANDLE_VALUE) {
        *error = GetLastError();
        CloseHandle(in);
        return INVALID_HANDLE_VALUE;
    }
    for (;;) {
        if (!ReadFile(in, buffer, sizeof(buffer), &got, NULL)) {
            ok = 0;
            break;
        }
        if (!got)
            break;
        if (!WriteFile(out, buffer, got, &put, NULL) || put != got) {
            ok = 0;
            break;
        }
    }
    CloseHandle(in);
    if (!ok || !FlushFileBuffers(out)) {
        *error = ERROR_WRITE_FAULT;
        discard_new(out, staged);
        CloseHandle(out);
        return INVALID_HANDLE_VALUE;
    }
    return out;
}

static int place_pinned(const char *name, const char *source, const char *staged,
                        const char *target, const unsigned char *expected, unsigned long bytes,
                        WkwdfxWinStep on_step);

/* source: the file Setup unpacked in its private folder, outside the kit
 * folder; the claim names the new file beside target that this run fills
 * from it, and the target it becomes. */
static int place(const char *name, const char *source, const char *target, const char *root_in,
                 const char *boot, const unsigned char *expected, unsigned long bytes, WkwdfxWinStep on_step)
{
    char root[WKCLAIM_PATH], staged[WKCLAIM_PATH], full[WKCLAIM_PATH];
    Pinned to;
    DWORD length;
    int rc;

    /* The source in its full form (Setup passes its name in the private
     * folder, the current folder), checked and opened in that form. */
    length = *source ? GetFullPathNameA(source, sizeof(full), full, NULL) : 0;
    if (!length || length >= sizeof(full)) {
        printf("The source %s is not valid.\n", source);
        return WKWDFX_USAGE;
    }
    source = full;
    if (!WkclaimName(name) || !root_copy(root, root_in) ||
        strlen(target) + sizeof(STAGED_SUFFIX) > sizeof(staged)) {
        printf("The claim name or a path is not valid.\n");
        return WKWDFX_USAGE;
    }
    sprintf(staged, "%s" STAGED_SUFFIX, target);
    /* The source is the private folder's copy, never a file in the kit folder. */
    if (((!boot || !WkwdfxEqual(target, boot)) &&
         (!WkclaimUnder(target, root) || !WkclaimUnder(staged, root))) || WkwdfxEqual(source, root) ||
        WkclaimUnder(source, root)) {
        printf("The claim name or a path is not valid, or a path is not below %s.\n", root_in);
        return WKWDFX_USAGE;
    }
    /* Held from here to the end: the folders of the target. */
    if (pin_folders(target, &to) != PIN_OK) {
        printf("A folder on the way to %s is a reparse point or cannot be held.\n", target);
        return WKWDFX_WRITE;
    }
    rc = place_pinned(name, source, staged, target, expected, bytes, on_step);
    unpin(&to);
    return rc;
}

int WkclaimWinPlace(const char *name, const char *source, const char *target, const char *root,
                    WkwdfxWinStep on_step)
{
    return place(name, source, target, root, NULL, NULL, 0, on_step);
}

static int place_pinned(const char *name, const char *source, const char *staged,
                        const char *target, const unsigned char *expected, unsigned long bytes,
                        WkwdfxWinStep on_step)
{
    WkclaimRecord record, check;
    WkclaimIdentity id;
    unsigned char digest[32];
    DWORD attrs, type, size, error;
    HANDLE file;
    HKEY key;
    int rc;

    rc = journal(1, &key);
    if (rc != WKWDFX_OK)
        return rc;
    size = 0;
    if (RegQueryValueExA(key, name, NULL, &type, NULL, &size) != ERROR_FILE_NOT_FOUND) {
        printf("A claim named %s is still recorded; remove the framework first.\n", name);
        RegCloseKey(key);
        return WKWDFX_WRITE;
    }
    file = fill_new(source, staged, &error);
    if (file == INVALID_HANDLE_VALUE) {
        if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS)
            printf("Could not make %s: a file of that name is there (one left by an interrupted "
                   "Setup is never taken over: check it and delete it by hand).\n", staged);
        else
            printf("Could not make %s from %s (error %lu).\n", staged, source,
                   (unsigned long)error);
        RegCloseKey(key);
        return WKWDFX_WRITE;
    }
    if (!examine_handle(file, &id, &attrs) || !digest_handle(file, digest) ||
        (expected && (id.size_high || id.size_low != bytes || memcmp(expected, digest, 32)))) {
        discard_new(file, staged);
        CloseHandle(file);
        printf("Could not read %s.\n", staged);
        RegCloseKey(key);
        return WKWDFX_WRITE;
    }
    memset(&record, 0, sizeof(record));
    record.state = WKCLAIM_STAGED;
    memcpy(record.digest, digest, 32);
    record.id = id;
    strcpy(record.staged, staged);
    strcpy(record.target, target);
    /* The claim before the file is published, and the file published
     * through the handle that was hashed: nothing can take its place. */
    rc = WKWDFX_WRITE;
    if (fault_claim || !put_claim(key, name, &record)) {
        printf("Could not record the claim of %s.\n", target);
        discard_new(file, staged);
    } else {
        if (on_step)
            on_step(STEP_CLAIMED);
        if (!rename_open(file, target)) {
            printf("Could not publish %s.\n", target);
        } else {
            if (on_step)
                on_step(STEP_MOVED);
            if ((!expected || FlushFileBuffers(file)) && examine_handle(file, &check.id, &attrs)) {
                record.state = WKCLAIM_PUBLISHED;
                record.id = check.id;
                if (put_claim(key, name, &record))
                    rc = WKWDFX_OK;
            }
        }
    }
    CloseHandle(file);
    RegCloseKey(key);
    return rc;
}

/* One path of a claim: returns the verdict acted upon; *refused is set
 * when a folder above the path is a reparse point. Only the file goes:
 * no folder is removed for a claim. */
static enum WkclaimVerdict settle(const WkclaimRecord *record, const char *path,
                                  WkwdfxWinStep on_step, int *refused)
{
    WkclaimIdentity id;
    unsigned char digest[32];
    enum WkclaimSeen seen;
    enum WkclaimVerdict verdict;
    DWORD attrs;
    HANDLE file;
    Pinned pinned;
    int read = 0, pin;

    memset(&id, 0, sizeof(id));
    *refused = 0;
    pin = pin_folders(path, &pinned);
    if (pin == PIN_REPARSE) {
        *refused = 1;
        printf("Kept: %s (a folder on the way to it is a reparse point); its claim is kept.\n",
               path);
        return WKCLAIM_FOREIGN;
    }
    if (pin == PIN_MISSING)
        return WKCLAIM_GONE;
    if (pin != PIN_OK) {
        printf("Kept: %s (its folders could not be read); its claim is kept for another removal.\n",
               path);
        return WKCLAIM_RETRY;
    }
    seen = examine(path, GENERIC_READ | DELETE, &file, &id, &attrs);
    if (file != INVALID_HANDLE_VALUE) {
        if (on_step)
            on_step(STEP_OPENED);
        read = digest_handle(file, digest);
    }
    verdict = WkclaimJudge(record, seen, &id, attrs, read ? digest : NULL);
    if (verdict == WKCLAIM_DELETE && !delete_open(file)) {
        printf("Kept: %s (verified as Setup's file, but it could not be deleted); its claim is "
               "kept for another removal.\n", path);
        verdict = WKCLAIM_RETRY;
    } else if (verdict == WKCLAIM_DELETE) {
        printf("Removed %s.\n", path);
    } else if (verdict == WKCLAIM_FOREIGN) {
        printf("Left in place: %s (not the file Setup placed).\n", path);
    } else if (verdict == WKCLAIM_AMBIGUOUS) {
        printf("Kept: %s (Setup's bytes under another file identity, as a publication "
               "interrupted on a FAT drive leaves it); check it and delete it by hand.\n", path);
    } else if (verdict == WKCLAIM_RETRY) {
        printf("Kept: %s (in use or unreadable); its claim is kept for another removal.\n", path);
    }
    if (file != INVALID_HANDLE_VALUE)
        CloseHandle(file);
    unpin(&pinned);
    return verdict;
}


/* NT 3.1 and 3.50 dereference output pointers that later systems allow
 * to be NULL. Copy the counts only after a successful query. */
static LONG own_key_info(HKEY key, DWORD *children, DWORD *values)
{
    char class_name[MAX_PATH];
    DWORD class_size = sizeof(class_name);
    DWORD subkeys, subkey_size, class_max, value_count, name_size, data_size, security_size;
    FILETIME written;
    LONG rc = RegQueryInfoKeyA(key, class_name, &class_size, NULL, &subkeys, &subkey_size,
                              &class_max, &value_count, &name_size, &data_size,
                              &security_size, &written);

    if (rc == ERROR_SUCCESS) {
        if (children)
            *children = subkeys;
        if (values)
            *values = value_count;
    }
    return rc;
}

/* Delete the claims key and its empty parents below the hive's first level. */
static void drop_empty_keys(void)
{
    char path[WKCLAIM_PATH];
    char *cut;
    HKEY key;
    DWORD subkeys, values;

    if (strlen(claim_path) >= sizeof(path))
        return;
    strcpy(path, claim_path);
    while ((cut = strrchr(path, '\\')) != NULL) {
        if (RegOpenKeyExA(claim_hive, path, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
            return;
        if (own_key_info(key, &subkeys, &values) != ERROR_SUCCESS)
            subkeys = 1;
        RegCloseKey(key);
        if (subkeys || values || RegDeleteKeyA(claim_hive, path) != ERROR_SUCCESS)
            return;
        *cut = '\0';
    }
}

static int cleanup_claims(const char *root_in, unsigned keep, const char *boot,
                          WkwdfxWinStep on_step)
{
    char root[WKCLAIM_PATH], probe[WKCLAIM_PATH + 2];
    char names[CLAIM_MAX][WKCLAIM_NAME];
    unsigned char data[WKCLAIM_SIZE + 1];
    unsigned count = 0, i;
    WkclaimRecord record;
    HKEY key;
    DWORD index, len, type, size, values;
    int rc, retry = 0, ambiguous = 0, failed = 0;

    if (!root_copy(root, root_in) || strlen(root) + 2 >= sizeof(probe)) {
        printf("The kit folder is not valid.\n");
        return WKWDFX_USAGE;
    }
    sprintf(probe, "%s\\x", root);
    if (!WkclaimUnder(probe, root)) {
        printf("The kit folder is not valid.\n");
        return WKWDFX_USAGE;
    }
    rc = journal(0, &key);
    if (rc != WKWDFX_OK || !key)
        return rc;
    for (index = 0; count < CLAIM_MAX; ++index) {
        len = WKCLAIM_NAME;
        rc = RegEnumValueA(key, index, names[count], &len, NULL, NULL, NULL, NULL);
        if (rc == ERROR_NO_MORE_ITEMS)
            break;
        if (rc == ERROR_SUCCESS)
            ++count;
        else
            failed = 1; /* a name too long for a claim is never deleted */
    }
    for (i = 0; i < count; ++i) {
        int is_boot = WkwdfxEqual(OWN_BOOT_FILE, names[i]);

        if ((keep & 1 && WkwdfxEqual(OWN_OWNER_FILE, names[i])) || (keep & 2 && is_boot))
            continue;
        size = sizeof(data);
        if (on_step)
            on_step(STEP_BEFORE_OPEN);
        if (RegQueryValueExA(key, names[i], NULL, &type, data, &size) != ERROR_SUCCESS) {
            failed = 1;
            continue;
        }
        if (type != REG_BINARY || !WkclaimDecode(&record, data, size)) {
            printf("The claim %s is not readable; it was dropped and no file was removed for it.\n",
                   names[i]);
        } else if (!WkclaimOwnPaths(&record, root, is_boot ? boot : NULL)) {
            printf("The claim %s names a file outside %s; that file was left in place.\n",
                   names[i], root);
        } else {
            int refused_target, refused_staged;
            enum WkclaimVerdict a = settle(&record, record.target, on_step, &refused_target);
            enum WkclaimVerdict s = settle(&record, record.staged, on_step, &refused_staged);

            if (a == WKCLAIM_AMBIGUOUS || s == WKCLAIM_AMBIGUOUS)
                ambiguous = 1;
            if (a == WKCLAIM_RETRY || s == WKCLAIM_RETRY)
                retry = 1;
            /* A path behind a reparse folder was not examined: its claim stays. */
            if (refused_target || refused_staged)
                retry = 1;
            if (a == WKCLAIM_AMBIGUOUS || s == WKCLAIM_AMBIGUOUS ||
                a == WKCLAIM_RETRY || s == WKCLAIM_RETRY || refused_target || refused_staged)
                continue;
        }
        if (RegDeleteValueA(key, names[i]) != ERROR_SUCCESS)
            failed = 1;
    }
    if (RegFlushKey(key) != ERROR_SUCCESS)
        failed = 1;
    values = 1;
    own_key_info(key, NULL, &values);
    RegCloseKey(key);
    if (!values && !failed && !retry && !ambiguous)
        drop_empty_keys();
    if (failed)
        return WKWDFX_WRITE;
    if (ambiguous)
        return WKWDFX_RECOVER;
    return retry ? WKWDFX_LOCKED : WKWDFX_OK;
}

int WkclaimWinCleanup(const char *root, WkwdfxWinStep on_step)
{
    return cleanup_claims(root, 0, NULL, on_step);
}

static size_t root_length(const char *path)
{
    const char *p;

    if (path[0] && path[1] == ':' && path[2] == '\\')
        return 3;
    if (path[0] == '\\' && path[1] == '\\') {
        p = strchr(path + 2, '\\');
        if (p && (p = strchr(p + 1, '\\')) != NULL)
            return (size_t)(p - path) + 1;
    }
    return 0;
}

/* 1 open, 0 closed, -1 unreadable. */
static int path_open(const Trusted *t, const char *path, enum WktrustRole role)
{
    DWORD size = 0;
    unsigned char *sd;
    int open = -1;

    GetFileSecurityA(path, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, NULL, 0, &size);
    if (!size || size > 65536 || !(sd = malloc(size)))
        return -1;
    if (GetFileSecurityA(path, OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, sd, size, &size))
        open = descriptor_open(t, sd, role);
    free(sd);
    return open;
}

int WkclaimWinTrust(int count, char **paths, WkwdfxWinStep on_step)
{
    char root[WKCLAIM_PATH], walk[WKCLAIM_PATH];
    DWORD flags = 0, attrs;
    size_t base;
    Trusted t;
    enum WktrustRole role;
    int i, open, rc = WKWDFX_OK;

    if (count < 1 || strlen(paths[0]) >= sizeof(root) || !(base = root_length(paths[0]))) {
        printf("Usage: WKWDFX trust PATH...\n");
        return WKWDFX_USAGE;
    }
    if (on_step)
        on_step(STEP_TRUST);
    memcpy(root, paths[0], base);
    root[base] = '\0';
    if (claim_noacl || !GetVolumeInformationA(root, NULL, 0, NULL, NULL, &flags, NULL, 0) ||
        !(flags & FS_PERSISTENT_ACLS)) {
        printf("%s keeps no access rights (a FAT drive, for example): any user may change the kit.\n",
               root);
        return WKWDFX_TRUST_NOACL;
    }
    if (!trusted_open(&t)) {
        trusted_close(&t);
        printf("Could not read the identity of this program's user.\n");
        return WKWDFX_TRUST_OPEN;
    }
    for (i = 0; i < count && rc == WKWDFX_OK; ++i) {
        if (strlen(paths[i]) >= sizeof(walk) || root_length(paths[i]) != base ||
            strnicmp(paths[i], root, base)) {
            printf("%s is not on the drive of %s.\n", paths[i], paths[0]);
            rc = WKWDFX_USAGE;
            break;
        }
        strcpy(walk, paths[i]);
        attrs = GetFileAttributesA(walk);
        role = attrs & FILE_ATTRIBUTE_DIRECTORY ? WKTRUST_EXEC_DIR : WKTRUST_FILE;
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            DWORD error = GetLastError();
            char *cut = strrchr(walk, '\\');

            if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) {
                printf("Could not read %s.\n", walk);
                rc = WKWDFX_TRUST_OPEN;
                break;
            }
            /* Not there yet: its folder is read as the folder of a program. */
            if (cut && (size_t)(cut - walk) >= base)
                *cut = '\0';
            else
                memcpy(walk, root, base + 1);
            role = WKTRUST_EXEC_DIR;
        }
        /* The path, then every folder above it up to the drive's root. */
        for (;;) {
            char *cut;

            attrs = GetFileAttributesA(walk);
            open = attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_REPARSE_POINT)
                       ? 1 : path_open(&t, walk, role);
            if (open || strlen(walk) <= base)
                break;
            cut = strrchr(walk, '\\');
            if (cut && (size_t)(cut - walk) >= base)
                *cut = '\0';
            else
                memcpy(walk, root, base + 1);
            role = WKTRUST_ANCESTOR;
        }
        if (open) {
            printf(open < 0 ? "Could not read the access rights of %s.\n"
                            : "Users who are not administrators may change %s.\n", walk);
            rc = WKWDFX_TRUST_OPEN;
        }
    }
    trusted_close(&t);
    if (rc == WKWDFX_OK)
        printf("Only administrators can change the kit's programs and folders.\n");
    return rc;
}

/* Record 0101. The first record owns the shared registration and KMDF
 * directory. Two other records hold the current and previous (or staged)
 * upgrade. A slot stays reserved while its boot or either service image uses it. */
#define OWN_JOURNAL_PARENT "SOFTWARE\\WINWDM"
#define OWN_JOURNAL OWN_JOURNAL_PARENT "\\KmdfOwnSetup"
#define OWN_CONTROL "SYSTEM\\CurrentControlSet\\Control\\WkWdf"
#define OWN_BUILDS OWN_CONTROL "\\Builds"
#define OWN_LIBRARY OWN_CONTROL "\\Kmdf\\KmdfLibrary\\Versions\\1"
#define OWN_SERVICE "SYSTEM\\CurrentControlSet\\Services\\WkWdf01000"
#define OWN_OWNER_NAME "WkWdfH"
#define OWN_OWNER "SYSTEM\\CurrentControlSet\\Services\\" OWN_OWNER_NAME
#define OWN_BOOT_NAME "WkWdfBoot"
#define OWN_BOOT "SYSTEM\\CurrentControlSet\\Services\\" OWN_BOOT_NAME
#define OWN_BOOT_IMAGE "System32\\Drivers\\" OWN_BOOT_FILE
#define OWN_BOOT_LEGACY_IMAGE "\\SystemRoot\\" OWN_BOOT_IMAGE
#define OWN_SESSION "SYSTEM\\CurrentControlSet\\Control\\Session Manager"
#define OWN_RECORD_NAME "Prepared"
#define OWN_BOOT_PHASE "BootRemoval"
#define OWN_RECORD_VERSION 3
#define OWN_REG_MAX 32
#define OWN_AMD64_EXTRAS (1 + WKWDFX_OWN_AMD64_STUBS)
#define OWN_KEY_COUNT 10
#define STEP_BOOT_RETIRING 178
#define STEP_BOOT_DISABLED 179

typedef struct {
    DWORD version, count;
    char root[WKCLAIM_PATH];
    WkwdfxOwnManifest manifest;
    WkwdfxImage images[WKWDFX_FILE_COUNT];
    WkclaimIdentity kmdf_id, build_id;
    DWORD set_route, owner, made_kmdf, made_build, new_keys;
    WkclaimIdentity owner_dir_id;
    DWORD made_owner_dir;
    DWORD extra_sizes[OWN_AMD64_EXTRAS];
    unsigned char extra_sha256[OWN_AMD64_EXTRAS][32];
} OwnRecord;

/* The earlier development installer can still be removed using its receipts. */
typedef struct {
    DWORD version, count;
    char root[WKCLAIM_PATH];
    struct {
        unsigned machine;
        unsigned long sequence, serves_min, serves_max, sizes[3];
        unsigned char sha256[3][32];
    } manifest;
    WkwdfxImage images[WKWDFX_FILE_COUNT];
    WkclaimIdentity kmdf_id, build_id;
    DWORD set_route, owner, made_kmdf, made_build, new_keys;
} OwnRecordV1;

static const char *const own_slots[] = {"", "\\Upgrade0", "\\Upgrade1"};
#define OWN_SLOTS (sizeof(own_slots) / sizeof(own_slots[0]))

typedef struct {
    const char *key, *name;
    DWORD type, bytes, number;
    const void *data;
} OwnValue;

static const char *const own_files[] = {
    "WDFLDR.SYS", "WDF01000.SYS", OWN_OWNER_FILE, OWN_BOOT_FILE,
    "OWN.MET", "WKS600L.SYS", "WKS600U.SYS"
};

static unsigned own_total(const OwnRecord *r)
{
    return r->manifest.machine == 0x8664 ?
           sizeof(own_files) / sizeof(own_files[0]) : r->count;
}

static unsigned long own_size(const OwnRecord *r, unsigned i)
{
    return i < WKWDFX_OWN_FILES ? r->manifest.sizes[i] : r->extra_sizes[i - WKWDFX_OWN_FILES];
}

static const unsigned char *own_hash(const OwnRecord *r, unsigned i)
{
    return i < WKWDFX_OWN_FILES ? r->manifest.sha256[i] : r->extra_sha256[i - WKWDFX_OWN_FILES];
}

static int own_same_payload(const OwnRecord *a, const OwnRecord *b)
{
    return !memcmp(&a->manifest, &b->manifest, sizeof(a->manifest)) &&
           !memcmp(a->extra_sizes, b->extra_sizes, sizeof(a->extra_sizes)) &&
           !memcmp(a->extra_sha256, b->extra_sha256, sizeof(a->extra_sha256));
}

static LONG own_get(const char *path, const char *name, DWORD *type, void *data, DWORD *size)
{
    HKEY key;
    LONG rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &key);

    if (rc == ERROR_SUCCESS) {
        rc = RegQueryValueExA(key, name, NULL, type, data, size);
        RegCloseKey(key);
    }
    return rc;
}

static LONG own_compare_at(HKEY key, const OwnValue *value)
{
    DWORD type, size;
    unsigned char bytes[WKCLAIM_PATH + 4];
    LONG rc;

    size = sizeof(bytes);
    rc = RegQueryValueExA(key, value->name, NULL, &type, bytes, &size);
    if (rc != ERROR_SUCCESS)
        return rc;
    if (type == REG_SZ && value->type == REG_SZ &&
        !strcmp(value->key, OWN_BOOT) && !strcmp(value->name, "ImagePath") &&
        !strcmp(value->data, OWN_BOOT_IMAGE) &&
        size == sizeof(OWN_BOOT_LEGACY_IMAGE) &&
        !memcmp(bytes, OWN_BOOT_LEGACY_IMAGE, size))
        return ERROR_SUCCESS;
    if (type != value->type || size != value->bytes)
        return ERROR_ALREADY_EXISTS;
    if (type == REG_SZ || type == REG_EXPAND_SZ)
        return size && !bytes[size - 1] && WkwdfxEqual((const char *)bytes, value->data)
               ? ERROR_SUCCESS : ERROR_ALREADY_EXISTS;
    return !memcmp(bytes, value->data, size) ? ERROR_SUCCESS : ERROR_ALREADY_EXISTS;
}

static LONG own_compare(const OwnValue *value)
{
    HKEY key;
    LONG rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, value->key, 0, KEY_QUERY_VALUE, &key);

    if (rc == ERROR_SUCCESS) {
        rc = own_compare_at(key, value);
        RegCloseKey(key);
    }
    return rc;
}

static int own_put(const OwnValue *value)
{
    HKEY key;
    DWORD size = 0;
    int result = 0;
    LONG rc = RegCreateKeyExA(HKEY_LOCAL_MACHINE, value->key, 0, NULL,
                              REG_OPTION_NON_VOLATILE, KEY_QUERY_VALUE | KEY_SET_VALUE,
                              NULL, &key, NULL);

    if (rc != ERROR_SUCCESS) {
        printf("RegCreateKeyExA failed for %s (status %ld).\n", value->key, (long)rc);
        return 0;
    }
    rc = RegQueryValueExA(key, value->name, NULL, NULL, NULL, &size);
    if (rc == ERROR_FILE_NOT_FOUND)
        rc = RegSetValueExA(key, value->name, 0, value->type, value->data, value->bytes);
    else if (rc == ERROR_SUCCESS)
        rc = ERROR_ALREADY_EXISTS;
    if (rc == ERROR_SUCCESS) {
        rc = RegFlushKey(key);
        result = rc == ERROR_SUCCESS ? 1 : -1;
    }
    if (rc != ERROR_SUCCESS)
        printf("Could not write or flush own KMDF value %s under %s (status %ld).\n",
               value->name, value->key, (long)rc);
    RegCloseKey(key);
    return result;
}

static void own_keys(const char *buildkey, const char **keys)
{
    keys[0] = buildkey;
    keys[1] = OWN_BUILDS;
    keys[2] = OWN_SERVICE;
    keys[3] = OWN_OWNER;
    keys[4] = OWN_LIBRARY;
    keys[5] = OWN_CONTROL "\\Kmdf\\KmdfLibrary\\Versions";
    keys[6] = OWN_CONTROL "\\Kmdf\\KmdfLibrary";
    keys[7] = OWN_CONTROL "\\Kmdf";
    keys[8] = OWN_CONTROL;
    keys[9] = OWN_BOOT;
}

static int own_drop(const OwnValue *value)
{
    HKEY key;
    LONG rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, value->key, 0,
                           KEY_QUERY_VALUE | KEY_SET_VALUE, &key);

    if (rc != ERROR_SUCCESS)
        return rc == ERROR_FILE_NOT_FOUND;
    rc = own_compare_at(key, value);
    if (rc == ERROR_SUCCESS) {
        rc = RegDeleteValueA(key, value->name);
        if (rc == ERROR_SUCCESS)
            rc = RegFlushKey(key);
    }
    RegCloseKey(key);
    return rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND;
}

static int own_key_absent(const char *path)
{
    HKEY key;
    LONG rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key);

    if (rc == ERROR_SUCCESS)
        RegCloseKey(key);
    return rc == ERROR_FILE_NOT_FOUND;
}

/* Shared keys can outlive the values Setup claimed in them. */
static int own_empty_key(const char *path, int shared)
{
    HKEY key;
    DWORD children, values;
    LONG rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_READ, &key);

    if (rc == ERROR_SUCCESS) {
        rc = own_key_info(key, &children, &values);
        RegCloseKey(key);
        if (rc == ERROR_SUCCESS) {
            if (children || values)
                return shared;
            rc = RegDeleteKeyA(HKEY_LOCAL_MACHINE, path);
        }
    }
    return rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND;
}

static void own_value(OwnValue *v, const char *key, const char *name, DWORD type,
                      DWORD number, const void *data)
{
    v->key = key;
    v->name = name;
    v->type = type;
    v->number = number;
    v->data = type == REG_DWORD ? &v->number : data;
    v->bytes = type == REG_DWORD ? sizeof(DWORD) :
               type == REG_BINARY ? 32 : strlen((const char *)data) + 1;
}

#define OWN_OWNER_VALUES 4

static void own_owner_values(OwnValue *v, const char *owner_path, DWORD start)
{
    own_value(v++, OWN_OWNER, "Type", REG_DWORD, SERVICE_KERNEL_DRIVER, NULL);
    own_value(v++, OWN_OWNER, "Start", REG_DWORD, start, NULL);
    own_value(v++, OWN_OWNER, "ErrorControl", REG_DWORD, SERVICE_ERROR_NORMAL, NULL);
    own_value(v, OWN_OWNER, "ImagePath", REG_SZ, 0, owner_path);
}

static void own_publisher_values(OwnValue *v, DWORD start)
{
    own_value(v++, OWN_BOOT, "Type", REG_DWORD, SERVICE_KERNEL_DRIVER, NULL);
    own_value(v++, OWN_BOOT, "ErrorControl", REG_DWORD, SERVICE_ERROR_NORMAL, NULL);
    own_value(v++, OWN_BOOT, "ImagePath", REG_SZ, 0, OWN_BOOT_IMAGE);
    /* Adopted device services start after the boot bus extenders. */
    own_value(v++, OWN_BOOT, "Group", REG_SZ, 0, "Boot Bus Extender");
    own_value(v, OWN_BOOT, "Start", REG_DWORD, start, NULL);
}

#define OWN_PUBLISHER_VALUES 5

static unsigned own_build_count(const OwnRecord *r)
{
    return 9 + (r->owner ? 4 : 0) + (r->manifest.sizes[WKWDFX_OWN_PUBLISHER] ? 2 : 0);
}

static unsigned own_values(const OwnRecord *r, OwnValue *v, const char *buildkey,
                           const char *ntroot, const char *owner_path, const char *id,
                           DWORD publisher_start, DWORD owner_start)
{
    const WkwdfxOwnManifest *m = &r->manifest;
    OwnValue *start = v;

    own_value(v++, buildkey, "WdfLdrSize", REG_DWORD, m->sizes[0], NULL);
    own_value(v++, buildkey, "WdfLdrSha256", REG_BINARY, 0, m->sha256[0]);
    own_value(v++, buildkey, "WdfLdrEntryRva", REG_DWORD, r->images[0].entry_rva, NULL);
    own_value(v++, buildkey, "WdfLdrImageSize", REG_DWORD, r->images[0].size, NULL);
    own_value(v++, buildkey, "Wdf01000Size", REG_DWORD, m->sizes[1], NULL);
    own_value(v++, buildkey, "Wdf01000Sha256", REG_BINARY, 0, m->sha256[1]);
    own_value(v++, buildkey, "Wdf01000EntryRva", REG_DWORD, r->images[1].entry_rva, NULL);
    own_value(v++, buildkey, "Wdf01000ImageSize", REG_DWORD, r->images[1].size, NULL);
    own_value(v++, buildkey, "BuildSequence", REG_DWORD, m->sequence, NULL);
    if (r->owner) {
        own_value(v++, buildkey, "OwnerServesMin", REG_DWORD, m->serves_min, NULL);
        own_value(v++, buildkey, "OwnerServesMax", REG_DWORD, m->serves_max, NULL);
        own_value(v++, buildkey, "OwnerSize", REG_DWORD, m->sizes[WKWDFX_OWN_OWNER], NULL);
        own_value(v++, buildkey, "OwnerSha256", REG_BINARY, 0, m->sha256[WKWDFX_OWN_OWNER]);
    }
    if (m->sizes[WKWDFX_OWN_PUBLISHER]) {
        own_value(v++, buildkey, "BootSize", REG_DWORD, m->sizes[WKWDFX_OWN_PUBLISHER], NULL);
        own_value(v++, buildkey, "BootSha256", REG_BINARY, 0, m->sha256[WKWDFX_OWN_PUBLISHER]);
    }
    if (r->owner) {
        own_owner_values(v, owner_path, owner_start);
        v += OWN_OWNER_VALUES;
    }
    if (m->sizes[WKWDFX_OWN_PUBLISHER]) {
        own_publisher_values(v, publisher_start);
        v += OWN_PUBLISHER_VALUES;
    }
    own_value(v++, OWN_SERVICE, "Type", REG_DWORD, 1, NULL);
    own_value(v++, OWN_SERVICE, "Start", REG_DWORD, 3, NULL);
    own_value(v++, OWN_SERVICE, "ErrorControl", REG_DWORD, 1, NULL);
    own_value(v++, OWN_LIBRARY, "Service", REG_SZ, 0, "WkWdf01000");
    own_value(v++, OWN_CONTROL, "KitRoot", REG_SZ, 0, ntroot);
    if (r->set_route)
        own_value(v++, OWN_CONTROL, "Route", REG_SZ, 0, "own");
    own_value(v++, OWN_CONTROL, "ActiveBuild", REG_SZ, 0, id);
    return (unsigned)(v - start);
}

static unsigned own_native_machine(void)
{
    typedef void (WINAPI *SystemInfoFn)(LPSYSTEM_INFO);
    HMODULE kernel = GetModuleHandleA("kernel32.dll");
    SystemInfoFn native = (SystemInfoFn)GetProcAddress(kernel, "GetNativeSystemInfo");
    SYSTEM_INFO system;

    if (!native)
        native = (SystemInfoFn)GetProcAddress(kernel, "GetSystemInfo");
    if (!native)
        return 0;
    native(&system);
    switch (system.wProcessorArchitecture) {
    case 0: return 0x14c;  /* PROCESSOR_ARCHITECTURE_INTEL */
    case 9: return 0x8664; /* PROCESSOR_ARCHITECTURE_AMD64 */
    default: return 0;
    }
}

static unsigned (*own_machine)(void) = own_native_machine;

static const char *own_journal_root(void)
{
    return own_machine() == 0x8664 ? OWN_JOURNAL_PARENT "\\KmdfOwnSetup64" : OWN_JOURNAL;
}

static int own_journal_path(char *path, unsigned slot, int files)
{
    return slot < OWN_SLOTS &&
           WkclaimJournalPath(path, claim_test ? claim_path : own_journal_root(),
                              own_slots[slot], files ? "\\OwnFiles" : "");
}

static int own_journal(unsigned slot, int files, int create, HKEY *key)
{
    char path[WKCLAIM_PATH];
    const char *saved = claim_path;
    int rc;

    if (!own_journal_path(path, slot, files))
        return WKWDFX_JOURNAL;
    claim_path = path;
    rc = journal(create, key);
    claim_path = saved;
    return rc;
}

static int own_owner_dir(char *path, const char *kmdf, unsigned machine)
{
    size_t len;

    /* The first owner's service path stays fixed across upgrades. */
    if (machine == 0x8664)
        return WkwdfxPath(path, kmdf, "amd64");
    len = strlen(kmdf);
    if (len >= WKCLAIM_PATH)
        return 0;
    memcpy(path, kmdf, len + 1);
    return 1;
}

static int own_target(char *path, const OwnRecord *r, unsigned slot, unsigned file,
                      const char *kmdf, const char *directory)
{
    char owner_dir[WKCLAIM_PATH];

    if (!slot && file == WKWDFX_OWN_OWNER) {
        if (!own_owner_dir(owner_dir, kmdf, r->manifest.machine))
            return 0;
        directory = owner_dir;
    }
    return WkwdfxPath(path, directory, own_files[file]);
}

static int own_plan(const OwnRecord *r, char *kmdf, char *directory, char *buildkey,
                    char *ntroot, char *owner_path, char *id)
{
    char probe[WKCLAIM_PATH];

    if (!WkwdfxOwnBuildId(id, r->manifest.machine, r->manifest.sequence) ||
        r->root[1] != ':' || !WkwdfxPath(kmdf, r->root, "KMDF") ||
        !WkclaimUnder(kmdf, r->root) || !WkwdfxPath(directory, kmdf, id) ||
        !WkwdfxPath(buildkey, OWN_BUILDS, id))
        return 0;
    sprintf(ntroot, "\\??\\%s", r->root);
    owner_path[0] = '\0';
    if (r->owner) {
        if (!own_target(probe, r, 0, WKWDFX_OWN_OWNER, kmdf, directory) || strlen(probe) + 4 >= WKCLAIM_PATH)
            return 0;
        sprintf(owner_path, "\\??\\%s", probe);
    }
    return 1;
}

/* Read the actual input PE, independently of the manifest. The publication
 * then checks the digest again through the handle that is renamed. */
static int own_input(const char *path, unsigned long bytes, WkwdfxBlob *blob)
{
    HANDLE file;
    WkclaimIdentity identity;
    DWORD attrs, got;
    unsigned char *data;
    int ok;

    if (examine(path, GENERIC_READ, &file, &identity, &attrs) != WKCLAIM_OPENED)
        return 0;
    if (file == INVALID_HANDLE_VALUE)
        return 0;
    data = malloc(bytes);
    ok = data && !identity.size_high && identity.size_low == bytes &&
         !(attrs & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) &&
         ReadFile(file, data, bytes, &got, NULL) && got == bytes;
    CloseHandle(file);
    if (!ok) {
        free(data);
        return 0;
    }
    blob->data = data;
    blob->size = bytes;
    return 1;
}

static int own_driver_path(char *path, const char *name)
{
    char system[WKCLAIM_PATH], drivers[WKCLAIM_PATH];
    UINT len = GetSystemDirectoryA(system, sizeof(system));

    return len && len < sizeof(system) && WkwdfxPath(drivers, system, "Drivers") &&
           WkwdfxPath(path, drivers, name) && WkclaimUnder(path, system);
}

static int own_boot_path(char *path)
{
    return own_driver_path(path, OWN_BOOT_FILE);
}

static int own_boot_claim_path(char *path, const OwnRecord *r, unsigned slot)
{
    char id[WKWDFX_OWN_ID_SIZE];

    if (!own_boot_path(path))
        return 0;
    if (!slot)
        return 1;
    /* Session Manager cannot move the publisher from a kit on another volume. */
    if (!WkwdfxOwnBuildId(id, r->manifest.machine, r->manifest.sequence) ||
        strlen(path) + strlen(id) + 1 >= WKCLAIM_PATH)
        return 0;
    strcat(path, ".");
    strcat(path, id);
    return 1;
}

static int own_files_op(const OwnRecord *r, unsigned slot, const char *directory,
                        const char *kmdf, const char *source, unsigned keep,
                        WkwdfxWinStep on_step)
{
    const char *saved = claim_path;
    char path[WKCLAIM_PATH], input[WKCLAIM_PATH], output[WKCLAIM_PATH];
    char boot_path[WKCLAIM_PATH];
    const char *boot = NULL;
    unsigned i;
    int rc = WKWDFX_OK;

    if (r->manifest.sizes[WKWDFX_OWN_PUBLISHER]) {
        if (!own_boot_claim_path(boot_path, r, slot))
            return WKWDFX_OWNERSHIP;
        boot = boot_path;
    }
    if (!own_journal_path(path, slot, 1))
        return WKWDFX_JOURNAL;
    claim_path = path;
    if (!source) {
        rc = cleanup_claims(r->root, keep, boot, on_step);
    } else {
        for (i = 0; i < own_total(r) && rc == WKWDFX_OK; ++i) {
            if (!WkwdfxPath(input, source, own_files[i]) ||
                !own_target(output, r, slot, i, kmdf, directory)) {
                rc = WKWDFX_USAGE;
                break;
            }
            rc = place(own_files[i], input, i == WKWDFX_OWN_PUBLISHER && boot ? boot : output, r->root,
                       i == WKWDFX_OWN_PUBLISHER ? boot : NULL, own_hash(r, i),
                       own_size(r, i), on_step);
            if (rc == WKWDFX_OK && on_step)
                on_step(130 + i);
        }
    }
    claim_path = saved;
    return rc;
}

static int own_record_put(HKEY key, const OwnRecord *record)
{
    DWORD size = record->version == 2 ? offsetof(OwnRecord, owner_dir_id)
                                       : sizeof(*record);

    return RegSetValueExA(key, OWN_RECORD_NAME, 0, REG_BINARY,
                          (const BYTE *)record, size) == ERROR_SUCCESS &&
           RegFlushKey(key) == ERROR_SUCCESS;
}

static LONG own_record_decode(OwnRecord *record, DWORD size)
{
    if (size == sizeof(OwnRecordV1)) {
        OwnRecordV1 old;

        memcpy(&old, record, sizeof(old));
        if (old.version != 1 || old.owner > 1 ||
            old.count != WKWDFX_FILE_COUNT + old.owner)
            return ERROR_INVALID_DATA;
        memset(record, 0, sizeof(*record));
        record->version = 1; /* In-memory view for removal. */
        record->count = old.count;
        memcpy(record->root, old.root, sizeof(old.root));
        record->manifest.machine = old.manifest.machine;
        record->manifest.sequence = old.manifest.sequence;
        record->manifest.serves_min = old.manifest.serves_min;
        record->manifest.serves_max = old.manifest.serves_max;
        memcpy(record->manifest.sizes, old.manifest.sizes, sizeof(old.manifest.sizes));
        memcpy(record->manifest.sha256, old.manifest.sha256, sizeof(old.manifest.sha256));
        memcpy(record->images, old.images, sizeof(old.images));
        record->kmdf_id = old.kmdf_id;
        record->build_id = old.build_id;
        record->set_route = old.set_route;
        record->owner = old.owner;
        record->made_kmdf = old.made_kmdf;
        record->made_build = old.made_build;
        record->new_keys = old.new_keys;
    } else {
        if (size == offsetof(OwnRecord, owner_dir_id) && record->version == 2) {
            if (record->manifest.machine != 0x14c)
                return ERROR_INVALID_DATA;
            memset((char *)record + size, 0, sizeof(*record) - size);
        } else if (size != sizeof(*record) || record->version != OWN_RECORD_VERSION) {
            return ERROR_INVALID_DATA;
        }
        /* This flag records whether the installed route uses native services.
         * The owner's sequence range is in manifest.serves_min/serves_max. */
        if (record->owner > 1 || !!record->manifest.sizes[WKWDFX_OWN_PUBLISHER] != record->owner ||
               record->count != WKWDFX_FILE_COUNT + 2 * record->owner) {
            return ERROR_INVALID_DATA;
        }
    }
    if (!memchr(record->root, 0, sizeof(record->root)) || record->set_route > 1 ||
        record->made_kmdf > 1 || record->made_build > 1 ||
        record->made_owner_dir > 1 ||
        (record->made_owner_dir && record->manifest.machine != 0x8664) ||
        (record->manifest.machine == 0x8664 &&
         (!record->owner ||
          (record->extra_sizes[0] != WKWDFX_OWN_AMD64_MANIFEST_SIZE &&
           record->extra_sizes[0] != WKWDFX_OWN_MANIFEST_SIZE) ||
          !record->extra_sizes[1] || record->extra_sizes[1] > WKWDFX_MAX_DRIVER_SIZE ||
          !record->extra_sizes[2] || record->extra_sizes[2] > WKWDFX_MAX_DRIVER_SIZE)) ||
        (record->new_keys & ~((1UL << OWN_KEY_COUNT) - 1)))
        return ERROR_INVALID_DATA;
    return ERROR_SUCCESS;
}

static void own_hosted_manifest(WkwdfxOwnManifest *manifest)
{
    unsigned i;

    manifest->serves_min = 0;
    manifest->serves_max = 0;
    for (i = WKWDFX_FILE_COUNT; i < WKWDFX_OWN_FILES; ++i) {
        manifest->sizes[i] = 0;
        memset(manifest->sha256[i], 0, sizeof(manifest->sha256[i]));
    }
}

static LONG own_record_get(HKEY key, OwnRecord *record)
{
    DWORD type, size = sizeof(*record);
    LONG rc = RegQueryValueExA(key, OWN_RECORD_NAME, NULL, &type, (BYTE *)record, &size);

    if (rc != ERROR_SUCCESS)
        return rc;
    return type == REG_BINARY ? own_record_decode(record, size) : ERROR_INVALID_DATA;
}

static LONG own_boot_phase(HKEY key, enum WkclaimBootPhase *phase)
{
    DWORD value, type, size = sizeof(value);
    LONG rc = RegQueryValueExA(key, OWN_BOOT_PHASE, NULL, &type, (BYTE *)&value, &size);

    if (rc == ERROR_FILE_NOT_FOUND) {
        *phase = WKCLAIM_BOOT_UNRECORDED;
        return ERROR_SUCCESS;
    }
    if (rc != ERROR_SUCCESS)
        return rc;
    if (type != REG_DWORD || size != sizeof(value) ||
        (value != WKCLAIM_BOOT_RETIRING && value != WKCLAIM_BOOT_RETIRED &&
         value != WKCLAIM_BOOT_DETACHING))
        return ERROR_INVALID_DATA;
    *phase = (enum WkclaimBootPhase)value;
    return ERROR_SUCCESS;
}

static int own_put_boot_phase(HKEY key, DWORD phase)
{
    return RegSetValueExA(key, OWN_BOOT_PHASE, 0, REG_DWORD,
                          (const BYTE *)&phase, sizeof(phase)) == ERROR_SUCCESS &&
           RegFlushKey(key) == ERROR_SUCCESS;
}

static int own_claim(const OwnRecord *r, unsigned slot, unsigned i, const char *target,
                     WkclaimRecord *claim)
{
    unsigned char data[WKCLAIM_SIZE];
    DWORD type, size = sizeof(data);
    HKEY key;
    int ok;

    if (own_journal(slot, 1, 0, &key) != WKWDFX_OK || !key)
        return 0;
    ok = RegQueryValueExA(key, own_files[i], NULL, &type, data, &size) == ERROR_SUCCESS &&
         type == REG_BINARY && WkclaimDecode(claim, data, size) &&
         claim->state == WKCLAIM_PUBLISHED && WkwdfxEqual(claim->target, target) &&
         !claim->id.size_high && claim->id.size_low == own_size(r, i) &&
         !memcmp(claim->digest, own_hash(r, i), 32);
    RegCloseKey(key);
    return ok;
}

typedef struct {
    Pinned folders;
    HANDLE file;
} OwnFileHold;

static void own_release_file(OwnFileHold *hold)
{
    if (hold->file)
        CloseHandle(hold->file);
    unpin(&hold->folders);
}

static int own_hold_claim(const WkclaimRecord *claim, const char *path, OwnFileHold *hold)
{
    WkclaimIdentity id;
    HANDLE file;
    DWORD attrs;
    unsigned char digest[32];
    enum WkclaimSeen seen;

    if (pin_folders(path, &hold->folders) != PIN_OK)
        return 0;
    seen = examine(path, GENERIC_READ, &file, &id, &attrs);
    if (file != INVALID_HANDLE_VALUE) {
        if (digest_handle(file, digest) &&
            WkclaimJudge(claim, seen, &id, attrs, digest) == WKCLAIM_DELETE) {
            hold->file = file;
            return 1;
        }
        CloseHandle(file);
    }
    unpin(&hold->folders);
    return 0;
}

static int own_claim_matches(const WkclaimRecord *claim, const char *path)
{
    OwnFileHold hold = {0};
    int ok = own_hold_claim(claim, path, &hold);

    own_release_file(&hold);
    return ok;
}

static int own_verified(const OwnRecord *r, unsigned slot, const char *folder,
                        const char *kmdf, unsigned count)
{
    unsigned i;

    for (i = 0; i < own_total(r); ++i) {
        char path[WKCLAIM_PATH];
        WkclaimRecord claim;

        /* The two service images can move to their fixed paths. The other
         * build files, including the amd64 manifest and stubs, stay put. */
        if ((i == WKWDFX_OWN_OWNER || i == WKWDFX_OWN_PUBLISHER) && i >= count)
            continue;

        if (!(i == WKWDFX_OWN_PUBLISHER ? own_boot_claim_path(path, r, slot) :
              own_target(path, r, slot, i, kmdf, folder)) ||
            !own_claim(r, slot, i, path, &claim) || !own_claim_matches(&claim, path))
            return 0;
    }
    return 1;
}

/* Use a sibling and claim its identity before publishing the directory.
 * NtCreateFile (NT DDK) returns the creation handle with DELETE access,
 * so errors before publication can discard precisely the new directory. */
typedef struct {
    USHORT length, capacity;
    WCHAR *buffer;
} OwnUnicodeString;

typedef struct {
    ULONG length;
    HANDLE root;
    OwnUnicodeString *name;
    ULONG attributes;
    PVOID security, qos;
} OwnObjectAttributes;

typedef LONG (WINAPI *OwnCreateFileFn)(PHANDLE, ACCESS_MASK, OwnObjectAttributes *,
                                      IoStatus *, LARGE_INTEGER *, ULONG, ULONG,
                                      ULONG, ULONG, PVOID, ULONG);

static int own_stage_directory(char *staged, const char *target)
{
    return strlen(target) + sizeof(".WKNEW") <= WKCLAIM_PATH &&
           sprintf(staged, "%s.WKNEW", target) > 0;
}

static int own_make_dir(const char *target, HKEY key, OwnRecord *record,
                        DWORD *made, WkclaimIdentity *identity)
{
    char staged[WKCLAIM_PATH], ntname[WKCLAIM_PATH + sizeof("\\DosDevices\\")];
    WCHAR wide[sizeof(ntname)];
    HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    OwnCreateFileFn create = ntdll ? (OwnCreateFileFn)GetProcAddress(ntdll, "NtCreateFile") : NULL;
    OwnUnicodeString name;
    OwnObjectAttributes oa;
    IoStatus io;
    HANDLE file;
    DWORD attrs;
    LONG status;
    int chars, ok;

    if (!create || !own_stage_directory(staged, target))
        return 0;
    sprintf(ntname, "%s%s", WkwdfxNtDosPrefix(GetVersion()), staged);
    chars = MultiByteToWideChar(CP_ACP, 0, ntname, -1, wide, sizeof(wide) / sizeof(wide[0]));
    if (chars < 2)
        return 0;
    name.length = (USHORT)((chars - 1) * sizeof(WCHAR));
    name.capacity = (USHORT)(chars * sizeof(WCHAR));
    name.buffer = wide;
    memset(&oa, 0, sizeof(oa));
    oa.length = sizeof(oa);
    oa.name = &name;
    oa.attributes = 0x40; /* OBJ_CASE_INSENSITIVE */
    status = create(&file, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | DELETE | SYNCHRONIZE,
               &oa, &io, NULL, FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ,
               2, 0x21, NULL, 0); /* FILE_CREATE, DIRECTORY_FILE | SYNCHRONOUS_IO_NONALERT */
    if (status < 0) {
        printf("NtCreateFile could not create own KMDF staging directory %s (status 0x%08lx).\n",
               staged, (unsigned long)status);
        return 0;
    }
    ok = examine_handle(file, identity, &attrs) && WkwdfxPlainDirectory(attrs);
    if (ok) {
        *made = 1;
        ok = own_record_put(key, record);
        if (ok)
            ok = rename_open(file, target);
        else
            printf("Could not write or flush the own KMDF directory claim for %s.\n", target);
        /* On a FAT volume the file index follows the directory entry, so the
         * rename alone changes it (as for a published file, WkclaimJudge):
         * the claim takes the identity the directory has under its name. */
        if (ok) {
            WkclaimIdentity named;

            ok = examine_handle(file, &named, &attrs) && WkwdfxPlainDirectory(attrs);
            if (ok && memcmp(&named, identity, sizeof(named))) {
                *identity = named;
                ok = own_record_put(key, record);
            }
            if (!ok)
                printf("Could not record the identity of the own KMDF directory %s.\n", target);
        }
    }
    if (!ok)
        discard_new(file, staged);
    CloseHandle(file);
    return ok;
}

static int own_drop_dir(const char *path, const WkclaimIdentity *expected)
{
    Pinned pinned;
    WkclaimIdentity seen;
    DWORD attrs, flags = FILE_FLAG_BACKUP_SEMANTICS | (nt5() ? OPEN_REPARSE_POINT : 0);
    HANDLE file;
    int pin = pin_folders(path, &pinned), ok;

    if (pin != PIN_OK) {
        if (pin != PIN_MISSING)
            printf("Could not hold the folders above the claimed KMDF directory %s (%s).\n",
                   path, pin == PIN_REPARSE ? "a reparse point" : "open failed");
        return pin == PIN_MISSING;
    }
    file = CreateFileA(path, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES | DELETE,
                       FILE_SHARE_READ, NULL, OPEN_EXISTING, flags, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();

        ok = missing(error);
        if (!ok)
            printf("Could not open the claimed KMDF directory %s (error %lu).\n", path,
                   (unsigned long)error);
    } else if (!examine_handle(file, &seen, &attrs)) {
        printf("Could not read the identity of the claimed KMDF directory %s (error %lu).\n",
               path, (unsigned long)GetLastError());
        ok = 0;
        CloseHandle(file);
    } else {
        ok = WkclaimSameDirectory(expected, &seen, attrs);
        if (!ok) {
            printf("The KMDF directory %s is not the one claimed (attributes 0x%lx, volume "
                   "%08lx index %08lx:%08lx; claimed volume %08lx index %08lx:%08lx); it was "
                   "left in place.\n", path, (unsigned long)attrs, seen.volume,
                   seen.index_high, seen.index_low, expected->volume, expected->index_high,
                   expected->index_low);
        } else {
            LONG status = delete_status(file);

            /* STATUS_DIRECTORY_NOT_EMPTY (NT DDK ntstatus.h): keep foreign contents. */
            ok = status >= 0 || status == (LONG)0xC0000101UL;
            if (!ok)
                printf("NtSetInformationFile could not mark the KMDF directory %s for "
                       "deletion (status 0x%08lx).\n", path, (unsigned long)status);
        }
        CloseHandle(file);
    }
    unpin(&pinned);
    if (!ok)
        printf("Could not remove the claimed KMDF directory %s.\n", path);
    return ok;
}

static int own_drop_dirs(const char *target, const WkclaimIdentity *identity)
{
    char staged[WKCLAIM_PATH];

    return own_stage_directory(staged, target) &&
           WkclaimDropDirs(target, staged, identity, own_drop_dir);
}

/* A selection can have been changed by the route command. Microsoft is
 * foreign to this claim and may be preserved, even while ActiveBuild exists. */
static int own_route_value(const OwnValue *value, int remove)
{
    LONG rc = own_compare(value);
    OwnValue other;

    if (rc == ERROR_FILE_NOT_FOUND)
        return 1;
    if (rc == ERROR_SUCCESS)
        return !remove || own_drop(value);
    own_value(&other, value->key, value->name, REG_SZ, 0, "microsoft");
    return own_compare(&other) == ERROR_SUCCESS;
}

/* These keys share the SYSTEM hive. Flush it even when a preceding
 * attempt already deleted the value in memory. */
static int own_flush(const char *path)
{
    HKEY key;
    LONG rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, path, 0, KEY_QUERY_VALUE, &key);

    if (rc == ERROR_SUCCESS) {
        rc = RegFlushKey(key);
        RegCloseKey(key);
    }
    return rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND;
}

static int own_drop_journal(void)
{
    return own_empty_key(own_journal_root(), 0) && own_flush(OWN_JOURNAL_PARENT);
}

static int own_finish_journal(HKEY key, int prepared)
{
    DWORD children, values;
    enum WkclaimBootPhase phase;

    if (own_boot_phase(key, &phase) != ERROR_SUCCESS ||
        own_key_info(key, &children, &values) != ERROR_SUCCESS || children ||
        values != (DWORD)(prepared + (phase != WKCLAIM_BOOT_UNRECORDED)))
        return 0;
    /* Keep the phase until Prepared has been removed. A final retry can
     * prove cleanup from the phase and the absent publisher. */
    if (prepared && RegDeleteValueA(key, OWN_RECORD_NAME) != ERROR_SUCCESS)
        return 0;
    if (phase && RegDeleteValueA(key, OWN_BOOT_PHASE) != ERROR_SUCCESS)
        return 0;
    return RegFlushKey(key) == ERROR_SUCCESS;
}

static int own_owner_key_result(void);

static int own_remove_first(const char *root, DWORD publisher_start, DWORD owner_start,
                            WkwdfxWinStep on_step)
{
    OwnValue values[OWN_REG_MAX], pending, boot, route;
    OwnRecord r;
    HKEY journal_key;
    char kmdf[WKCLAIM_PATH], folder[WKCLAIM_PATH], buildkey[WKCLAIM_PATH];
    char ntroot[WKCLAIM_PATH], owner[WKCLAIM_PATH], id[WKWDFX_OWN_ID_SIZE];
    const char *keys[OWN_KEY_COUNT];
    unsigned i, n;
    LONG status;
    int rc;

    if (claim_test)
        return WKWDFX_USAGE;

    rc = own_journal(0, 0, 0, &journal_key);
    if (rc != WKWDFX_OK || !journal_key)
        return rc;
    status = own_record_get(journal_key, &r);
    if (status == ERROR_FILE_NOT_FOUND) {
        RegCloseKey(journal_key);
        return WKWDFX_OK;
    }
    rc = WKWDFX_OWNERSHIP;
    if (status != ERROR_SUCCESS || !WkwdfxEqual(root, r.root) ||
        !own_plan(&r, kmdf, folder, buildkey, ntroot, owner, id))
        goto done;
    n = own_values(&r, values, buildkey, ntroot, owner, id, publisher_start, owner_start);
    status = own_compare(&values[n - 1]);
    if (status != ERROR_SUCCESS && status != ERROR_FILE_NOT_FOUND)
        goto done;
    own_value(&pending, OWN_CONTROL, "PendingRoute", REG_SZ, 0, "own");
    own_value(&route, OWN_CONTROL, "Route", REG_SZ, 0, "own");
    own_value(&boot, OWN_CONTROL "\\Boot", "ActiveBuild", REG_SZ, 0, id);
    {
        LONG captured = own_compare(&boot);

        if (captured == ERROR_SUCCESS) {
            printf("The running boot still references %s. Restart before removing its files.\n", id);
            rc = WKWDFX_LOCKED;
            goto done;
        }
        if (captured != ERROR_FILE_NOT_FOUND)
            goto done;
    }
    /* Check every claimed value before removing any registration or file. */
    n -= 1 + r.set_route;
    for (i = 0; i < n; ++i) {
        LONG seen = own_compare(&values[i]);

        if (seen != ERROR_SUCCESS && seen != ERROR_FILE_NOT_FOUND) {
            printf("Own KMDF registry claim differs: %s under %s.\n", values[i].name, values[i].key);
            goto done;
        }
    }
    if ((status == ERROR_SUCCESS && !own_route_value(&pending, 0)) ||
        ((status == ERROR_SUCCESS || r.set_route) && !own_route_value(&route, 0)))
        goto done;
    rc = WKWDFX_WRITE;
    if ((status == ERROR_SUCCESS && !own_route_value(&pending, 1)) ||
        ((status == ERROR_SUCCESS || r.set_route) && !own_route_value(&route, 1)) ||
        !own_drop(&values[n + r.set_route]))
        goto done;
    rc = own_files_op(&r, 0, folder, kmdf, NULL, 0, on_step);
    if (rc != WKWDFX_OK)
        goto done;
    rc = WKWDFX_WRITE;
    while (n > 0)
        if (!own_drop(&values[--n]))
            goto done;
    own_keys(buildkey, keys);
    for (i = 0; i < OWN_KEY_COUNT; ++i)
        if ((r.new_keys & (1UL << i)) && !own_empty_key(keys[i], strcmp(keys[i], OWN_BOOT) != 0))
            goto done;
    if (r.manifest.sizes[WKWDFX_OWN_PUBLISHER] && !own_key_absent(OWN_BOOT)) {
        rc = WKWDFX_LOCKED;
        goto done;
    }
    if (r.owner && !own_key_absent(OWN_OWNER)) {
        rc = own_owner_key_result();
        if (rc != WKWDFX_OK)
            goto done;
    }
    if ((r.made_owner_dir &&
         (!own_owner_dir(owner, kmdf, r.manifest.machine) ||
          !own_drop_dirs(owner, &r.owner_dir_id))) ||
        (r.made_build && !own_drop_dirs(folder, &r.build_id)) ||
        (r.made_kmdf && !own_drop_dirs(kmdf, &r.kmdf_id))) {
        rc = WKWDFX_LOCKED;
        goto done;
    }
    rc = WKWDFX_WRITE;
    for (i = 0; i < OWN_SLOTS; ++i) {
        char path[WKCLAIM_PATH];

        if (!own_journal_path(path, i, 1) || !own_empty_key(path, 0) ||
            (i && (!own_journal_path(path, i, 0) || !own_empty_key(path, 0))))
            goto done;
    }
    if (own_flush(OWN_SESSION) && own_finish_journal(journal_key, 1))
        rc = WKWDFX_OK;
done:
    RegCloseKey(journal_key);
    if (rc == WKWDFX_OK && !own_drop_journal())
        return WKWDFX_WRITE;
    return rc;
}

typedef struct {
    OwnRecord record;
    char id[WKWDFX_OWN_ID_SIZE];
    char folder[WKCLAIM_PATH], key[WKCLAIM_PATH];
} OwnBuild;

typedef struct {
    OwnBuild build[OWN_SLOTS];
    char kmdf[WKCLAIM_PATH], ntroot[WKCLAIM_PATH], owner[WKCLAIM_PATH];
    char publisher[WKCLAIM_PATH];
    unsigned active, boot; /* slot plus one, zero when absent */
    unsigned installed[2]; /* owner and publisher receipts, respectively */
    enum WkclaimBootPhase boot_phase;
    int queued, pending_route;
    WkclaimRecord service_claim[2];
} OwnState;

static int own_pending_rename(const char *kmdf, unsigned machine)
{
    typedef DWORD (WINAPI *ShortPathFn)(LPCSTR, LPSTR, DWORD);
    static const char *const names[] = {
        "PendingFileRenameOperations", "PendingFileRenameOperations2"
    };
    ShortPathFn short_path = (ShortPathFn)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"),
                                                        "GetShortPathNameA");
    HKEY key;
    LONG rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, OWN_SESSION, 0, KEY_QUERY_VALUE, &key);
    unsigned i;
    int queued = 0;
    char short_kmdf[WKCLAIM_PATH];
    DWORD short_len;

    if (rc != ERROR_SUCCESS)
        return -1;
    short_len = short_path ? short_path(kmdf, short_kmdf, sizeof(short_kmdf)) : 0;
    if (!short_len || short_len >= sizeof(short_kmdf))
        short_kmdf[0] = '\0';
    for (i = 0; i < sizeof(names) / sizeof(names[0]); ++i) {
        DWORD size = 0, type;
        char *data;

        rc = RegQueryValueExA(key, names[i], NULL, &type, NULL, &size);
        if (rc == ERROR_FILE_NOT_FOUND)
            continue;
        if (rc != ERROR_SUCCESS || type != REG_MULTI_SZ || size > 1024UL * 1024 ||
            !(data = malloc(size ? size : 1))) {
            queued = -1;
            break;
        }
        rc = RegQueryValueExA(key, names[i], NULL, &type, (BYTE *)data, &size);
        if (rc == ERROR_SUCCESS && type == REG_MULTI_SZ)
            rc = WkwdfxOwnPendingRename(data, size, kmdf, short_kmdf, machine);
        else
            rc = -1;
        free(data);
        if (rc < 0) {
            queued = -1;
            break;
        }
        queued |= rc;
    }
    RegCloseKey(key);
    return queued;
}

static LONG own_read_string(const char *key, const char *name, char *text, DWORD capacity)
{
    DWORD type, size = capacity;
    LONG rc = own_get(key, name, &type, text, &size);

    if (rc == ERROR_SUCCESS &&
        (type != REG_SZ || !size || size > capacity || text[size - 1] || strlen(text) + 1 != size))
        return ERROR_INVALID_DATA;
    return rc;
}

static int own_selected(const OwnState *s, const char *key, unsigned *selected)
{
    char id[WKWDFX_OWN_ID_SIZE];
    const char *builds[OWN_SLOTS];
    LONG rc = own_read_string(key, "ActiveBuild", id, sizeof(id));
    unsigned i;

    if (rc != ERROR_FILE_NOT_FOUND && rc != ERROR_SUCCESS)
        return 0;
    for (i = 0; i < OWN_SLOTS; ++i)
        builds[i] = s->build[i].id;
    if (WkwdfxOwnSelected(rc == ERROR_FILE_NOT_FOUND ? NULL : id, builds, OWN_SLOTS, selected))
        return 1;
    printf("Setup has no claim for selected own KMDF build %s.\n", id);
    return 0;
}

static const char *own_fixed(const OwnState *s, unsigned service)
{
    return service ? s->publisher : s->owner + (s->owner[0] ? 4 : 0);
}

static int own_read_state(const char *root, OwnState *s)
{
    unsigned i, service;
    char pending[sizeof("microsoft")];
    LONG rc;

    memset(s, 0, sizeof(*s));
    if (!WkwdfxPath(s->kmdf, root, "KMDF"))
        return WKWDFX_OWNERSHIP;
    for (i = 0; i < OWN_SLOTS; ++i) {
        OwnBuild *b = &s->build[i];
        HKEY key;
        int result = own_journal(i, 0, 0, &key);

        if (result != WKWDFX_OK)
            return result;
        rc = key ? own_record_get(key, &b->record) : ERROR_FILE_NOT_FOUND;
        if (!i && key &&
            (own_boot_phase(key, &s->boot_phase) != ERROR_SUCCESS ||
             (rc == ERROR_SUCCESS && !b->record.manifest.sizes[WKWDFX_OWN_PUBLISHER] &&
              (s->boot_phase == WKCLAIM_BOOT_RETIRING || s->boot_phase == WKCLAIM_BOOT_RETIRED))))
            rc = ERROR_INVALID_DATA;
        if (key)
            RegCloseKey(key);
        if (rc == ERROR_FILE_NOT_FOUND)
            continue;
        if (rc != ERROR_SUCCESS || !WkwdfxEqual(root, b->record.root) ||
            b->record.manifest.machine != own_machine() ||
            !own_plan(&b->record, s->kmdf, b->folder, b->key, s->ntroot, s->owner, b->id) ||
            (i && (!s->build[0].id[0] || b->record.set_route || b->record.made_kmdf || b->record.made_owner_dir ||
                   b->record.owner != s->build[0].record.owner ||
                   b->record.manifest.machine != s->build[0].record.manifest.machine)))
            return WKWDFX_OWNERSHIP;
    }
    if (!own_selected(s, OWN_CONTROL, &s->active) ||
        !own_selected(s, OWN_CONTROL "\\Boot", &s->boot))
        return WKWDFX_OWNERSHIP;
    rc = own_read_string(OWN_CONTROL, "PendingRoute", pending, sizeof(pending));
    if (rc != ERROR_FILE_NOT_FOUND &&
        (rc != ERROR_SUCCESS || !WkwdfxOwnPendingRoute(pending, s->active)))
        return WKWDFX_OWNERSHIP;
    s->pending_route = rc == ERROR_SUCCESS;
    s->queued = own_pending_rename(s->kmdf, own_machine());
    if (s->queued < 0) {
        printf("Cannot verify the pending KMDF renames.\n");
        return WKWDFX_LOCKED;
    }
    if (!s->build[0].id[0] || !s->build[0].record.owner)
        return WKWDFX_OK;
    if (s->build[0].record.manifest.sizes[WKWDFX_OWN_PUBLISHER] && !own_boot_path(s->publisher))
        return WKWDFX_OWNERSHIP;
    for (service = 0; service < 2 && *own_fixed(s, service); ++service) {
        const char *fixed = own_fixed(s, service);
        unsigned file = service ? WKWDFX_OWN_PUBLISHER : WKWDFX_OWN_OWNER;

        for (i = 0; i < OWN_SLOTS; ++i) {
            const OwnBuild *b = &s->build[i];
            char target[WKCLAIM_PATH];
            WkclaimRecord claim;

            if (!b->id[0] || file >= b->record.count)
                continue;
            if (!i)
                strcpy(target, fixed);
            else if (!(service ? own_boot_claim_path(target, &b->record, i) :
                       WkwdfxPath(target, b->folder, own_files[file])))
                return WKWDFX_OWNERSHIP;
            if (own_claim(&b->record, i, file, target, &claim) &&
                own_claim_matches(&claim, fixed)) {
                s->installed[service] = i + 1;
                s->service_claim[service] = claim;
                break;
            }
        }
    }
    return WKWDFX_OK;
}

static unsigned own_build_values(const OwnState *s, const OwnBuild *b, OwnValue *v)
{
    own_values(&b->record, v, b->key, s->ntroot, s->owner, b->id, SERVICE_BOOT_START, SERVICE_DEMAND_START);
    return own_build_count(&b->record);
}

static int own_values_match(const OwnValue *v, unsigned n, int allow_absent)
{
    unsigned i;

    for (i = 0; i < n; ++i) {
        LONG rc = own_compare(&v[i]);

        if (rc != ERROR_SUCCESS && !(allow_absent && rc == ERROR_FILE_NOT_FOUND)) {
            printf("Own KMDF registry claim differs: %s under %s.\n", v[i].name, v[i].key);
            return 0;
        }
    }
    return 1;
}

/* Check the journal before changing the boot selection. A partial install
 * or removal can leave an empty receipt key or a staged file claim. */
static int own_removal_journal(const OwnState *s)
{
    DWORD slot_children, children, values, i, count;
    unsigned slot;
    char path[WKCLAIM_PATH], staged[WKCLAIM_PATH];
    HKEY key;
    int ok;

    slot_children = 0;
    for (slot = 1; slot < OWN_SLOTS; ++slot) {
        if (!own_journal_path(path, slot, 0))
            return 0;
        if (!own_key_absent(path))
            ++slot_children;
    }
    for (slot = 0; slot < OWN_SLOTS; ++slot) {
        const OwnBuild *b = &s->build[slot];
        const OwnRecord *r = &b->record;

        if (!own_journal_path(path, slot, 1))
            return 0;
        count = !own_key_absent(path);
        if (own_journal(slot, 0, 0, &key) != WKWDFX_OK)
            return 0;
        if (key) {
            ok = own_key_info(key, &children, &values) == ERROR_SUCCESS &&
                 children == count + (slot ? 0 : slot_children) &&
                 values == (DWORD)((b->id[0] != 0) + (!slot && s->boot_phase));
            RegCloseKey(key);
            if (!ok)
                return 0;
        }
        if (own_journal(slot, 1, 0, &key) != WKWDFX_OK)
            return 0;
        if (!key)
            continue;
        ok = own_key_info(key, &children, &values) == ERROR_SUCCESS && !children;
        count = 0;
        for (i = 0; ok && i < own_total(r); ++i) {
            WkclaimRecord claim;
            unsigned char data[WKCLAIM_SIZE];
            DWORD type, size = sizeof(data);
            LONG rc = RegQueryValueExA(key, own_files[i], NULL, &type, data, &size);

            if (rc == ERROR_FILE_NOT_FOUND)
                continue;
            ++count;
            ok = rc == ERROR_SUCCESS && type == REG_BINARY && WkclaimDecode(&claim, data, size) &&
                 !claim.id.size_high && claim.id.size_low == own_size(r, i) &&
                 !memcmp(claim.digest, own_hash(r, i), sizeof(claim.digest)) &&
                 (i == WKWDFX_OWN_PUBLISHER ? own_boot_claim_path(path, r, slot) :
                  own_target(path, r, slot, i, s->kmdf, b->folder)) &&
                 strlen(path) + sizeof(".KMDFNEW") <= sizeof(staged);
            if (ok) {
                sprintf(staged, "%s.KMDFNEW", path);
                ok = WkwdfxEqual(claim.target, path) && WkwdfxEqual(claim.staged, staged);
            }
        }
        RegCloseKey(key);
        if (!ok || count != values)
            return 0;
    }
    return 1;
}

static int own_file_absent(const char *path)
{
    return GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES && missing(GetLastError());
}

static enum WkclaimBootAction own_publisher_removal(const OwnState *s, DWORD *start,
                                                    int retire_running)
{
    OwnValue v[OWN_PUBLISHER_VALUES];
    enum WkclaimBootStart seen = WKCLAIM_BOOT_FOREIGN;
    enum WkclaimBootAction action;
    LONG rc;
    int released;

    *start = s->boot_phase == WKCLAIM_BOOT_RETIRED ? SERVICE_DISABLED : SERVICE_BOOT_START;
    if (!s->publisher[0])
        return WKCLAIM_BOOT_READY;
    own_publisher_values(v, SERVICE_BOOT_START);
    rc = own_compare(&v[OWN_PUBLISHER_VALUES - 1]);
    if (rc == ERROR_SUCCESS)
        seen = WKCLAIM_BOOT_ENABLED;
    else if (rc == ERROR_FILE_NOT_FOUND)
        seen = WKCLAIM_BOOT_ABSENT;
    else {
        own_publisher_values(v, SERVICE_DISABLED);
        if (own_compare(&v[OWN_PUBLISHER_VALUES - 1]) == ERROR_SUCCESS) {
            seen = WKCLAIM_BOOT_DISABLED;
            *start = SERVICE_DISABLED;
        }
    }
    /* SCM deletion precedes file settlement. A retry can find the service
     * gone and its image still held by the receipt. An earlier cleanup can
     * leave only registry values after the image is gone. */
    released = !s->active &&
               (((!s->boot || retire_running) && own_key_absent(OWN_BOOT)) ||
                (!s->boot && own_file_absent(s->publisher)));
    action = WkclaimBootRemoval(s->boot_phase, seen, released);
    if (action == WKCLAIM_BOOT_REFUSE ||
        (seen == WKCLAIM_BOOT_ABSENT &&
         (s->active || (s->boot && s->boot_phase != WKCLAIM_BOOT_RETIRED))))
        return WKCLAIM_BOOT_REFUSE;
    /* Partial first publication or final cleanup can leave Start absent.
     * Every publisher value still present must belong to this receipt. */
    if (seen == WKCLAIM_BOOT_ABSENT || (s->boot_phase == WKCLAIM_BOOT_RETIRED && released)) {
        if (!own_values_match(v, OWN_PUBLISHER_VALUES - 1, 1))
            return WKCLAIM_BOOT_REFUSE;
    } else if (!s->installed[1] || !own_values_match(v, OWN_PUBLISHER_VALUES, 0)) {
        return WKCLAIM_BOOT_REFUSE;
    }
    return action;
}

typedef SC_HANDLE (WINAPI *OwnOpenManager)(LPCSTR, LPCSTR, DWORD);
typedef SC_HANDLE (WINAPI *OwnOpenService)(SC_HANDLE, LPCSTR, DWORD);
typedef BOOL (WINAPI *OwnControlService)(SC_HANDLE, DWORD, LPSERVICE_STATUS);
typedef BOOL (WINAPI *OwnServiceAction)(SC_HANDLE);
typedef LONG (WINAPI *OwnEnumKey)(HKEY, DWORD, LPSTR, LPDWORD, LPDWORD, LPSTR,
                                 LPDWORD, PFILETIME);

static struct {
    OwnOpenManager manager;
    OwnOpenService open;
    OwnControlService control;
    OwnServiceAction remove, close;
    OwnEnumKey enumerate;
} publisher_scm;

static int own_publisher_scm(void)
{
    HMODULE advapi;

    /* The registry imports already load the system copy of advapi32.
     * WKWDFX also runs on Win9x, where it never needs these SCM calls. */
    if (!publisher_scm.manager) {
        advapi = GetModuleHandleA("advapi32.dll");
        if (!advapi)
            return 0;
        publisher_scm.open = (OwnOpenService)GetProcAddress(advapi, "OpenServiceA");
        publisher_scm.control = (OwnControlService)GetProcAddress(advapi, "ControlService");
        publisher_scm.remove = (OwnServiceAction)GetProcAddress(advapi, "DeleteService");
        publisher_scm.close = (OwnServiceAction)GetProcAddress(advapi, "CloseServiceHandle");
        publisher_scm.enumerate = (OwnEnumKey)GetProcAddress(advapi, "RegEnumKeyExA");
        publisher_scm.manager = (OwnOpenManager)GetProcAddress(advapi, "OpenSCManagerA");
    }
    return publisher_scm.manager && publisher_scm.open && publisher_scm.control &&
           publisher_scm.remove && publisher_scm.close;
}

static int own_owner_key_result(void)
{
    SC_HANDLE manager, service;
    DWORD error;

    if (!own_publisher_scm())
        return WKWDFX_WRITE;
    manager = publisher_scm.manager(NULL, NULL, SC_MANAGER_CONNECT);
    if (!manager)
        return WKWDFX_WRITE;
    service = publisher_scm.open(manager, OWN_OWNER_NAME, SERVICE_QUERY_STATUS);
    error = service ? ERROR_SUCCESS : GetLastError();
    if (service)
        publisher_scm.close(service);
    publisher_scm.close(manager);

    if (error == ERROR_SUCCESS || error == ERROR_SERVICE_MARKED_FOR_DELETE)
        return WKWDFX_LOCKED;
    if (error == ERROR_SERVICE_DOES_NOT_EXIST) {
        HKEY key;
        DWORD children, values, size = sizeof("Enum");
        char name[sizeof("Enum")];
        int enum_only;

        if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, OWN_OWNER, 0, KEY_READ, &key) == ERROR_SUCCESS) {
            /* ZwLoadDriver leaves a volatile Enum subkey until restart. */
            enum_only = own_key_info(key, &children, &values) == ERROR_SUCCESS &&
                        !values && children == 1 && publisher_scm.enumerate &&
                        publisher_scm.enumerate(key, 0, name, &size, NULL, NULL, NULL,
                                                NULL) == ERROR_SUCCESS &&
                        WkwdfxEqual(name, "Enum");
            RegCloseKey(key);
            if (enum_only)
                return WKWDFX_LOCKED;
        }
        if (own_key_absent(OWN_OWNER))
            return WKWDFX_OK;
        printf("%s remains with content not claimed by the kit.\n", OWN_OWNER);
        return WKWDFX_OWNERSHIP;
    }
    return WKWDFX_WRITE;
}

void WkclaimWinPrepare(void)
{
    /* A failure here is met again, and reported, where the function is needed. */
    (void)security_functions();
    (void)own_publisher_scm();
}

static int own_disable_owner(const OwnState *s, DWORD start)
{
    OwnValue v[OWN_OWNER_VALUES];
    OwnFileHold hold = {0};
    const DWORD disabled = SERVICE_DISABLED;
    HKEY key;
    LONG status;
    unsigned i;
    int rc = WKWDFX_OWNERSHIP;

    status = RegOpenKeyExA(HKEY_LOCAL_MACHINE, OWN_OWNER, 0, KEY_QUERY_VALUE | KEY_SET_VALUE,
                           &key);
    if (status == ERROR_FILE_NOT_FOUND)
        return WKWDFX_OK;
    if (status != ERROR_SUCCESS)
        return WKWDFX_WRITE;
    own_owner_values(v, s->owner, start);
    if (!s->installed[0] || !own_hold_claim(&s->service_claim[0], own_fixed(s, 0), &hold))
        goto done;
    /* The publisher's retired phase is durable before the owner's Start
     * can change. The boot still owns the image even without an SCM entry. */
    for (i = 0; i < OWN_OWNER_VALUES; ++i)
        if (own_compare_at(key, &v[i]) != ERROR_SUCCESS)
            goto done;
    rc = WKWDFX_WRITE;
    if (start != SERVICE_DISABLED)
        status = RegSetValueExA(key, "Start", 0, REG_DWORD, (const BYTE *)&disabled, sizeof(disabled));
    if (status == ERROR_SUCCESS)
        status = RegFlushKey(key);
    if (status == ERROR_SUCCESS)
        rc = WKWDFX_OK;
done:
    RegCloseKey(key);
    own_release_file(&hold);
    return rc;
}

static int own_delete_service(const OwnState *s, unsigned index, DWORD owner_start)
{
    const char *name = index ? OWN_BOOT_NAME : OWN_OWNER_NAME;
    const char *key = index ? OWN_BOOT : OWN_OWNER;
    unsigned count = index ? OWN_PUBLISHER_VALUES : OWN_OWNER_VALUES;
    unsigned i;
    OwnFileHold hold = {0};
    SC_HANDLE manager, service;
    SERVICE_STATUS state;
    OwnValue v[OWN_PUBLISHER_VALUES];
    DWORD error;
    int absent = 0, rc = WKWDFX_WRITE;

    if (!own_publisher_scm())
        return rc;
    manager = publisher_scm.manager(NULL, NULL, SC_MANAGER_CONNECT);
    if (!manager)
        return rc;
    if (index)
        own_publisher_values(v, SERVICE_DISABLED);
    else
        own_owner_values(v, s->owner, owner_start);
    service = publisher_scm.open(manager, name, index && !s->boot ? SERVICE_STOP | DELETE : DELETE);
    if (!service) {
        error = GetLastError();
        /* A registry-only claim can remain after partial Setup. */
        if (error == ERROR_SERVICE_DOES_NOT_EXIST) {
            absent = own_key_absent(key);
            if (!absent && !index && !s->boot) {
                if (!own_values_match(v, count, 1)) {
                    rc = WKWDFX_OWNERSHIP;
                    goto done;
                }
                for (i = 0; i < count; ++i)
                    if (!own_drop(&v[i]))
                        goto done;
                (void)own_empty_key(OWN_OWNER, 1);
                absent = own_key_absent(OWN_OWNER);
                if (!absent) {
                    rc = own_owner_key_result();
                    absent = rc == WKWDFX_OK;
                    goto done;
                }
            }
            rc = WKWDFX_OK;
        } else if (error == ERROR_SERVICE_MARKED_FOR_DELETE) {
            absent = own_key_absent(key);
            rc = absent ? WKWDFX_OK : WKWDFX_LOCKED;
        }
        goto done;
    }

    /* The handle pins the SCM entry while we recheck the claim. */
    if (!s->installed[index] ||
        !own_hold_claim(&s->service_claim[index], own_fixed(s, index), &hold) ||
        !own_values_match(v, count, 0)) {
        printf("Cannot verify the %s registration or file for removal.\n", name);
        rc = WKWDFX_OWNERSHIP;
        publisher_scm.close(service);
        goto done;
    }
    /* Both services can stay loaded for the boot while SCM marks them
     * for deletion. */
    if (index && !s->boot && !publisher_scm.control(service, SERVICE_CONTROL_STOP, &state)) {
        error = GetLastError();
        if (error != ERROR_SERVICE_NOT_ACTIVE)
            printf("WkWdfBoot stop returned %lu. Requesting service deletion.\n", error);
    }
    if (publisher_scm.remove(service))
        error = ERROR_SUCCESS;
    else
        error = GetLastError();
    publisher_scm.close(service);
    if (error != ERROR_SUCCESS && error != ERROR_SERVICE_MARKED_FOR_DELETE) {
        printf("%s deletion returned %lu.\n", name, error);
        goto done;
    }
    service = publisher_scm.open(manager, name, SERVICE_QUERY_STATUS);
    if (service) {
        publisher_scm.close(service);
        rc = WKWDFX_LOCKED;
    } else {
        error = GetLastError();
        if (error == ERROR_SERVICE_DOES_NOT_EXIST || error == ERROR_SERVICE_MARKED_FOR_DELETE) {
            absent = own_key_absent(key);
            rc = absent ? WKWDFX_OK : WKWDFX_LOCKED;
        }
    }

done:
    /* Make SCM's deletion durable before releasing the image or asking
     * for a restart, even if the service was marked by an earlier pass. */
    if ((absent || rc == WKWDFX_LOCKED) && !own_flush(OWN_SESSION))
        rc = WKWDFX_WRITE;
    own_release_file(&hold);
    publisher_scm.close(manager);
    if (rc == WKWDFX_LOCKED && !s->boot)
        printf("Restart Windows to finish removing %s, then retry KMDF removal.\n", name);
    return rc;
}

static int own_detach(const OwnState *s, const OwnValue *pending, const OwnValue *route)
{
    if (!own_route_value(pending, 1) || !own_route_value(route, 1))
        return 0;
    if (s->active) {
        OwnValue active;

        own_value(&active, OWN_CONTROL, "ActiveBuild", REG_SZ, 0, s->build[s->active - 1].id);
        if (!own_drop(&active))
            return 0;
    }
    /* A retry may see a deletion whose flush failed. Flush the SYSTEM hive
     * before disabling the publisher or releasing files for the old route. */
    return own_flush(OWN_SESSION);
}

static int own_retire_publisher(const OwnState *s, enum WkclaimBootAction action, DWORD start,
                                const OwnValue *pending, const OwnValue *route,
                                int retire_running, WkwdfxWinStep on_step)
{
    OwnFileHold hold = {0};
    OwnValue v[OWN_PUBLISHER_VALUES];
    const DWORD disabled = SERVICE_DISABLED;
    HKEY journal_key = NULL, service_key = NULL;
    unsigned i;
    LONG status = ERROR_SUCCESS;
    int rc = WKWDFX_OWNERSHIP;

    if (action != WKCLAIM_BOOT_READY) {
        own_publisher_values(v, start);
        if (!own_hold_claim(&s->service_claim[1], s->publisher, &hold) ||
            RegOpenKeyExA(HKEY_LOCAL_MACHINE, OWN_BOOT, 0, KEY_QUERY_VALUE | KEY_SET_VALUE,
                          &service_key) != ERROR_SUCCESS)
            goto done;
        for (i = 0; i < OWN_PUBLISHER_VALUES; ++i)
            if (own_compare_at(service_key, &v[i]) != ERROR_SUCCESS)
                goto done;
    }
    rc = own_journal(0, 0, 0, &journal_key);
    if (rc != WKWDFX_OK || !journal_key) {
        rc = WKWDFX_JOURNAL;
        goto done;
    }
    rc = WKWDFX_WRITE;
    if (s->boot && !retire_running) {
        /* Remember the removal for Setup maintenance, including a restart
         * after only some of the SYSTEM changes reached disk. */
        if (s->boot_phase != WKCLAIM_BOOT_DETACHING) {
            if (!own_put_boot_phase(journal_key, WKCLAIM_BOOT_DETACHING))
                goto done;
        } else if (RegFlushKey(journal_key) != ERROR_SUCCESS) {
            goto done;
        }
        if (!own_detach(s, pending, route))
            goto done;
        rc = WKWDFX_LOCKED;
        goto done;
    }
    if (action != WKCLAIM_BOOT_READY) {
        if (!own_put_boot_phase(journal_key, WKCLAIM_BOOT_RETIRING))
            goto done;
        if (on_step)
            on_step(STEP_BOOT_RETIRING);
    } else if (s->boot_phase && RegFlushKey(journal_key) != ERROR_SUCCESS) {
        goto done;
    }
    if (!own_detach(s, pending, route))
        goto done;
    if (action == WKCLAIM_BOOT_READY) {
        rc = WKWDFX_OK;
        goto done;
    }
    /* A concurrent edit after detachment is a retry, with the intent
     * retained. Never overwrite a Start value that has since changed. */
    for (i = 0; i < OWN_PUBLISHER_VALUES; ++i)
        if (own_compare_at(service_key, &v[i]) != ERROR_SUCCESS)
            goto done;
    if (action == WKCLAIM_BOOT_DISABLE)
        status = RegSetValueExA(service_key, "Start", 0, REG_DWORD,
                                (const BYTE *)&disabled, sizeof(disabled));
    if (status != ERROR_SUCCESS || RegFlushKey(service_key) != ERROR_SUCCESS)
        goto done;
    if (on_step)
        on_step(STEP_BOOT_DISABLED);
    if (own_put_boot_phase(journal_key, WKCLAIM_BOOT_RETIRED))
        rc = WKWDFX_OK;
done:
    if (service_key)
        RegCloseKey(service_key);
    own_release_file(&hold);
    if (journal_key)
        RegCloseKey(journal_key);
    return rc;
}

/* Keep receipts for moved service files after the pair retires. Their file
 * identities are needed to recognize the fixed service images. */
static int own_retire(OwnState *s, unsigned slot, unsigned keep, WkwdfxWinStep on_step)
{
    OwnBuild *b = &s->build[slot];
    OwnValue values[OWN_REG_MAX];
    unsigned n = own_build_values(s, b, values);
    char path[WKCLAIM_PATH];
    HKEY key;
    int rc;

    if (!own_values_match(values, n, 1))
        return WKWDFX_OWNERSHIP;
    while (n)
        if (!own_drop(&values[--n]))
            return WKWDFX_WRITE;
    rc = own_files_op(&b->record, slot, b->folder, s->kmdf, NULL, keep, on_step);
    if (rc != WKWDFX_OK)
        return rc;
    if ((b->record.new_keys & 1) && !own_empty_key(b->key, 1))
        return WKWDFX_WRITE;
    if (b->record.made_build && !own_drop_dirs(b->folder, &b->record.build_id))
        return WKWDFX_LOCKED;
    if (!slot || keep)
        return WKWDFX_OK;
    rc = own_journal(slot, 0, 0, &key);
    if (rc != WKWDFX_OK || !key)
        return WKWDFX_JOURNAL;
    rc = RegDeleteValueA(key, OWN_RECORD_NAME) == ERROR_SUCCESS &&
         RegFlushKey(key) == ERROR_SUCCESS ? WKWDFX_OK : WKWDFX_WRITE;
    RegCloseKey(key);
    if (rc == WKWDFX_OK) {
        if (!own_journal_path(path, slot, 0) || !own_empty_key(path, 0))
            return WKWDFX_WRITE;
        b->id[0] = '\0';
    }
    return rc;
}

static unsigned own_keep(const OwnState *s, unsigned slot)
{
    return WkwdfxOwnServiceMask(slot, s->installed[0], s->installed[1]);
}

static int own_sweep(OwnState *s, WkwdfxWinStep on_step)
{
    unsigned i;
    unsigned long active, boot;

    if (!s->active)
        return WKWDFX_OK;
    active = s->build[s->active - 1].record.manifest.sequence;
    boot = s->boot ? s->build[s->boot - 1].record.manifest.sequence : 0;
    for (i = 0; i < OWN_SLOTS; ++i) {
        OwnBuild *b = &s->build[i];
        int rc;

        if (!b->id[0] || !WkwdfxOwnRetired(b->record.manifest.sequence, active, boot,
                                           s->queued || s->pending_route))
            continue;
        rc = own_retire(s, i, own_keep(s, i), on_step);
        if (rc != WKWDFX_OK)
            return rc;
    }
    return WKWDFX_OK;
}

int WkclaimWinMaintainOwn(const char *root, WkwdfxWinStep on_step)
{
    OwnState s;
    int rc = claim_test ? WKWDFX_USAGE : own_read_state(root, &s);

    if (rc != WKWDFX_OK)
        return rc;
    /* The final SOFTWARE flush can fail after the journal disappears from
     * the live view. A retry with no record still has to flush that hive. */
    if (s.boot_phase || !s.build[0].id[0])
        return WkclaimWinRemoveOwn(root, on_step);
    return own_sweep(&s, on_step);
}

static int own_remove_without_record(const OwnState *s)
{
    char path[WKCLAIM_PATH];
    HKEY key;
    int rc;

    if (!own_key_absent(OWN_BOOT) ||
        (s->boot_phase && (!own_boot_path(path) || !own_file_absent(path))))
        return WKWDFX_OWNERSHIP;
    rc = own_journal(0, 0, 0, &key);
    if (rc != WKWDFX_OK)
        return rc;
    if (key) {
        rc = own_finish_journal(key, 0) ? WKWDFX_OK : WKWDFX_WRITE;
        RegCloseKey(key);
    }
    if (rc == WKWDFX_OK && !own_drop_journal())
        rc = WKWDFX_WRITE;
    return rc;
}

typedef BOOL (WINAPI *OwnMoveFileFn)(LPCSTR, LPCSTR, DWORD);

static int own_queue_delete(const char *path)
{
    OwnMoveFileFn move = (OwnMoveFileFn)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "MoveFileExA");

    return move && move(path, NULL, MOVEFILE_DELAY_UNTIL_REBOOT) && own_flush(OWN_SESSION);
}

static int (*own_delay_delete)(const char *) = own_queue_delete;

static int own_carrier(const char *service, int running)
{
    char name[32], key[WKCLAIM_PATH], path[WKCLAIM_PATH], ntpath[WKCLAIM_PATH];
    OwnValue value;
    Pinned pinned;
    HANDLE file;
    WkclaimIdentity id;
    DWORD attrs, got;
    unsigned char *data;
    enum WkclaimSeen seen;
    int registered, defer = running, rc = WKWDFX_OWNERSHIP;

    sprintf(name, "%s_wkc", service);
    if (!WkwdfxPath(key, "SYSTEM\\CurrentControlSet\\Services", name))
        return rc;
    strcat(name, ".sys");
    if (!own_driver_path(path, name) || pin_folders(path, &pinned) != PIN_OK)
        return rc;
    seen = examine(path, defer ? GENERIC_READ : GENERIC_READ | DELETE, &file, &id, &attrs);
    if (seen == WKCLAIM_LOCKED && !defer) {
        defer = 1;
        seen = examine(path, GENERIC_READ, &file, &id, &attrs);
    }
    registered = !own_key_absent(key);
    if (registered) {
        own_value(&value, key, "WkN6Carrier", REG_DWORD, 0x31524143UL, NULL);
        if (own_compare(&value) != ERROR_SUCCESS)
            goto done;
        own_value(&value, key, "Type", REG_DWORD, SERVICE_KERNEL_DRIVER, NULL);
        if (own_compare(&value) != ERROR_SUCCESS)
            goto done;
        own_value(&value, key, "ObjectName", REG_SZ, 0, "");
        if (own_compare(&value) != ERROR_FILE_NOT_FOUND)
            goto done;
        own_value(&value, key, "WkCarService", REG_SZ, 0, service);
        if (own_compare(&value) != ERROR_SUCCESS)
            goto done;
        sprintf(ntpath, "\\SystemRoot\\System32\\Drivers\\%s", name);
        own_value(&value, key, "ImagePath", REG_EXPAND_SZ, 0, ntpath);
        if (own_compare(&value) != ERROR_SUCCESS)
            goto done;
        /* Only Windows removes this volatile key, when the driver is gone. */
        defer = 1;
    }
    if (seen == WKCLAIM_ABSENT) {
        /* The kernel owns the verified volatile service key until shutdown. */
        rc = registered ? WKWDFX_LOCKED : WKWDFX_OK;
        goto done;
    }
    if (seen == WKCLAIM_LOCKED) {
        rc = WKWDFX_LOCKED;
        goto done;
    }
    if (seen != WKCLAIM_OPENED || file == INVALID_HANDLE_VALUE ||
        (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
        id.size_high || !id.size_low || id.size_low > WKN6C_FILE_MAX)
        goto done;
    data = malloc(id.size_low);
    if (!data) {
        rc = WKWDFX_WRITE;
        goto done;
    }
    if (ReadFile(file, data, id.size_low, &got, NULL) && got == id.size_low &&
        WkN6CarrierIsCarrier(data, got) == WKN6C_OK) {
        if (!defer && delete_open(file)) {
            rc = WKWDFX_OK;
        } else if (own_delay_delete(path)) {
            rc = WKWDFX_LOCKED;
            printf("Queued removal of %s for restart.\n", path);
        } else {
            rc = WKWDFX_WRITE;
            printf("Could not queue removal of %s.\n", path);
        }
    }
    free(data);
done:
    if (file != INVALID_HANDLE_VALUE)
        CloseHandle(file);
    unpin(&pinned);
    return rc;
}

static int own_remove_carriers(int running)
{
    int loader = own_carrier("WkWdfLdr", running);
    int library = own_carrier("WkWdf01000", running);

    if (loader == WKWDFX_OWNERSHIP || library == WKWDFX_OWNERSHIP)
        return WKWDFX_OWNERSHIP;
    if (loader == WKWDFX_WRITE || library == WKWDFX_WRITE)
        return WKWDFX_WRITE;
    return loader == WKWDFX_OK ? library : loader;
}

int WkclaimWinRemoveOwn(const char *root, WkwdfxWinStep on_step)
{
    OwnState s;
    OwnValue values[OWN_REG_MAX], pending, route;
    enum WkclaimBootAction action;
    char captured_route[sizeof("microsoft")];
    LONG captured;
    DWORD start, owner_start = SERVICE_DEMAND_START;
    unsigned i, n;
    int rc, retire_running;

    if (claim_test)
        return WKWDFX_USAGE;
    rc = own_read_state(root, &s);
    if (rc != WKWDFX_OK)
        return rc;
    if (s.queued && !s.boot) {
        printf("Restart Windows to finish the pending KMDF renames, then retry removal.\n");
        return WKWDFX_LOCKED;
    }
    if (!s.build[0].id[0])
        return own_remove_without_record(&s);
    captured = own_read_string(OWN_CONTROL "\\Boot", "Route",
                               captured_route, sizeof(captured_route));
    if (s.boot ? captured != ERROR_SUCCESS || !WkwdfxEqual(captured_route, "own") :
        captured != ERROR_FILE_NOT_FOUND &&
        (captured != ERROR_SUCCESS || (!WkwdfxEqual(captured_route, "off") &&
                                       !WkwdfxEqual(captured_route, "microsoft"))))
        return WKWDFX_OWNERSHIP;
    if (!own_removal_journal(&s)) {
        printf("Cannot verify the own KMDF removal journal.\n");
        return WKWDFX_OWNERSHIP;
    }
    retire_running = s.boot && s.publisher[0];
    action = own_publisher_removal(&s, &start, retire_running);
    if (action == WKCLAIM_BOOT_REFUSE) {
        printf("Cannot verify the KMDF boot publisher registration or file for removal.\n");
        return WKWDFX_OWNERSHIP;
    }
    if (s.boot) {
        const OwnBuild *b = &s.build[s.boot - 1];

        if ((b->record.owner && !s.installed[0]) ||
            !own_verified(&b->record, s.boot - 1, b->folder, s.kmdf, WKWDFX_FILE_COUNT))
            return WKWDFX_OWNERSHIP;
    }
    if (s.publisher[0] && s.boot_phase == WKCLAIM_BOOT_RETIRED && !s.active) {
        OwnValue disabled;

        own_value(&disabled, OWN_OWNER, "Start", REG_DWORD, SERVICE_DISABLED, NULL);
        if (own_compare(&disabled) == ERROR_SUCCESS)
            owner_start = SERVICE_DISABLED;
    }
    for (i = 0; i < OWN_SLOTS; ++i) {
        const OwnBuild *b = &s.build[i];

        if (b->id[0]) {
            n = i ? own_build_values(&s, b, values) :
                own_values(&b->record, values, b->key, s.ntroot, s.owner, b->id, start, owner_start) -
                1 - b->record.set_route;
            if (!own_values_match(values, n, 1))
                return WKWDFX_OWNERSHIP;
        }
    }
    own_value(&pending, OWN_CONTROL, "PendingRoute", REG_SZ, 0, "own");
    own_value(&route, OWN_CONTROL, "Route", REG_SZ, 0, "own");
    if (!own_route_value(&pending, 0) || !own_route_value(&route, 0))
        return WKWDFX_OWNERSHIP;
    for (i = 0; i < 2 && *own_fixed(&s, i); ++i)
        if (!s.installed[i] && !own_file_absent(own_fixed(&s, i))) {
            printf("Cannot verify a fixed KMDF service image for removal.\n");
            return WKWDFX_OWNERSHIP;
        }
    rc = own_retire_publisher(&s, action, start, &pending, &route, retire_running, on_step);
    if (rc == WKWDFX_OK && (retire_running || !s.boot)) {
        if (action != WKCLAIM_BOOT_READY)
            start = SERVICE_DISABLED;
        if (s.publisher[0])
            rc = own_delete_service(&s, 1, owner_start);
        if (rc != WKWDFX_OK && rc != WKWDFX_LOCKED)
            return rc;
        /* A pending publisher deletion still allows the owner to be
         * marked for deletion before the same restart. */
        if (s.build[0].record.owner) {
            int owner_rc;

            if (retire_running) {
                owner_rc = own_disable_owner(&s, owner_start);
                if (owner_rc != WKWDFX_OK)
                    return owner_rc;
                owner_start = SERVICE_DISABLED;
            }
            owner_rc = own_delete_service(&s, 0, owner_start);
            if (owner_rc != WKWDFX_OK)
                rc = owner_rc;
        }
    }
    if (s.boot && (rc == WKWDFX_OK || rc == WKWDFX_LOCKED)) {
        /* Keep the capture and its files until the next boot, even if SCM
         * has already removed both service registrations. */
        printf("The running boot still references %s. Restart Windows and retry KMDF removal.\n",
               s.build[s.boot - 1].id);
        rc = WKWDFX_LOCKED;
    }
    if (s.build[0].record.manifest.machine == 0x8664 &&
        (rc == WKWDFX_OK || rc == WKWDFX_LOCKED)) {
        int carriers = s.queued ? WKWDFX_LOCKED : own_remove_carriers(s.boot != 0);

        if (carriers != WKWDFX_OK)
            return carriers;
    }
    if (rc != WKWDFX_OK)
        return rc;
    for (i = s.publisher[0] ? 2 : 1; i; --i) {
        unsigned service = i - 1;
        int refused;
        enum WkclaimVerdict verdict;

        if (!s.installed[service])
            continue;
        verdict = settle(&s.service_claim[service], own_fixed(&s, service), on_step, &refused);
        if (verdict == WKCLAIM_RETRY || verdict == WKCLAIM_AMBIGUOUS || refused)
            return WKWDFX_LOCKED;
        if (verdict == WKCLAIM_FOREIGN)
            return WKWDFX_OWNERSHIP;
    }
    /* Remove every versioned pair before releasing the private library's
     * WkWdf01000 registration and the first install's KMDF directory. */
    rc = own_retire(&s, 0, own_keep(&s, 0), on_step);
    if (rc != WKWDFX_OK)
        return rc;
    for (i = 1; i < OWN_SLOTS; ++i)
        if (s.build[i].id[0]) {
            rc = own_retire(&s, i, 0, on_step);
            if (rc != WKWDFX_OK)
                return rc;
        }
    return own_remove_first(root, start, owner_start, on_step);
}

static int own_publish(const char *previous, const char *next)
{
    OwnValue active;
    HKEY key;
    LONG rc;

    own_value(&active, OWN_CONTROL, "ActiveBuild", REG_SZ, 0, previous);
    if (own_compare(&active) != ERROR_SUCCESS ||
        RegOpenKeyExA(HKEY_LOCAL_MACHINE, OWN_CONTROL, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS)
        return WKWDFX_WRITE;
    rc = RegSetValueExA(key, "ActiveBuild", 0, REG_SZ, (const BYTE *)next, strlen(next) + 1);
    if (rc == ERROR_SUCCESS)
        rc = RegFlushKey(key);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS ? WKWDFX_OK : WKWDFX_WRITE;
}

/* The owner receipt follows the file to the fixed service path. FAT can
 * change the file index when MoveFileEx renames a file across directories. */
static int own_owner_volume(const char *root)
{
    char drive[4], filesystem[16];

    memcpy(drive, root, 3);
    drive[3] = '\0';
    if (GetVolumeInformationA(drive, NULL, 0, NULL, NULL, NULL,
                              filesystem, sizeof(filesystem)) &&
        WkwdfxEqual(filesystem, "NTFS"))
        return 1;
    printf("KMDF service image upgrades require NTFS to verify the files after delayed rename.\n");
    return 0;
}

static int own_arm(const char *source, const char *target)
{
    typedef BOOL (WINAPI *MoveFileExFn)(LPCSTR, LPCSTR, DWORD);
    MoveFileExFn move = (MoveFileExFn)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"),
                                                   "MoveFileExA");
    HKEY key;
    LONG rc;

    /* The source and target are on the same volume. The journal and claim
     * are already durable if Windows applies the rename before publication. */
    if (!move || !move(source, target, MOVEFILE_DELAY_UNTIL_REBOOT | MOVEFILE_REPLACE_EXISTING)) {
        printf("Could not queue replacement of %s (error %lu).\n", target, GetLastError());
        return 0;
    }
    rc = RegOpenKeyExA(HKEY_LOCAL_MACHINE, OWN_SESSION, 0, KEY_QUERY_VALUE, &key);
    if (rc == ERROR_SUCCESS) {
        rc = RegFlushKey(key);
        RegCloseKey(key);
    }
    if (rc != ERROR_SUCCESS)
        printf("Could not flush the queued KMDF service rename (error %ld).\n", rc);
    return rc == ERROR_SUCCESS;
}

static int (*own_arm_image)(const char *, const char *) = own_arm;

static int own_stage_upgrade(OwnState *s, unsigned slot, const OwnRecord *r,
                             const char *source, WkwdfxWinStep on_step)
{
    OwnBuild *b = &s->build[slot];
    OwnValue values[OWN_REG_MAX];
    HKEY key;
    Pinned pinned;
    unsigned i, n;
    int rc;

    b->record = *r;
    if (!own_plan(r, s->kmdf, b->folder, b->key, s->ntroot, s->owner, b->id) ||
        !own_key_absent(b->key) || GetFileAttributesA(b->folder) != INVALID_FILE_ATTRIBUTES ||
        !missing(GetLastError()))
        return WKWDFX_OWNERSHIP;
    b->record.new_keys = 1;
    rc = own_journal(slot, 0, 1, &key);
    if (rc != WKWDFX_OK)
        return rc;
    rc = WKWDFX_WRITE;
    if (!own_record_put(key, &b->record)) {
        RegCloseKey(key);
        return rc;
    }
    if (on_step)
        on_step(150);
    if (pin_folders(b->folder, &pinned) == PIN_OK) {
        int ok = own_make_dir(b->folder, key, &b->record,
                              &b->record.made_build, &b->record.build_id);

        unpin(&pinned);
        if (ok) {
            if (on_step)
                on_step(151);
            rc = own_files_op(r, slot, b->folder, s->kmdf, source, 0, on_step);
        }
    }
    RegCloseKey(key);
    if (rc != WKWDFX_OK)
        return rc;
    n = own_build_values(s, b, values);
    for (i = 0; i < n; ++i) {
        if (own_put(&values[i]) != 1)
            return WKWDFX_WRITE;
        if (on_step)
            on_step(160 + i);
    }
    return WKWDFX_OK;
}

static int own_arm_services(const OwnState *s, unsigned slot, unsigned keep,
                            WkwdfxWinStep on_step)
{
    const OwnBuild *b = &s->build[slot];
    OwnFileHold live[2] = {0}, next[2] = {0};
    char staged[2][WKCLAIM_PATH];
    unsigned service;
    int rc = WKWDFX_OWNERSHIP;

    /* The installed receipts were found before staging. Check the fixed
     * paths again and hold both ends of every rename while queuing them. */
    for (service = 0; service < 2; ++service) {
        unsigned file = service ? WKWDFX_OWN_PUBLISHER : WKWDFX_OWN_OWNER;
        WkclaimRecord claim;

        if (!own_hold_claim(&s->service_claim[service], own_fixed(s, service), &live[service]))
            goto done;
        if (keep & (1 << service))
            continue;
        if (!slot || !(service ? own_boot_claim_path(staged[service], &b->record, slot) :
                       WkwdfxPath(staged[service], b->folder, own_files[file])) ||
            !own_claim(&b->record, slot, file, staged[service], &claim) ||
            claim.id.volume != s->service_claim[service].id.volume ||
            !own_hold_claim(&claim, staged[service], &next[service]))
            goto done;
    }
    /* Either rename may take effect by itself. The two step IDs name
     * interruption points for the guest harness. */
    rc = WKWDFX_WRITE;
    for (service = 2; service > 0; --service) {
        unsigned index = service - 1;

        if (keep & (1 << index))
            continue;
        if (!own_arm_image(staged[index], own_fixed(s, index)))
            goto done;
        if (on_step)
            on_step(index ? 177 : 175);
    }
    rc = WKWDFX_OK;
done:
    for (service = 0; service < 2; ++service) {
        own_release_file(&next[service]);
        own_release_file(&live[service]);
    }
    return rc;
}

/* WDM adoption records the content portion of HOSTCTL's copy fingerprint.
 * The registered name restricts replacement to a kit stub for that service. */
static void own_stub_id(WkwdfxBlob image, char *id)
{
    unsigned long first = 2166136261UL, second = 0;
    size_t i;

    for (i = 0; i < image.size; ++i) {
        first = ((first ^ image.data[i]) * 16777619UL) & 0xffffffffUL;
        second = (second * 31UL + image.data[i] + 1) & 0xffffffffUL;
    }
    sprintf(id, "%lu-%08lx-%08lx", (unsigned long)image.size, first, second);
}

static void own_stub_sha256(const unsigned char digest[32], char id[65])
{
    static const char hex[] = "0123456789abcdef";
    unsigned i;

    for (i = 0; i < 32; ++i) {
        id[i * 2] = hex[digest[i] >> 4];
        id[i * 2 + 1] = hex[digest[i] & 15];
    }
    id[64] = 0;
}

static int own_stub_sha256_text(const char *id)
{
    unsigned i;

    if (strlen(id) != 64)
        return 0;
    for (i = 0; i < 64; ++i)
        if (!strchr("0123456789abcdef", id[i]))
            return 0;
    return 1;
}

static int own_stub_kind(const char *name)
{
    unsigned i;

    if (WkwdfxEqual(name, "WKS600L.SYS"))
        return 1;
    if (WkwdfxEqual(name, "WKS600U.SYS"))
        return 2;
    if (strlen(name) != 12 || (name[0] != 'W' && name[0] != 'w') || name[1] != '6' ||
        !WkwdfxEqual(name + 8, ".SYS"))
        return 0;
    for (i = 3; i < 8; ++i)
        if (!strchr("0123456789abcdefABCDEF", name[i]))
            return 0;
    return name[2] == 'L' || name[2] == 'l' ? 1 : name[2] == 'U' || name[2] == 'u' ? 2 : 0;
}

static int own_stub_input(const char *path, WkwdfxBlob *blob)
{
    WkclaimIdentity id;
    HANDLE file;
    DWORD attrs;
    enum WkclaimSeen seen = examine(path, GENERIC_READ, &file, &id, &attrs);

    if (seen == WKCLAIM_ABSENT)
        return 0;
    if (seen != WKCLAIM_OPENED)
        return -1;
    if (file != INVALID_HANDLE_VALUE)
        CloseHandle(file);
    if (attrs & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))
        return -2;
    if (file == INVALID_HANDLE_VALUE)
        return -1;
    return !id.size_high && id.size_low && id.size_low <= WKWDFX_MAX_DRIVER_SIZE &&
           own_input(path, id.size_low, blob) ? 1 : -1;
}

static int own_stub_marked(WkwdfxBlob blob)
{
    static const char marker[] = "WKS600: load refused module=";
    WkwdfxImage pe;
    size_t i;

    if (!WkwdfxOwnImage(blob, 0x8664, &pe) || blob.size < sizeof(marker))
        return 0;
    for (i = 0; i <= blob.size - sizeof(marker); ++i)
        if (!memcmp(blob.data + i, marker, sizeof(marker) - 1))
            return 1;
    return 0;
}

static int own_stub_receipt(HKEY key, const char *name, const char *recorded)
{
    /* For a private copy the same registry handle is used for the verified
     * receipt and its replacement, under the SCM database lock. */
    DWORD type, size = (DWORD)strlen(recorded) + 1;
    char prior[65];

    return size <= sizeof(prior) &&
           RegQueryValueExA(key, name, NULL, &type, (BYTE *)prior, &size) == ERROR_SUCCESS &&
           type == REG_SZ && size && size == strlen(recorded) + 1 &&
           !memcmp(prior, recorded, size);
}

static int own_refresh_stub(const char *target, const char *source, const unsigned char *expected,
                            HKEY parameters, const char *recorded, int apply)
{
    static const char receipt[] = "WkW120StubCopyId";
    OwnMoveFileFn move = (OwnMoveFileFn)GetProcAddress(GetModuleHandleA("KERNEL32.DLL"), "MoveFileExA");
    WkwdfxBlob old = {0}, replacement = {0}, work = {0};
    unsigned char wanted[32], seen[32];
    char staged[WKCLAIM_PATH], before[65], after[65];
    Pinned pinned;
    HANDLE tmp;
    DWORD error;
    int match, status, rc = WKWDFX_OWNERSHIP;

    if (pin_folders(target, &pinned) != PIN_OK)
        return rc;
    status = own_stub_input(target, &old);
    if (!status && !parameters) {
        rc = WKWDFX_OK; /* An absent shared template has no in-place copy. */
        goto done;
    }
    if (status < 0) {
        if (status == -1)
            rc = WKWDFX_LOCKED;
        goto done;
    }
    if (!status || own_stub_input(source, &replacement) != 1 || !own_stub_marked(old) ||
        !own_stub_marked(replacement))
        goto done;
    WkSha256(replacement.data, replacement.size, wanted);
    if (memcmp(expected, wanted, sizeof(wanted)))
        goto done;
    WkSha256(old.data, old.size, seen);
    match = !memcmp(wanted, seen, sizeof(wanted));
    if (parameters) {
        if (strlen(recorded) == 64) {
            own_stub_sha256(seen, before);
            own_stub_sha256(wanted, after);
        } else {
            own_stub_id(old, before);
            own_stub_id(replacement, after);
        }
        if ((!match && strcmp(recorded, before)) ||
            !own_stub_receipt(parameters, receipt, recorded))
            goto done;
    }
    rc = WKWDFX_OK;
    if (!apply)
        goto done;
    if (!match) {
        rc = WKWDFX_LOCKED;
        if (!move || strlen(target) + sizeof(STAGED_SUFFIX) > sizeof(staged))
            goto done;
        sprintf(staged, "%s" STAGED_SUFFIX, target);
        tmp = fill_new(source, staged, &error);
        if (tmp != INVALID_HANDLE_VALUE)
            CloseHandle(tmp);
        /* A retry can finish an already complete stage. Refuse a foreign
         * file at that name. The protected Drivers directory is pinned. */
        if (own_stub_input(staged, &work) != 1)
            goto done;
        WkSha256(work.data, work.size, seen);
        if (memcmp(wanted, seen, sizeof(wanted)) ||
            !move(staged, target, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            goto done;
        rc = WKWDFX_OK;
    }
    if (parameters && strcmp(recorded, after) &&
        (RegSetValueExA(parameters, receipt, 0, REG_SZ, (const BYTE *)after,
                        (DWORD)strlen(after) + 1) != ERROR_SUCCESS ||
         RegFlushKey(parameters) != ERROR_SUCCESS))
        rc = WKWDFX_WRITE;
done:
    if (rc != WKWDFX_OK)
        printf("Could not refresh the adopted KMDF stub %s (status %d).\n", target, rc);
    free((void *)work.data);
    free((void *)replacement.data);
    free((void *)old.data);
    unpin(&pinned);
    return rc;
}

static int own_service_stub(const OwnRecord *r, const char *folder, const char *service, int apply)
{
    char key[WKCLAIM_PATH], image[WKCLAIM_PATH], target[WKCLAIM_PATH], source[WKCLAIM_PATH];
    char params[WKCLAIM_PATH], copy[WKCLAIM_PATH], original[WKCLAIM_PATH], recorded[65];
    const char *leaf;
    HKEY parameters;
    LONG status;
    int kind, service_copy = 0, rc = WKWDFX_OWNERSHIP;

    if (!WkwdfxPath(key, "SYSTEM\\CurrentControlSet\\Services", service) ||
        !WkwdfxPath(params, key, "Parameters"))
        return rc;
    /* Services without the kit's private-copy receipt need no refresh. */
    status = own_read_string(params, "WkW120StubCopy", copy, sizeof(copy));
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND)
        return WKWDFX_OK;
    if (status != ERROR_SUCCESS)
        return rc;
    {
        DWORD type, size = sizeof(image);

        status = own_get(key, "ImagePath", &type, image, &size);
        if (status == ERROR_SUCCESS &&
            ((type != REG_SZ && type != REG_EXPAND_SZ) || !size || size > sizeof(image) ||
             image[size - 1] || strlen(image) != size - 1))
            status = ERROR_INVALID_DATA;
    }
    if (status != ERROR_SUCCESS)
        return rc;
    leaf = strrchr(image, '\\');
    leaf = leaf ? leaf + 1 : image;
    kind = own_stub_kind(leaf);
    if (!kind && strlen(service) + 13 <= sizeof(source)) {
        sprintf(source, "WKS600L_%s.SYS", service);
        if (WkwdfxEqual(leaf, source))
            kind = 1;
        else {
            source[6] = 'U';
            if (WkwdfxEqual(leaf, source))
                kind = 2;
        }
        service_copy = kind != 0;
    }
    if (!kind || WkwdfxEqual(leaf, "WKS600L.SYS") || WkwdfxEqual(leaf, "WKS600U.SYS") ||
        !WkwdfxEqual(copy, leaf))
        return rc;
    if (!own_driver_path(target, leaf))
        return rc;
    if (strlen(leaf) + sizeof("\\SystemRoot\\System32\\Drivers\\") > sizeof(source))
        return rc;
    sprintf(source, "System32\\Drivers\\%s", leaf);
    if (!WkwdfxEqual(image, source) && !WkwdfxEqual(image, target)) {
        sprintf(source, "\\SystemRoot\\System32\\Drivers\\%s", leaf);
        if (!WkwdfxEqual(image, source))
            return rc;
    }
    if (own_read_string(params, "WkW120Image", original, sizeof(original)) != ERROR_SUCCESS ||
        !original[0] ||
        own_read_string(params, "WkW120StubCopyId", recorded, sizeof(recorded)) != ERROR_SUCCESS ||
        (service_copy && !own_stub_sha256_text(recorded)) ||
        !WkwdfxPath(source, folder, own_files[WKWDFX_OWN_FILES + kind]) ||
        RegOpenKeyExA(HKEY_LOCAL_MACHINE, params, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &parameters) != ERROR_SUCCESS)
        return rc;
    rc = own_refresh_stub(target, source, r->extra_sha256[kind], parameters, recorded, apply);
    RegCloseKey(parameters);
    return rc;
}

static int own_refresh_stubs(const OwnRecord *r, const char *folder)
{
    typedef SC_LOCK (WINAPI *LockFn)(SC_HANDLE);
    typedef BOOL (WINAPI *UnlockFn)(SC_LOCK);
    typedef LONG (WINAPI *EnumFn)(HKEY, DWORD, LPSTR, LPDWORD, LPDWORD, LPSTR, LPDWORD, PFILETIME);
    HMODULE dll;
    LockFn lock;
    UnlockFn unlock;
    EnumFn enumerate;
    SC_HANDLE manager;
    SC_LOCK held;
    HKEY services = NULL;
    unsigned apply, i;
    DWORD type, templates, bytes = sizeof(templates);
    LONG status;
    int rc = WKWDFX_LOCKED;

    if (r->manifest.machine != 0x8664)
        return WKWDFX_OK;
    dll = GetModuleHandleA("ADVAPI32.DLL");
    if (!dll)
        return rc;
    lock = (LockFn)GetProcAddress(dll, "LockServiceDatabase");
    unlock = (UnlockFn)GetProcAddress(dll, "UnlockServiceDatabase");
    enumerate = (EnumFn)GetProcAddress(dll, "RegEnumKeyExA");
    if (!lock || !unlock || !enumerate || !own_publisher_scm())
        return rc;
    manager = publisher_scm.manager(NULL, NULL, SC_MANAGER_LOCK);
    if (!manager)
        return rc;
    held = lock(manager);
    if (!held)
        goto done;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SYSTEM\\CurrentControlSet\\Services", 0,
                      KEY_ENUMERATE_SUB_KEYS, &services) != ERROR_SUCCESS)
        goto done;
    /* Setup owns journaled templates. Changing them here would invalidate
     * the receipt used for repair and removal. Older placements are still
     * refreshed here, as are private copies recorded by HOSTCTL. */
    status = own_get("Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\WdmKit",
                     "Wdm600Templates", &type, &templates, &bytes);
    if (status == ERROR_SUCCESS) {
        if (type != REG_DWORD || bytes != sizeof(templates) ||
            (templates != 1 && templates != 2))
            goto done;
    } else if (status != ERROR_FILE_NOT_FOUND && status != ERROR_PATH_NOT_FOUND) {
        goto done;
    }
    for (apply = 0; apply < 2; ++apply) {
        for (i = 1; status != ERROR_SUCCESS && i < OWN_AMD64_EXTRAS; ++i) {
            char source[WKCLAIM_PATH], target[WKCLAIM_PATH];
            const char *name = own_files[WKWDFX_OWN_FILES + i];

            if (!WkwdfxPath(source, folder, name) || !own_driver_path(target, name)) {
                rc = WKWDFX_OWNERSHIP;
                goto done;
            }
            rc = own_refresh_stub(target, source, r->extra_sha256[i], NULL, NULL, apply);
            if (rc != WKWDFX_OK)
                goto done;
        }
        for (i = 0;; ++i) {
            char name[256];
            DWORD size = sizeof(name);
            LONG status = enumerate(services, i, name, &size, NULL, NULL, NULL, NULL);

            if (status == ERROR_NO_MORE_ITEMS)
                break;
            if (status != ERROR_SUCCESS) {
                rc = WKWDFX_WRITE;
                goto done;
            }
            rc = own_service_stub(r, folder, name, apply);
            if (rc != WKWDFX_OK)
                goto done;
        }
    }
done:
    if (services)
        RegCloseKey(services);
    if (held)
        unlock(held);
    publisher_scm.close(manager);
    return rc;
}

static int (*own_refresh_images)(const OwnRecord *, const char *) = own_refresh_stubs;

static int own_install_upgrade(const OwnRecord *r, const char *source, WkwdfxWinStep on_step)
{
    OwnState s;
    OwnBuild *active, *b;
    OwnValue values[OWN_REG_MAX], route;
    const WkwdfxOwnManifest *installed;
    unsigned i, n, slot, free_slot;
    unsigned keep;
    unsigned long boot;
    int rc = own_read_state(r->root, &s);

    if (rc != WKWDFX_OK || !s.active)
        return rc == WKWDFX_OK ? WKWDFX_OWNERSHIP : rc;
    if (s.boot_phase)
        return WKWDFX_LOCKED;
    active = &s.build[s.active - 1];
    if (r->owner != active->record.owner || r->manifest.machine != active->record.manifest.machine ||
        r->manifest.sequence < active->record.manifest.sequence) {
        printf("The own KMDF upgrade requires the installed architecture and a newer build.\n");
        return WKWDFX_OWNERSHIP;
    }
    n = own_build_values(&s, active, values);
    if (!own_values_match(values, n, 0) ||
        !own_verified(&active->record, s.active - 1, active->folder, s.kmdf, WKWDFX_FILE_COUNT))
        return WKWDFX_OWNERSHIP;
    n = own_values(&s.build[0].record, values, s.build[0].key, s.ntroot, s.owner, s.build[0].id,
                   SERVICE_BOOT_START, SERVICE_DEMAND_START);
    i = own_build_count(&s.build[0].record);
    if (!own_values_match(values + i, n - i - 1 - s.build[0].record.set_route, 0))
        return WKWDFX_OWNERSHIP;

    if (r->owner && !s.publisher[0]) {
        printf("Remove the earlier own KMDF installation before installing the boot publisher.\n");
        return WKWDFX_OWNERSHIP;
    }
    if (r->owner && (!s.installed[0] || !s.installed[1])) {
        printf("An installed KMDF service image does not match any recorded build.\n");
        return WKWDFX_OWNERSHIP;
    }
    if (r->manifest.sequence == active->record.manifest.sequence) {
        OwnRecord installed_record = active->record;

        if (!r->owner)
            own_hosted_manifest(&installed_record.manifest);
        if (!own_same_payload(r, &installed_record)) {
            printf("The installed build ID already belongs to a different KMDF package.\n");
            return WKWDFX_OWNERSHIP;
        }
        if (!r->owner || own_keep(&s, s.active - 1) == 3 || s.queued)
            return own_sweep(&s, on_step);
    }

    own_value(&route, OWN_CONTROL, "Route", REG_SZ, 0, "own");
    if (s.pending_route || own_compare(&route) != ERROR_SUCCESS) {
        printf("An own KMDF upgrade requires the own route and no pending route change.\n");
        return WKWDFX_OWNERSHIP;
    }
    if (s.queued) {
        printf("Restart Windows to finish the pending KMDF renames before upgrading.\n");
        return WKWDFX_LOCKED;
    }

    if (r->owner && (!own_owner_volume(r->root) || !own_owner_volume(s.publisher)))
        return WKWDFX_OWNERSHIP;
    installed = s.installed[0] ? &s.build[s.installed[0] - 1].record.manifest : NULL;
    boot = s.boot ? s.build[s.boot - 1].record.manifest.sequence : 0;
    if (r->owner) {
        switch (WkwdfxOwnUpgrade(active->record.manifest.sequence, boot, installed, &r->manifest, s.queued)) {
        case WKWDFX_UPGRADE_OK:
            break;
        case WKWDFX_UPGRADE_INSTALLED_RANGE:
            printf("The installed KMDF owner cannot serve the selected and proposed builds.\n");
            return WKWDFX_OWNERSHIP;
        case WKWDFX_UPGRADE_NEXT_RANGE:
            printf("The proposed KMDF owner cannot serve the current or running build.\n");
            return WKWDFX_OWNERSHIP;
        default:
            return WKWDFX_LOCKED;
        }
    }

    rc = own_sweep(&s, on_step);
    if (rc != WKWDFX_OK)
        return rc;
    slot = free_slot = OWN_SLOTS;
    for (i = 0; i < OWN_SLOTS; ++i) {
        b = &s.build[i];
        if (!b->id[0]) {
            free_slot = i;
        } else if (b->record.manifest.sequence == r->manifest.sequence) {
            if (!own_same_payload(r, &b->record))
                return WKWDFX_OWNERSHIP;
            slot = i;
        } else if (b->record.manifest.sequence > active->record.manifest.sequence) {
            printf("Finish the staged own KMDF upgrade before installing a different build.\n");
            return WKWDFX_LOCKED;
        }
    }
    if (slot == OWN_SLOTS)
        slot = free_slot;
    if (slot == OWN_SLOTS) {
        printf("Finish the preceding KMDF upgrade and restart Windows before upgrading again.\n");
        return WKWDFX_LOCKED;
    }
    b = &s.build[slot];
    keep = own_keep(&s, slot);
    if (b->id[0] && !keep && WkwdfxOwnCanRestage(b->record.manifest.sequence,
                                        active->record.manifest.sequence, boot,
                                        installed ? installed->sequence : 0, s.queued)) {
        /* A retry of the same package may restage an interrupted copy.
         * If the owner has already moved, preserve its receipt. */
        n = own_build_values(&s, b, values);
        if (!own_values_match(values, n, 0) ||
            !own_verified(&b->record, slot, b->folder, s.kmdf, r->count)) {
            rc = own_retire(&s, slot, 0, on_step);
            if (rc != WKWDFX_OK)
                return rc;
        }
    }
    if (!b->id[0]) {
        rc = own_stage_upgrade(&s, slot, r, source, on_step);
        if (rc != WKWDFX_OK)
            return rc;
    }
    n = own_build_values(&s, b, values);
    if (!own_values_match(values, n, 0) ||
        !own_verified(&b->record, slot, b->folder, s.kmdf, WKWDFX_FILE_COUNT))
        return WKWDFX_OWNERSHIP;
    if (r->manifest.machine == 0x8664) {
        /* Refuse before queuing either fixed service image if a stub cannot
         * be refreshed. Completed copies can still use the captured build. */
        rc = own_refresh_images(r, b->folder);
        if (rc != WKWDFX_OK)
            return rc;
    }
    if (r->owner) {
        rc = own_arm_services(&s, slot, keep, on_step);
        if (rc != WKWDFX_OK)
            return rc;
    }
    if (s.active == slot + 1)
        return WKWDFX_OK;
    if (on_step)
        on_step(174);
    rc = own_publish(active->id, b->id);
    if (rc == WKWDFX_OK) {
        if (on_step)
            on_step(176);
        printf("Published own KMDF build %s.\n", b->id);
    }
    return rc;
}


int WkclaimWinInstallOwn(const char *source, const char *root, WkwdfxWinStep on_step)
{
    OwnRecord r, previous;
    OwnValue values[OWN_REG_MAX], route, active;
    WkwdfxBlob bytes;
    WkwdfxImage image;
    HKEY journal_key;
    Pinned pinned;
    char kmdf[WKCLAIM_PATH], directory[WKCLAIM_PATH], buildkey[WKCLAIM_PATH];
    char ntroot[WKCLAIM_PATH], owner[WKCLAIM_PATH], id[WKWDFX_OWN_ID_SIZE], path[WKCLAIM_PATH];
    unsigned char digest[32];
    const char *keys[OWN_KEY_COUNT];
    unsigned i, n, machine;
    unsigned long manifest_size;
    LONG status;
    DWORD attrs;
    int rc, ok;

    if (claim_test)
        return WKWDFX_USAGE;
    memset(&r, 0, sizeof(r));
    /* Setup holds the private source directory with DELETE access, so a
     * second hold without FILE_SHARE_DELETE would conflict. The CLI limits
     * the source to the directory of the held, staged helper itself. */
    if (!root_copy(r.root, root) || !WkwdfxPath(path, source, "OWN.MET"))
        return WKWDFX_SOURCE;
    rc = WKWDFX_SOURCE;
    machine = own_machine();
    manifest_size = machine == 0x8664 ? WKWDFX_OWN_AMD64_MANIFEST_SIZE : WKWDFX_OWN_MANIFEST_SIZE;
    if (!own_input(path, manifest_size, &bytes)) {
        printf("Could not read own KMDF manifest %s.\n", path);
        return rc;
    }
    ok = WkwdfxOwnReadManifest(bytes, &r.manifest);
    if (ok && r.manifest.machine == 0x8664) {
        r.extra_sizes[0] = manifest_size;
        WkSha256(bytes.data, bytes.size, r.extra_sha256[0]);
        for (i = 0; i < WKWDFX_OWN_AMD64_STUBS; ++i) {
            const unsigned char *expected;

            r.extra_sizes[i + 1] = WkwdfxOwnStubSize(bytes, i, &expected);
            if (!r.extra_sizes[i + 1]) {
                ok = 0;
                break;
            }
            memcpy(r.extra_sha256[i + 1], expected, 32);
        }
    }
    free((void *)bytes.data);
    if (!ok || r.manifest.machine != machine) {
        printf("Invalid own KMDF manifest or destination architecture.\n");
        return rc;
    }
    r.version = r.manifest.machine == 0x8664 ? OWN_RECORD_VERSION : 2;
    r.count = WkwdfxOwnInstallFiles(GetVersion(), &r.manifest);
    if (!r.count) {
        printf("Own KMDF manifest has no supported install route on this system.\n");
        return rc;
    }
    r.owner = r.count == WKWDFX_OWN_FILES;
    if (!r.owner)
        own_hosted_manifest(&r.manifest);
    if (!own_plan(&r, kmdf, directory, buildkey, ntroot, owner, id)) {
        printf("Could not plan the own KMDF destination under %s.\n", r.root);
        return rc;
    }
    for (i = 0; i < r.count; ++i) {
        if (!WkwdfxPath(path, source, own_files[i]) || !own_input(path, r.manifest.sizes[i], &bytes)) {
            printf("Could not read own KMDF input %s at its expected size.\n", own_files[i]);
            return rc;
        }
        WkSha256(bytes.data, bytes.size, digest);
        ok = !memcmp(digest, r.manifest.sha256[i], sizeof(digest)) &&
             WkwdfxOwnImage(bytes, r.manifest.machine, &image) &&
             (i != WKWDFX_OWN_OWNER || WkwdfxOwnOwnerRange(bytes, &r.manifest));
        free((void *)bytes.data);
        if (!ok) {
            printf("Own KMDF input %s failed hash or PE verification.\n", own_files[i]);
            return rc;
        }
        if (i < WKWDFX_FILE_COUNT)
            r.images[i] = image;
    }
    if (r.manifest.machine == 0x8664) {
        for (i = 1; i < OWN_AMD64_EXTRAS; ++i) {
            if (!WkwdfxPath(path, source, own_files[WKWDFX_OWN_FILES + i]) ||
                !own_input(path, r.extra_sizes[i], &bytes))
                return WKWDFX_SOURCE;
            WkSha256(bytes.data, bytes.size, digest);
            ok = !memcmp(digest, r.extra_sha256[i], sizeof(digest)) && own_stub_marked(bytes);
            free((void *)bytes.data);
            if (!ok)
                return WKWDFX_SOURCE;
        }
    }
    if (GetVersion() & 0x80000000UL)
        return WKWDFX_USAGE;
    rc = own_journal(0, 0, 0, &journal_key);
    if (rc != WKWDFX_OK)
        return rc;
    status = journal_key ? own_record_get(journal_key, &previous) : ERROR_FILE_NOT_FOUND;
    rc = WKWDFX_OWNERSHIP;
    if (status == ERROR_SUCCESS && WkwdfxEqual(previous.root, r.root)) {
        char old_id[WKWDFX_OWN_ID_SIZE];

        if (!WkwdfxOwnBuildId(old_id, previous.manifest.machine, previous.manifest.sequence))
            goto close;
        own_value(&active, OWN_CONTROL, "ActiveBuild", REG_SZ, 0, old_id);
        status = own_compare(&active);
        if (status != ERROR_FILE_NOT_FOUND) {
            RegCloseKey(journal_key);
            return own_install_upgrade(&r, source, on_step);
        }
        RegCloseKey(journal_key);
        rc = WkclaimWinRemoveOwn(r.root, on_step);
        if (rc != WKWDFX_OK)
            return rc;
        rc = own_journal(0, 0, 0, &journal_key);
        if (rc != WKWDFX_OK)
            return rc;
        status = journal_key ? own_record_get(journal_key, &previous) : ERROR_FILE_NOT_FOUND;
        rc = WKWDFX_OWNERSHIP;
    }
    if (status != ERROR_FILE_NOT_FOUND || !own_key_absent(buildkey) ||
        !own_key_absent(OWN_SERVICE) || (r.owner && (!own_key_absent(OWN_OWNER) || !own_key_absent(OWN_BOOT))))
        goto close;
    {
        OwnState s;

        rc = own_read_state(r.root, &s);
        if (rc != WKWDFX_OK)
            goto close;
        if (s.queued) {
            rc = WKWDFX_LOCKED;
            goto close;
        }
        rc = WKWDFX_OWNERSHIP;
    }
    own_value(&route, OWN_CONTROL, "Route", REG_SZ, 0, "own");
    status = own_compare(&route);
    if (status != ERROR_FILE_NOT_FOUND) {
        own_value(&route, OWN_CONTROL, "Route", REG_SZ, 0, "microsoft");
        if (own_compare(&route) != ERROR_SUCCESS)
            goto close;
    } else {
        r.set_route = 1;
    }
    n = own_values(&r, values, buildkey, ntroot, owner, id, SERVICE_BOOT_START, SERVICE_DEMAND_START);
    for (i = 0; i < n; ++i)
        if (own_compare(&values[i]) != ERROR_FILE_NOT_FOUND)
            goto close;
    own_keys(buildkey, keys);
    for (i = 0; i < OWN_KEY_COUNT; ++i)
        if (((i != 3 && i != 9) || r.owner) && own_key_absent(keys[i]))
            r.new_keys |= 1UL << i;
    attrs = GetFileAttributesA(kmdf);
    if ((attrs == INVALID_FILE_ATTRIBUTES && !missing(GetLastError())) ||
        (attrs != INVALID_FILE_ATTRIBUTES && !WkwdfxPlainDirectory(attrs)))
        goto close;
    ok = attrs == INVALID_FILE_ATTRIBUTES;
    if (r.manifest.machine == 0x8664 &&
        (!own_owner_dir(path, kmdf, r.manifest.machine) || !own_file_absent(path)))
        goto close;
    attrs = GetFileAttributesA(directory);
    if (attrs != INVALID_FILE_ATTRIBUTES || !missing(GetLastError()))
        goto close;
    if (!journal_key) {
        rc = own_journal(0, 0, 1, &journal_key);
        if (rc != WKWDFX_OK)
            return rc;
    }
    rc = WKWDFX_WRITE;
    if (!own_record_put(journal_key, &r)) {
        printf("Could not write or flush the own KMDF install journal.\n");
        goto close;
    }
    if (on_step)
        on_step(129);
    if (pin_folders(kmdf, &pinned) != PIN_OK) {
        printf("Could not hold the parent folders for %s.\n", kmdf);
        goto rollback;
    }
    ok = !ok || own_make_dir(kmdf, journal_key, &r, &r.made_kmdf, &r.kmdf_id);
    unpin(&pinned);
    if (!ok)
        goto rollback;
    if (r.manifest.machine == 0x8664) {
        if (pin_folders(path, &pinned) != PIN_OK)
            goto rollback;
        ok = own_make_dir(path, journal_key, &r, &r.made_owner_dir, &r.owner_dir_id);
        unpin(&pinned);
        if (!ok)
            goto rollback;
    }
    if (pin_folders(directory, &pinned) != PIN_OK) {
        printf("Could not hold the parent folders for %s.\n", directory);
        goto rollback;
    }
    ok = own_make_dir(directory, journal_key, &r, &r.made_build, &r.build_id);
    unpin(&pinned);
    if (!ok)
        goto rollback;
    rc = own_files_op(&r, 0, directory, kmdf, source, 0, on_step);
    if (rc != WKWDFX_OK) {
        printf("Could not publish the own KMDF build files to %s (status %d).\n", directory, rc);
        goto rollback;
    }
    rc = WKWDFX_WRITE;
    for (i = 0; i < n; ++i) {
        if (i == own_build_count(&r) && r.manifest.machine == 0x8664) {
            /* A refreshed stub needs the Microsoft fallback until a
             * native boot capture exists. Register the boot service
             * only after both stub variants have been refreshed. */
            rc = own_refresh_images(&r, directory);
            if (rc != WKWDFX_OK)
                goto rollback;
            rc = WKWDFX_WRITE;
        }
        ok = own_put(&values[i]);
        if (ok == -1 && i == n - 1) {
            /* A visible ActiveBuild can already be captured. Keep both
             * images and let a later run check the publication. */
            RegCloseKey(journal_key);
            return WKWDFX_WRITE;
        }
        if (ok != 1)
            goto rollback;
        if (on_step)
            on_step(140 + i);
    }
    RegCloseKey(journal_key);
    printf("Published own KMDF build %s.\n", id);
    return WKWDFX_OK;
rollback:
    RegCloseKey(journal_key);
    if (WkclaimWinRemoveOwn(r.root, on_step) != WKWDFX_OK)
        printf("Own KMDF rollback is incomplete. Retry removal.\n");
    return rc;
close:
    if (journal_key)
        RegCloseKey(journal_key);
    return rc;
}
